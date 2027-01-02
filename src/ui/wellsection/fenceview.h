// 层：视图
#pragma once

#include "domain/paleoexport.h"
#include "domain/workspace/spatialcompanionfootprint.h"
#include "ui/host/ipaleoview.h"
#include "wellsectionpanel.h"

#include <QPointer>
#include <QString>
#include <QWidget>

#include <functional>
#include <memory>

class WellSectionFenceWidget;

namespace paleo::workspace {
class ViewLinkageHub;
}

struct FenceViewHooks {
  std::function<WellSectionFenceWidget *(QWidget *parent)> createFence;
  QPointer<paleo::workspace::ViewLinkageHub> linkageHub;
};

// 多实例栅状图视图（实现 IPaleoView，复用既有 WellSectionFenceWidget）。
class PALEO_DOMAIN_UI_WELLS_EXPORT FenceView final
    : public QWidget,
      public paleo::workspace::IPaleoView {
  Q_OBJECT
public:
  explicit FenceView(const QString &instanceId,
                     FenceViewHooks hooks = {},
                     QWidget *parent = nullptr);
  ~FenceView() override;

  WellSectionFenceWidget *fenceWidget() const { return m_fence; }
  // 井选项刷新入口（同步选井列表、自动布点输入、井网预览与伴随足迹）。
  void setChoices(const QVector<WellSectionPanel::WellChoice> &choices);
  void publishCompanionFootprint();
  void setCompanionVisualState(paleo::workspace::CompanionVisualState state);
  paleo::workspace::CompanionVisualState companionVisualState() const { return m_visualState; }

  // IPaleoView contract
  QString viewInstanceId() const override { return m_instanceId; }
  QString viewTypeId() const override;
  QWidget *widget() const override { return const_cast<FenceView *>(this); }
  QWidget *createContextToolWidget(QWidget *parent) override;
  paleo::workspace::DataItemRef primaryItem() const override { return m_primaryItem; }
  QList<paleo::workspace::DataItemRef> boundItems() const override;
  paleo::VoidResult bindPrimary(const paleo::workspace::DataItemRef &item) override;
  QString title() const override;
  bool isDirty() const override { return false; }
  bool mayClose() override { return true; }
  paleo::workspace::ViewStatusReadout statusReadout() const override { return m_statusReadout; }
  paleo::workspace::LinkageChannel linkageChannel() const override { return m_channel; }
  void setLinkageChannel(paleo::workspace::LinkageChannel channel) override;
  QVariantMap saveViewState() const override;
  paleo::VoidResult restoreViewState(const QVariantMap &state) override;

signals:
  void statusReadoutChanged(const paleo::workspace::ViewStatusReadout &readout);
  void titleChanged(const QString &title);

private:
  void refreshReadout();

  QString m_instanceId;
  FenceViewHooks m_hooks;
  paleo::workspace::DataItemRef m_primaryItem;
  WellSectionFenceWidget *m_fence = nullptr;
  paleo::workspace::LinkageChannel m_channel = paleo::workspace::LinkageChannel::A;
  paleo::workspace::CompanionVisualState m_visualState = paleo::workspace::CompanionVisualState::Active;
  paleo::workspace::ViewStatusReadout m_statusReadout;
};

PALEO_DOMAIN_UI_WELLS_EXPORT std::shared_ptr<paleo::workspace::IPaleoViewFactory>
createFenceViewFactory(FenceViewHooks hooks = {});
