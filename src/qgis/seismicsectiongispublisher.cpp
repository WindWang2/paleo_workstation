// 层：QGIS 封装
#include "qgis/seismicsectiongispublisher.h"

#include "qgis/qgislayerservice.h"

#include <QDir>
#include <QFileInfo>
#include <QMetaType>
#include <QObject>
#include <QVariant>

#include <qgscoordinatereferencesystem.h>
#include <qgscoordinatetransformcontext.h>
#include <qgsfeature.h>
#include <qgsfield.h>
#include <qgsgeometry.h>
#include <qgslinesymbol.h>
#include <qgsmarkersymbol.h>
#include <qgspallabeling.h>
#include <qgspointxy.h>
#include <qgssinglesymbolrenderer.h>
#include <qgstextformat.h>
#include <qgsvectordataprovider.h>
#include <qgsvectorfilewriter.h>
#include <qgsvectorlayer.h>
#include <qgsvectorlayerlabeling.h>

#include <cmath>
#include <memory>

namespace paleo::seismicobj {
namespace {

QgsCoordinateReferenceSystem resolveCrs(const SeismicSectionCollection &col,
                                        const QString &fallbackCrsAuthId) {
  for (const auto &sec : col.sections) {
    if (!sec.planar.crs.trimmed().isEmpty()) {
      QgsCoordinateReferenceSystem c(sec.planar.crs.trimmed());
      if (c.isValid()) return c;
    }
  }
  if (!fallbackCrsAuthId.trimmed().isEmpty()) {
    QgsCoordinateReferenceSystem c(fallbackCrsAuthId.trimmed());
    if (c.isValid()) return c;
  }
  return QgsCoordinateReferenceSystem(QStringLiteral("EPSG:3857"));
}

void applyLineStyle(QgsVectorLayer *layer) {
  auto sym = QgsLineSymbol::createSimple({
      {QStringLiteral("line_color"), QStringLiteral("#0F5C7E")},
      {QStringLiteral("line_width"), QStringLiteral("0.9")},
      {QStringLiteral("capstyle"), QStringLiteral("round")}});
  layer->setRenderer(new QgsSingleSymbolRenderer(sym.release()));
  QgsPalLayerSettings pal;
  pal.fieldName = QStringLiteral("label_text");
  QgsTextFormat fmt;
  fmt.setSize(9.0);
  pal.setFormat(fmt);
  layer->setLabeling(new QgsVectorLayerSimpleLabeling(pal));
  layer->setLabelsEnabled(true);
}

void applyMarkerStyle(QgsVectorLayer *layer) {
  auto sym = QgsMarkerSymbol::createSimple({
      {QStringLiteral("name"), QStringLiteral("diamond")},
      {QStringLiteral("color"), QStringLiteral("#E53935")},
      {QStringLiteral("outline_color"), QStringLiteral("#FFFFFF")},
      {QStringLiteral("outline_width"), QStringLiteral("0.4")},
      {QStringLiteral("size"), QStringLiteral("3.6")}});
  layer->setRenderer(new QgsSingleSymbolRenderer(sym.release()));
  QgsPalLayerSettings pal;
  pal.fieldName = QStringLiteral("name");
  QgsTextFormat fmt;
  fmt.setSize(8.5);
  pal.setFormat(fmt);
  layer->setLabeling(new QgsVectorLayerSimpleLabeling(pal));
  layer->setLabelsEnabled(true);
}

std::unique_ptr<QgsVectorLayer> buildLinesLayer(const SeismicSectionCollection &col,
                                                const QgsCoordinateReferenceSystem &crs,
                                                int *outCount) {
  auto layer = std::make_unique<QgsVectorLayer>(
      QStringLiteral("LineString"), QStringLiteral("seismic_section_lines"),
      QStringLiteral("memory"));
  layer->setCrs(crs);
  auto *dp = layer->dataProvider();
  dp->addAttributes({
      QgsField(QStringLiteral("section_id"), QMetaType::Type::QString),
      QgsField(QStringLiteral("line_code"), QMetaType::Type::QString),
      QgsField(QStringLiteral("name"), QMetaType::Type::QString),
      QgsField(QStringLiteral("kind"), QMetaType::Type::QString),
      QgsField(QStringLiteral("start_label"), QMetaType::Type::QString),
      QgsField(QStringLiteral("end_label"), QMetaType::Type::QString),
      QgsField(QStringLiteral("length_m"), QMetaType::Type::Double),
      QgsField(QStringLiteral("marker_count"), QMetaType::Type::Int),
      QgsField(QStringLiteral("zone_count"), QMetaType::Type::Int),
      QgsField(QStringLiteral("label_text"), QMetaType::Type::QString),
  });
  layer->updateFields();

  int count = 0;
  for (const auto &sec : col.sections) {
    if (!sec.planar.visibleOnMap || !sec.planar.isValid()) continue;
    QgsPolylineXY pts;
    for (const auto &pt : sec.planar.polyline) {
      pts.append(QgsPointXY(pt.first, pt.second));
    }
    QgsFeature f(layer->fields());
    f.setGeometry(QgsGeometry::fromPolylineXY(pts));
    const QString label = sec.lineCode.isEmpty()
                              ? QStringLiteral("%1 (%2—%3)").arg(sec.name, sec.planar.startLabel, sec.planar.endLabel)
                              : QStringLiteral("%1 · %2—%3").arg(sec.lineCode, sec.planar.startLabel, sec.planar.endLabel);
    f.setAttribute(0, sec.id);
    f.setAttribute(1, sec.lineCode);
    f.setAttribute(2, sec.name);
    f.setAttribute(3, sectionKindToString(sec.profile.kind));
    f.setAttribute(4, sec.planar.startLabel);
    f.setAttribute(5, sec.planar.endLabel);
    f.setAttribute(6, sec.planar.totalLengthM);
    f.setAttribute(7, static_cast<int>(sec.markers.size()));
    f.setAttribute(8, static_cast<int>(sec.zones.size()));
    f.setAttribute(9, label);
    dp->addFeature(f);
    ++count;
  }
  layer->updateExtents();
  applyLineStyle(layer.get());
  if (outCount) *outCount = count;
  return layer;
}

std::unique_ptr<QgsVectorLayer> buildMarkersLayer(const SeismicSectionCollection &col,
                                                  const QgsCoordinateReferenceSystem &crs,
                                                  int *outCount) {
  auto layer = std::make_unique<QgsVectorLayer>(
      QStringLiteral("Point"), QStringLiteral("seismic_section_markers"),
      QStringLiteral("memory"));
  layer->setCrs(crs);
  auto *dp = layer->dataProvider();
  dp->addAttributes({
      QgsField(QStringLiteral("marker_id"), QMetaType::Type::QString),
      QgsField(QStringLiteral("section_id"), QMetaType::Type::QString),
      QgsField(QStringLiteral("line_code"), QMetaType::Type::QString),
      QgsField(QStringLiteral("name"), QMetaType::Type::QString),
      QgsField(QStringLiteral("category"), QMetaType::Type::QString),
      QgsField(QStringLiteral("twt_ms"), QMetaType::Type::Double),
      QgsField(QStringLiteral("depth_m"), QMetaType::Type::Double),
      QgsField(QStringLiteral("stratum"), QMetaType::Type::QString),
      QgsField(QStringLiteral("evidence_id"), QMetaType::Type::QString),
      QgsField(QStringLiteral("note"), QMetaType::Type::QString),
      QgsField(QStringLiteral("unit_path"), QMetaType::Type::QString),
      QgsField(QStringLiteral("top_horizon"), QMetaType::Type::QString),
      QgsField(QStringLiteral("bottom_horizon"), QMetaType::Type::QString),
      QgsField(QStringLiteral("relative_position"), QMetaType::Type::Double),
      QgsField(QStringLiteral("strat_mode"), QMetaType::Type::QString),
      QgsField(QStringLiteral("strat_stale"), QMetaType::Type::Int),
  });
  layer->updateFields();

  int count = 0;
  for (const auto &sec : col.sections) {
    if (!sec.planar.visibleOnMap) continue;
    for (const auto &mk : sec.markers) {
      if (!mk.visible) continue;
      double mx = mk.mapX;
      double my = mk.mapY;
      if ((!std::isfinite(mx) || !std::isfinite(my)) && sec.planar.isValid()) {
        sec.planar.pointAtFraction(mk.traceFrac, &mx, &my);
      }
      if (!std::isfinite(mx) || !std::isfinite(my)) continue;
      QgsFeature f(layer->fields());
      f.setGeometry(QgsGeometry::fromPointXY(QgsPointXY(mx, my)));
      f.setAttribute(0, mk.id);
      f.setAttribute(1, sec.id);
      f.setAttribute(2, sec.lineCode);
      f.setAttribute(3, mk.name);
      f.setAttribute(4, mk.category);
      f.setAttribute(5, mk.twtMs);
      if (std::isfinite(mk.depthM)) f.setAttribute(6, mk.depthM);
      f.setAttribute(7, mk.stratumName);
      f.setAttribute(8, mk.evidenceId);
      f.setAttribute(9, mk.note);
      f.setAttribute(10, mk.strat.unitPath.isEmpty() ? mk.strat.unitId : mk.strat.unitPath);
      f.setAttribute(11, mk.strat.topHorizonName);
      f.setAttribute(12, mk.strat.bottomHorizonName);
      f.setAttribute(13, mk.strat.relativePosition);
      QString modeTxt = QStringLiteral("unbound");
      if (mk.strat.mode == paleo::seismicobj::StratBindingMode::Auto) modeTxt = QStringLiteral("auto");
      else if (mk.strat.mode == paleo::seismicobj::StratBindingMode::Manual) modeTxt = QStringLiteral("manual");
      f.setAttribute(14, modeTxt);
      f.setAttribute(15, mk.strat.stale ? 1 : 0);
      dp->addFeature(f);
      ++count;
    }
  }
  layer->updateExtents();
  applyMarkerStyle(layer.get());
  if (outCount) *outCount = count;
  return layer;
}

} // namespace

paleo::Result<SeismicGisPublishResult> publishSectionsToGeoPackage(
    const SeismicSectionCollection &collection,
    const QString &gpkgPath,
    const QString &fallbackCrsAuthId) {
  if (gpkgPath.trimmed().isEmpty()) {
    return paleo::Result<SeismicGisPublishResult>::error(
        QStringLiteral("gis.empty_path"), QObject::tr("GeoPackage 输出路径为空"));
  }
  QDir().mkpath(QFileInfo(gpkgPath).absolutePath());
  const QgsCoordinateReferenceSystem crs = resolveCrs(collection, fallbackCrsAuthId);

  SeismicGisPublishResult res;
  res.gpkgPath = gpkgPath;
  auto lines = buildLinesLayer(collection, crs, &res.lineFeatureCount);
  if (res.lineFeatureCount == 0) {
    return paleo::Result<SeismicGisPublishResult>::error(
        QStringLiteral("gis.no_visible_sections"),
        QObject::tr("当前没有含有效平面几何且可见的地震剖面测线"));
  }

  QgsVectorFileWriter::SaveVectorOptions opts;
  opts.driverName = QStringLiteral("GPKG");
  opts.layerName = QStringLiteral("seismic_section_lines");
  opts.actionOnExistingFile = QgsVectorFileWriter::CreateOrOverwriteFile;
  QString err;
  if (QgsVectorFileWriter::writeAsVectorFormatV3(
          lines.get(), gpkgPath, QgsCoordinateTransformContext(), opts, &err) !=
      QgsVectorFileWriter::NoError) {
    return paleo::Result<SeismicGisPublishResult>::error(
        QStringLiteral("gis.write_lines_failed"), err);
  }
  bool styleSaved = false;
  lines->saveNamedStyle(gpkgPath + QStringLiteral(".qml"), styleSaved);

  auto markers = buildMarkersLayer(collection, crs, &res.markerFeatureCount);
  if (res.markerFeatureCount > 0) {
    QgsVectorFileWriter::SaveVectorOptions mOpts;
    mOpts.driverName = QStringLiteral("GPKG");
    mOpts.layerName = QStringLiteral("seismic_section_markers");
    mOpts.actionOnExistingFile = QgsVectorFileWriter::CreateOrOverwriteLayer;
    QString mErr;
    if (QgsVectorFileWriter::writeAsVectorFormatV3(
            markers.get(), gpkgPath, QgsCoordinateTransformContext(), mOpts, &mErr) !=
        QgsVectorFileWriter::NoError) {
      return paleo::Result<SeismicGisPublishResult>::error(
          QStringLiteral("gis.write_markers_failed"), mErr);
    }
    bool mStyleSaved = false;
    markers->saveNamedStyle(gpkgPath + QStringLiteral(".markers.qml"), mStyleSaved);
  }
  return paleo::Result<SeismicGisPublishResult>::ok(res);
}

paleo::Result<SeismicGisPublishResult> publishSectionsAsProjectLayer(
    const SeismicSectionCollection &collection,
    const QString &projectDir,
    const QString &fallbackCrsAuthId,
    QgisLayerService *layerSvc) {
  if (projectDir.trimmed().isEmpty() || !layerSvc) {
    return paleo::Result<SeismicGisPublishResult>::error(
        QStringLiteral("gis.project_unavailable"),
        QObject::tr("工程目录或图层服务不可用，无法发布 GIS 剖面图层"));
  }
  const QString gpkgPath = QDir(projectDir).filePath(QStringLiteral("derived/seismic_sections.gpkg"));
  auto pub = publishSectionsToGeoPackage(collection, gpkgPath, fallbackCrsAuthId);
  if (!pub) return pub;

  SeismicGisPublishResult res = pub.value();
  res.linesLayerId = QStringLiteral("seismic.section_lines");
  LayerDeclaration lineDecl;
  lineDecl.layerId = res.linesLayerId;
  lineDecl.horizon.clear();
  lineDecl.type = QStringLiteral("vector");
  lineDecl.source = gpkgPath + QStringLiteral("|layername=seismic_section_lines");
  lineDecl.group = QStringLiteral("06_Reference");
  lineDecl.title = QObject::tr("地震剖面测线");
  lineDecl.styleRef = gpkgPath + QStringLiteral(".qml");

  QString err;
  if (!layerSvc->declare(lineDecl, &err)) {
    return paleo::Result<SeismicGisPublishResult>::error(QStringLiteral("gis.declare_failed"), err);
  }
  (void)layerSvc->instantiate(res.linesLayerId, &err);

  if (res.markerFeatureCount > 0) {
    res.markersLayerId = QStringLiteral("seismic.section_markers");
    LayerDeclaration mkDecl;
    mkDecl.layerId = res.markersLayerId;
    mkDecl.horizon.clear();
    mkDecl.type = QStringLiteral("vector");
    mkDecl.source = gpkgPath + QStringLiteral("|layername=seismic_section_markers");
    mkDecl.group = QStringLiteral("06_Reference");
    mkDecl.title = QObject::tr("地震剖面标注点");
    mkDecl.styleRef = gpkgPath + QStringLiteral(".markers.qml");
    if (layerSvc->declare(mkDecl, &err)) {
      (void)layerSvc->instantiate(res.markersLayerId, &err);
    }
  }
  return paleo::Result<SeismicGisPublishResult>::ok(res);
}

} // namespace paleo::seismicobj
