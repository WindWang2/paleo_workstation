// 层：视图
#include "ui/workspace/datatableview.h"

#include "linkage/viewlinkagehub.h"
#include "ui/paleotheme.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QClipboard>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QLabel>
#include <QPainter>
#include <QScopedValueRollback>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QToolButton>
#include <QUuid>
#include <QVBoxLayout>

namespace {

using namespace paleo::workspace;

constexpr int kToolbarHeight = 26;

class TableMiniToolbar final : public QWidget {
public:
  explicit TableMiniToolbar(QWidget *parent = nullptr) : QWidget(parent) {
    setObjectName(QStringLiteral("dataTableMiniToolbar"));
    setFixedHeight(kToolbarHeight);
    setAutoFillBackground(false);
  }

protected:
  void paintEvent(QPaintEvent *) override {
    const auto &t = PaleoTheme::tokens();
    QPainter p(this);
    p.fillRect(rect(), t.surfaceAlt);
    p.fillRect(0, height() - 1, width(), 1, t.border);
  }
};

class DataTableViewFactory final : public IPaleoViewFactory {
public:
  explicit DataTableViewFactory(DataTableViewHooks hooks) : m_hooks(std::move(hooks)) {
    m_desc.viewTypeId = QString::fromLatin1(ViewTypeIds::kTable);
    m_desc.displayName = QCoreApplication::translate("BuiltinViewFactories", "数据与属性表");
    m_desc.iconName = QStringLiteral("mActionOpenTable.svg");
    m_desc.capabilities = ViewCapability::MultiInstance | ViewCapability::SupportsSelectionSync |
                          ViewCapability::SupportsExport;
    const QString kTable = QString::fromLatin1(DataItemKinds::kTabularDataset);
    const QString kAsset = QString::fromLatin1(DataItemKinds::kCatalogAsset);
    m_desc.bindings = {
        {kTable, {}, ViewBindingRole::Primary, 20},
        {kAsset, QStringLiteral("well_head"), ViewBindingRole::Primary, 15},
        {kAsset, QStringLiteral("well_stratification"), ViewBindingRole::Primary, 15},
        {kAsset, QStringLiteral("time_depth"), ViewBindingRole::Primary, 15},
        {kAsset, QStringLiteral("well_log"), ViewBindingRole::Secondary, 5},
        {kAsset, QStringLiteral("facies_polygons"), ViewBindingRole::Secondary, 5},
        {kAsset, QStringLiteral("geojson"), ViewBindingRole::Secondary, 5},
        {kAsset, QStringLiteral("outsource_workbook"), ViewBindingRole::Secondary, 5},
    };
  }

  const ViewTypeDescriptor &descriptor() const override { return m_desc; }

  paleo::Result<IPaleoView *> createView(const ViewOpenRequest &request,
                                         QWidget *parent) override {
    const QString instanceId =
        QStringLiteral("table:") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto *view = new DataTableView(instanceId, m_hooks, parent);
    view->setLinkageChannel(request.linkageChannel);
    if (request.primaryItem.isValid()) {
      (void)view->bindPrimary(request.primaryItem);
    }
    return paleo::Result<IPaleoView *>::ok(view);
  }

private:
  ViewTypeDescriptor m_desc;
  DataTableViewHooks m_hooks;
};

} // namespace

DataTableView::DataTableView(const QString &instanceId,
                             DataTableViewHooks hooks,
                             QWidget *parent)
    : QWidget(parent),
      m_instanceId(instanceId),
      m_hooks(std::move(hooks)) {
  setObjectName(QStringLiteral("dataTableView.") + m_instanceId);
  setProperty("paleo.viewInstanceId", m_instanceId);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  setMinimumSize(0, 0);

  auto *lay = new QVBoxLayout(this);
  lay->setContentsMargins(0, 0, 0, 0);
  lay->setSpacing(0);

  auto *bar = new TableMiniToolbar(this);
  auto *row = new QHBoxLayout(bar);
  const int gap = PaleoTheme::tokens().spacingXs;
  row->setContentsMargins(gap, 0, gap, 0);
  row->setSpacing(gap);
  m_summaryLabel = new QLabel(tr("未绑定数据表"), bar);
  m_summaryLabel->setObjectName(QStringLiteral("dataTableSummaryLabel"));
  PaleoTheme::styleMutedCaption(m_summaryLabel);
  m_copyBtn = new QToolButton(bar);
  m_copyBtn->setObjectName(QStringLiteral("dataTableCopyBtn"));
  m_copyBtn->setText(tr("复制选区"));
  m_copyBtn->setToolTip(tr("将选中行复制到剪贴板（制表符分隔）"));
  m_copyBtn->setAutoRaise(true);
  row->addWidget(m_summaryLabel, 1);
  row->addWidget(m_copyBtn);
  lay->addWidget(bar);

  m_table = new QTableWidget(this);
  m_table->setObjectName(QStringLiteral("dataTableWidget"));
  m_table->setMinimumSize(0, 0);
  m_table->setAlternatingRowColors(true);
  m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
  m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
  m_table->setSortingEnabled(true);
  m_table->horizontalHeader()->setStretchLastSection(true);
  m_table->verticalHeader()->setDefaultSectionSize(22);
  lay->addWidget(m_table, 1);

  connect(m_copyBtn, &QToolButton::clicked, this, &DataTableView::copySelectionToClipboard);
  connect(m_table, &QTableWidget::itemSelectionChanged, this, [this] {
    refreshMetricsReadout();
    if (m_applyingRemoteSelection || !m_hooks.linkageHub ||
        m_channel == LinkageChannel::None || m_idColumn < 0 || m_selectionDomain.isEmpty()) {
      return;
    }
    QStringList ids;
    for (const auto &idx : m_table->selectionModel()->selectedRows(m_idColumn)) {
      const QString val = idx.data().toString().trimmed();
      if (!val.isEmpty()) ids.append(val);
    }
    if (ids.isEmpty()) return;
    ViewLinkageEvent ev;
    ev.kind = LinkageEventKind::SelectionSync;
    ev.channel = m_channel;
    ev.originViewId = m_instanceId;
    ev.selectionDomain = m_selectionDomain;
    ev.selectedIds = std::move(ids);
    m_hooks.linkageHub->publish(std::move(ev));
  });

  if (m_hooks.linkageHub) {
    m_hooks.linkageHub->registerView(
        m_instanceId,
        m_channel,
        ViewCapability::SupportsSelectionSync,
        [this](const ViewLinkageEvent &ev) { onLinkageEvent(ev); });
  }
  refreshMetricsReadout();
}

DataTableView::~DataTableView() {
  if (m_hooks.linkageHub) {
    m_hooks.linkageHub->unregisterView(m_instanceId);
  }
}

void DataTableView::setTableData(const TableDataPayload &payload) {
  m_title = payload.title.trimmed();
  m_selectionDomain = payload.selectionDomain;
  m_idColumn = payload.idColumn;
  m_statusNote = payload.statusNote;

  const bool prevSort = m_table->isSortingEnabled();
  m_table->setSortingEnabled(false);
  m_table->clear();
  if (!payload.ok) {
    m_table->setRowCount(0);
    m_table->setColumnCount(0);
    m_summaryLabel->setText(payload.statusNote.isEmpty() ? tr("无法读取表格数据") : payload.statusNote);
    m_table->setSortingEnabled(prevSort);
    refreshMetricsReadout();
    emit titleChanged(title());
    return;
  }

  m_table->setColumnCount(payload.headers.size());
  m_table->setHorizontalHeaderLabels(payload.headers);
  m_table->setRowCount(payload.rows.size());
  const QFont mono = PaleoTheme::monoFont();
  for (int r = 0; r < payload.rows.size(); ++r) {
    const QStringList &cols = payload.rows.at(r);
    for (int c = 0; c < payload.headers.size(); ++c) {
      const QString text = c < cols.size() ? cols.at(c) : QString();
      auto *item = new QTableWidgetItem(text);
      bool numeric = false;
      (void)text.toDouble(&numeric);
      if (numeric) {
        item->setFont(mono);
        item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
      }
      m_table->setItem(r, c, item);
    }
  }
  m_table->setSortingEnabled(prevSort);
  refreshMetricsReadout();
  emit titleChanged(title());
}

QString DataTableView::viewTypeId() const {
  return QString::fromLatin1(ViewTypeIds::kTable);
}

QList<DataItemRef> DataTableView::boundItems() const {
  return m_primaryItem.isValid() ? QList<DataItemRef>{m_primaryItem} : QList<DataItemRef>{};
}

paleo::VoidResult DataTableView::bindPrimary(const DataItemRef &item) {
  m_primaryItem = item;
  if (m_hooks.loadTable) {
    setTableData(m_hooks.loadTable(item));
  } else {
    emit titleChanged(title());
  }
  return paleo::VoidResult::ok({});
}

QString DataTableView::title() const {
  return m_title.isEmpty() ? tr("数据与属性表") : m_title;
}

void DataTableView::setLinkageChannel(LinkageChannel channel) {
  m_channel = channel;
  if (m_hooks.linkageHub) {
    m_hooks.linkageHub->setViewChannel(m_instanceId, channel);
  }
}

void DataTableView::onLinkageEvent(const ViewLinkageEvent &event) {
  if (event.originViewId == m_instanceId || m_channel == LinkageChannel::None ||
      event.kind != LinkageEventKind::SelectionSync ||
      m_idColumn < 0 || m_selectionDomain.isEmpty() ||
      event.selectionDomain != m_selectionDomain) {
    return;
  }
  QScopedValueRollback<bool> guard(m_applyingRemoteSelection, true);
  m_table->clearSelection();
  QItemSelection selection;
  const int lastCol = m_table->columnCount() - 1;
  for (int r = 0; r < m_table->rowCount(); ++r) {
    if (auto *item = m_table->item(r, m_idColumn)) {
      if (event.selectedIds.contains(item->text().trimmed())) {
        selection.select(m_table->model()->index(r, 0), m_table->model()->index(r, lastCol));
      }
    }
  }
  if (!selection.isEmpty()) {
    m_table->selectionModel()->select(
        selection, QItemSelectionModel::Select | QItemSelectionModel::Rows);
  }
}

QVariantMap DataTableView::saveViewState() const {
  QVariantMap state;
  if (!m_table) return state;
  auto *hdr = m_table->horizontalHeader();
  state.insert(QStringLiteral("sortColumn"), hdr->sortIndicatorSection());
  state.insert(QStringLiteral("sortOrder"), static_cast<int>(hdr->sortIndicatorOrder()));
  return state;
}

paleo::VoidResult DataTableView::restoreViewState(const QVariantMap &state) {
  if (!m_table) return paleo::VoidResult::ok({});
  if (state.contains(QStringLiteral("sortColumn")) &&
      state.contains(QStringLiteral("sortOrder"))) {
    const int col = state.value(QStringLiteral("sortColumn")).toInt();
    const auto order = static_cast<Qt::SortOrder>(state.value(QStringLiteral("sortOrder")).toInt());
    if (col >= 0 && col < m_table->columnCount()) {
      m_table->sortByColumn(col, order);
    }
  }
  return paleo::VoidResult::ok({});
}

void DataTableView::copySelectionToClipboard() {
  if (!m_table) return;
  const auto ranges = m_table->selectedRanges();
  if (ranges.isEmpty()) return;
  QStringList lines;
  for (const auto &range : ranges) {
    for (int r = range.topRow(); r <= range.bottomRow(); ++r) {
      QStringList cells;
      for (int c = range.leftColumn(); c <= range.rightColumn(); ++c) {
        auto *item = m_table->item(r, c);
        cells.append(item ? item->text() : QString());
      }
      lines.append(cells.join(QLatin1Char('\t')));
    }
  }
  if (auto *cb = QApplication::clipboard()) {
    cb->setText(lines.join(QLatin1Char('\n')));
  }
}

void DataTableView::refreshMetricsReadout() {
  if (!m_table) return;
  const int rows = m_table->rowCount();
  const int cols = m_table->columnCount();
  const int selRows = m_table->selectionModel()
                          ? static_cast<int>(m_table->selectionModel()->selectedRows().size())
                          : 0;
  QString summary = tr("%1 行 · %2 列").arg(rows).arg(cols);
  if (!m_statusNote.isEmpty()) {
    summary += QStringLiteral(" · ") + m_statusNote;
  }
  m_summaryLabel->setText(summary);
  m_statusReadout.primaryMetrics = summary;
  m_statusReadout.cursorText = selRows > 0 ? tr("已选 %1 行").arg(selRows) : QString();
  emit statusReadoutChanged(m_statusReadout);
}

std::shared_ptr<IPaleoViewFactory> createDataTableViewFactory(DataTableViewHooks hooks) {
  return std::make_shared<DataTableViewFactory>(std::move(hooks));
}
