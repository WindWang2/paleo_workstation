// 层：视图
#pragma once

#include "catalog/catalogquery.h"
#include "ui/datapreview/workspacedashboardsnapshot.h"
#include "ui/host/ipaleoview.h"

#include <QPointer>
#include <QString>
#include <QWidget>

#include <functional>
#include <memory>

class PreviewDocService;
class ProjectStatisticsPage;

namespace paleo::workspace {
class ViewLinkageHub;
}

struct DashboardViewHooks {
  std::function<CatalogQuery()> catalogProvider;
  QPointer<PreviewDocService> docService;
  QPointer<paleo::workspace::ViewLinkageHub> linkageHub;
  std::function<void()> onSurveyMapRequested;
  paleo::dashboard::WorkspaceDashboardHostContext hostContext;
};

// 工区看板视图（实现 IPaleoView，复用既有 ProjectStatisticsPage）。
class DashboardView final
    : public QWidget,
      public paleo::workspace::IPaleoView {
  Q_OBJECT
public:
  explicit DashboardView(const QString &instanceId,
                         DashboardViewHooks hooks = {},
                         QWidget *parent = nullptr);
  ~DashboardView() override;

  ProjectStatisticsPage *page() const { return m_page; }

  // IPaleoView contract
  QString viewInstanceId() const override { return m_instanceId; }
  QString viewTypeId() const override;
  QWidget *widget() const override { return const_cast<DashboardView *>(this); }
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
  void onViewActivated() override;

signals:
  void statusReadoutChanged(const paleo::workspace::ViewStatusReadout &readout);
  void titleChanged(const QString &title);

private:
  QString m_instanceId;
  DashboardViewHooks m_hooks;
  paleo::workspace::DataItemRef m_primaryItem;
  ProjectStatisticsPage *m_page = nullptr;
  paleo::workspace::LinkageChannel m_channel = paleo::workspace::LinkageChannel::None;
  paleo::workspace::ViewStatusReadout m_statusReadout;
};

std::shared_ptr<paleo::workspace::IPaleoViewFactory>
createDashboardViewFactory(DashboardViewHooks hooks = {});
