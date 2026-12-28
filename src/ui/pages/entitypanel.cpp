// 层：视图
#include "entitypanel.h"
#include "../../services/previewdoc.h"
#include "../../workflow/assetassociation.h"
#include "../windowsizing_internal.h"
#include "../../workflow/derivationworkflow.h"
#include <QHideEvent>
#include <QSet>
#include <QShowEvent>
#include "datalistops.h"
#include "derivationgraph.h"
#include "pageshared.h"
#include "../paleotheme.h"
#include "../../services/paleotaskservice.h" // F3：GeoJSON 统计任务池路径
#include "../../catalog/datacatalog.h"
#include "../../catalog/entityview.h"
#include "dataopspanelextra.h"
#include "dataopspanelops.h"
#include <QColor>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGraphicsView>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include "../notifications/paleonotify.h"
#include <QDialog>  // 原经 <QMessageBox> 传递引入
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QToolButton>
#include <QFile>
#include <QFrame>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QLabel>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>
#include <memory>
#include <tuple>
using namespace paleo::pagesinternal;

namespace
{
  // p5a 实体视图占位格（「缺失」/「—」）：缺源可见但样式克制（upstream
  // missing-source 原则——空角色如实显示为缺失槽位，灰字、不可交互）。
  struct WellLogRow
  {
    EntityAssetLink link;
    bool unresolved = false;
  };

  void clearCellWidgets(QTableWidget *table)
  {
    if (!table)
      return;
    for (int r = 0; r < table->rowCount(); ++r)
      for (int c = 0; c < table->columnCount(); ++c)
        if (QWidget *w = table->cellWidget(r, c))
        {
          table->removeCellWidget(r, c);
          w->setParent(nullptr);
          w->deleteLater();
        }
  }
} // namespace

EntityPanel::EntityPanel(QWidget *parent)
  : QWidget(parent)
{
  setObjectName(QStringLiteral("entityViewSection")); // 壳按名摘挂到右 dock
  setMinimumWidth(0);
  auto *entityLay = new QVBoxLayout(this);
  entityLay->setContentsMargins(0, 0, 0, 0);
  entityLay->setSpacing(PaleoTheme::tokens().spacingSm);
  entityLay->setAlignment(Qt::AlignTop);
  // ---- p5a：实体角色槽与资产属性视图 ----
  // 停靠标题已是「数据属性」，不再重复一行同义小标题。
  auto *viewEmpty = new QLabel(this);
  viewEmpty->setObjectName(QStringLiteral("entityViewEmptyLabel"));
  viewEmpty->setWordWrap(true);
  PaleoTheme::styleMutedCaption(viewEmpty);
  entityLay->addWidget(viewEmpty);

  auto *viewContent = new QWidget(this);
  viewContent->setObjectName(QStringLiteral("entityViewContent"));
  auto *vcl = new QVBoxLayout(viewContent);
  vcl->setContentsMargins(0, 0, 0, 0);
  vcl->setSpacing(PaleoTheme::tokens().spacingSm);

  auto *entityHeader = new QLabel(viewContent);
  entityHeader->setObjectName(QStringLiteral("entityViewHeader"));
  // 同值标签：实体名（往往是长文件名）不顶宽面板，宽度内换行。
  entityHeader->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  entityHeader->setWordWrap(true);
  // 数据属性标题使用中性色，交互蓝只用于主操作与选中状态。
  PaleoTheme::applyThemedStyleSheet(entityHeader, [] {
    const auto &t = PaleoTheme::tokens();
    return PaleoTheme::metricStyleSheet(QStringLiteral(
               "QLabel { "
               "  background: %1; "
               "  color: %2; "
               "  font-weight: 600; "
               "  font-size: {typography.title}pt; "
               "  padding: {spacing.sm}px {spacing.md}px; "
               "  border-radius: {rounded.sm}px; "
               "  border: 1px solid %3; "
               "}"))
        .arg(t.surfaceAltRaised.name().toUpper(),
             t.text.name().toUpper(),
             t.border.name().toUpper());
  });
  vcl->addWidget(entityHeader);
  m_mappingReference = new QPushButton(tr("在编图中联动参考"), viewContent);
  m_mappingReference->setObjectName(QStringLiteral("dataMappingReference"));
  m_mappingReference->setEnabled(false);
  m_mappingReference->setToolTip(tr("请先选择已保存的编图或单因素图件版本"));
  vcl->addWidget(m_mappingReference);
  connect(m_mappingReference, &QPushButton::clicked, this, [this] {
    if (!m_mappingReferenceVersion.isEmpty())
      emit mappingReferenceRequested(m_mappingReferenceVersion);
  });

  auto *scroll = new QScrollArea(viewContent);
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  auto *scrollContainer = new QWidget(scroll);
  auto *sl = new QVBoxLayout(scrollContainer);
  sl->setContentsMargins(0, 0, 0, 0);
  sl->setSpacing(PaleoTheme::tokens().spacingSm);

  const auto addRow = [](CollapsibleSection *sec, QFormLayout *fl, const QString &label, const char *valName) -> QLabel * {
    auto *lbl = new QLabel(label, sec->container());
    PaleoTheme::applyThemedStyleSheet(lbl, [] {
      return PaleoTheme::metricStyleSheet(QStringLiteral("color: %1; font-size: {typography.label}pt;"))
          .arg(PaleoTheme::tokens().textMuted.name().toUpper());
    });
    auto *val = new QLabel(QStringLiteral("—"), sec->container());
    val->setObjectName(QLatin1String(valName));
    PaleoTheme::applyThemedStyleSheet(val, [] {
      return PaleoTheme::metricStyleSheet(QStringLiteral("color: %1; font-size: {typography.label}pt; font-weight: 500;"))
          .arg(PaleoTheme::tokens().text.name().toUpper());
    });
    val->setTextInteractionFlags(Qt::TextSelectableByMouse);
    // 内容永不下推面板宽度：值标签可压到 0（Ignored），长文本在面板现有
    // 宽度内换行/裁切，而不是把「数据属性」dock 撑宽。
    val->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    fl->addRow(lbl, val);
    return val;
  };

  // 1. 基本信息
  auto *secBasic = new CollapsibleSection(tr("基本信息"), scrollContainer);
  secBasic->setObjectName(QStringLiteral("secBasic"));
  auto *formBasic = new QFormLayout();
  secBasic->containerLayout()->addLayout(formBasic);
  formBasic->setContentsMargins(PaleoTheme::tokens().spacingXs, PaleoTheme::tokens().spacingXs, PaleoTheme::tokens().spacingXs, PaleoTheme::tokens().spacingXs);
  formBasic->setSpacing(PaleoTheme::tokens().spacingXs);
  auto *nameVal = addRow(secBasic, formBasic, tr("名称:"), "propName");
  nameVal->setWordWrap(true);
  addRow(secBasic, formBasic, tr("类型:"), "propType");
  addRow(secBasic, formBasic, tr("格式:"), "propFormat");
  auto *pathVal = addRow(secBasic, formBasic, tr("路径:"), "propPath");
  pathVal->setWordWrap(true);
  addRow(secBasic, formBasic, tr("当前版本:"), "propVersion");
  addRow(secBasic, formBasic, tr("状态:"), "propStatus");
  sl->addWidget(secBasic);

  // 2. 空间与几何
  auto *secSpatial = new CollapsibleSection(tr("空间与几何"), scrollContainer);
  secSpatial->setObjectName(QStringLiteral("secSpatial"));
  auto *formSpatial = new QFormLayout();
  secSpatial->containerLayout()->addLayout(formSpatial);
  formSpatial->setContentsMargins(PaleoTheme::tokens().spacingXs, PaleoTheme::tokens().spacingXs, PaleoTheme::tokens().spacingXs, PaleoTheme::tokens().spacingXs);
  formSpatial->setSpacing(PaleoTheme::tokens().spacingXs);
  addRow(secSpatial, formSpatial, tr("坐标系:"), "propCrs");
  auto *coordVal = addRow(secSpatial, formSpatial, tr("坐标/范围:"), "propCoord");
  coordVal->setWordWrap(true);
  addRow(secSpatial, formSpatial, tr("深度/时间:"), "propZRange");
  addRow(secSpatial, formSpatial, tr("采样/规格:"), "propGrid");
  sl->addWidget(secSpatial);

  // 3. 业务角色与关联
  auto *secRoles = new CollapsibleSection(tr("业务角色与关联"), scrollContainer);
  secRoles->setObjectName(QStringLiteral("secRoles"));
  auto *rl = secRoles->containerLayout();
  auto *roleSummary = new QLabel(secRoles->container());
  roleSummary->setObjectName(QStringLiteral("propRoleSummary"));
  roleSummary->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  roleSummary->setWordWrap(true);
  PaleoTheme::applyThemedStyleSheet(roleSummary, [] {
    return PaleoTheme::metricStyleSheet(QStringLiteral("color: %1; font-size: {typography.label}pt; margin-bottom: {spacing.xs}px;"))
        .arg(PaleoTheme::tokens().textMuted.name().toUpper());
  });
  rl->addWidget(roleSummary);
  auto *roleTable = new QTableWidget(0, 4, secRoles->container());
  roleTable->setObjectName(QStringLiteral("entityRoleTable"));
  roleTable->setAccessibleName(tr("实体角色槽"));
  roleTable->setHorizontalHeaderLabels(
      {tr("角色"), tr("主关联"), tr("其他成员"), tr("未决")});
  roleTable->verticalHeader()->setVisible(false);
  roleTable->horizontalHeader()->setStretchLastSection(true);
  roleTable->setMinimumHeight(160);
  rl->addWidget(roleTable);
  sl->addWidget(secRoles);

  // 4. 属性明细 / 特征
  auto *secDetails = new CollapsibleSection(tr("属性明细 / 特征"), scrollContainer);
  secDetails->setObjectName(QStringLiteral("secDetails"));
  auto *dl = secDetails->containerLayout();
  auto *detailsText = new QLabel(secDetails->container());
  detailsText->setObjectName(QStringLiteral("propDetailsText"));
  detailsText->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  PaleoTheme::applyThemedStyleSheet(detailsText, [] {
    return PaleoTheme::metricStyleSheet(QStringLiteral("color: %1; font-size: {typography.label}pt;"))
        .arg(PaleoTheme::tokens().text.name().toUpper());
  });
  detailsText->setWordWrap(true);
  dl->addWidget(detailsText);
  sl->addWidget(secDetails);

  // 5. 下游派生产物与版本
  auto *secDerived = new CollapsibleSection(tr("下游派生产物与版本"), scrollContainer);
  secDerived->setObjectName(QStringLiteral("secDerived"));
  auto *derLay = secDerived->containerLayout();
  auto *derivedTable = new QTableWidget(0, 3, secDerived->container());
  derivedTable->setObjectName(QStringLiteral("derivedProductsTable"));
  derivedTable->setAccessibleName(tr("下游派生产物"));
  derivedTable->setHorizontalHeaderLabels({tr("产物"), tr("版本"), tr("状态")});
  derivedTable->verticalHeader()->setVisible(false);
  derivedTable->horizontalHeader()->setStretchLastSection(true);
  derivedTable->setMinimumHeight(100);
  derLay->addWidget(derivedTable);
  auto *missing = new QLabel(secDerived->container());
  missing->setObjectName(QStringLiteral("missingSourcesLabel"));
  missing->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  missing->setWordWrap(true);
  missing->hide(); // 悬空血缘诊断只在 missingSources 非空时出现
  derLay->addWidget(missing);
  sl->addWidget(secDerived);

  sl->addStretch(1);
  scroll->setWidget(scrollContainer);
  vcl->addWidget(scroll, 1);
  entityLay->addWidget(viewContent, 1);

  buildD4Ui(); // P3 D4：CRUD 条/版本时间线/拓扑图/统计段

  entityLay->addStretch(); // Absorb unused height while the content is hidden.
  refresh(); // 初始空态（未选实体）：指引行，不留白板
}

// ===========================================================================
// P3 D4：实体/属性面板增强（wave/data-page-operations）
// ===========================================================================

void EntityPanel::buildD4Ui()
{
  using namespace paleo::dataops;
  auto *content = findChild<QWidget *>(QStringLiteral("entityViewContent"));
  if (!content)
    return;
  auto *vcl = qobject_cast<QVBoxLayout *>(content->layout());

  // ---- D4.6 实体 CRUD 工具条（表头之下）----
  auto *crud = new QWidget(content);
  crud->setObjectName(QStringLiteral("entityCrudBar"));
  auto *cl = new QHBoxLayout(crud);
  cl->setContentsMargins(0, 0, 0, 0);
  cl->setSpacing(PaleoTheme::tokens().spacingXs);
  const struct
  {
    const char *name;
    const char *text;
    const char *tip;
  } kBtns[] = {
    {"entityCreateButton", QT_TR_NOOP("新建实体"),
     QT_TR_NOOP("新建井/辅助资料/地震工区实体")},
    {"entityRenameButton", QT_TR_NOOP("重命名"),
     QT_TR_NOOP("重命名当前实体（F2）——写视图层改写表，可撤销")},
    {"entityDeleteButton", QT_TR_NOOP("删除"),
     QT_TR_NOOP("删除当前实体（软删可恢复；资产处置可选）")},
    {"entityTopologyButton", QT_TR_NOOP("拓扑"),
     QT_TR_NOOP("实体↔资产关联拓扑图")},
    {"entityHistoryButton", QT_TR_NOOP("历史"),
     QT_TR_NOOP("本面板会话内的最近操作")},
  };
  const auto handlers = std::tuple{
      [this] { beginCreateEntity(); },
      [this] { if (!m_entityId.isEmpty()) beginRenameEntity(m_entityId); },
      [this] { if (!m_entityId.isEmpty()) beginDeleteEntity(m_entityId); },
      [this] { emit statusMessage(tr("拓扑图在「关联拓扑」段实时刷新")); },
      [this] {
        OperationsHistoryDialog dlg(this);
        dlg.setEntries(m_history ? m_history->entries() : QStringList());
        dlg.exec();
      },
  };
  int bi = 0;
  for (const auto &b : kBtns)
  {
    auto *btn = new QToolButton(crud);
    btn->setObjectName(QLatin1String(b.name));
    btn->setText(tr(b.text));
    btn->setToolTip(tr(b.tip));
    btn->setStyleSheet(PaleoTheme::metricStyleSheet(QStringLiteral("font-size: {typography.label}pt; padding: {spacing.xs}px {spacing.sm}px;")));
    // D6.7 焦点指示强化：可聚焦 + 强焦点策略（焦点环走全局 QSS）。
    btn->setFocusPolicy(Qt::StrongFocus);
    const auto h = handlers;
    const int idx = bi++;
    // std::tuple 元素按序接线（编译期分发）。
    [btn, &h, idx, this](auto seq) {
      constexpr int I = decltype(seq)::value;
      if (I == idx)
        connect(btn, &QToolButton::clicked, this, std::get<I>(h));
    }(std::integral_constant<int, 0>{});
    [btn, &h, idx, this](auto seq) {
      constexpr int I = decltype(seq)::value;
      if (I == idx)
        connect(btn, &QToolButton::clicked, this, std::get<I>(h));
    }(std::integral_constant<int, 1>{});
    [btn, &h, idx, this](auto seq) {
      constexpr int I = decltype(seq)::value;
      if (I == idx)
        connect(btn, &QToolButton::clicked, this, std::get<I>(h));
    }(std::integral_constant<int, 2>{});
    [btn, &h, idx, this](auto seq) {
      constexpr int I = decltype(seq)::value;
      if (I == idx)
        connect(btn, &QToolButton::clicked, this, std::get<I>(h));
    }(std::integral_constant<int, 3>{});
    [btn, &h, idx, this](auto seq) {
      constexpr int I = decltype(seq)::value;
      if (I == idx)
        connect(btn, &QToolButton::clicked, this, std::get<I>(h));
    }(std::integral_constant<int, 4>{});
    cl->addWidget(btn);
  }
  cl->addStretch(1);
  // 插在实体头之后（vcl 第 0 项是 entityHeader，第 1 项是 scroll）。
  vcl->insertWidget(1, crud);

  // ---- D4.3 版本时间线 + D4.5 拓扑图：进 scroll 容器（secDerived 之后）----
  auto *derived = findChild<QTableWidget *>(QStringLiteral("derivedProductsTable"));
  if (derived)
  {
    QWidget *host = derived->parentWidget();
    while (host && host->objectName() != QLatin1String("secDerived") &&
           host != content)
      host = host->parentWidget();
    QVBoxLayout *sl = host && host != content
                          ? qobject_cast<QVBoxLayout *>(host->layout())
                          : nullptr;
    if (sl)
    {
      auto *secVersion = new CollapsibleSection(tr("版本时间线"), host);
      secVersion->setObjectName(QStringLiteral("secVersion"));
      m_timeline = new VersionTimeline(secVersion->container());
      m_timeline->setAbsolutePathOf([this](const CatalogVersion &v) { return m_doc ? m_doc->absolutePathForVersion(v) : QString(); });
      secVersion->containerLayout()->addWidget(m_timeline);
      sl->addWidget(secVersion);
      connect(m_timeline, &VersionTimeline::diffRequested, this, // D4.4 版本 diff：清单级
              [this](const QString &va, const QString &vb) {
                if (!m_doc || !m_doc->catalog())
                  return;
                DataCatalog *cat = m_doc->catalog();
                const CatalogVersion a = cat->versionById(va);
                const CatalogVersion b = cat->versionById(vb);
                if (a.id.isEmpty() || b.id.isEmpty())
                  return;
                VersionDiffDialog dlg(this);
                dlg.showDiff(diffVersions(a, b, m_doc->absolutePathForVersion(a),
                                          m_doc->absolutePathForVersion(b)));
                dlg.exec();
              });

      auto *secTopo = new CollapsibleSection(tr("关联拓扑"), host);
      secTopo->setObjectName(QStringLiteral("secTopo"));
      m_topology = new TopologyGraph(secTopo->container());
      m_topology->setMinimumHeight(paleo::ui_detail::lineRows(m_topology, 8)); // R6 #836
      secTopo->containerLayout()->addWidget(m_topology);
      // D4.5 点击节点 → 定位（资产 → assetFocus；实体 → entitiesFocus 由壳接）。
      connect(m_topology, &TopologyGraph::nodeClicked, this,
              [this](const QString &id, bool isEntity) {
                if (isEntity)
                  emit statusMessage(tr("拓扑：实体 %1（地图联动经壳）").arg(id));
                else
                  emit statusMessage(tr("拓扑：资产 %1").arg(id));
              });
      sl->addWidget(secTopo);

      auto *secLineage = new CollapsibleSection(tr("衍生血缘"), host);
      secLineage->setObjectName(QStringLiteral("secDerivation"));
      auto *openGraph = new QPushButton(tr("打开完整资料图谱 / 成果追溯"), secLineage->container());
      secLineage->containerLayout()->addWidget(openGraph);
      connect(openGraph, &QPushButton::clicked, this, [this] { emit graphRequested(m_entityId, m_assetId, m_versionId); });
      m_derivation = new DerivationPanel(secLineage->container());
      secLineage->containerLayout()->addWidget(m_derivation);
      sl->addWidget(secLineage);
      connect(m_derivation, &DerivationPanel::queryChanged, this, &EntityPanel::refreshDerivation);
      connect(m_derivation, &DerivationPanel::nodeClicked, this, [this](const QString &id) {
        m_graphSelected = id;
        m_derivation->graphView()->highlight(id, paleo::derivation::Service::selectionClosure(
            nullptr, m_derivationData, id));
        m_preserveGraphOnce = true;
        const QPointer<EntityPanel> self(this);
        emit versionActivated(id);
        if (self) self->m_preserveGraphOnce = false; // 定位槽可销毁宿主；无接收者也不得残留。
      });
      connect(m_timeline, &VersionTimeline::versionActivated, this, &EntityPanel::versionActivated);

      // D4.8 统计段：当前上下文的资产计数摘要。
      auto *secStats = new CollapsibleSection(tr("统计"), host);
      secStats->setObjectName(QStringLiteral("secStats"));
      auto *statsLabel = new QLabel(secStats->container());
      statsLabel->setObjectName(QStringLiteral("propStatsText"));
      statsLabel->setWordWrap(true);
      PaleoTheme::applyThemedStyleSheet(statsLabel, [] {
        return PaleoTheme::metricStyleSheet(QStringLiteral("color: %1; font-size: {typography.label}pt;"))
            .arg(PaleoTheme::tokens().text.name().toUpper());
      });
      secStats->containerLayout()->addWidget(statsLabel);
      sl->addWidget(secStats);
    }
  }

  // D4.7 角色表双击 → 编辑挂接角色（资产上下文）。
  if (auto *roleTable = findChild<QTableWidget *>(QStringLiteral("entityRoleTable")))
    connect(roleTable, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
      if (m_assetId.isEmpty() || !m_ctx.valid())
        return;
      DataCatalog *cat = m_ctx.cat;
      const QVector<EntityAssetLink> links = cat->linksForAsset(m_assetId);
      if (row < 0 || row >= links.size())
        return;
      const EntityAssetLink &l = links.at(row);
      if (l.unresolved)
        return;
      QStringList vocab;
      for (const RoleDef &d : cat->roleRegistry().forEntity(l.entityType))
        vocab << d.role;
      if (!vocab.contains(l.role))
        vocab << l.role;
      vocab.sort();
      RoleEditDialog dlg(this);
      dlg.loadRole(l.role, vocab);
      if (dlg.exec() != QDialog::Accepted || dlg.newRole() == l.role)
        return;
      // D5.5：addLink 无删除对偶 → 不可撤销确认。
      if (!PaleoNotify::ask(
              this, tr("角色变更（不可撤销）"),
              tr("将为「%1」新增角色关联 %2（原 %3 关联保留）。\n"
                 "此操作不可撤销。继续？")
                  .arg(m_assetId, dlg.newRole(), l.role),
              PaleoNotify::AskButtons::YesNo, PaleoNotify::AskDefault::Platform,
              PaleoNotify::AskIcon::Warning))
        return;
      EntityAssetLink nl = l;
      nl.role = dlg.newRole();
      nl.isPrimary = false;
      QString err;
      if (paleo::assetassociation::apply(cat, {nl.assetId, nl.entityId, nl.role, cat->mutationSeq(), -1, false}, &err))
      {
        if (m_history)
          m_history->push(tr("角色变更 %1：%2→%3")
                              .arg(m_assetId, l.role, dlg.newRole()));
        refresh();
        emit entityRefreshRequested();
        emit statusMessage(tr("已新增角色关联 %1（不可撤销）").arg(dlg.newRole()));
      }
      else
        emit statusMessage(tr("角色变更失败：%1").arg(err));
    });
}

void EntityPanel::setMultiContext(const QStringList &entityIds,
                                  const QStringList &assetIds)
{
  m_multiEntityIds = entityIds;
  m_multiAssetIds = assetIds;
  refresh();
}

void EntityPanel::refreshMultiSummary()
{
  if (auto *bar = findChild<QWidget *>(QStringLiteral("entityCrudBar"))) bar->hide();
  auto *content = findChild<QWidget *>(QStringLiteral("entityViewContent"));
  auto *empty = findChild<QLabel *>(QStringLiteral("entityViewEmptyLabel"));
  auto *header = findChild<QLabel *>(QStringLiteral("entityViewHeader"));
  if (!content || !empty || !header)
    return;
  empty->setVisible(false);
  content->setVisible(true);
  header->setText(tr("已选 %1 个资产 / %2 个实体（批量概要）")
                      .arg(m_multiAssetIds.size())
                      .arg(m_multiEntityIds.size()));
  DataCatalog *cat = m_doc ? m_doc->catalog() : nullptr;
  QMap<QString, int> byType, byStatus;
  QSet<QString> commonEntities;
  bool first = true;
  QStringList allTags;
  int totalVersions = 0;
  const paleo::dataops::EntityOverrideStore *ov = m_ctx.entityOverrides;
  for (const QString &id : m_multiAssetIds)
  {
    const CatalogAsset a = cat ? cat->assetById(id) : CatalogAsset();
    if (a.id.isEmpty())
      continue;
    byType[a.type] += 1;
    const CatalogVersion v = cat->currentVersion(id);
    byStatus[v.stage.isEmpty() ? QStringLiteral("RAW") : v.stage] += 1;
    totalVersions += cat->versionsForAsset(id).size();
    QSet<QString> ents;
    for (const EntityAssetLink &l : cat->linksForAsset(id))
      if (!l.unresolved && !l.entityId.isEmpty())
        ents.insert(l.entityId);
    commonEntities = first ? ents : (commonEntities & ents);
    first = false;
  }
  if (ov)
    for (const QString &e : m_multiEntityIds)
    {
      const CatalogEntity ent = cat ? cat->entityById(e) : CatalogEntity();
      if (!ent.id.isEmpty())
        byType[tr("实体:") + ent.entityType] += 1;
    }
  QStringList typeParts, statusParts;
  for (auto it = byType.constBegin(); it != byType.constEnd(); ++it)
    typeParts << QStringLiteral("%1 ×%2").arg(it.key()).arg(it.value());
  for (auto it = byStatus.constBegin(); it != byStatus.constEnd(); ++it)
    statusParts << QStringLiteral("%1 ×%2").arg(it.key()).arg(it.value());
  QStringList entsShown;
  if (cat)
    for (const QString &e : commonEntities)
    {
      const CatalogEntity ent = cat->entityById(e);
      entsShown << (ov ? ov->displayName(ent) : ent.name);
    }
  if (auto *stats = findChild<QLabel *>(QStringLiteral("propStatsText")))
    stats->setText(tr("批量概要：%1").arg(typeParts.join(QStringLiteral("、"))));
  if (auto *details = findChild<QLabel *>(QStringLiteral("propDetailsText")))
    details->setText(
        tr("类型分布：%1\n状态分布：%2\n版本总数：%3\n共同实体：%4")
            .arg(typeParts.join(QStringLiteral("、")),
                 statusParts.join(QStringLiteral("、")))
            .arg(totalVersions)
            .arg(entsShown.isEmpty() ? tr("无") : entsShown.join(QStringLiteral("、"))));
  if (auto *roleTable = findChild<QTableWidget *>(QStringLiteral("entityRoleTable")))
  {
    clearCellWidgets(roleTable);
    roleTable->setRowCount(0);
  }
  if (auto *derived = findChild<QTableWidget *>(QStringLiteral("derivedProductsTable")))
    derived->setRowCount(0);
  if (m_timeline)
    m_timeline->loadVersions({});
}

// ---- D4.6 实体 CRUD ---------------------------------------------------------

void EntityPanel::setDocService(PreviewDocService *doc)
{
  m_doc = doc; m_versionId.clear(); m_graphSelected.clear(); m_preserveGraphOnce = false;
  // #411：换服务即换工程语境——路径→统计缓存清（防跨工程错配 + 无界增长）。
  m_geoSummaryCache.clear();
  refreshDerivation();
}
void EntityPanel::setVersionContext(const QString &assetId, const QString &versionId)
{
  const bool preserve = m_preserveGraphOnce && m_graphSelected == versionId;
  setContext(m_doc ? m_doc->entityIdForAsset(assetId) : QString(), assetId);
  m_versionId = versionId; m_graphSelected = versionId;
  m_preserveGraphOnce = preserve;
  refresh();
}
void EntityPanel::refreshDerivation()
{
  if (!m_derivation) return;
  if (m_preserveGraphOnce) { m_preserveGraphOnce = false; return; }
  auto query = m_derivation->query();
  query.entityId = m_entityId; query.assetId = (m_assetId == QLatin1String("project_dashboard") || m_assetId == QLatin1String("survey_area")) ? QString() : m_assetId; query.versionId = m_versionId;
  if (m_multiAssetIds.size() > 1) { query.entityId.clear(); query.assetId.clear(); query.versionId.clear(); }
  if (!m_derivationWorkflow) {
    paleo::derivation::Graph missing; missing.message = tr("血缘查询编排未注入");
    m_derivationData = {}; m_derivation->setGraph(missing); return;
  }
  if (!m_doc || !m_doc->catalog()) { m_derivationWorkflow->cancel(); m_derivationData = {}; m_derivation->setGraph({}); return; }
  if (isVisible()) {
    paleo::derivation::Graph pending; pending.message = tr("正在后台查询血缘，可在任务中心查看或取消");
    m_derivationData = {}; m_derivation->setGraph(pending);
    m_derivationWorkflow->request(m_doc->catalog(), m_doc->taskService(), query);
  }
}

void EntityPanel::setContext(const QString &entityId, const QString &assetId)
{
  m_entityId = entityId;
  m_assetId = assetId;
  if (auto *crud = findChild<QWidget *>(QStringLiteral("entityCrudBar")))
    crud->setVisible(!m_entityId.isEmpty() &&
                     m_assetId != QLatin1String("project_dashboard") &&
                     m_assetId != QLatin1String("survey_area"));

  m_versionId.clear(); m_graphSelected.clear(); m_preserveGraphOnce = false;
  m_multiAssetIds.clear();
  m_multiEntityIds.clear();
}

bool EntityPanel::requestGeoJsonSummary(
    const QString &absPath,
    const std::function<void(const PreviewDocService::GeoJsonSummary &)> &apply)
{
  // F3（goal/perf-systematize 簇2）：缓存命中/无任务服务 = 同步直装（返回
  // true，调用方跳过占位覆盖）；任务池路径异步回调（世代号防陈旧）。
  if (auto it = m_geoSummaryCache.constFind(absPath); it != m_geoSummaryCache.constEnd())
  {
    apply(it.value());
    return true;
  }
  PaleoTaskService *svc = m_doc ? m_doc->taskService() : nullptr;
  if (!svc)
  {
    PreviewDocService::GeoJsonSummary sum;
    PreviewDocService::geoJsonSummaryAt(absPath, &sum, nullptr); // 失败=空 summary（回退态）
    if (m_geoSummaryCache.size() >= kGeoSummaryCacheMax)
      m_geoSummaryCache.clear(); // #411：无界缓存→封顶清空（摘要便宜，重建可接受）
    m_geoSummaryCache.insert(absPath, sum);
    apply(sum);
    return true;
  }
  const int seq = ++m_geoSeq;
  auto out = std::make_shared<PreviewDocService::GeoJsonSummary>();
  auto *task = svc->start(
      tr("统计 GeoJSON 属性"), [absPath, out](PaleoTask *) -> QString {
        QString err;
        if (!PreviewDocService::geoJsonSummaryAt(absPath, out.get(), &err) && !err.isEmpty())
          return err;
        return QString();
      },
      QString(), /*quiet=*/true); // 交互内嵌取数——不拉起任务中心
  connect(task, &PaleoTask::finished, this, [this, seq, absPath, out, apply]() {
    if (seq != m_geoSeq)
      return; // 陈旧结果丢弃：新选择已接管
    if (m_geoSummaryCache.size() >= kGeoSummaryCacheMax)
      m_geoSummaryCache.clear();
    m_geoSummaryCache.insert(absPath, *out);
    apply(*out);
  });
  return false;
}
// AUTOMOC：dataopspanelextra.h 的 Q_OBJECT 类（VersionTimeline/TopologyGraph/
// 各对话框）——本 TU 持有 moc（datalist.cpp 已持 panelops/undo/views 等）。
// __has_include 守卫：lint 门 configure-only 场景跳过（详见 datalist.cpp 尾注）。
#if __has_include("moc_dataopspanelextra.cpp")
#include "moc_dataopspanelextra.cpp"
#endif

void EntityPanel::hideEvent(QHideEvent *event) {
  if (m_derivationWorkflow) m_derivationWorkflow->cancel();
  QWidget::hideEvent(event);
}
void EntityPanel::showEvent(QShowEvent *event) {
  QWidget::showEvent(event); refreshDerivation();
}
