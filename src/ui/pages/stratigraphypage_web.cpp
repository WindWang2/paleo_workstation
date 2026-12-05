// 层：视图
#include "stratigraphypage.h"
#include "../windowsizing_internal.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QJsonArray>
#include <QPushButton>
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
