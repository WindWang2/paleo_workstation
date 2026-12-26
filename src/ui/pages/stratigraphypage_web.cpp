// 层：视图
#include "stratigraphypage.h"
#include "stratigraphy_constants.h"
#include "../windowsizing_internal.h"
#include "../../workflow/stratigraphyworkflow.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVBoxLayout>

namespace {

QString formatDepthRange(double topMd, double bottomMd) {
  if (!std::isfinite(topMd))
    return QStringLiteral("—");
  if (!std::isfinite(bottomMd))
    return QString::number(topMd, 'f', 1);
  return QStringLiteral("%1–%2")
      .arg(QString::number(topMd, 'f', 1), QString::number(bottomMd, 'f', 1));
}

QString formatCrosswellSummary(const QJsonObject &payload) {
  const auto matches = payload.value("matches").toArray();
  const auto conflicts = payload.value("conflicts").toArray();
  const auto unmatched = payload.value("unmatched").toArray();
  QStringList orderList;
  for (const auto &v : payload.value("orderedWellNames").toArray())
    orderList.append(v.toString());

  QString text;
  if (payload.contains("horizonLinkCount")) {
    text = StratigraphyPage::tr("新增 %1 条（大层 %2 / 三级 %3 / 四级 %4） · 保留人工 %5 条 · 路由通过 %6 · 冲突 %7 · 未配对 %8")
               .arg(payload.value("createdLinkCount").toInt())
               .arg(payload.value("horizonLinkCount").toInt())
               .arg(payload.value("l3LinkCount").toInt())
               .arg(payload.value("l4LinkCount").toInt())
               .arg(payload.value("preservedManualCount").toInt())
               .arg(payload.value("acceptedRouteCount").toInt())
               .arg(conflicts.size())
               .arg(unmatched.size());
  } else {
    text = StratigraphyPage::tr("匹配 %1 条 · 接受路由 %2 条 · 冲突 %3 条")
               .arg(matches.size())
               .arg(payload.value("acceptedRouteCount").toInt())
               .arg(conflicts.size());
  }
  if (!orderList.isEmpty())
    text += StratigraphyPage::tr("\n井序：%1").arg(orderList.join(QStringLiteral(" → ")));
  return text;
}

} // namespace

void StratigraphyPage::showWebCrosswell(const QJsonObject &payload) {
  QDialog dialog(this);
  dialog.setObjectName(QStringLiteral("stratigraphyWebCrosswellDialog"));
  dialog.setWindowTitle(tr("多井连井结果与路由冲突"));
  paleo::ui_detail::resizeWithinScreen(&dialog, QSize(980, 660));
  auto *layout = new QVBoxLayout(&dialog);
  const auto matches = payload.value("matches").toArray();
  const auto conflicts = payload.value("conflicts").toArray();

  auto *summary = new QLabel(formatCrosswellSummary(payload), &dialog);
  summary->setTextFormat(Qt::PlainText);
  summary->setWordWrap(true);
  layout->addWidget(summary);
  auto *note = new QLabel(
      tr("冲突只报告，不自动移动端点。人工连线及确认连线始终保持最高路由优先级。"), &dialog);
  note->setWordWrap(true);
  layout->addWidget(note);

  auto *matchTable = new QTableWidget(int(matches.size()), 7, &dialog);
  matchTable->setObjectName(QStringLiteral("webCrosswellMatches"));
  matchTable->setHorizontalHeaderLabels(
      {tr("左井"), tr("左对象 / 级别"), tr("左井 MD (m)"), tr("右井"), tr("右对象"),
       tr("右井 MD (m)"), tr("匹配分 / 方式")});
  matchTable->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
  matchTable->horizontalHeader()->setStretchLastSection(true);
  matchTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
  for (int i = 0; i < matches.size(); ++i) {
    const auto match = matches.at(i).toObject();
    const QString leftWell = match.contains("leftWellName")
        ? match.value("leftWellName").toString()
        : QString::number(match.value("leftWellId").toVariant().toLongLong());
    const QString rightWell = match.contains("rightWellName")
        ? match.value("rightWellName").toString()
        : QString::number(match.value("rightWellId").toVariant().toLongLong());
    const QString level = match.value("level").toString();
    const QString leftName = match.contains("leftName")
        ? match.value("leftName").toString()
        : match.value("leftSequenceId").toString();
    const QString rightName = match.contains("rightName")
        ? match.value("rightName").toString()
        : match.value("rightSequenceId").toString();
    const QString objCol = level.isEmpty() ? leftName : QStringLiteral("%1 (%2)").arg(leftName, level);
    const QString leftMd = match.contains("leftTopMd")
        ? formatDepthRange(match.value("leftTopMd").toDouble(qQNaN()),
                           match.value("leftBottomMd").toDouble(qQNaN()))
        : QStringLiteral("—");
    const QString rightMd = match.contains("rightTopMd")
        ? formatDepthRange(match.value("rightTopMd").toDouble(qQNaN()),
                           match.value("rightBottomMd").toDouble(qQNaN()))
        : QStringLiteral("—");
    const QString method = match.value("matchMethod").toString();
    const QString scoreText = method.isEmpty()
        ? QString::number(match.value("score").toDouble(), 'f', 3)
        : QStringLiteral("%1 · %2").arg(QString::number(match.value("score").toDouble(), 'f', 3), method);
    const QStringList cells{leftWell, objCol, leftMd, rightWell, rightName, rightMd, scoreText};
    for (int col = 0; col < cells.size(); ++col)
      matchTable->setItem(i, col, new QTableWidgetItem(cells.at(col)));
  }
  layout->addWidget(matchTable, 1);

  auto *conflictTable = new QTableWidget(int(conflicts.size()), 4, &dialog);
  conflictTable->setObjectName(QStringLiteral("webCrosswellConflicts"));
  conflictTable->setHorizontalHeaderLabels({tr("井对"), tr("连线"), tr("冲突对象"), tr("原因")});
  conflictTable->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
  conflictTable->horizontalHeader()->setStretchLastSection(true);
  conflictTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
  for (int i = 0; i < conflicts.size(); ++i) {
    const auto conflict = conflicts.at(i).toObject();
    QStringList ids;
    for (const auto &value : conflict.value("conflictsWith").toArray())
      ids.append(value.toString());
    const QString pairText = conflict.contains("leftWellName")
        ? QStringLiteral("%1 ↔ %2").arg(conflict.value("leftWellName").toString(),
                                         conflict.value("rightWellName").toString())
        : QStringLiteral("—");
    const QString linkLabel = conflict.contains("name")
        ? conflict.value("name").toString()
        : conflict.value("id").toString();
    conflictTable->setItem(i, 0, new QTableWidgetItem(pairText));
    conflictTable->setItem(i, 1, new QTableWidgetItem(linkLabel));
    conflictTable->setItem(i, 2, new QTableWidgetItem(ids.join(QStringLiteral(", "))));
    conflictTable->setItem(i, 3, new QTableWidgetItem(conflict.value("reason").toString()));
  }
  layout->addWidget(conflictTable, 1);
  if (conflicts.isEmpty()) {
    auto *empty = new QLabel(tr("未发现路由交叉冲突。"), &dialog);
    empty->setObjectName(QStringLiteral("webCrosswellNoConflicts"));
    layout->addWidget(empty);
  }

  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
  layout->addWidget(buttons);
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::accept);
  dialog.exec();
}

void StratigraphyPage::showCrosswellDialog() {
  if (!m_workflow->canEdit()) {
    noteNotEditable();
    return;
  }
  const QList<qlonglong> loadedIds = m_workflow->documentWellIds();
  const QList<qlonglong> checkedIds = selectedWells();
  if (loadedIds.size() < 2 && checkedIds.size() < 2) {
    setStatus(tr("请至少加载或勾选两口井再运行多井连井"));
    return;
  }

  QDialog dialog(this);
  dialog.setObjectName(QStringLiteral("stratigraphyCrosswellDialog"));
  dialog.setWindowTitle(tr("④ 多井连井"));
  paleo::ui_detail::resizeWithinScreen(&dialog, QSize(820, 560));
  auto *layout = new QVBoxLayout(&dialog);

  auto *form = new QFormLayout;
  layout->addLayout(form);

  auto *scopeCombo = new QComboBox(&dialog);
  scopeCombo->setObjectName(QStringLiteral("crosswellScopeCombo"));
  if (loadedIds.size() >= 2)
    scopeCombo->addItem(tr("当前剖面已加载井（%1 口）").arg(loadedIds.size()), QStringLiteral("loaded"));
  if (checkedIds.size() >= 2)
    scopeCombo->addItem(tr("左侧列表已勾选井（%1 口）").arg(checkedIds.size()), QStringLiteral("checked"));
  form->addRow(tr("参与连井范围"), scopeCombo);

  auto *orderCombo = new QComboBox(&dialog);
  orderCombo->setObjectName(QStringLiteral("crosswellOrderCombo"));
  orderCombo->addItem(tr("保持当前剖面井序（连线与相邻井柱严格对齐）"),
                      int(StratigraphyCrosswellOrder::CurrentSection));
  orderCombo->addItem(tr("按井位空间邻近重排井序 (Spatial MST)"),
                      int(StratigraphyCrosswellOrder::SpatialMst));
  form->addRow(tr("井序模式"), orderCombo);

  auto *methodCombo = new QComboBox(&dialog);
  methodCombo->setObjectName(QStringLiteral("crosswellMethodCombo"));
  methodCombo->addItem(tr("自动优选（有 GR 走特征序贯匹配，缺曲线走序位对应）"),
                       int(StratigraphyCrosswellMethod::Auto));
  methodCombo->addItem(tr("GR 曲线特征序贯匹配（互相关 DP）"),
                       int(StratigraphyCrosswellMethod::FeatureSimilarity));
  methodCombo->addItem(tr("自上而下序位对应（直接对齐旋回序号）"),
                       int(StratigraphyCrosswellMethod::TopDownOrdinal));
  form->addRow(tr("匹配方式"), methodCombo);

  auto *levelsCombo = new QComboBox(&dialog);
  levelsCombo->setObjectName(QStringLiteral("crosswellLevelsCombo"));
  levelsCombo->addItem(tr("三级 + 四级旋回"), int(StratigraphyCrosswellLevels::L3AndL4));
  levelsCombo->addItem(tr("仅四级旋回"), int(StratigraphyCrosswellLevels::L4Only));
  levelsCombo->addItem(tr("仅三级旋回"), int(StratigraphyCrosswellLevels::L3Only));
  form->addRow(tr("连井层级"), levelsCombo);

  auto *minScoreSpin = new QDoubleSpinBox(&dialog);
  minScoreSpin->setObjectName(QStringLiteral("crosswellMinScoreSpin"));
  minScoreSpin->setRange(0.10, 0.95);
  minScoreSpin->setSingleStep(0.05);
  minScoreSpin->setDecimals(2);
  minScoreSpin->setValue(0.55);
  form->addRow(tr("特征相似阈值"), minScoreSpin);

  auto *horizonsCheck = new QCheckBox(
      tr("同步追踪同名大层界面（T70 / T72 / T73 / T80）"), &dialog);
  horizonsCheck->setObjectName(QStringLiteral("crosswellIncludeHorizons"));
  horizonsCheck->setChecked(true);
  form->addRow(QString(), horizonsCheck);

  auto *seedCheck = new QCheckBox(
      tr("缺失大层界线时从工区层位自动补齐（不覆盖已有界线）"), &dialog);
  seedCheck->setObjectName(QStringLiteral("crosswellSeedFramework"));
  seedCheck->setChecked(true);
  form->addRow(QString(), seedCheck);

  auto *manualCheck = new QCheckBox(
      tr("自动载入工区已有人工旋回（支持未划分井直接参与连井）"), &dialog);
  manualCheck->setObjectName(QStringLiteral("crosswellImportManual"));
  manualCheck->setChecked(true);
  form->addRow(QString(), manualCheck);

  auto *reportCheck = new QCheckBox(
      tr("完成后弹出匹配与路由冲突明细表"), &dialog);
  reportCheck->setObjectName(QStringLiteral("crosswellShowReport"));
  reportCheck->setChecked(false);
  form->addRow(QString(), reportCheck);

  auto *summary = new QLabel(&dialog);
  summary->setObjectName(QStringLiteral("crosswellPreflightSummary"));
  summary->setWordWrap(true);
  layout->addWidget(summary);

  auto *orderLabel = new QLabel(&dialog);
  orderLabel->setObjectName(QStringLiteral("crosswellPlannedOrder"));
  orderLabel->setWordWrap(true);
  layout->addWidget(orderLabel);

  auto *table = new QTableWidget(0, 5, &dialog);
  table->setObjectName(QStringLiteral("crosswellPreflightTable"));
  table->setHorizontalHeaderLabels(
      {tr("井名"), tr("大层界线"), tr("三级 / 四级"), tr("GR / 井位"), tr("检查说明")});
  table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
  table->horizontalHeader()->setStretchLastSection(true);
  table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  layout->addWidget(table, 1);

  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
  if (auto *okBtn = buttons->button(QDialogButtonBox::Ok))
    okBtn->setText(tr("开始连井"));
  auto *lastBtn = buttons->addButton(tr("查看上次连井报告…"), QDialogButtonBox::ActionRole);
  const auto lastResult = m_workflow->webResult();
  const bool hasReport = lastResult.value("kind").toString() == QStringLiteral("crosswell");
  lastBtn->setEnabled(hasReport);
  lastBtn->setToolTip(hasReport ? tr("打开最近一次多井连井的匹配与冲突报告")
                                : tr("还没有连井报告，完成一次多井连井后再查看"));
  connect(lastBtn, &QPushButton::clicked, &dialog, [this, lastResult] { showWebCrosswell(lastResult); });
  layout->addWidget(buttons);
  connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

  const auto readRequest = [&]() {
    StratigraphyCrosswellRequest req;
    const bool useChecked = scopeCombo->currentData().toString() == QLatin1String("checked");
    req.wellIds = useChecked ? checkedIds : loadedIds;
    req.ordering = static_cast<StratigraphyCrosswellOrder>(orderCombo->currentData().toInt());
    req.method = static_cast<StratigraphyCrosswellMethod>(methodCombo->currentData().toInt());
    req.levels = static_cast<StratigraphyCrosswellLevels>(levelsCombo->currentData().toInt());
    req.minimumScore = minScoreSpin->value();
    req.includeHorizons = horizonsCheck->isChecked();
    req.seedFrameworkFromProject = seedCheck->isChecked();
    req.importProjectManualCycles = manualCheck->isChecked();
    return req;
  };

  const auto refreshPreflight = [&]() {
    const auto req = readRequest();
    const bool scoreOn = req.method != StratigraphyCrosswellMethod::TopDownOrdinal;
    minScoreSpin->setEnabled(scoreOn);
    minScoreSpin->setToolTip(scoreOn
        ? tr("特征序贯匹配的最低相似分；低于此值的井对不建立连线")
        : tr("序位对应按旋回序号对齐，不使用相似阈值"));
    const auto pre = m_workflow->preflightCrosswell(req);
    summary->setText(pre.summary);
    orderLabel->setText(pre.plannedOrderNames.isEmpty()
                            ? QString()
                            : tr("计划连井顺序：%1").arg(pre.plannedOrderNames.join(QStringLiteral(" → "))));
    table->setRowCount(pre.rows.size());
    for (int i = 0; i < pre.rows.size(); ++i) {
      const auto &r = pre.rows[i];
      const QString coordGr = QStringLiteral("%1 / %2")
          .arg(r.hasGr ? tr("GR✓") : tr("无GR"), r.hasCoords ? tr("坐标✓") : tr("无坐标"));
      table->setItem(i, 0, new QTableWidgetItem(r.wellName));
      table->setItem(i, 1, new QTableWidgetItem(QString::number(r.horizonCount)));
      table->setItem(i, 2, new QTableWidgetItem(QStringLiteral("%1 / %2").arg(r.l3Count).arg(r.l4Count)));
      table->setItem(i, 3, new QTableWidgetItem(coordGr));
      table->setItem(i, 4, new QTableWidgetItem(r.note));
    }
    if (auto *okBtn = buttons->button(QDialogButtonBox::Ok))
      okBtn->setEnabled(pre.readyWellCount >= 2 && pre.pairCount >= 1);
  };

  connect(scopeCombo, &QComboBox::currentIndexChanged, &dialog, refreshPreflight);
  connect(orderCombo, &QComboBox::currentIndexChanged, &dialog, refreshPreflight);
  connect(methodCombo, &QComboBox::currentIndexChanged, &dialog, refreshPreflight);
  connect(levelsCombo, &QComboBox::currentIndexChanged, &dialog, refreshPreflight);
  // 特征相似阈值不参与预检（preflightCrosswell 不读 minimumScore），不连 refreshPreflight。
  connect(horizonsCheck, &QCheckBox::toggled, &dialog, refreshPreflight);
  connect(seedCheck, &QCheckBox::toggled, &dialog, refreshPreflight);
  connect(manualCheck, &QCheckBox::toggled, &dialog, refreshPreflight);
  refreshPreflight();

  if (dialog.exec() != QDialog::Accepted)
    return;
  m_openCrosswellReportOnFinish = reportCheck->isChecked();
  m_workflow->correlateMultiWells(readRequest());
}

void StratigraphyPage::showSequenceDialog() {
  if (!m_workflow->canEdit()) {
    noteNotEditable();
    return;
  }
  QList<qlonglong> ids = selectedWells();
  if (ids.isEmpty())
    ids = m_workflow->documentWellIds();
  if (ids.isEmpty()) {
    setStatus(tr("请先在左侧勾选参与框架内层序划分的井"));
    return;
  }

  QDialog dialog(this);
  dialog.setObjectName(QStringLiteral("stratigraphySequenceDialog"));
  dialog.setWindowTitle(tr("③ 框架内层序"));
  paleo::ui_detail::resizeWithinScreen(&dialog, QSize(760, 520));
  auto *layout = new QVBoxLayout(&dialog);

  auto *form = new QFormLayout;
  layout->addLayout(form);

  auto *methodCombo = new QComboBox(&dialog);
  methodCombo->setObjectName(QStringLiteral("sequenceMethodCombo"));
  methodCombo->addItem(
      tr("自动优选（有标准井优先标准井匹配，否则按恩平 6/4/4 规范事件解码）"),
      int(StratigraphySequenceMethod::Auto));
  methodCombo->addItem(
      tr("标准井匹配（半马尔可夫 + 小波融合）"),
      int(StratigraphySequenceMethod::WebSemimarkov));
  methodCombo->addItem(
      tr("按段规范序列（6/4/4 曲线事件解码）"),
      int(StratigraphySequenceMethod::CanonicalEvents));
  methodCombo->addItem(
      tr("统一模板传播（保留 L3/L4 层次）"),
      int(StratigraphySequenceMethod::UniformTemplate));
  form->addRow(tr("划分方式"), methodCombo);

  auto *scopeCombo = new QComboBox(&dialog);
  scopeCombo->setObjectName(QStringLiteral("sequenceScopeCombo"));
  scopeCombo->addItem(tr("全部完整段（E12 / E3 / E4）"), QString());
  const auto &b = paleo::stratigraphy_ui::kRegionalBoundaries;
  const auto &s = paleo::stratigraphy_ui::kSegmentScopes;
  scopeCombo->addItem(tr("%1（%2–%3）").arg(QLatin1String(s[0]), QLatin1String(b[0]), QLatin1String(b[1])), QLatin1String(s[0]));
  scopeCombo->addItem(tr("%1（%2–%3）").arg(QLatin1String(s[1]), QLatin1String(b[1]), QLatin1String(b[2])), QLatin1String(s[1]));
  scopeCombo->addItem(tr("%1（%2–%3）").arg(QLatin1String(s[2]), QLatin1String(b[2]), QLatin1String(b[3])), QLatin1String(s[2]));
  if (m_scope)
    scopeCombo->setCurrentIndex(std::max(0, scopeCombo->findData(m_scope->currentData())));
  form->addRow(tr("目标层段"), scopeCombo);

  auto *refCombo = new QComboBox(&dialog);
  refCombo->setObjectName(QStringLiteral("sequenceReferenceCombo"));
  form->addRow(tr("标准井 / 模板"), refCombo);

  auto *seedCheck = new QCheckBox(
      tr("缺失 T70/T72/T73/T80 时从本井层位/标志层补齐框架（不覆盖已有界线）"), &dialog);
  seedCheck->setObjectName(QStringLiteral("sequenceSeedFramework"));
  seedCheck->setChecked(true);
  form->addRow(QString(), seedCheck);

  auto *manualCheck = new QCheckBox(
      tr("优先载入工区已有人工旋回（保留人工解释并作标准参考井）"), &dialog);
  manualCheck->setObjectName(QStringLiteral("sequenceImportManual"));
  manualCheck->setChecked(true);
  form->addRow(QString(), manualCheck);

  auto *summary = new QLabel(&dialog);
  summary->setObjectName(QStringLiteral("sequencePreflightSummary"));
  summary->setWordWrap(true);
  layout->addWidget(summary);

  auto *table = new QTableWidget(0, 4, &dialog);
  table->setObjectName(QStringLiteral("sequencePreflightTable"));
  table->setHorizontalHeaderLabels({tr("井名"), tr("就绪层段"), tr("已有旋回"), tr("检查说明")});
  table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
  table->horizontalHeader()->setStretchLastSection(true);
  table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  layout->addWidget(table, 1);

  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
  if (auto *okBtn = buttons->button(QDialogButtonBox::Ok))
    okBtn->setText(tr("开始划分"));
  layout->addWidget(buttons);
  connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

  const auto readRequest = [&]() {
    StratigraphySequenceRequest req;
    req.wellIds = ids;
    req.method = static_cast<StratigraphySequenceMethod>(methodCombo->currentData().toInt());
    req.segmentScope = scopeCombo->currentData().toString();
    req.seedFrameworkFromProject = seedCheck->isChecked();
    req.importProjectManualCycles = manualCheck->isChecked();
    const QVariant refData = refCombo->currentData();
    if (refData.isValid()) {
      const auto map = refData.toMap();
      req.referenceWellId = map.value(QStringLiteral("wellId")).toLongLong();
      req.referenceTemplateKey = map.value(QStringLiteral("templateKey")).toString();
    }
    return req;
  };

  bool populatedRefs = false;
  const auto refreshPreflight = [&]() {
    const auto pre = m_workflow->preflightSequences(readRequest());
    if (!populatedRefs) {
      populatedRefs = true;
      const QSignalBlocker block(refCombo);
      refCombo->clear();
      refCombo->addItem(tr("（自动选择标准井 / 模板）"), QVariant());
      for (const auto &opt : pre.references) {
        QVariantMap meta;
        meta.insert(QStringLiteral("wellId"), opt.wellId);
        meta.insert(QStringLiteral("templateKey"), opt.templateKey);
        refCombo->addItem(opt.label, meta);
      }
    }
    summary->setText(pre.summary);
    table->setRowCount(pre.rows.size());
    for (int i = 0; i < pre.rows.size(); ++i) {
      const auto &r = pre.rows[i];
      const QString segText = r.readySegments.isEmpty()
          ? tr("无")
          : r.readySegments.join(QStringLiteral(" / "));
      table->setItem(i, 0, new QTableWidgetItem(r.wellName));
      table->setItem(i, 1, new QTableWidgetItem(segText));
      table->setItem(i, 2, new QTableWidgetItem(QString::number(r.existingCycles)));
      table->setItem(i, 3, new QTableWidgetItem(r.note));
    }
    if (auto *okBtn = buttons->button(QDialogButtonBox::Ok))
      okBtn->setEnabled(pre.readyWellCount > 0);
  };

  connect(methodCombo, &QComboBox::currentIndexChanged, &dialog, refreshPreflight);
  connect(scopeCombo, &QComboBox::currentIndexChanged, &dialog, refreshPreflight);
  connect(refCombo, &QComboBox::currentIndexChanged, &dialog, refreshPreflight);
  connect(seedCheck, &QCheckBox::toggled, &dialog, refreshPreflight);
  connect(manualCheck, &QCheckBox::toggled, &dialog, refreshPreflight);
  refreshPreflight();

  if (dialog.exec() != QDialog::Accepted)
    return;
  const auto req = readRequest();
  if (m_scope) {
    const QSignalBlocker blockScope(m_scope);
    const int idx = m_scope->findData(req.segmentScope);
    if (idx >= 0) m_scope->setCurrentIndex(idx);
  }
  m_workflow->divideFrameworkSequences(req);
}
