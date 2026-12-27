// 层：视图
#include "datalist.h"
#include "../windowsizing_internal.h"
#include "datalistops.h"
#include "assetentitychoicemodel.h"
#include "pageshared.h"
#include "../paleotheme.h"
#include "../paleoicons.h"
#include "../paleoemptystate.h"
#include "../../services/previewdoc.h"

#include "../../workflow/storagegovernancecontroller.h"
#include "../../workflow/dataopscommandservice.h"
#include "dataops/dataopsfilter.h"
#include "dataops/dataopsmodel.h"
#include "dataops/dataopsselection.h"
#include "dataopspanelops.h"
#include "dataopsimportui.h"
#include "dataopsviews.h"
#include "dataopswidgets.h"
#include "datanavtree.h"
#include "../shortcuts/shortcutcatalog.h" // 方向63：快捷键中央注册表
#include <QTimer>
#include <QBoxLayout>
#include <QButtonGroup>
#include <QClipboard>
#include <QComboBox>
#include <QEvent>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QHeaderView>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QResizeEvent>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItem>
using namespace paleo::pagesinternal;

void DataListPanel::setImportToolsEnabled(bool enabled, const QString &reason)
{
  for (const char *name : {"importAddData", "importOfflineBasemap", "importWells", "importWellLogs", "importSeismic",
                           "importBoundary", "importFolder", "importFiles", "importPaleomap", "importPaleomapFolder",
                           "receiveOriginalPackage"})
    if (auto *button = findChild<QPushButton *>(QLatin1String(name))) {
      if (enabled) {
        button->setEnabled(true);
        if (button->property("paleoGateSavedTip").isValid()) {
          button->setToolTip(button->property("paleoGateSavedTip").toString());
          button->setProperty("paleoGateSavedTip", QVariant());
        }
      } else {
        if (!button->property("paleoGateSavedTip").isValid())
          button->setProperty("paleoGateSavedTip", button->toolTip());
        button->setEnabled(false);
        button->setToolTip(reason.isEmpty() ? tr("数据目录打开失败 — 导入暂不可用（见状态栏）") : reason);
      }
    }
}

void DataListPanel::setImportSectionVisible(bool visible)
{
  if (auto *section = findChild<QWidget *>(QStringLiteral("dataImportSection")))
    section->setVisible(visible);
}

void DataListPanel::setDocService(PreviewDocService *doc)
{
  m_doc = doc;
  if (!m_storageController)
    return;
  m_storageController->setTaskService(doc ? doc->taskService() : nullptr);
  m_storageController->setCatalog(doc ? doc->catalog() : nullptr);
}

// #973：控制器由组装根/测试夹具注入。未注入时不再本地自建；依赖它的
// 存储治理与物理删除入口在使用点明确失败（见 datalist_undo.cpp）。
static bool isSourceSinkNavAsset(const QString &t, PreviewDocService *doc, const QString &id) {
  return t == QLatin1String("source_sink") ||
         (t == QLatin1String("map_output") && doc && doc->catalog() &&
          doc->catalog()->assetById(id).type == QLatin1String("source_sink_system"));
}

namespace {
void styleModernDataListChrome(QLineEdit *search, QTreeWidget *tree, QTableWidget *table, QWidget *advanced) {
  if (search) {
    search->addAction(PaleoIcons::shellIcon(QStringLiteral("navigation/search"), 14), QLineEdit::LeadingPosition);
    PaleoTheme::applyThemedStyleSheet(search, [] {
      const auto &t = PaleoTheme::tokens();
      return PaleoTheme::metricStyleSheet(QStringLiteral(
                 "QLineEdit { background: %1; border: 1px solid transparent; border-radius: {rounded.sm}px; padding: {spacing.xs}px {spacing.sm}px; }"
                 "QLineEdit:hover { border-color: %2; } QLineEdit:focus { background: %3; border-color: %4; }"))
          .arg(t.surfaceAlt.name(), t.border.name(), t.surface.name(), t.focusRing.name());
    });
  }
  if (tree) {
    tree->setHeaderHidden(true); tree->setFrameShape(QFrame::NoFrame); tree->setIndentation(14);
    tree->setUniformRowHeights(true); tree->setIconSize(QSize(16, 16));
    tree->setAnimated(false); tree->setAlternatingRowColors(false); tree->setExpandsOnDoubleClick(false);
    PaleoTheme::applyThemedStyleSheet(tree, [] {
      const auto &t = PaleoTheme::tokens();
      return PaleoTheme::metricStyleSheet(QStringLiteral(
                 "QTreeWidget { border: none; background: %1; outline: 0; }"
                 "QTreeWidget::item { padding: {spacing.xs}px {spacing.sm}px; border-radius: {rounded.sm}px; margin: 0 {spacing.xs}px; }"
                 "QTreeWidget::item:hover { background: %2; } QTreeWidget::item:selected { background: %3; color: %4; }"))
          .arg(t.surface.name(), t.surfaceAlt.name(), t.primary.name(), t.onPrimary.name());
    });
  }
  if (table) {
    table->setFrameShape(QFrame::NoFrame); table->setAlternatingRowColors(false); table->setShowGrid(false);
    PaleoTheme::applyThemedStyleSheet(table, [] {
      const auto &t = PaleoTheme::tokens();
      return PaleoTheme::metricStyleSheet(QStringLiteral(
                 "QTableWidget { border: none; background: %1; outline: 0; }"
                 "QHeaderView::section { background: %1; color: %2; border: none; border-bottom: 1px solid %3; padding: {spacing.xs}px {spacing.sm}px; }"
                 "QTableWidget::item { border-bottom: 1px solid %3; }"))
          .arg(t.surface.name(), t.textMuted.name(), t.border.name());
    });
  }
  if (advanced) {
    advanced->setAttribute(Qt::WA_StyledBackground, true);
    PaleoTheme::applyThemedStyleSheet(advanced, [] {
      const auto &t = PaleoTheme::tokens();
      return QStringLiteral("QWidget#dataListAdvancedOptions { background: %1; border-bottom: 1px solid %2; }")
          .arg(t.surface.name(), t.border.name());
    });
  }
}
} // namespace

DataListPanel::DataListPanel(QWidget *parent, StorageGovernanceController *storageController)
  : QWidget(parent), m_storageController(storageController)
{
  if (m_storageController)
    connect(m_storageController, &StorageGovernanceController::assetsPurged, this,
            [this](const QStringList &ids) {
              for (const auto &id : ids)
                m_recycle.purge(id);
              m_recycle.save();
              refreshAssetTable();
              emit entityRefreshRequested();
            });
  setMinimumWidth(0);
  auto *lay = new QVBoxLayout(this);
  lay->setContentsMargins(0, PaleoTheme::tokens().spacingXs, 0, 0);
  lay->setSpacing(PaleoTheme::tokens().spacingXs);

  // 三段各自成件（objectName 见头文件），壳按 ribbon 布局重新安放。
  const auto section = [this](const char *name) {
    auto *w = new QWidget(this);
    w->setObjectName(QLatin1String(name));
    w->setMinimumWidth(0);
    auto *l = new QVBoxLayout(w);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(PaleoTheme::tokens().spacingSm);
    return w;
  };
  QWidget *importSection = section("dataImportSection");
  auto *importLay = qobject_cast<QVBoxLayout *>(importSection->layout());
  QWidget *listSection = section("dataListSection");
  auto *listLay = qobject_cast<QVBoxLayout *>(listSection->layout());

  importLay->addWidget(caption(tr("数据导入"), importSection));
  buildImportButtons(importLay, importSection);
  buildImportMaintenanceButtons(importLay, importSection);
  lay->addWidget(importSection);

  // 列表面表头：标题 + 折叠/展开 + 视图切换
  auto *header = new QWidget(listSection);
  header->setObjectName(QStringLiteral("dataListHeader"));
  header->setMinimumWidth(0);
  auto *hl = new QHBoxLayout(header);
  hl->setContentsMargins(0, 0, 0, 0);
  hl->setSpacing(PaleoTheme::tokens().spacingXs);
  hl->addWidget(caption(tr("数据列表"), header));
  hl->addStretch(1);

  auto *expandBtn = new QToolButton(header);
  expandBtn->setObjectName(QStringLiteral("expandAllTreeButton"));
  expandBtn->setToolTip(tr("全部展开"));
  expandBtn->setAccessibleName(tr("全部展开"));
  expandBtn->setIcon(PaleoIcons::qgisTheme(QStringLiteral("mActionExpandTree.svg")));
  if (expandBtn->icon().isNull())
    expandBtn->setText(QStringLiteral("▼"));
  expandBtn->setStyleSheet(PaleoTheme::metricStyleSheet(QStringLiteral("font-size: {typography.label}pt; padding: {spacing.xs}px {spacing.xs}px;")));
  hl->addWidget(expandBtn);

  auto *collapseBtn = new QToolButton(header);
  collapseBtn->setObjectName(QStringLiteral("collapseAllTreeButton"));
  collapseBtn->setToolTip(tr("全部折叠"));
  collapseBtn->setAccessibleName(tr("全部折叠"));
  collapseBtn->setIcon(PaleoIcons::qgisTheme(QStringLiteral("mActionCollapseTree.svg")));
  if (collapseBtn->icon().isNull())
    collapseBtn->setText(QStringLiteral("▶"));
  collapseBtn->setStyleSheet(PaleoTheme::metricStyleSheet(QStringLiteral("font-size: {typography.label}pt; padding: {spacing.xs}px {spacing.xs}px;")));
  hl->addWidget(collapseBtn);

  auto *btnGroup = new QButtonGroup(header);
  auto *treeBtn = new QToolButton(header);
  treeBtn->setObjectName(QStringLiteral("treeViewButton"));
  treeBtn->setText(tr("树形"));
  treeBtn->setCheckable(true);
  treeBtn->setChecked(true);
  treeBtn->setStyleSheet(PaleoTheme::metricStyleSheet(QStringLiteral("font-size: {typography.label}pt; padding: {spacing.xs}px {spacing.sm}px;")));
  auto *tableBtn = new QToolButton(header);
  tableBtn->setObjectName(QStringLiteral("listViewButton"));
  tableBtn->setText(tr("列表"));
  tableBtn->setCheckable(true);
  tableBtn->setStyleSheet(PaleoTheme::metricStyleSheet(QStringLiteral("font-size: {typography.label}pt; padding: {spacing.xs}px {spacing.sm}px;")));
  btnGroup->addButton(treeBtn, 0);
  btnGroup->addButton(tableBtn, 1);
  hl->addWidget(treeBtn);
  hl->addWidget(tableBtn);

  // 方向 30：未决链接批量归位入口（恰好一候选才自动挂，其余保持未决）。
  auto *pendingBtn = new QToolButton(header);
  pendingBtn->setObjectName(QStringLiteral("pendingResolveButton"));
  pendingBtn->setText(tr("未决归位"));
  pendingBtn->setToolTip(tr("按文件名/备注把能唯一命中一口井的未决链接批量挂接"));
  pendingBtn->setAccessibleName(tr("未决归位"));
  pendingBtn->setStyleSheet(PaleoTheme::metricStyleSheet(QStringLiteral("font-size: {typography.label}pt; padding: {spacing.xs}px {spacing.sm}px;")));
  connect(pendingBtn, &QToolButton::clicked, this, &DataListPanel::resolvePendingLinks);
  hl->addWidget(pendingBtn);
  listLay->addWidget(header);

  // 搜索 + 类型筛选 + 计数
  auto *searchRow = new QWidget(listSection);
  searchRow->setMinimumWidth(0);
  auto *srl = new QHBoxLayout(searchRow);
  srl->setContentsMargins(PaleoTheme::tokens().spacingSm, PaleoTheme::tokens().spacingXs, PaleoTheme::tokens().spacingSm, PaleoTheme::tokens().spacingXs);
  srl->setSpacing(PaleoTheme::tokens().spacingXs);
  auto *search = new QLineEdit(searchRow);
  search->setObjectName(QStringLiteral("assetSearchEdit"));
  search->setPlaceholderText(tr("搜索数据…"));
  search->setAccessibleName(tr("搜索数据"));
  search->setClearButtonEnabled(true);
  search->setMinimumWidth(20);
  srl->addWidget(search, 1);

  auto *typeFilter = new QComboBox(searchRow);
  typeFilter->setObjectName(QStringLiteral("assetTypeFilter"));
  typeFilter->setAccessibleName(tr("按类型筛选"));
  typeFilter->addItem(tr("所有类型"), QString());
  typeFilter->setMinimumWidth(30);
  typeFilter->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  typeFilter->setMinimumContentsLength(4);
  srl->addWidget(typeFilter);

  auto *count = new QLabel(searchRow);
  count->setObjectName(QStringLiteral("assetCountLabel"));
  // text-muted——活体注册随主题重算。
  PaleoTheme::styleMutedCaption(count);
  count->setMinimumWidth(0);
  srl->addWidget(count);
  listLay->addWidget(searchRow);

  connect(expandBtn, &QToolButton::clicked, this, [this]() {
    if (m_tree)
      m_tree->expandAll();
  });
  connect(collapseBtn, &QToolButton::clicked, this, [this]() {
    if (m_tree)
      m_tree->collapseAll();
  });
  // P2 W1：旧搜索/类型框 = 首个正向条件的编辑器（接线体在 datalist_filter.cpp）。
  wireLegacyFilterControls(search, typeFilter);

  // T31「查看未决」过滤条：过滤开启时露出一行，带「清除过滤」。
  auto *filterBar = new QWidget(listSection);
  filterBar->setObjectName(QStringLiteral("unresolvedFilterBar"));
  filterBar->hide();
  auto *fl = new QHBoxLayout(filterBar);
  fl->setContentsMargins(0, 0, 0, 0);
  fl->setSpacing(PaleoTheme::tokens().spacingXs);
  auto *filterText = new QLabel(tr("只显示未决资产"), filterBar);
  PaleoTheme::styleMutedCaption(filterText);
  fl->addWidget(filterText);
  auto *clearBtn = new QPushButton(tr("清除过滤"), filterBar);
  clearBtn->setObjectName(QStringLiteral("clearUnresolvedFilterButton"));
  clearBtn->setFlat(true);
  fl->addWidget(clearBtn);
  fl->addStretch(1);
  connect(clearBtn, &QPushButton::clicked, this, [this]() { setUnresolvedFilter(false); });
  listLay->addWidget(filterBar);

  m_viewStack = new QStackedWidget(listSection);
  m_viewStack->setObjectName(QStringLiteral("dataViewStack"));
  m_viewStack->setMinimumWidth(0);

  m_tree = new paleo::dataops::DataNavTree(m_viewStack);
  m_tree->setObjectName(QStringLiteral("dataTree"));
  m_tree->setAccessibleName(tr("数据列表树"));
  m_tree->setMinimumWidth(0);
  m_tree->header()->setMinimumSectionSize(30);
  m_tree->setHeaderLabels({tr("数据导航"), tr("类型 / 描述")});
  m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  m_tree->header()->setSectionResizeMode(1, QHeaderView::Interactive);
  m_tree->setColumnHidden(1, false);
  m_tree->header()->setStretchLastSection(false);
  m_tree->setTextElideMode(Qt::ElideRight);
  auto *treeEmpty = new PaleoEmptyStateLabel(tr("暂无工区数据\n点击「导入」或拖入文件"), m_tree);
  treeEmpty->setObjectName(QStringLiteral("dataTreeEmptyLabel"));
  m_tree->installEventFilter(this);
  if (m_tree->viewport())
    m_tree->viewport()->installEventFilter(this);

  connect(btnGroup, &QButtonGroup::idClicked, this, [this](int id) {
    if (m_viewStack)
      m_viewStack->setCurrentIndex(id);
  });

  auto *table = new QTableWidget(0, 3, m_viewStack);
  table->setObjectName(QStringLiteral("assetTable"));
  m_assetTable = table; // #482：Resize 热路径缓存（免每次 findChild 全子树遍历）
  table->setAccessibleName(tr("资产列表"));
  table->setMinimumWidth(0);
  table->horizontalHeader()->setMinimumSectionSize(25);
  table->setHorizontalHeaderLabels({tr("名称"), tr("类型"), tr("关联")});
  table->verticalHeader()->setVisible(false);
  table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
  table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Interactive);
  table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Interactive);
  table->horizontalHeader()->setStretchLastSection(false);
  table->setColumnWidth(1, 55);
  table->setColumnWidth(2, 65);
  table->setTextElideMode(Qt::ElideRight);
  // P3 D1.1：ExtendedSelection（Ctrl/Shift/框选，跨类型混合选中）。
  table->setSelectionMode(QAbstractItemView::ExtendedSelection);
  table->setSelectionBehavior(QAbstractItemView::SelectRows);
  // P3 D2.7：搜索命中高亮委托（needle 随 applyListFilter 更新）。
  m_delegate = new paleo::dataops::HighlightDelegate(table);
  table->setItemDelegate(m_delegate);
  // P3 D1.3/D7.8：右键菜单 + 列头漏斗。
  table->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(table, &QTableWidget::customContextMenuRequested, this,
          [this](const QPoint &pos) { showAssetContextMenu(sender(), pos); });
  connect(table->horizontalHeader(), &QHeaderView::customContextMenuRequested, this,
          [this, table](const QPoint &pos) {
            const int col = table->horizontalHeader()->logicalIndexAt(pos);
            if (col >= 0)
              openColumnFunnel(col); // P2：漏斗进统一查询状态（不再 setRowHidden）
          });
  table->horizontalHeader()->setContextMenuPolicy(Qt::CustomContextMenu);
  table->installEventFilter(this);
  if (table->viewport())
    table->viewport()->installEventFilter(this);
  refreshAssetEmptyState(table, QString());

  m_viewStack->addWidget(m_tree);  // 0: 树形
  m_viewStack->addWidget(table);   // 1: 列表
  listLay->addWidget(m_viewStack, 1);
  auto *pager = new QWidget(listSection);
  pager->setObjectName(QStringLiteral("assetPager"));
  pager->setAccessibleName(tr("资产分页"));
  auto *pl = new QHBoxLayout(pager);
  pl->setContentsMargins(0, 0, 0, 0);
  pl->setSpacing(PaleoTheme::tokens().spacingXs);
  auto *previous = new QPushButton(tr("上一页"), pager);
  previous->setObjectName(QStringLiteral("assetPreviousPage"));
  previous->setAccessibleName(previous->text());
  auto *next = new QPushButton(tr("下一页"), pager);
  next->setObjectName(QStringLiteral("assetNextPage"));
  next->setAccessibleName(next->text());
  auto *pageLabel = new QLabel(pager);
  pageLabel->setObjectName(QStringLiteral("assetPageLabel"));
  pageLabel->setAccessibleName(tr("资产分页位置"));
  pl->addWidget(previous);
  pl->addWidget(pageLabel, 1);
  pl->addWidget(next);
  listLay->addWidget(pager);
  pager->hide();
  connect(m_viewStack, &QStackedWidget::currentChanged, this, &DataListPanel::applyListFilter);
  connect(previous, &QPushButton::clicked, this, [this] { --m_assetPage; applyListFilter(); });
  connect(next, &QPushButton::clicked, this, [this] { ++m_assetPage; applyListFilter(); });
  table->horizontalHeader()->setSortIndicatorShown(false);
  connect(table->horizontalHeader(), &QHeaderView::sectionClicked, this, [this, table](int column) {
    m_assetSortAscending = column == m_assetSortColumn ? !m_assetSortAscending : true;
    m_assetSortColumn = column;
    table->horizontalHeader()->setSortIndicatorShown(true);
    table->horizontalHeader()->setSortIndicator(column, m_assetSortAscending ? Qt::AscendingOrder : Qt::DescendingOrder);
    applyListFilter();
  });
  lay->addWidget(listSection, 1);

  const auto handleTreeActivation = [this](QTreeWidgetItem *item, int) {
    if (!item)
      return;
    const QString assetId = item->data(0, Qt::UserRole).toString();
    const QString wellId = item->data(0, Qt::UserRole + 1).toString();
    const QString nodeType = item->data(0, Qt::UserRole + 2).toString();
    const QString lineMode = item->data(0, Qt::UserRole + 3).toString();
    if (nodeType == QLatin1String("survey_area") || assetId == QLatin1String("survey_area"))
    {
      if (assetId == QLatin1String("project_dashboard")) emit projectDashboardActivated();
      else emit surveyAreaActivated();
      emit assetFocusRequested(assetId);
      return;
    }
    // 方向 47：集合成员/统计面叶 → 壳侧物化图层（缺席叶已禁选，到不了这里）。
    if (nodeType == QLatin1String("realization_member"))
    {
      emit realizationMemberRequested(item->data(0, Qt::UserRole + 3).toString(),
                                      item->data(0, Qt::UserRole + 4).toInt());
      return;
    }
    if (nodeType == QLatin1String("realization_stat"))
    {
      emit realizationStatRequested(item->data(0, Qt::UserRole + 3).toString(),
                                    item->data(0, Qt::UserRole + 4).toString());
      return;
    }
    if (nodeType == QLatin1String("realization_set"))
    {
      item->setExpanded(!item->isExpanded());
      return;
    }
    if (nodeType == QLatin1String("seismic_line"))
    {
      emit seismicLineActivated(assetId, lineMode);
      return;
    }
    // 「岩心照片 (N)」分支：双击跳井附件管理面板（方向 79）——面板是这组
    // 数据的管理面（清单/补锚/移除），展开折叠留给指示箭头。
    if (nodeType == QLatin1String("category") &&
        lineMode == QLatin1String("well_attachments") && !wellId.isEmpty())
    {
      showWellAttachments(wellId);
      return;
    }
    if (!wellId.isEmpty() && !assetId.isEmpty())
    {
      emit assetWellActivated(assetId, wellId);
      emit assetFocusRequested(assetId);
      return;
    }
    if (!assetId.isEmpty())
    {
      if (isSourceSinkNavAsset(nodeType, m_doc, assetId)) emit sourceSinkActivated(assetId); else emit assetActivated(assetId);
      return;
    }
    if (nodeType == QLatin1String("well"))
    {
      if (activateModelWell(item)) return;
      item->setExpanded(!item->isExpanded());
      // 双击或Enter激活井节点：打开第一条关联资产（如 A1.Las 测井曲线或井位）
      for (int i = 0; i < item->childCount(); ++i)
      {
        QTreeWidgetItem *child = item->child(i);
        const QString cid = child->data(0, Qt::UserRole).toString();
        if (!cid.isEmpty())
        {
          emit assetWellActivated(cid, wellId);
          emit assetFocusRequested(cid);
          break;
        }
      }
    }
    else
    {
      item->setExpanded(!item->isExpanded());
    }
  };

  // #236：只留 itemActivated 单通道（双击同样会发 activated）——再连
  // itemDoubleClicked 会让激活类信号（成员/统计叶）重复发射、让显式
  // toggle 翻倍。
  connect(m_tree, &QTreeWidget::itemActivated, this, handleTreeActivation);

  // P3 D3：树拖放——资产→实体（挂接/转移）、→标签（打标签）、外部文件→导入。
  connect(m_tree, &paleo::dataops::DataNavTree::assetsDroppedOnEntity, this,
          [this](const QStringList &assetIds, const QString &entityId) {
            applyEntityDrop(assetIds, entityId);
          });
  // P1-W6：拖标签意图 → handleAssetsDroppedOnTag（datalist_batch.cpp，
  // 与批量打标签同一服务路径；构造函数函数体规模闸）。
  connect(m_tree, &paleo::dataops::DataNavTree::assetsDroppedOnTag, this,
          &DataListPanel::handleAssetsDroppedOnTag);
  connect(m_tree, &paleo::dataops::DataNavTree::externalFilesDropped, this,
          &DataListPanel::handleExternalFiles);
  connect(m_tree, &paleo::dataops::DataNavTree::searchFocusRequested, this, [this] {
    if (auto *edit = findChild<QLineEdit *>(QStringLiteral("assetSearchEdit")))
      edit->setFocus();
  });

  connect(m_tree, &QTreeWidget::itemSelectionChanged, this, [this]() {
    syncAssetSelection(m_tree);
    if (!m_tree)
      return;
    const QList<QTreeWidgetItem *> sel = m_tree->selectedItems();
    if (sel.size() != 1)
      return;
    QTreeWidgetItem *item = sel.front();
    const QString wellId = item->data(0, Qt::UserRole + 1).toString();
    const QString assetId = item->data(0, Qt::UserRole).toString();
    const QString nodeType = item->data(0, Qt::UserRole + 2).toString();
    if (nodeType == QLatin1String("survey_area") || assetId == QLatin1String("survey_area"))
    {
      emit assetFocusRequested(assetId);
      return;
    }
    if (!assetId.isEmpty())
    {
      emit assetFocusRequested(assetId);
    }
    else if (!wellId.isEmpty())
    {
      emit entitiesFocusRequested({wellId});
      emit wellSelected(wellId);
    }
  });

  // D5 命令栈：会话内撤销/重做（push 见各操作处理器）。
  m_opStack = new paleo::dataops::DataOpsUndoStack(this);
  connect(m_opStack, &paleo::dataops::DataOpsUndoStack::stackChanged, this,
          [this] { refreshUndoButtons(); });

  // P3 dataops 增量 UI（过滤条/队列/视图页/徽标/命令登记）。
  m_history = std::make_shared<paleo::dataops::OperationsHistory>();
  buildDataOpsUi();

  // Default surface: one search row and the data view. Infrequent operations
  // remain available behind an explicit disclosure instead of seven tool rows.
  auto *advanced = new QWidget(listSection);
  advanced->setObjectName(QStringLiteral("dataListAdvancedOptions"));
  styleModernDataListChrome(search, m_tree, table, advanced);
  auto *advancedLayout = new QVBoxLayout(advanced);
  advancedLayout->setContentsMargins(PaleoTheme::tokens().spacingSm, PaleoTheme::tokens().spacingXs, PaleoTheme::tokens().spacingSm, PaleoTheme::tokens().spacingXs);
  advancedLayout->setSpacing(PaleoTheme::tokens().spacingXs);
  for (const char *name : {"dataListHeader", "dataOpsToolbar", "dataViewModeRow"})
    if (auto *row = findChild<QWidget *>(QLatin1String(name))) {
      listLay->removeWidget(row);
      advancedLayout->addWidget(row);
    }
  auto *typeRow = new QWidget(advanced);
  auto *typeLayout = new QHBoxLayout(typeRow);
  typeLayout->setContentsMargins(0, 0, 0, 0);
  typeLayout->addWidget(typeFilter, 1);
  typeLayout->addWidget(count);
  advancedLayout->addWidget(typeRow);
  if (auto *filters = findChild<QWidget *>(QStringLiteral("filterWrap"))) {
    listLay->removeWidget(filters);
    advancedLayout->addWidget(filters);
  }
  listLay->insertWidget(listLay->indexOf(searchRow) + 1, advanced);
  advanced->hide();
  buildSearchActions(searchRow, srl, advanced);
  m_treeSort = paleo::dataops::recalledTreeSort();

  applyListFilter();   // 空表也写计数
  PaleoIcons::applyCommandIcons(this);
  wireAssetSelection();
}

bool DataListPanel::eventFilter(QObject *watched, QEvent *event)
{
  // 键盘语义（D6.4 补实现——注释曾声称但未落地）：资产视图上
  //   Space  = 切换当前行选中态（ExtendedSelection 下 Qt 内建无此语义）；
  //   Delete = 软删当前选中（同 dataops.removeSoft 命令流，带确认与撤销）。
  // 搜索框等编辑控件不受影响（过滤器只装在资产视图上）。
  if (event && event->type() == QEvent::KeyPress)
  {
    QAbstractItemView *assetView = nullptr;
    if (watched == m_tree)
      assetView = m_tree;
    else if (m_iconView && watched == m_iconView)
      assetView = m_iconView;
    else if (m_groupTree && watched == m_groupTree)
      assetView = m_groupTree;
    else if (auto *tbl = qobject_cast<QTableWidget *>(watched);
             tbl && tbl->objectName() == QLatin1String("assetTable"))
      assetView = tbl;
    if (assetView)
    {
      auto *ke = static_cast<QKeyEvent *>(event);
      if (ke->key() == Qt::Key_Space && ke->modifiers() == Qt::NoModifier)
      {
        const QModelIndex cur = assetView->currentIndex();
        if (cur.isValid() && assetView->selectionModel())
        {
          const bool on = assetView->selectionModel()->isSelected(cur);
          assetView->selectionModel()->select(
              cur, on ? (QItemSelectionModel::Deselect | QItemSelectionModel::Rows)
                      : (QItemSelectionModel::Select | QItemSelectionModel::Rows));
        }
        return true;
      }
      if ((ke->key() == Qt::Key_Delete || ke->key() == Qt::Key_Backspace) &&
          ke->modifiers() == Qt::NoModifier && !currentAssetSelection().isEmpty())
      {
        batchRemoveSoft();
        return true;
      }
    }
  }
  if (event && event->type() == QEvent::Resize)
  {
    // #482：表指针走成员缓存（QPointer 兜底异常销毁）——原先每次 Resize
    // findChild 全子树遍历 ×2，大表拖拽窗口时纯浪费。
    if (m_rows.size() > 200 && m_assetTable && watched == m_assetTable.data())
      if (!property("paleo.pageResizeQueued").toBool()) {
        setProperty("paleo.pageResizeQueued", true);
        QTimer::singleShot(0, this, [this] { setProperty("paleo.pageResizeQueued", false); applyListFilter(); });
      }
    if (m_tree && (watched == m_tree || watched == m_tree->viewport()))
    {
      const int w = (watched == m_tree && event)
                        ? static_cast<QResizeEvent *>(event)->size().width()
                        : (m_tree ? m_tree->viewport()->width() : 0);
      if (w > 40)
      {
        if (m_tree->isColumnHidden(1))
          m_tree->setColumnHidden(1, false);
        const int statusW = QFontMetrics(m_tree->font()).horizontalAdvance(
                                tr("缺曲线 · 缺时深")) + PaleoTheme::tokens().spacingMd;
        const int col1W = qMin(statusW, qMax(72, w - 88));
        if (m_tree->columnWidth(1) != col1W)
          m_tree->setColumnWidth(1, col1W);
      }
    }
    else if (m_assetTable && (watched == m_assetTable.data() ||
                              watched == m_assetTable->viewport()))
    {
      auto *tbl = m_assetTable.data();
      const int w = (watched == tbl && event)
                        ? static_cast<QResizeEvent *>(event)->size().width()
                        : tbl->viewport()->width();
      if (w > 50)
      {
        const int c1 = qBound(30, w * 18 / 100, 60);
        const int c2 = qBound(35, w * 22 / 100, 75);
        if (tbl->columnWidth(1) != c1)
          tbl->setColumnWidth(1, c1);
        if (tbl->columnWidth(2) != c2)
          tbl->setColumnWidth(2, c2);
      }
    }
  }
  return QWidget::eventFilter(watched, event);
}

void DataListPanel::buildDataOpsUi()
{
  using namespace paleo::dataops;
  QWidget *listSection = findChild<QWidget *>(QStringLiteral("dataListSection"));
  if (!listSection)
    return;
  // #482：布局指针 qobject_cast + 判空——static_cast 无验证，布局类型一旦
  // 与假设不符（改 UI 时易发生）即静默 UB。
  auto *listLay = qobject_cast<QVBoxLayout *>(listSection->layout());
  if (!listLay)
    return;

  // ---- 头部：仅选中徽标（D1.2）——宽度契约（D9）：本行保持 P3 之前的
  //      最小宽，新增按钮全部下放工具行，列表仍可压到 ~150px。----
  if (auto *header = findChild<QWidget *>(QStringLiteral("dataListHeader")))
  {
    auto *hl = qobject_cast<QHBoxLayout *>(header->layout());
    if (!hl)
      return;
    auto *badge = new SelectionBadge(header);
    hl->addWidget(badge);
  }

  // ---- dataops 工具行（D5.2 撤销/重做 + D2.5 排序 + D7.2 列配置 +
  //      D7.1 视图模式）：头行之下、搜索行之上的独立横排。----
  auto *toolbar = new QWidget(listSection);
  toolbar->setObjectName(QStringLiteral("dataOpsToolbar"));
  toolbar->setMinimumWidth(0);
  auto *tl = new QHBoxLayout(toolbar);
  tl->setContentsMargins(0, 0, 0, 0);
  tl->setSpacing(PaleoTheme::tokens().spacingXs);
  m_undoBtn = new QPushButton(tr("撤销"), toolbar);
  m_undoBtn->setObjectName(QStringLiteral("dataUndoButton"));
  m_undoBtn->setEnabled(false);
  m_undoBtn->setStyleSheet(PaleoTheme::metricStyleSheet(QStringLiteral("font-size: {typography.label}pt; padding: {spacing.xs}px {spacing.sm}px;")));
  m_redoBtn = new QPushButton(tr("重做"), toolbar);
  m_redoBtn->setObjectName(QStringLiteral("dataRedoButton"));
  m_redoBtn->setEnabled(false);
  m_redoBtn->setStyleSheet(PaleoTheme::metricStyleSheet(QStringLiteral("font-size: {typography.label}pt; padding: {spacing.xs}px {spacing.sm}px;")));
  m_undoBtn->setMaximumWidth(paleo::ui_detail::charColumns(m_undoBtn, 20)); // R6 #845 // 长操作名截断（tooltip 全文）
  m_redoBtn->setMaximumWidth(paleo::ui_detail::charColumns(m_redoBtn, 20));
  connect(m_undoBtn, &QPushButton::clicked, this, &DataListPanel::undoOp);
  connect(m_redoBtn, &QPushButton::clicked, this, &DataListPanel::redoOp);
  tl->addWidget(m_undoBtn);
  tl->addWidget(m_redoBtn);
  // D2.5 树排序下拉（记忆在 QSettings）。
  auto *sortBox = new QComboBox(toolbar);
  sortBox->setObjectName(QStringLiteral("treeSortCombo"));
  sortBox->setToolTip(tr("树排序方式（记忆到下次会话）"));
  sortBox->addItem(tr("按名称"), int(TreeSortKind::Name));
  sortBox->addItem(tr("按时间"), int(TreeSortKind::Time));
  sortBox->addItem(tr("按类型"), int(TreeSortKind::Type));
  sortBox->addItem(tr("按大小"), int(TreeSortKind::Size));
  sortBox->setCurrentIndex(qMax(0, sortBox->findData(int(m_treeSort))));
  sortBox->setStyleSheet(PaleoTheme::metricStyleSheet(QStringLiteral("font-size: {typography.label}pt;")));
  sortBox->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  sortBox->setMinimumContentsLength(2);
  sortBox->setMinimumWidth(0);
  connect(sortBox, &QComboBox::currentIndexChanged, this, [this, sortBox](int) {
    setTreeSort(TreeSortKind(sortBox->currentData().toInt()));
  });
  tl->addWidget(sortBox);
  // D7.2 列配置。
  auto *colBtn = new QToolButton(toolbar);
  colBtn->setText(tr("列"));
  colBtn->setObjectName(QStringLiteral("columnConfigButton"));
  colBtn->setToolTip(tr("配置列（显隐/顺序）"));
  colBtn->setStyleSheet(PaleoTheme::metricStyleSheet(QStringLiteral("font-size: {typography.label}pt; padding: {spacing.xs}px {spacing.sm}px;")));
  connect(colBtn, &QToolButton::clicked, this, &DataListPanel::openColumnConfig);
  tl->addWidget(colBtn);
  tl->addStretch(1);
  // 第二行：视图模式全家（D7.1 树/表/图标 + 高速/分组）。树形/列表按钮
  // 从 header 迁入（objectName 不变；宽度契约：header 行回到 P3 前宽度）。
  auto *modeRow = new QWidget(listSection);
  modeRow->setObjectName(QStringLiteral("dataViewModeRow"));
  modeRow->setMinimumWidth(0);
  auto *ml = new QHBoxLayout(modeRow);
  ml->setContentsMargins(0, 0, 0, 0);
  ml->setSpacing(PaleoTheme::tokens().spacingXs);
  if (auto *btnGroup = findChild<QButtonGroup *>())
  {
    if (auto *header = findChild<QWidget *>(QStringLiteral("dataListHeader")))
      if (auto *treeBtn = header->findChild<QToolButton *>(QStringLiteral("treeViewButton")))
        treeBtn->setParent(modeRow);
    if (auto *header = findChild<QWidget *>(QStringLiteral("dataListHeader")))
      if (auto *listBtn = header->findChild<QToolButton *>(QStringLiteral("listViewButton")))
        listBtn->setParent(modeRow);
    if (auto *treeBtn = modeRow->findChild<QToolButton *>(QStringLiteral("treeViewButton")))
      ml->addWidget(treeBtn);
    if (auto *listBtn = modeRow->findChild<QToolButton *>(QStringLiteral("listViewButton")))
      ml->addWidget(listBtn);
    const struct
    {
      const char *name;
      const char *text;
      int id;
    } kModes[] = {
      {"iconViewButton", QT_TR_NOOP("图标"), 2},
      {"virtualViewButton", QT_TR_NOOP("高速"), 3},
      {"groupViewButton", QT_TR_NOOP("分组"), 4},
    };
    for (const auto &m : kModes)
    {
      auto *btn = new QToolButton(modeRow);
      btn->setObjectName(QLatin1String(m.name));
      btn->setText(tr(m.text));
      btn->setCheckable(true);
      btn->setStyleSheet(PaleoTheme::metricStyleSheet(QStringLiteral("font-size: {typography.label}pt; padding: {spacing.xs}px {spacing.sm}px;")));
      btnGroup->addButton(btn, m.id);
      ml->addWidget(btn);
    }
  }
  ml->addStretch(1);
  // 插到 header 之后：toolbar 第 1、模式行第 2。
  listLay->insertWidget(1, toolbar);
  listLay->insertWidget(2, modeRow);

  // ---- viewStack 新页：图标（2）/ 虚拟（3）/ 分组（4）----
  m_iconView = new AssetIconView(m_viewStack);
  m_virtualView = new AssetVirtualView(m_viewStack);
  m_groupTree = new AssetGroupTree(m_viewStack);
  // 键盘语义与树/表一致（Space 切换选中态 / Delete 软删——D6.4 补实现）。
  for (QAbstractItemView *v : {static_cast<QAbstractItemView *>(m_iconView),
                               static_cast<QAbstractItemView *>(m_groupTree)})
    v->installEventFilter(this);
  m_viewStack->addWidget(m_iconView);   // 2
  m_viewStack->addWidget(m_virtualView); // 3
  m_viewStack->addWidget(m_groupTree);  // 4
  // 图标/分组视图的激活语义与树一致（双击/回车 → 预览）。
  connect(m_iconView, &QListWidget::itemActivated, this, [this](QListWidgetItem *it) {
    if (it)
      emit assetActivated(it->data(Qt::UserRole).toString());
  });
  connect(m_groupTree, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *it, int) {
    if (it)
    {
      const QString id = it->data(0, Qt::UserRole).toString();
      if (!id.isEmpty())
        emit assetActivated(id);
    }
  });

  // ---- D2 多维过滤条 + chip 行 + 未决快捷行 ----
  auto *filterWrap = new QWidget(listSection);
  filterWrap->setObjectName(QStringLiteral("filterWrap"));
  auto *fw = new QVBoxLayout(filterWrap);
  fw->setContentsMargins(0, 0, 0, 0);
  fw->setSpacing(PaleoTheme::tokens().spacingXs);
  m_filterBar = new FilterBar(filterWrap);
  fw->addWidget(m_filterBar);
  m_chipBar = new FilterChipBar(filterWrap);
  fw->addWidget(m_chipBar);
  m_quickBar = new PendingQuickBar(filterWrap);
  fw->addWidget(m_quickBar);
  m_tagCloud = new TagCloudWidget(filterWrap);
  fw->addWidget(m_tagCloud);
  m_emptyState = new FilterEmptyState(filterWrap);
  fw->addWidget(m_emptyState);
  // 插在搜索行之后（搜索行已是 listLay 第 2 项——按索引插到其后）。
  const int searchRowIdx = [listLay]() {
    for (int i = 0; i < listLay->count(); ++i)
      if (auto *w = listLay->itemAt(i)->widget())
        if (w->findChild<QLineEdit *>(QStringLiteral("assetSearchEdit")))
          return i;
    return -1;
  }();
  listLay->insertWidget(searchRowIdx >= 0 ? searchRowIdx + 1 : listLay->count(),
                        filterWrap);

  // 过滤条信号接线（P2：全部编辑走 m_query 单一事实源 + commitQuery 统一提交）。
  connect(m_filterBar, &FilterBar::conditionAdded, this, [this](const FilterCondition &c) {
    if (m_query.addCondition(c))
      commitQuery();
  });
  connect(m_filterBar, &FilterBar::modeChanged, this, [this](bool or_) {
    if (m_query.group.orMode == or_)
      return;
    m_query.group.orMode = or_;
    commitQuery();
  });
  connect(m_filterBar, &FilterBar::presetChosen, this, [this](const QString &name) {
    // P2 W4：预设按 v2 全量恢复（列约束/标签随预设回来）；坏预设诊断上报，
    // 当前查询保持不变。
    const auto parsed = paleo::dataops::query::loadQueryPreset(name);
    if (!parsed.valid)
    {
      emit statusMessage(tr("预设「%1」无法读取：%2").arg(name, parsed.diagnostic));
      return;
    }
    applyQuery(parsed.query);
    emit statusMessage(tr("已应用过滤器预设「%1」").arg(name));
  });
  connect(m_filterBar, &FilterBar::savePresetRequested, this, [this] {
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("保存过滤器"),
                                               tr("预设名称:"), QLineEdit::Normal,
                                               QString(), &ok);
    if (ok && paleo::dataops::query::saveQueryPreset(name, m_query))
    {
      m_filterBar->reloadPresets();
      emit statusMessage(tr("过滤器已存为预设「%1」").arg(name));
    }
  });
  connect(m_filterBar, &FilterBar::shareStateRequested, this, [this] {
    // P2 W4：v2 全量状态串（条件+标签+列约束）复制到剪贴板。
    QGuiApplication::clipboard()->setText(paleo::dataops::query::serializeQuery(m_query));
    emit statusMessage(tr("过滤器状态串已复制（paleo://dataops-filter?v=2…）"));
  });
  connect(m_chipBar, &FilterChipBar::chipRemoved, this, [this](const FilterCondition &c) {
    if (m_query.removeFirstMatching(c))
      commitQuery();
  });
  connect(m_chipBar, &FilterChipBar::chipToggled, this, [this](const FilterCondition &c) {
    // 只取反首个匹配——同值多条件不再被一次点击全部翻转（W1）。
    if (m_query.toggleFirstMatching(c))
      commitQuery();
  });
  connect(m_chipBar, &FilterChipBar::columnChipRemoved, this,
          [this](paleo::dataops::query::ColumnKey k) { clearColumnConstraint(k); });
  connect(m_chipBar, &FilterChipBar::clearAllRequested, this, [this] {
    m_query.clearAll();
    commitQuery();
    emit statusMessage(tr("已清除全部过滤条件"));
  });
  connect(m_quickBar, &PendingQuickBar::quickToggled, this,
          [this](FilterDim d, bool on) {
            // on=补正向条件（去重）；off=只移除正向（否定同维条件保留）。
            if (m_query.setSwitch(d, on))
              commitQuery();
          });
  connect(m_tagCloud, &TagCloudWidget::tagClicked, this, [this](const QString &t, bool) {
    // 开关态由处理器现算（点击的 chip 可能在重建 deleteLater 队列里——
    // 其捕获的 active 态不作真相源）。
    const bool on = m_query.activeTag != t;
    m_query.activeTag = on ? t : QString();
    commitQuery();
    emit statusMessage(on ? tr("按标签「%1」过滤").arg(t) : tr("已取消标签过滤"));
  });
  connect(m_emptyState, &FilterEmptyState::relaxRequested, this, [this] {
    // 逐级放宽：最后一个条件 → 活动标签 → 最后一个列约束（镜像统一由
    // commitQuery 回写，被删条件不会从旧输入框回填）。
    if (!m_query.group.conditions.isEmpty())
      m_query.group.conditions.removeLast();
    else if (!m_query.activeTag.isEmpty())
      m_query.activeTag.clear();
    else if (!m_query.columns.isEmpty())
      m_query.columns.removeLast();
    commitQuery();
  });
  connect(m_emptyState, &FilterEmptyState::clearRequested, this, [this] {
    m_query.clearAll();
    commitQuery();
  });

  // ---- D8 导入队列面板（挂在列表段底）----
  m_importQueue = new ImportQueuePanel(listSection);
  listLay->addWidget(m_importQueue);

  // ---- 树右键菜单（D1.3 实体侧）----
  m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(m_tree, &QTreeWidget::customContextMenuRequested, this,
          [this](const QPoint &pos) { showAssetContextMenu(m_tree, pos); });

  // ---- 快捷键（D6.4/D6.6；命令面板/快捷键表在 DataPage 层）----
  // 方向63：键序登记在 shortcuts/shortcutcatalog（data.list.*），这里只按 id 绑定。
  const auto addShortcut = [this](const char *id, const char *name,
                                  std::function<void()> handler) {
    auto *sc = paleo::shortcuts::bindShortcut(QLatin1String(id), this);
    sc->setObjectName(QLatin1String(name));
    m_shortcuts.append({sc->key().toString(), QLatin1String(name)});
    connect(sc, &QShortcut::activated, this, std::move(handler));
    return sc;
  };
  addShortcut("data.list.undo", "scUndo",
              [this] { undoOp(); });
  addShortcut("data.list.redo", "scRedo",
              [this] { redoOp(); });
  addShortcut("data.list.invert", "scInvert",
              [this] { invertAssetSelection(); });
  addShortcut("data.list.selectFiltered", "scSelectFiltered",
              [this] { selectByCurrentFilter(); });
  addShortcut("data.list.rename", "scRename", [this] {
    // 实体节点 F2 → 实体重命名意图（EntityPanel/壳接）；单选数据资产 F2 → 数据对象重命名。
    const QStringList ents = currentEntitySelection();
    if (!ents.isEmpty()) { emit entityRenameRequested(ents.front()); return; }
    if (currentAssetSelection().size() == 1) renameSelectedAsset();
  });
  addShortcut("data.list.shortcuts", "scShortcuts", [this] {
    emit shortcutsDialogRequested();
  });
  addShortcut("data.list.focusSearch", "scFocusSearch", [this] {
    if (auto *edit = findChild<QLineEdit *>(QStringLiteral("assetSearchEdit")))
      edit->setFocus();
  });
  addShortcut("data.list.vimToggle", "scVimToggle", [this] {
    QSettings s(QStringLiteral("paleo"), QStringLiteral("paleo"));
    const bool on = !s.value(QStringLiteral("dataops/vimMode")).toBool();
    s.setValue(QStringLiteral("dataops/vimMode"), on);
    m_tree->setVimMode(on);
    emit statusMessage(on ? tr("Vim 风导航：开（j/k/g/G//）")
                          : tr("Vim 风导航：关"));
  });

  // 树/表键盘 Space 勾选语义（D6.4：Space = 切换选中态）——ExtendedSelection
  // 下 Qt 内建 Space 在 item view 无勾选语义；补 keyPressEvent 处理。
  installEventFilter(this);

  registerCommands();
}

#if __has_include("moc_dataopspanelops.cpp")
#include "moc_dataopspanelops.cpp"
#endif
#if __has_include("moc_dataopsimportui.cpp")
#include "moc_dataopsimportui.cpp"
#endif
#if __has_include("moc_dataopsviews.cpp")
#include "moc_dataopsviews.cpp"
#endif
bool DataListPanel::activateModelWell(QTreeWidgetItem *item) {
  const qlonglong id=item->data(0,Qt::UserRole+4).toLongLong();
  if(id<=0)return false;
  item->setExpanded(true);
  if(item->data(0,Qt::UserRole+3).toString()!=QLatin1String("well_auxiliary"))
    emit modelWellChartRequested(id,item->text(0));
  return true;
}
#if __has_include("moc_dataopswidgets.cpp")
#include "moc_dataopswidgets.cpp"
#endif
#if __has_include("moc_datanavtree.cpp")
#include "moc_datanavtree.cpp"
#endif
#if __has_include("moc_versiondialog.cpp")
#include "moc_versiondialog.cpp"
#endif
#if __has_include("moc_pendinglinkdialog.cpp")
#include "moc_pendinglinkdialog.cpp"
#endif
#if __has_include("moc_importledgerdialog.cpp")
#include "moc_importledgerdialog.cpp"
#endif
