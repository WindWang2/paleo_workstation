// 层：视图
#pragma once

#include "domain/paleoexport.h"
#include "ui/host/ipaleoview.h"

#include <QPointer>
#include <QString>
#include <QWidget>

#include <functional>
#include <memory>

class OfficePreviewWidget;
class PaleoTaskService;
class QLabel;
class QVBoxLayout;

namespace paleo::workspace {
class ViewLinkageHub;
}

struct OfficeDocumentPayload {
  bool ok = false;
  QString title;
  QString absPath;
  QString sha256;
  QString projectDir;
  QString error;
};

struct OfficeDocumentViewHooks {
  QPointer<PaleoTaskService> taskService;
  QPointer<paleo::workspace::ViewLinkageHub> linkageHub;
  std::function<OfficeDocumentPayload(const paleo::workspace::DataItemRef &)> resolveDocument;
};

// 多实例 Office 与文档视图（实现 IPaleoView，替代 kOffice 占位视图）。
// 复用既有 OfficePreviewWidget；未绑定文档时显示诚实空态说明。
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT OfficeDocumentView final
    : public QWidget,
      public paleo::workspace::IPaleoView {
  Q_OBJECT
public:
  explicit OfficeDocumentView(const QString &instanceId,
                              OfficeDocumentViewHooks hooks = {},
                              QWidget *parent = nullptr);
  ~OfficeDocumentView() override;

  OfficePreviewWidget *previewWidget() const { return m_preview; }

  // IPaleoView contract
  QString viewInstanceId() const override { return m_instanceId; }
  QString viewTypeId() const override;
  QWidget *widget() const override { return const_cast<OfficeDocumentView *>(this); }
  paleo::workspace::DataItemRef primaryItem() const override { return m_primaryItem; }
  QList<paleo::workspace::DataItemRef> boundItems() const override;
  paleo::VoidResult bindPrimary(const paleo::workspace::DataItemRef &item) override;
  QString title() const override;
  bool isDirty() const override { return false; }
  bool mayClose() override { return true; }
  paleo::workspace::ViewStatusReadout statusReadout() const override { return m_statusReadout; }
  paleo::workspace::LinkageChannel linkageChannel() const override { return m_channel; }
  void setLinkageChannel(paleo::workspace::LinkageChannel channel) override;

signals:
  void statusReadoutChanged(const paleo::workspace::ViewStatusReadout &readout);
  void titleChanged(const QString &title);

private:
  void showEmptyMessage(const QString &message);

  QString m_instanceId;
  OfficeDocumentViewHooks m_hooks;
  paleo::workspace::DataItemRef m_primaryItem;
  QString m_title;
  QVBoxLayout *m_layout = nullptr;
  QLabel *m_emptyLabel = nullptr;
  OfficePreviewWidget *m_preview = nullptr;
  paleo::workspace::LinkageChannel m_channel = paleo::workspace::LinkageChannel::None;
  paleo::workspace::ViewStatusReadout m_statusReadout;
};

PALEO_DOMAIN_UI_WORKSPACE_EXPORT std::shared_ptr<paleo::workspace::IPaleoViewFactory>
createOfficeDocumentViewFactory(OfficeDocumentViewHooks hooks = {});
