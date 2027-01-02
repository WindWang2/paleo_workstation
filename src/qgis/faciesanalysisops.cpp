// 层：QGIS 封装
#include "faciesanalysisops.h"

#include "../domain/faciesconsistency.h"
#include "evidencemapiface.h"
#include "qgislayerservice.h"
#include "qgisprojectservice.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QPointer>

#include <cmath>
#include <memory>

#include <qgscoordinatereferencesystem.h>
#include <qgscoordinatetransform.h>
#include <qgsexception.h>
#include <qgsfeature.h>
#include <qgsfeatureiterator.h>
#include <qgsfeaturerequest.h>
#include <qgsfield.h>
#include <qgsgeometry.h>
#include <qgslayertree.h>
#include <qgspointxy.h>
#include <qgsproject.h>
#include <qgsrasterdataprovider.h>
#include <qgsrasterlayer.h>
#include <qgsrectangle.h>
#include <qgsvectorfilewriter.h>
#include <qgsvectorlayer.h>
#include <qgsvectorlayerfeatureiterator.h>

namespace paleo::qgis {
namespace {

void setErr(QString *error, const QString &text) {
  if (error) {
    *error = text;
  }
}

void revealLayerInTree(QgisProjectService *project, QgsMapLayer *layer) {
  if (project && project->project() && layer) {
    if (auto *node = project->project()->layerTreeRoot()->findLayer(layer->id())) {
      node->setItemVisibilityChecked(true);
    }
  }
}

} // namespace

paleo::VoidResult writeDraftFaciesGpkg(const QString &path,
                                       const QString &crsWkt,
                                       const QVector<DraftFaciesPolygonRow> &rows) {
  QString errorText;
  QString *const error = &errorText;
  const QVariantMap ctx{{QStringLiteral("operation"), QStringLiteral("writeDraftFaciesGpkg")}};
  QgsVectorLayer layer(QStringLiteral("Polygon"),
                       QStringLiteral("facies_draft"),
                       QStringLiteral("memory"));
  if (!layer.isValid()) {
    setErr(error, QCoreApplication::translate("FaciesMappingWorkflow", "草稿相图内存图层无法创建"));
    return paleo::VoidResult::error(QStringLiteral("mapping_layer_unavailable"), errorText, ctx);
  }
  if (!crsWkt.isEmpty()) {
    const QgsCoordinateReferenceSystem crs = QgsCoordinateReferenceSystem::fromWkt(crsWkt);
    if (crs.isValid()) {
      layer.setCrs(crs);
    }
  }
  layer.startEditing();
  const QList<QPair<QString, QMetaType::Type>> fields = {
      {QStringLiteral("region_id"), QMetaType::Type::QString},
      {QStringLiteral("facies_code"), QMetaType::Type::Int},
      {QStringLiteral("confidence"), QMetaType::Type::Double},
      {QStringLiteral("constraint_inherited"), QMetaType::Type::Int},
      {QStringLiteral("area_m2"), QMetaType::Type::Double},
      {QStringLiteral("contour_evidence"), QMetaType::Type::QString},
      {QStringLiteral("constraint_evidence"), QMetaType::Type::QString},
      {QStringLiteral("sources"), QMetaType::Type::QString},
      {QStringLiteral("vote_count"), QMetaType::Type::Int},
  };
  for (const auto &[name, type] : fields) {
    if (!layer.addAttribute(QgsField(name, type))) {
      setErr(error, QCoreApplication::translate("FaciesMappingWorkflow", "草稿相图字段创建失败：%1").arg(name));
      return paleo::VoidResult::error(QStringLiteral("mapping_edit_failed"), errorText, ctx);
    }
  }
  layer.updateFields();

  for (const DraftFaciesPolygonRow &row : rows) {
    QgsFeature feature(layer.fields());
    QgsPolygonXY polygon;
    for (const QVector<QPointF> &ringPts : row.rings) {
      QVector<QgsPointXY> ring;
      ring.reserve(ringPts.size());
      for (const QPointF &pt : ringPts) {
        ring << QgsPointXY(pt.x(), pt.y());
      }
      polygon << ring;
    }
    feature.setGeometry(QgsGeometry::fromPolygonXY(polygon));
    feature.setAttribute(QStringLiteral("region_id"), row.regionId);
    feature.setAttribute(QStringLiteral("facies_code"), row.faciesCode);
    feature.setAttribute(QStringLiteral("confidence"), row.confidence);
    feature.setAttribute(QStringLiteral("constraint_inherited"), row.constraintInherited);
    feature.setAttribute(QStringLiteral("area_m2"), row.areaM2);
    feature.setAttribute(QStringLiteral("contour_evidence"), row.contourEvidence);
    feature.setAttribute(QStringLiteral("constraint_evidence"), row.constraintEvidence);
    feature.setAttribute(QStringLiteral("sources"), row.sources);
    feature.setAttribute(QStringLiteral("vote_count"), row.voteCount);
    if (!layer.addFeature(feature)) {
      setErr(error, QCoreApplication::translate("FaciesMappingWorkflow", "草稿相图要素写入失败：%1").arg(row.regionId));
      return paleo::VoidResult::error(QStringLiteral("mapping_edit_failed"), errorText, ctx);
    }
  }
  if (!layer.commitChanges()) {
    setErr(error, QCoreApplication::translate("FaciesMappingWorkflow", "草稿相图内存图层提交失败"));
    return paleo::VoidResult::error(QStringLiteral("mapping_edit_failed"), errorText, ctx);
  }

  QgsVectorFileWriter::SaveVectorOptions options;
  options.driverName = QStringLiteral("GPKG");
  options.layerName = QStringLiteral("facies_draft");
  options.fileEncoding = QStringLiteral("UTF-8");
  options.actionOnExistingFile = QgsVectorFileWriter::CreateOrOverwriteFile;
  if (QgsVectorFileWriter::writeAsVectorFormatV3(
          &layer, path, QgsCoordinateTransformContext(), options, error) !=
      QgsVectorFileWriter::NoError) {
    return paleo::VoidResult::error(QStringLiteral("mapping_io_failed"), errorText, ctx);
  }
  return paleo::VoidResult::ok(paleo::Unit{});
}

QVector<QVector<QVector<QPointF>>> parsePolygonWktWithHoles(const QString &wkt) {
  const QgsGeometry geometry = QgsGeometry::fromWkt(wkt);
  if (geometry.isNull() || geometry.type() != Qgis::GeometryType::Polygon) {
    return {};
  }
  const QVector<QgsPolygonXY> parts =
      geometry.isMultipart() ? geometry.asMultiPolygon() : QVector<QgsPolygonXY>{geometry.asPolygon()};
  QVector<QVector<QVector<QPointF>>> out;
  out.reserve(parts.size());
  for (const QgsPolygonXY &part : parts) {
    if (part.isEmpty() || part.first().size() < 3) {
      continue;
    }
    QVector<QVector<QPointF>> rings;
    rings.reserve(part.size());
    for (const QgsPolylineXY &srcRing : part) {
      QVector<QPointF> dstRing;
      dstRing.reserve(srcRing.size());
      for (const QgsPointXY &pt : srcRing) {
        dstRing.append(pt.toQPointF());
      }
      rings.append(std::move(dstRing));
    }
    out.append(std::move(rings));
  }
  return out;
}

paleo::Result<ConsistencyComputeFn> prepareFaciesConsistencyCompute(
    QgisLayerService *layers,
    QgisProjectService *project,
    const QString &wellId,
    const QString &seismicId,
    const QVariantList &schema,
    const QVariantMap &metadata,
    const std::function<QVariantMap(const QVector<paleo::facies::ConsistencySample> &samples,
                                    const QVariantList &schema)> &buildReport) {
  QString errorText;
  QString *const error = &errorText;
  const QVariantMap ctx{{QStringLiteral("operation"), QStringLiteral("prepareFaciesConsistencyCompute")}};
  auto *wells = layers ? qobject_cast<QgsVectorLayer *>(layers->instantiate(wellId, error)) : nullptr;
  auto *seismic = layers ? layers->instantiate(seismicId, error) : nullptr;
  if (!wells || !seismic) {
    return paleo::Result<ConsistencyComputeFn>::error(
        QStringLiteral("mapping_layer_unavailable"), errorText, ctx);
  }
  if (!wells->crs().isValid() || !seismic->crs().isValid()) {
    return paleo::Result<ConsistencyComputeFn>::error(
        QStringLiteral("mapping_operation_failed"),
        QCoreApplication::translate("MappingWorkbench", "井点或地震相图层坐标系无效，无法进行相一致性比对"), ctx);
  }
  QgsCoordinateTransform toSeismic(
      wells->crs(), seismic->crs(),
      project && project->project() ? project->project()->transformContext()
                                    : QgsProject::instance()->transformContext());
  if (!toSeismic.isValid()) {
    return paleo::Result<ConsistencyComputeFn>::error(
        QStringLiteral("mapping_operation_failed"),
        QCoreApplication::translate("MappingWorkbench", "无法建立井点与地震相图层的坐标转换"), ctx);
  }
  auto *rasterLayer = qobject_cast<QgsRasterLayer *>(seismic);
  auto *polygons = qobject_cast<QgsVectorLayer *>(seismic);
  if (polygons && polygons->fields().indexOf("facies_code") < 0) {
    return paleo::Result<ConsistencyComputeFn>::error(
        QStringLiteral("mapping_invalid_argument"),
        QCoreApplication::translate("MappingWorkbench", "地震相矢量缺少 facies_code 相编码字段"), ctx);
  }
  auto wellSource = std::make_shared<QgsVectorLayerFeatureSource>(wells);
  auto polygonSource = polygons ? std::make_shared<QgsVectorLayerFeatureSource>(polygons) : nullptr;
  const QString rasterUri = rasterLayer ? rasterLayer->source() : QString();
  const auto rasterCrs = seismic->crs();
  const qint64 total = wells->featureCount();
  ConsistencyComputeFn fn = [wellSource, polygonSource, rasterUri, rasterCrs, toSeismic, schema, metadata,
                             total, buildReport, ctx](const std::function<bool()> &cancel,
                                                      const std::function<void(int)> &progress) mutable
      -> paleo::Result<QVariantMap> {
    std::unique_ptr<QgsRasterLayer> raster;
    if (!rasterUri.isEmpty()) {
      raster = std::make_unique<QgsRasterLayer>(rasterUri, "consistency", "gdal");
      if (!raster->isValid()) {
        return paleo::Result<QVariantMap>::error(
            QStringLiteral("mapping_operation_failed"),
            QCoreApplication::translate("MappingWorkbench", "无法读取地震相栅格"), ctx);
      }
      raster->setCrs(rasterCrs);
    }
    QgsRasterDataProvider *rasterProvider = raster ? raster->dataProvider() : nullptr;
    const bool hasSourceNoData = rasterProvider && rasterProvider->sourceHasNoDataValue(1) &&
                                 rasterProvider->useSourceNoDataValue(1);
    const double sourceNoData = hasSourceNoData ? rasterProvider->sourceNoDataValue(1) : 0.0;
    const QgsRasterRangeList userNoData =
        rasterProvider ? rasterProvider->userNoDataValues(1) : QgsRasterRangeList();
    QVector<paleo::facies::ConsistencySample> samples;
    QgsFeatureIterator it = wellSource->getFeatures();
    QgsFeature f;
    qint64 done = 0;
    while (it.nextFeature(f)) {
      if (cancel && cancel()) {
        return paleo::Result<QVariantMap>::error(
            QStringLiteral("mapping_operation_failed"),
            QCoreApplication::translate("MappingWorkbench", "已取消"), ctx);
      }
      if (progress && (++done % 32 == 0 || done == total)) {
        progress(total > 0 ? int(95 * done / total) : 0);
      }
      paleo::facies::ConsistencySample s;
      s.wellId = f.attribute("id").toString();
      s.wellName = wellSource->fields().indexOf("name") >= 0
                       ? f.attribute("name").toString()
                       : s.wellId;
      if (s.wellName.isEmpty()) {
        s.wellName = s.wellId;
      }
      bool ok = false;
      const int code = f.attribute("facies_code").toInt(&ok);
      if (ok && !f.attribute("facies_code").isNull()) {
        s.wellCode = code;
      }
      if (!f.hasGeometry()) {
        samples << s;
        continue;
      }
      QgsPointXY pt = f.geometry().centroid().asPoint();
      s.x = pt.x();
      s.y = pt.y();
      try {
        if (!toSeismic.isShortCircuited()) {
          pt = toSeismic.transform(pt);
        }
      } catch (const QgsCsException &) {
        return paleo::Result<QVariantMap>::error(
            QStringLiteral("mapping_operation_failed"),
            QCoreApplication::translate("MappingWorkbench", "井点坐标转换到地震相图层失败"), ctx);
      }
      if (!std::isfinite(pt.x()) || !std::isfinite(pt.y())) {
        return paleo::Result<QVariantMap>::error(
            QStringLiteral("mapping_operation_failed"),
            QCoreApplication::translate("MappingWorkbench", "井点坐标转换结果无效"), ctx);
      }
      if (rasterProvider) {
        bool valid = false;
        const double v = rasterProvider->sample(pt, 1, &valid);
        // sample() 的 ok 只承诺越界/band 非法，nodata 像元仍返回哨兵且
        // ok=true；需按源 nodata 与用户 nodata 区间自行屏蔽（与
        // composeattribution/previewrasteranalysis 同口径）。
        const bool noData = (hasSourceNoData && v == sourceNoData) ||
                            QgsRasterRange::contains(v, userNoData);
        if (valid && std::isfinite(v) && !noData) {
          s.seismicCode = static_cast<int>(std::lround(v));
        }
      } else if (polygonSource) {
        QgsFeatureRequest req;
        req.setFilterRect(QgsRectangle(pt.x(), pt.y(), pt.x(), pt.y()));
        QgsFeatureIterator pit = polygonSource->getFeatures(req);
        QgsFeature pf;
        const QgsGeometry probe = QgsGeometry::fromPointXY(pt);
        while (pit.nextFeature(pf)) {
          if (cancel && cancel()) {
            return paleo::Result<QVariantMap>::error(
                QStringLiteral("mapping_operation_failed"), QString(), ctx);
          }
          if (!pf.hasGeometry() || !pf.geometry().intersects(probe)) {
            continue;
          }
          bool cok = false;
          const int c = pf.attribute("facies_code").toInt(&cok);
          if (cok && !pf.attribute("facies_code").isNull()) {
            s.seismicCode = c;
            break;
          }
        }
      }
      samples << s;
    }
    if (samples.isEmpty()) {
      return paleo::Result<QVariantMap>::error(
          QStringLiteral("mapping_operation_failed"),
          QCoreApplication::translate("MappingWorkbench", "测井相结果没有井点"), ctx);
    }
    QVariantMap out = buildReport ? buildReport(samples, schema) : QVariantMap{};
    for (auto itMeta = metadata.cbegin(); itMeta != metadata.cend(); ++itMeta) {
      out.insert(itMeta.key(), itMeta.value());
    }
    out.insert("created_at", QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    return paleo::Result<QVariantMap>::ok(out);
  };
  return paleo::Result<ConsistencyComputeFn>::ok(fn);
}

bool writeProjectEntry(QgisProjectService *project,
                       const QString &scope,
                       const QString &key,
                       const QString &value) {
  if (!project || !project->project()) {
    return false;
  }
  return project->project()->writeEntry(scope, key, value);
}

QString readProjectEntry(QgisProjectService *project,
                         const QString &scope,
                         const QString &key) {
  if (!project || !project->project()) {
    return {};
  }
  return project->project()->readEntry(scope, key);
}

void observeFaciesLayerSelection(QgisLayerService *layers,
                                 const QString &layerId,
                                 QObject *owner,
                                 const std::function<void()> &onSelectionChanged,
                                 const std::function<void()> &onDestroyed) {
  if (!layers || !owner) {
    return;
  }
  auto *layer = qobject_cast<QgsVectorLayer *>(layers->layer(layerId));
  if (!layer || layer->fields().indexOf("facies_code") < 0) {
    return;
  }
  const auto key = QStringLiteral("evidenceObserver:%1").arg(quintptr(owner));
  if (layer->property(key.toUtf8().constData()).toBool()) {
    return;
  }
  layer->setProperty(key.toUtf8().constData(), true);
  if (onSelectionChanged) {
    QObject::connect(layer, &QgsVectorLayer::selectionChanged, owner, onSelectionChanged);
  }
  if (onDestroyed) {
    QPointer<QgisLayerService> layersPtr(layers);
    QObject::connect(layer, &QgsVectorLayer::destroyed, owner, [layersPtr, layerId, layer, onDestroyed] {
      if (layersPtr && layersPtr->layer(layerId) && layersPtr->layer(layerId) != layer) {
        return;
      }
      onDestroyed();
    });
  }
}

void bindEvidenceLayer(EvidenceMapPresenter *adapter,
                       QgisLayerService *layers,
                       const QString &layerId) {
  if (!adapter) {
    return;
  }
  adapter->bindLayerObject(layers ? qobject_cast<QgsVectorLayer *>(layers->layer(layerId)) : nullptr);
}

paleo::VoidResult resolveAndShowEvidenceTarget(EvidenceMapPresenter *primary,
                                               QgisLayerService *layers,
                                               const QString &layerId,
                                               const QString &featureUid,
                                               bool showOnMap,
                                               bool *hasVectorLayerOut,
                                               bool *missingFeatureOut,
                                               qint64 *featureIdOut) {
  const QVariantMap ctx{{QStringLiteral("operation"), QStringLiteral("resolveAndShowEvidenceTarget")}};
  QString errorText;
  QString *const error = &errorText;
  if (hasVectorLayerOut) *hasVectorLayerOut = false;
  if (missingFeatureOut) *missingFeatureOut = false;
  if (featureIdOut) *featureIdOut = -1;
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->layer(layerId)) : nullptr;
  if (!layer || featureUid.isEmpty()) {
    if (primary) primary->clear();
    if (hasVectorLayerOut) *hasVectorLayerOut = (layer != nullptr);
    return paleo::VoidResult::ok(paleo::Unit{});
  }
  if (hasVectorLayerOut) *hasVectorLayerOut = true;
  if (!primary) {
    return paleo::VoidResult::ok(paleo::Unit{});
  }
  primary->bindLayerObject(layer);
  const auto fidRes = primary->findFeatureId(featureUid);
  if (!fidRes) {
    primary->clear();
    if (missingFeatureOut) *missingFeatureOut = true;
    return paleo::VoidResult::error(QStringLiteral("mapping_operation_failed"), fidRes.message(), ctx);
  }
  if (featureIdOut) *featureIdOut = fidRes.value();
  if (showOnMap) {
    if (const auto r = primary->presentFeature(featureUid, false); !r)
      return paleo::VoidResult::error(QStringLiteral("mapping_operation_failed"), r.message(), ctx);
  }
  return paleo::VoidResult::ok(paleo::Unit{});
}

paleo::VoidResult revealAndShowEvidenceSource(QgisProjectService *project,
                                              QgisLayerService *layers,
                                              EvidenceMapPresenter *source,
                                              const QString &layerId,
                                              const QString &featureUid,
                                              bool locate) {
  const QVariantMap ctx{{QStringLiteral("operation"), QStringLiteral("revealAndShowEvidenceSource")}};
  QString errorText;
  QString *const error = &errorText;
  auto *layer = layers ? layers->instantiate(layerId, error) : nullptr;
  if (!layer) {
    return paleo::VoidResult::error(QStringLiteral("mapping_layer_unavailable"), errorText, ctx);
  }
  revealLayerInTree(project, layer);
  if (!source) {
    return paleo::VoidResult::error(QStringLiteral("mapping_operation_failed"), QString(), ctx);
  }
  if (!featureUid.isEmpty()) {
    if (auto *vector = qobject_cast<QgsVectorLayer *>(layer)) {
      source->bindLayerObject(vector);
      if (const auto r = source->presentFeature(featureUid, locate); !r)
        return paleo::VoidResult::error(QStringLiteral("mapping_operation_failed"), r.message(), ctx);
      return paleo::VoidResult::ok(paleo::Unit{});
    }
  }
  if (const auto r = source->presentLayerObject(layer, locate); !r)
    return paleo::VoidResult::error(QStringLiteral("mapping_operation_failed"), r.message(), ctx);
  return paleo::VoidResult::ok(paleo::Unit{});
}

paleo::VoidResult revealAndShowEvidenceTarget(QgisProjectService *project,
                                              QgisLayerService *layers,
                                              EvidenceMapPresenter *primary,
                                              const QString &layerId,
                                              const QString &featureUid,
                                              bool locate) {
  const QVariantMap ctx{{QStringLiteral("operation"), QStringLiteral("revealAndShowEvidenceTarget")}};
  QString errorText;
  QString *const error = &errorText;
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->instantiate(layerId, error)) : nullptr;
  if (!layer) {
    return paleo::VoidResult::error(QStringLiteral("mapping_layer_unavailable"), errorText, ctx);
  }
  revealLayerInTree(project, layer);
  if (!primary) {
    return paleo::VoidResult::error(QStringLiteral("mapping_operation_failed"), QString(), ctx);
  }
  primary->bindLayerObject(layer);
  if (const auto r = primary->presentFeature(featureUid, locate); !r)
    return paleo::VoidResult::error(QStringLiteral("mapping_operation_failed"), r.message(), ctx);
  return paleo::VoidResult::ok(paleo::Unit{});
}

paleo::VoidResult showGraphVectorFeature(QgisLayerService *layers,
                                         EvidenceMapPresenter *primary,
                                         const QString &layerId,
                                         const QString &featureUid,
                                         bool locate,
                                         bool *notVectorOut) {
  const QVariantMap ctx{{QStringLiteral("operation"), QStringLiteral("showGraphVectorFeature")}};
  QString errorText;
  QString *const error = &errorText;
  if (notVectorOut) *notVectorOut = false;
  auto *layer = layers ? layers->instantiate(layerId, error) : nullptr;
  if (!layer) {
    return paleo::VoidResult::error(QStringLiteral("mapping_layer_unavailable"), errorText, ctx);
  }
  auto *vector = qobject_cast<QgsVectorLayer *>(layer);
  if (!vector) {
    if (notVectorOut) *notVectorOut = true;
    return paleo::VoidResult::error(QStringLiteral("mapping_layer_unavailable"), QString(), ctx);
  }
  if (!primary) {
    return paleo::VoidResult::error(QStringLiteral("mapping_operation_failed"), QString(), ctx);
  }
  primary->bindLayerObject(vector);
  if (const auto r = primary->presentFeature(featureUid, locate); !r)
    return paleo::VoidResult::error(QStringLiteral("mapping_operation_failed"), r.message(), ctx);
  return paleo::VoidResult::ok(paleo::Unit{});
}

} // namespace paleo::qgis
