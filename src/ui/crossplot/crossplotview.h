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

namespace paleo::crossplot {

class CrossplotPanel;

struct CrossplotViewHooks {
  QPointer<paleo::workspace::ViewLinkageHub> linkageHub;
  std::function<void(CrossplotPanel *)> onPanelCreated;
};

// 交会图与机器学习分类视图（实现 IPaleoView，复用既有 CrossplotPanel）。
class PALEO_DOMAIN_UI_WELLS_EXPORT CrossplotView final
    : public QWidget,
      public paleo::workspace::IPaleoView {
  Q_OBJECT
public:
  explicit CrossplotView(const QString &instanceId,
                         CrossplotViewHooks hooks = {},
                         QWidget *parent = nullptr);
  ~CrossplotView() override;

  CrossplotPanel *panel() const { return m_panel; }

  // IPaleoView contract
  QString viewInstanceId() const override { return m_instanceId; }
  QString viewTypeId() const override;
  QWidget *widget() const override { return const_cast<CrossplotView *>(this); }
  paleo::workspace::DataItemRef primaryItem() const override { return m_primaryItem; }
  QList<paleo::workspace::DataItemRef> boundItems() const override;
  paleo::VoidResult bindPrimary(const paleo::workspace::DataItemRef &item) override;
  QString title() const override;
  bool isDirty() const override { return false; }
  bool mayClose() override { return true; }
  paleo::workspace::ViewStatusReadout statusReadout() const override { return m_statusReadout; }
  paleo::workspace::LinkageChannel linkageChannel() const override { return m_channel; }
  void setLinkageChannel(paleo::workspace::LinkageChannel channel) override;
  void onLinkageEvent(const paleo::workspace::ViewLinkageEvent &event) override;
  QVariantMap saveViewState() const override;
  paleo::VoidResult restoreViewState(const QVariantMap &state) override;

signals:
  void statusReadoutChanged(const paleo::workspace::ViewStatusReadout &readout);
  void titleChanged(const QString &title);

private:
  QString m_instanceId;
  CrossplotViewHooks m_hooks;
  paleo::workspace::DataItemRef m_primaryItem;
  CrossplotPanel *m_panel = nullptr;
  paleo::workspace::LinkageChannel m_channel = paleo::workspace::LinkageChannel::A;
  paleo::workspace::ViewStatusReadout m_statusReadout;
};

PALEO_DOMAIN_UI_WELLS_EXPORT std::shared_ptr<paleo::workspace::IPaleoViewFactory>
createCrossplotViewFactory(CrossplotViewHooks hooks = {});

} // namespace paleo::crossplot
