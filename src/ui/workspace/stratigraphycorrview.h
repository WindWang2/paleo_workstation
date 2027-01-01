// 层：视图
#pragma once

#include "domain/paleoexport.h"
#include "domain/workspace/spatialcompanionfootprint.h"
#include "ui/host/ipaleoview.h"

#include <QPointer>
#include <QString>
#include <QWidget>

#include <functional>
#include <memory>

class StratigraphyPage;
class StratigraphyWorkflow;
struct StratigraphyWellPoint;

namespace paleo::workspace {
class ViewLinkageHub;
}

struct StratigraphyCorrViewHooks {
  QPointer<StratigraphyWorkflow> workflow;
  QPointer<paleo::workspace::ViewLinkageHub> linkageHub;
  std::function<QVector<StratigraphyWellPoint>()> resolveWellPoints;
};

// 地层对比视图（实现 IPaleoView，替代 kStratigraphyCorr 占位视图）。
// 复用既有 StratigraphyPage；无 workflow 时展示诚实空态，避免空指针访问。
class StratigraphyCorrView final
    : public QWidget,
      public paleo::workspace::IPaleoView {
  Q_OBJECT
public:
  explicit StratigraphyCorrView(const QString &instanceId,
                                StratigraphyCorrViewHooks hooks = {},
                                QWidget *parent = nullptr);
  ~StratigraphyCorrView() override;

  StratigraphyPage *page() const { return m_page; }
  void publishCompanionFootprint();
  void setCompanionVisualState(paleo::workspace::CompanionVisualState state);
  paleo::workspace::CompanionVisualState companionVisualState() const { return m_visualState; }

  // IPaleoView contract
  QString viewInstanceId() const override { return m_instanceId; }
  QString viewTypeId() const override;
  QWidget *widget() const override { return const_cast<StratigraphyCorrView *>(this); }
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

signals:
  void statusReadoutChanged(const paleo::workspace::ViewStatusReadout &readout);
  void titleChanged(const QString &title);

private:
  QString m_instanceId;
  StratigraphyCorrViewHooks m_hooks;
  paleo::workspace::DataItemRef m_primaryItem;
  StratigraphyPage *m_page = nullptr;
  paleo::workspace::LinkageChannel m_channel = paleo::workspace::LinkageChannel::A;
  paleo::workspace::CompanionVisualState m_visualState = paleo::workspace::CompanionVisualState::Active;
  paleo::workspace::ViewStatusReadout m_statusReadout;
};

std::shared_ptr<paleo::workspace::IPaleoViewFactory>
createStratigraphyCorrViewFactory(StratigraphyCorrViewHooks hooks = {});
