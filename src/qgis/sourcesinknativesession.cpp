// 层：QGIS 封装
#include "sourcesinknativesession.h"

#include "qgiscanvascontroller.h"
#include "sourcesinkfeatureeditutils.h"
#include "../catalog/sourcesinkstore.h"

#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QPointer>
#include <QScopedValueRollback>
#include <QSet>
#include <QUndoStack>
#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <utility>

#include <qgis.h>
#include <qgsfeature.h>
#include <qgsfeatureiterator.h>
#include <qgsgeometry.h>
#include <qgsgeometryvalidator.h>
#include <qgsmapcanvas.h>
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

int readIntAttr(const QgsFeature &f, const char *name, int fallback)
{
  const int idx = f.fields().indexOf(QLatin1String(name));
  if (idx < 0)
    return fallback;
  const QVariant v = f.attribute(idx);
  if (!v.isValid() || v.isNull())
    return fallback;
  bool ok = false;
  const int n = v.toInt(&ok);
  return ok ? n : fallback;
}

QVariant optionalDoubleVar(double val)
{
  return std::isfinite(val) ? QVariant(val) : QVariant();
}

void applyOriginChanges(QgsVectorLayer *vl, qint64 fid, const SourceOriginProvenance &o)
{
  const auto apply = [vl, fid](const char *field, const QVariant &val) {
    const int idx = vl->fields().indexOf(QLatin1String(field));
    if (idx >= 0)
      vl->changeAttributeValue(fid, idx, val);
  };
  apply("origin_kind", originKindToString(o.kind));
  apply("origin_section_id", o.sectionId);
  apply("origin_section_title", o.sectionTitle);
  apply("origin_marker_id", o.markerId);
  apply("origin_marker_label", o.markerLabel);
  apply("origin_twt_ms", optionalDoubleVar(o.twtMs));
  apply("origin_depth_m", optionalDoubleVar(o.depthM));
  apply("origin_horizon", o.horizonName);
  apply("origin_stale", o.originStale ? 1 : 0);
  apply("origin_stale_reason", o.staleReason);
}

SourceOriginProvenance readOriginFromFeature(const QgsFeature &f)
{
  SourceOriginProvenance o;
  if (f.fields().indexOf(QStringLiteral("origin_kind")) < 0)
    return o;
  const double kNan = std::numeric_limits<double>::quiet_NaN();
  o.kind = originKindFromString(readStrAttr(f, "origin_kind"));
  o.sectionId = readStrAttr(f, "origin_section_id");
  o.sectionTitle = readStrAttr(f, "origin_section_title");
  o.markerId = readStrAttr(f, "origin_marker_id");
  o.markerLabel = readStrAttr(f, "origin_marker_label");
  o.twtMs = readDoubleAttr(f, "origin_twt_ms", kNan);
  o.depthM = readDoubleAttr(f, "origin_depth_m", kNan);
  o.horizonName = readStrAttr(f, "origin_horizon");
  o.originStale = readIntAttr(f, "origin_stale", 0) != 0;
  o.staleReason = readStrAttr(f, "origin_stale_reason");
  return o;
}

bool extractPolygonRings(const QgsGeometry &geom, QPolygonF *exteriorOut, QVector<QPolygonF> *holesOut)
{
  if (exteriorOut)
    exteriorOut->clear();
  if (holesOut)
    holesOut->clear();
  if (!exteriorOut || geom.isNull() || geom.isEmpty() || geom.type() != Qgis::GeometryType::Polygon)
    return false;
  QgsPolygonXY poly;
  if (QgsWkbTypes::isMultiType(geom.wkbType()))
  {
    const QgsMultiPolygonXY mp = geom.asMultiPolygon();
    if (!mp.isEmpty())
      poly = mp.first();
  }
  else
  {
    poly = geom.asPolygon();
  }
  if (poly.isEmpty())
    return false;

  auto convertRing = [](const QgsPolylineXY &ring) {
    QPolygonF out;
    for (const QgsPointXY &pt : ring)
      out.append(QPointF(pt.x(), pt.y()));
    return closedRing(out);
  };
  *exteriorOut = convertRing(poly.first());
  if (holesOut)
    for (int i = 1; i < poly.size(); ++i)
      holesOut->append(convertRing(poly[i]));
  return true;
}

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

void stampMissingExternalMetadata(QgsVectorLayer *vl, bool isSink, int *nextSeqState)
{
  if (!vl || !vl->isEditable())
    return;
  const int idIdx = vl->fields().indexOf(QStringLiteral("feature_id"));
  const int nameIdx = vl->fields().indexOf(QStringLiteral("name"));
  if (idIdx < 0)
    return;

  const QString prefix = isSink ? QStringLiteral("snk-live-") : QStringLiteral("src-live-");
  QSet<QString> existingIds;
  QVector<QgsFeature> missing;
  int maxSeq = nextSeqState ? *nextSeqState : 0;

  QgsFeatureIterator it = vl->getFeatures();
  QgsFeature f;
  while (it.nextFeature(f))
  {
    const QString fid = f.attribute(idIdx).toString().trimmed();
    if (fid.isEmpty())
    {
      missing.append(f);
    }
    else
    {
      existingIds.insert(fid);
      if (fid.startsWith(prefix))
      {
        bool ok = false;
        const int n = fid.mid(prefix.size()).toInt(&ok);
        if (ok && n > maxSeq)
          maxSeq = n;
      }
    }
  }

  if (missing.isEmpty())
    return;

  vl->beginEditCommand(QObject::tr("补全源汇要素编号"));
  int seq = maxSeq;
  for (const QgsFeature &mf : std::as_const(missing))
  {
    QString genId;
    do
    {
      ++seq;
      genId = prefix + QString::number(seq);
    } while (existingIds.contains(genId));
    existingIds.insert(genId);
    vl->changeAttributeValue(mf.id(), idIdx, genId);
    if (nameIdx >= 0 && mf.attribute(nameIdx).toString().trimmed().isEmpty())
      vl->changeAttributeValue(mf.id(), nameIdx,
                               isSink ? QObject::tr("汇 %1").arg(seq) : QObject::tr("源 %1").arg(seq));
  }
  vl->endEditCommand();
  if (nextSeqState)
    *nextSeqState = seq;
}

} // namespace

struct SourceSinkNativeSession::Impl
{
  QString unitId;
  QString sourcesLayerId;
  QString sinksLayerId;
  QPointer<QgsVectorLayer> sourcesLayer;
  QPointer<QgsVectorLayer> sinksLayer;
  QPointer<QgisCanvasController> canvasCtl;
  bool readOnly = false;
  bool internalWrite = false;
  int nextSourceSeq = 0;
  int nextSinkSeq = 0;
  QList<QMetaObject::Connection> conns;

  bool ensureEditable(QgsVectorLayer *vl) const
  {
    if (readOnly || !vl || !vl->isValid() || vl->readOnly())
      return false;
    return vl->isEditable() || vl->startEditing();
  }

  void clearConnections()
  {
    for (const auto &c : std::as_const(conns))
      QObject::disconnect(c);
    conns.clear();
  }

  void closeLayerEditState(QgsVectorLayer *vl, bool preferCommit)
  {
    if (!vl || !vl->isEditable())
      return;
    QScopedValueRollback<bool> guard(internalWrite, true);
    if (preferCommit && !readOnly && vl->isModified())
    {
      if (vl->commitChanges(true))
        return;
    }
    vl->rollBack();
  }

  void watchLayer(SourceSinkNativeSession *owner, QgsVectorLayer *vl, bool isSink)
  {
    if (!vl)
      return;
    auto onEditCommandEnded = [owner, this, vl, isSink] {
      if (internalWrite)
        return;
      if (!readOnly)
      {
        QScopedValueRollback<bool> guard(internalWrite, true);
        stampMissingExternalMetadata(vl, isSink, isSink ? &nextSinkSeq : &nextSourceSeq);
      }
      owner->notifyLiveFeaturesChanged();
    };
    auto onStateChanged = [owner, this] {
      if (internalWrite)
        return;
      owner->notifyLiveFeaturesChanged();
    };
    conns.append(QObject::connect(vl, &QgsVectorLayer::editCommandEnded, owner, onEditCommandEnded));
    conns.append(QObject::connect(vl, &QgsVectorLayer::afterRollBack, owner, onStateChanged));
    conns.append(QObject::connect(vl, &QgsVectorLayer::committedFeaturesAdded, owner,
                                  [onStateChanged](const QString &, const QgsFeatureList &) { onStateChanged(); }));
    conns.append(QObject::connect(vl, &QgsVectorLayer::committedGeometriesChanges, owner,
                                  [onStateChanged](const QString &, const QgsGeometryMap &) { onStateChanged(); }));
    conns.append(QObject::connect(vl, &QgsVectorLayer::committedAttributeValuesChanges, owner,
                                  [onStateChanged](const QString &, const QgsChangedAttributesMap &) { onStateChanged(); }));
    conns.append(QObject::connect(vl, &QgsVectorLayer::committedFeaturesRemoved, owner,
                                  [onStateChanged](const QString &, const QgsFeatureIds &) { onStateChanged(); }));
    if (QUndoStack *stack = vl->undoStack())
      conns.append(QObject::connect(stack, &QUndoStack::indexChanged, owner, [onStateChanged](int) { onStateChanged(); }));
    conns.append(QObject::connect(vl, &QObject::destroyed, owner, [this, isSink] {
      QPointer<QgsVectorLayer> sibling = isSink ? sourcesLayer : sinksLayer;
      if (isSink)
      {
        sinksLayer = nullptr;
        sinksLayerId.clear();
      }
      else
      {
        sourcesLayer = nullptr;
        sourcesLayerId.clear();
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

void SourceSinkNativeSession::notifyLiveFeaturesChanged()
{
  emit liveFeaturesChanged();
}

SourceSinkNativeSession::SourceSinkNativeSession(QObject *parent)
  : QObject(parent)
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

  m_impl->unitId = unitId;
  m_impl->sourcesLayerId = src->id();
  m_impl->sinksLayerId = snk->id();
  m_impl->sourcesLayer = src;
  m_impl->sinksLayer = snk;
  m_impl->canvasCtl = canvasCtl;
  m_impl->readOnly = readOnly;
  m_impl->nextSourceSeq = 0;
  m_impl->nextSinkSeq = 0;
  m_impl->watchLayer(this, src, false);
  m_impl->watchLayer(this, snk, true);
  if (readOnly)
  {
    m_impl->closeLayerEditState(src, false);
    m_impl->closeLayerEditState(snk, false);
    src->setReadOnly(true);
    snk->setReadOnly(true);
  }
  else
  {
    src->setReadOnly(false);
    snk->setReadOnly(false);
    m_impl->ensureEditable(src);
    m_impl->ensureEditable(snk);
  }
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
    // edit buffer 仍在时 QGIS 拒绝把编辑态图层锁定为只读（QgsVectorLayer::setReadOnly
    // 返回 false），硬切只会落在“会话声称只读、图层实际可写”的不一致态。因此刷盘失败
    // 时保持可写原状整体报错，编辑缓冲保留以便用户修正后重试——只读切换要么完整生效，
    // 要么不生效。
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
    m_impl->ensureEditable(m_impl->sourcesLayer);
    m_impl->ensureEditable(m_impl->sinksLayer);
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
  vl->triggerRepaint();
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
  vl->triggerRepaint();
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
  vl->triggerRepaint();
  return paleo::VoidResult::ok({});
}

paleo::VoidResult SourceSinkNativeSession::updateSourceProvenance(const QString &sourceId,
                                                                  const SourceOriginProvenance &origin)
{
  if (!isAttached() || !m_impl->ensureEditable(m_impl->sourcesLayer))
    return paleo::VoidResult::error(QStringLiteral("sourcesink.layer_not_editable"),
                                    QStringLiteral("源图层未就绪或只读"));
  QgsVectorLayer *vl = m_impl->sourcesLayer;
  const auto fidOpt = findFeatureByKey(vl, sourceId);
  if (!fidOpt)
    return paleo::VoidResult::error(QStringLiteral("sourcesink.feature_not_found"),
                                    QStringLiteral("未找到源点：%1").arg(sourceId));
  QScopedValueRollback<bool> guard(m_impl->internalWrite, true);
  vl->beginEditCommand(tr("更新源点溯源状态"));
  applyOriginChanges(vl, *fidOpt, origin);
  vl->endEditCommand();
  vl->triggerRepaint();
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
  vl->triggerRepaint();
  return paleo::VoidResult::ok({});
}

bool SourceSinkNativeSession::hasProvenanceFields() const
{
  return isAttached() && m_impl->sourcesLayer->fields().indexOf(QStringLiteral("origin_kind")) >= 0;
}

paleo::VoidResult SourceSinkNativeSession::addSinkFeature(const SinkFeature &sink)
{
  if (!isAttached() || !m_impl->ensureEditable(m_impl->sinksLayer))
    return paleo::VoidResult::error(QStringLiteral("sourcesink.layer_not_editable"),
                                    QStringLiteral("汇图层未就绪或只读"));
  const QgsGeometry geom = makeSourceSinkPolygonGeometry(sink.polygon, sink.holes);
  QVector<QgsGeometry::Error> errors;
  QgsGeometryValidator::validateGeometry(geom, errors);
  if (!errors.isEmpty())
    return paleo::VoidResult::error(QStringLiteral("sourcesink.invalid_polygon"),
                                    errors.constFirst().what());

  QgsVectorLayer *vl = m_impl->sinksLayer;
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
  vl->triggerRepaint();
  return paleo::VoidResult::ok({});
}

paleo::VoidResult SourceSinkNativeSession::removeFeature(const QString &featureId)
{
  if (!isAttached())
    return paleo::VoidResult::error(QStringLiteral("sourcesink.layer_not_editable"),
                                    QStringLiteral("源汇图层未附着"));
  auto tryRemove = [this, &featureId](QgsVectorLayer *vl) -> bool {
    if (!vl || !m_impl->ensureEditable(vl))
      return false;
    const auto fidOpt = findFeatureByKey(vl, featureId);
    if (!fidOpt)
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
    vl->triggerRepaint();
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
      QPolygonF poly;
      QVector<QPolygonF> holes;
      if (!extractPolygonRings(f.geometry(), &poly, &holes) || poly.size() < 4)
        continue;
      SinkFeature k;
      k.id = readStrAttr(f, "feature_id");
      if (k.id.isEmpty())
        k.id = QStringLiteral("snk-live-%1").arg(f.id());
      k.name = readStrAttr(f, "name");
      k.polygon = poly;
      k.holes = holes;
      k.linkId = readStrAttr(f, "link_id");
      k.note = readStrAttr(f, "note");
      k.fillColorHex = readStrAttr(f, "fill_hex");
      k.strokeColorHex = readStrAttr(f, "stroke_hex");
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
  if (!sourcesModified && !sinksModified)
  {
    if (!keepEditable)
    {
      for (QgsVectorLayer *layer : {sources, sinks})
        if (layer && layer->isEditable())
          layer->commitChanges(true); // 空提交只负责按层契约退出编辑态
    }
    return paleo::VoidResult::ok({});
  }

  const QString srcGpkg = extractGpkgFilePath(sources);
  const QString snkGpkg = extractGpkgFilePath(sinks);
  if (srcGpkg.isEmpty() || srcGpkg != snkGpkg)
  {
    return paleo::VoidResult::error(
        QStringLiteral("sourcesink.flush_transaction_unavailable"),
        QStringLiteral("源汇图层不在同一 GPKG，已拒绝写入以避免源/汇撕裂"));
  }

  QVector<QgsVectorLayer *> layersToCommit;
  if (sourcesModified)
    layersToCommit.append(sources);
  if (sinksModified)
    layersToCommit.append(sinks);

  const QString conn = QgsTransaction::connectionString(layersToCommit.constFirst()->source());
  const QString providerKey = layersToCommit.constFirst()->providerType();
  for (QgsVectorLayer *layer : layersToCommit)
  {
    if (!QgsTransaction::supportsTransaction(layer) ||
        QgsTransaction::connectionString(layer->source()) != conn || layer->providerType() != providerKey ||
        (layer->project() && layer->project()->transactionMode() == Qgis::TransactionMode::BufferedGroups))
    {
      return paleo::VoidResult::error(
          QStringLiteral("sourcesink.flush_transaction_unavailable"),
          QStringLiteral("源汇双层提交无法建立受控的同一数据库事务，已拒绝写入以避免源/汇撕裂"));
    }
  }

  // 失败时 provider 可能已经把前序成功阶段从 edit buffer 清掉；先按原始 QgsFeature
  // 全字段保存快照（含属性表新增字段及值、无几何行），数据库回滚后按快照恢复，
  // 保证用户编辑不因失败静默丢失。
  const LayerEditSnapshot beforeSources = captureLayerEditSnapshot(sources);
  const LayerEditSnapshot beforeSinks = captureLayerEditSnapshot(sinks);

  std::shared_ptr<QgsTransaction> transaction(QgsTransaction::create(conn, providerKey));
  if (!transaction)
  {
    return paleo::VoidResult::error(
        QStringLiteral("sourcesink.flush_transaction_unavailable"),
        QStringLiteral("源汇双层提交无法建立同一数据库事务，已拒绝写入以避免源/汇撕裂"));
  }

  QString errorMsg;
  QStringList commitErrors;
  bool editBuffersTouched = false;
  bool success = transaction->begin(errorMsg);
  if (!success)
    commitErrors << QStringLiteral("无法开始数据库事务：%1").arg(errorMsg);

  if (success)
  {
    for (QgsVectorLayer *layer : layersToCommit)
    {
      if (!transaction->addLayer(layer, true))
      {
        success = false;
        commitErrors << QStringLiteral("无法把图层 %1 加入数据库事务").arg(layer->name());
        break;
      }
    }
  }

  // 不使用 QgsVectorLayerEditBufferGroup：QGIS 3.44 的 group commit 在 add-features
  // 阶段没有接收 commitChangesAddFeatures 返回值，OGR 约束失败会被吞掉并继续 COMMIT。
  // 这里逐层调用 QgsVectorLayer::commitChanges(false) 以保留 allowCommit/commitErrors/
  // updateFields/updateExtents 等壳层语义，但所有 provider 写入都在同一个显式事务中；
  // 任一层失败时先 ROLLBACK，再恢复两层内存编辑快照。
  if (success)
  {
    for (QgsVectorLayer *layer : layersToCommit)
    {
      editBuffersTouched = true;
      if (!layer->commitChanges(false))
      {
        success = false;
        QStringList layerErrors = layer->commitErrors();
        if (layerErrors.isEmpty() && !layer->allowCommit())
          layerErrors << QStringLiteral("图层 %1 当前禁止提交").arg(layer->name());
        commitErrors << layerErrors;
        break;
      }
    }
  }

  if (success)
  {
    errorMsg.clear();
    if (!transaction->commit(errorMsg))
    {
      success = false;
      commitErrors << QStringLiteral("数据库事务提交失败：%1").arg(errorMsg);
    }
  }

  if (!success)
  {
    QString rollbackError;
    if (!transaction->rollback(rollbackError) && !rollbackError.isEmpty())
      commitErrors << QStringLiteral("数据库事务回滚失败：%1").arg(rollbackError);
    if (commitErrors.isEmpty())
      commitErrors << QStringLiteral("未知提交错误");

    bool sourcesRestored = true;
    bool sinksRestored = true;
    QString memoryNote = QStringLiteral("编辑尚未送入 provider，内存编辑缓冲保持原状");
    if (editBuffersTouched)
    {
      sourcesRestored = !sourcesModified || restoreLayerEditSnapshot(sources, beforeSources);
      sinksRestored = !sinksModified || restoreLayerEditSnapshot(sinks, beforeSinks);
      memoryNote = sourcesRestored && sinksRestored ? QStringLiteral("编辑缓冲已按提交前快照恢复")
                                                    : QStringLiteral("编辑缓冲恢复失败，请检查图层后重试");
    }
    return paleo::VoidResult::error(
        QStringLiteral("sourcesink.flush_failed"),
        QStringLiteral("提交源汇图层编辑失败，数据库事务已回滚，%1：%2")
            .arg(memoryNote, commitErrors.join(QStringLiteral("; "))));
  }

  if (!keepEditable)
  {
    for (QgsVectorLayer *layer : {sources, sinks})
      if (layer && layer->isEditable())
        layer->commitChanges(true); // 编辑缓冲已空；第二次调用只负责按层契约退出编辑态
  }
  for (QgsVectorLayer *vl : {sources, sinks})
    if (vl)
      vl->triggerRepaint();
  if (m_impl->canvasCtl)
  {
    if (QgsMapCanvas *c = m_impl->canvasCtl->canvasIfCreated())
      c->refresh();
  }
  return paleo::VoidResult::ok({});
}

bool SourceSinkNativeSession::canUndoSources() const
{
  return isAttached() && m_impl->sourcesLayer->undoStack() &&
         m_impl->sourcesLayer->undoStack()->canUndo();
}

bool SourceSinkNativeSession::canUndoSinks() const
{
  return isAttached() && m_impl->sinksLayer->undoStack() &&
         m_impl->sinksLayer->undoStack()->canUndo();
}

bool SourceSinkNativeSession::undoSources()
{
  if (!canUndoSources())
    return false;
  m_impl->sourcesLayer->undoStack()->undo();
  m_impl->sourcesLayer->triggerRepaint();
  return true;
}

bool SourceSinkNativeSession::undoSinks()
{
  if (!canUndoSinks())
    return false;
  m_impl->sinksLayer->undoStack()->undo();
  m_impl->sinksLayer->triggerRepaint();
  return true;
}

bool SourceSinkNativeSession::setActiveLayerForCapture(bool sinksLayer)
{
  if (!isAttached() || !m_impl->canvasCtl)
    return false;
  QgsMapCanvas *canvas = m_impl->canvasCtl->canvasIfCreated();
  if (!canvas)
    return false;
  QgsVectorLayer *target = sinksLayer ? m_impl->sinksLayer.data() : m_impl->sourcesLayer.data();
  if (!target)
    return false;
  canvas->setCurrentLayer(target);
  return true;
}

} // namespace SourceSink
