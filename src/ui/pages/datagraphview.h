// 层：视图
#pragma once

#include "domain/paleoexport.h"
#include "ui/host/ipaleoview.h"

#include <QPointer>
#include <QString>
#include <QWidget>

#include <functional>
#include <memory>

class DataGraphPage;
class DataGraphWorkflow;
class PreviewDocService;

struct DataGraphViewHooks {
  QPointer<DataGraphWorkflow> workflow;
  QPointer<PreviewDocService> docService;
  std::function<void(DataGraphPage *)> onPageCreated;
};

// 资料图谱视图（实现 IPaleoView，复用既有 DataGraphPage）。
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT DataGraphView final
    : public QWidget,
      public paleo::workspace::IPaleoView {
  Q_OBJECT
public:
  explicit DataGraphView(const QString &instanceId,
                         DataGraphViewHooks hooks = {},
                         QWidget *parent = nullptr);

  DataGraphPage *page() const { return m_page; }

  // IPaleoView contract
  QString viewInstanceId() const override { return m_instanceId; }
  QString viewTypeId() const override;
  QWidget *widget() const override { return const_cast<DataGraphView *>(this); }
  QWidget *createContextToolWidget(QWidget *parent) override;
  paleo::workspace::DataItemRef primaryItem() const override { return m_primaryItem; }
  QList<paleo::workspace::DataItemRef> boundItems() const override;
  paleo::VoidResult bindPrimary(const paleo::workspace::DataItemRef &item) override;
  QString title() const override;
  bool isDirty() const override { return false; }
  bool mayClose() override { return true; }
  paleo::workspace::ViewStatusReadout statusReadout() const override { return m_statusReadout; }
  paleo::workspace::LinkageChannel linkageChannel() const override { return m_channel; }
  void setLinkageChannel(paleo::workspace::LinkageChannel channel) override { m_channel = channel; }

signals:
  void statusReadoutChanged(const paleo::workspace::ViewStatusReadout &readout);
  void titleChanged(const QString &title);

private:
  QString m_instanceId;
  DataGraphViewHooks m_hooks;
  paleo::workspace::DataItemRef m_primaryItem;
  DataGraphPage *m_page = nullptr;
  paleo::workspace::LinkageChannel m_channel = paleo::workspace::LinkageChannel::None;
  paleo::workspace::ViewStatusReadout m_statusReadout;
};

PALEO_DOMAIN_UI_WORKSPACE_EXPORT std::shared_ptr<paleo::workspace::IPaleoViewFactory>
createDataGraphViewFactory(DataGraphViewHooks hooks = {});
