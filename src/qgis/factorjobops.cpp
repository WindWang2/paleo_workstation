// 层：QGIS 封装
#include "factorjobops.h"

#include "algorithms/paleoalgorithms.h"
#include "qgislayerservice.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QMetaType>
#include <QObject>
#include <QVariant>

#include <cmath>

#include <qgscoordinatereferencesystem.h>
#include <qgscoordinatetransformcontext.h>
#include <qgsexception.h>
#include <qgsfeature.h>
#include <qgsfeatureiterator.h>
#include <qgsfield.h>
#include <qgsgeometry.h>
#include <qgsmaplayer.h>
#include <qgspointxy.h>
#include <qgsrasterlayer.h>
#include <qgsvectordataprovider.h>
#include <qgsvectorfilewriter.h>
#include <qgsvectorlayer.h>
#include <qgsvectorlayerfeatureiterator.h>
#include <qgswkbtypes.h>

namespace paleo::qgis {

bool checkLayerGridBudget(QgisLayerService *layers,
                          const QString &layerId,
                          double cellSize,
                          bool *overBudgetOut,
                          QString *error) {
  if (overBudgetOut) *overBudgetOut = false;
  auto *points = layers ? layers->instantiate(layerId, error) : nullptr;
  if (!points) return false;
  bool overBudget = !std::isfinite(cellSize) || cellSize <= 0;
  if (!overBudget) {
    try {
      PaleoAlgoGuards::gridDimsForExtent(
          PaleoAlgoGuards::paddedGridExtent(points->extent(), cellSize), cellSize,
          PaleoAlgoGuards::kConstraintIdwMaxCells);
    } catch (const QgsProcessingException &) {
      overBudget = true;
    }
  }
  if (overBudgetOut) *overBudgetOut = overBudget;
  return true;
}

bool insertLayerParam(QgisLayerService *layers,
                      const QString &layerId,
                      const QString &paramKey,
                      QVariantMap *runParams,
                      QString *sourcePathOut,
                      QString *error) {
  auto *layer = layers ? layers->instantiate(layerId, error) : nullptr;
  if (!layer) return false;
  if (runParams) runParams->insert(paramKey, QVariant::fromValue(layer));
  if (sourcePathOut) *sourcePathOut = layer->source().section(QLatin1Char('|'), 0, 0);
  return true;
}

bool insertRasterLayerParam(QgisLayerService *layers,
                            const QString &layerId,
                            const QString &paramKey,
                            QVariantMap *runParams,
                            bool *notRasterOut,
                            QString *sourcePathOut,
                            QString *error) {
  if (notRasterOut) *notRasterOut = false;
  auto *layer = layers ? layers->instantiate(layerId, error) : nullptr;
  if (!layer) return false;
  if (layer->type() != Qgis::LayerType::Raster) {
    if (notRasterOut) *notRasterOut = true;
    return false;
  }
  if (runParams) runParams->insert(paramKey, QVariant::fromValue(layer));
  if (sourcePathOut) *sourcePathOut = layer->source().section(QLatin1Char('|'), 0, 0);
  return true;
}

BoundaryLayerCheck insertBoundaryLayerParam(QgisLayerService *layers,
                                            const QString &layerId,
                                            const QString &paramKey,
                                            QVariantMap *runParams,
                                            QString *labelOut,
                                            QString *sourcePathOut,
                                            QString *crsWktOut,
                                            QString *error) {
  auto *boundary = layers ? layers->instantiate(layerId, error) : nullptr;
  if (!boundary) return BoundaryLayerCheck::LoadFailed;
  if (auto *boundaryVector = qobject_cast<QgsVectorLayer *>(boundary)) {
    const QString label = boundaryVector->name().isEmpty() ? layerId : boundaryVector->name();
    if (labelOut) *labelOut = label;
    if (boundaryVector->geometryType() == Qgis::GeometryType::Point) {
      return BoundaryLayerCheck::IsPoint;
    }
    if (boundaryVector->featureCount() == 0) {
      return BoundaryLayerCheck::Empty;
    }
  }
  if (runParams) runParams->insert(paramKey, QVariant::fromValue(boundary));
  if (sourcePathOut) *sourcePathOut = boundary->source().section(QLatin1Char('|'), 0, 0);
  if (crsWktOut) *crsWktOut = boundary->crs().toWkt();
  return BoundaryLayerCheck::Ok;
}

bool insertFrozenVectorLayerParam(const QString &gpkgLayerUri,
                                  const QString &layerName,
                                  const QString &paramKey,
                                  QVariantMap *runParams,
                                  std::shared_ptr<QObject> *ownerOut,
                                  QString *error) {
  auto vec = std::make_shared<QgsVectorLayer>(gpkgLayerUri, layerName, QStringLiteral("ogr"));
  if (!vec->isValid()) {
    if (error) *error = QObject::tr("约束快照无法读取");
    return false;
  }
  if (runParams) runParams->insert(paramKey, QVariant::fromValue(static_cast<QgsMapLayer *>(vec.get())));
  if (ownerOut) *ownerOut = vec;
  return true;
}

bool writeStructuralSamplesGpkg(const QString &path,
                                const QVariantList &wells,
                                const QString &crsWkt,
                                QString *error) {
  QgsVectorLayer layer(QStringLiteral("Point"), QStringLiteral("samples"), QStringLiteral("memory"));
  if (!layer.isValid()) {
    if (error) *error = QObject::tr("参与井点图层无法创建");
    return false;
  }
  if (!crsWkt.isEmpty()) layer.setCrs(QgsCoordinateReferenceSystem::fromWkt(crsWkt));
  layer.startEditing();
  if (!layer.addAttribute(QgsField(QStringLiteral("well_id"), QMetaType::Type::QString)) ||
      !layer.addAttribute(QgsField(QStringLiteral("factor_value"), QMetaType::Type::Double))) {
    if (error) *error = QObject::tr("参与井点字段创建失败");
    return false;
  }
  layer.updateFields();
  for (const QVariant &v : wells) {
    const QVariantMap well = v.toMap();
    if (well.value(QStringLiteral("is_control_point")).toBool()) continue;
    QgsFeature feature(layer.fields());
    feature.setGeometry(QgsGeometry::fromPointXY(
        QgsPointXY(well.value(QStringLiteral("x")).toDouble(),
                   well.value(QStringLiteral("y")).toDouble())));
    feature.setAttribute(QStringLiteral("well_id"), well.value(QStringLiteral("well_id")).toString());
    feature.setAttribute(QStringLiteral("factor_value"), well.value(QStringLiteral("value")).toDouble());
    if (!layer.addFeature(feature)) {
      if (error) *error = QObject::tr("参与井点写入失败");
      return false;
    }
  }
  if (!layer.commitChanges()) {
    if (error) *error = QObject::tr("参与井点提交失败");
    return false;
  }
  QgsVectorFileWriter::SaveVectorOptions options;
  options.driverName = QStringLiteral("GPKG");
  options.layerName = QStringLiteral("samples");
  options.fileEncoding = QStringLiteral("UTF-8");
  options.actionOnExistingFile = QgsVectorFileWriter::CreateOrOverwriteFile;
  const bool ok = QgsVectorFileWriter::writeAsVectorFormatV3(
                      &layer, path, QgsCoordinateTransformContext(), options, error) ==
                  QgsVectorFileWriter::NoError;
  if (!ok) QFile::remove(path);
  return ok;
}

bool snapshotFactorAlgorithmParams(const QVariantMap &params,
                                   std::vector<FactorLayerSourceSnapshot> *sourcesOut,
                                   QVariantMap *optionsOut,
                                   QString *multiLayerRejectedKeyOut,
                                   QString *error) {
  Q_UNUSED(error);
  if (!sourcesOut || !optionsOut) return false;
  sourcesOut->clear();
  *optionsOut = params;
  for (auto it = params.cbegin(); it != params.cend(); ++it) {
    if (it.value().typeId() == QMetaType::QVariantList) {
      const QVariantList list = it.value().toList();
      for (const QVariant &v : list) {
        if (v.value<QgsMapLayer *>()) {
          if (multiLayerRejectedKeyOut) *multiLayerRejectedKeyOut = it.key();
          return false;
        }
      }
    }
    auto *layer = it.value().value<QgsMapLayer *>();
    if (!layer) continue;
    FactorLayerSourceSnapshot source;
    source.key = it.key();
    source.uri = layer->source();
    source.provider = layer->providerType();
    source.type = qobject_cast<QgsRasterLayer *>(layer) ? QStringLiteral("raster")
                                                        : QStringLiteral("vector");
    source.crsWkt = layer->crs().toWkt();
    if (auto *vector = qobject_cast<QgsVectorLayer *>(layer)) {
      source.features = std::make_shared<QgsVectorLayerFeatureSource>(vector);
      source.wkbType = static_cast<int>(vector->wkbType());
    } else {
      const QFileInfo fi(source.uri);
      if (fi.exists()) {
        source.rasterSize = fi.size();
        source.rasterMtimeMs = fi.lastModified().toMSecsSinceEpoch();
      }
    }
    sourcesOut->push_back(std::move(source));
    optionsOut->remove(it.key());
  }
  return true;
}

QString materializeFactorLayerSources(const std::vector<FactorLayerSourceSnapshot> &sources,
                                      const std::function<bool()> &cancelled,
                                      QVariantMap *optionsOut,
                                      std::vector<std::shared_ptr<QObject>> *ownersOut,
                                      QString *boundaryCrsWktOut) {
  if (!optionsOut || !ownersOut) return QStringLiteral("内部参数错误");
  ownersOut->clear();
  if (boundaryCrsWktOut) boundaryCrsWktOut->clear();
  for (const auto &source : sources) {
    if (cancelled && cancelled()) return QString();
    std::shared_ptr<QgsMapLayer> layer;
    if (source.type == QLatin1String("raster")) {
      if (source.rasterSize >= 0) {
        const QFileInfo fi(source.uri);
        if (!fi.exists() || fi.size() != source.rasterSize ||
            fi.lastModified().toMSecsSinceEpoch() != source.rasterMtimeMs) {
          return QStringLiteral("计算输入在排队期间已被修改：") + source.uri;
        }
      }
      layer = std::make_shared<QgsRasterLayer>(source.uri, source.key, source.provider);
    } else {
      auto featureSource = std::static_pointer_cast<QgsVectorLayerFeatureSource>(source.features);
      auto vector = std::make_shared<QgsVectorLayer>(
          QgsWkbTypes::displayString(static_cast<Qgis::WkbType>(source.wkbType)),
          source.key, QStringLiteral("memory"));
      auto *provider = vector->dataProvider();
      if (!provider || !featureSource ||
          !provider->addAttributes(featureSource->fields().toList())) {
        return QStringLiteral("无法准备矢量输入");
      }
      vector->updateFields();
      auto iterator = featureSource->getFeatures();
      QgsFeature feature;
      QgsFeatureList batch;
      while (iterator.nextFeature(feature)) {
        if (cancelled && cancelled()) return QString();
        batch << feature;
        if (batch.size() == 1024) {
          if (!provider->addFeatures(batch)) return QStringLiteral("矢量输入准备失败");
          batch.clear();
        }
      }
      if (!batch.isEmpty() && !provider->addFeatures(batch)) {
        return QStringLiteral("矢量输入准备失败");
      }
      vector->updateExtents();
      layer = vector;
    }
    if (!layer->isValid()) {
      return QStringLiteral("无法读取计算输入：") + source.uri;
    }
    layer->setCrs(QgsCoordinateReferenceSystem::fromWkt(source.crsWkt));
    if (source.key == QLatin1String("BOUNDARY") && boundaryCrsWktOut) {
      *boundaryCrsWktOut = layer->crs().toWkt();
    }
    optionsOut->insert(source.key, QVariant::fromValue(layer.get()));
    ownersOut->push_back(layer);
  }
  return QString();
}

} // namespace paleo::qgis
