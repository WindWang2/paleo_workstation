// 层：视图
#include "stratigraphypage.h"
#include "../windowsizing_internal.h"
#include "../../workflow/stratigraphyworkflow.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QJsonArray>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVBoxLayout>

void StratigraphyPage::showWebCrosswell(const QJsonObject &payload) {
  QDialog dialog(this);
  dialog.setObjectName(QStringLiteral("stratigraphyWebCrosswellDialog"));
  dialog.setWindowTitle(tr("Web 连井复现 · 匹配与路由冲突"));
  paleo::ui_detail::resizeWithinScreen(&dialog, QSize(900, 620));
  auto *layout = new QVBoxLayout(&dialog);
  const auto matches = payload.value("matches").toArray();
  const auto conflicts = payload.value("conflicts").toArray();
  auto *summary = new QLabel(tr("匹配 %1 条 · 接受路由 %2 条 · 冲突 %3 条")
                                 .arg(matches.size())
                                 .arg(payload.value("acceptedRouteCount").toInt())
                                 .arg(conflicts.size()),
                             &dialog);
  summary->setTextFormat(Qt::PlainText);
  layout->addWidget(summary);
  auto *note = new QLabel(tr("冲突只报告，不自动移动端点。人工连线仍走现有连井编辑链路，并保持高于自动层位连线的优先级。"), &dialog);
  note->setWordWrap(true);
  layout->addWidget(note);

  auto *matchTable = new QTableWidget(int(matches.size()), 5, &dialog);
  matchTable->setObjectName(QStringLiteral("webCrosswellMatches"));
  matchTable->setHorizontalHeaderLabels({tr("左井"), tr("左层序"), tr("右井"), tr("右层序"), tr("匹配分")});
  matchTable->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
  matchTable->horizontalHeader()->setStretchLastSection(true);
  matchTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
  for (int i = 0; i < matches.size(); ++i) {
    const auto match = matches.at(i).toObject();
    const QStringList cells{QString::number(match.value("leftWellId").toVariant().toLongLong()),
                            match.value("leftSequenceId").toString(),
                            QString::number(match.value("rightWellId").toVariant().toLongLong()),
                            match.value("rightSequenceId").toString(),
                            QString::number(match.value("score").toDouble(), 'f', 6)};
    for (int column = 0; column < cells.size(); ++column)
      matchTable->setItem(i, column, new QTableWidgetItem(cells.at(column)));
  }
  layout->addWidget(matchTable, 1);

  auto *conflictTable = new QTableWidget(int(conflicts.size()), 3, &dialog);
  conflictTable->setObjectName(QStringLiteral("webCrosswellConflicts"));
  conflictTable->setHorizontalHeaderLabels({tr("路由"), tr("冲突对象"), tr("原因")});
  conflictTable->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
  conflictTable->horizontalHeader()->setStretchLastSection(true);
  conflictTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
  for (int i = 0; i < conflicts.size(); ++i) {
    const auto conflict = conflicts.at(i).toObject();
    QStringList ids;
    for (const auto &value : conflict.value("conflictsWith").toArray())
      ids.append(value.toString());
    conflictTable->setItem(i, 0, new QTableWidgetItem(conflict.value("id").toString()));
    conflictTable->setItem(i, 1, new QTableWidgetItem(ids.join(QStringLiteral(", "))));
    conflictTable->setItem(i, 2, new QTableWidgetItem(conflict.value("reason").toString()));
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

void StratigraphyPage::showSequenceDialog() {
  if (!m_workflow->canEdit())
    return;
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
      tr("自动优选（有标准井优先 Web 匹配，否则按恩平 6/4/4 规范事件解码）"),
      int(StratigraphySequenceMethod::Auto));
  methodCombo->addItem(
      tr("标准井匹配（Web 半马尔可夫 + 小波融合）"),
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
  scopeCombo->addItem(tr("E12（T70–T72）"), QStringLiteral("E12"));
  scopeCombo->addItem(tr("E3（T72–T73）"), QStringLiteral("E3"));
  scopeCombo->addItem(tr("E4（T73–T80）"), QStringLiteral("E4"));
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
