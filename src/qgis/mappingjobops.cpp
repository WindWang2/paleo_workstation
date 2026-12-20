// 层：QGIS 封装
#include "mappingjobops.h"

#include "../algorithms/singlefactor/cartographicworkfile.h"
#include "mappingartifactwriter.h"
#include "mappingfeatureidentity.h"
#include "qgislayerservice.h"
#include "qgisprocessingservice.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSet>
#include <QVariantMap>

#include <memory>
#include <vector>

#include <qgscoordinatereferencesystem.h>
#include <qgsmaplayer.h>
#include <qgsrasterlayer.h>
#include <qgsvectorlayer.h>

namespace paleo::qgis {

bool composeRasterFromSources(
    const QString &outputPath,
    const QVariantList &sources,
    const QVariantList &facies,
    const QList<double> &thresholds,
    QString *error,
    const std::function<bool()> &cancel,
    const std::function<void(double)> &progress,
    MappingArtifactWriter::ComposeReceipt *receipt) {
  std::vector<std::unique_ptr<QgsMapLayer>> owned;
  QList<QgsMapLayer *> layers;
  QSet<QString> continuous;
  for (const auto &entry : sources) {
    if (cancel && cancel()) {
      return false;
    }
    const auto source = entry.toMap();
    std::unique_ptr<QgsMapLayer> layer;
    if (source.value("type").toString() == "raster") {
      layer = std::make_unique<QgsRasterLayer>(
          source.value("source").toString(), "compose", "gdal");
    } else {
      layer = std::make_unique<QgsVectorLayer>(
          source.value("source").toString(), "compose",
          source.value("provider", "ogr").toString());
    }
    layer->setCrs(
        QgsCoordinateReferenceSystem::fromWkt(source.value("crs").toString()));
    if (source.value("continuous").toBool()) {
      continuous.insert(layer->id());
    }
    layers << layer.get();
    owned.push_back(std::move(layer));
  }
  return MappingArtifactWriter::composeRaster(
      outputPath, layers, facies, thresholds, continuous, error, cancel, progress, receipt);
}

bool ensureClusterPatchIdentity(const QString &outputPath, QString *error) {
  QgsVectorLayer patches(outputPath + "|layername=cluster_patches", "patches", "ogr");
  return MappingFeatureIdentity::ensure(&patches, error);
}

bool runFaciesPolygonize(
    const QString &rasterUri,
    const QString &crsWkt,
    const QString &outputPath,
    const QString &valueRanges,
    const QVariantList &facies,
    QgisProcessingService *processing,
    const std::function<bool()> &cancelled,
    const std::function<void(double)> &progress,
    QVariant *provenanceOut,
    QString *error) {
  if (!processing) {
    if (error) {
      *error = QCoreApplication::translate("MappingPolygonizeService", "处理服务不可用");
    }
    return false;
  }
  QgsRasterLayer raster(rasterUri, QStringLiteral("facies"), QStringLiteral("gdal"));
  if (!raster.isValid()) {
    if (error) {
      *error = QCoreApplication::translate("MappingPolygonizeService", "无法读取相栅格：%1")
                   .arg(rasterUri);
    }
    return false;
  }
  if (!raster.crs().isValid() && !crsWkt.isEmpty()) {
    raster.setCrs(QgsCoordinateReferenceSystem::fromWkt(crsWkt));
  }
  QgisProcessingService::ProcessingHooks hooks;
  hooks.cancelled = cancelled;
  hooks.progress = [progress](double p) {
    if (progress) {
      progress(p * 0.9); // 末 10% 留给相属性同步
    }
  };
  QString runErr;
  const auto output = processing->run(
      "paleo:paleo_facies_polygonize",
      {{"INPUT", QVariant::fromValue(static_cast<QgsMapLayer *>(&raster))},
       {"OUTPUT", outputPath},
       {"SMOOTH", 1},
       {"MIN_CELLS", 4},
       {"MIN_FRACTION", 0.0025},
       {"MIN_AREA", 0.0},
       {"SIMPLIFY", 0.0},
       {"BOUNDARY_SMOOTH", 2},
       {"VALUE_RANGES", valueRanges}},
      &runErr, hooks);
  if (output.isEmpty()) {
    if (error) {
      *error = runErr.isEmpty()
                   ? QCoreApplication::translate("MappingPolygonizeService", "相栅格转面未返回结果")
                   : runErr;
    }
    return false;
  }
  if (provenanceOut) {
    *provenanceOut = output.value("PROVENANCE");
  }
  if (cancelled && cancelled()) {
    return false;
  }
  QgsVectorLayer outputLayer(outputPath + "|layername=facies_polygons", "facies", "ogr");
  QString syncErr;
  if (!MappingFeatureIdentity::ensure(&outputLayer, &syncErr)) {
    if (error) *error = syncErr;
    return false;
  }
  if (!MappingArtifactWriter::syncFaciesAttributes(&outputLayer, facies, &syncErr)) {
    if (error) *error = syncErr;
    return false;
  }
  return true;
}

bool isLayerEditable(QgisLayerService *layers, const QString &layerId) {
  auto *vl = layers ? qobject_cast<QgsVectorLayer *>(layers->layer(layerId)) : nullptr;
  return vl && vl->isEditable();
}

QString crsWktFromUserInput(const QString &crs) {
  QgsCoordinateReferenceSystem reference;
  reference.createFromUserInput(crs);
  return reference.toWkt();
}

bool rasterLayerExtent(QgisLayerService *layers, const QString &layerId, QRectF *extentOut) {
  auto *r = layers ? qobject_cast<QgsRasterLayer *>(layers->instantiate(layerId)) : nullptr;
  if (!r) {
    return false;
  }
  if (extentOut) {
    const auto e = r->extent();
    *extentOut = QRectF(e.xMinimum(), e.yMinimum(), e.width(), e.height());
  }
  return true;
}

bool snapshotIfVectorLayer(QgisLayerService *layers,
                           const QString &layerId,
                           const QString &snapshotPath,
                           bool *isVectorOut,
                           QString *error) {
  if (isVectorOut) {
    *isVectorOut = false;
  }
  auto *layer = layers ? layers->instantiate(layerId, error) : nullptr;
  if (!layer) {
    return false;
  }
  if (auto *vl = qobject_cast<QgsVectorLayer *>(layer)) {
    QDir().mkpath(QFileInfo(snapshotPath).absolutePath());
    if (!MappingArtifactWriter::vectorSnapshot(vl, snapshotPath, error)) {
      return false;
    }
    if (isVectorOut) {
      *isVectorOut = true;
    }
  }
  return true;
}

namespace {
std::shared_ptr<void> adoptLayer(QgsMapLayer *raw) {
  return std::shared_ptr<void>(raw, [](void *p) { delete static_cast<QgsMapLayer *>(p); });
}
} // namespace

OwnedMapLayer OwnedMapLayer::openRaster(const QString &uri,
                                        const QString &name,
                                        const QString &provider) {
  return OwnedMapLayer(adoptLayer(new QgsRasterLayer(uri, name, provider)));
}

OwnedMapLayer OwnedMapLayer::openVector(const QString &uri,
                                        const QString &name,
                                        const QString &provider) {
  return OwnedMapLayer(adoptLayer(new QgsVectorLayer(uri, name, provider)));
}

bool OwnedMapLayer::isValid() const {
  auto *layer = static_cast<const QgsMapLayer *>(m_layer.get());
  return layer && layer->isValid();
}

QString OwnedMapLayer::source() const {
  auto *layer = static_cast<const QgsMapLayer *>(m_layer.get());
  return layer ? layer->source() : QString();
}

void OwnedMapLayer::setCrsFromWkt(const QString &wkt) {
  if (auto *layer = static_cast<QgsMapLayer *>(m_layer.get())) {
    layer->setCrs(QgsCoordinateReferenceSystem::fromWkt(wkt));
  }
}

QVariant OwnedMapLayer::asInputParam() const {
  auto *layer = static_cast<QgsMapLayer *>(m_layer.get());
  return layer ? QVariant::fromValue(layer) : QVariant();
}

QVariant instantiateLayerInputParam(QgisLayerService *layers,
                                    const QString &layerId,
                                    QString *sourceOut,
                                    QString *error) {
  QgsMapLayer *layer = layers ? layers->instantiate(layerId, error) : nullptr;
  if (!layer) {
    return {};
  }
  if (sourceOut) {
    *sourceOut = layer->source();
  }
  return QVariant::fromValue(layer);
}

QVariant findFirstRasterInputParam(QgisLayerService *layers,
                                   const QString &layerIdPrefix) {
  if (!layers) {
    return {};
  }
  for (const LayerDeclaration &d : layers->declared()) {
    if (d.layerId.startsWith(layerIdPrefix) &&
        d.type.compare(QStringLiteral("raster"), Qt::CaseInsensitive) == 0) {
      if (QgsMapLayer *layer = layers->instantiate(d.layerId)) {
        return QVariant::fromValue(layer);
      }
    }
  }
  return {};
}

bool isLayerInputParam(const QVariant &value) {
  return value.value<QgsMapLayer *>() != nullptr;
}

bool layerParamSource(const QVariant &value, QString *sourceOut) {
  const auto *layer = value.value<QgsMapLayer *>();
  if (!layer) {
    return false;
  }
  if (sourceOut) {
    *sourceOut = layer->source();
  }
  return true;
}

LayerInputSnapshot snapshotLayerInputParam(const QVariant &value) {
  LayerInputSnapshot snap;
  const auto *layer = value.value<QgsMapLayer *>();
  if (!layer) {
    return snap;
  }
  snap.isLayer = true;
  snap.isRaster = qobject_cast<const QgsRasterLayer *>(layer) != nullptr;
  snap.uri = layer->source();
  snap.provider = layer->providerType();
  snap.crsWkt = layer->crs().toWkt();
  return snap;
}

QByteArray crsAuthToGdalWkt1(const QString &auth) {
  const QgsCoordinateReferenceSystem crs(auth);
  return crs.isValid() ? crs.toWkt(Qgis::CrsWktVariant::Wkt1Gdal).toUtf8() : QByteArray();
}

bool parseCartographicConstraintsForRaster(
    const QString &rasterPath,
    const QString &constraintUri,
    paleo::singlefactor::CartographicConstraintParse *out) {
  QgsRasterLayer analysis(rasterPath, QStringLiteral("analysis"), QStringLiteral("gdal"));
  if (!analysis.isValid()) {
    return false;
  }
  if (out) {
    *out = paleo::singlefactor::parseCartographicConstraints(constraintUri, analysis.crs());
  }
  return true;
}

} // namespace paleo::qgis
