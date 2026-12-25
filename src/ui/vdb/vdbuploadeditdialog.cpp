// 层：视图
#include "vdbuploadeditdialog.h"
#include "../paleotheme.h"
#include "vdbdatasettree.h"
#include "vdbwidgets.h"

#include <QComboBox>
#include <QDoubleValidator>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

namespace paleo::vdb {
namespace {

QString comboValue(const QComboBox *combo) {
  if (!combo) return {};
  const int idx = combo->currentIndex();
  if (idx >= 0 && combo->currentText() == combo->itemText(idx)) {
    const QVariant data = combo->itemData(idx);
    if (data.isValid()) return data.toString();
  }
  return combo->currentText().trimmed();
}

} // namespace

VdbUploadEditDialog::VdbUploadEditDialog(QWidget *parent) : QDialog(parent) {
  resize(480, 420);

  auto *root = new QVBoxLayout(this);
  root->setContentsMargins(PaleoTheme::tokens().spacingMd, PaleoTheme::tokens().spacingMd,
                           PaleoTheme::tokens().spacingMd, PaleoTheme::tokens().spacingMd);
  root->setSpacing(PaleoTheme::tokens().spacingSm);

  auto *form = new QFormLayout;
  form->setSpacing(PaleoTheme::tokens().spacingSm);

  m_displayName = new QLineEdit(this);
  m_displayName->setObjectName(QStringLiteral("vdbEditDisplayName"));
  m_objectType = new QComboBox(this);
  m_objectType->setObjectName(QStringLiteral("vdbEditObjectType"));

  m_objectName = new QComboBox(this);
  m_objectName->setObjectName(QStringLiteral("vdbEditObjectName"));
  m_objectName->setEditable(true);
  auto *objSearchBtn = new QPushButton(tr("搜索"), this);
  objSearchBtn->setAutoDefault(false);
  objSearchBtn->setDefault(false);
  auto *objRow = new QHBoxLayout;
  objRow->setContentsMargins(0, 0, 0, 0);
  objRow->setSpacing(PaleoTheme::tokens().spacingXs);
  objRow->addWidget(m_objectName, 1);
  objRow->addWidget(objSearchBtn);

  m_workArea = new QComboBox(this);
  m_workArea->setObjectName(QStringLiteral("vdbEditWorkArea"));
  m_workArea->setEditable(true);
  auto *waSearchBtn = new QPushButton(tr("搜索"), this);
  waSearchBtn->setAutoDefault(false);
  waSearchBtn->setDefault(false);
  auto *waRow = new QHBoxLayout;
  waRow->setContentsMargins(0, 0, 0, 0);
  waRow->setSpacing(PaleoTheme::tokens().spacingXs);
  waRow->addWidget(m_workArea, 1);
  waRow->addWidget(waSearchBtn);

  m_description = new QPlainTextEdit(this);
  m_description->setObjectName(QStringLiteral("vdbEditDescription"));
  m_description->setMaximumHeight(80);

  form->setObjectName(QStringLiteral("vdbEditForm"));
  form->addRow(tr("数据名称"), m_displayName);
  form->addRow(tr("对象类型"), m_objectType);
  form->addRow(tr("对象"), objRow);
  form->addRow(tr("工区"), waRow);
  form->addRow(tr("资源描述"), m_description);
  root->addLayout(form);

  m_strataGroup = new QGroupBox(tr("井分层参数"), this);
  auto *strataForm = new QFormLayout(m_strataGroup);
  strataForm->setSpacing(PaleoTheme::tokens().spacingXs);
  m_wellbore = new QLineEdit(m_strataGroup);
  m_wellbore->setObjectName(QStringLiteral("vdbEditWellbore"));
  m_bottomMd = new QLineEdit(m_strataGroup);
  m_bottomMd->setObjectName(QStringLiteral("vdbEditBottomMd"));
  m_bottomMd->setValidator(new QDoubleValidator(0.0, 99999.0, 2, m_bottomMd));
  m_bottomMd->setPlaceholderText(tr("留空保留原值或预填值"));
  m_strataLevel = new QComboBox(m_strataGroup);
  m_strataLevel->setObjectName(QStringLiteral("vdbEditStrataLevel"));
  m_strataLevel->setEditable(true);
  m_strataLevel->addItems({QStringLiteral("群"), QStringLiteral("组"), QStringLiteral("段"),
                           QStringLiteral("亚段"), QStringLiteral("砂组"), QStringLiteral("小层")});
  strataForm->addRow(tr("井筒名"), m_wellbore);
  strataForm->addRow(tr("层底 MD (m)"), m_bottomMd);
  strataForm->addRow(tr("地层级别"), m_strataLevel);
  root->addWidget(m_strataGroup);

  m_searchError = new QLabel(this);
  m_searchError->setObjectName(QStringLiteral("vdbEditSearchError"));
  m_searchError->setWordWrap(true);
  m_searchError->hide();
  PaleoTheme::applyThemedStyleSheet(m_searchError, [] {
    return QStringLiteral("QLabel { color: %1; }").arg(PaleoTheme::tokens().errorText.name().toUpper());
  });
  root->addWidget(m_searchError);

  root->addStretch(1);

  auto *buttons = new QHBoxLayout;
  buttons->setContentsMargins(0, 0, 0, 0);
  buttons->setSpacing(PaleoTheme::tokens().spacingSm);
  auto *cancel = new QPushButton(tr("取消"), this);
  cancel->setAutoDefault(false);
  cancel->setDefault(false);
  auto *ok = new QPushButton(tr("确定"), this);
  ok->setObjectName(QStringLiteral("vdbEditOkButton"));
  vdbMarkPrimaryButton(ok);
  buttons->addStretch(1);
  buttons->addWidget(cancel);
  buttons->addWidget(ok);
  root->addLayout(buttons);

  connect(objSearchBtn, &QPushButton::clicked, this, [this] {
    emit objectSearchRequested(comboValue(m_objectType), m_objectName->currentText().trimmed());
  });
  connect(waSearchBtn, &QPushButton::clicked, this, [this] {
    emit workAreaSearchRequested(m_workArea->currentText().trimmed());
  });
  connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
  connect(ok, &QPushButton::clicked, this, &QDialog::accept);
}

void VdbUploadEditDialog::setSingleItem(const VdbExchangeWorkflow::UploadItemInput &item,
                                        const QStringList &authorizedBots, const QVector<VdbChoice> &objects,
                                        const QVector<VdbChoice> &workAreas) {
  m_batch = false;
  setWindowTitle(tr("编辑数据信息"));
  if (auto *form = findChild<QFormLayout *>(QStringLiteral("vdbEditForm")))
    form->setRowVisible(m_displayName, true);
  else
    m_displayName->setVisible(true);
  m_displayName->setText(item.displayName);

  {
    const QSignalBlocker blocker(m_objectType);
    m_objectType->clear();
    m_objectType->addItem(tr("自动选择"), QString());
    for (const QString &bot : authorizedBots) m_objectType->addItem(vdbBotDisplayName(bot), bot);
    if (!item.objectType.isEmpty() && m_objectType->findData(item.objectType) < 0)
      m_objectType->addItem(vdbBotDisplayName(item.objectType), item.objectType);
    const int idx = m_objectType->findData(item.objectType);
    m_objectType->setCurrentIndex(idx >= 0 ? idx : 0);
  }

  populateComboChoices(m_objectName, objects, item.objectName.isEmpty() ? item.wellName : item.objectName);
  populateComboChoices(m_workArea, workAreas, item.workArea);
  m_description->setPlainText(item.description);

  const bool isStrata = item.dataset == QLatin1String("VDB_3");
  m_strataGroup->setVisible(isStrata);
  if (isStrata) {
    m_wellbore->setText(item.wellboreName);
    m_bottomMd->setText(item.hasBottomMd ? QString::number(item.bottomMd, 'f', 2) : QString());
    m_strataLevel->setCurrentText(item.strataLevel.isEmpty() ? QStringLiteral("组") : item.strataLevel);
  }
  resize(500, isStrata ? 440 : 300);
}

void VdbUploadEditDialog::setBatchItems(const QVector<VdbExchangeWorkflow::UploadItemInput> &items,
                                        const QStringList &authorizedBots, const QVector<VdbChoice> &objects,
                                        const QVector<VdbChoice> &workAreas) {
  m_batch = true;
  setWindowTitle(tr("批量编辑 (%1 条)").arg(items.size()));
  if (auto *form = findChild<QFormLayout *>(QStringLiteral("vdbEditForm")))
    form->setRowVisible(m_displayName, false);
  else
    m_displayName->setVisible(false);
  m_displayName->clear();

  {
    const QSignalBlocker blocker(m_objectType);
    m_objectType->clear();
    m_objectType->addItem(tr("保持原样"), QString());
    for (const QString &bot : authorizedBots) m_objectType->addItem(vdbBotDisplayName(bot), bot);
  }

  populateComboChoices(m_objectName, objects, QString());
  populateComboChoices(m_workArea, workAreas, QString());
  m_description->clear();
  m_description->setPlaceholderText(tr("留空保持各行原描述"));

  bool hasStrata = false;
  for (const auto &it : items)
    if (it.dataset == QLatin1String("VDB_3")) { hasStrata = true; break; }
  m_strataGroup->setVisible(hasStrata);
  m_wellbore->clear();
  m_wellbore->setPlaceholderText(tr("留空保持原井筒名"));
  m_bottomMd->clear();
  m_strataLevel->setCurrentText(QString());
  resize(500, hasStrata ? 420 : 280);
}

void VdbUploadEditDialog::populateComboChoices(QComboBox *combo, const QVector<VdbChoice> &choices,
                                               const QString &current) {
  const QSignalBlocker blocker(combo);
  combo->clear();
  if (m_batch) combo->addItem(QString(), QString());
  for (const VdbChoice &c : choices) {
    const QString val = !c.name.isEmpty() ? c.name : (!c.code.isEmpty() ? c.code : c.id);
    if (!val.isEmpty() && combo->findData(val) < 0) combo->addItem(val, val);
  }
  combo->setCurrentText(current);
}

void VdbUploadEditDialog::setObjects(const QVector<VdbChoice> &objects) {
  showError({});
  populateComboChoices(m_objectName, objects, m_objectName->currentText());
}

void VdbUploadEditDialog::setWorkAreas(const QVector<VdbChoice> &workAreas) {
  showError({});
  populateComboChoices(m_workArea, workAreas, m_workArea->currentText());
}

void VdbUploadEditDialog::showError(const QString &text) {
  if (!m_searchError) return;
  m_searchError->setText(text);
  m_searchError->setVisible(!text.isEmpty());
}

void VdbUploadEditDialog::applyTo(QVector<VdbExchangeWorkflow::UploadItemInput> &items, const QVector<int> &rows) const {
  const QString bot = comboValue(m_objectType);
  const QString obj = comboValue(m_objectName);
  const QString wa = comboValue(m_workArea);
  const QString desc = m_description->toPlainText().trimmed();
  const QString wb = m_wellbore->text().trimmed();
  const QString level = m_strataLevel->currentText().trimmed();
  bool okMd = false;
  const double mdVal = m_bottomMd->text().trimmed().toDouble(&okMd);

  for (const int row : rows) {
    if (row < 0 || row >= items.size()) continue;
    auto &item = items[row];
    if (!m_batch) {
      if (!m_displayName->text().trimmed().isEmpty()) item.displayName = m_displayName->text().trimmed();
      item.objectType = bot;
      item.objectName = obj;
      item.workArea = wa;
      item.description = desc;
      if (item.dataset == QLatin1String("VDB_3")) {
        item.wellboreName = wb;
        item.hasBottomMd = okMd;
        item.bottomMd = okMd ? mdVal : 0.0;
        if (!level.isEmpty()) item.strataLevel = level;
      }
    } else {
      if (!bot.isEmpty()) item.objectType = bot;
      if (!obj.isEmpty()) item.objectName = obj;
      if (!wa.isEmpty()) item.workArea = wa;
      if (!desc.isEmpty()) item.description = desc;
      if (item.dataset == QLatin1String("VDB_3")) {
        if (!wb.isEmpty()) item.wellboreName = wb;
        if (okMd) {
          item.hasBottomMd = true;
          item.bottomMd = mdVal;
        }
        if (!level.isEmpty()) item.strataLevel = level;
      }
    }
  }
}

} // namespace paleo::vdb
