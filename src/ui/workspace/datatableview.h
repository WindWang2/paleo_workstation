// 层：视图
#pragma once

#include "domain/paleoexport.h"
#include "ui/host/ipaleoview.h"

#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

#include <functional>
#include <memory>

class QLabel;
class QTableWidget;
class QToolButton;

namespace paleo::workspace {
class ViewLinkageHub;
}

struct TableDataPayload {
  bool ok = false;
  QString title;
  QString selectionDomain;
  int idColumn = -1;
  QStringList headers;
  QVector<QStringList> rows;
  QString statusNote;
};

struct DataTableViewHooks {
  QPointer<paleo::workspace::ViewLinkageHub> linkageHub;
  std::function<TableDataPayload(const paleo::workspace::DataItemRef &)> loadTable;
};

// 多实例数据与属性表视图（实现 IPaleoView，替代 kTable 占位视图）。
// 零 QGIS 依赖：数据通过钩子以纯 Qt 表格载荷注入，支持排序、行选择联动、状态栏读数与状态持久化。
class PALEO_DOMAIN_UI_WELLS_EXPORT DataTableView final
    : public QWidget,
      public paleo::workspace::IPaleoView {
  Q_OBJECT
public:
  explicit DataTableView(const QString &instanceId,
                         DataTableViewHooks hooks = {},
                         QWidget *parent = nullptr);
  ~DataTableView() override;

  void setTableData(const TableDataPayload &payload);
  QTableWidget *tableWidget() const { return m_table; }

  // IPaleoView contract
  QString viewInstanceId() const override { return m_instanceId; }
  QString viewTypeId() const override;
  QWidget *widget() const override { return const_cast<DataTableView *>(this); }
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
  void copySelectionToClipboard();
  void refreshMetricsReadout();

  QString m_instanceId;
  DataTableViewHooks m_hooks;
  paleo::workspace::DataItemRef m_primaryItem;
  QString m_title;
  QString m_selectionDomain;
  QString m_statusNote;
  int m_idColumn = -1;
  QLabel *m_summaryLabel = nullptr;
  QToolButton *m_copyBtn = nullptr;
  QTableWidget *m_table = nullptr;
  paleo::workspace::LinkageChannel m_channel = paleo::workspace::LinkageChannel::None;
  paleo::workspace::ViewStatusReadout m_statusReadout;
  bool m_applyingRemoteSelection = false;
};

PALEO_DOMAIN_UI_WELLS_EXPORT std::shared_ptr<paleo::workspace::IPaleoViewFactory>
createDataTableViewFactory(DataTableViewHooks hooks = {});
