// 层：QGIS 封装
#include "qgiseditingservice.h"
#include "faciespartitioneditor.h"
#include "qgiserrors_internal.h"
#include "qgisconstrainteditsession.h"
#include <QUndoStack>
#include <QFileInfo>
#include <algorithm>

#include "../metadata/paleoprojectstore.h"

#include <qgsgeometry.h>
#include <qgsgeometryvalidator.h>
#include <qgsproject.h>
#include <qgsvectorlayer.h>
#include <qgsvectorlayereditbuffer.h>

namespace
{
using paleo::qgis_detail::setError;

  // Validation and tool gating key layers by manifest id. QgsMapLayer::id()
  // is a generated "name_uuid" and never matches. Layers instantiated by
  // QgisLayerService stamp paleoLayerId; bare test layers keep layer->id().
  QString busyKey(const QgsVectorLayer *layer)
  {
    const QString stamped = layer->customProperty(QStringLiteral("paleoLayerId")).toString();
    return stamped.isEmpty() ? layer->id() : stamped;
  }
} // namespace

// qgis/ — QgisEditingService wraps QgsVectorLayer edit sessions.
// Rules: an edit session marks the layer busy in PaleoProjectStore (tool
// gating shows "editing in progress"); commit goes through store.enqueueWrite
// (single-writer discipline, §41.2); rollback frees the layer.

QgisEditingService::QgisEditingService(PaleoProjectStore *store, QObject *parent)
  : QObject(parent)
  , m_store(store)
{
  if (m_store)
    connect(m_store, &PaleoProjectStore::readOnlyChanged, this, &QgisEditingService::availabilityChanged);
}

QgisEditingService::~QgisEditingService()
{
  const auto sessions = m_constraintSessions;
  for (auto it = sessions.cbegin(); it != sessions.cend(); ++it)
    rollbackEdit(it.key());
}

void QgisEditingService::setUndoDepth(int depth)
{
  m_undoDepth = std::clamp(depth, 1, 10000);
}

bool QgisEditingService::isConstraintLayer(const QgsVectorLayer *layer)
{
  return layer && layer->customProperty(QStringLiteral("paleoLayerId")).toString()
      .startsWith(QLatin1String("constraints."));
}

bool QgisEditingService::isExclusiveLayer(const QgsVectorLayer *layer)
{
  return isConstraintLayer(layer) || FaciesPartitionEditor::isPartition(layer);
}

void QgisEditingService::pruneSessions() const
{
  // QgsVectorLayer pointers are removed on destroyed(); guard against
  // editingStopped missed by external code paths.
  for (auto it = m_serviceSessions.begin(); it != m_serviceSessions.end(); )
  {
    QgsVectorLayer *vl = *it;
    if (!vl || !vl->isEditable())
    {
      // 非约束层服务会话已结束（外部停编辑/图层失效）：补释放本服务持有的
      // edit busy；约束层仍由约束会话收尾路径释放，避免留下悬空会话。
      if (vl && m_store && !isConstraintLayer(vl))
        m_store->releaseLayerBusy(busyKey(vl), QStringLiteral("edit"));
      it = m_serviceSessions.erase(it);
    }
    else
      ++it;
  }
}

void QgisEditingService::trackServiceSession(QgsVectorLayer *layer)
{
  if (!layer)
    return;
  m_serviceSessions.insert(layer);
  if (m_watchedSessionLayers.contains(layer))
    return;
  m_watchedSessionLayers.insert(layer);
  const QString key = busyKey(layer);
  const bool constraintLayer = isConstraintLayer(layer);
  connect(layer, &QgsVectorLayer::editingStopped, this, [this, layer, key, constraintLayer] {
    const bool hadSession = m_serviceSessions.remove(layer);
    if (hadSession && !constraintLayer && m_store)
      m_store->releaseLayerBusy(key, QStringLiteral("edit"));
  });
  connect(layer, &QObject::destroyed, this, [this, layer, key] {
    const bool hadSession = m_serviceSessions.remove(layer);
    m_watchedSessionLayers.remove(layer);
    if (hadSession && m_store)
      m_store->releaseLayerBusy(key, QStringLiteral("edit"));
  });
}

bool QgisEditingService::isServiceSession(const QgsVectorLayer *layer) const
{
  pruneSessions();
  return layer && layer->isEditable() && m_serviceSessions.contains(const_cast<QgsVectorLayer *>(layer));
}

QList<QgsVectorLayer *> QgisEditingService::activeServiceSessions() const
{
  pruneSessions();
  return m_serviceSessions.values();
}

QString QgisEditingService::availabilityError(const QgsVectorLayer *layer) const
{
  if (!m_store || m_store->isReadOnly())
    return tr("工程处于只读模式或 store 不可用");
  if (!layer || !layer->isValid() || layer->readOnly() || !layer->supportsEditing())
    return tr("图层为只读或编辑资产不可用");
  if (isConstraintLayer(layer))
  {
    const QString path = QFileInfo(layer->source().section(QLatin1Char('|'), 0, 0)).canonicalFilePath();
    const QString storePath = QFileInfo(m_store->gpkgPath()).canonicalFilePath();
    if (storePath.isEmpty() || (!m_constraintSessions.contains(const_cast<QgsVectorLayer *>(layer)) && path != storePath))
      return tr("约束编辑资产缺失或未连接到工程 store");
  }
  QString busy;
  if (!layer->isEditable() && m_store->layerBusy(busyKey(layer), &busy))
    return busy;
  return {};
}

QString QgisEditingService::pendingEditSummary(const QgsVectorLayer *layer)
{
  const auto *buffer = layer ? layer->editBuffer() : nullptr;
  if (!buffer)
    return {};
  QStringList changes;
  const auto count = [&changes](const QString &label, qsizetype value) {
    if (value > 0)
      changes << label.arg(value);
  };
  count(tr("新增 %1 个要素"), buffer->addedFeatures().size());
  count(tr("删除 %1 个要素"), buffer->deletedFeatureIds().size());
  count(tr("修改 %1 个要素的几何"), buffer->changedGeometries().size());
  count(tr("修改 %1 个要素的属性"), buffer->changedAttributeValues().size());
  count(tr("新增 %1 个字段"), buffer->addedAttributes().size());
  count(tr("删除 %1 个字段"), buffer->deletedAttributeIds().size());
  if (changes.isEmpty() && buffer->isModified())
    return tr("其他图层编辑");
  return changes.join(tr("，"));
}

bool QgisEditingService::beginEdit(QgsVectorLayer *layer, QString *error)
{
  if (!layer)
  {
    setError(error, tr("图层为空，无法开始编辑"));
    return false;
  }
  const QString unavailable = availabilityError(layer);
  if (!unavailable.isEmpty())
  {
    setError(error, unavailable);
    return false;
  }
  pruneSessions();
  if (layer->isEditable())
  {
    if (m_serviceSessions.contains(layer))
      return true; // idempotent adoption of our own session
    setError(error, isConstraintLayer(layer)
                        ? tr("约束图层正由其他会话编辑")
                        : tr("图层「%1」已在编辑中").arg(layer->id()));
    return false;
  }
  for (QgsVectorLayer *other : std::as_const(m_serviceSessions))
  {
    if (!other || other == layer || !other->isEditable())
      continue;
    if (isConstraintLayer(other))
    {
      setError(error, tr("已有约束图层处于编辑会话中，请先保存或放弃当前约束编辑"));
      return false;
    }
    if (FaciesPartitionEditor::isPartition(other))
    {
      setError(error, tr("已有相面分区图层处于编辑会话中，请先保存或放弃当前相面编辑"));
      return false;
    }
  }
  if (!m_serviceSessions.isEmpty() && isExclusiveLayer(layer))
  {
    setError(error, tr("当前已有其他图层处于编辑中，请先保存或放弃后再进入独占编辑"));
    return false;
  }
  QString busy;
  if (m_store->layerBusy(busyKey(layer), &busy))
  {
    setError(error, busy);
    return false;
  }
  layer->undoStack()->setUndoLimit(m_undoDepth);
  if (!isConstraintLayer(layer) && !layer->startEditing())
  {
    setError(error, tr("图层「%1」无法进入编辑").arg(layer->id()));
    return false;
  }

  if (isConstraintLayer(layer))
  {
    auto session = std::make_shared<QgisConstraintEditSession>(layer, m_store,
        [this](const QString &reason) { emit editFailed(reason); });
    QString reason;
    if (!session->initialize(&reason))
    {
      layer->rollBack();
      setError(error, reason);
      return false;
    }
    m_constraintSessions.insert(layer, session);
    // G05：约束保存成功 → 转发层位与变化约束 id，供下游影响分析消费。
    connect(session.get(), &QgisConstraintEditSession::constraintsSaved, this,
            &QgisEditingService::constraintsSaved);
    const QString key = busyKey(layer);
    const QString id = layer->id();
    m_constraintLifetimeConnections.insert(layer, connect(layer, &QObject::destroyed, this, [this, layer, key, id] {
      m_constraintLifetimeConnections.remove(layer);
      const bool hadSession = m_constraintSessions.remove(layer) > 0;
      if (hadSession && m_store)
      {
        m_store->releaseLayerBusy(key, QStringLiteral("edit")); // L-02：只摘自己，不连任务持有一并抹
        // B7：会话里已落盘的编辑随图层移除保留（见 QgisConstraintEditSession）。
        emit editCommitted(id);
      }
    }));
  }
  trackServiceSession(layer);
  m_store->markLayerBusy(busyKey(layer), QStringLiteral("edit"), tr("正在编辑"));
  emit editStarted(layer->id());
  return true;
}

bool QgisEditingService::commitEdit(QgsVectorLayer *layer, QString *error)
{
  if (!layer)
  {
    setError(error, tr("图层为空，无法保存编辑"));
    return false;
  }

  if (!m_store)
  {
    setError(error, tr("编辑 store 已不可用"));
    return false;
  }
  if (auto session = m_constraintSessions.value(layer))
  {
    QString reason;
    if (!session->finish(true, &reason))
    {
      setError(error, reason);
      return false;
    }
    disconnect(m_constraintLifetimeConnections.take(layer));
    m_constraintSessions.remove(layer);
    m_serviceSessions.remove(layer);
    m_store->releaseLayerBusy(busyKey(layer), QStringLiteral("edit")); // L-02
    emit editCommitted(layer->id());
    return true;
  }

  // §41.2 single-writer discipline: the provider flush runs inside the store's
  // serialized write queue, never directly.
  const PaleoProjectStore::WriteResult res = m_store->enqueueWrite(
    [layer]() -> PaleoProjectStore::WriteResult
    {
      if (!layer->isEditable())
        return {false, QObject::tr("图层「%1」没有进行中的编辑").arg(layer->id())};
      if (!layer->commitChanges()) {
        const auto detail = layer->property("paleoEditSaveError").toString();
        return {false, detail.isEmpty() ? QObject::tr("图层「%1」保存编辑失败").arg(layer->id()) : detail};
      }
      return {true, QString()};
    });

  // 真失败仍保留活编辑会话供重试/回滚；只清无编辑态的 edit 所有者标记，
  // 不释放处理任务的 busy。layerBusy 的公开格式固定为 "taskId — reason"。
  QString busy;
  const bool orphanEdit = !layer->isEditable() && m_store->layerBusy(busyKey(layer), &busy)
      && busy.startsWith(QStringLiteral("edit — "));
  if (res.ok || orphanEdit)
    m_store->releaseLayerBusy(busyKey(layer), QStringLiteral("edit")); // L-02
  if (res.ok || !layer->isEditable())
    m_serviceSessions.remove(layer);

  if (!res.ok)
  {
    setError(error, res.error);
    return false;
  }
  emit editCommitted(layer->id());
  return true;
}

bool QgisEditingService::releaseCommittedEdit(QgsVectorLayer *layer)
{
  if (!layer || !layer->isEditable())
    return true;
  if (m_constraintSessions.contains(layer) || layer->isModified())
    return false;
  const bool managed = m_serviceSessions.contains(layer);
  if (!layer->commitChanges(true))
    return false;
  m_serviceSessions.remove(layer);
  if (managed)
  {
    if (m_store)
      m_store->releaseLayerBusy(busyKey(layer), QStringLiteral("edit"));
    emit editCommitted(layer->id());
  }
  return true;
}

bool QgisEditingService::rollbackEdit(QgsVectorLayer *layer)
{
  if (!layer)
    return false;

  QString error;
  auto session = m_constraintSessions.value(layer);
  const bool ok = session ? session->finish(false, &error) : layer->rollBack();
  if (ok)
  {
    disconnect(m_constraintLifetimeConnections.take(layer));
    m_constraintSessions.remove(layer);
    m_serviceSessions.remove(layer);
    if (m_store)
      m_store->releaseLayerBusy(busyKey(layer), QStringLiteral("edit")); // L-02
  }
  else if (!error.isEmpty())
    emit editFailed(error);
  if (ok)
    emit editRolledBack(layer->id());
  return ok;
}

bool QgisEditingService::isEditing(QgsVectorLayer *layer) const
{
  return layer && layer->isEditable();
}

QString QgisEditingService::geometryCommitError( const QgsGeometry &geometry,
                                                 const QString &what )
{
  if ( geometry.isNull() )
    return tr( "%1 is empty" ).arg( what );
  // 原生验证器（QgisInternal 引擎，与 QGIS app 的「检查几何有效性」同源）。
  // 空几何（如点要素未成形前的空 QgsGeometry）在 native 语义里不是非法——
  // isNull 已在上面如实体指认；这里只管拓扑违例。
  QVector<QgsGeometry::Error> errors;
  QgsGeometryValidator::validateGeometry( geometry, errors );
  if ( errors.isEmpty() )
    return QString();
  const QgsGeometry::Error &first = errors.constFirst();
  QString where;
  const QgsPointXY w = first.where();
  if ( !std::isnan( w.x() ) )
    where = tr( " at (%1, %2)" ).arg( w.x(), 0, 'f', 2 ).arg( w.y(), 0, 'f', 2 );
  return tr( "%1 is invalid: %2%3" ).arg( what, first.what(), where );
}

QString QgisEditingService::applyAvoidIntersections(QgsProject *project,
                                                    QgsVectorLayer *targetLayer,
                                                    QgsGeometry *geometry,
                                                    const QSet<qint64> &ignoreFeatureIds)
{
  if (!project || !targetLayer || !geometry || geometry->isNull() ||
      geometry->type() != Qgis::GeometryType::Polygon)
    return QString();

  const Qgis::AvoidIntersectionsMode mode = project->avoidIntersectionsMode();
  if (mode == Qgis::AvoidIntersectionsMode::AllowIntersections)
    return QString();

  QList<QgsVectorLayer *> layers;
  if (mode == Qgis::AvoidIntersectionsMode::AvoidIntersectionsCurrentLayer)
    layers.append(targetLayer);
  else
    layers = project->avoidIntersectionsLayers();
  if (layers.isEmpty())
    return QString();

  QHash<QgsVectorLayer *, QSet<QgsFeatureId>> ignore;
  if (!ignoreFeatureIds.isEmpty())
  {
    QSet<QgsFeatureId> fids;
    for (qint64 id : ignoreFeatureIds)
      fids.insert(id);
    ignore.insert(targetLayer, fids);
  }

  const Qgis::GeometryOperationResult res = geometry->avoidIntersectionsV2(layers, ignore);
  if (res == Qgis::GeometryOperationResult::InvalidBaseGeometry)
    return tr("与存在无效几何的要素相交，无法自动裁切重叠，请先修复已有几何");
  if (res == Qgis::GeometryOperationResult::GeometryTypeHasChanged)
    return tr("新绘制的面被已有面完全覆盖，裁切后几何为空");
  if (res == Qgis::GeometryOperationResult::Success ||
      res == Qgis::GeometryOperationResult::NothingHappened)
  {
    if (geometry->isEmpty())
      return tr("新绘制的面被已有面完全覆盖，裁切后几何为空");
    return QString();
  }
  return tr("执行避免重叠裁切失败");
}

bool QgisEditingService::rollbackEditById(const QString &layerId)
{
  if (layerId.isEmpty())
    return true;
  auto *vl = qobject_cast<QgsVectorLayer *>(QgsProject::instance()->mapLayer(layerId));
  if (!vl || !vl->isEditable())
    return true;
  return rollbackEdit(vl);
}

bool QgisEditingService::rollbackUnmanagedById(const QString &layerId)
{
  if (layerId.isEmpty())
    return true;
  auto *vl = qobject_cast<QgsVectorLayer *>(QgsProject::instance()->mapLayer(layerId));
  if (!vl || !vl->isEditable())
    return true;
  return vl->rollBack();
}
