// 层：视图
#include "datagraphpage.h"
#include "datagraphsceneitems.h"
#include "datagraphstyle.h"
#include "datagraphcanvas.h"
#include "../../catalog/datacatalog.h"
#include "../../services/previewdoc.h"
#include "../../workflow/datagraphworkflow.h"
#include "../paleoicons.h"
#include "../paleotheme.h"
#include <QComboBox>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include "../paleofiledialog.h"
#include <QFileInfo>
#include <QSettings>
#include <QGraphicsObject>
#include <QGraphicsScene>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsView>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHideEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPaintEvent>
#include <QPainter>
#include <QTextBrowser>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QStyle>
#include <QStyleOptionGraphicsItem>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidgetAction>
#include <cmath>

using namespace paleo::datagraph;

namespace {
void syncActionTip(QWidget *widget, bool enabled, const QString &usage, const QString &reason)
{
  widget->setEnabled(enabled);
  widget->setToolTip(enabled ? usage : reason);
}
void syncDataGraphBack(QToolButton *back, bool hasHistory)
{
  const QString tip = hasHistory
                          ? QCoreApplication::translate("DataGraphPage", "返回上一图谱")
                          : QCoreApplication::translate("DataGraphPage", "没有可返回的图谱");
  back->setEnabled(hasHistory);
  back->setToolTip(tip);
  back->setAccessibleName(tip);
}
void syncDataGraphExport(QToolButton *button, bool busy, bool hasNodes)
{
  const bool on = !busy && hasNodes;
  const QString tip = on ? QCoreApplication::translate("DataGraphPage", "导出当前图谱")
                     : busy ? QCoreApplication::translate("DataGraphPage", "正在计算图谱，完成后才能导出")
                            : QCoreApplication::translate("DataGraphPage", "当前图谱没有可导出的节点");
  button->setEnabled(on);
  button->setToolTip(tip);
  button->setAccessibleName(tip);
}
void rememberDataGraphMode(QComboBox *combo) {
  QSettings s;
  s.setValue(QStringLiteral("datagraph/lastMode"), combo->currentData().toInt());
}
} // namespace

DataGraphPage::DataGraphPage(QWidget *parent)
    : QWidget(parent) {
  setObjectName(QStringLiteral("dataGraphPage"));
  setAccessibleName(tr("资料关联与成果血缘图谱"));
  const auto &t = PaleoTheme::tokens();
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(t.spacingXs, t.spacingXs, t.spacingXs, t.spacingXs);
  layout->setSpacing(t.spacingXs);
  auto *bar = new QWidget(this);
  bar->setObjectName(QStringLiteral("dataGraphToolBar"));
  PaleoTheme::applyThemedStyleSheet(bar, [] { return PaleoTheme::graphSurfaceStyleSheet(); });
  auto *barLayout = new QHBoxLayout(bar);
  barLayout->setContentsMargins(t.spacingXs, t.spacingXs / 2, t.spacingXs, t.spacingXs / 2);
  barLayout->setSpacing(t.spacingXs);
  const auto iconButton = [bar](const char *name, const char *,
                                const QString &tip) {
    auto *button = new QToolButton(bar);
    button->setObjectName(QLatin1String(name));
    button->setIcon(PaleoTheme::graphIcon(QLatin1String(name)));
    button->setIconSize(PaleoIcons::toolbarSize());
    button->setAutoRaise(true);
    button->setToolTip(tip);
    button->setAccessibleName(tip);
    return button;
  };
  m_mode = new QComboBox(bar);
  m_mode->setObjectName("dataGraphMode");
  m_mode->setToolTip(tr("图谱模式"));
  m_mode->addItem(tr("资料知识图谱"), int(Mode::Knowledge)); m_mode->addItem(tr("分类统计概览"), int(Mode::Overview));
  m_mode->addItem(tr("资料关联"), int(Mode::Relations));
  m_mode->addItem(tr("成果追溯"), int(Mode::Lineage));
  m_mode->addItem(tr("实体目录"), int(Mode::Entities));
  m_mode->addItem(tr("下游影响"), int(Mode::Impact));
  m_category = new QComboBox(bar);
  m_category->setObjectName("dataGraphCategory");
  m_category->setToolTip(tr("资料类别"));
  m_category->addItem(tr("全部类别"), QString());
  for (const QString &c : {QStringLiteral("well"), QStringLiteral("seismic"),
                           QStringLiteral("framework"),
                           QStringLiteral("product"), QStringLiteral("misc")})
    m_category->addItem(categoryText(c), c);
  m_stage = new QComboBox(bar);
  m_stage->setObjectName("dataGraphStage");
  m_stage->setToolTip(tr("资料阶段"));
  m_stage->addItem(tr("全部阶段"), QString());
  for (const QString &s :
       {QStringLiteral("RAW"), QStringLiteral("INTERMEDIATE"),
        QStringLiteral("DERIVED"), QStringLiteral("OUTPUT"),
        QStringLiteral("NONE")})
    m_stage->addItem(stageText(s), s);
  createEvidenceFilters(bar);
  m_search = new QLineEdit(bar);
  m_search->setObjectName("dataGraphSearch");
  m_search->setPlaceholderText(tr("搜索实体、文件或井名"));
  m_search->setToolTip(tr("搜索文件、路径或资料名称"));
  m_search->setClearButtonEnabled(true);
  m_search->setMinimumWidth(160);
  m_search->setMaximumWidth(280);
  m_search->addAction(PaleoTheme::graphIcon(QStringLiteral("dataGraphSearch")),
                      QLineEdit::LeadingPosition);
  m_back = iconButton("dataGraphBack", "mActionUndo.svg", tr("返回上一图谱"));
  syncDataGraphBack(m_back, false);
  m_depth = new QSpinBox(bar);
  m_depth->setObjectName(QStringLiteral("dataGraphDepth"));
  m_depth->setRange(1, 6);
  m_depth->setValue(2);
  m_depth->setToolTip(tr("邻域层数"));
  m_depth->setAccessibleName(tr("邻域层数"));
  m_history = iconButton("dataGraphHistory", "mActionHistory.svg",
                         tr("包含历史版本"));
  m_history->setCheckable(true);
  auto *refreshButton =
      iconButton("dataGraphRefresh", "mActionRefresh.svg", tr("刷新图谱"));
  auto *fit = iconButton("dataGraphFit", "mActionZoomFullExtent.svg",
                         tr("适配视图"));
  auto *zoomIn = iconButton("dataGraphZoomIn", "mActionZoomIn.svg", tr("放大"));
  auto *zoomOut =
      iconButton("dataGraphZoomOut", "mActionZoomOut.svg", tr("缩小"));
  m_cancel = iconButton("dataGraphCancel", "mActionCancelEdits.svg",
                        tr("取消计算"));
  m_cancel->setEnabled(false); m_cancel->hide();
  auto *governance =
      iconButton("dataGraphManage", "mActionOptions.svg", tr("资料管理"));
  auto *governanceMenu = new QMenu(governance);
  for (const auto &[title, action] :
       {qMakePair(tr("资料体检"), QStringLiteral("health")),
        qMakePair(tr("回收清单"), QStringLiteral("recycle")),
        qMakePair(tr("导入台账"), QStringLiteral("imports")),
        qMakePair(tr("存储治理"), QStringLiteral("storage"))})
    connect(governanceMenu->addAction(title), &QAction::triggered, this,
            [this, action] { emit managementRequested(action, {}, {}); });
  governance->setMenu(governanceMenu);
  governance->setPopupMode(QToolButton::InstantPopup);
  m_export = iconButton("dataGraphExport", "mActionSaveMapAsImage.svg",
                        tr("导出当前图谱"));
  m_summary = new QLabel(bar);
  m_summary->setObjectName(QStringLiteral("dataGraphSummary"));
  auto *filters = iconButton("dataGraphFilters", "mActionFilter2.svg", tr("筛选与展开设置"));
  configureGraphFilters(filters);
  auto *relationsToggle = iconButton("dataGraphRelationsToggle", "mActionIdentify.svg", tr("显示或收起关系面板"));
  for (QWidget *widget : std::initializer_list<QWidget *>{m_mode, m_search, filters, relationsToggle, m_back, refreshButton,
          fit, zoomIn, zoomOut, m_cancel, governance, m_export}) barLayout->addWidget(widget);
  barLayout->addStretch(1);
  layout->addWidget(bar);
  connect(m_back, &QToolButton::clicked, this, [this] {
    if (m_backHistory.isEmpty())
      return;
    const auto previous = m_backHistory.takeLast();
    m_restoring = true;
    {
      const QSignalBlocker a(m_mode), b(m_category), c(m_stage), d(m_search),
          e(m_depth), f(m_history), g(m_relationFilter);
      m_focus = previous.focus;
      m_selected = {};
      m_mode->setCurrentIndex(m_mode->findData(int(previous.mode)));
      m_category->setCurrentIndex(m_category->findData(previous.category));
      m_stage->setCurrentIndex(m_stage->findData(previous.stage));
      m_search->setText(previous.search);
      m_depth->setValue(previous.depth);
      m_history->setChecked(previous.history);
      m_featureEvidence = previous.featureEvidence;
      m_evidenceTypeFilter->setCurrentIndex(qMax(0, m_evidenceTypeFilter->findData(previous.evidenceType)));
      m_reviewFilter->setCurrentIndex(qMax(0, m_reviewFilter->findData(previous.reviewState)));
      m_relationFilter->setCurrentIndex(qMax(0, m_relationFilter->findData(previous.relation)));
      m_evidencePage->setValue(previous.evidenceOffset / 50 + 1);
    }
    request();
    m_restoring = false;
    syncDataGraphBack(m_back, !m_backHistory.isEmpty());
  });
  connect(m_export, &QToolButton::clicked, this, [this] {
    QString target = PaleoFileDialog::getSaveFileName(this, tr("导出当前图谱与生成证据"),
                                                     QStringLiteral("data-graph.json"), tr("JSON (*.json)"),
                                                     nullptr, QFileDialog::Options(),
                                                     QStringLiteral("datagraph.export"));
    if (target.isEmpty())
      return;
    if (QFileInfo(target).suffix().isEmpty())
      target += QStringLiteral(".json"); // 原 QFileDialog::setDefaultSuffix("json")
    if (!m_workflow) { m_status->setText(tr("资料图谱编排未注入，无法导出")); return; }
    m_workflow->exportGraph(m_graph, target);
  });
  layout->addWidget(createGraphPanels(), 1);
  m_status = new QLabel(this);
  m_status->setWordWrap(true);
  layout->addWidget(m_status);
  if (!m_workflow)
    m_status->setText(tr("资料图谱编排未注入"));
  for (auto *combo : {m_mode, m_category, m_stage})
    connect(combo, &QComboBox::currentIndexChanged, this, [this, combo] { if (combo == m_mode) rememberDataGraphMode(m_mode); request(); });
  connect(m_search, &QLineEdit::textChanged, this, [this] { request(); });
  connect(m_depth, &QSpinBox::valueChanged, this, [this] { request(); });
  connect(m_history, &QToolButton::toggled, this, [this] { request(); });
  connect(refreshButton, &QToolButton::clicked, this, &DataGraphPage::refresh);
  connect(fit, &QToolButton::clicked, this, &DataGraphPage::fitGraphToView);
  connect(zoomIn, &QToolButton::clicked, this, [this] {
    static_cast<DataGraphCanvas *>(m_view)->zoomBy(1.2, QGraphicsView::AnchorViewCenter);
  });
  connect(zoomOut, &QToolButton::clicked, this, [this] {
    static_cast<DataGraphCanvas *>(m_view)->zoomBy(1 / 1.2, QGraphicsView::AnchorViewCenter);
  });
  // 编排取消接线在 setWorkflow（组装根注入）完成。
  connect(m_open, &QPushButton::clicked, this,
          [this] { activateNode(m_selected); });
  connect(m_locate, &QPushButton::clicked, this,
          [this] { selectNode(m_selected, true); });
  connect(m_trace, &QPushButton::clicked, this, [this] {
    if (m_selected.versionId.isEmpty() && m_selected.assetId.isEmpty())
      return;
    m_focus = m_selected.versionId.isEmpty() ? assetKey(m_selected.assetId)
                                             : versionKey(m_selected.versionId);
    {
      const QSignalBlocker block(m_mode);
      m_mode->setCurrentIndex(m_mode->findData(int(Mode::Lineage)));
    }
    request();
  });
  connect(m_folder, &QPushButton::clicked, this, [this] {
    const QString path = selectedPath();
    if (!path.isEmpty())
      QDesktopServices::openUrl(
          QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
  });
  PaleoTheme::applyThemedStyleSheet(this, [this] {
    const auto &tokens = PaleoTheme::tokens();
    m_scene->setBackgroundBrush(PaleoTheme::graphCanvasColor());
    m_view->viewport()->update();
    for (auto *edge : m_edges) {
      auto *path = static_cast<QGraphicsPathItem *>(edge);
      auto pen = path->pen();
      pen.setColor(path->data(4).toBool() ? path->data(5).value<QColor>()
                   : path->data(3).toBool()   ? tokens.focusRing
                   : path->data(0).toBool() ? tokens.warning
                                            : tokens.textMuted);
      path->setPen(pen); updateDataGraphEdgeLabels(path);
    }
    m_details->setHtml(nodeDetailsHtml(m_selected));
    return QString();
  });
}
void DataGraphPage::setWorkflow(DataGraphWorkflow *workflow)
{
  if (m_workflow == workflow)
    return;
  if (m_workflow) {
    m_workflow->disconnect(this);
    disconnect(m_cancel, &QToolButton::clicked, m_workflow, &DataGraphWorkflow::cancel);
  }
  m_workflow = workflow;
  if (!m_workflow) {
    m_status->setText(tr("资料图谱编排未注入"));
    return;
  }
  connect(m_workflow, &DataGraphWorkflow::ready, this, &DataGraphPage::render);
  connect(m_workflow, &DataGraphWorkflow::exportFinished, this,
          [this](const QString &path, const QString &error) {
            m_status->setText(error.isEmpty() ? tr("图谱已导出：%1").arg(path)
                                              : tr("图谱导出：%1").arg(error));
            m_status->setVisible(true);
          });
  connect(m_workflow, &DataGraphWorkflow::statusChanged, this,
          [this](const QString &s, bool busy) {
            const QString msg = !busy && !m_graphMessage.isEmpty()
                                    ? s + QStringLiteral(" · ") + m_graphMessage
                                    : s;
            m_status->setText(msg);
            m_status->setVisible(busy || m_graph.nodes.isEmpty());
            if (!busy && !msg.isEmpty() && m_summary)
              m_summary->setToolTip(msg);
            m_busy = busy;
            m_cancel->setEnabled(busy); m_cancel->setVisible(busy);
            m_view->setEnabled(!busy);
            if (busy) {
              for (auto *b : {m_open, m_locate, m_folder, m_trace, m_impact, m_related,
                              m_map, m_reference, m_wells, m_manage})
                syncActionTip(b, false, QString(), tr("正在计算图谱"));
              updateGraphPanels();
            } else
              selectNode(m_selected, false);
            syncDataGraphExport(m_export, busy, !m_graph.nodes.isEmpty());
          });
  connect(m_cancel, &QToolButton::clicked, m_workflow, &DataGraphWorkflow::cancel);
  m_workflow->setContext(m_doc ? m_doc->catalog() : nullptr,
                         m_doc ? m_doc->taskService() : nullptr);
  m_workflow->setPresentation(m_presentation);
}

void DataGraphPage::createEvidenceFilters(QWidget *bar) {
  m_evidenceTypeFilter = new QComboBox(bar);
  m_evidenceTypeFilter->setObjectName("graphEvidenceType");
  m_evidenceTypeFilter->setToolTip(tr("证据类型"));
  m_evidenceTypeFilter->addItem(tr("全部证据类型"), QString());
  for (const auto &entry : QList<QPair<QString, QString>>{
           {tr("井资料"), "well"}, {tr("地震资料"), "seismic"},
           {tr("单因素"), "single_factor"}, {tr("约束"), "constraint"},
           {tr("规则"), "rule"}, {tr("人工"), "manual"},
           {tr("参考"), "reference"}, {tr("计算"), "computation"}})
    m_evidenceTypeFilter->addItem(entry.first, entry.second);
  m_reviewFilter = new QComboBox(bar);
  m_reviewFilter->setObjectName("graphEvidenceReview");
  m_reviewFilter->setToolTip(tr("解释状态"));
  m_reviewFilter->addItem(tr("全部解释状态"), QString());
  for (const auto &entry : QList<QPair<QString, QString>>{
           {tr("拟议"), "Proposed"}, {tr("待复核"), "NeedsReview"},
           {tr("已确认"), "Confirmed"}, {tr("已驳回"), "Rejected"},
           {tr("争议"), "Disputed"}, {tr("已替代"), "Superseded"}})
    m_reviewFilter->addItem(entry.first, entry.second);
  m_relationFilter = new QComboBox(bar);
  m_relationFilter->setObjectName("graphEvidenceRelation");
  m_relationFilter->setToolTip(tr("筛选当前图斑的证据关系"));
  m_relationFilter->addItem(tr("全部证据关系"), QString());
  for (const auto &entry : QList<QPair<QString, QString>>{
      {tr("支持"), "Supported"}, {tr("反驳"), "Contradicted"}, {tr("约束"), "Constrained"},
      {tr("参考"), "References"}, {tr("形成判断"), "Informs"}, {tr("物化解释"), "Materializes"},
      {tr("参与编图"), "ConsumedIn"}, {tr("审核"), "ReviewedBy"}, {tr("替代"), "Supersedes"}})
    m_relationFilter->addItem(entry.first, entry.second);
  m_evidencePage = new QSpinBox(bar);
  m_evidencePage->setObjectName("graphEvidencePage");
  m_evidencePage->setRange(1, 200);
  m_evidencePage->setToolTip(tr("证据页，每页最多 50 条关联"));
  m_evidencePage->setAccessibleName(tr("证据页"));
  connect(m_evidenceTypeFilter, &QComboBox::currentIndexChanged, this, [this] { m_evidencePage->setValue(1); request(); });
  connect(m_reviewFilter, &QComboBox::currentIndexChanged, this, [this] { m_evidencePage->setValue(1); request(); });
  connect(m_relationFilter, &QComboBox::currentIndexChanged, this, [this] { m_evidencePage->setValue(1); request(); });
  connect(m_evidencePage, &QSpinBox::valueChanged, this, [this] { request(); });
}

void DataGraphPage::setDocService(PreviewDocService *doc) {
  m_doc = doc;
  if (m_workflow)
    m_workflow->setContext(doc ? doc->catalog() : nullptr,
                           doc ? doc->taskService() : nullptr);
  refresh();
}
void DataGraphPage::setPresentation(const Presentation &presentation) {
  m_presentation = presentation;
  if (m_workflow)
    m_workflow->setPresentation(presentation);
  refresh();
}
void DataGraphPage::setSelection(const QString &entity, const QString &asset,
                                 const QString &version) {
  if (m_navigating)
    return;
  const QString key = !version.isEmpty()  ? versionKey(version)
                      : !asset.isEmpty()  ? assetKey(asset)
                      : !entity.isEmpty() ? entityKey(entity)
                                          : QString();
  if (m_focus == key)
    return;
  m_focus = key;
  if (m_mode->currentData().toInt() != int(Mode::Knowledge) &&
      m_mode->currentData().toInt() != int(Mode::Overview)) request();
}
void DataGraphPage::openRelations(const QString &asset, const QString &version,
                                  const QString &entity) {
  openFocused(asset, version, entity, Mode::Relations);
}
void DataGraphPage::openFocused(const QString &asset, const QString &version,
                                const QString &entity, Mode mode) {
  m_selected = {};
  const bool bareReopen = asset.isEmpty() && version.isEmpty() && entity.isEmpty();
  m_focus = !version.isEmpty()  ? versionKey(version)
            : !asset.isEmpty()  ? assetKey(asset)
            : !entity.isEmpty() ? entityKey(entity)
                                : m_focus;
  Mode effectiveMode = mode;
  if (bareReopen) {
    QSettings s;
    const int saved = s.value(QStringLiteral("datagraph/lastMode"), int(Mode::Knowledge)).toInt();
    effectiveMode = (saved >= int(Mode::Knowledge) && saved <= int(Mode::Impact))
                        ? Mode(saved)
                        : Mode::Knowledge;
    if (m_focus.isEmpty() && (effectiveMode == Mode::Relations || effectiveMode == Mode::Lineage || effectiveMode == Mode::Impact))
      effectiveMode = Mode::Knowledge;
  }
  QSignalBlocker a(m_category), b(m_stage), c(m_search), d(m_mode);
  m_category->setCurrentIndex(0);
  m_stage->setCurrentIndex(0);
  m_search->clear();
  const int targetIdx = m_mode->findData(int(effectiveMode));
  m_mode->setCurrentIndex(targetIdx >= 0 ? targetIdx : 0);
  // 一次入口只发一次查询：返回栈只记录用户真正到过的图谱状态。
  request();
}
void DataGraphPage::refresh() {
  const QString path =
      m_doc && m_doc->catalog() ? m_doc->catalog()->catalogPath() : QString();
  if (m_projectPath != path) {
    m_projectPath = path;
    m_focus.clear();
    m_backHistory.clear();
    m_hasQuery = false;
    m_featureEvidence.clear();
    syncDataGraphBack(m_back, false);
    render({});
  }
  if (m_workflow)
    m_workflow->setContext(m_doc ? m_doc->catalog() : nullptr,
                           m_doc ? m_doc->taskService() : nullptr);
  request();
}
void DataGraphPage::request() {
  const bool evidence = !m_featureEvidence.isEmpty();
  for (auto *widget : std::initializer_list<QWidget *>{m_evidenceTypeFilter, m_reviewFilter, m_relationFilter, m_evidencePage})
    widget->setVisible(evidence);
  m_history->setEnabled(m_mode->currentData().toInt() == int(Mode::Relations));
  const bool network = m_mode->currentData().toInt() == int(Mode::Knowledge);
  m_history->setVisible(!network); m_depth->setVisible(!network);
  m_stage->setEnabled(m_mode->currentData().toInt() != int(Mode::Entities));
  m_history->setToolTip(tr("资料关联视图可展开历史版本；成果追溯按实际版本血缘"
                           "显示，工区概览按当前版本统计。"));
  if (!isVisible())
    return;
  Query q;
  q.mode = Mode(m_mode->currentData().toInt());
  q.focus = m_focus;
  q.category = m_category->currentData().toString();
  q.stage =
      q.mode == Mode::Entities ? QString() : m_stage->currentData().toString();
  q.search = m_search->text().trimmed();
  q.depth = m_depth->value();
  q.history = m_history->isChecked();
  q.featureEvidence = m_featureEvidence;
  q.horizon = m_featureEvidence.value("horizon").toString();
  q.evidenceType = m_evidenceTypeFilter->currentData().toString();
  q.reviewState = m_reviewFilter->currentData().toString();
  q.relation = m_relationFilter->currentData().toString();
  q.evidenceOffset = (m_evidencePage->value() - 1) * 50;
  if (m_hasQuery && !m_restoring &&
      (q.focus != m_queryState.focus || q.mode != m_queryState.mode ||
       q.category != m_queryState.category || q.stage != m_queryState.stage)) {
    m_backHistory.append(m_queryState);
    if (m_backHistory.size() > 30)
      m_backHistory.removeFirst();
  }
  m_queryState = q;
  m_hasQuery = true;
  syncDataGraphBack(m_back, !m_backHistory.isEmpty());
  if (!m_workflow) { m_status->setText(tr("资料图谱编排未注入，无法查询")); return; }
  m_workflow->request(q);
}
void DataGraphPage::showEvent(QShowEvent *event) {
  QWidget::showEvent(event);
  refresh();
}
void DataGraphPage::hideEvent(QHideEvent *event) {
  if (m_workflow) m_workflow->cancel();
  QWidget::hideEvent(event);
}
void DataGraphPage::fitGraphToView() {
  if (!m_graph.nodes.isEmpty()) {
    m_view->fitInView(m_scene->itemsBoundingRect().adjusted(-80, -80, 80, 80), Qt::KeepAspectRatio);
    const auto scale = m_view->transform().m11();
    if (scale > 1.3) m_view->scale(1.3 / scale, 1.3 / scale);
    static_cast<DataGraphCanvas *>(m_view)->includeFitScale(m_view->transform().m11());
    rebuildGraphEdges();
  }
}
void DataGraphPage::render(const Graph &graph) {
  const bool newScope = m_graph.nodes.isEmpty() || m_graph.query.mode != graph.query.mode ||
      m_graph.query.focus != graph.query.focus || m_graph.query.search != graph.query.search ||
      m_graph.query.category != graph.query.category || m_graph.query.stage != graph.query.stage;
  m_graph = graph;
  if (newScope) QTimer::singleShot(0, this, [this, query = graph.query] {
    if (m_graph.query == query) fitGraphToView();
  });
  m_graphMessage = graph.message;
  QSet<QString> keep;
  for (const Node &n : graph.nodes)
    keep.insert(n.id);
  for (auto it = m_items.begin(); it != m_items.end();) {
    if (!keep.contains(it.key())) {
      delete it.value();
      it = m_items.erase(it);
    } else
      ++it;
  }
  for (const Node &n : graph.nodes) {
    auto *item = static_cast<DataGraphNodeItem *>(m_items.value(n.id));
    if (!item) {
      item = new DataGraphNodeItem(n, graph.query.mode == Mode::Knowledge);
      item->selected = [this](const Node &node, bool navigate) {
        selectNode(node, navigate);
      };
      item->activated = [this](const Node &node) { activateNode(node); };
      m_scene->addItem(item);
      m_items.insert(n.id, item);
    } else {
      item->setCompact(graph.query.mode == Mode::Knowledge);
      item->updateNode(n);
    }
  }
  rebuildGraphEdges();
  m_scene->setSceneRect(
      m_scene->itemsBoundingRect().adjusted(-16, -16, 16, 16));
  bool found = false;
  for (const Node &n : graph.nodes)
    if (n.id == m_selected.id) {
      m_selected = n;
      found = true;
      break;
    }
  if (!found) {
    m_selected = {};
    for (const auto &n : graph.nodes)
      if (n.id == m_focus) {
        m_selected = n;
        break;
      }
  }
  selectNode(m_selected, false);
  m_summary->setText(
      tr("%1 实体 · %2 资料 · %3 版本 · %4 节点 / %5 关系 · 待关联 %6 · "
         "缺失 %7%8%9%10")
          .arg(graph.totalEntities)
          .arg(graph.totalAssets)
          .arg(graph.totalVersions)
          .arg(graph.nodes.size())
          .arg(graph.edges.size())
          .arg(graph.unresolved)
          .arg(graph.missingParents)
          .arg(graph.hidden
                   ? tr(" · 还有 %1 项未展开，请缩小筛选范围").arg(graph.hidden)
                   : QString())
          .arg(graph.hiddenEdges
                   ? tr(" · 还有 %1 条关系未绘制").arg(graph.hiddenEdges)
                   : QString())
          .arg(graph.cycles ? tr(" · %1 组血缘环需核查").arg(graph.cycles)
                            : QString()));
  m_summary->setToolTip(m_summary->text());
  m_summary->setText(tr("实体 %1　文件 %2　关系 %3").arg(graph.totalEntities).arg(graph.totalAssets).arg(graph.edges.size()));
  syncDataGraphExport(m_export, m_busy, !graph.nodes.isEmpty());
  updateGraphPanels();
  if (!graph.message.isEmpty()) {
    m_status->setText(graph.message);
    m_summary->setToolTip(m_summary->toolTip() + QStringLiteral("\n") + graph.message);
  }
  m_status->setVisible(m_busy || graph.nodes.isEmpty());
}
void DataGraphPage::rebuildGraphEdges() {
  for (auto *e : m_edges)
    delete e;
  m_edges.clear();
  QHash<QPair<QString, QString>, int> totals, lanes;
  for (const auto &edge : m_graph.edges) ++totals[qMakePair(edge.source, edge.target)];
  for (const Edge &e : m_graph.edges) {
    if (!m_items.contains(e.source) || !m_items.contains(e.target))
      continue;
    const auto pair = qMakePair(e.source, e.target);
    const double bend = (lanes[pair]++ - (totals[pair] - 1) / 2.0) * PaleoTheme::tokens().spacingLg * 2;
    auto *item = addDataGraphEdge(m_scene, m_items[e.source], m_items[e.target], e, bend);
    item->setToolTip(tr("%1\n依据：%2").arg(e.label, e.provenance).toHtmlEscaped());
    item->setData(0, e.unresolved);
    item->setData(1, e.source);
    item->setData(2, e.target);
    item->setZValue(0);
    m_edges.append(item);
  }
  updateGraphHighlights();
}
QString DataGraphPage::selectedPath() const {
  if (!m_doc || !m_doc->catalog() || m_selected.assetId.isEmpty() ||
      m_presentation.removedIds.contains(m_selected.assetId))
    return {};
  const auto v = m_selected.versionId.isEmpty()
                     ? m_doc->catalog()->currentVersion(m_selected.assetId)
                     : m_doc->catalog()->versionById(m_selected.versionId);
  return v.id.isEmpty() ? QString() : m_doc->absolutePathForVersion(v);
}
void DataGraphPage::updateGraphHighlights() {
  const auto &node = m_selected;
  for (auto it = m_items.cbegin(); it != m_items.cend(); ++it)
    it.value()->setSelected(it.key() == node.id);
  QSet<QString> neighborhood{node.id};
  for (const auto &edge : m_graph.edges)
    if (edge.source == node.id || edge.target == node.id) { neighborhood.insert(edge.source); neighborhood.insert(edge.target); }
  const bool spotlight = m_graph.query.mode == Mode::Knowledge && !node.id.isEmpty();
  for (auto it = m_items.cbegin(); it != m_items.cend(); ++it)
    it.value()->setOpacity(!spotlight || neighborhood.contains(it.key()) ? 1.0 : .2);
  for (auto *edge : m_edges) {
    auto *path = static_cast<QGraphicsPathItem *>(edge);
    const bool related =
        !node.id.isEmpty() && (path->data(1).toString() == node.id ||
                               path->data(2).toString() == node.id);
    auto pen = path->pen();
    pen.setWidth(related ? 2 : 1);
    pen.setColor(path->data(4).toBool() ? path->data(5).value<QColor>()
                 : related                  ? PaleoTheme::tokens().focusRing
                 : path->data(0).toBool() ? PaleoTheme::tokens().warning
                                          : PaleoTheme::tokens().textMuted);
    path->setData(3, related);
    path->setPen(pen);
    path->setOpacity(spotlight && !related ? .1 : spotlight ? 1.0 : .55);
    for (auto *label : path->childItems())
      label->setVisible(m_graph.query.mode != Mode::Knowledge || related || (node.id.isEmpty() && m_graph.edges.size() <= 20));
  }
}
void DataGraphPage::selectNode(const Node &node, bool navigate) {
  m_selected = node;
  m_relations->clear();
  QHash<QString, QString> titles;
  for (const auto &n : m_graph.nodes)
    titles.insert(n.id, n.title);
  for (const auto &e : m_graph.edges)
    if (e.source == node.id || e.target == node.id) {
      const auto other = e.source == node.id ? e.target : e.source;
      auto *row = new QTreeWidgetItem(
          m_relations, {e.source == node.id ? tr("流出 →") : tr("流入 ←"),
                        e.label.isEmpty() ? tr("分组成员") : e.label,
                        titles.value(other, other)});
      row->setData(0, Qt::UserRole, other);
      row->setToolTip(1, e.provenance);
      row->setToolTip(2, other);
    }
  updateGraphHighlights();
  m_details->setHtml(nodeDetailsHtml(node));
  const bool real = !m_busy && node.kind != Kind::Missing &&
                    node.kind != Kind::Group &&
                    !m_presentation.removedIds.contains(node.assetId) &&
                    !m_presentation.removedIds.contains(node.entityId);
  const QString busyReason = tr("正在计算图谱");
  syncActionTip(m_open, real && !node.assetId.isEmpty(),
                tr("预览当前选择的文件或版本"),
                m_busy ? busyReason : tr("请选择可预览的文件或版本"));
  syncActionTip(m_locate, real && (!node.assetId.isEmpty() || !node.entityId.isEmpty()),
                tr("在数据管理中定位当前选择"),
                m_busy ? busyReason : tr("请选择一份资料或一个实体"));
  syncActionTip(m_folder, real && !selectedPath().isEmpty(),
                tr("打开文件所在目录"),
                m_busy ? busyReason : tr("当前选择没有可打开的文件路径"));
  syncActionTip(m_trace, real && !node.assetId.isEmpty(),
                tr("追溯这个成果的来源"), m_busy ? busyReason : tr("请选择一份资料"));
  syncActionTip(m_impact,
                real && (!node.versionId.isEmpty() ||
                         !node.evidence.value("source_version").toString().isEmpty()),
                tr("查询已登记的直接依赖和派生下游；空间影响未确定的成果显示为待复核风险"),
                m_busy ? busyReason : tr("请选择具有已保存来源版本的节点"));
  syncActionTip(m_related, real && !node.id.isEmpty(), tr("展开这个节点的关联"),
                m_busy ? busyReason : tr("请先选择一个节点"));
  const auto version =
      m_doc && m_doc->catalog() && real
          ? (node.versionId.isEmpty()
                 ? m_doc->catalog()->currentVersion(node.assetId)
                 : m_doc->catalog()->versionById(node.versionId))
          : CatalogVersion();
  const bool product = version.extra.value("mapping_product").toBool() &&
                       (version.extra.value("layer_type") == "vector" ||
                        version.extra.value("layer_type") == "raster");
  const QString mapUse = tr("打开当前选择的真实保存版本");
  const QString mapIdle = m_busy ? busyReason : tr("请选择已登记的相应图件版本");
  syncActionTip(m_map, product || (real && !node.featureUid.isEmpty()), mapUse, mapIdle);
  syncActionTip(m_reference, product, mapUse, mapIdle);
  syncActionTip(m_wells,
                product && (version.extra.value("kind") == "wells_prediction" ||
                            version.extra.value("result_kind") == "formation_prediction"),
                mapUse, mapIdle);
  syncActionTip(m_manage, real && !node.assetId.isEmpty(), tr("打开文件或版本操作"),
                m_busy ? busyReason : tr("请选择一份资料"));
  updateGraphPanels();
  if (!navigate || !real)
    return;
  if (!node.featureUid.isEmpty()) {
    emit evidenceTargetRequested(nodeTarget(node));
    return;
  }
  if (node.kind == Kind::Version && !node.versionId.isEmpty())
    emit evidenceTargetRequested(nodeTarget(node));
  QScopedValueRollback<bool> guard(m_navigating, true);
  if (!node.versionId.isEmpty())
    emit versionFocusRequested(node.assetId, node.versionId);
  else if (!node.assetId.isEmpty())
    emit assetFocusRequested(node.assetId);
  else if (!node.entityId.isEmpty()) {
    emit entityFocusRequested(node.entityId);
    if (node.entityType == QLatin1String("well"))
      emit wellSelected(node.entityId);
  }
}
void DataGraphPage::activateNode(const Node &node) {
  if (m_busy || node.id.isEmpty() || node.kind == Kind::Missing ||
      m_presentation.removedIds.contains(node.assetId) ||
      m_presentation.removedIds.contains(node.entityId))
    return;
  if (node.id == QLatin1String("group:entities")) {
    {
      const QSignalBlocker block(m_mode);
      m_mode->setCurrentIndex(m_mode->findData(int(Mode::Entities)));
    }
    request();
    return;
  }
  if (node.kind == Kind::Entity) {
    selectNode(node, true);
    m_focus = node.id;
    {
      const QSignalBlocker block(m_mode);
      m_mode->setCurrentIndex(m_mode->findData(int(Mode::Relations)));
    }
    request();
    return;
  }
  if (node.kind == Kind::Group) {
    QSignalBlocker a(m_category), b(m_stage), c(m_mode);
    m_mode->setCurrentIndex(m_mode->findData(int(Mode::Overview)));
    m_category->setCurrentIndex(m_category->findData(node.categories.value(0)));
    m_stage->setCurrentIndex(
        node.stage.isEmpty() ? 0 : m_stage->findData(node.stage));
    request();
    return;
  }
  selectNode(node, true);
  if (node.kind == Kind::Evidence) {
    const auto source = node.evidence.value("source_version", node.evidence.value("version_id")).toString();
    if (!source.isEmpty()) emit versionActivated(source);
    return;
  }
  if (!node.versionId.isEmpty())
    emit versionActivated(node.versionId);
  else if (!node.assetId.isEmpty())
    emit assetActivated(node.assetId);
}

void DataGraphPage::openLineage(const QString &assetId,
                                const QString &versionId) {
  // 旧实现先按「资料关联」发一次查询再切「成果追溯」：中间态被压进返回栈，
  // 「返回上一图谱」落到一个用户从未请求过的关联视图。改为一次直达。
  openFocused(assetId, versionId, QString(), Mode::Lineage);
}
QVariantMap DataGraphPage::nodeTarget(const Node &node) const {
  auto out = node.evidence;
  out.insert("version_id", node.versionId); out.insert("asset_id", node.assetId);
  out.insert("layer_id", node.layerId); out.insert("feature_uid", node.featureUid);
  out.insert("evidence_id", node.evidenceId); out.insert("assertion_id", node.assertionId);
  out.insert("interpretation_id", node.interpretationId); out.insert("horizon", node.horizon);
  if (m_featureEvidence.contains("project_id")) out.insert("project_id", m_featureEvidence.value("project_id"));
  if (m_featureEvidence.contains("project_session")) out.insert("project_session", m_featureEvidence.value("project_session"));
  return out;
}
void DataGraphPage::setFeatureEvidence(const QVariantMap &snapshot, bool open) {
  if (m_featureEvidence == snapshot && !open) return;
  m_featureEvidence = snapshot;
  if (open) {
    const QSignalBlocker mode(m_mode), depth(m_depth), page(m_evidencePage);
    m_focus = versionKey(snapshot.value("version_id").toString());
    m_mode->setCurrentIndex(m_mode->findData(int(Mode::Relations))); m_depth->setValue(4); m_evidencePage->setValue(1);
  }
  request();
}
