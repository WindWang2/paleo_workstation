// P0 spike：四个真实视图 + 图例/指北针/比例尺覆盖 + 侧栏层树。
// 数据全部来自本仓：GeoJSON（spikes/ui-shell/data，gen_geojson.mjs 生成）、
// testdata SEG-Y / LAS。objectName 非空且唯一——probe 经它核对控件身份。
#pragma once

#include <QString>
#include <QStringList>

class QWebEngineView;
class QWidget;
class QgsMapCanvas;
class QgsVectorLayer;
class QgsLayerTreeView;

namespace seismic {
class Seismic3DViewPanel;
class Seismic3DViewportWidget;
class SgyVolume;
} // namespace seismic
namespace WellComposite {
class WellCompositePanel;
}

namespace spike {

struct SpikeViews {
  QWidget *map = nullptr; // 画布容器（objectName "view.map"）
  QgsMapCanvas *canvas = nullptr;
  QgsVectorLayer *faciesLayer = nullptr;   // --dialogs 用
  QgsVectorLayer *wellsLayer = nullptr;
  seismic::Seismic3DViewPanel *seismic = nullptr; // "view.seismic3d"
  seismic::Seismic3DViewportWidget *viewport = nullptr;
  QWebEngineView *web = nullptr;                  // "view.web"
  WellComposite::WellCompositePanel *well = nullptr; // "view.well"
  QgsLayerTreeView *layerTree = nullptr;
  QStringList warnings; // 装失败的资源如实记账，不静默
};

// 只建控件与数据，不等 GL/web 就绪（就绪等待在 main 里做）。
SpikeViews createViews(QWidget *parent = nullptr);

} // namespace spike
