// 层：视图
#pragma once
#include "domain/paleoexport.h"

#include "ui/host/ipaleoview.h"

#include <QPointer>
#include <QString>
#include <QWidget>

#include <functional>
#include <memory>

class SelectionContext;

namespace paleo::workspace {
class TimeDepthBridge;
class ViewLinkageHub;
}

namespace WellComposite {

class WellCompositePanel;

struct WellCompositeViewHooks {
  QPointer<SelectionContext> selection;
  QPointer<paleo::workspace::ViewLinkageHub> linkageHub;
  const paleo::workspace::TimeDepthBridge *timeDepthBridge = nullptr;
  std::function<bool()> isReadOnly;
  std::function<void(WellCompositePanel *, const paleo::workspace::DataItemRef &)> loadWellData;
  std::function<bool(const paleo::workspace::DataItemRef &, QString *wellId,
                     QString *wellName, QPointF *mapPoint, QString *crsWktOrAuthId)> resolveWellLocation;
  // 视图面板创建后的派生 sink 接线（壳传入 WellCompositeDerivedSink::watchPanel）。
  std::function<void(WellCompositePanel *)> watchDerivedSink;
  std::function<void(class WellCompositeView *)> onViewCreated;
};

// 多实例单井综合柱状图视图（实现 IPaleoView，可嵌入原生 DockHost 分屏与主标签页）。
// 直接复用既有 WellCompositePanel，提供深度读数广播、只读/编辑会话适配与联动频道接入。
class PALEO_DOMAIN_UI_WELLS_EXPORT WellCompositeView final
    : public QWidget,
      public paleo::workspace::IPaleoView {
  Q_OBJECT
public:
  explicit WellCompositeView(const QString &instanceId,
                             WellCompositeViewHooks hooks = {},
                             QWidget *parent = nullptr);
  ~WellCompositeView() override;

  WellCompositePanel *panel() const { return m_panel; }
  void setEmbeddedChromeVisible(bool visible);
  bool isEmbeddedChromeVisible() const;
  bool isFloating() const { return m_floating; }
  void publishCompanionFootprint();
  bool isReadOnly() const { return m_readOnly; }
  void setReadOnly(bool readOnly);

  // IPaleoView contract
  QString viewInstanceId() const override { return m_instanceId; }
  QString viewTypeId() const override;
  QWidget *widget() const override { return const_cast<WellCompositeView *>(this); }
  QWidget *createContextToolWidget(QWidget *parent) override;
  paleo::workspace::DataItemRef primaryItem() const override { return m_primaryItem; }
  QList<paleo::workspace::DataItemRef> boundItems() const override;
  paleo::VoidResult bindPrimary(const paleo::workspace::DataItemRef &item) override;
  QString title() const override;
  bool isDirty() const override;
  bool mayClose() override;
  paleo::workspace::IViewEditSession *editSession() const override { return m_editSession.get(); }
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
  void publishDepthReadout(double depth);
  void reapplyReadOnlyToPanel();

  QString m_instanceId;
  WellCompositeViewHooks m_hooks;
  paleo::workspace::DataItemRef m_primaryItem;
  WellCompositePanel *m_panel = nullptr;
  std::unique_ptr<paleo::workspace::IViewEditSession> m_editSession;
  paleo::workspace::LinkageChannel m_channel = paleo::workspace::LinkageChannel::A;
  paleo::workspace::ViewStatusReadout m_statusReadout;
  bool m_readOnly = false;
  bool m_applyingRemoteLinkage = false;
  bool m_shellManagedChrome = false;
  bool m_floating = false;
};

PALEO_DOMAIN_UI_WELLS_EXPORT std::shared_ptr<paleo::workspace::IPaleoViewFactory>
createWellCompositeViewFactory(WellCompositeViewHooks hooks = {});

} // namespace WellComposite
