// 层：视图
#pragma once

#include "domain/paleoexport.h"
#include "ui/host/ipaleoview.h"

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
class QTreeWidget;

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

  // IPaleoView contract
  QString viewInstanceId() const override { return m_instanceId; }
  QString viewTypeId() const override;
  QWidget *widget() const override { return const_cast<Map2DView *>(this); }
  paleo::workspace::DataItemRef primaryItem() const override { return m_primaryItem; }
  QList<paleo::workspace::DataItemRef> boundItems() const override;
  paleo::VoidResult bindPrimary(const paleo::workspace::DataItemRef &item) override;
  QString title() const override;
  bool isDirty() const override { return false; }
  bool mayClose() override { return true; }
  QWidget *createContextToolWidget(QWidget *parent) override;
  paleo::workspace::ViewStatusReadout statusReadout() const override { return m_statusReadout; }
  paleo::workspace::LinkageChannel linkageChannel() const override { return m_channel; }
  void setLinkageChannel(paleo::workspace::LinkageChannel channel) override;
  void onLinkageEvent(const paleo::workspace::ViewLinkageEvent &event) override;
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
  void refreshMetricsReadout();
  void refreshLayerList();
  void rebuildThemeMenu();
  void syncThemeButtonText();

  QString m_instanceId;
  Map2DViewHooks m_hooks;
  paleo::workspace::DataItemRef m_primaryItem;
  QSplitter *m_splitter = nullptr;
  QWidget *m_layerDrawer = nullptr;
  QLabel *m_layerDrawerMode = nullptr;
  QTreeWidget *m_layerTree = nullptr;
  QToolButton *m_layersBtn = nullptr;
  QPointer<QToolButton> m_ctxLayersBtn;
  Map2DViewHost *m_host = nullptr;
  QWidget *m_miniToolbar = nullptr;
  QToolButton *m_themeBtn = nullptr;
  QMenu *m_themeMenu = nullptr;
  QToolButton *m_syncBtn = nullptr;
  QPointer<QToolButton> m_ctxSyncBtn;
  paleo::workspace::LinkageChannel m_channel = paleo::workspace::LinkageChannel::A;
  paleo::workspace::ViewStatusReadout m_statusReadout;
  bool m_syncViewport = true;
  bool m_layerPanelVisible = false;
  bool m_applyingRemoteViewport = false;
};

PALEO_DOMAIN_UI_WELLS_EXPORT std::shared_ptr<paleo::workspace::IPaleoViewFactory>
createMap2DViewFactory(Map2DViewHooks hooks = {});
