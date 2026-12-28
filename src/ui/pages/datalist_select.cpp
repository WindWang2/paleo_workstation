// 层：视图
#include "datalist.h"
#include "../../catalog/datacatalog_api.h"
#include "../../services/previewdoc.h"
#include "dataops/dataopsselection.h"
#include "dataopswidgets.h"
#include "datanavtree.h"
#include "dataopsviews.h"

#include <QItemSelection>
#include <QItemSelectionModel>
#include <QScopedValueRollback>
#include <QListWidget>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QStackedWidget>

void DataListPanel::wireAssetSelection()
{
  auto *table = findChild<QTableWidget *>(QStringLiteral("assetTable"));
  connect(table, &QTableWidget::itemSelectionChanged, this, [this, table] {
    if (m_restoringSelection) return;
    syncAssetSelection(table);
    const auto ids = paleo::dataops::selectedAssetIds(table);
    if (!ids.isEmpty() && (m_progSelect || ids.size() == 1))
      emit assetActivated(table->selectedItems().first()->data(Qt::UserRole).toString());
  });
  for (QAbstractItemView *view : {static_cast<QAbstractItemView *>(m_iconView),
                                static_cast<QAbstractItemView *>(m_virtualView),
                                static_cast<QAbstractItemView *>(m_groupTree)})
    connect(view->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            [this, view] { syncAssetSelection(view); });
  connect(m_virtualView->model(), &QAbstractItemModel::rowsInserted, this, [this] {
    if (!m_restoringSelection && m_viewStack->currentIndex() == 3) restoreAssetSelection();
  });
}

void DataListPanel::syncAssetSelection(QAbstractItemView *view)
{
  if (m_restoringSelection || !view || !view->selectionModel()) return;
  QSet<QString> selected;
  for (const auto &index : view->selectionModel()->selectedRows())
    if (m_visibleAssetIds.contains(index.data(Qt::UserRole).toString()))
      selected.insert(index.data(Qt::UserRole).toString());
  if (view == m_tree)
    m_pageSelection = selected;
  else {
    // 仅替换本视图已展示的身份；跨分页或尚未 fetch 的选区保持不变。
    if (auto *tree = qobject_cast<QTreeWidget *>(view)) {
      for (QTreeWidgetItemIterator it(tree); *it; ++it)
        m_pageSelection.remove((*it)->data(0, Qt::UserRole).toString());
    } else {
      for (int row = 0; row < view->model()->rowCount(); ++row)
        m_pageSelection.remove(view->model()->index(row, 0).data(Qt::UserRole).toString());
    }
    m_pageSelection.unite(selected);
  }
  m_selKeep.snapshotIds(m_pageSelection);
  refreshSelectionBadge();
}

void DataListPanel::restoreAssetSelection()
{
  if (!m_viewStack) return;
  auto *view = qobject_cast<QAbstractItemView *>(m_viewStack->currentWidget());
  if (!view) return;
  const QScopedValueRollback<bool> restoring(m_restoringSelection, true);
  const QSignalBlocker block(view);
  if (auto *tree = qobject_cast<QTreeWidget *>(view)) {
    for (QTreeWidgetItemIterator it(tree); *it; ++it) {
      const auto id = (*it)->data(0, Qt::UserRole).toString();
      if (m_doc && m_doc->catalogQuery() && !m_doc->catalogQuery()->assetById(id).id.isEmpty())
        (*it)->setSelected(m_visibleAssetIds.contains(id) && m_pageSelection.contains(id));
    }
  } else {
    QItemSelection selection;
    for (int row = 0; row < view->model()->rowCount(); ++row)
      if (m_pageSelection.contains(view->model()->index(row, 0).data(Qt::UserRole).toString()))
        selection.select(view->model()->index(row, 0), view->model()->index(row, view->model()->columnCount() - 1));
    view->selectionModel()->select(selection, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
  }
}

void DataListPanel::selectAssetsForEntities(const QStringList &entityIds)
{
  auto *table = findChild<QTableWidget *>(QStringLiteral("assetTable"));
  PreviewDocService *svc = m_doc;
  if (!table || !svc || entityIds.isEmpty())
    return;
  // 实体 → 已决关联资产集合（未决链接实体 id 为空，天然不命中）。
  QSet<QString> wanted;
  for (const QString &eid : entityIds)
    for (const EntityAssetLink &l : svc->catalogQuery()->linksForEntity(eid))
      if (!l.unresolved)
        wanted.insert(l.assetId);
  QSet<QString> live;
  for (const auto &row : m_rows) live.insert(row.assetId);
  wanted.intersect(live);
  if (wanted.isEmpty()) return;
  if (m_rows.size() > 200)
  {
    QString first = *wanted.constBegin();
    for (const auto &row : m_filteredRows)
      if (wanted.contains(row.assetId)) { first = row.assetId; break; }
    selectAssetInViews(first);
    m_pageSelection = wanted;
  }
  // 一次应用整份选中（QTableView::selectRow 是单点替换语义，逐行调会互相
  // 顶掉）；选中变化照发 itemSelectionChanged → assetActivated 首个命中行。
  QItemSelection sel;
  QTableWidgetItem *firstHit = nullptr;
  for (int r = 0; r < table->rowCount(); ++r)
  {
    QTableWidgetItem *it = table->item(r, 0);
    if (!it || !wanted.contains(it->data(Qt::UserRole).toString()))
      continue;
    sel.select(table->model()->index(r, 0),
               table->model()->index(r, table->columnCount() - 1));
    if (!firstHit)
      firstHit = it;
  }
  if (sel.isEmpty())
    return;
  // P3 D1：程序化多选守卫——选中变化仍发首个命中行的 assetActivated（旧行为），
  // 但用户 Ctrl 多选不逐个激活。刷新期间的选中还原走 QSignalBlocker 不入此路径。
  m_progSelect = true;
  table->selectionModel()->select(
      sel, QItemSelectionModel::Select | QItemSelectionModel::Rows);
  m_progSelect = false;
  m_pageSelection.unite(wanted);
  if (firstHit)
    table->scrollToItem(firstHit);
  restoreAssetSelection();
  refreshSelectionBadge();
}

void DataListPanel::selectAssetInViews(const QString &assetId)
{
  // 树视图不可见时不动树项（选中身份在 m_pageSelection/m_selKeep 持久，
  // 切回树视图由 setViewMode 补建并还原）——10k 资产的树全项迭代与
  // clearSelection 在表格/图标等视图下是纯开销。
  const bool treeActive = !m_viewStack || m_viewStack->currentIndex() == 0;
  if (assetId.isEmpty() || assetId == QLatin1String("graph") ||
      assetId == QLatin1String("project_dashboard") || assetId == QLatin1String("survey_area")) {
    auto *table = findChild<QTableWidget *>(QStringLiteral("assetTable"));
    if (table) { const QSignalBlocker block(table); table->clearSelection(); }
    if (m_iconView) { const QSignalBlocker block(m_iconView); m_iconView->clearSelection(); }
    if (m_groupTree) { const QSignalBlocker block(m_groupTree); m_groupTree->clearSelection(); }
    if (m_virtualView) { const QSignalBlocker block(m_virtualView->selectionModel()); m_virtualView->clearSelection(); }
    m_pageSelection.clear(); m_selKeep.snapshotIds({});
    if (m_tree && treeActive) {
      const QSignalBlocker block(m_tree); m_tree->clearSelection();
      if (!assetId.isEmpty() && assetId != QLatin1String("graph")) {
        for (QTreeWidgetItemIterator it(m_tree); *it; ++it)
          if ((*it)->data(0, Qt::UserRole).toString() == assetId) {
            m_tree->setCurrentItem(*it); if ((*it)->parent()) (*it)->parent()->setExpanded(true);
            m_tree->scrollToItem(*it); break;
          }
      }
    }
    refreshSelectionBadge(); return;
  }
  bool liveAsset = false;
  for (const auto &row : m_rows) if (row.assetId == assetId) { liveAsset = true; break; }
  if (!liveAsset) return;
  // P2 W5：外部定位到被过滤资产 → 如实说明被隐藏，保持用户查询不暗中放宽；
  // 该身份仍进记忆选区（过滤解除后可恢复），但 currentAssetSelection 因
  // m_visibleAssetIds 不含它而排除——批操作收不到隐藏 ID。
  if (!m_visibleAssetIds.contains(assetId))
    emit statusMessage(tr("「%1」被当前过滤条件隐藏——未修改过滤")
                           .arg([this, assetId] {
                             for (const auto &row : m_rows)
                               if (row.assetId == assetId)
                                 return row.displayName;
                             return assetId;
                           }()));
  // A single navigation target must replace selections in every view. Otherwise
  // graph commands could silently apply to a previously selected icon/tree row.
  auto *table = findChild<QTableWidget *>(QStringLiteral("assetTable"));
  if (table) { const QSignalBlocker block(table); table->clearSelection(); }
  if (m_tree && treeActive) { const QSignalBlocker block(m_tree); m_tree->clearSelection(); }
  if (m_iconView) { const QSignalBlocker block(m_iconView); m_iconView->clearSelection(); }
  if (m_groupTree) { const QSignalBlocker block(m_groupTree); m_groupTree->clearSelection(); }
  if (m_virtualView) { const QSignalBlocker block(m_virtualView->selectionModel()); m_virtualView->clearSelection(); }
  m_pageSelection = {assetId}; m_selKeep.snapshotIds(m_pageSelection);
  if (table && m_rows.size() > 200)
  {
    bool live = false;
    for (const auto &row : m_rows) if (row.assetId == assetId) { live = true; break; }
    if (!live) return;
    m_pageSelection = {assetId};
    { const QSignalBlocker block(table); table->clearSelection(); }
    if (m_tree && treeActive) { const QSignalBlocker block(m_tree); m_tree->clearSelection(); }
    for (int i = 0; i < m_filteredRows.size(); ++i)
      if (m_filteredRows.at(i).assetId == assetId)
      {
        const int pageSize = table->property("paleo.pageSize").toInt();
        m_assetPage = i / qMax(1, pageSize);
        m_pageSelection = {assetId};
        applyListFilter();
        break;
      }
  }
  if (table)
  {
    for (int r = 0; r < table->rowCount(); ++r)
    {
      QTableWidgetItem *it = table->item(r, 0);
      if (it && it->data(Qt::UserRole).toString() == assetId)
      {
        const QSignalBlocker b(table);
        table->setCurrentCell(r, 0);
        break;
      }
    }
  }

  if (m_tree && treeActive)
  {
    const QList<QTreeWidgetItem *> sel = m_tree->selectedItems();
    if (sel.isEmpty() || sel.front()->data(0, Qt::UserRole).toString() != assetId)
    {
      QTreeWidgetItemIterator it(m_tree);
      while (*it)
      {
        if ((*it)->data(0, Qt::UserRole).toString() == assetId)
        {
          for (QTreeWidgetItem *parent = (*it)->parent(); parent; parent = parent->parent())
            parent->setExpanded(true);
          const QSignalBlocker b(m_tree);
          m_tree->setCurrentItem(*it);
          m_tree->scrollToItem(*it);
          break;
        }
        ++it;
      }
    }
  }
  restoreAssetSelection();
  refreshSelectionBadge();
}

QSet<QString> DataListPanel::currentAssetSelection() const
{
  using namespace paleo::dataops;
  QSet<QString> out = m_pageSelection & m_visibleAssetIds;
  // 树中的井、测线与统计节点不能冒充资产参与批量删除。
  if (!m_doc || !m_doc->catalogQuery()) return {};
  for (auto it = out.begin(); it != out.end(); ) {
    if (m_doc->catalogQuery()->assetById(*it).id.isEmpty() || m_recycle.isRemoved(*it)) it = out.erase(it);
    else ++it;
  }
  return out;
}

QStringList DataListPanel::currentEntitySelection() const
{
  return !m_viewStack || m_viewStack->currentIndex() == 0
      ? paleo::dataops::selectedEntityIds(m_tree) : QStringList();
}

paleo::dataops::SelectionMix DataListPanel::currentSelectionMix() const
{
  paleo::dataops::SelectionMix mix;
  mix.assetIds = currentAssetSelection();
  mix.entityIds = currentEntitySelection();
  return mix;
}

void DataListPanel::refreshSelectionBadge()
{
  using namespace paleo::dataops;
  const int assets = int(currentAssetSelection().size());
  if (auto *badge = findChild<SelectionBadge *>(QStringLiteral("selectionBadge")))
    badge->setCount(assets);
  emit selectionCountChanged(assets, currentEntitySelection().size());
}

void DataListPanel::selectAllVisibleAssets()
{
  using namespace paleo::dataops;
  m_pageSelection = m_visibleAssetIds;
  restoreAssetSelection();
  refreshSelectionBadge();
}

void DataListPanel::invertAssetSelection()
{
  using namespace paleo::dataops;
  m_pageSelection = m_visibleAssetIds - m_pageSelection;
  restoreAssetSelection();
  refreshSelectionBadge();
}

void DataListPanel::selectByCurrentFilter()
{
  // 按过滤器选中 = 全选可见项（过滤已先行生效）。
  selectAllVisibleAssets();
  emit statusMessage(tr("已选中全部 %1 个可见资产").arg(currentAssetSelection().size()));
}
