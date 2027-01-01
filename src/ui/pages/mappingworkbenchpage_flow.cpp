// 层：视图
#include "../windowsizing_internal.h"
#include "../../workflow/mappingworkbench.h"
#include "../common/layouthelpers.h"
#include "../paleotheme_tokens.h"
#include "mappingeditbasis.h"
#include "mappingworkbenchpage.h"
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

void MappingWorkbenchPage::buildComposeAdvanced(QWidget *body, QVBoxLayout *root) {
  auto *group = new QGroupBox(body);
  group->setObjectName("mappingComposeAdvanced");
  auto *outer = new QVBoxLayout(group);
  auto *toggle = new QToolButton(group);
  toggle->setObjectName("mappingComposeToggle");
  toggle->setText(tr("可选 · 多证据综合计算与重算"));
  toggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  toggle->setArrowType(Qt::RightArrow);
  toggle->setCheckable(true);
  outer->addWidget(toggle);
  auto *content = new QWidget(group);
  outer->addWidget(content);
  auto *layout = new QVBoxLayout(content);
  layout->setContentsMargins(0, 0, 0, 0);
  connect(toggle, &QToolButton::toggled, content, [content, toggle](bool expanded) {
    content->setVisible(expanded);
    toggle->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
  });
  auto *hint = new QLabel(tr("需要计算初始相图时，勾选本层位输入；按列表顺序采用有效相值。"
                             "已有基础相图可直接建立工作副本，进行人工编制。"),
                          group);
  hint->setWordWrap(true);
  layout->addWidget(hint);
  m_inputs = new QListWidget(group);
  m_inputs->setObjectName("workbenchInputs");
  m_inputs->setMinimumHeight(paleo::ui_detail::lineRows(m_inputs, 4)); // R6 #836：行高口径，不钉死
  m_inputs->setAccessibleName(tr("编图输入，按空格勾选"));
  layout->addWidget(m_inputs, 1);
  auto *order = new QHBoxLayout;
  order->setContentsMargins(0, 0, 0, 0);
  order->setSpacing(PaleoTheme::tokens().spacingXs);
  for (bool up : {true, false}) {
    auto *b = new QPushButton(up ? tr("上移优先级") : tr("下移优先级"), group);
    b->setObjectName(up ? "workbenchMoveUp" : "workbenchMoveDown");
    paleo::ui::compactButton(b);
    order->addWidget(b);
    connect(b, &QPushButton::clicked, this, [this, up] {
      const int i = m_inputs->currentRow(), j = i + (up ? -1 : 1);
      if (i < 0 || j < 0 || j >= m_inputs->count())
        return;
      auto *item = m_inputs->takeItem(i);
      m_inputs->insertItem(j, item);
      m_inputs->setCurrentItem(item);
    });
  }
  order->addStretch(1);
  layout->addLayout(order);
  m_thresholds = new QLineEdit(group);
  m_thresholds->setAccessibleName(tr("单因素分相阈值"));
  m_thresholds->setPlaceholderText(tr("例如 10, 25（3 类相）"));
  auto *form = new QFormLayout;
  paleo::ui::configureFormLayout(form, true);
  form->addRow(tr("单因素分相阈值"), m_thresholds);
  layout->addLayout(form);
  auto *note = new QLabel(tr("不同量纲的单因素请分别分相；相栅格和相点不使用阈值。"), group);
  note->setWordWrap(true);
  layout->addWidget(note);
  QVector<QPushButton *> composeButtons;
  for (const auto &entry : {qMakePair(QString("compose"), tr("生成综合相图与相面")),
                            qMakePair(QString("references"), tr("在参考面板中显示勾选输入")),
                            qMakePair(QString("impactAnalysis"), tr("分析所选输入的版本变化影响")),
                            qMakePair(QString("recompute"), tr("按最近影响报告受控重算")),
                            qMakePair(QString("compareRecompute"), tr("对比重算成果与旧版本"))}) {
    auto *button = new QPushButton(entry.second, group);
    button->setObjectName("workbench." + entry.first);
    composeButtons.append(button);
    connect(button, &QPushButton::clicked, this, [this, action = entry.first] { issue(action); });
  }
  layout->addLayout(paleo::ui::makeCompactActionRow({composeButtons[0], composeButtons[1]}));
  layout->addLayout(paleo::ui::makeCompactActionRow({composeButtons[2], composeButtons[3]}));
  layout->addLayout(paleo::ui::makeCompactActionRow({composeButtons[4]}));
  content->setVisible(false);
  root->addWidget(group);
}

void MappingWorkbenchPage::buildDeliveryStep(QWidget *body, QVBoxLayout *layout) {
  auto *group = new QGroupBox(tr("3 · 检查、保存与输出"), body);
  auto *flow = new QVBoxLayout(group);
  auto *hint = new QLabel(tr("相、亚相、微相共用一套相面分区。先检查并保存新版本，再导出（无需等待解释生成）。"
                             "显示层级可按图层固定，也可锁定选中相面；导出图例沿用实际显示。"),
                          group);
  hint->setWordWrap(true);
  flow->addWidget(hint);
  QVector<QPushButton *> deliveryButtons;
  for (const auto &entry : {qMakePair(QString("checkTopology"), tr("检查三级相面拓扑")),
                            qMakePair(QString("save"), tr("保存编辑及图件新版本")),
                            qMakePair(QString("exportVector"), tr("导出矢量与证据…")),
                            qMakePair(QString("exportMap"), tr("输出地图（PDF / PNG / SVG）…"))}) {
    auto *button = new QPushButton(entry.second, group);
    button->setObjectName("workbench." + entry.first);
    deliveryButtons.append(button);
    connect(button, &QPushButton::clicked, this, [this, action = entry.first] { issue(action); });
    if (entry.first == "save") {
      const auto refreshSave = [this, button, title = entry.second] {
        const auto stage = m_workbench->pendingEditSave(selectedLayer());
        button->setText(stage == MappingWorkbench::EditSaveStage::WellSync ? tr("重试井属性同步")
            : stage == MappingWorkbench::EditSaveStage::Registration ? tr("重试登记当前工作副本") : title);
      };
      connect(m_results, &QTreeWidget::currentItemChanged, button, refreshSave);
      connect(m_workbench, &MappingWorkbench::displayChanged, button, refreshSave);
      continue;
    }
    const auto refresh = [this, button, action = entry.first] {
      const auto id = selectedLayer();
      const auto version = m_workbench->versionForLayer(id);
      const bool topology = action == "checkTopology";
      const bool allowed =
          !id.isEmpty() && (topology ? m_workbench->isFaciesPolygon(id)
                                     : !version.id.isEmpty() && !m_workbench->hasUnpublishedEdits(id));
      button->setEnabled(allowed);
      button->setToolTip(allowed
                             ? (action == "exportVector" ? tr("GPKG / SHP / GeoJSON，包含三级分类及解释证据")
                                                         : button->text())
                         : topology ? tr("请选择三级相面图件")
                                    : tr("请选择图件并保存当前编辑及新版本"));
    };
    connect(m_results, &QTreeWidget::currentItemChanged, button, refresh);
    connect(m_workbench, &MappingWorkbench::changed, button, refresh);
    connect(m_workbench, &MappingWorkbench::displayChanged, button, refresh);
    connect(m_workbench, &MappingWorkbench::faciesEdited, button, refresh);
    refresh();
  }
  flow->addLayout(paleo::ui::makeCompactActionRow({deliveryButtons[0], deliveryButtons[1]}));
  flow->addLayout(paleo::ui::makeCompactActionRow({deliveryButtons[2], deliveryButtons[3]}));
  layout->addWidget(group);
  auto *basis = new MappingEditBasis(m_workbench, body);
  layout->addWidget(basis);
  connect(this, &MappingWorkbenchPage::horizonChanged, basis, &MappingEditBasis::setHorizon);
  connect(this, &MappingWorkbenchPage::targetLayerChanged, this, &MappingWorkbenchPage::syncEditBasisTarget);
  connect(basis, &MappingEditBasis::commandRequested, this, &MappingWorkbenchPage::commandRequested);
}

void MappingWorkbenchPage::syncEditBasisTarget() {
  auto *basis = findChild<MappingEditBasis *>();
  if (!basis) return;
  const auto id = selectedLayer();
  const auto selected = m_workbench->selectedFeatures(id);
  const auto uid = selected.size() == 1 && nativeSelectionMatchesEvidence()
      ? m_evidenceSnapshot.value("feature_uid").toString() : QString();
  basis->setTarget(id, uid);
}

void MappingWorkbenchPage::setEvidenceSnapshot(const QVariantMap &snapshot) {
  m_evidenceSnapshotOwned = true;
  m_evidenceSnapshot = snapshot;
  syncEditBasisTarget();
  updateState();
}
