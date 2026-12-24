// 层：QGIS 封装
#include "mappingreferencecanvas.h"
#include "mappingreferenceloader.h"
#include "facieshierarchyrenderer.h"
#include "faciesmaplegend.h"
#include "factorstylewriter.h"
#include "layervocabulary.h"
#include "mapcanvaslink.h"
#include "mappingartifactwriter.h"
#include "qgisstyleservice.h"
#include "../domain/facieshierarchy.h"
#include "../services/faciesdisplaysettings.h"
#include "../domain/singlefactorrequest.h"
#include "../domain/seismicclusterproduct.h"
#include <memory>
#include <QColor>
#include <QResizeEvent>
#include <qgis.h>
#include <qgsfillsymbol.h>
#include <qgsfillsymbollayer.h>
#include <qgsmapcanvas.h>
#include <qgsmaplayer.h>
#include <qgsmaptoolpan.h>
#include <qgsmarkersymbol.h>
#include <qgsmarkersymbollayer.h>
#include <qgsproject.h>
#include <qgsproperty.h>
#include <qgsrasterlayer.h>
#include <qgsrasterrenderer.h>
#include <qgssinglesymbolrenderer.h>
#include <qgssymbollayer.h>
#include <qgsvectorlayer.h>

namespace {
void applySourceArrowRefStyle(QgsVectorLayer *layer) {
  if (!layer) return;
  auto *arrow = new QgsSimpleMarkerSymbolLayer(Qgis::MarkerShape::Arrow);
  arrow->setSize(8.0);
  arrow->setSizeUnit(Qgis::RenderUnit::Millimeters);
  arrow->setColor(QColor(QStringLiteral("#D94E28")));
  arrow->setStrokeColor(QColor(QStringLiteral("#6E220E")));
  arrow->setStrokeWidth(0.45);
  arrow->setDataDefinedProperty(QgsSymbolLayer::Property::Angle,
                                QgsProperty::fromField(QStringLiteral("azimuthDeg")));
  auto *anchor = new QgsSimpleMarkerSymbolLayer(Qgis::MarkerShape::Circle);
  anchor->setSize(2.6);
  anchor->setSizeUnit(Qgis::RenderUnit::Millimeters);
  anchor->setColor(QColor(QStringLiteral("#FFFFFF")));
  anchor->setStrokeColor(QColor(QStringLiteral("#6E220E")));
  anchor->setStrokeWidth(0.5);
  QgsSymbolLayerList layers{arrow, anchor};
  layer->setRenderer(new QgsSingleSymbolRenderer(new QgsMarkerSymbol(layers)));
}

void applySinkPolygonRefStyle(QgsVectorLayer *layer) {
  if (!layer) return;
  auto *fill = new QgsSimpleFillSymbolLayer();
  fill->setColor(QColor(43, 124, 179, 72));
  fill->setStrokeColor(QColor(QStringLiteral("#1B5E8A")));
  fill->setStrokeWidth(0.7);
  fill->setStrokeWidthUnit(Qgis::RenderUnit::Millimeters);
  QgsSymbolLayerList layers{fill};
  layer->setRenderer(new QgsSingleSymbolRenderer(new QgsFillSymbol(layers)));
}
} // namespace

MappingReferenceCanvas::MappingReferenceCanvas(QgsMapCanvas *mainCanvas,
                                               QgsProject *project, QWidget *parent)
    : PreviewMapCanvas(parent), m_mainCanvas(mainCanvas)
{
  canvas()->setObjectName(QStringLiteral("referenceCanvas"));
  if (project) {
    canvas()->setProject(project);
    canvas()->mapSettings().setTransformContext(project->transformContext());
  }
  auto *pan = new QgsMapToolPan(canvas());
  pan->setParent(canvas());
  canvas()->setMapTool(pan);
  connect(canvas(), &QgsMapCanvas::scaleChanged, this, &MappingReferenceCanvas::updateLegend);
  connect(&FaciesDisplaySettings::instance(), &FaciesDisplaySettings::thresholdsChanged,
      this, &MappingReferenceCanvas::updateLegend);
}

MappingReferenceCanvas::~MappingReferenceCanvas() { clearReference(); }
QgsMapCanvas *MappingReferenceCanvas::canvas() const { return PreviewMapCanvas::canvas(); }
bool MappingReferenceCanvas::hasReference() const { return !m_layer.isNull(); }

void MappingReferenceCanvas::onLegendChanged(QObject *receiver, std::function<void(const QVariantList &)> handler)
{
  connect(this, &MappingReferenceCanvas::legendChanged, receiver, std::move(handler));
}

// 参考证据画布的唯一构造点（issue #825）：视图层经 qgis/referenceview.h 的
// 工厂拿接口，不 include 本 TU 的头，避免 QtWidgets 传递记录边。
ReferenceView *createReferenceView(QgsMapCanvas *mainCanvas, QgsProject *project,
                                   QWidget *parent)
{
  return new MappingReferenceCanvas(mainCanvas, project, parent);
}

QgsMapLayer *MappingReferenceLoader::load(const LayerDeclaration &declaration, QgsMapLayer *existing,
                                          const QString &stylesRoot)
{
  std::unique_ptr<QgsMapLayer> layer;
  if (existing) layer.reset(existing->clone());
  else if (declaration.type == QLatin1String("raster"))
    layer = std::make_unique<QgsRasterLayer>(declaration.source, declaration.title);
  else if (declaration.type == QLatin1String("vector"))
    layer = std::make_unique<QgsVectorLayer>(declaration.source, declaration.title, "ogr");
  if (!layer || !layer->isValid()) return nullptr;
  MappingArtifactWriter::restoreRasterCrs(layer.get());
  MappingArtifactWriter::restoreVectorCrs(layer.get());
  if (!declaration.styleRef.isEmpty() && !stylesRoot.isEmpty()) {
    QgisStyleService styles;
    styles.setStylesRoot(stylesRoot);
    styles.applyStyle(layer.get(), declaration.styleRef);
  }
  if (declaration.layerId.startsWith(QLatin1String("sourcesink.")) ||
      (declaration.group == PaleoLayerVocabulary::kSourceSinkRefGroup &&
       declaration.source.endsWith(QLatin1String("|layername=sources")))) {
    applySourceArrowRefStyle(qobject_cast<QgsVectorLayer *>(layer.get()));
    layer->setCustomProperty(QStringLiteral("paleo.sourceSinkRef"), true);
  }
  return layer.release();
}

void MappingReferenceCanvas::setReference(QgsMapLayer *layer, const QVariantMap &metadata)
{
  clearReference();
  if (!layer) return;
  m_layer = layer;
  layer->setParent(canvas());
  setOverrideCrs(layer->crs());
  setLayers({layer});
  m_schema = metadata.value("facies").toList();
  const auto kind = metadata.value("kind").toString();
  if (kind == QLatin1String("source_sink_system") ||
      layer->customProperty(QStringLiteral("paleo.sourceSinkRef")).toBool()) {
    layer->setCustomProperty(QStringLiteral("paleo.sourceSinkRef"), true);
    applySourceArrowRefStyle(qobject_cast<QgsVectorLayer *>(layer));
    const QString srcPath = layer->source();
    const int pipePos = srcPath.indexOf(QLatin1String("|layername="));
    const QString gpkgPath = pipePos >= 0 ? srcPath.left(pipePos) : srcPath;
    auto sinks = std::make_unique<QgsVectorLayer>(
        gpkgPath + QStringLiteral("|layername=sinks"), QStringLiteral("sinks"), QStringLiteral("ogr"));
    if (sinks && sinks->isValid()) {
      MappingArtifactWriter::restoreVectorCrs(sinks.get());
      applySinkPolygonRefStyle(sinks.get());
      sinks->setParent(canvas());
      m_companionLayer = sinks.release();
      setLayers({layer, m_companionLayer.data()});
    }
    m_facies = false;
    m_schema = {
      QVariantMap{{"name", tr("物源点（方位箭头）")}, {"color", QStringLiteral("#D94E28")}},
      QVariantMap{{"name", tr("汇多边形")}, {"color", QStringLiteral("#2B7CB3")}},
    };
    zoomToFullExtent();
    m_link = new MapCanvasLink(m_mainCanvas, canvas(), this, false);
    updateLink();
    updateLegend();
    return;
  }
  // Keep explicit display choices; prediction products retain microfacies
  // when older versions still store the generic automatic mode.
  layer->setCustomProperty("paleo/faciesDisplayMode", FaciesHierarchy::productDisplayMode(kind,
      metadata.value("display_mode", layer->customProperty("paleo/faciesDisplayMode", "auto")).toString()));
  // 相类固定：调用方给出的固定（主图当前或版本记录）优先，否则保留图层自带属性。
  if (metadata.contains("pinned_levels"))
    layer->setCustomProperty("paleo/faciesPinnedLevels", FaciesHierarchy::encodePins(
        FaciesHierarchy::parsePins(metadata.value("pinned_levels").toString())));
  const auto valueSource = metadata.value("value_source").toString();
  const bool analysis = paleo::singlefactor::isAnalysisFactorRaster(kind, valueSource);
  const bool cartographic = paleo::singlefactor::rejectsQuantitativeUse(kind, valueSource);
  m_facies = !kind.startsWith(QLatin1String("constraint")) && !analysis && !cartographic && !m_schema.isEmpty();
  if (paleo::seismic::isRawClusterProduct(kind)) {
    const auto ids = metadata.value("cluster_ids").toList();
    QgisStyleService::applySeismicClusterStyle(layer, ids);
    m_facies = false;
    m_schema = QgisStyleService::seismicClusterLegend(ids);
  } else if (analysis || cartographic) {
    m_schema.clear();
    if (auto *raster = qobject_cast<QgsRasterLayer *>(layer)) {
      FactorStyleWriter::applyTo(raster, metadata.value("factor_id").toString());
      if (raster->renderer())
        for (const auto &entry : raster->renderer()->legendSymbologyItems())
          m_schema << QVariantMap{{"name", entry.first}, {"color", entry.second.name()}};
    }
  } else if (kind == QLatin1String("contour_lines")) {
    m_schema.clear();
    FactorStyleWriter::applyContours(qobject_cast<QgsVectorLayer *>(layer));
  }
  zoomToFullExtent();
  // 构造时不联动：独立浏览或隐藏面板换源不应先跳到主图范围。
  m_link = new MapCanvasLink(m_mainCanvas, canvas(), this, false);
  updateLink();
  updateLegend();
}

void MappingReferenceCanvas::clearReference()
{
  delete m_link;
  m_link = nullptr;
  cancelRendering();
  setLayers({});
  delete m_companionLayer.data();
  m_companionLayer = nullptr;
  delete m_layer.data();
  m_layer = nullptr;
  m_schema.clear();
  m_legendLevel.clear();
  m_facies = false;
  emit legendChanged({});
}

void MappingReferenceCanvas::updateLegend()
{
  if (!m_layer) return;
  auto entries = m_schema;
  if (m_facies) {
    const auto level = FaciesHierarchy::resolveLevel(m_layer->customProperty("paleo/faciesDisplayMode", "auto").toString(),
        canvas()->scale(), FaciesDisplaySettings::instance().thresholds());
    if (m_legendLevel == level) return;
    entries = FaciesHierarchyRenderer::apply(m_layer, m_schema, level);
    m_legendLevel = level;
  }
  if (!entries.isEmpty() && (entries.first().toMap().contains("cluster_id") ||
                             m_layer->customProperty(QStringLiteral("paleo.sourceSinkRef")).toBool()))
    emit legendChanged(entries);
  else
    emit legendChanged(FaciesMapLegend::symbolEntries(m_layer, entries));
}

void MappingReferenceCanvas::setLinked(bool linked)
{
  m_linked = linked;
  updateLink();
}

void MappingReferenceCanvas::setViewActive(bool active)
{
  m_active = active;
  updateLink();
  if (!active) cancelRendering();
}

void MappingReferenceCanvas::updateLink()
{
  if (m_link) m_link->setEnabled(m_active && m_linked);
}

QString referenceProjectFilePath(const QgsProject *project)
{
  return project ? project->fileName() : QString();
}

void MappingReferenceCanvas::resizeEvent(QResizeEvent *event)
{
  PreviewMapCanvas::resizeEvent(event);
  // 原生画布调整大小时保留原比例尺；布局落定后再跟随主图，避免拆分面板
  // 后只对齐中心、参考范围却仍沿用拆分前的宽高比。
  if (m_resizeSyncQueued) return;
  m_resizeSyncQueued = true;
  QMetaObject::invokeMethod(this, [this] {
    m_resizeSyncQueued = false;
    updateLink();
  }, Qt::QueuedConnection);
}
