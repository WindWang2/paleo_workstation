// 层：QGIS 封装
#include "sourcesinknativesession.h"
#include "sourcesinkgeom_internal.h"

#include "constraintcrs.h"
#include "qgiscanvascontroller.h"
#include "qgiseditingservice.h"
#include "sourcesinkfeatureeditutils.h"
#include "../catalog/sourcesinkstore.h"

#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QPointer>
#include <QScopedValueRollback>
#include <QSet>
#include <QUndoCommand>
#include <QUndoStack>
#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <utility>

#include <qgis.h>
#include <qgscurve.h>
#include <qgscurvepolygon.h>
#include <qgsfeature.h>
#include <qgsfeatureiterator.h>
#include <qgsgeometry.h>
#include <qgsgeometryvalidator.h>
#include <qgsmapcanvas.h>
#include <qgsmultisurface.h>
#include <qgspointxy.h>
#include <qgspolygon.h>
#include <qgsproject.h>
#include <qgsvectorlayer.h>
#include <qgstransaction.h>

namespace SourceSink
{

namespace
{

QgsProject *resolveSessionProject(QgisCanvasController *canvasCtl)
{
  if (canvasCtl)
  {
    if (QgsMapCanvas *c = canvasCtl->canvasIfCreated())
    {
      if (QgsProject *p = c->project())
        return p;
    }
  }
  return QgsProject::instance();
}

std::optional<qint64> findFeatureByKey(QgsVectorLayer *vl, const QString &featureId)
{
  if (!vl || featureId.isEmpty())
    return std::nullopt;
  const int idx = vl->fields().indexOf(QStringLiteral("feature_id"));
  if (idx < 0)
    return std::nullopt;
  QgsFeatureIterator it = vl->getFeatures();
  QgsFeature f;
  while (it.nextFeature(f))
  {
    if (f.attribute(idx).toString() == featureId)
      return f.id();
  }
  return std::nullopt;
}

QString readStrAttr(const QgsFeature &f, const char *name)
{
  const int idx = f.fields().indexOf(QLatin1String(name));
  if (idx < 0)
    return QString();
  const QVariant v = f.attribute(idx);
  return v.isValid() && !v.isNull() ? v.toString() : QString();
}

double readDoubleAttr(const QgsFeature &f, const char *name, double fallback)
{
  const int idx = f.fields().indexOf(QLatin1String(name));
  if (idx < 0)
    return fallback;
  const QVariant v = f.attribute(idx);
  if (!v.isValid() || v.isNull())
    return fallback;
  bool ok = false;
  const double d = v.toDouble(&ok);
  return ok && std::isfinite(d) ? d : fallback;
}

using qgis_detail::applySinkOriginToFeature;
using qgis_detail::applySourceOriginToFeature;
using qgis_detail::qgsGeometryToSinkParts;
using qgis_detail::readSinkOriginFromFeature;
using qgis_detail::readSourceOriginFromFeature;
using qgis_detail::sinkOriginAttrMap;
using qgis_detail::sinkPartsToQgsGeometry;
using qgis_detail::sourceOriginAttrMap;
using qgis_detail::stampMissingOrDuplicateIds;

void applyOriginChanges(QgsVectorLayer *vl, qint64 fid, const SourceOriginProvenance &o)
{
  const QgsAttributeMap map = sourceOriginAttrMap(vl->fields(), o);
  for (auto it = map.cbegin(); it != map.cend(); ++it)
    vl->changeAttributeValue(fid, it.key(), it.value());
}

void applyOriginToFeature(QgsFeature &feat, const SourceOriginProvenance &o)
{
  applySourceOriginToFeature(feat, o);
}

SourceOriginProvenance readOriginFromFeature(const QgsFeature &f)
{
  return readSourceOriginFromFeature(f);
}

class CompensateCancelledCommand final : public QUndoCommand
{
public:
  explicit CompensateCancelledCommand(QUndoCommand *target)
    : m_target(target)
  {
  }
  void undo() override
  {
    if (m_target)
      m_target->redo();
  }
  void redo() override
  {
    if (m_target)
      m_target->undo();
  }

private:
  QUndoCommand *m_target = nullptr;
};

QMutex &sourceSinkGpkgWriteMutex()
{
  static QMutex s_mutex;
  return s_mutex;
}

QString extractGpkgFilePath(QgsVectorLayer *vl)
{
  if (!vl)
    return {};
  const QString src = vl->source();
  const int sep = src.indexOf(QLatin1Char('|'));
  const QString path = (sep >= 0 ? src.left(sep) : src).trimmed();
  const QFileInfo fi(path);
  return (fi.exists() && fi.isFile()) ? fi.absoluteFilePath() : QString();
}

} // namespace

struct SourceSinkNativeSession::Impl
{
  struct NestedFrame
  {
    QUndoCommand *command = nullptr;
    QHash<QgsFeatureId, QString> preIds;
  };
  struct LayerCmdState
  {
    bool macroOpen = false;
    bool stamping = false;
    int commandDepth = 0;
    QUndoCommand *wrapper = nullptr;
    QHash<QgsFeatureId, QString> preIds;
    QList<NestedFrame> nested;
    void reset()
    {
      macroOpen = false;
      stamping = false;
      commandDepth = 0;
      wrapper = nullptr;
      preIds.clear();
      nested.clear();
    }
  };

  QString unitId;
  QString sourcesLayerId;
  QString sinksLayerId;
  QPointer<QgsVectorLayer> sourcesLayer;
  QPointer<QgsVectorLayer> sinksLayer;
  QPointer<QgisCanvasController> canvasCtl;
  void refreshLayerAndCanvas(QgsVectorLayer *vl, bool updateExtents) const {
    if (vl) { if (updateExtents) vl->updateExtents(); vl->triggerRepaint(); }
    if (canvasCtl) if (QgsMapCanvas *c = canvasCtl->canvasIfCreated()) c->refresh();
  }
  QPointer<QgisEditingService> editingSvc;
  std::function<bool(const QString &layerId)> managedEditStarter;
  bool readOnly = false;
  bool internalWrite = false;
  LayerCmdState srcCmd;
  LayerCmdState snkCmd;
  QList<QMetaObject::Connection> conns;

  LayerCmdState &cmdState(bool isSink) { return isSink ? snkCmd : srcCmd; }

  bool ensureEditable(QgsVectorLayer *vl) const {
    if (readOnly || !vl || !vl->isValid() || vl->readOnly()) return false;
    if (vl->isEditable()) return true;
    if (managedEditStarter) return managedEditStarter(vl->id());
    return editingSvc ? editingSvc->beginEdit(vl, nullptr) : vl->startEditing();
  }

  QHash<QgsFeatureId, QString> snapshotFeatureIds(QgsVectorLayer *vl) const
  {
    QHash<QgsFeatureId, QString> map;
    if (!vl)
      return map;
    const int idIdx = vl->fields().indexOf(QStringLiteral("feature_id"));
    if (idIdx < 0)
      return map;
    QgsFeatureRequest req;
    req.setFlags(Qgis::FeatureRequestFlag::NoGeometry);
    req.setSubsetOfAttributes({idIdx});
    QgsFeatureIterator it = vl->getFeatures(req);
    QgsFeature f;
    while (it.nextFeature(f))
      map.insert(f.id(), f.attribute(idIdx).toString().trimmed());
    return map;
  }

  void onEditCommandStarted(QgsVectorLayer *vl, bool isSink)
  {
    LayerCmdState &st = cmdState(isSink);
    if (internalWrite || st.stamping || !vl || !vl->isEditable() || !vl->undoStack())
      return;
    if (st.macroOpen)
    {
      auto *parent = st.nested.isEmpty() ? st.wrapper : st.nested.last().command;
      auto *cmd = parent && parent->childCount() > 0
                      ? const_cast<QUndoCommand *>(parent->child(parent->childCount() - 1))
                      : nullptr;
      st.nested.append(NestedFrame{cmd, st.preIds});
      ++st.commandDepth;
      return;
    }
    st.preIds = snapshotFeatureIds(vl);
    st.nested.clear();
    st.macroOpen = true;
    st.commandDepth = 1;
    // 在 QGIS 外层命令宏内部再包一层：endEditCommand 仅关闭内层，
    // 随后的 editCommandEnded 可安全把补号写进同一外层撤销步。
    vl->undoStack()->beginMacro(QStringLiteral("源汇要素编号同步"));
    const auto *outer = vl->undoStack()->command(vl->undoStack()->index());
    st.wrapper = outer && outer->childCount() > 0
                     ? const_cast<QUndoCommand *>(outer->child(outer->childCount() - 1))
                     : nullptr;
  }

  void onEditCommandEnded(SourceSinkNativeSession *owner, QgsVectorLayer *vl, bool isSink)
  {
    LayerCmdState &st = cmdState(isSink);
    if (internalWrite || st.stamping || !st.macroOpen || !vl || !vl->undoStack())
      return;
    if (--st.commandDepth > 0)
    {
      if (!st.nested.isEmpty())
        st.nested.removeLast();
      return;
    }
    QScopedValueRollback<bool> guard(st.stamping, true);
    const bool hadNativeChanges = st.wrapper && st.wrapper->childCount() > 0;
    if (!hadNativeChanges)
    {
      vl->undoStack()->endMacro();
      st.reset();
      QScopedValueRollback<bool> g2(internalWrite, true);
      vl->undoStack()->undo();
      auto *obs = new QUndoCommand;
      obs->setObsolete(true);
      vl->undoStack()->push(obs);
      return;
    }
    {
      QScopedValueRollback<bool> g2(internalWrite, true);
      (void)stampMissingOrDuplicateIds(vl, isSink, st.preIds);
    }
    vl->undoStack()->endMacro();
    st.reset();
    owner->notifyLiveFeaturesChanged();
  }

  void onEditCommandDestroyed(QgsVectorLayer *vl, bool isSink)
  {
    LayerCmdState &st = cmdState(isSink);
    if (internalWrite || st.stamping || !st.macroOpen || !vl || !vl->undoStack())
      return;
    QScopedValueRollback<bool> guard(st.stamping, true);
    if (st.commandDepth > 1 && !st.nested.isEmpty())
    {
      const auto frame = st.nested.takeLast();
      if (frame.command)
      {
        QScopedValueRollback<bool> g2(internalWrite, true);
        vl->undoStack()->push(new CompensateCancelledCommand(frame.command));
      }
      st.preIds = frame.preIds;
      --st.commandDepth;
      return;
    }
    vl->undoStack()->endMacro();
    st.reset();
    QScopedValueRollback<bool> g2(internalWrite, true);
    vl->undoStack()->undo();
    auto *obs = new QUndoCommand;
    obs->setObsolete(true);
    vl->undoStack()->push(obs);
  }

  void ensureUniqueIdsBeforeSave(QgsVectorLayer *vl, bool isSink)
  {
    if (internalWrite || !vl || !vl->isEditable())
      return;
    const int idIdx = vl->fields().indexOf(QStringLiteral("feature_id"));
    if (idIdx < 0)
      return;
    QSet<QString> seen;
    bool needsFix = false;
    QgsFeatureIterator it = vl->getFeatures(QgsFeatureRequest().setFlags(Qgis::FeatureRequestFlag::NoGeometry));
    QgsFeature f;
    while (it.nextFeature(f))
    {
      const QString id = f.attribute(idIdx).toString().trimmed();
      if (id.isEmpty() || seen.contains(id))
      {
        needsFix = true;
        break;
      }
      seen.insert(id);
    }
    if (!needsFix)
      return;
    QScopedValueRollback<bool> guard(internalWrite, true);
    const auto preIds = snapshotFeatureIds(vl);
    vl->beginEditCommand(QStringLiteral("保存前补齐源汇编号"));
    (void)stampMissingOrDuplicateIds(vl, isSink, preIds);
    vl->endEditCommand();
  }

  void clearConnections()
  {
    for (const auto &c : std::as_const(conns))
      QObject::disconnect(c);
    conns.clear();
    srcCmd.reset();
    snkCmd.reset();
  }

  void closeLayerEditState(QgsVectorLayer *vl, bool preferCommit) {
    if (!vl || !vl->isEditable()) return;
    QScopedValueRollback<bool> guard(internalWrite, true);
    if (preferCommit && !readOnly && vl->isModified()) {
      if (editingSvc ? editingSvc->commitEdit(vl, nullptr) : vl->commitChanges(true)) return;
    }
    if (editingSvc) (void)editingSvc->rollbackEdit(vl);
    else vl->rollBack();
  }

  void watchLayer(SourceSinkNativeSession *owner, QgsVectorLayer *vl, bool isSink)
  {
    if (!vl)
      return;
    auto notifyOnly = [owner, this, isSink] {
      if (internalWrite || cmdState(isSink).macroOpen)
        return;
      owner->notifyLiveFeaturesChanged();
    };
    conns.append(QObject::connect(vl, &QgsVectorLayer::editCommandStarted, owner, [this, vl, isSink] { onEditCommandStarted(vl, isSink); }));
    conns.append(QObject::connect(vl, &QgsVectorLayer::editCommandEnded, owner, [owner, this, vl, isSink] { onEditCommandEnded(owner, vl, isSink); }));
    conns.append(QObject::connect(vl, &QgsVectorLayer::editCommandDestroyed, owner, [this, vl, isSink] { onEditCommandDestroyed(vl, isSink); }));
    conns.append(QObject::connect(vl, &QgsVectorLayer::beforeCommitChanges, owner, [this, vl, isSink] { ensureUniqueIdsBeforeSave(vl, isSink); }));
    conns.append(QObject::connect(vl, &QgsVectorLayer::afterRollBack, owner, [owner, this, isSink] {
      cmdState(isSink).reset();
      if (!internalWrite) owner->notifyLiveFeaturesRolledBack();
    }));
    conns.append(QObject::connect(vl, &QgsVectorLayer::committedFeaturesAdded, owner, [notifyOnly](const QString &, const QgsFeatureList &) { notifyOnly(); }));
    conns.append(QObject::connect(vl, &QgsVectorLayer::committedGeometriesChanges, owner, [notifyOnly](const QString &, const QgsGeometryMap &) { notifyOnly(); }));
    conns.append(QObject::connect(vl, &QgsVectorLayer::committedAttributeValuesChanges, owner, [notifyOnly](const QString &, const QgsChangedAttributesMap &) { notifyOnly(); }));
    conns.append(QObject::connect(vl, &QgsVectorLayer::committedFeaturesRemoved, owner, [notifyOnly](const QString &, const QgsFeatureIds &) { notifyOnly(); }));
    // 撤销/重做只发通知，绝不补号。
    if (QUndoStack *stack = vl->undoStack())
      conns.append(QObject::connect(stack, &QUndoStack::indexChanged, owner, [notifyOnly](int) { notifyOnly(); }));
    conns.append(QObject::connect(vl, &QObject::destroyed, owner, [this, isSink] {
      QPointer<QgsVectorLayer> sibling = isSink ? sourcesLayer : sinksLayer;
      if (isSink)
      {
        sinksLayer = nullptr;
        sinksLayerId.clear();
        snkCmd.reset();
      }
      else
      {
        sourcesLayer = nullptr;
        sourcesLayerId.clear();
        srcCmd.reset();
      }
      // 另一侧图层不得滞留在脏编辑态：尝试刷盘或回滚退出编辑态，随后解绑会话。
      if (sibling)
        closeLayerEditState(sibling.data(), true);
      clearConnections();
      sourcesLayer = nullptr;
      sinksLayer = nullptr;
      sourcesLayerId.clear();
      sinksLayerId.clear();
      unitId.clear();
      canvasCtl = nullptr;
    }));
  }
};

void SourceSinkNativeSession::notifyLiveFeaturesChanged() { emit liveFeaturesChanged(); }
void SourceSinkNativeSession::notifyLiveFeaturesRolledBack() { emit liveFeaturesRolledBack(); }
void SourceSinkNativeSession::setEditingService(QgisEditingService *editingSvc) { if (m_impl) m_impl->editingSvc = editingSvc; }
void SourceSinkNativeSession::setManagedEditStarter(std::function<bool(const QString &layerId)> starter) { if (m_impl) m_impl->managedEditStarter = std::move(starter); }

QgisEditingService *SourceSinkNativeSession::editingService() const
{
  return m_impl ? m_impl->editingSvc.data() : nullptr;
}

SourceSinkNativeSession::SourceSinkNativeSession(QObject *parent)
  : SourceSinkSessionBridge(parent)
  , m_impl(new Impl())
{
}

SourceSinkNativeSession::~SourceSinkNativeSession()
{
  detach(false);
  delete m_impl;
  m_impl = nullptr;
}

bool SourceSinkNativeSession::attach(const QString &unitId,
                                     const QString &sourcesLayerId,
                                     const QString &sinksLayerId,
                                     QgisCanvasController *canvasCtl,
                                     bool readOnly)
{
  detach(false);
  QgsProject *proj = resolveSessionProject(canvasCtl);
  if (!proj)
    return false;
  auto *src = qobject_cast<QgsVectorLayer *>(proj->mapLayer(sourcesLayerId));
  auto *snk = qobject_cast<QgsVectorLayer *>(proj->mapLayer(sinksLayerId));
  if (!src || !snk)
    return false;

  paleo::constraintcrs::ensureCanonicalStoreCrs(src);
  paleo::constraintcrs::ensureCanonicalStoreCrs(snk);
  m_impl->unitId = unitId;
  m_impl->sourcesLayerId = src->id();
  m_impl->sinksLayerId = snk->id();
  m_impl->sourcesLayer = src;
  m_impl->sinksLayer = snk;
  m_impl->canvasCtl = canvasCtl;
  m_impl->readOnly = readOnly;
  m_impl->watchLayer(this, src, false);
  m_impl->watchLayer(this, snk, true);
  if (readOnly)
  {
    m_impl->closeLayerEditState(src, false);
    m_impl->closeLayerEditState(snk, false);
  }
  // §2.3 / §3：源汇图层改为首次写入时才进入编辑；attach 不再立即 startEditing()。
  src->setReadOnly(readOnly);
  snk->setReadOnly(readOnly);
  return true;
}

paleo::VoidResult SourceSinkNativeSession::detach(bool flushBeforeDetach)
{
  if (!m_impl)
    return paleo::VoidResult::ok({});
  if (flushBeforeDetach && !m_impl->readOnly)
  {
    const paleo::VoidResult fl = flushToGpkg(false);
    if (!fl)
      return fl;
  }
  else
  {
    m_impl->closeLayerEditState(m_impl->sourcesLayer.data(), false);
    m_impl->closeLayerEditState(m_impl->sinksLayer.data(), false);
  }
  m_impl->clearConnections();
  m_impl->sourcesLayer = nullptr;
  m_impl->sinksLayer = nullptr;
  m_impl->sourcesLayerId.clear();
  m_impl->sinksLayerId.clear();
  m_impl->unitId.clear();
  m_impl->canvasCtl = nullptr;
  return paleo::VoidResult::ok({});
}

bool SourceSinkNativeSession::isAttached() const
{
  return m_impl && m_impl->sourcesLayer && m_impl->sinksLayer;
}

QString SourceSinkNativeSession::unitId() const
{
  return m_impl ? m_impl->unitId : QString();
}

QString SourceSinkNativeSession::sourcesLayerId() const
{
  return m_impl ? m_impl->sourcesLayerId : QString();
}

QString SourceSinkNativeSession::sinksLayerId() const
{
  return m_impl ? m_impl->sinksLayerId : QString();
}

paleo::VoidResult SourceSinkNativeSession::setReadOnly(bool readOnly)
{
  if (!m_impl)
    return paleo::VoidResult::ok({});
  if (!isAttached())
  {
    m_impl->readOnly = readOnly;
    return paleo::VoidResult::ok({});
  }

  if (readOnly)
  {
    // 切只读必须先完整刷盘；失败时绝不 rollback 用户编辑缓冲。
    if (!m_impl->readOnly)
    {
      const paleo::VoidResult flushed = flushToGpkg(false);
      if (!flushed)
      {
        return paleo::VoidResult::error(
            flushed.code(),
            QStringLiteral("切换只读前保存源汇编辑失败，未丢弃编辑缓冲，图层保持可写：%1").arg(flushed.message()));
      }
    }
    m_impl->readOnly = true;
    if (m_impl->sourcesLayer)
      m_impl->sourcesLayer->setReadOnly(true);
    if (m_impl->sinksLayer)
      m_impl->sinksLayer->setReadOnly(true);
  }
  else
  {
    m_impl->readOnly = false;
    if (m_impl->sourcesLayer)
      m_impl->sourcesLayer->setReadOnly(false);
    if (m_impl->sinksLayer)
      m_impl->sinksLayer->setReadOnly(false);
  }
  return paleo::VoidResult::ok({});
}

bool SourceSinkNativeSession::isReadOnly() const
{
  return !m_impl || m_impl->readOnly;
}

paleo::VoidResult SourceSinkNativeSession::addSourceFeature(const SourceFeature &source)
{
  if (!isAttached() || !m_impl->ensureEditable(m_impl->sourcesLayer))
    return paleo::VoidResult::error(QStringLiteral("sourcesink.layer_not_editable"),
                                    QStringLiteral("源图层未就绪或只读"));
  QgsVectorLayer *vl = m_impl->sourcesLayer;
  QgsFeature feat = makeSourceSessionFeature(vl, source);

  QScopedValueRollback<bool> guard(m_impl->internalWrite, true);
  vl->beginEditCommand(tr("添加源点"));
  if (!vl->addFeature(feat))
  {
    vl->destroyEditCommand();
    return paleo::VoidResult::error(QStringLiteral("sourcesink.add_source_failed"),
                                    QStringLiteral("写入源点编辑缓冲失败"));
  }
  vl->endEditCommand();
  m_impl->refreshLayerAndCanvas(vl, true);
  return paleo::VoidResult::ok({});
}

paleo::VoidResult SourceSinkNativeSession::updateSourceAzimuth(const QString &sourceId, double azimuthDeg)
{
  if (!isAttached() || !m_impl->ensureEditable(m_impl->sourcesLayer))
    return paleo::VoidResult::error(QStringLiteral("sourcesink.layer_not_editable"),
                                    QStringLiteral("源图层未就绪或只读"));
  QgsVectorLayer *vl = m_impl->sourcesLayer;
  const auto fidOpt = findFeatureByKey(vl, sourceId);
  if (!fidOpt)
    return paleo::VoidResult::error(QStringLiteral("sourcesink.feature_not_found"),
                                    QStringLiteral("未找到源点：%1").arg(sourceId));
  const qint64 fid = *fidOpt;
  const int azIdx = vl->fields().indexOf(QStringLiteral("azimuthDeg"));
  if (azIdx < 0)
    return paleo::VoidResult::error(QStringLiteral("sourcesink.missing_azimuth_field"),
                                    QStringLiteral("源图层缺少 azimuthDeg 字段"));
  const double norm = normalizeAzimuthDeg(azimuthDeg);
  const double cur = vl->getFeature(fid).attribute(azIdx).toDouble();
  if (std::abs(normalizeAzimuthDeg(cur) - norm) <= 1e-9)
    return paleo::VoidResult::ok({}); // 旋转手柄已直写缓冲，避免重复入撤销栈

  QScopedValueRollback<bool> guard(m_impl->internalWrite, true);
  vl->beginEditCommand(tr("修改源方位角"));
  if (!vl->changeAttributeValue(fid, azIdx, norm))
  {
    vl->destroyEditCommand();
    return paleo::VoidResult::error(QStringLiteral("sourcesink.update_azimuth_failed"),
                                    QStringLiteral("更新 azimuthDeg 失败"));
  }
  vl->endEditCommand();
  m_impl->refreshLayerAndCanvas(vl, false);
  return paleo::VoidResult::ok({});
}

paleo::VoidResult SourceSinkNativeSession::updateSourceAttributes(const SourceFeature &source)
{
  if (!isAttached() || !m_impl->ensureEditable(m_impl->sourcesLayer))
    return paleo::VoidResult::error(QStringLiteral("sourcesink.layer_not_editable"),
                                    QStringLiteral("源图层未就绪或只读"));
  QgsVectorLayer *vl = m_impl->sourcesLayer;
  const auto fidOpt = findFeatureByKey(vl, source.id);
  if (!fidOpt)
    return paleo::VoidResult::error(QStringLiteral("sourcesink.feature_not_found"),
                                    QStringLiteral("未找到源点：%1").arg(source.id));
  const qint64 fid = *fidOpt;

  QScopedValueRollback<bool> guard(m_impl->internalWrite, true);
  vl->beginEditCommand(tr("修改源属性"));
  const auto apply = [vl, fid](const char *field, const QVariant &val) {
    const int idx = vl->fields().indexOf(QLatin1String(field));
    if (idx >= 0)
      vl->changeAttributeValue(fid, idx, val);
  };
  apply("name", source.name);
  apply("azimuthDeg", normalizeAzimuthDeg(source.azimuthDeg));
  apply("link_id", source.linkId);
  apply("note", source.note);
  apply("color_hex", source.colorHex);
  applyOriginChanges(vl, fid, source.origin);
  vl->endEditCommand();
  m_impl->refreshLayerAndCanvas(vl, false);
  return paleo::VoidResult::ok({});
}

paleo::VoidResult SourceSinkNativeSession::updateSourceProvenance(const QString &sourceId,
                                                                  const SourceOriginProvenance &origin)
{
  if (!isAttached())
    return paleo::VoidResult::error(QStringLiteral("sourcesink.layer_not_editable"),
                                    QStringLiteral("源图层未就绪"));
  QgsVectorLayer *vl = m_impl->sourcesLayer;
  const auto fidOpt = findFeatureByKey(vl, sourceId);
  if (!fidOpt)
    return paleo::VoidResult::error(QStringLiteral("sourcesink.feature_not_found"),
                                    QStringLiteral("未找到源点：%1").arg(sourceId));
  // 非编辑态后台溯源刷新直接写 provider，不主动开启编辑会话也不污染撤销栈；
  // 图层已处于编辑态时必须走编辑缓冲，保证撤销/回滚与脏标记一致。
  const QgsAttributeMap patch = sourceOriginAttrMap(vl->fields(), origin);
  if (patch.isEmpty())
    return paleo::VoidResult::ok({});
  QScopedValueRollback<bool> guard(m_impl->internalWrite, true);
  if (vl->isEditable())
  {
    applyOriginChanges(vl, *fidOpt, origin);
    m_impl->refreshLayerAndCanvas(vl, false);
    return paleo::VoidResult::ok({});
  }
  if (vl->readOnly() || !vl->dataProvider())
    return paleo::VoidResult::error(QStringLiteral("sourcesink.update_provenance_failed"), QStringLiteral("源图层只读或数据源不可用，无法写入溯源属性"));
  if (!vl->dataProvider()->changeAttributeValues({{*fidOpt, patch}}))
    return paleo::VoidResult::error(QStringLiteral("sourcesink.update_provenance_failed"), QStringLiteral("写入源点溯源属性到数据源失败"));
  m_impl->refreshLayerAndCanvas(vl, false);
  return paleo::VoidResult::ok({});
}

paleo::VoidResult SourceSinkNativeSession::updateSourceGeometryAndProvenance(const SourceFeature &source)
{
  if (!isAttached() || !m_impl->ensureEditable(m_impl->sourcesLayer))
    return paleo::VoidResult::error(QStringLiteral("sourcesink.layer_not_editable"),
                                    QStringLiteral("源图层未就绪或只读"));
  QgsVectorLayer *vl = m_impl->sourcesLayer;
  const auto fidOpt = findFeatureByKey(vl, source.id);
  if (!fidOpt)
    return paleo::VoidResult::error(QStringLiteral("sourcesink.feature_not_found"),
                                    QStringLiteral("未找到源点：%1").arg(source.id));
  const qint64 fid = *fidOpt;
  if (qgis_detail::sourceGeometryAndProvenanceUnchanged(vl, fid, source)) return paleo::VoidResult::ok({});
  QScopedValueRollback<bool> guard(m_impl->internalWrite, true);
  vl->beginEditCommand(tr("对齐源点到地震标注"));
  QgsGeometry newGeom = QgsGeometry::fromPointXY(QgsPointXY(source.point.x(), source.point.y()));
  if (!vl->changeGeometry(fid, newGeom))
  {
    vl->destroyEditCommand();
    return paleo::VoidResult::error(QStringLiteral("sourcesink.update_geometry_failed"),
                                    QStringLiteral("更新源点几何失败"));
  }
  const int nameIdx = vl->fields().indexOf(QStringLiteral("name"));
  if (nameIdx >= 0)
    vl->changeAttributeValue(fid, nameIdx, source.name);
  applyOriginChanges(vl, fid, source.origin);
  vl->endEditCommand();
  m_impl->refreshLayerAndCanvas(vl, true);
  return paleo::VoidResult::ok({});
}

bool SourceSinkNativeSession::hasProvenanceFields() const
{
  return isAttached() && m_impl->sourcesLayer->fields().indexOf(QStringLiteral("origin_kind")) >= 0;
}

bool SourceSinkNativeSession::hasSinkProvenanceFields() const
{
  return isAttached() && m_impl->sinksLayer->fields().indexOf(QStringLiteral("origin_asset_id")) >= 0;
}

paleo::VoidResult SourceSinkNativeSession::addSinkFeature(const SinkFeature &sink)
{
  if (!isAttached() || !m_impl->ensureEditable(m_impl->sinksLayer))
    return paleo::VoidResult::error(QStringLiteral("sourcesink.layer_not_editable"),
                                    QStringLiteral("汇图层未就绪或只读"));
  QgsVectorLayer *vl = m_impl->sinksLayer;
  const bool asMulti = QgsWkbTypes::isMultiType(vl->wkbType());
  const QgsGeometry geom = sinkPartsToQgsGeometry(effectiveSinkParts(sink), asMulti);
  if (geom.isNull() || geom.isEmpty())
    return paleo::VoidResult::error(QStringLiteral("sourcesink.invalid_polygon"),
                                    QStringLiteral("汇多边形为空"));
  QVector<QgsGeometry::Error> errors;
  QgsGeometryValidator::validateGeometry(geom, errors);
  if (!errors.isEmpty())
    return paleo::VoidResult::error(QStringLiteral("sourcesink.invalid_polygon"),
                                    errors.constFirst().what());

  QgsFeature feat = makeSinkSessionFeature(vl, sink);

  QScopedValueRollback<bool> guard(m_impl->internalWrite, true);
  vl->beginEditCommand(tr("添加汇多边形"));
  if (!vl->addFeature(feat))
  {
    vl->destroyEditCommand();
    return paleo::VoidResult::error(QStringLiteral("sourcesink.add_sink_failed"),
                                    QStringLiteral("写入汇多边形编辑缓冲失败"));
  }
  vl->endEditCommand();
  m_impl->refreshLayerAndCanvas(vl, true);
  return paleo::VoidResult::ok({});
}

paleo::VoidResult SourceSinkNativeSession::updateSinkProvenance(const QString &sinkId,
                                                                const SinkOriginProvenance &origin)
{
  if (!isAttached())
    return paleo::VoidResult::error(QStringLiteral("sourcesink.layer_not_editable"),
                                    QStringLiteral("汇图层未就绪"));
  QgsVectorLayer *vl = m_impl->sinksLayer;
  const auto fidOpt = findFeatureByKey(vl, sinkId);
  if (!fidOpt)
    return paleo::VoidResult::error(QStringLiteral("sourcesink.feature_not_found"),
                                    QStringLiteral("未找到汇：%1").arg(sinkId));
  // 与 updateSourceProvenance 对齐：编辑态走编辑缓冲，仅非编辑态直写 provider。
  const QgsAttributeMap patch = sinkOriginAttrMap(vl->fields(), origin);
  if (patch.isEmpty())
    return paleo::VoidResult::ok({});
  QScopedValueRollback<bool> guard(m_impl->internalWrite, true);
  if (vl->isEditable())
  {
    if (!vl->changeAttributeValues(*fidOpt, patch))
      return paleo::VoidResult::error(QStringLiteral("sourcesink.update_provenance_failed"), QStringLiteral("更新汇溯源属性失败"));
    m_impl->refreshLayerAndCanvas(vl, false);
    return paleo::VoidResult::ok({});
  }
  if (!vl->readOnly() && vl->dataProvider())
  {
    if (!vl->dataProvider()->changeAttributeValues({{*fidOpt, patch}}))
      return paleo::VoidResult::error(QStringLiteral("sourcesink.update_provenance_failed"), QStringLiteral("写入汇溯源属性到数据源失败"));
    m_impl->refreshLayerAndCanvas(vl, false);
  }
  return paleo::VoidResult::ok({});
}

paleo::VoidResult SourceSinkNativeSession::removeFeature(const QString &featureId)
{
  if (!isAttached())
    return paleo::VoidResult::error(QStringLiteral("sourcesink.layer_not_editable"),
                                    QStringLiteral("源汇图层未附着"));
  auto tryRemove = [this, &featureId](QgsVectorLayer *vl) -> bool {
    if (!vl)
      return false;
    const auto fidOpt = findFeatureByKey(vl, featureId);
    if (!fidOpt || !m_impl->ensureEditable(vl))
      return false;
    const qint64 fid = *fidOpt;
    QScopedValueRollback<bool> guard(m_impl->internalWrite, true);
    vl->beginEditCommand(tr("删除源汇要素"));
    if (!vl->deleteFeature(fid))
    {
      vl->destroyEditCommand();
      return false;
    }
    vl->endEditCommand();
    m_impl->refreshLayerAndCanvas(vl, true);
    return true;
  };
  if (tryRemove(m_impl->sourcesLayer) || tryRemove(m_impl->sinksLayer))
    return paleo::VoidResult::ok({});
  return paleo::VoidResult::error(QStringLiteral("sourcesink.feature_not_found"),
                                  QStringLiteral("未找到要素：%1").arg(featureId));
}

bool SourceSinkNativeSession::readLiveFeatures(QVector<SourceFeature> *sourcesOut,
                                               QVector<SinkFeature> *sinksOut) const
{
  if (!isAttached())
    return false;
  if (sourcesOut)
  {
    sourcesOut->clear();
    QgsFeatureIterator it = m_impl->sourcesLayer->getFeatures();
    QgsFeature f;
    while (it.nextFeature(f))
    {
      const QgsGeometry geom = f.geometry();
      if (geom.isNull() || geom.type() != Qgis::GeometryType::Point)
        continue;
      const QgsPointXY pt = geom.asPoint();
      SourceFeature s;
      s.id = readStrAttr(f, "feature_id");
      if (s.id.isEmpty())
        s.id = QStringLiteral("src-live-%1").arg(f.id());
      s.name = readStrAttr(f, "name");
      s.point = QPointF(pt.x(), pt.y());
      s.azimuthDeg = normalizeAzimuthDeg(readDoubleAttr(f, "azimuthDeg", 0.0));
      s.linkId = readStrAttr(f, "link_id");
      s.note = readStrAttr(f, "note");
      s.colorHex = readStrAttr(f, "color_hex");
      s.origin = readOriginFromFeature(f);
      sourcesOut->append(s);
    }
  }
  if (sinksOut)
  {
    sinksOut->clear();
    QgsFeatureIterator it = m_impl->sinksLayer->getFeatures();
    QgsFeature f;
    while (it.nextFeature(f))
    {
      const QVector<SinkPolygonPart> parts = qgsGeometryToSinkParts(f.geometry());
      if (parts.isEmpty())
        continue;
      SinkFeature k;
      k.id = readStrAttr(f, "feature_id");
      if (k.id.isEmpty())
        k.id = QStringLiteral("snk-live-%1").arg(f.id());
      k.name = readStrAttr(f, "name");
      setSinkParts(&k, parts);
      k.linkId = readStrAttr(f, "link_id");
      k.note = readStrAttr(f, "note");
      k.fillColorHex = readStrAttr(f, "fill_hex");
      k.strokeColorHex = readStrAttr(f, "stroke_hex");
      k.origin = readSinkOriginFromFeature(f);
      sinksOut->append(k);
    }
  }
  return true;
}

paleo::VoidResult SourceSinkNativeSession::flushToGpkg(bool keepEditable)
{
  if (!isAttached())
    return paleo::VoidResult::ok({});
  QMutexLocker writeLock(&sourceSinkGpkgWriteMutex());
  QScopedValueRollback<bool> guard(m_impl->internalWrite, true);
  QgsVectorLayer *sources = m_impl->sourcesLayer.data();
  QgsVectorLayer *sinks = m_impl->sinksLayer.data();
  const bool sourcesModified = sources && sources->isEditable() && sources->isModified();
  const bool sinksModified = sinks && sinks->isEditable() && sinks->isModified();
  if (!sourcesModified && !sinksModified) {
    if (!keepEditable)
      for (QgsVectorLayer *layer : {sources, sinks})
        if (layer && layer->isEditable()) {
          if (m_impl->editingSvc) m_impl->editingSvc->rollbackEdit(layer);
          else layer->commitChanges(true);
        }
    return paleo::VoidResult::ok({});
  }
  const QString srcGpkg = extractGpkgFilePath(sources);
  const QString snkGpkg = extractGpkgFilePath(sinks);
  if (srcGpkg.isEmpty() || srcGpkg != snkGpkg)
    return paleo::VoidResult::error(QStringLiteral("sourcesink.flush_transaction_unavailable"),
        QStringLiteral("源汇图层不在同一 GPKG，已拒绝写入以避免源/汇撕裂"));
  QVector<QgsVectorLayer *> layersToCommit;
  if (sourcesModified) layersToCommit.append(sources);
  if (sinksModified) layersToCommit.append(sinks);
  const QString conn = QgsTransaction::connectionString(layersToCommit.constFirst()->source());
  const QString providerKey = layersToCommit.constFirst()->providerType();
  for (QgsVectorLayer *layer : layersToCommit) {
    if (!QgsTransaction::supportsTransaction(layer) ||
        QgsTransaction::connectionString(layer->source()) != conn || layer->providerType() != providerKey ||
        (layer->project() && layer->project()->transactionMode() == Qgis::TransactionMode::BufferedGroups))
      return paleo::VoidResult::error(QStringLiteral("sourcesink.flush_transaction_unavailable"),
          QStringLiteral("源汇双层提交无法建立受控的同一数据库事务，已拒绝写入以避免源/汇撕裂"));
  }
  // 失败时 provider 可能已清空 edit buffer；先按全字段快照捕获，事务回滚后恢复。
  const LayerEditSnapshot beforeSources = captureLayerEditSnapshot(sources);
  const LayerEditSnapshot beforeSinks = captureLayerEditSnapshot(sinks);
  std::shared_ptr<QgsTransaction> transaction(QgsTransaction::create(conn, providerKey));
  if (!transaction)
    return paleo::VoidResult::error(QStringLiteral("sourcesink.flush_transaction_unavailable"),
        QStringLiteral("源汇双层提交无法建立同一数据库事务，已拒绝写入以避免源/汇撕裂"));
  QString errorMsg;
  QStringList commitErrors;
  bool editBuffersTouched = false;
  bool success = transaction->begin(errorMsg);
  if (!success) commitErrors << QStringLiteral("无法开始数据库事务：%1").arg(errorMsg);
  if (success)
    for (QgsVectorLayer *layer : layersToCommit)
      if (!transaction->addLayer(layer, true)) {
        success = false; commitErrors << QStringLiteral("无法把图层 %1 加入数据库事务").arg(layer->name()); break;
      }
  if (success) {
    for (QgsVectorLayer *layer : layersToCommit) {
      editBuffersTouched = true;
      if (!layer->commitChanges(false)) {
        success = false;
        QStringList layerErrors = layer->commitErrors();
        if (layerErrors.isEmpty() && !layer->allowCommit()) layerErrors << QStringLiteral("图层 %1 当前禁止提交").arg(layer->name());
        commitErrors << layerErrors;
        break;
      }
    }
  }
  if (success) {
    errorMsg.clear();
    if (!transaction->commit(errorMsg)) { success = false; commitErrors << QStringLiteral("数据库事务提交失败：%1").arg(errorMsg); }
  }
  if (!success) {
    QString rollbackError;
    if (!transaction->rollback(rollbackError) && !rollbackError.isEmpty())
      commitErrors << QStringLiteral("数据库事务回滚失败：%1").arg(rollbackError);
    if (commitErrors.isEmpty()) commitErrors << QStringLiteral("未知提交错误");
    QString memoryNote = QStringLiteral("编辑尚未送入 provider，内存编辑缓冲保持原状");
    if (editBuffersTouched) {
      const bool sr = !sourcesModified || restoreLayerEditSnapshot(sources, beforeSources);
      const bool kr = !sinksModified || restoreLayerEditSnapshot(sinks, beforeSinks);
      memoryNote = (sr && kr) ? QStringLiteral("编辑缓冲已按提交前快照恢复") : QStringLiteral("编辑缓冲恢复失败，请检查图层后重试");
    }
    return paleo::VoidResult::error(QStringLiteral("sourcesink.flush_failed"),
        QStringLiteral("提交源汇图层编辑失败，数据库事务已回滚，%1：%2").arg(memoryNote, commitErrors.join(QStringLiteral("; "))));
  }
  if (!keepEditable)
    for (QgsVectorLayer *layer : {sources, sinks})
      if (layer && layer->isEditable()) {
        // 缓冲已随事务落盘：经编辑服务收尾释放 busy 并发出 editCommitted。
        const bool ended = m_impl->editingSvc ? m_impl->editingSvc->releaseCommittedEdit(layer)
                                              : layer->commitChanges(true);
        if (!ended)
          return paleo::VoidResult::error(QStringLiteral("sourcesink.flush_end_edit_failed"), QStringLiteral("源汇编辑已写入数据源，但结束图层「%1」编辑态失败").arg(layer->name()));
      }
  for (QgsVectorLayer *vl : {sources, sinks}) if (vl) { vl->updateExtents(); vl->triggerRepaint(); }
  m_impl->refreshLayerAndCanvas(nullptr, false);
  return paleo::VoidResult::ok({});
}
bool SourceSinkNativeSession::canUndoSources() const
{ return isAttached() && m_impl->sourcesLayer->undoStack() && m_impl->sourcesLayer->undoStack()->canUndo(); }
bool SourceSinkNativeSession::canUndoSinks() const
{ return isAttached() && m_impl->sinksLayer->undoStack() && m_impl->sinksLayer->undoStack()->canUndo(); }
bool SourceSinkNativeSession::undoSources() {
  if (!canUndoSources()) return false;
  m_impl->sourcesLayer->undoStack()->undo(); m_impl->refreshLayerAndCanvas(m_impl->sourcesLayer, true); return true;
}
bool SourceSinkNativeSession::undoSinks() {
  if (!canUndoSinks()) return false;
  m_impl->sinksLayer->undoStack()->undo(); m_impl->refreshLayerAndCanvas(m_impl->sinksLayer, true); return true;
}
bool SourceSinkNativeSession::setActiveLayerForCapture(bool sinksLayer) {
  if (!isAttached() || !m_impl->canvasCtl) return false;
  QgsMapCanvas *canvas = m_impl->canvasCtl->canvasIfCreated();
  QgsVectorLayer *target = sinksLayer ? m_impl->sinksLayer.data() : m_impl->sourcesLayer.data();
  if (!canvas || !target) return false;
  canvas->setCurrentLayer(target); return true;
}

} // namespace SourceSink
