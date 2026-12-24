// 层：视图
#include "editingtoolbar.h"
#include "../../qgis/faciespartitioneditor.h"
#include "../paleoicons.h"
#include <QAction>
#include <QActionGroup>
#include <QComboBox>
#include <QInputDialog>
#include <QMenu>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QToolBar>
#include <QToolButton>

void PaleoEditingToolbar::buildPartitionControls() {
  auto *menu = new QMenu(this); menu->setToolTipsVisible(true);
  mActionSplitFacies = menu->addAction(PaleoIcons::qgisTheme("mActionSplitFeatures.svg"), tr("分割所选相面"));
  mActionSplitFacies->setObjectName("actionSplitFacies"); mActionSplitFacies->setCheckable(true);
  mActionSplitFacies->setProperty("hint", tr("先选面，左键画分割线，右键完成；退格删上一点，Esc 结束；继承三级归属并同步共边"));
  mActionPaintFacies = menu->addAction(PaleoIcons::qgisTheme("mActionAddPolygon.svg"), tr("新建 / 覆盖相面"));
  mActionPaintFacies->setObjectName("actionPaintFacies"); mActionPaintFacies->setCheckable(true);
  mActionPaintFacies->setProperty("hint", tr("左键逐点绘制，右键闭合时确认微相。可提前选择目标微相，覆盖绘制会按已有范围裁切。"));
  mActionMergeFacies = menu->addAction(PaleoIcons::qgisTheme("mActionMergeFeatures.svg"), tr("合并所选相面"));
  mActionMergeFacies->setObjectName("actionMergeFacies");
  mActionMergeFacies->setProperty("hint", tr("合并相邻面；不同微相必须明确选择目标微相，所有来源与证据保留待复核"));
  connect(mActionMergeFacies, &QAction::triggered, this, &PaleoEditingToolbar::mergePartition);
  mActionFaciesOperations = new QAction(PaleoIcons::qgisTheme("mActionAddPolygon.svg"), tr("相面编辑"), this);
  mActionFaciesOperations->setObjectName("actionFaciesOperations"); mActionFaciesOperations->setMenu(menu);
  mActionFaciesOperations->setToolTip(tr("相面编辑：新建／覆盖相面、分割或合并所选相面"));
  mActionFaciesOperations->setWhatsThis(mActionFaciesOperations->toolTip());
  mPartitionButton = new QToolButton(mToolBar); mPartitionButton->setObjectName("partitionToolsButton");
  mPartitionButton->setDefaultAction(mActionFaciesOperations);
  mPartitionButton->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
  mPartitionButton->setMenu(menu); mPartitionButton->setPopupMode(QToolButton::InstantPopup);
  mToolBar->addWidget(mPartitionButton);
  mPartitionCode = new QComboBox(mToolBar); mPartitionCode->setObjectName("partitionFaciesCode");
  mPartitionCode->setMinimumContentsLength(14); mPartitionCode->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  mPartitionCode->setAccessibleName(tr("新建或合并后的目标微相")); mToolBar->addWidget(mPartitionCode);
  connect(mPartitionCode, &QComboBox::currentIndexChanged, this, [this] { updateActionStates(); });
}
void PaleoEditingToolbar::wireToolActions() {
  auto *group = new QActionGroup(this); group->setExclusive(true);
  for (auto *action : {mActionSelect, mActionAddPoint, mActionAddLine, mActionAddPolygon,
       mActionReshape, mActionMove, mActionSplitFeature, mActionAddRing,
       mActionDeleteFeatures, mActionVertexEdit, mActionSplitFacies, mActionPaintFacies}) {
    if (!action) continue;
    group->addAction(action);
    connect(action, &QAction::triggered, this, &PaleoEditingToolbar::onEditToolTriggered);
  }
}
void PaleoEditingToolbar::uncheckTools() {
  for (auto *action : {mActionSelect, mActionAddPoint, mActionAddLine, mActionAddPolygon,
       mActionReshape, mActionMove, mActionSplitFeature, mActionAddRing,
       mActionDeleteFeatures, mActionVertexEdit, mActionSplitFacies, mActionPaintFacies})
    if (action) action->setChecked(false);
}
void PaleoEditingToolbar::buildAdvancedGeometryActions() {
  auto addAct = [this](const QString &name, const QString &text,
                       const QString &hint, const QString &iconName) {
    auto *a = new QAction(PaleoIcons::qgisTheme(iconName), text, this);
    a->setObjectName(name);
    a->setProperty("hint", hint);
    a->setToolTip(hint);
    a->setCheckable(true);
    mToolBar->addAction(a);
    return a;
  };
  mActionSplitFeature = addAct(
      QStringLiteral("actionSplitFeature"), tr("分割"),
      tr("画线分割当前可编辑的线或面要素"),
      QStringLiteral("mActionSplitFeatures.svg"));
  mActionAddRing = addAct(
      QStringLiteral("actionAddRing"), tr("挖孔"),
      tr("在已有面要素内部绘制内环挖孔"),
      QStringLiteral("mActionAddRing.svg"));
}
void PaleoEditingToolbar::updateAdvancedGeometryActions(const QString &noEdit) {
  auto *target = currentLayer();
  const bool partition = FaciesPartitionEditor::isPartition(target);
  auto gate = [](QAction *a, const QString &why) {
    if (!a) return;
    a->setEnabled(why.isEmpty());
    a->setToolTip(why.isEmpty() ? a->property("hint").toString() : why);
    a->setStatusTip(a->toolTip());
  };
  const int geomKind = currentLayerGeometryKind(); // 0=Point, 1=Line, 2=Polygon
  const QString splitWhy = !noEdit.isEmpty() ? noEdit
      : partition ? tr("相面分区请使用「分割所选相面」以保持共边")
      : geomKind == 0 ? tr("分割仅适用于线或面图层")
      : QString();
  const QString ringWhy = !noEdit.isEmpty() ? noEdit
      : partition ? tr("相面分区须保持完整无缝覆盖，不支持挖孔")
      : geomKind != 2 ? tr("挖孔仅适用于面图层")
      : QString();
  gate(mActionSplitFeature, splitWhy);
  gate(mActionAddRing, ringWhy);
}
void PaleoEditingToolbar::updatePartitionControls(const QString &noEdit) {
  auto *layer = currentLayer();
  const bool partition = FaciesPartitionEditor::isPartition(layer);
  const auto rows = FaciesPartitionEditor::choices(layer);
  const auto identity = FaciesPartitionEditor::layerKey(layer);
  if (mPartitionCode->property("schema").toList() != rows || mPartitionCode->property("layer").toString() != identity) {
    const QSignalBlocker blocked(mPartitionCode);
    mPartitionCode->clear(); mPartitionCode->addItem(tr("选择目标微相（合并可保留原类）"), 0);
    for (const auto &value : rows) { const auto row = value.toMap();
      mPartitionCode->addItem(row.value("name").toString(), row.value("code"));
      mPartitionCode->setItemData(mPartitionCode->count() - 1, row.value("name"), Qt::ToolTipRole); }
    mPartitionCode->setProperty("schema", rows); mPartitionCode->setProperty("layer", identity);
  }
  const auto reason = !noEdit.isEmpty() ? noEdit : !partition ? tr("请选择相面工作副本") : QString();
  mPartitionButton->setEnabled(reason.isEmpty()); mPartitionButton->setToolTip(reason.isEmpty() ? tr("保持三级归属与完整覆盖的相面编辑") : reason);
  mActionFaciesOperations->setEnabled(reason.isEmpty()); mActionFaciesOperations->setToolTip(mPartitionButton->toolTip());
  mPartitionCode->setVisible(partition); mPartitionCode->setEnabled(reason.isEmpty());
  mPartitionCode->setToolTip(reason.isEmpty() ? tr("相 → 亚相 → 微相；新建面须选择目标，分割直接继承原类") : reason);
  const auto gate = [](QAction *a, const QString &why) { a->setEnabled(why.isEmpty());
    a->setToolTip(why.isEmpty() ? a->property("hint").toString() : why); a->setStatusTip(a->toolTip()); };
  gate(mActionSplitFacies, !reason.isEmpty() ? reason : FaciesPartitionEditor::selectionSize(layer) == 0 ? tr("请先选择需要分割的相面") : QString());
  gate(mActionPaintFacies, !reason.isEmpty() ? reason : rows.isEmpty() ? tr("请先设置微相分类") : QString());
  gate(mActionMergeFacies, !reason.isEmpty() ? reason : FaciesPartitionEditor::selectionSize(layer) < 2 ? tr("请至少选择两个相邻相面") : QString());
  if (partition) {
    for (auto *action : {mActionMove, mActionReshape, mActionDeleteFeatures})
      gate(action, tr("相图须保持完整分区；请用共边节点、分割、覆盖绘制或合并编辑"));
    gate(mActionCrossLayerTopo, tr("三级相面的拓扑校验限于当前工作副本，跨层编辑仅适用于普通图层"));
    mActionAddPolygon->setToolTip(mActionPaintFacies->toolTip());
    mActionAddPolygon->setStatusTip(mActionPaintFacies->toolTip());
    mActionAddPolygon->setEnabled(mActionPaintFacies->isEnabled());
  }
}

int PaleoEditingToolbar::choosePaintCode() {
  if (!mPartitionCode->isEnabled()) return 0;
  const int selected = mPartitionCode->currentData().toInt();
  if (selected) return selected;
  const QPointer<QComboBox> combo(mPartitionCode);
  const auto layer = combo->property("layer");
  const auto schema = combo->property("schema");
  QStringList names;
  for (int i = 1; i < combo->count(); ++i)
    names << combo->itemText(i);
  if (names.isEmpty()) return 0;
  bool accepted = false;
  const auto name = QInputDialog::getItem(window(), tr("选择相面微相"), tr("这个相面属于哪个微相？"),
                                          names, 0, false, &accepted);
  if (!accepted || !combo || !combo->isEnabled() || combo->property("layer") != layer ||
      combo->property("schema") != schema)
    return 0;
  const int index = combo->findText(name);
  if (index <= 0) return 0;
  const int code = combo->itemData(index).toInt();
  combo->setCurrentIndex(index);
  return code;
}

void PaleoEditingToolbar::mergePartition() {
  if (!mActionMergeFacies->isEnabled() || !allowMutation() || !startEditing()) return;
  auto *layer = currentLayer(); QString error;
  if (!FaciesPartitionEditor::merge(layer, mPartitionCode->currentData().toInt(), &error)) emit editRefused(error);
  else { installTool(nullptr); uncheckTools(); emit featureEdited(FaciesPartitionEditor::layerKey(layer)); }
  updateActionStates();
}

bool PaleoEditingToolbar::allowMutation() {
  if (!mMutationGuard || mMutationGuard(currentLayer())) return true;
  installTool(nullptr);
  uncheckTools();
  return false;
}

void PaleoEditingToolbar::bindStatusMessages(QStatusBar *status) {
  mUndoStatus = status;
  if (!status) return;
  connect(this, &PaleoEditingToolbar::editRefused, status, [status](const QString &reason) {
    status->showMessage(reason, 8000);
  });
  connect(this, &PaleoEditingToolbar::featureEdited, status, [status] { status->clearMessage(); });
}
