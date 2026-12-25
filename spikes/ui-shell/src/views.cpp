#include "views.h"

#include "theme.h"

#include "domain/fspathutils.h"
#include "domain/seismic/sgyvolume.h"
#include "io/lasdoc.h"
#include "services/previewdoc.h"
#include "ui/seismic3d/seismic3dviewpanel.h"
#include "ui/seismic3d/seismic3dviewportwidget.h"
#include "ui/wellcomposite/wellcompositepanel.h"
#include "domain/wellcompositemodel.h"

#include <qgsapplication.h>
#include <qgsmapcanvas.h>
#include <qgsmaptoolpan.h>
#include <qgsproject.h>
#include <qgsvectorlayer.h>
#include <qgslayertreemodel.h>
#include <qgslayertreeview.h>
#include <qgsfillsymbol.h>
#include <qgsfillsymbollayer.h>
#include <qgslinesymbol.h>
#include <qgslinesymbollayer.h>
#include <qgsmarkersymbol.h>
#include <qgsmarkersymbollayer.h>
#include <qgssinglesymbolrenderer.h>
#include <qgscategorizedsymbolrenderer.h>
#include <qgspallabeling.h>
#include <qgsvectorlayerlabeling.h>
#include <qgsrulebasedrenderer.h>
#include <qgsproperty.h>
#include <qgscoordinatereferencesystem.h>
#include <qgstextformat.h>

#include <algorithm>
#include <cmath>
#include <limits>

#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPen>
#include <QVBoxLayout>
#include <QWebEngineView>
#include <QWebEnginePage>
#include <QUrl>

namespace spike {

namespace {

QString srcRoot() { return QStringLiteral(PALEO_UISHELL_SOURCE_DIR); }
QString dataDir() { return srcRoot() + QStringLiteral("/spikes/ui-shell/data"); }
QString testDir() { return srcRoot() + QStringLiteral("/testdata/project_area"); }

QgsVectorLayer *loadGeo(const QString &file, const QString &name, QStringList *warnings) {
  const QString path = dataDir() + QLatin1Char('/') + file;
  auto *l = new QgsVectorLayer(path, name, QStringLiteral("ogr"));
  if (!l->isValid()) {
    warnings->append(QStringLiteral("layer %1 无效: %2").arg(file, l->error().message()));
    return l;
  }
  l->setCrs(QgsCoordinateReferenceSystem(QStringLiteral("EPSG:32650")));
  QgsProject::instance()->addMapLayer(l);
  return l;
}

QgsSymbolLayer *fillLayer(const QColor &fill, const QColor &stroke, double wMm) {
  auto *sl = new QgsSimpleFillSymbolLayer();
  sl->setColor(fill);
  if (stroke.isValid()) {
    sl->setStrokeColor(stroke);
    sl->setStrokeWidth(wMm);
    sl->setStrokeWidthUnit(Qgis::RenderUnit::Millimeters);
    sl->setStrokeStyle(Qt::SolidLine);
  } else {
    sl->setStrokeStyle(Qt::NoPen);
  }
  return sl;
}

QgsSymbolLayer *lineLayer(const QColor &c, double wMm) {
  auto *sl = new QgsSimpleLineSymbolLayer();
  sl->setColor(c);
  sl->setWidth(wMm);
  sl->setWidthUnit(Qgis::RenderUnit::Millimeters);
  return sl;
}

QgsMarkerSymbol *wellSymbol() {
  auto *s = new QgsMarkerSymbol();
  s->deleteSymbolLayer(0);
  auto *sl = new QgsSimpleMarkerSymbolLayer(Qgis::MarkerShape::Circle, 2.6);
  sl->setColor(QColor(QStringLiteral("#1A1A1A")));
  sl->setStrokeColor(Qt::white);
  sl->setStrokeWidth(0.4);
  s->appendSymbolLayer(sl);
  return s;
}

QgsFillSymbol *fillSymbol(QgsSymbolLayer *sl) {
  auto *s = new QgsFillSymbol();
  s->deleteSymbolLayer(0);
  s->appendSymbolLayer(sl);
  return s;
}

QgsLineSymbol *lineSymbol(QgsSymbolLayer *sl) {
  auto *s = new QgsLineSymbol();
  s->deleteSymbolLayer(0);
  s->appendSymbolLayer(sl);
  return s;
}

// 右上角图例贴片 + 左上角指北针 + 左下角比例尺，都挂在画布上自己定位。
class CanvasOverlay final : public QWidget {
public:
  enum Kind { Legend, North, Scale };
  CanvasOverlay(Kind kind, QgsMapCanvas *canvas, const QList<QPair<QColor, QString>> &items)
      : QWidget(canvas), kind_(kind), items_(items) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    const auto &t = tokens();
    if (kind == Legend) {
      int w = 8;
      QFontMetrics fm(PaleoTheme::bodyFont(t.labelPt));
      for (const auto &it : items)
        w = std::max(w, fm.horizontalAdvance(it.second) + 8 + 16 + 16);
      setFixedSize(w, 8 + items_.size() * 18 + 4);
    } else if (kind == North) {
      setFixedSize(34, 44);
    } else {
      setFixedSize(90, 22);
    }
    move(anchorPos());
    canvas->installEventFilter(this);
    show();
  }

protected:
  bool eventFilter(QObject *o, QEvent *e) override {
    if (e->type() == QEvent::Resize)
      move(anchorPos());
    return QWidget::eventFilter(o, e);
  }

  void paintEvent(QPaintEvent *) override {
    const auto &t = tokens();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (kind_ == Legend) {
      p.setPen(t.border);
      p.setBrush(QColor(t.surface.red(), t.surface.green(), t.surface.blue(), 235));
      p.drawRoundedRect(rect().adjusted(0, 0, -1, -1), 4, 4);
      int y = 8;
      for (const auto &it : items_) {
        p.setPen(Qt::NoPen);
        p.setBrush(it.first);
        p.drawRect(10, y + 2, 12, 12);
        p.setPen(t.border);
        p.setBrush(Qt::NoBrush);
        p.drawRect(10, y + 2, 12, 12);
        p.setPen(t.text);
        p.setFont(PaleoTheme::bodyFont(t.labelPt));
        p.drawText(30, y + 2, width() - 36, 14, Qt::AlignVCenter, it.second);
        y += 18;
      }
      return;
    }
    if (kind_ == North) {
      p.setPen(Qt::NoPen);
      p.setBrush(QColor(t.surface.red(), t.surface.green(), t.surface.blue(), 235));
      p.drawRoundedRect(rect().adjusted(0, 0, -1, -1), 4, 4);
      p.setPen(QPen(t.text, 1.4));
      const int cx = width() / 2;
      p.drawLine(cx, 10, cx, 32);
      p.drawLine(cx, 10, cx - 4, 16);
      p.drawLine(cx, 10, cx + 4, 16);
      p.setFont(PaleoTheme::bodyFont(t.labelPt));
      p.drawText(0, 30, width(), 12, Qt::AlignHCenter, QStringLiteral("N"));
      return;
    }
    // Scale：固定 1km（地图比例尺由投影近似，演示贴片即可）。
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(t.surface.red(), t.surface.green(), t.surface.blue(), 235));
    p.drawRoundedRect(rect().adjusted(0, 0, -1, -1), 4, 4);
    p.setPen(QPen(t.text, 1.4));
    const int y = height() - 8;
    p.drawLine(10, y, 70, y);
    p.drawLine(10, y - 4, 10, y);
    p.drawLine(70, y - 4, 70, y);
    p.setFont(PaleoTheme::monoFont(t.labelPt));
    p.drawText(0, 2, 80, 12, Qt::AlignHCenter, QStringLiteral("1 km"));
  }

private:
  QPoint anchorPos() const {
    auto *c = qobject_cast<QWidget *>(parentWidget());
    const int m = 10;
    if (kind_ == Legend)
      return QPoint(c->width() - width() - m, m);
    if (kind_ == North)
      return QPoint(m, m);
    return QPoint(m, c->height() - height() - m);
  }
  Kind kind_;
  QList<QPair<QColor, QString>> items_;
};

QVector<WellComposite::CurveData> loadLasCurves(const QString &lasPath, QStringList *warnings) {
  QVector<WellComposite::CurveData> out;
  QStringList names;
  QList<LasCurve> curves;
  QString error;
  if (!PreviewDocService::lasAt(lasPath, &names, &curves, &error)) {
    warnings->append(QStringLiteral("LAS 解析失败 %1: %2").arg(lasPath, error));
    return out;
  }
  if (curves.size() < 2) {
    warnings->append(QStringLiteral("LAS 无曲线 %1").arg(lasPath));
    return out;
  }
  const auto &index = curves.first();
  static const char *kColors[] = {"#1B7A4B", "#C25E2E", "#2F6BB3", "#7A4FA3", "#8C6D1F",
                                  "#B03A5B"};
  int colorIdx = 0;
  for (int i = 1; i < curves.size() && out.size() < 5; ++i) {
    const auto &c = curves[i];
    WellComposite::CurveData cd;
    cd.name = c.name;
    cd.unit = c.unit;
    cd.color = QColor(QLatin1String(kColors[colorIdx++ % 6]));
    cd.depths.reserve(index.values.size());
    cd.values.reserve(c.values.size());
    float vMin = 1e30f, vMax = -1e30f;
    for (int j = 0; j < index.values.size(); ++j) {
      cd.depths.append(float(index.values[j]));
      const double v = j < c.values.size() ? c.values[j] : std::numeric_limits<double>::quiet_NaN();
      float fv;
      if (std::isnan(v) || v <= -999.0 || v >= 99999.0)
        fv = -9999.0f;
      else
        fv = float(v);
      cd.values.append(fv);
      if (fv != -9999.0f) {
        vMin = std::min(vMin, fv);
        vMax = std::max(vMax, fv);
      }
    }
    cd.minScale = vMin < vMax ? vMin : 0.f;
    cd.maxScale = vMin < vMax ? vMax : 100.f;
    out.append(cd);
  }
  return out;
}

} // namespace

SpikeViews createViews(QWidget *parent) {
  SpikeViews v;

  // ---- map：QgsMapCanvas + 真实矢量层 ----
  const QColor canvasBg(QStringLiteral("#F3F1E9")); // 画布数据底色（预览同款米色）
  auto *mapBox = new QWidget(parent);
  mapBox->setObjectName(QStringLiteral("view.map"));
  auto *mapLay = new QVBoxLayout(mapBox);
  mapLay->setContentsMargins(0, 0, 0, 0);
  mapLay->setSpacing(0);
  v.canvas = new QgsMapCanvas(mapBox);
  v.canvas->setObjectName(QStringLiteral("map.canvas"));
  v.canvas->setCanvasColor(canvasBg);
  v.canvas->enableAntiAliasing(true);
  v.canvas->setDestinationCrs(QgsCoordinateReferenceSystem(QStringLiteral("EPSG:32650")));
  v.canvas->setMapTool(new QgsMapToolPan(v.canvas));
  mapLay->addWidget(v.canvas);
  v.map = mapBox;

  const QColor lineGrey(QStringLiteral("#57616E"));
  const QColor ink(QStringLiteral("#1F2430"));

  // 相图：色值直接取属性 "color"（dissolve 后的面，边线并入 patches）。
  v.faciesLayer = loadGeo(QStringLiteral("facies.geojson"), QStringLiteral("相带"),
                          &v.warnings);
  if (v.faciesLayer->isValid()) {
    auto *fill = fillLayer(QColor(), QColor(), 0);
    fill->setDataDefinedProperty(QgsSymbolLayer::Property::FillColor,
                                 QgsProperty::fromField(QStringLiteral("color")));
    v.faciesLayer->setRenderer(new QgsSingleSymbolRenderer(fillSymbol(fill)));
    v.faciesLayer->setOpacity(0.96);
  }

  // 斑块边线：无填充，细浅灰描边。
  auto *patches = loadGeo(QStringLiteral("patches.geojson"), QStringLiteral("斑块"),
                          &v.warnings);
  if (patches->isValid())
    patches->setRenderer(new QgsSingleSymbolRenderer(
        fillSymbol(fillLayer(QColor(0, 0, 0, 0), QColor(70, 82, 95, 150), 0.13))));

  // 等值线：major 加粗深色，minor 细浅；标注只给 major。
  auto *contours = loadGeo(QStringLiteral("contours.geojson"), QStringLiteral("等值线"),
                           &v.warnings);
  if (contours->isValid()) {
    auto *root = new QgsRuleBasedRenderer::Rule(nullptr);
    auto *minor = new QgsRuleBasedRenderer::Rule(
        lineSymbol(lineLayer(QColor(96, 106, 118, 200), 0.15)), 0, 0,
        QStringLiteral("NOT \"major\""));
    auto *major = new QgsRuleBasedRenderer::Rule(
        lineSymbol(lineLayer(lineGrey, 0.32)), 0, 0, QStringLiteral("\"major\""));
    root->appendChild(minor);
    root->appendChild(major);
    contours->setRenderer(new QgsRuleBasedRenderer(root));
    QgsPalLayerSettings lbl;
    lbl.fieldName = QStringLiteral("level");
    lbl.drawLabels = true;
    lbl.placement = Qgis::LabelPlacement::Line;
    QgsTextFormat fmt;
    auto f = PaleoTheme::bodyFont(PaleoTheme::tokens().labelPt);
    f.setPointSizeF(6.5);
    fmt.setFont(f);
    fmt.setColor(ink);
    QgsTextBufferSettings buf;
    buf.setEnabled(true);
    buf.setSize(0.6);
    buf.setColor(Qt::white);
    fmt.setBuffer(buf);
    lbl.setFormat(fmt);
    lbl.dataDefinedProperties().setProperty(
        QgsPalLayerSettings::Property::Show,
        QgsProperty::fromExpression(QStringLiteral("\"major\"")));
    contours->setLabeling(new QgsVectorLayerSimpleLabeling(lbl));
    contours->setLabelsEnabled(true);
  }

  // 沉积韵律短线。
  auto *grains = loadGeo(QStringLiteral("grains.geojson"), QStringLiteral("韵律线"),
                         &v.warnings);
  if (grains->isValid())
    grains->setRenderer(
        new QgsSingleSymbolRenderer(lineSymbol(lineLayer(ink, 0.12))));

  // 井点：黑点白描 + 右侧标注。
  v.wellsLayer = loadGeo(QStringLiteral("wells.geojson"), QStringLiteral("井"),
                         &v.warnings);
  if (v.wellsLayer->isValid()) {
    v.wellsLayer->setRenderer(new QgsSingleSymbolRenderer(wellSymbol()));
    QgsPalLayerSettings lbl;
    lbl.fieldName = QStringLiteral("name");
    lbl.drawLabels = true;
    lbl.placement = Qgis::LabelPlacement::OrderedPositionsAroundPoint;
    lbl.dist = 1.6;
    QgsTextFormat fmt;
    auto f = PaleoTheme::bodyFont(PaleoTheme::tokens().labelPt);
    f.setPointSizeF(7);
    f.setWeight(QFont::DemiBold);
    fmt.setFont(f);
    fmt.setColor(ink);
    QgsTextBufferSettings buf;
    buf.setEnabled(true);
    buf.setSize(0.7);
    buf.setColor(QColor(255, 255, 255, 200));
    fmt.setBuffer(buf);
    lbl.setFormat(fmt);
    v.wellsLayer->setLabeling(new QgsVectorLayerSimpleLabeling(lbl));
    v.wellsLayer->setLabelsEnabled(true);
  }

  // 工区边界。
  auto *survey = loadGeo(QStringLiteral("survey.geojson"), QStringLiteral("工区"),
                         &v.warnings);
  if (survey->isValid())
    survey->setRenderer(new QgsSingleSymbolRenderer(
        fillSymbol(fillLayer(QColor(0, 0, 0, 0), QColor(55, 65, 81), 0.5))));

  v.canvas->setLayers({v.wellsLayer, grains, contours, survey, patches, v.faciesLayer});
  v.canvas->zoomToFullExtent();
  v.canvas->zoomByFactor(1.04);

  const QList<QPair<QColor, QString>> legend{
      {QColor(QStringLiteral("#DCAF69")), QStringLiteral("水下分流河道")},
      {QColor(QStringLiteral("#E9B595")), QStringLiteral("河口坝")},
      {QColor(QStringLiteral("#DBDDA9")), QStringLiteral("席状砂")},
      {QColor(QStringLiteral("#ABD0C0")), QStringLiteral("分流间湾")},
      {QColor(QStringLiteral("#D5D9D5")), QStringLiteral("未指派")}};
  new CanvasOverlay(CanvasOverlay::Legend, v.canvas, legend);
  new CanvasOverlay(CanvasOverlay::North, v.canvas, {});
  new CanvasOverlay(CanvasOverlay::Scale, v.canvas, {});

  // ---- seismic3d：真实 3D 面板 + survey_3d.sgy ----
  v.seismic = new seismic::Seismic3DViewPanel(parent);
  v.seismic->setObjectName(QStringLiteral("view.seismic3d"));
  v.viewport = v.seismic->viewport();
  const QString sgy = testDir() + QStringLiteral("/survey_3d.sgy");
  if (QFileInfo::exists(sgy)) {
    auto vol = std::make_shared<seismic::SgyVolume>();
    std::string err;
    if (vol->Load(paleo::toFsPath(sgy), err))
      v.seismic->setVolume(vol);
    else
      v.warnings.append(QStringLiteral("SEG-Y 装载失败 %1: %2")
                            .arg(sgy, QString::fromStdString(err)));
  } else {
    v.warnings.append(QStringLiteral("缺测试体 %1").arg(sgy));
  }

  // ---- web：Office 编辑器替身（本地高暗静态页）----
  v.web = new QWebEngineView(parent);
  v.web->setObjectName(QStringLiteral("view.web"));
  v.web->setContextMenuPolicy(Qt::NoContextMenu);
  v.web->load(QUrl::fromLocalFile(dataDir() + QStringLiteral("/web.html")));

  // ---- well：真实单井综合图 + A1.Las ----
  v.well = new WellComposite::WellCompositePanel(parent);
  v.well->setObjectName(QStringLiteral("view.well"));
  const QString las = testDir() + QStringLiteral("/A1.Las");
  if (QFileInfo::exists(las)) {
    const auto curves = loadLasCurves(las, &v.warnings);
    if (!curves.isEmpty())
      v.well->loadLasCurves(QStringLiteral("A1"), curves, {});
    else
      v.warnings.append(QStringLiteral("A1.Las 无可绘曲线"));
  } else {
    v.warnings.append(QStringLiteral("缺测试井 %1").arg(las));
  }

  // ---- 侧栏下半：原生层树（LayerTreePanel 属 paleo_ui_shell，未链入）----
  v.layerTree = new QgsLayerTreeView(parent);
  v.layerTree->setObjectName(QStringLiteral("sidebar.layerTree"));
  auto *model = new QgsLayerTreeModel(QgsProject::instance()->layerTreeRoot(), v.layerTree);
  model->setFlag(QgsLayerTreeModel::AllowNodeReorder);
  model->setFlag(QgsLayerTreeModel::AllowNodeRename);
  model->setFlag(QgsLayerTreeModel::AllowNodeChangeVisibility);
  model->setFlag(QgsLayerTreeModel::ShowLegend);
  v.layerTree->setModel(model);
  v.layerTree->setHeaderHidden(true);

  return v;
}

} // namespace spike
