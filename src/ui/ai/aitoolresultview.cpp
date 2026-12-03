// 层：视图
#include "aitoolresultview.h"
#include "../notifications/paleonotify.h"
#include "../windowsizing_internal.h"

#include "../paleotheme.h"
#include "../pages/derivationgraph.h"
#include "../../services/derivationgraph.h"
#include "../../services/toolresultprotocol.h"

#include <QAbstractItemView>
#include <QClipboard>
#include <QCoreApplication>
#include <QEvent>
#include <QFrame>
#include <QGuiApplication>
#include <QHash>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QLabel>
#include <QPushButton>
#include <QSet>
#include <QTableWidgetItem>
#include <QTextBrowser>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QSizePolicy>
#include <algorithm>

// ui/ai — AI 工具结果结构化视图实现（方向 93）。
//
// 纪律：色/字体/spacing 一律 PaleoTheme::tokens()（本文件不写色值字面量，
// check_ui_invariants 门禁）；全部用户可见文案走 tr()（check_i18n 门禁）；
// 组件零写路径——表格只读、血缘图只读，导航/复制是外发意图。

namespace {
QString kindLabel(const QString &type) {
  if (type == QLatin1String("well"))
    return QObject::tr("井");
  if (type == QLatin1String("planned"))
    return QObject::tr("计划井");
  return type; // 目录类型 token 原样（不编造中文映射）
}

paleo::derivation::Kind kindFromKey(const QString &key) {
  if (key == QLatin1String("raw"))
    return paleo::derivation::Kind::Raw;
  if (key == QLatin1String("derived"))
    return paleo::derivation::Kind::Derived;
  return paleo::derivation::Kind::External;
}

QString cellText(const QJsonObject &entry, const char *key) {
  const QJsonValue value = entry.value(QLatin1String(key));
  if (value.isDouble())
    return QString::number(value.toDouble());
  return value.toString();
}
QString pageNote(const QJsonObject &payload) {
  const auto shown = payload.value(QStringLiteral("returnedCount"));
  const auto total = payload.value(QStringLiteral("totalCount"));
  const auto unknown = QCoreApplication::translate("AiToolResultView", "未知");
  QString note = QCoreApplication::translate("AiToolResultView", "本页 %1 条 · 总数 %2")
      .arg(shown.isDouble() ? QString::number(shown.toInteger()) : unknown)
      .arg(total.isDouble() ? QString::number(total.toInteger()) : unknown);
  note += payload.value(QStringLiteral("hasMore")).toBool()
      ? QCoreApplication::translate("AiToolResultView", " · 尚有后续结果")
      : QCoreApplication::translate("AiToolResultView", " · 请求范围已读完");
  return note;
}
} // namespace

AiToolResultViewKind aiToolResultViewKind(const QString &tool, bool ok,
                                          const QJsonObject &payload) {
  if (!ok)
    return AiToolResultViewKind::Fallback; // 失败态：错误原文 + JSON 折叠
  if (tool == QLatin1String("paleo.asset_lineage")) {
    const QJsonArray nodes = payload.value(QStringLiteral("nodes")).toArray();
    if (nodes.isEmpty() || nodes.size() > kAiLineageMiniNodeCap)
      return AiToolResultViewKind::Fallback; // 空闭包/超限：快照图不可读
    return AiToolResultViewKind::LineageGraph;
  }
  if (tool == QLatin1String("paleo.query_project")) {
    const QString topic = payload.value(QStringLiteral("topic")).toString();
    if (topic == QLatin1String("wells") || topic == QLatin1String("horizons") ||
        topic == QLatin1String("assets"))
      return AiToolResultViewKind::Table;
    if (topic == QLatin1String("summary") ||
        topic == QLatin1String("well_details"))
      return AiToolResultViewKind::KeyValue;
  }
  return AiToolResultViewKind::Fallback; // 未知工具/topic：现状折叠
}

AiToolResultView::AiToolResultView(const QString &tool, bool ok,
                                   const QString &resultJson, QWidget *parent)
  : AiToolResultView(paleo::chat::projectToolResult(tool, resultJson, true, ok),
                     parent) {}

AiToolResultView::AiToolResultView(const paleo::chat::ToolResultFacts &facts,
                                   QWidget *parent)
  : QWidget(parent) {
  m_operationId = facts.operationId;
  if (facts.operationFacts) {
    // W4：operation 三轴状态卡（查询 ok 与业务完成分开陈述）。
    m_kind = AiToolResultViewKind::Operation;
    buildOperation(facts);
    return;
  }
  // W3：不可解析/无数据/非对象根 → 明确降级，绝不伪装成「成功的空结果」。
  if (facts.source == paleo::chat::ToolResultFacts::Source::Unparseable ||
      !facts.hasData || !facts.dataIsObject) {
    m_kind = AiToolResultViewKind::Fallback;
    buildDegraded(facts);
    return;
  }
  const QJsonObject payload = facts.data.toObject();
  const bool ok = facts.outcome != paleo::chat::ToolResultFacts::Outcome::Failed;
  m_kind = aiToolResultViewKind(facts.tool, ok, payload);
  switch (m_kind) {
  case AiToolResultViewKind::Table:
    buildTable(payload, payload.value(QStringLiteral("topic")).toString());
    break;
  case AiToolResultViewKind::KeyValue:
    if (payload.value(QStringLiteral("topic")).toString() ==
        QLatin1String("well_details"))
      buildKeyValueWithLinks(payload);
    else
      buildKeyValue(payload);
    break;
  case AiToolResultViewKind::LineageGraph:
    buildLineageGraph(payload);
    break;
  case AiToolResultViewKind::Operation:
    break; // 上面已处理（保持 switch 完整）
  case AiToolResultViewKind::Fallback:
    buildFallback(payload);
    break;
  }
}

QTableWidget *AiToolResultView::makeCompactTable(int columns,
                                                 const QStringList &headers) {
  auto *table = new QTableWidget(this);
  table->setColumnCount(columns);
  table->setHorizontalHeaderLabels(headers);
  table->setEditTriggers(QAbstractItemView::NoEditTriggers); // 只读红线
  table->setSelectionBehavior(QAbstractItemView::SelectRows);
  table->setSelectionMode(QAbstractItemView::SingleSelection);
  table->setAlternatingRowColors(true);
  table->setWordWrap(false);
  table->verticalHeader()->hide();
  table->verticalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
  table->horizontalHeader()->setStretchLastSection(true);
  table->horizontalHeader()->setSectionResizeMode(
    0, QHeaderView::ResizeToContents);
  table->setFont(PaleoTheme::bodyFont(PaleoTheme::kLabelPt));
  table->setSizeAdjustPolicy(QAbstractItemView::AdjustToContents);
  // dock 卡内可读性（DESIGN.md「紧凑表格」）：高度封顶 ≈ 六行 + 表头，
  // 更长走内部滚动，不把卡片区顶穿。
  // #881：上限按实际行高推导（表头 + 六行），不再硬 192px。
  table->setMaximumHeight(table->horizontalHeader()->sizeHint().height() +
                          6 * table->fontMetrics().lineSpacing() * 3 / 2 +
                          2 * table->frameWidth());
  return table;
}

void AiToolResultView::buildTable(const QJsonObject &payload,
                                  const QString &topic) {
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(PaleoTheme::tokens().spacingXs);

  // 列/行导航语义按 topic 定：wells 行是井实体（entityNavigate），
  // horizons/assets 行是资产（assetNavigate）——id 如实取自出参字段。
  const bool wellRows = topic == QLatin1String("wells");
  QStringList headers;
  if (wellRows)
    headers << tr("井名") << tr("类型") << (payload.contains(QStringLiteral("hasMore")) ? tr("井深") : tr("井深(m)"));
  else if (topic == QLatin1String("horizons"))
    headers << tr("层位") << tr("版本") << tr("阶段");
  else
    headers << tr("名称") << tr("类型") << tr("版本") << tr("阶段");
  QTableWidget *table = makeCompactTable(headers.size(), headers);
  table->setObjectName(QStringLiteral("aiResultTable"));

  const QJsonArray rows = payload.value(wellRows ? QStringLiteral("wells")
                                                 : topic == QLatin1String("horizons")
                                                     ? QStringLiteral("horizons")
                                                     : QStringLiteral("assets"))
                            .toArray();
  table->setRowCount(int(rows.size()));
  for (int i = 0; i < rows.size(); ++i) {
    const QJsonObject entry = rows.at(i).toObject();
    const QString id = entry.value(wellRows ? QStringLiteral("id")
                                            : topic == QLatin1String("horizons")
                                                ? QStringLiteral("asset_id")
                                                : QStringLiteral("id"))
                         .toString();
    QStringList cells;
    if (wellRows) {
      cells << cellText(entry, "name") << kindLabel(cellText(entry, "type"))
            << cellText(entry, "td");
    } else if (topic == QLatin1String("horizons")) {
      // 版本列 = 版本号（insertVersionCitation 只产 version_number/stage）。
      cells << cellText(entry, "name") << cellText(entry, "version_number")
            << cellText(entry, "stage");
    } else {
      cells << cellText(entry, "name") << cellText(entry, "type")
            << cellText(entry, "version_number") << cellText(entry, "stage");
    }
    for (int c = 0; c < cells.size(); ++c) {
      auto *item = new QTableWidgetItem(cells.at(c));
      item->setData(Qt::UserRole, id); // 行导航锚（空 = 出参无引用，不跳）
      item->setToolTip(cells.at(c).toHtmlEscaped());
      table->setItem(i, c, item);
    }
  }
  layout->addWidget(table, 1);

  auto *footnote = new QLabel(this);
  footnote->setFont(PaleoTheme::bodyFont(PaleoTheme::kLabelPt));
  footnote->setWordWrap(true);
  footnote->setTextFormat(Qt::PlainText);
  PaleoTheme::applyThemedStyleSheet(
    footnote, [] { return PaleoTheme::mutedCaptionStyleSheet(); });
  QStringList notes;
  const QString truncated =
    payload.value(QStringLiteral("truncated")).toString();
  if (payload.contains(QStringLiteral("hasMore"))) {
    footnote->setObjectName(QStringLiteral("aiResultPageNote"));
    notes << pageNote(payload);
  } else if (!truncated.isEmpty())
    notes << truncated;
  if (!payload.contains(QStringLiteral("hasMore")))
    notes << tr("共 %1 条").arg(payload.value(QStringLiteral("count")).toInt());
  footnote->setText(notes.join(QStringLiteral(" · ")));
  layout->addWidget(footnote);

  auto *actions = new QHBoxLayout;
  actions->setSpacing(PaleoTheme::tokens().spacingXs);
  actions->addStretch(1);
  auto *copy = new QPushButton(tr("复制表格"), this);
  copy->setObjectName(QStringLiteral("aiResultCopyTable"));
  actions->addWidget(copy);
  layout->addLayout(actions);

  // 复制 = TSV（表头 + 行）：粘贴进表格软件即用；井深等数值保持原文。
  connect(copy, &QPushButton::clicked, this, [this, table, headers] {
    QStringList lines;
    lines << headers.join(QLatin1Char('\t'));
    for (int r = 0; r < table->rowCount(); ++r) {
      QStringList cells;
      for (int c = 0; c < table->columnCount(); ++c)
        cells << (table->item(r, c) ? table->item(r, c)->text() : QString());
      lines << cells.join(QLatin1Char('\t'));
    }
    if (QClipboard *clipboard = QGuiApplication::clipboard()) {
      clipboard->setText(lines.join(QLatin1Char('\n')));
      PaleoNotify::copied(this, tr("表格"));
    }
  });
  // 行点击 = 导航意图（不是数据修改）：空 id 不发（出参没有引用就诚实无跳转）。
  connect(table, &QTableWidget::cellClicked, this,
          [this, table, wellRows](int row, int) {
            const QTableWidgetItem *item = table->item(row, 0);
            if (!item)
              return;
            const QString id = item->data(Qt::UserRole).toString();
            if (id.isEmpty())
              return;
            if (wellRows)
              emit entityNavigateRequested(id);
            else
              emit assetNavigateRequested(id);
          });
}

void AiToolResultView::buildKeyValue(const QJsonObject &payload) {
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(PaleoTheme::tokens().spacingXs);
  // 计数键值对：两列只读表（无表头）——实体/资产计数 + catalog 修订号。
  QTableWidget *table = makeCompactTable(2, {QString(), QString()});
  table->setObjectName(QStringLiteral("aiResultKeyValue"));
  table->horizontalHeader()->hide();
  auto addRow = [table](const QString &key, const QString &value) {
    const int r = table->rowCount();
    table->insertRow(r);
    auto *k = new QTableWidgetItem(key);
    PaleoTheme::setItemTextColor(k, PaleoTheme::ItemTextColor::Muted);
    table->setItem(r, 0, k);
    table->setItem(r, 1, new QTableWidgetItem(value));
  };
  const QJsonObject entities =
    payload.value(QStringLiteral("entities")).toObject();
  for (auto it = entities.begin(); it != entities.end(); ++it)
    addRow(tr("实体 · %1").arg(it.key()), QString::number(it.value().toInt()));
  const QJsonObject assetsByType =
    payload.value(QStringLiteral("assets_by_type")).toObject();
  for (auto it = assetsByType.begin(); it != assetsByType.end(); ++it)
    addRow(tr("资产 · %1").arg(it.key()), QString::number(it.value().toInt()));
  addRow(tr("catalog 修订"), QString::number(
                               payload.value(QStringLiteral("revision")).toInt()));
  layout->addWidget(table);
}

void AiToolResultView::buildKeyValueWithLinks(const QJsonObject &payload) {
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(PaleoTheme::tokens().spacingXs);
  // 井头键值对（两列只读表，无表头）+ 关联资产表（行点击 → 资产定位）。
  QTableWidget *head = makeCompactTable(2, {QString(), QString()});
  head->setObjectName(QStringLiteral("aiResultKeyValue"));
  head->horizontalHeader()->hide();
  auto addRow = [head](const QString &key, const QString &value) {
    const int r = head->rowCount();
    head->insertRow(r);
    auto *k = new QTableWidgetItem(key);
    PaleoTheme::setItemTextColor(k, PaleoTheme::ItemTextColor::Muted);
    head->setItem(r, 0, k);
    head->setItem(r, 1, new QTableWidgetItem(value));
  };
  const QJsonArray links = payload.value(QStringLiteral("links")).toArray();
  if (payload.value(QStringLiteral("resolution")).toString() == QLatin1String("searching"))
    addRow(tr("状态"), tr("正在查找井名，尚有候选页"));
  else {
    addRow(tr("井名"), payload.value(QStringLiteral("well")).toString());
    addRow(tr("井 ID"), payload.value(QStringLiteral("well_id")).toString());
    const auto boreStatus = payload.value(QStringLiteral("wellbore_status")).toString();
    if (boreStatus == QLatin1String("unconfirmed")) addRow(tr("井筒"), tr("所属井尚待确认"));
    else if (!boreStatus.isEmpty() && boreStatus != QLatin1String("available")) addRow(tr("井筒"), tr("井筒资料暂不可读取"));
    for (const auto &value : payload.value(QStringLiteral("wellbores")).toArray()) {
      const auto bore = value.toObject();
      const auto label = bore.value(QStringLiteral("main")).toBool() ? tr("主井筒") : tr("已登记分支井筒");
      addRow(label, tr("%1（%2）").arg(bore.value(QStringLiteral("name")).toString(), bore.value(QStringLiteral("key")).toString()));
    }
  }
  addRow(payload.contains(QStringLiteral("hasMore")) ? tr("本页关联资产") : tr("关联资产"), QString::number(links.size()));
  const QString truncated =
    payload.value(QStringLiteral("truncated")).toString();
  if (payload.contains(QStringLiteral("hasMore")))
    addRow(tr("分页"), pageNote(payload));
  else if (!truncated.isEmpty())
    addRow(tr("截断"), truncated);
  layout->addWidget(head);

  QStringList headings{tr("角色"), tr("资产"), tr("主用"), tr("版本"), tr("阶段")};
  bool hasAssignments = false;
  for (const auto &link : links) hasAssignments |= link.toObject().contains("wellbore_assignment");
  if (hasAssignments) headings << tr("来源所属井筒");
  QTableWidget *table = makeCompactTable(int(headings.size()), headings);
  table->setObjectName(QStringLiteral("aiResultTable"));
  table->setRowCount(int(links.size()));
  for (int i = 0; i < links.size(); ++i) {
    const QJsonObject entry = links.at(i).toObject();
    QStringList cells = {
      cellText(entry, "role"), cellText(entry, "asset"),
      entry.value(QStringLiteral("primary")).toBool() ? tr("是") : QString(),
      cellText(entry, "version_number"), cellText(entry, "stage")};
    if (entry.contains("wellbore_assignment")) {
      const auto assignment = entry.value("wellbore_assignment").toObject();
      const auto status = assignment.value("status").toString();
      if (status == QLatin1String("confirmed")) cells << assignment.value("key").toString();
      else if (status == QLatin1String("unconfirmed")) cells << tr("待确认");
      else if (status == QLatin1String("conflict")) cells << tr("归属冲突");
      else cells << tr("来源待核验");
    }
    for (int c = 0; c < cells.size(); ++c) {
      auto *item = new QTableWidgetItem(cells.at(c));
      item->setData(Qt::UserRole, cellText(entry, "asset_id"));
      item->setToolTip(cells.at(c).toHtmlEscaped());
      table->setItem(i, c, item);
    }
  }
  layout->addWidget(table, 1);
  connect(table, &QTableWidget::cellClicked, this,
          [this, table](int row, int) {
            const QTableWidgetItem *item = table->item(row, 0);
            if (!item)
              return;
            const QString id = item->data(Qt::UserRole).toString();
            if (!id.isEmpty())
              emit assetNavigateRequested(id);
          });
}

void AiToolResultView::buildLineageGraph(const QJsonObject &payload) {
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(PaleoTheme::tokens().spacingXs);

  paleo::derivation::Graph graph;
  graph.available = payload.value(QStringLiteral("available")).toBool(true);
  const QJsonArray nodeArray = payload.value(QStringLiteral("nodes")).toArray();
  QHash<QString, QString> assetByVersion; // 节点点击导航用
  int missingMetadata = 0;
  for (const QJsonValue &value : nodeArray) {
    const QJsonObject entry = value.toObject();
    if (entry.contains(QStringLiteral("available")) && !entry.value(QStringLiteral("available")).toBool()) ++missingMetadata;
    paleo::derivation::Node node;
    node.versionId = cellText(entry, "version_id");
    node.assetId = cellText(entry, "asset_id");
    node.versionName = cellText(entry, "version_name");
    node.assetName = cellText(entry, "asset");
    node.stage = cellText(entry, "stage");
    node.kind = kindFromKey(cellText(entry, "kind"));
    node.stale = entry.value(QStringLiteral("stale")).toBool();
    node.column = entry.value(QStringLiteral("column")).toInt();
    graph.nodes.append(node);
    assetByVersion.insert(node.versionId, node.assetId);
  }
  for (const QJsonValue &value : payload.value(QStringLiteral("edges")).toArray()) {
    const QJsonObject entry = value.toObject();
    graph.edges.append({cellText(entry, "parent"), cellText(entry, "child")});
  }
  const QString seedVersion =
    payload.value(QStringLiteral("version_id")).toString();
  const QString seedAsset =
    payload.value(QStringLiteral("asset_id")).toString();
  const QJsonArray closureIds =
    payload.value(QStringLiteral("selection"))
      .toObject()
      .value(QStringLiteral("version_ids"))
      .toArray();
  QSet<QString> closure;
  for (const QJsonValue &id : closureIds)
    closure.insert(id.toString());

  auto *graphView = new DerivationGraph(this);
  graphView->setObjectName(QStringLiteral("aiResultLineageGraph"));
  // 卡内快照高度（渲染核缺省 260 起）：两行节点 + 边的可读快照，更大
  // 交互（缩放/过滤）走「在血缘页打开」。
  // #851：原固定 240，窄 dock 空白/无法随高伸展——最小 160，可伸展。
  graphView->setMinimumHeight(160);
  graphView->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  graphView->loadGraph(graph);
  graphView->highlight(seedVersion, closure);
  // 结果可能早在 dock 隐藏时到达：立即 fit 一次（布局完备的场合直接对），
  // 首秀再补一次（见 eventFilter）；此后保留用户缩放。
  QTimer::singleShot(0, graphView, &DerivationGraph::fitGraph);
  m_fitPendingGraph = graphView;
  graphView->installEventFilter(this);
  layout->addWidget(graphView, 1);

  auto *footnote = new QLabel(this);
  footnote->setFont(PaleoTheme::bodyFont(PaleoTheme::kLabelPt));
  footnote->setWordWrap(true);
  footnote->setTextFormat(Qt::PlainText);
  PaleoTheme::applyThemedStyleSheet(
    footnote, [] { return PaleoTheme::mutedCaptionStyleSheet(); });
  const bool paged = payload.value(QStringLiteral("contract")).toString() == QLatin1String("paleo.lineage.page.v1");
  if (paged) {
    footnote->setObjectName(QStringLiteral("aiResultPageNote"));
    QString note = pageNote(payload) + tr(" · 上游深度 %1 / 下游深度 %2")
      .arg(payload.value(QStringLiteral("upstreamDepth")).toInt()).arg(payload.value(QStringLiteral("downstreamDepth")).toInt());
    const bool crossPageEdges = std::any_of(graph.edges.cbegin(), graph.edges.cend(), [&assetByVersion](const auto &edge) {
      return !assetByVersion.contains(edge.parentId) || !assetByVersion.contains(edge.childId);
    });
    if (crossPageEdges) note += tr(" · 跨页关联暂不绘制");
    if (missingMetadata) note += tr(" · %1 个引用缺少版本元数据").arg(missingMetadata);
    footnote->setText(note);
  } else footnote->setText(
    tr("闭包 %1 版本 · 图上 %2 节点 · 已折叠上游 %3 / 下游 %4")
      .arg(payload.value(QStringLiteral("selection"))
             .toObject()
             .value(QStringLiteral("count"))
             .toInt())
      .arg(graph.nodes.size())
      .arg(payload.value(QStringLiteral("collapsed_upstream")).toInt())
      .arg(payload.value(QStringLiteral("collapsed_downstream")).toInt()));
  layout->addWidget(footnote);

  auto *actions = new QHBoxLayout;
  actions->setSpacing(PaleoTheme::tokens().spacingXs);
  actions->addStretch(1);
  auto *open = new QPushButton(tr("在血缘页打开"), this);
  open->setObjectName(QStringLiteral("aiResultOpenLineage"));
  actions->addWidget(open);
  layout->addLayout(actions);

  // 跳数据页血缘区（全功能交互）：种子资产 + 版本上下文（导航不是修改）。
  connect(open, &QPushButton::clicked, this,
          [this, seedAsset, seedVersion] {
            emit lineageNavigateRequested(seedAsset, seedVersion);
          });
  // 小图节点点击同样走版本定位（与数据页 nodeClicked 同语义）。
  connect(graphView, &DerivationGraph::nodeClicked, this,
          [this, assetByVersion](const QString &versionId) {
            emit lineageNavigateRequested(assetByVersion.value(versionId),
                                          versionId);
          });
}

bool AiToolResultView::eventFilter(QObject *watched, QEvent *event) {
  if (watched == m_fitPendingGraph &&
      (event->type() == QEvent::Show || event->type() == QEvent::Expose)) {
    // 首秀补一次适配后卸载过滤器：之后 fitInView 不再自动发生（用户缩放
    // 属于用户，视图不抢）。
    auto *graph = m_fitPendingGraph;
    m_fitPendingGraph = nullptr;
    graph->removeEventFilter(this);
    graph->fitGraph();
  }
  return QWidget::eventFilter(watched, event);
}

// ---- G5：operation 三轴状态卡（W4）与不完整事实降级（W3）----

namespace {
// 三轴胶囊：状态词 + 色双通道（文字本身携带状态，不只用颜色）；未知值
// 原样保留并给中性/警示——不默认绿。
PaleoTheme::CapsuleKind axisCapsuleKind(const QString &value, bool known) {
  if (!known)
    return PaleoTheme::CapsuleKind::Warning;
  if (value == QLatin1String("failed") || value == QLatin1String("cancelled"))
    return PaleoTheme::CapsuleKind::Error;
  if (value == QLatin1String("succeeded") || value == QLatin1String("committed") ||
      value == QLatin1String("presented"))
    return PaleoTheme::CapsuleKind::Success;
  if (value == QLatin1String("interrupted") || value == QLatin1String("external_unknown") ||
      value == QLatin1String("publishing"))
    return PaleoTheme::CapsuleKind::Warning;
  return PaleoTheme::CapsuleKind::Neutral; // prepared/computed/running/pending/…
}
QString elidedMiddle(const QString &text, int cap) {
  if (text.size() <= cap)
    return text;
  return text.left(cap / 2) + QStringLiteral("…") + text.right(cap - cap / 2 - 1);
}
QString knownOrUnknown(const QString &value) {
  return value.isEmpty() ? QObject::tr("未知") : value;
}
} // namespace

void AiToolResultView::buildOperation(const paleo::chat::ToolResultFacts &facts) {
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(PaleoTheme::tokens().spacingXs);

  // 三条状态轴：execution / commitState / presentation。已提交的成果不因
  // 后续取消/失败翻绿为红——各轴独立陈述事实。
  auto *axes = new QHBoxLayout;
  axes->setSpacing(PaleoTheme::tokens().spacingXs);
  const struct {
    const char *label;
    QString value;
  } axisList[] = {{"执行", facts.execution}, {"提交", facts.commitState},
                  {"呈现", facts.presentation}};
  for (const auto &axis : axisList) {
    const bool known = !axis.value.isEmpty();
    auto *capsule = PaleoTheme::capsuleLabel(
      tr("%1：%2").arg(QString::fromUtf8(axis.label), knownOrUnknown(axis.value)),
      axisCapsuleKind(axis.value, known), this);
    axes->addWidget(capsule);
  }
  axes->addStretch(1);
  layout->addLayout(axes);

  // 查询级 ok 与业务完成分开：ok=true 只说明「这次查询请求成功」。
  if (facts.responseOkKnown) {
    auto *note = new QLabel(facts.responseOk
                              ? tr("状态查询成功（查询 ok=true 不等于业务已完成）")
                              : tr("状态查询失败（ok=false，错误码见详情）"),
                            this);
    note->setFont(PaleoTheme::bodyFont(PaleoTheme::kLabelPt));
    note->setWordWrap(true);
    PaleoTheme::applyThemedStyleSheet(
      note, [] { return PaleoTheme::mutedCaptionStyleSheet(); });
    layout->addWidget(note);
  }

  // 事实表：ID/修订/computeCount/取消标记/引用。长 ID 视觉可截、复制完整。
  QTableWidget *table = makeCompactTable(2, {QString(), QString()});
  table->setObjectName(QStringLiteral("aiResultOperationFacts"));
  table->horizontalHeader()->hide();
  auto addRow = [table](const QString &key, const QString &value,
                        const QString &tooltip = {}) {
    const int r = table->rowCount();
    table->insertRow(r);
    auto *k = new QTableWidgetItem(key);
    PaleoTheme::setItemTextColor(k, PaleoTheme::ItemTextColor::Muted);
    table->setItem(r, 0, k);
    auto *v = new QTableWidgetItem(value);
    if (!tooltip.isEmpty())
      v->setToolTip(tooltip);
    table->setItem(r, 1, v);
  };
  const QString operationId = facts.operationId;
  addRow(tr("operationId"), elidedMiddle(operationId, 28), operationId);
  addRow(tr("修订 revision"), knownOrUnknown(facts.revision));
  addRow(tr("计算次数"), facts.computeCountKnown
                            ? QString::number(facts.computeCount)
                            : tr("未知"));
  addRow(tr("取消请求"), facts.cancelRequested ? tr("已请求取消") : tr("未请求"));
  if (!facts.commitReceiptRef.isEmpty())
    addRow(tr("提交收据"), elidedMiddle(facts.commitReceiptRef, 28), facts.commitReceiptRef);
  if (!facts.requestHash.isEmpty())
    addRow(tr("requestHash"), elidedMiddle(facts.requestHash, 28), facts.requestHash);
  addRow(tr("结果引用"), tr("operation-result-v2（详情页可检视）"));
  layout->addWidget(table);

  auto *actions = new QHBoxLayout;
  actions->setSpacing(PaleoTheme::tokens().spacingXs);
  actions->addStretch(1);
  auto *copy = new QPushButton(tr("复制完整 ID"), this);
  copy->setObjectName(QStringLiteral("aiResultCopyOperationId"));
  actions->addWidget(copy);
  layout->addLayout(actions);
  connect(copy, &QPushButton::clicked, this, [this, operationId] {
    if (QClipboard *clipboard = QGuiApplication::clipboard()) {
      clipboard->setText(operationId); // 复制必须完整（视觉截断只在上表）
      PaleoNotify::copied(this, tr("operationId"));
    }
  });
}

void AiToolResultView::buildDegraded(const paleo::chat::ToolResultFacts &facts) {
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(PaleoTheme::tokens().spacingXs);

  // 1) 事实说明行：为什么只能降级呈现（诚实缺失原因，不引导重执行）。
  QString explanation;
  QString evidence = facts.rawText;
  if (facts.source == paleo::chat::ToolResultFacts::Source::Unparseable) {
    explanation = facts.outcomeKnown && facts.outcome == paleo::chat::ToolResultFacts::Outcome::Failed
      ? tr("结果不可解析（失败帧原文保留如下）")
      : tr("结果内容不可解析——原文证据保留如下，不作为成功或失败判定");
  } else if (!facts.hasData) {
    // envelope：transport 不完整（大结果被有界截留 / 引用式留存）。
    explanation = tr("结果留存为有界摘要（transport incomplete：%1）——"
                     "这是已发生事实的留存，不代表执行失败")
                    .arg(facts.transportCode.isEmpty() ? tr("未知") : facts.transportCode);
    if (!facts.encodedBytesNote.isEmpty())
      explanation += tr("；原始出参约 %1 字节").arg(facts.encodedBytesNote);
    if (facts.retryAdviceNoRepeat)
      explanation += tr("；协议建议不要重复执行来取回内容");
  } else {
    explanation = tr("出参根为%1（非对象），按原文呈现")
                    .arg(facts.data.isArray() ? tr("数组") : tr("标量"));
    evidence = QString::fromUtf8(paleo::chat::compactJson(facts.data));
  }
  auto *note = new QLabel(explanation, this);
  note->setFont(PaleoTheme::bodyFont(PaleoTheme::kLabelPt));
  note->setWordWrap(true);
  PaleoTheme::applyThemedStyleSheet(note, [] { return PaleoTheme::mutedCaptionStyleSheet(); });
  layout->addWidget(note);

  // 2) 引用与缺失字段（引用可用性由引用自身决定，不承诺可续取）。
  QStringList refNotes;
  for (const auto &value : facts.resultRefs) {
    const auto ref = value.toObject();
    refNotes << tr("%1 引用：%2（可用性以引用自身为准，不自动续取）")
                  .arg(ref.value(QStringLiteral("kind")).toString(),
                       elidedMiddle(ref.value(QStringLiteral("ref")).toString(), 24));
  }
  if (!facts.omittedFields.isEmpty())
    refNotes << tr("有界留存时省略的字段：%1").arg(facts.omittedFields.join(QStringLiteral(", ")));
  if (!refNotes.isEmpty()) {
    auto *refs = new QLabel(refNotes.join(QLatin1Char('\n')), this);
    refs->setFont(PaleoTheme::bodyFont(PaleoTheme::kLabelPt));
    refs->setWordWrap(true);
    refs->setTextFormat(Qt::PlainText);
    PaleoTheme::applyThemedStyleSheet(refs, [] { return PaleoTheme::mutedCaptionStyleSheet(); });
    layout->addWidget(refs);
  }

  // 3) 原文证据：纯文本呈现（不可信内容不解释 HTML/Markdown），有界。
  if (!evidence.isEmpty()) {
    auto *toggle = new QToolButton(this);
    toggle->setObjectName(QStringLiteral("aiResultEvidenceToggle"));
    // 截断的证据不冒称原始尺寸（P2 review）。
    toggle->setText(facts.rawTruncated
                      ? tr("原始内容（已截断，保留前 %1 字符）").arg(evidence.size())
                      : tr("原始内容（%1 字符）").arg(evidence.size()));

    toggle->setCheckable(true);
    toggle->setToolButtonStyle(Qt::ToolButtonTextOnly);
    toggle->setArrowType(Qt::RightArrow);
    layout->addWidget(toggle);
    auto *body = new QTextBrowser(this);
    body->setObjectName(QStringLiteral("aiResultEvidenceBody"));
    body->setFont(PaleoTheme::monoFont());
    body->setOpenExternalLinks(false);
    body->setMaximumHeight(paleo::ui_detail::lineRows(body, 10));
    constexpr int kEvidenceDisplayCap = 8000;
    QString text = evidence;
    if (text.size() > kEvidenceDisplayCap)
      text = text.left(kEvidenceDisplayCap) +
             tr("\n…（显示前 %1 字符，原始 %2 字符）").arg(kEvidenceDisplayCap).arg(evidence.size());
    body->setPlainText(text);
    body->hide();
    layout->addWidget(body);
    connect(toggle, &QToolButton::toggled, this, [toggle, body](bool on) {
      body->setVisible(on);
      toggle->setArrowType(on ? Qt::DownArrow : Qt::RightArrow);
    });
    auto *actions = new QHBoxLayout;
    actions->setSpacing(PaleoTheme::tokens().spacingXs);
    actions->addStretch(1);
    auto *copy = new QPushButton(tr("复制原始内容"), this);
    copy->setObjectName(QStringLiteral("aiResultCopyEvidence"));
    actions->addWidget(copy);
    layout->addLayout(actions);
    connect(copy, &QPushButton::clicked, this, [this, evidence] {
      if (QClipboard *clipboard = QGuiApplication::clipboard()) {
        clipboard->setText(evidence);
        PaleoNotify::copied(this, tr("原始内容"));
      }
    });
  }
}

void AiToolResultView::buildFallback(const QJsonObject &payload) {
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(PaleoTheme::tokens().spacingXs);

  // 血缘超限降级时注记如实（节点数在 payload 里，可复核）。
  const QJsonArray nodes = payload.value(QStringLiteral("nodes")).toArray();
  const bool paged = payload.value(QStringLiteral("contract")).toString().endsWith(QLatin1String(".page.v1")) &&
      payload.contains(QStringLiteral("returnedCount")) && payload.contains(QStringLiteral("hasMore"));
  QString explanation;
  if (paged) {
    explanation = pageNote(payload);
    if (nodes.size() > kAiLineageMiniNodeCap)
      explanation += tr(" · 本页节点超过小图上限 %1，已按 JSON 折叠").arg(kAiLineageMiniNodeCap);
    else if (nodes.isEmpty() && !payload.value(QStringLiteral("edges")).toArray().isEmpty())
      explanation += tr(" · 跨页关联暂不绘制");
  } else if (payload.value(QStringLiteral("tool")).toString() ==
        QLatin1String("paleo.asset_lineage") &&
      nodes.size() > kAiLineageMiniNodeCap) {
    explanation = tr("闭包 %1 节点超过小图上限 %2，已按 JSON 折叠——「在血缘页打开」"
         "前的完整事实都在下方出参里")
        .arg(nodes.size())
        .arg(kAiLineageMiniNodeCap);
  }
  if (!explanation.isEmpty()) {
    auto *note = new QLabel(explanation, this);
    if (paged) note->setObjectName(QStringLiteral("aiResultPageNote"));
    note->setFont(PaleoTheme::bodyFont(PaleoTheme::kLabelPt));
    note->setWordWrap(true);
    PaleoTheme::applyThemedStyleSheet(
      note, [] { return PaleoTheme::mutedCaptionStyleSheet(); });
    layout->addWidget(note);
  }

  // 兜底 = 现状 JSON 折叠块：默认收起，展开给 pretty 全文（mono，只读）。
  auto *toggle = new QToolButton(this);
  toggle->setObjectName(QStringLiteral("aiResultJsonToggle"));
  toggle->setText(tr("完整 JSON"));
  toggle->setCheckable(true);
  toggle->setToolButtonStyle(Qt::ToolButtonTextOnly);
  toggle->setArrowType(Qt::RightArrow);
  layout->addWidget(toggle);

  auto *json = new QTextBrowser(this);
  json->setObjectName(QStringLiteral("aiResultJsonBody"));
  json->setFont(PaleoTheme::monoFont());
  json->setOpenExternalLinks(false);
  // 显示上限（呈现层防御）：工具出参本身有界（列表 50/关联 100/血缘 80
  // 节点），这里再挡一道未来工具的意外大出参——截尾如实标注原始长度。
  constexpr int kFallbackCharCap = 8000;
  QString text =
    QString::fromUtf8(QJsonDocument(payload).toJson(QJsonDocument::Indented));
  if (text.size() > kFallbackCharCap)
    text = text.left(kFallbackCharCap) +
           tr("\n…（显示前 %1 字符，原始 %2 字符；此处仅为显示摘要）")
             .arg(kFallbackCharCap)
             .arg(text.size());
  json->setText(text);
  json->setMaximumHeight(paleo::ui_detail::lineRows(json, 10)); // #881：十行，字体推导
  json->hide();
  layout->addWidget(json);
  connect(toggle, &QToolButton::toggled, this, [toggle, json](bool on) {
    json->setVisible(on);
    toggle->setArrowType(on ? Qt::DownArrow : Qt::RightArrow);
  });
}
