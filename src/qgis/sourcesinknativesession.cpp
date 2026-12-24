// 层：QGIS 封装
#include "sourcesinknativesession.h"

#include "qgiscanvascontroller.h"

#include <QPointer>
#include <QScopedValueRollback>
#include <QUndoStack>
#include <cmath>
#include <limits>
#include <optional>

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

void setFieldIfPresent(QgsFeature &f, const char *name, const QVariant &val)
{
  const int idx = f.fields().indexOf(QLatin1String(name));
  if (idx >= 0)
    f.setAttribute(idx, val);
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

void applyOriginToFeature(QgsFeature &feat, const SourceOriginProvenance &o)
{
  setFieldIfPresent(feat, "origin_kind", originKindToString(o.kind));
  setFieldIfPresent(feat, "origin_section_id", o.sectionId);
  setFieldIfPresent(feat, "origin_section_title", o.sectionTitle);
  setFieldIfPresent(feat, "origin_marker_id", o.markerId);
  setFieldIfPresent(feat, "origin_marker_label", o.markerLabel);
  setFieldIfPresent(feat, "origin_twt_ms", optionalDoubleVar(o.twtMs));
  setFieldIfPresent(feat, "origin_depth_m", optionalDoubleVar(o.depthM));
  setFieldIfPresent(feat, "origin_horizon", o.horizonName);
  setFieldIfPresent(feat, "origin_stale", o.originStale ? 1 : 0);
  setFieldIfPresent(feat, "origin_stale_reason", o.staleReason);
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

QPolygonF extractExteriorPolygon(const QgsGeometry &geom)
{
  QPolygonF out;
  if (geom.isNull() || geom.isEmpty() || geom.type() != Qgis::GeometryType::Polygon)
    return out;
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
    return out;
  for (const QgsPointXY &pt : poly.first())
    out.append(QPointF(pt.x(), pt.y()));
  return closedRing(out);
}

QgsGeometry makePolygonGeometry(const QPolygonF &rawPoly)
{
  const QPolygonF ring = closedRing(rawPoly);
  QgsPolylineXY pts;
  pts.reserve(ring.size());
  for (const QPointF &p : ring)
    pts.append(QgsPointXY(p.x(), p.y()));
  return QgsGeometry::fromPolygonXY({pts});
}

void stampMissingExternalMetadata(QgsVectorLayer *vl, bool isSink)
{
  if (!vl || !vl->isEditable())
    return;
  const int idIdx = vl->fields().indexOf(QStringLiteral("feature_id"));
  const int nameIdx = vl->fields().indexOf(QStringLiteral("name"));
  if (idIdx < 0)
    return;
  QgsFeatureIterator it = vl->getFeatures();
  QgsFeature f;
  int seq = static_cast<int>(vl->featureCount()) + 1;
  while (it.nextFeature(f))
  {
    if (!f.attribute(idIdx).toString().trimmed().isEmpty())
      continue;
    const QString genId = QStringLiteral("%1-live-%2")
                              .arg(isSink ? QStringLiteral("snk") : QStringLiteral("src"))
                              .arg(f.id() >= 0 ? QString::number(f.id()) : QString::number(seq++));
    vl->changeAttributeValue(f.id(), idIdx, genId);
    if (nameIdx >= 0 && f.attribute(nameIdx).toString().trimmed().isEmpty())
      vl->changeAttributeValue(f.id(), nameIdx,
                               isSink ? QObject::tr("汇 %1").arg(seq) : QObject::tr("源 %1").arg(seq));
  }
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

  void watchLayer(SourceSinkNativeSession *owner, QgsVectorLayer *vl, bool isSink)
  {
    if (!vl)
      return;
    auto onChanged = [owner, this, vl, isSink] {
      if (internalWrite)
        return;
      {
        QScopedValueRollback<bool> guard(internalWrite, true);
        stampMissingExternalMetadata(vl, isSink);
      }
      emit owner->liveFeaturesChanged();
    };
    conns.append(QObject::connect(vl, &QgsVectorLayer::editCommandEnded, owner, onChanged));
    conns.append(QObject::connect(vl, &QgsVectorLayer::afterRollBack, owner, onChanged));
    conns.append(QObject::connect(vl, &QgsVectorLayer::committedFeaturesAdded, owner,
                                  [onChanged](const QString &, const QgsFeatureList &) { onChanged(); }));
    conns.append(QObject::connect(vl, &QgsVectorLayer::committedGeometriesChanges, owner,
                                  [onChanged](const QString &, const QgsGeometryMap &) { onChanged(); }));
    conns.append(QObject::connect(vl, &QgsVectorLayer::committedAttributeValuesChanges, owner,
                                  [onChanged](const QString &, const QgsChangedAttributesMap &) { onChanged(); }));
    conns.append(QObject::connect(vl, &QgsVectorLayer::committedFeaturesRemoved, owner,
                                  [onChanged](const QString &, const QgsFeatureIds &) { onChanged(); }));
    if (QUndoStack *stack = vl->undoStack())
      conns.append(QObject::connect(stack, &QUndoStack::indexChanged, owner, [onChanged](int) { onChanged(); }));
    conns.append(QObject::connect(vl, &QObject::destroyed, owner, [this, isSink] {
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
    }));
  }
};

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
  m_impl->watchLayer(this, src, false);
  m_impl->watchLayer(this, snk, true);
  if (!readOnly)
  {
    m_impl->ensureEditable(src);
    m_impl->ensureEditable(snk);
  }
  return true;
}

void SourceSinkNativeSession::detach(bool flushBeforeDetach)
{
  if (!m_impl)
    return;
  if (flushBeforeDetach && !m_impl->readOnly)
    (void)flushToGpkg(false);
  m_impl->clearConnections();
  m_impl->sourcesLayer = nullptr;
  m_impl->sinksLayer = nullptr;
  m_impl->sourcesLayerId.clear();
  m_impl->sinksLayerId.clear();
  m_impl->unitId.clear();
  m_impl->canvasCtl = nullptr;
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

void SourceSinkNativeSession::setReadOnly(bool readOnly)
{
  if (!m_impl)
    return;
  m_impl->readOnly = readOnly;
  if (!isAttached())
    return;
  if (readOnly)
  {
    QScopedValueRollback<bool> guard(m_impl->internalWrite, true);
    if (m_impl->sourcesLayer->isEditable() && !m_impl->sourcesLayer->isModified())
      m_impl->sourcesLayer->rollBack();
    if (m_impl->sinksLayer->isEditable() && !m_impl->sinksLayer->isModified())
      m_impl->sinksLayer->rollBack();
  }
  else
  {
    m_impl->ensureEditable(m_impl->sourcesLayer);
    m_impl->ensureEditable(m_impl->sinksLayer);
  }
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
  QgsFeature feat(vl->fields());
  setFieldIfPresent(feat, "feature_id", source.id);
  setFieldIfPresent(feat, "name", source.name);
  setFieldIfPresent(feat, "azimuthDeg", normalizeAzimuthDeg(source.azimuthDeg));
  setFieldIfPresent(feat, "link_id", source.linkId);
  setFieldIfPresent(feat, "note", source.note);
  setFieldIfPresent(feat, "color_hex", source.colorHex);
  applyOriginToFeature(feat, source.origin);
  feat.setGeometry(QgsGeometry::fromPointXY(QgsPointXY(source.point.x(), source.point.y())));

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
  const QgsGeometry geom = makePolygonGeometry(sink.polygon);
  QVector<QgsGeometry::Error> errors;
  QgsGeometryValidator::validateGeometry(geom, errors);
  if (!errors.isEmpty())
    return paleo::VoidResult::error(QStringLiteral("sourcesink.invalid_polygon"),
                                    errors.constFirst().what());

  QgsVectorLayer *vl = m_impl->sinksLayer;
  QgsFeature feat(vl->fields());
  setFieldIfPresent(feat, "feature_id", sink.id);
  setFieldIfPresent(feat, "name", sink.name);
  setFieldIfPresent(feat, "link_id", sink.linkId);
  setFieldIfPresent(feat, "note", sink.note);
  setFieldIfPresent(feat, "fill_hex", sink.fillColorHex);
  setFieldIfPresent(feat, "stroke_hex", sink.strokeColorHex);
  feat.setGeometry(geom);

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
      const QPolygonF poly = extractExteriorPolygon(f.geometry());
      if (poly.size() < 4)
        continue;
      SinkFeature k;
      k.id = readStrAttr(f, "feature_id");
      if (k.id.isEmpty())
        k.id = QStringLiteral("snk-live-%1").arg(f.id());
      k.name = readStrAttr(f, "name");
      k.polygon = poly;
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
  QScopedValueRollback<bool> guard(m_impl->internalWrite, true);
  auto flushOne = [this, keepEditable](QgsVectorLayer *vl) -> paleo::VoidResult {
    if (!vl || !vl->isEditable())
      return paleo::VoidResult::ok({});
    if (!vl->commitChanges(!keepEditable))
    {
      return paleo::VoidResult::error(
          QStringLiteral("sourcesink.flush_failed"),
          QStringLiteral("提交源汇图层编辑失败：%1").arg(vl->commitErrors().join(QStringLiteral("; "))));
    }
    if (keepEditable && !m_impl->readOnly && !vl->isEditable())
      vl->startEditing();
    vl->triggerRepaint();
    return paleo::VoidResult::ok({});
  };
  const paleo::VoidResult r1 = flushOne(m_impl->sourcesLayer);
  if (!r1)
    return r1;
  const paleo::VoidResult r2 = flushOne(m_impl->sinksLayer);
  if (!r2)
    return r2;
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
