// 层：视图
#pragma once

#include "domain/paleoexport.h"
#include "ui/host/ipaleoview.h"

#include <QHash>
#include <QPointer>
#include <QString>
#include <QWidget>

#include <functional>
#include <memory>

class Map2DViewHost;
class QgisCanvasController;
class QgisProjectService;
class QLabel;
class QMenu;
class QSplitter;
class QToolButton;

namespace paleo::workspace {
class ViewLinkageHub;
}

struct Map2DViewHooks {
  QPointer<QgisProjectService> projectSvc;
  QPointer<QgisCanvasController> referenceCanvasCtl;
  QPointer<paleo::workspace::ViewLinkageHub> linkageHub;
  std::function<QString(const paleo::workspace::DataItemRef &)> resolveItemTitle;
  std::function<void(const QStringList &, const QStringList &, const QStringList &)> onOverlayDropped;
  std::function<void(const paleo::workspace::DataItemRef &)> onCompanionObjectClicked;
  std::function<void(const paleo::workspace::DataItemRef &)> onCompanionObjectDoubleClicked;
  std::function<void(const QString &layerId)> onLayerPropertiesRequested;
  std::function<void(const QString &layerId)> onAttributeTableRequested;
    std::function<void(const QString &kind)> onNewSourceSinkLayerRequested;
};

// 多实例 2D 地图视图（实现 IPaleoView，可嵌入 CompositeViewTab 分屏与主标签页）。
// 仅依赖 src/qgis/map2dviewhost.h 无头接口，不直接包含任何 qgs*.h。
class PALEO_DOMAIN_UI_WELLS_EXPORT Map2DView final
    : public QWidget,
      public paleo::workspace::IPaleoView {
  Q_OBJECT
public:
  explicit Map2DView(const QString &instanceId,
                     Map2DViewHooks hooks = {},
                     QWidget *parent = nullptr);
  ~Map2DView() override;

  Map2DViewHost *host() const { return m_host; }
  bool syncViewport() const { return m_syncViewport; }
  void setSyncViewport(bool sync);
  void setEmbeddedToolbarVisible(bool visible);
  bool ensureExtentVisible(double minX, double minY, double maxX, double maxY, const QString &crsAuthId = {});
  bool isEmbeddedToolbarVisible() const;
  void setLayerPanelVisible(bool visible);
  bool isLayerPanelVisible() const;
  void setStylePanelVisible(bool visible);
  bool isStylePanelVisible() const;

  // IPaleoView contract
  QString viewInstanceId() const override { return m_instanceId; }
  QString viewTypeId() const override;
  QWidget *widget() const override { return const_cast<Map2DView *>(this); }
  paleo::workspace::DataItemRef primaryItem() const override { return m_primaryItem; }
  QList<paleo::workspace::DataItemRef> boundItems() const override;
  paleo::VoidResult bindPrimary(const paleo::workspace::DataItemRef &item) override;
  paleo::VoidResult addOverlayItem(const paleo::workspace::DataItemRef &item) override;
  bool removeOverlayItem(const paleo::workspace::DataItemRef &item) override;
  QString title() const override;
  bool isDirty() const override { return false; }
  bool mayClose() override { return true; }
  QWidget *createContextToolWidget(QWidget *parent) override;
  paleo::workspace::ViewStatusReadout statusReadout() const override { return m_statusReadout; }
  paleo::workspace::LinkageChannel linkageChannel() const override { return m_channel; }
  void setLinkageChannel(paleo::workspace::LinkageChannel channel) override;
  void onLinkageEvent(const paleo::workspace::ViewLinkageEvent &event) override;
  void prepareForReparent(bool toFloating) override;
  void finishReparent(bool isFloating) override;
  QVariantMap saveViewState() const override;
  paleo::VoidResult restoreViewState(const QVariantMap &state) override;

signals:
  void statusReadoutChanged(const paleo::workspace::ViewStatusReadout &readout);
  void titleChanged(const QString &title);
  void companionObjectClicked(const paleo::workspace::DataItemRef &objectRef);
  void companionObjectDoubleClicked(const paleo::workspace::DataItemRef &objectRef);

private:
  QWidget *buildMiniToolbar(QWidget *parent);
  QWidget *buildLayerDrawer(QWidget *parent);
  void wireHostSignals();
  void syncActiveToolButtons(const QString &toolId);
  void refreshMetricsReadout();
  void refreshLayerList();
  void rebuildThemeMenu();
  void syncThemeButtonText();

  QString m_instanceId;
  Map2DViewHooks m_hooks;
  paleo::workspace::DataItemRef m_primaryItem;
  QList<paleo::workspace::DataItemRef> m_overlayItems;
  QSplitter *m_splitter = nullptr;
  QWidget *m_layerDrawer = nullptr;
  QLabel *m_layerDrawerMode = nullptr;
  QWidget *m_layerTreeWidget = nullptr;
  QWidget *m_styleDrawer = nullptr;
  QWidget *m_liveStylingWidget = nullptr;
  QToolButton *m_layersBtn = nullptr;
  QToolButton *m_styleBtn = nullptr;
  QPointer<QToolButton> m_ctxLayersBtn;
  QPointer<QToolButton> m_ctxStyleBtn;
  Map2DViewHost *m_host = nullptr;
  QWidget *m_miniToolbar = nullptr;
  QToolButton *m_themeBtn = nullptr;
  QMenu *m_themeMenu = nullptr;
  QToolButton *m_syncBtn = nullptr;
  QPointer<QToolButton> m_ctxSyncBtn;
  QHash<QString, QPointer<QToolButton>> m_miniToolBtns;
  QHash<QString, QPointer<QToolButton>> m_ctxToolBtns;
  QString m_measureText;
  paleo::workspace::LinkageChannel m_channel = paleo::workspace::LinkageChannel::A;
  paleo::workspace::ViewStatusReadout m_statusReadout;
  bool m_syncViewport = true;
  bool m_layerPanelVisible = false;
  bool m_stylePanelVisible = false;
  bool m_applyingRemoteViewport = false;
  bool m_reparenting = false;
  bool m_reparentHasExtent = false;
  double m_reparentMinX = 0.0;
  double m_reparentMinY = 0.0;
  double m_reparentMaxX = 0.0;
  double m_reparentMaxY = 0.0;
  QString m_reparentCrsAuthId;
  QString m_reparentToolId;
};

PALEO_DOMAIN_UI_WELLS_EXPORT std::shared_ptr<paleo::workspace::IPaleoViewFactory>
createMap2DViewFactory(Map2DViewHooks hooks = {});
