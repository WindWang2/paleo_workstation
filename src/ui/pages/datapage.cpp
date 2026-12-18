// 层：视图
#include "datapage.h"

#include "datalist.h"
#include "entitypanel.h"
#include "datagraphpage.h"
#include "pageshared.h"

#include "../../catalog/datacatalog_api.h"
#include "../../services/previewdoc.h"
#include "dataopspalette.h"
#include "dataopsviews.h"

#include <QDynamicPropertyChangeEvent>
#include <QScopedValueRollback>
#include <QShortcut>
#include <QSignalBlocker>
#include <QTimer>

using namespace paleo::pagesinternal;

DataPage::DataPage(QWidget *parent, StorageGovernanceController *storageController)
  : QWidget(parent)
{
  setMinimumWidth(0);
  auto *lay = panelLayout(this);

  // W5 分家：列表侧（导入段 + 列表段）与实体视图段各自成件；壳按 ribbon
  // 布局重新安放（entityViewSection() 返回 EntityPanel 本体，可按名摘挂）。
  m_listPanel = new DataListPanel(this, storageController);
  m_entityPanel = new EntityPanel(this);
  m_graphPage = new DataGraphPage(this);
  m_graphPage->hide();
  connect(m_graphPage, &DataGraphPage::assetFocusRequested, this, &DataPage::selectAsset);
  connect(m_graphPage, &DataGraphPage::entityFocusRequested, this, [this](const QString &id) { selectAssetsForEntities({id}); });
  connect(m_graphPage, &DataGraphPage::versionFocusRequested, this, &DataPage::focusVersion);
  connect(m_graphPage, &DataGraphPage::assetActivated, this, &DataPage::assetActivated);
  connect(m_graphPage, &DataGraphPage::versionActivated, this, &DataPage::versionActivated);
  connect(m_graphPage, &DataGraphPage::wellSelected, this, &DataPage::wellSelected);
  connect(m_listPanel, &DataListPanel::graphRequested, this, [this](const QString &asset) {
    selectAsset(asset); openDataGraph();
  });
  connect(m_listPanel, &DataListPanel::graphDataChanged, this, [this] { m_graphPage->setPresentation(m_listPanel->graphPresentation()); });
  connect(m_listPanel, &DataListPanel::entityRefreshRequested, this, [this] { m_graphPage->setPresentation(m_listPanel->graphPresentation()); });
  lay->addWidget(m_listPanel, 1);
  lay->addSpacing(PaleoTheme::tokens().spacingMd); // spacing.md between groups
  lay->addWidget(m_entityPanel, 1);

  // 信号直转：子面板信号签名即本页对外信号（壳/测试接的是 DataPage）。
  connect(m_listPanel, &DataListPanel::importRequested, this,
          &DataPage::importRequested);
  connect(m_listPanel, &DataListPanel::assetActivated, this,
          &DataPage::assetActivated);
  connect(m_listPanel, &DataListPanel::assetWellActivated, this,
          &DataPage::assetWellActivated);
  connect(m_listPanel, &DataListPanel::modelWellChartRequested, this,
          &DataPage::modelWellChartRequested);
  connect(m_listPanel, &DataListPanel::seismicLineActivated, this,
          &DataPage::seismicLineActivated);
  connect(m_listPanel, &DataListPanel::wellSelected, this,
          &DataPage::wellSelected);
  connect(m_listPanel, &DataListPanel::projectDashboardActivated, this, &DataPage::projectDashboardActivated);
  connect(m_listPanel, &DataListPanel::surveyAreaActivated, this,
          &DataPage::surveyAreaActivated);
  // 列表内部建/撤挂接后的实体视图联动（原来走同一 refreshAssetTable）。
  connect(m_listPanel, &DataListPanel::entityRefreshRequested, m_entityPanel,
          &EntityPanel::refresh);
  // 列表内选中 → 壳统一走 selectAsset/selectAssetsForEntities（实体视图联动
  // 口径与旧同件实现一致）。
  connect(m_listPanel, &DataListPanel::assetFocusRequested, this,
          &DataPage::selectAsset);
  connect(m_listPanel, &DataListPanel::entitiesFocusRequested, this,
          &DataPage::selectAssetsForEntities);

  connect(m_listPanel, &DataListPanel::versionActivated, this, &DataPage::versionActivated);
  connect(m_entityPanel, &EntityPanel::versionActivated, this, &DataPage::versionActivated);
  connect(m_entityPanel, &EntityPanel::graphRequested, this, &DataPage::entityGraphRequested);
  connect(m_entityPanel, &EntityPanel::mappingReferenceRequested, this,
          &DataPage::mappingReferenceRequested);
  wireDataOps();
}

// P3 dataops 接线（wave/data-page-operations）：共享命令栈/存储、命令面板
//（Ctrl+Shift+P）、快捷键表（?）、状态反馈信号、实体 CRUD 意图、多选批量概要。
void DataPage::wireDataOps()
{
  if (m_dataopsWired)
    return;
  m_dataopsWired = true;
  using namespace paleo::dataops;

  // 共享栈：列表侧拥有（stores + DataOpsUndoStack + OperationsHistory），
  // 实体侧写操作进同一条栈。
  m_entityPanel->setSharedOps(m_listPanel->opsContext(), m_listPanel->opStack(),
                              m_listPanel->operationsHistory(),
                              m_listPanel->commandService());

  // 状态反馈（D5.4/D8）与外部导入意图（D3.2）直转。
  connect(m_listPanel, &DataListPanel::statusMessage, this, &DataPage::statusMessage);
  connect(m_listPanel, &DataListPanel::externalImportRequested, this,
          &DataPage::externalImportRequested);
  connect(m_entityPanel, &EntityPanel::statusMessage, this, &DataPage::statusMessage);
  // 实体 CRUD 联动（实体侧改完请列表/实体视图重取）。
  connect(m_entityPanel, &EntityPanel::entityRefreshRequested, this,
          &DataPage::refreshAssetTable);
  // 井曲线「设为主文件」：点击时按 assetId+role+entityId 重查下标。刷新延后到
  // 点击返回之后，避免拆掉正在发信号的按钮。
  connect(m_entityPanel, &EntityPanel::wellLogSetPrimaryRequested, this,
          [this](const QString &entityId, const QString &assetId) {
            DataCatalog *cat = nullptr;
            if (PreviewDocService *doc = docService())
              cat = doc->catalog();
            if (!cat)
              return;
            const QString role = QStringLiteral("well_log");
            if (paleo::dataops::indexOfLink(cat, assetId, role, entityId) < 0)
            {
              emit statusMessage(tr("设为主文件失败：找不到这条测井关联"));
              return;
            }
            const QPointer<DataCatalog> catalog(cat);
            const auto path = cat->catalogPath();
            QTimer::singleShot(0, this, [this, catalog, path, entityId, assetId, role] {
              if (!catalog || catalog != m_listPanel->opsContext().cat ||
                  !catalog->isOpen() || catalog->catalogPath() != path) return;
              QString previous;
              for (const auto &link : catalog->linksForEntity(entityId))
                if (!link.unresolved && link.role == role && link.isPrimary)
                  previous = link.assetId;
              if (previous == assetId || indexOfLink(catalog, assetId, role, entityId) < 0) return;
              m_listPanel->pushCommand(new SetPrimaryCmd(
                  m_listPanel->opsContext(), assetId, role, entityId, previous));
            });
          });
  // 树内 F2/菜单实体意图 → 实体面板执行（同一套对话框/命令栈）。
  connect(m_listPanel, &DataListPanel::entityRenameRequested, m_entityPanel,
          &EntityPanel::beginRenameEntity);
  connect(m_listPanel, &DataListPanel::entityDeleteRequested, m_entityPanel,
          &EntityPanel::beginDeleteEntity);
  // D6.3 快捷键表（? 键在列表侧，对话框在这里开）。
  connect(m_listPanel, &DataListPanel::shortcutsDialogRequested, this,
          &DataPage::openShortcutsDialog);

  // 实体联动高亮保留角色表，手动多选仍显示批量概要。
  connect(m_listPanel, &DataListPanel::selectionCountChanged, this, [this](int assets, int) {
    if (!m_preservingEntitySelection &&
        (!m_listPanel->isRestoringAssetSelection() || m_entityPanel->isMultiContext()) &&
        assets > 1)
      m_entityPanel->setMultiContext({}, m_listPanel->currentAssetSelection().values());
  });

  // D6.1 命令面板（数据页内）。goal/ui-experience-polish：原 Ctrl+K 与主窗
  // 定位器（DESIGN.md QGIS 控件映射：搜索命令 Ctrl+K → QgsLocator）同键
  // 同 WindowShortcut 上下文——Qt 歧义消解下两键全哑；命令面板让位改
  // Ctrl+Shift+P（编辑器惯例），Ctrl+K 归定位器独占。
  // 方向63：键序登记在 shortcuts/shortcutcatalog（data.palette.open）。
  auto *paletteSc = paleo::shortcuts::bindShortcut(QStringLiteral("data.palette.open"), this);
  paletteSc->setObjectName(QStringLiteral("scCommandPalette"));
  connect(paletteSc, &QShortcut::activated, this, &DataPage::openCommandPalette);
}

void DataPage::setDataGraphWorkflow(DataGraphWorkflow *workflow)
{
  if (m_graphPage)
    m_graphPage->setWorkflow(workflow);
}

void DataPage::setDerivationWorkflow(DerivationWorkflow *workflow)
{
  if (m_entityPanel)
    m_entityPanel->setDerivationWorkflow(workflow);
}

void DataPage::setGraphWorkflows(DataGraphWorkflow *graphWorkflow, DerivationWorkflow *derivationWorkflow)
{
  setDataGraphWorkflow(graphWorkflow);
  setDerivationWorkflow(derivationWorkflow);
}

void DataPage::setImportToolsEnabled(bool enabled, const QString &reason)
{
  m_listPanel->setImportToolsEnabled(enabled, reason);
}

void DataPage::setImportSectionVisible(bool visible)
{
  m_listPanel->setImportSectionVisible(visible);
}

void DataPage::openCommandPalette()
{
  using namespace paleo::dataops;
  DataCommandPalette palette(this);
  QVector<DataCommandPalette::Source> sources;
  // 1) 动作/过滤器命令（D6.2 注册表）。
  const CommandRegistry &reg = m_listPanel->commandRegistry();
  for (const CommandEntry &e : reg.all())
  {
    DataCommandPalette::Source s;
    s.kind = QStringLiteral("command");
    s.id = e.id;
    s.title = e.title;
    s.subtitle = e.category + (e.shortcut.isEmpty()
                                   ? QString()
                                   : QStringLiteral(" · ") + e.shortcut);
    s.weight = e.weight;
    s.trigger = e.trigger; // 可空（纯登记面）
    sources.append(s);
  }
  // 2) 资产 + 实体（模糊搜定位）。
  if (PreviewDocService *svc = docService())
    if (DataCatalog *cat = svc->catalog())
    {
      for (const CatalogAsset &a : cat->assets())
      {
        DataCommandPalette::Source s;
        s.kind = QStringLiteral("asset");
        s.id = a.id;
        s.title = a.displayName;
        s.subtitle = tr("资产 · %1").arg(a.type);
        sources.append(s);
      }
      const paleo::dataops::EntityOverrideStore *ov =
          m_listPanel->opsContext().entityOverrides;
      for (const CatalogEntity &e : cat->entities())
      {
        DataCommandPalette::Source s;
        s.kind = QStringLiteral("entity");
        s.id = e.id;
        s.title = ov ? ov->displayName(e) : e.name;
        s.subtitle = tr("实体 · %1").arg(e.entityType);
        sources.append(s);
      }
    }
  palette.setSources(std::move(sources));
  connect(&palette, &DataCommandPalette::assetChosen, this, [this](const QString &id) {
    selectAsset(id);
    emit assetActivated(id);
  });
  connect(&palette, &DataCommandPalette::entityChosen, this, [this](const QString &id) {
    selectAssetsForEntities({id});
  });
  palette.exec();
}

void DataPage::openShortcutsDialog()
{
  using namespace paleo::dataops;
  // 快捷键表 = 列表侧注册表 + 内建 Qt 行为说明。
  CommandRegistry reg = m_listPanel->commandRegistry();
  CommandEntry e;
  e.id = QStringLiteral("qt.selectAll");
  e.title = tr("全选（内建）");
  e.category = tr("选择");
  e.shortcut = QStringLiteral("Ctrl+A");
  reg.registerCommand(e);
  ShortcutsDialog dlg(this);
  dlg.loadRegistry(reg);
  dlg.exec();
}

bool DataPage::vimModeEnabled() const
{
  QSettings s(QStringLiteral("paleo"), QStringLiteral("paleo"));
  return s.value(QStringLiteral("dataops/vimMode")).toBool();
}

void DataPage::setVimModeEnabled(bool on)
{
  QSettings s(QStringLiteral("paleo"), QStringLiteral("paleo"));
  s.setValue(QStringLiteral("dataops/vimMode"), on);
  if (auto *nav = findChild<paleo::dataops::DataNavTree *>(QStringLiteral("dataTree")))
    nav->setVimMode(on);
}

bool DataPage::event(QEvent *event)
{
  // 壳经动态属性 "paleo.page.importsvc" 绑门面——属性变化时下发两个子面板。
  if (event->type() == QEvent::DynamicPropertyChange)
  {
    auto *dpe = static_cast<QDynamicPropertyChangeEvent *>(event);
    if (dpe->propertyName() == "paleo.page.importsvc")
    {
      PreviewDocService *doc = docService();
      if (m_listPanel)
        m_listPanel->setDocService(doc);
      if (m_entityPanel)
        m_entityPanel->setDocService(doc);
      m_graphPage->setDocService(doc);
      // 门面变化（新工程/重开）→ 实体侧共享 ops 重新下发（ctx 指针随列表侧
      // refreshAssetTable 重载，这里保证面板构造后就有栈可用）。
      m_entityPanel->setSharedOps(m_listPanel->opsContext(), m_listPanel->opStack(),
                                  m_listPanel->operationsHistory(),
                                  m_listPanel->commandService());
    }
  }
  return QWidget::event(event);
}

PreviewDocService *DataPage::docService() const
{
  return qobject_cast<PreviewDocService *>(
      property("paleo.page.importsvc").value<QObject *>());
}

void DataPage::refreshAssetTable()
{
  const QString entity = property("paleo.page.entityId").toString();
  const bool entityContext = !m_entityPanel->isMultiContext() &&
      property("paleo.page.assetId").toString().isEmpty() && !entity.isEmpty();
  // p5a：catalog.changed() 接到本槽——实体视图一并重取（口径与旧同件实现
  // 一致：先实体后列表）。P3：共享 ops 上下文随刷新重下发（列表侧
  // loadStoresForCatalog 之后的 ctx 才带有效 catalog/store 指针）。
  if (m_listPanel) {
    const QScopedValueRollback preserve(m_preservingEntitySelection, m_preservingEntitySelection || entityContext);
    m_listPanel->refreshAssetTable();
  }
  if (m_entityPanel)
  {
    m_entityPanel->setSharedOps(m_listPanel->opsContext(), m_listPanel->opStack(),
                                m_listPanel->operationsHistory(),
                                m_listPanel->commandService());
    m_entityPanel->refresh();
  }
  // A model-well tree node has no asset ID. Rebuilding the asset list must not
  // discard the selected well when a prediction/result version is committed.
  if (entityContext && docService() && docService()->catalog()->hasEntity(entity)) {
    focusWell(entity);
    emit wellSelected(entity);
  }
}

void DataPage::refreshEntityView()
{
  if (m_entityPanel)
    m_entityPanel->refresh();
}

void DataPage::applyListFilter()
{
  if (m_listPanel)
    m_listPanel->applyListFilter();
}

void DataPage::setUnresolvedFilter(bool on)
{
  if (m_listPanel)
    m_listPanel->setUnresolvedFilter(on);
}

void DataPage::selectAssetsForEntities(const QStringList &entityIds)
{
  setProperty("paleo.page.versionId", QString());
  m_graphPage->setSelection(entityIds.value(0), QString());
  // p5a：首个选中 id 驱动实体角色槽视图；空选择清回空态（地图取消点选）。
  setProperty("paleo.page.entityId",
              entityIds.isEmpty() ? QString() : entityIds.front());
  setProperty("paleo.page.assetId", QString());
  if (m_entityPanel)
  {
    m_entityPanel->setContext(
        entityIds.isEmpty() ? QString() : entityIds.front(), QString());
    m_entityPanel->refresh();
  }
  if (m_listPanel) {
    const QScopedValueRollback preserve(m_preservingEntitySelection, m_preservingEntitySelection || entityIds.size() == 1);
    m_listPanel->selectAssetsForEntities(entityIds);
  }
}

void DataPage::selectAsset(const QString &assetId)
{
  if (assetId.isEmpty() || assetId == QLatin1String("graph")) {
    setProperty("paleo.page.versionId", QString());
    // 离开预览时只清数据列表/实体面板，不清图谱内部焦点；切回图谱继续原位置。
    setProperty("paleo.page.assetId", QString());
    setProperty("paleo.page.entityId", QString());
    if (m_entityPanel) {
      m_entityPanel->setContext(QString(), QString());
      m_entityPanel->refresh();
    }
    if (m_listPanel) m_listPanel->selectAssetInViews(assetId);
    return;
  }
  if (assetId.startsWith(QLatin1String("model-well:"))) {
    const auto *doc = docService();
    const QString well = doc ? doc->entityIdForModelWell(assetId.mid(11).toLongLong()) : QString();
    focusWell(well);
    if (!well.isEmpty()) emit wellSelected(well);
    return;
  }
  setProperty("paleo.page.versionId", QString());
  const bool overview = assetId == QLatin1String("project_dashboard") || assetId == QLatin1String("survey_area");
  const QString catalogAsset = overview ? QString() : assetId;
  m_graphPage->setSelection(QString(), catalogAsset);
  setProperty("paleo.page.assetId", catalogAsset);
  PreviewDocService *svc = docService();
  const QString matchedEntity = svc ? svc->entityIdForAsset(assetId) : QString();
  setProperty("paleo.page.entityId", matchedEntity);
  if (m_entityPanel)
  {
    m_entityPanel->setContext(matchedEntity, assetId);
    m_entityPanel->refresh();
  }
  if (m_listPanel)
    m_listPanel->selectAssetInViews(assetId);
}

// AUTOMOC：dataopspalette.h 的 Q_OBJECT 类（命令面板/快捷键表）。
// __has_include 守卫：lint 门 configure-only 场景跳过（详见 datalist.cpp 尾注）。
#if __has_include("moc_dataopspalette.cpp")
#include "moc_dataopspalette.cpp"
#include "../shortcuts/shortcutcatalog.h"
#endif

void DataPage::focusVersion(const QString &assetId, const QString &versionId)
{
  setProperty("paleo.page.versionId", versionId);
  m_graphPage->setSelection(QString(), assetId, versionId);
  setProperty("paleo.page.assetId", assetId);
  PreviewDocService *svc = docService();
  setProperty("paleo.page.entityId", svc ? svc->entityIdForAsset(assetId) : QString());
  if (m_entityPanel) m_entityPanel->setVersionContext(assetId, versionId);
  if (m_listPanel) m_listPanel->selectAssetInViews(assetId);
}

void DataPage::openDataGraph()
{
  m_graphPage->setPresentation(m_listPanel->graphPresentation());
  emit graphRequested(property("paleo.page.assetId").toString(), property("paleo.page.versionId").toString());
}

void DataPage::focusWell(const QString &entityId)
{
  // 井位导航负责打开指定井资料；列表定位只高亮，不再激活另一份文件造成回跳。
  const QSignalBlocker blocker(m_listPanel);
  selectAssetsForEntities({entityId});
}
