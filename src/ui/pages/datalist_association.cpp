// 层：视图
#include "datalist.h"
#include "../paleotheme_tokens.h"
#include "../../workflow/assetassociation.h"
#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include "../common/layouthelpers.h"
#include "../paleodialog.h"
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include "ui/common/screenfit.h" // R7 #887：默认尺寸按所在屏收紧

void DataListPanel::editAssociationForSelection() {
  const auto selected = currentAssetSelection();
  if (!m_ctx.valid() || selected.size() != 1) return;
  const auto assetId = *selected.begin();
  const QPointer<DataCatalog> cat = m_ctx.cat;
  const auto sequence = cat->mutationSeq();
  const auto project = cat->catalogPath();
  auto *dialog = new PaleoDialog(this);
  dialog->setObjectName("assetAssociationEditor");
  dialog->setHeaderTitle(tr("调整资料归属"));
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  auto *layout = dialog->contentLayout();
  auto *file = new QLabel(tr("文件：%1").arg(cat->assetById(assetId).displayName), dialog);
  file->setWordWrap(true); layout->addWidget(file);
  auto *form = new QFormLayout;
  paleo::ui::configureFormLayout(form);
  auto *operation = new QComboBox(dialog); operation->setObjectName("associationOperation");
  operation->addItems({tr("添加补充资料"), tr("替换此用途的主文件"), tr("更改已有归属或用途")});
  form->addRow(tr("操作"), operation);
  auto *source = new QComboBox(dialog); source->setObjectName("associationSource");
  const auto links = cat->links();
  for (int i = 0; i < links.size(); ++i) {
    const auto &link = links[i];
    if (link.assetId != assetId) continue;
    const auto entity = cat->entityById(link.entityId);
    QString purpose = link.role;
    for (const auto &entry : cat->roleRegistry().forEntity(link.entityType))
      if (entry.role == link.role) purpose = entry.display;
    source->addItem(tr("%1 · %2%3").arg(link.unresolved ? tr("待关联") : entity.name,
        purpose, link.isPrimary ? tr(" · 主文件") : QString()), i);
  }
  source->setPlaceholderText(tr("此文件尚无关联"));
  source->setEnabled(false);
  form->addRow(tr("原关联"), source);
  auto *target = new QComboBox(dialog); target->setObjectName("associationTarget");
  target->addItem(tr("选择井或地震测区"), QString());
  for (const auto &entity : cat->entities())
    if ((entity.entityType == "well" || entity.entityType == "seismic_survey") && !m_recycle.isRemoved(entity.id))
      target->addItem(tr("%1 · %2").arg(entity.entityType == "well" ? tr("井") : tr("地震测区"),
          m_entityOv.displayName(entity)), entity.id);
  target->setEditable(true); target->setInsertPolicy(QComboBox::NoInsert);
  target->completer()->setCaseSensitivity(Qt::CaseInsensitive);
  target->completer()->setFilterMode(Qt::MatchContains);
  form->addRow(tr("归属对象"), target);
  auto *role = new QComboBox(dialog); role->setObjectName("associationRole");
  form->addRow(tr("资料用途"), role);
  auto *primary = new QCheckBox(tr("作为此用途的主文件"), dialog);
  primary->setObjectName("associationPrimary"); primary->setEnabled(false);
  form->addRow(QString(), primary);
  layout->addLayout(form);
  auto *hint = new QLabel(dialog); hint->setObjectName("associationHint"); hint->setWordWrap(true);
  layout->addWidget(hint);
  auto *error = new QLabel(dialog); error->setObjectName("associationError"); error->setWordWrap(true);
  layout->addWidget(error);
  // 既有测试经 findChild<QDialogButtonBox *>() 取「保存关联」，保留按钮盒并托管到底座页脚。
  dialog->setAcceptButton(QString());
  dialog->setRejectButton(QString());
  // 隐藏的底座按钮不得再充当默认按钮，避免回车绕过按钮盒上的校验槽。
  if (auto *hiddenAccept = dialog->acceptButton()) { hiddenAccept->setDefault(false); hiddenAccept->setAutoDefault(false); }
  if (auto *hiddenReject = dialog->rejectButton()) { hiddenReject->setDefault(false); hiddenReject->setAutoDefault(false); }
  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, dialog);
  buttons->button(QDialogButtonBox::Save)->setText(tr("保存关联"));
  buttons->button(QDialogButtonBox::Cancel)->setText(tr("取消"));
  dialog->addFooterWidget(buttons);
  const auto updateRoles = [cat, target, role](const QString &preferredRole, bool allowFallbackFirst) {
    if (!cat) return;
    role->clear();
    for (const auto &entry : cat->roleRegistry().forEntity(cat->entityById(target->currentData().toString()).entityType))
      role->addItem(entry.display, entry.role);
    int index = preferredRole.isEmpty() ? -1 : role->findData(preferredRole);
    if (index < 0 && allowFallbackFirst && role->count() > 0) index = 0;
    role->setCurrentIndex(index);
  };
  const auto update = [cat, target, role, operation, source, primary, hint, buttons] {
    const bool changeExisting = operation->currentIndex() == 2;
    source->setEnabled(changeExisting);
    source->setToolTip(changeExisting ? tr("选择要更改的那一条已有关联")
                                       : tr("只有「更改已有归属或用途」才选择原关联"));
    primary->setEnabled(changeExisting);
    primary->setToolTip(changeExisting ? tr("勾选后，这条关联成为该用途的主文件")
                                        : tr("添加或替换会自动决定主文件，不能在这里改"));
    if (!changeExisting)
      primary->setChecked(operation->currentIndex() == 1);
    hint->setText(operation->currentIndex() == 0
      ? tr("将文件加入所选用途；已有主文件保持生效。尚无主文件时，首份资料自动成为主文件。")
      : operation->currentIndex() == 1
        ? tr("此文件成为所选用途的主文件，原主文件保留为补充资料。原始文件和历史版本均保留。")
        : tr("只更改上方选中的一条关联，其他井、测区及用途的关联保持不变。"));
    auto *save = buttons->button(QDialogButtonBox::Save);
    QString why;
    if (!cat)
      why = tr("工程目录不可用");
    else if (target->currentData().toString().isEmpty() ||
             target->currentText() != target->itemText(target->currentIndex()))
      why = tr("请从列表中选择井或地震测区");
    else if (role->count() <= 0)
      why = tr("所选对象没有可用的资料用途");
    else if (role->currentIndex() < 0)
      why = tr("请选择与目标对象匹配的资料用途");
    else if (changeExisting && source->count() <= 0)
      why = tr("此文件还没有可更改的原关联");
    save->setEnabled(why.isEmpty());
    save->setToolTip(why.isEmpty() ? tr("保存这条资料归属") : why);
  };
  connect(target, &QComboBox::currentIndexChanged, dialog, [role, updateRoles, update] {
    updateRoles(role->currentData().toString(), false);
    update();
  });
  connect(target, &QComboBox::editTextChanged, dialog, [update] { update(); });
  connect(operation, &QComboBox::currentIndexChanged, dialog, [update] { update(); });
  connect(source, &QComboBox::currentIndexChanged, dialog, [source, target, primary, links, updateRoles, update] {
    const int row = source->currentIndex() < 0 ? -1 : source->currentData().toInt();
    if (row < 0 || row >= links.size()) return;
    target->setCurrentIndex(qMax(0, target->findData(links[row].entityId)));
    primary->setChecked(links[row].isPrimary);
    updateRoles(links[row].role, false);
    update();
  });
  connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
  connect(buttons, &QDialogButtonBox::accepted, dialog,
      [this, cat, sequence, project, assetId, operation, source, target, role, primary, error, dialog] {
    if (!cat || cat != m_ctx.cat || cat->catalogPath() != project) { error->setText(tr("工程已切换，请关闭此编辑器后重试")); return; }
    paleo::assetassociation::Change change{assetId, target->currentData().toString(), role->currentData().toString(),
      sequence, operation->currentIndex() == 2 ? source->currentData().toInt() : -1, primary->isChecked()};
    if (m_recycle.isRemoved(assetId) || m_recycle.isRemoved(change.entityId)) {
      error->setText(tr("文件或目标对象已移入回收清单，请重新选择")); return;
    }
    QString message;
    if (!paleo::assetassociation::apply(cat, change, &message)) { error->setText(message); return; }
    if (m_opStack && cat->mutationSeq() != sequence) m_opStack->clear(); // 旧命令保留的是更改前的关联身份。
    if (m_history) m_history->push(tr("调整资料归属：%1 → %2 · %3").arg(assetId, target->currentText(), role->currentText()));
    refreshAssetTable(); emit entityRefreshRequested(); emit assetAssociationChanged(assetId);
    emit statusMessage(tr("已更新资料归属，井与地震资料视图将同步刷新"));
    dialog->accept();
  });
  operation->setCurrentIndex(source->count() ? 2 : 0);
  if (source->count()) {
    const auto &link = links[source->currentData().toInt()];
    target->setCurrentIndex(qMax(0, target->findData(link.entityId)));
    primary->setChecked(link.isPrimary);
  }
  const int initialRow = source->currentIndex() < 0 ? -1 : source->currentData().toInt();
  const QString initialRole = initialRow >= 0 && initialRow < links.size() ? links[initialRow].role : QString();
  updateRoles(initialRole, true);
  update(); dialog->setPreferredSize(560, 400); dialog->show();
}
