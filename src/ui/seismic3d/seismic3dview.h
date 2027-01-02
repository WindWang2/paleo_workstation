// 层：视图
#pragma once

#include "domain/paleoexport.h"
#include "ui/host/ipaleoview.h"

#include <QPointer>
#include <QString>
#include <QWidget>

#include <functional>
#include <memory>

namespace paleo::workspace {
class ViewLinkageHub;
}

namespace seismic {

class SeismicTaskService;
class Seismic3DViewPanel;

struct Seismic3DViewHooks {
  QPointer<SeismicTaskService> taskService;
  QPointer<paleo::workspace::ViewLinkageHub> linkageHub;
  std::function<void(class Seismic3DView *)> onViewCreated;
};

// 多实例三维地震视图（实现 IPaleoView，可嵌入原生 DockHost 分屏与主标签页）。
// 直接复用既有 Seismic3DViewPanel，提供 IL/XL/Z 读数广播、联动频道注册及状态持久化。
class PALEO_DOMAIN_UI_SEISMIC_EXPORT Seismic3DView final
    : public QWidget,
      public paleo::workspace::IPaleoView {
  Q_OBJECT
public:
  explicit Seismic3DView(const QString &instanceId,
                         Seismic3DViewHooks hooks = {},
                         QWidget *parent = nullptr);
  ~Seismic3DView() override;

  Seismic3DViewPanel *panel() const { return m_panel; }
  void setEmbeddedChromeVisible(bool visible);
  bool isEmbeddedChromeVisible() const;
  bool isFloating() const { return m_floating; }
  void publishCompanionFootprints();
  void setCustomSurveyFootprint(const QVector<QPointF> &corners, const QString &label = {});

  // IPaleoView contract
  QString viewInstanceId() const override { return m_instanceId; }
  QString viewTypeId() const override;
  QWidget *widget() const override { return const_cast<Seismic3DView *>(this); }
  QWidget *createContextToolWidget(QWidget *parent) override;
  paleo::workspace::DataItemRef primaryItem() const override { return m_primaryItem; }
  QList<paleo::workspace::DataItemRef> boundItems() const override;
  paleo::VoidResult bindPrimary(const paleo::workspace::DataItemRef &item) override;
  paleo::VoidResult addOverlayItem(const paleo::workspace::DataItemRef &item) override;
  bool removeOverlayItem(const paleo::workspace::DataItemRef &item) override;
  QString title() const override;
  bool isDirty() const override { return false; }
  bool mayClose() override { return true; }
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

private:
  void wirePanelSignals();
  void publishSliceReadout();
  void publishSliceFocus();

  QString m_instanceId;
  Seismic3DViewHooks m_hooks;
  paleo::workspace::DataItemRef m_primaryItem;
  QList<paleo::workspace::DataItemRef> m_overlayItems;
  Seismic3DViewPanel *m_panel = nullptr;
  paleo::workspace::LinkageChannel m_channel = paleo::workspace::LinkageChannel::A;
  paleo::workspace::ViewStatusReadout m_statusReadout;
  QVector<QPointF> m_customCorners;
  QString m_customSurveyLabel;
  bool m_applyingRemoteLinkage = false;
  bool m_shellManagedChrome = false;
  bool m_floating = false;
};

PALEO_DOMAIN_UI_SEISMIC_EXPORT std::shared_ptr<paleo::workspace::IPaleoViewFactory>
createSeismic3DViewFactory(Seismic3DViewHooks hooks = {});

} // namespace seismic
