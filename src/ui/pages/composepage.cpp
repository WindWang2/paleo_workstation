// 层：视图
#include "composepage.h"

#include "pageshared.h"

#include "../paleotheme.h" // DESIGN.md token 出口：胶囊样式

#include "../../workflow/workflows.h"    // signal names
#include "../../workflow/boundarysemantics.h" // C2：相界地质语义类型词表（单类型首发）
#include "../../domain/singlefactorrequest.h" // 制图工作场不进融合清单
#include "analysispagehorizon.h"
#include "../../qgis/layervocabulary.h"
#include "../../qgis/qgislayerservice.h" // declared() — forward-declares Qgs*, none included
#include "../../metadata/layermanifest.h" // LayerDeclaration fields

#include <QAbstractItemModel>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>

using namespace paleo::pagesinternal;

namespace
{
  // m2(C)：相属性编辑目标层（动态属性存态——页面类按惯例不持数据成员）。
  constexpr const char kFaciesTargetProp[] = "paleo.page.faciesTarget";
  // 编图上下文层位（壳在 activeHorizonChanged 时喂——与 setThicknessHorizon
  // 同源）。空串 = 未喂/未选，清单按旧语义不滤；非空时因子表/相栅格下拉/
  // 相属性目标都只收本层位声明——跨层位选进 T1 产物或把属性写错层位都是
  // 实缺陷（工作流侧另有同名守卫兜底，这里是交互层收敛）。
  constexpr const char kComposeHorizonProp[] = "paleo.page.composeHorizon";

  bool horizonMatches(const LayerDeclaration &d, const QString &horizon)
  {
    return horizon.isEmpty() || d.horizon.isEmpty() || d.horizon == horizon;
  }

  bool isRaster(const LayerDeclaration &d)
  {
    return d.type.compare(QLatin1String("raster"), Qt::CaseInsensitive) == 0;
  }

  void applyProjectGateState(QPushButton *button, bool enabled, const QString &reason)
  {
    if (!button)
      return;
    if (enabled)
    {
      button->setEnabled(true);
      if (button->property("paleoGateSavedTip").isValid())
      {
        button->setToolTip(button->property("paleoGateSavedTip").toString());
        button->setProperty("paleoGateSavedTip", QVariant());
      }
      return;
    }
    if (!button->property("paleoGateSavedTip").isValid())
      button->setProperty("paleoGateSavedTip", button->toolTip());
    button->setEnabled(false);
    button->setToolTip(reason);
  }
  bool inGroup(const LayerDeclaration &d, const char *group)
  {
    return d.group == QLatin1String(group) ||
           d.group.startsWith(QLatin1String(group) + QLatin1Char('/'));
  }
  // finding-121：整表重建前按 UserRole(layerId) 快照已勾选项，重建后恢复——
  // layerDeclared 触发的重建不再静默清空融合清单/参考图的用户勾选态（与栅格
  // 下拉的 previous 恢复同法）。只需记 Checked 项（重建默认全 Unchecked）。
  QSet<QString> checkedLayerIds(QListWidget *list)
  {
    QSet<QString> out;
    if (!list)
      return out;
    for (int i = 0; i < list->count(); ++i)
      if (list->item(i)->checkState() == Qt::Checked)
        out.insert(list->item(i)->data(Qt::UserRole).toString());
    return out;
  }

  void bindFuseGate(QListWidget *list, QPushButton *fuse)
  {
    const auto update = [listObject = QPointer<QObject>(list), fuse] {
      // The internal model can reset after QListWidget's derived destructor.
      auto *factorList = qobject_cast<QListWidget *>(listObject.data());
      if (!factorList)
        return;
      bool canFuse = false;
      for (int i = 0; i < factorList->count() && !canFuse; ++i)
        canFuse = factorList->item(i)->checkState() == Qt::Checked;
      fuse->setEnabled(canFuse);
      if (factorList->count() == 0)
        fuse->setToolTip(ComposePage::tr("还没有单因素图层 — 先在单因素图页生成"));
      else if (!canFuse)
        fuse->setToolTip(ComposePage::tr("先在列表勾选要融合的单因素图层"));
      else
        fuse->setToolTip(QString());
    };
    const auto *model = list->model();
    QObject::connect(model, &QAbstractItemModel::rowsInserted, fuse, update);
    QObject::connect(model, &QAbstractItemModel::rowsRemoved, fuse, update);
    QObject::connect(model, &QAbstractItemModel::modelReset, fuse, update);
    QObject::connect(model, &QAbstractItemModel::dataChanged, fuse,
                     [update](const QModelIndex &, const QModelIndex &, const QVector<int> &roles) {
      if (roles.isEmpty() || roles.contains(Qt::CheckStateRole))
        update();
    });
    update();
  }
} // namespace

// 层：视图
// ---------------------------------------------------------------------------
// ComposePage — ③综合编图
// ---------------------------------------------------------------------------
void ComposePage::showStatus(const QString &message)
{
  if (auto *status = findChild<QLabel *>(QStringLiteral("statusLabel")))
    status->setText(message);
}

void ComposePage::setOutputToolsEnabled(bool enabled, const QString &reason)
{
  m_outputGateOpen = enabled;
  m_outputGateReason = reason;
  for (const char *name : {"saveVersionButton", "exportPdfButton", "openDesignerButton"})
    applyProjectGateState(findChild<QPushButton *>(QLatin1String(name)), enabled, reason);
  // 闸门重开不得越过进行中的保存/发布 busy 门。
  if (enabled && property("paleo.snapshotBusy").toBool())
    if (auto *save = child<QPushButton>(this, "saveVersionButton")) {
      save->setEnabled(false);
      save->setToolTip(tr("保存或发布任务运行中，请等待或取消"));
    }
}

void ComposePage::requestPdfExport()
{
  emit exportPdfRequested();
}

void ComposePage::appendPublishAdvisory(const QString &message)
{
  if (message.isEmpty())
    return;
  if (auto *button = findChild<QPushButton *>(QStringLiteral("publishButton"))) {
    const QString current = button->toolTip();
    button->setToolTip(current.isEmpty() ? message : current + QLatin1Char('\n') + message);
  }
}

ComposePage::ComposePage(CompositionWorkflow *wf, QgisLayerService *layers, QWidget *parent)
  : QWidget(parent)
{
  bindTrackedProperty(this, kLayersProp, layers);

  auto *scroll = new QScrollArea(this);
  scroll->setObjectName(QStringLiteral("composePageScroll"));
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  auto *content = new QWidget(scroll);
  content->setObjectName(QStringLiteral("composePageBody"));
  auto *lay = panelLayout(content);
  scroll->setWidget(content);
  auto *outer = new QVBoxLayout(this);
  outer->setContentsMargins(0, 0, 0, 0);
  outer->addWidget(scroll);

  // ---- wave/mapping-pipeline 阶段C+E：D61 编图链 / 导出 / 版本按钮块 ----
  auto *cap = caption(tr("编图链（等时差 × 层间速度 → 等厚图）"), this); cap->setWordWrap(true); lay->addWidget(cap);
  // D8 厚度触发：命名「生成 <层位> 等厚图」，未选层位禁用并写原因；使能态
  // 由壳经 setThicknessHorizon 跟 activeHorizon 联动。
  // 本页主路径 = 生成等厚图（primary）；导出/版面/版本/发布是次要动作，
  // 归并为两行工具排，不再五个全宽 CTA 平铺。
  auto *chain = new QPushButton(tr("生成等厚图"), this);
  chain->setObjectName(QStringLiteral("thicknessChainButton"));
  chain->setEnabled(false);
  chain->setToolTip(tr("先在顶部层位 chip 选择层位"));
  chain->setAccessibleName(tr("生成等厚图"));
  connect(chain, &QPushButton::clicked, this, [this] { emit thicknessChainRequested(); });
  markPrimaryButton(chain);
  lay->addWidget(chain);

  auto *exportPdf = new QPushButton(tr("导出地质图…"), this);
  exportPdf->setObjectName(QStringLiteral("exportPdfButton"));
  exportPdf->setAccessibleName(tr("导出地质图…"));
  connect(exportPdf, &QPushButton::clicked, this, [this] { emit exportPdfRequested(); });

  // m2(C)：在布局设计器中打开本页版面（导出用的同一主题版面）。
  auto *openDesigner = new QPushButton(tr("在布局设计器中打开"), this);
  openDesigner->setObjectName(QStringLiteral("openDesignerButton"));
  openDesigner->setAccessibleName(tr("在布局设计器中打开"));
  connect(openDesigner, &QPushButton::clicked, this,
          [this] { emit layoutDesignerRequested(); });

  auto *saveVersion = new QPushButton(tr("保存版本"), this);
  saveVersion->setObjectName(QStringLiteral("saveVersionButton"));
  saveVersion->setAccessibleName(tr("保存版本"));
  connect(saveVersion, &QPushButton::clicked, this, [this] { emit saveVersionRequested(); });

  auto *publish = new QPushButton(tr("发布"), this);
  publish->setObjectName(QStringLiteral("publishButton"));
  publish->setAccessibleName(tr("发布"));
  publish->setEnabled(false); // 发布门：PDF 能导出之后再暴露（shell 开闸）
  publish->setToolTip(tr("导出 PDF 后再保存")); // 门控原因（阶段E：PDF 先行）
  connect(publish, &QPushButton::clicked, this, [this] { emit publishRequested(); });

  auto *toolRow1 = new QHBoxLayout();
  toolRow1->setSpacing(PaleoTheme::tokens().spacingXs); // xs
  toolRow1->addWidget(exportPdf, 1);
  toolRow1->addWidget(openDesigner, 1);
  lay->addLayout(toolRow1);
  auto *toolRow2 = new QHBoxLayout();
  toolRow2->setSpacing(PaleoTheme::tokens().spacingXs);
  toolRow2->addWidget(saveVersion, 1);
  toolRow2->addWidget(publish, 1);
  lay->addLayout(toolRow2);
  auto *cancelSnapshot = new QPushButton(tr("取消快照任务"), this);
  cancelSnapshot->setObjectName("cancelSnapshotButton"); cancelSnapshot->setEnabled(false);
  cancelSnapshot->setToolTip(tr("当前没有保存或发布任务"));
  connect(cancelSnapshot, &QPushButton::clicked, this, &ComposePage::cancelSnapshotRequested);
  lay->addWidget(cancelSnapshot);

  // 版本状态标注（已发布 / 编辑中 / 无版本），跟着 shell 的发布门刷新走。
  auto *publishState = new QLabel(this);
  publishState->setObjectName(QStringLiteral("publishStateLabel"));
  publishState->setAccessibleName(tr("版本发布状态"));
  publishState->setWordWrap(true);
  lay->addWidget(publishState);
  lay->addSpacing(PaleoTheme::tokens().spacingMd); // spacing.md between groups

  // ---- 方向 25 M6：版面库（工程内的版面名单，设计器非孤岛入口）----------
  lay->addWidget(caption(tr("版面库"), this));
  m_layoutList = new QListWidget(this);
  m_layoutList->setObjectName(QStringLiteral("layoutLibraryList"));
  m_layoutList->setAccessibleName(tr("版面名单"));
  m_layoutList->setSelectionMode(QAbstractItemView::SingleSelection);
  lay->addWidget(m_layoutList, 1);

  auto *openLayout = new QPushButton(tr("在设计器中打开"), this);
  openLayout->setObjectName(QStringLiteral("openLayoutButton"));
  openLayout->setAccessibleName(tr("在设计器中打开"));
  connect(openLayout, &QPushButton::clicked, this, [this] {
    if (auto *item = m_layoutList->currentItem()) emit layoutOpenRequested(item->text());
    else showStatus(m_layoutList->count() ? tr("请先在版面库中选择一个版面") : tr("版面库是空的，没有可打开的版面"));
  });
  auto *deleteLayout = new QPushButton(tr("删除版面"), this);
  deleteLayout->setObjectName(QStringLiteral("deleteLayoutButton"));
  deleteLayout->setAccessibleName(tr("删除版面"));
  connect(deleteLayout, &QPushButton::clicked, this, [this] {
    if (auto *item = m_layoutList->currentItem()) emit layoutDeleteRequested(item->text());
    else showStatus(m_layoutList->count() ? tr("请先在版面库中选择一个版面") : tr("版面库是空的，没有可删除的版面"));
  });
  auto *batchExport = new QPushButton(tr("批量出图（按层位组）"), this);
  batchExport->setObjectName(QStringLiteral("batchFigureExportButton"));
  batchExport->setAccessibleName(tr("批量出图"));
  batchExport->setToolTip(tr("按选定的地震界限批量导出图件。"));
  connect(batchExport, &QPushButton::clicked, this,
          [this] { emit batchFigureExportRequested(); });

  auto *layoutRow = new QHBoxLayout();
  layoutRow->setSpacing(PaleoTheme::tokens().spacingXs); // xs
  layoutRow->addWidget(openLayout, 1);
  layoutRow->addWidget(deleteLayout, 1);
  lay->addLayout(layoutRow);
  lay->addWidget(batchExport);
  lay->addSpacing(PaleoTheme::tokens().spacingMd);

  lay->addWidget(caption(tr("单因素图层"), this));
  auto *list = new QListWidget(this);
  list->setObjectName(QStringLiteral("factorList"));
  list->setAccessibleName(tr("单因素图层列表"));
  lay->addWidget(list, 1);

  // m2(C)：全选/清空小工具行（融合清单勾选收集的批量入口）。
  {
    auto *row = new QHBoxLayout();
    auto *selectAll = new QPushButton(tr("全选"), this);
    selectAll->setObjectName(QStringLiteral("factorSelectAllButton"));
    selectAll->setAccessibleName(tr("全选因素"));
    connect(selectAll, &QPushButton::clicked, this, [this, list] {
      for (int i = 0; i < list->count(); ++i)
        list->item(i)->setCheckState(Qt::Checked);
    });
    auto *clearAll = new QPushButton(tr("清空"), this);
    clearAll->setObjectName(QStringLiteral("factorClearButton"));
    clearAll->setAccessibleName(tr("清空勾选"));
    connect(clearAll, &QPushButton::clicked, this, [this, list] {
      for (int i = 0; i < list->count(); ++i)
        list->item(i)->setCheckState(Qt::Unchecked);
    });
    row->addWidget(selectAll);
    row->addWidget(clearAll);
    row->addStretch(1);
    lay->addLayout(row);
  }

  auto *fuse = new QPushButton(tr("合成编图"), this);
  fuse->setObjectName(QStringLiteral("fuseButton"));
  lay->addWidget(fuse);
  bindFuseGate(list, fuse);
  connect(fuse, &QPushButton::clicked, this, [this, list] {
    QStringList ids;
    for (int i = 0; i < list->count(); ++i)
      if (list->item(i)->checkState() == Qt::Checked)
        ids << list->item(i)->data(Qt::UserRole).toString();
    emit fuseRequested(ids);
  });

  lay->addWidget(caption(tr("沉积相面"), this));
  auto *rasterCombo = new QComboBox(this);
  rasterCombo->setObjectName(QStringLiteral("faciesRasterCombo"));
  rasterCombo->setAccessibleName(tr("待转面的栅格"));
  lay->addWidget(rasterCombo);

  auto *minArea = new QDoubleSpinBox(this);
  minArea->setObjectName(QStringLiteral("minAreaSpin"));
  minArea->setAccessibleName(tr("碎屑面积阈值"));
  minArea->setDecimals(4);
  minArea->setRange(0.0, 1.0e9);
  minArea->setSingleStep(1.0);
  minArea->setPrefix(tr("最小面积 "));
  lay->addWidget(minArea);

  auto *simplify = new QDoubleSpinBox(this);
  simplify->setObjectName(QStringLiteral("simplifySpin"));
  simplify->setAccessibleName(tr("边界简化容差"));
  simplify->setDecimals(4);
  simplify->setRange(0.0, 1.0e9);
  simplify->setSingleStep(1.0);
  simplify->setPrefix(tr("简化容差 "));
  lay->addWidget(simplify);

  auto *polygonize = new QPushButton(tr("转为相多边形"), this);
  polygonize->setObjectName(QStringLiteral("polygonizeButton"));
  polygonize->setAccessibleName(tr("转为相多边形"));
  lay->addWidget(polygonize);
  connect(polygonize, &QPushButton::clicked, this, [this, rasterCombo, minArea, simplify] {
    const QString layerId = rasterCombo->currentData().toString();
    if (layerId.isEmpty())
    {
      if (auto *status = child<QLabel>(this, "statusLabel"))
        status->setText(tr("还没有可转面的栅格 — 先运行预测或合成编图"));
      return;
    }
    emit polygonizeRequested(layerId, minArea->value(), simplify->value());
  });
  // autoplan §5C：厚度栅格不是相编码；工程里没有相编码栅格时明确说明，
  // 而不是笼统的「还没有可转面的栅格」。
  connect(polygonize, &QPushButton::clicked, this, [this, rasterCombo] {
    if (!rasterCombo->currentData().toString().isEmpty())
      return;
    auto *status = child<QLabel>(this, "statusLabel");
    auto *layers = qobject_cast<QgisLayerService *>(
        property(kLayersProp).value<QObject *>());
    QVector<LayerDeclaration> declared;
    if (status && layers && layers->tryDeclared(&declared))
    {
      const bool anyRaster = std::any_of(
          declared.cbegin(), declared.cend(), [this](const LayerDeclaration &d) {
            return isRaster(d) && !paleo::ui_detail::retiredAnalysisHorizon(this, d.horizon);
          });
      if (anyRaster)
        status->setText(tr("没有相编码栅格，这一工区不从厚度生成相"));
    }
  });

  // ---- m2(C)：相属性区（矢量化产物要素的三字段编辑 → 保存意图信号）----
  lay->addSpacing(PaleoTheme::tokens().spacingMd); // spacing.md between groups
  auto *attrSection = new CollapsibleSection(tr("相属性"), this);
  attrSection->setObjectName(QStringLiteral("faciesAttrArea"));
  {
    QVBoxLayout *al = attrSection->containerLayout();
    auto *target = new QLabel(attrSection);
    target->setObjectName(QStringLiteral("faciesTargetLabel"));
    target->setWordWrap(true);
    al->addWidget(target);

    auto *code = new QLineEdit(attrSection);
    code->setObjectName(QStringLiteral("faciesCodeEdit"));
    code->setAccessibleName(tr("相代码"));
    code->setPlaceholderText(tr("相代码（整数）"));
    al->addWidget(code);

    auto *faciesType = new QLineEdit(attrSection);
    faciesType->setObjectName(QStringLiteral("faciesTypeEdit"));
    faciesType->setAccessibleName(tr("相类型"));
    faciesType->setPlaceholderText(tr("相类型（如 辫状河三角洲）"));
    al->addWidget(faciesType);

    auto *comment = new QLineEdit(attrSection);
    comment->setObjectName(QStringLiteral("faciesCommentEdit"));
    comment->setAccessibleName(tr("相备注"));
    comment->setPlaceholderText(tr("备注"));
    al->addWidget(comment);

    // ---- C2（wave/deepen-perf）：相界地质语义类型——四类全开（方向 39）。
    // 词面来自 BoundarySemantics；「无」= 不写 boundary_kind（保持未分类）。
    auto *boundaryKind = new QComboBox(attrSection);
    boundaryKind->setObjectName(QStringLiteral("faciesBoundaryKindCombo"));
    boundaryKind->setAccessibleName(tr("相界类型"));
    boundaryKind->addItem(tr("无（未分类）"), QString());
    for (const QString &kind : BoundarySemantics::activeKinds())
      boundaryKind->addItem(BoundarySemantics::titleFor(kind), kind);
    al->addWidget(boundaryKind);

    // 方向 39：相变渐变带宽（图层地图单位）——仅相变可携带（编辑语义在
    // workflow 门禁；这里只管使能态 + reason tooltip，DESIGN.md §35）。
    auto *transitionWidth = new QDoubleSpinBox(attrSection);
    transitionWidth->setObjectName(QStringLiteral("faciesTransitionWidthSpin"));
    transitionWidth->setAccessibleName(tr("渐变带宽"));
    transitionWidth->setDecimals(2);
    transitionWidth->setRange(0.0, 1.0e9);
    transitionWidth->setSingleStep(10.0);
    transitionWidth->setPrefix(tr("渐变带宽 "));
    transitionWidth->setSuffix(tr("（图层单位）"));
    al->addWidget(transitionWidth);
    const auto syncTransitionWidthEnabled = [transitionWidth](const QString &kind) {
      const bool faciesChange = kind == QLatin1String(BoundarySemantics::kFaciesChange);
      transitionWidth->setEnabled(faciesChange);
      transitionWidth->setToolTip(faciesChange
                                      ? tr("相变边界的渐变带宽度（图层地图单位）")
                                      : tr("渐变带仅相变边界可携带——先选相界类型「相变」"));
    };
    syncTransitionWidthEnabled(boundaryKind->currentData().toString());
    connect(boundaryKind, &QComboBox::currentIndexChanged, boundaryKind,
            [boundaryKind, syncTransitionWidthEnabled] {
              syncTransitionWidthEnabled(boundaryKind->currentData().toString());
            });

    auto *save = new QPushButton(tr("保存相属性"), attrSection);
    save->setObjectName(QStringLiteral("faciesAttrSaveButton"));
    save->setAccessibleName(tr("保存相属性"));
    save->setEnabled(false);
    save->setToolTip(tr("先矢量化生成相界图层"));
    connect(save, &QPushButton::clicked, this, [this, code, faciesType, comment, boundaryKind, transitionWidth] {
      const QString layerId = property(kFaciesTargetProp).toString();
      const QString codeText = code->text().trimmed();
      auto *status = child<QLabel>(this, "statusLabel");
      if (layerId.isEmpty())
      {
        if (status)
          status->setText(tr("还没有相属性目标层 — 先「转为相多边形」"));
        return;
      }
      if (!codeText.isEmpty())
      {
        bool ok = false;
        codeText.toInt(&ok);
        if (!ok)
        {
          if (status)
            status->setText(tr("相代码须是整数：%1").arg(codeText));
          return;
        }
      }
      QVariantMap attrs;
      if (!codeText.isEmpty())
        attrs.insert(QStringLiteral("facies_code"), QVariant(codeText.toInt()));
      if (!faciesType->text().trimmed().isEmpty())
        attrs.insert(QStringLiteral("facies_type"), faciesType->text().trimmed());
      if (!comment->text().trimmed().isEmpty())
        attrs.insert(QStringLiteral("comment"), comment->text().trimmed());
      // C2：相界类型（「无」= 不携带该键——不把已标类型清空成空串，清类型
      // 走后续轮次的显式清除动作）。
      const QString kind = boundaryKind->currentData().toString();
      if (!kind.isEmpty())
        attrs.insert(QStringLiteral("boundary_kind"), kind);
      // 方向 39：渐变带宽随相变提交（>0 才携带；其它类型不带键——语义
      // 门禁在 workflow 侧，非相变携带带宽会被整单拒绝）。
      if (kind == QLatin1String(BoundarySemantics::kFaciesChange) &&
          transitionWidth->value() > 0)
        attrs.insert(QStringLiteral("transition_width"), transitionWidth->value());
      emit faciesAttributesSaveRequested(layerId, attrs);
      if (status)
        status->setText(tr("已提交相属性：%1（图层当前选中要素）").arg(layerId));
    });
    al->addWidget(save);

    // 方向 39：边界核查——按相界类型出核查项（壳接 runFaciesBoundaryQa，
    // faciesqa 引擎只接不重写；报告有名有因回 statusLabel）。
    auto *boundaryQa = new QPushButton(tr("边界核查"), attrSection);
    boundaryQa->setObjectName(QStringLiteral("faciesBoundaryQaButton"));
    boundaryQa->setAccessibleName(tr("边界核查"));
    connect(boundaryQa, &QPushButton::clicked, this, [this] {
      const QString layerId = property(kFaciesTargetProp).toString();
      if (layerId.isEmpty())
      {
        if (auto *status = child<QLabel>(this, "statusLabel"))
          status->setText(tr("还没有相属性目标层 — 先「转为相多边形」"));
        return;
      }
      emit boundaryQaRequested(layerId);
    });
    al->addWidget(boundaryQa);
  }
  lay->addWidget(attrSection);

  // ---- m2(C)：参考图区（06_Reference 组声明图层勾选叠加）----
  lay->addSpacing(PaleoTheme::tokens().spacingMd); // spacing.md between groups
  auto *refSection = new CollapsibleSection(tr("参考图"), this);
  refSection->setObjectName(QStringLiteral("referenceArea"));
  {
    QVBoxLayout *rl = refSection->containerLayout();
    auto *refs = new QListWidget(refSection);
    refs->setObjectName(QStringLiteral("referenceList"));
    refs->setAccessibleName(tr("参考图图层列表"));
    connect(refs, &QListWidget::itemChanged, this, [this](QListWidgetItem *item) {
      if (!item)
        return;
      emit referenceVisibilityRequested(item->data(Qt::UserRole).toString(),
                                        item->checkState() == Qt::Checked);
    });
    rl->addWidget(refs);
  }
  lay->addWidget(refSection);

  auto *status = new QLabel(this);
  status->setObjectName(QStringLiteral("statusLabel"));
  status->setWordWrap(true);
  lay->addWidget(status);
  if (wf)
  {
    connect(wf, &CompositionWorkflow::compositionDone, status,
            [status](const QString &h, const QString &layerId) {
              status->setText(tr("合成完成：%1 → %2").arg(h, layerId));
            });
    connect(wf, &CompositionWorkflow::faciesPolygonsReady, status,
            [status](const QString &h, const QString &layerId) {
              status->setText(tr("相多边形完成：%1 → %2").arg(h, layerId));
            });
    connect(wf, &CompositionWorkflow::faciesPolygonsFailed, status,
            [status](const QString &, const QString &error) { status->setText(error); });
  }
  // A raster declared after this page exists (e.g. a fresh ONNX prediction)
  // still lands in the combo; the declaration set is the source of truth.
  if (layers)
    connect(layers, &QgisLayerService::layerDeclared, this,
            [this](const QString &) { refreshFactors(); });
  refreshFactors();
  shrinkComboBoxesToDock(this);
}

void ComposePage::setPublishEnabled(bool enabled)
{
  setPublishState(enabled, -1, -1); // 旧调用形态：不带残差评估
}
void ComposePage::setSnapshotBusy(bool busy)
{
  setProperty("paleo.snapshotBusy", busy);
  if (auto *save = child<QPushButton>(this, "saveVersionButton")) {
    if (!m_outputGateOpen) {
      save->setEnabled(false);
      save->setToolTip(m_outputGateReason);
    } else {
      save->setEnabled(!busy);
      save->setToolTip(busy ? tr("保存或发布任务运行中，请等待或取消")
          : m_versionPublished ? tr("v%1 已发布、快照只读 — 继续保存会产生新版本").arg(m_versionNumber)
                               : tr("把当前编图保存为版本快照"));
    }
  }
  if (busy) if (auto *publish = child<QPushButton>(this, "publishButton")) {
    publish->setEnabled(false); publish->setToolTip(tr("保存或发布任务运行中，请等待或取消"));
  }
  if (auto *cancel = child<QPushButton>(this, "cancelSnapshotButton")) {
    cancel->setEnabled(busy); cancel->setToolTip(busy ? tr("取消未完成的文件准备；已保存或已发布的成果保持不变") : tr("当前没有保存或发布任务"));
  }
}

void ComposePage::setPublishState(bool hasPdf, int covered, int total)
{
  auto *btn = child<QPushButton>(this, "publishButton");
  if (!btn)
    return;
  // covered<0 = 调用方没评估残差 → 不拿残差卡门；其余情形须 total>0 且全
  // 覆盖（每口井都有残差或原因，§177）。
  const bool residualsOk = covered < 0 || (total > 0 && covered == total);
  btn->setEnabled(hasPdf && residualsOk && !property("paleo.snapshotBusy").toBool());
  QString tip;
  if (!hasPdf)
    tip = tr("导出 PDF 后再保存");
  else if (!residualsOk)
    tip = total > 0 ? tr("还有 %1/%2 口井没有残差或原因 — 先在验证页运行验证")
                        .arg(total - covered)
                        .arg(total)
                    : tr("先在验证页运行验证");
  btn->setToolTip(tip);
  if (property("paleo.snapshotBusy").toBool()) btn->setToolTip(tr("保存或发布任务运行中，请等待或取消"));
}

void ComposePage::setVersionState(int version, bool published)
{
  m_versionNumber = version;
  m_versionPublished = published;
  if (auto *label = child<QLabel>(this, "publishStateLabel"))
  {
    // T27：版本状态胶囊——已发布=绿、编辑中=橙、无版本=中性「未计算」类。
    label->setText(version <= 0 ? tr("还没有保存的版本")
                   : published  ? tr("已发布 · v%1").arg(version)
                                : tr("编辑中 · v%1").arg(version));
    label->setStyleSheet(PaleoTheme::capsuleStyleSheet(
        version <= 0 ? PaleoTheme::CapsuleKind::Neutral
                     : (published ? PaleoTheme::CapsuleKind::Success
                                  : PaleoTheme::CapsuleKind::Warning)));
  }
  if (auto *save = child<QPushButton>(this, "saveVersionButton"))
  {
    save->setText(published ? tr("保存新版本") : tr("保存版本"));
    // tooltip 按 gate/busy/version 优先级合成；闸门/忙时不得覆盖其原因。
    if (!m_outputGateOpen)
      save->setToolTip(m_outputGateReason);
    else if (property("paleo.snapshotBusy").toBool())
      save->setToolTip(tr("保存或发布任务运行中，请等待或取消"));
    else
      // tooltip 写明改名原因；ribbon 镜像靠 ToolTipChange 顺带同步文案。
      save->setToolTip(published ? tr("v%1 已发布、快照只读 — 继续保存会产生新版本").arg(version)
                                 : tr("把当前编图保存为版本快照"));
  }
}

void ComposePage::setThicknessHorizon(const QString &horizon)
{
  auto *chain = child<QPushButton>(this, "thicknessChainButton");
  if (!chain)
    return;
  chain->setEnabled(!horizon.isEmpty());
  chain->setText(horizon.isEmpty() ? tr("生成等厚图")
                                  : tr("生成 %1 等厚图").arg(horizon));
  chain->setAccessibleName(chain->text());
  chain->setToolTip(horizon.isEmpty()
                        ? tr("先在顶部层位 chip 选择层位")
                        : tr("等时差（双向 ms）× 层间速度 IDW → 厚度栅格"));
}

void ComposePage::setFaciesEditTarget(const QString &layerId)
{
  setProperty(kFaciesTargetProp, layerId);
  updateFaciesTargetUi(layerId);
}

void ComposePage::setComposeHorizon(const QString &horizon)
{
  if (property(kComposeHorizonProp).toString() == horizon)
    return;
  setProperty(kComposeHorizonProp, horizon);
  refreshFactors(); // 层位移了：清单过滤与相属性目标都要重判
}

void ComposePage::updateFaciesTargetUi(const QString &layerId)
{
  if (auto *label = child<QLabel>(this, "faciesTargetLabel"))
    label->setText(layerId.isEmpty()
                       ? tr("尚未矢量化相界图层 — 先「转为相多边形」")
                       : tr("目标层：%1（保存图层当前选中要素）").arg(layerId));
  if (auto *btn = child<QPushButton>(this, "faciesAttrSaveButton"))
  {
    btn->setEnabled(!layerId.isEmpty());
    btn->setToolTip(layerId.isEmpty() ? tr("先矢量化生成相界图层") : QString());
  }
}

void ComposePage::refreshFactors()
{
  auto *list = child<QListWidget>(this, "factorList");
  if (!list)
    return;
  auto *layers = qobject_cast<QgisLayerService *>(
      property(kLayersProp).value<QObject *>());
  // Manifest read failure keeps current content — an empty declaration set
  // here would silently blank the page.
  QVector<LayerDeclaration> declared;
  if (!layers || !layers->tryDeclared(&declared))
    return;
  declared.removeIf([this](const LayerDeclaration &d) { return paleo::ui_detail::retiredAnalysisHorizon(this, d.horizon); });
  const QString horizon = property(kComposeHorizonProp).toString();
  const QSet<QString> checkedFactors = checkedLayerIds(list);
  list->clear();
  for (const LayerDeclaration &d : declared)
  {
    // 融合只认 04_SingleFactor 组内的分析栅格。等值线在 Contours 子组，
    // 制图工作场在 Cartographic 子组或 cartographic.*，只上图，不进融合。
    if (d.group != QLatin1String("04_SingleFactor") || !isRaster(d))
      continue;
    // 与工作流门禁同口径（fuseFactors 要求 decl.horizon == horizon）：
    // 无层位声明不进候选——否则列得出却融不进。转相面/相属性目标的
    // 宽松放行（horizonMatches 对空层位声明放行）保留：它们不产归属。
    if (!horizon.isEmpty() && d.horizon != horizon)
      continue; // 只列本层位因子——跨层位勾进产物属错误输入
    if (paleo::singlefactor::isCartographicProductLayer(d.layerId, d.group))
      continue;
    auto *it = new QListWidgetItem(d.layerId, list);
    it->setData(Qt::UserRole, d.layerId);
    it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
    // finding-121：恢复重建前的勾选态（默认全 Unchecked，命中快照才勾上）。
    it->setCheckState(checkedFactors.contains(d.layerId) ? Qt::Checked : Qt::Unchecked);
  }

  auto *combo = child<QComboBox>(this, "faciesRasterCombo");
  if (combo)
  {
    const QString previous = combo->currentData().toString();
    combo->clear();
    for (const LayerDeclaration &d : declared)
    {
      const bool raster = isRaster(d);
      // 兼容清单收口到词表权威（主线1）：预测 + 编图两组的家族（canonical+旧名）。
      const QStringList compatGroups =
          PaleoLayerVocabulary::groupFamily(QStringLiteral("02_Prediction")) +
          PaleoLayerVocabulary::groupFamily(QStringLiteral("05_PaleoMap"));
      const bool groupOk = compatGroups.contains(d.group);
      const bool idOk = d.layerId.startsWith(QLatin1String("composite.")) ||
                        d.layerId.startsWith(QLatin1String("pred.")) ||
                        d.layerId.startsWith(QLatin1String("predict."));
      if (!raster || (!groupOk && !idOk))
        continue;
      if (!horizonMatches(d, horizon))
        continue; // 转相面只列本层位相栅格候选
      combo->addItem(d.layerId, d.layerId);
    }
    const int keep = combo->findData(previous);
    if (keep >= 0)
      combo->setCurrentIndex(keep);
  }

  // m2(C)：参考图清单（06_Reference 组声明图层；子组同前缀规则）。
  if (auto *refs = child<QListWidget>(this, "referenceList"))
  {
    const QSet<QString> checkedRefs = checkedLayerIds(refs);
    const QSignalBlocker block(refs); // populate 阶段不发可见性意图
    refs->clear();
    for (const LayerDeclaration &d : declared)
    {
      if (!inGroup(d, "06_Reference"))
        continue;
      auto *it = new QListWidgetItem(d.title.isEmpty() ? d.layerId : d.title, refs);
      it->setToolTip(d.layerId);
      it->setData(Qt::UserRole, d.layerId);
      it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
      // finding-121：恢复重建前的勾选态——参考图层在画布上仍可见，勾选框
      // 不再被重置为未勾选（免「隐藏需两次点击」）。
      it->setCheckState(checkedRefs.contains(d.layerId) ? Qt::Checked : Qt::Unchecked);
    }
  }

  // m2(C)：相属性目标层——显式指名（壳 setFaciesEditTarget）优先；声明里
  // 唯一的 facies.* 矢量层兜底自动采纳（独立于壳也能用）。
  QStringList faciesDecls;
  for (const LayerDeclaration &d : declared)
    if (inGroup(d, "05_PaleoMap") &&
        d.layerId.startsWith(QLatin1String("facies.")) && !isRaster(d) &&
        horizonMatches(d, horizon))
      faciesDecls << d.layerId;
  const QString explicitTarget = property(kFaciesTargetProp).toString();
  QString target;
  if (faciesDecls.contains(explicitTarget))
    target = explicitTarget;
  else if (faciesDecls.size() == 1)
    target = faciesDecls.first();
  // 兜底采纳/失效清空都写回 property——「保存相属性」「边界核查」handler
  // 读的是它而非局部变量，UI 启用态与 handler 判据必须同源（§35：启用的
  // 控件必须可行动）。
  if (target != explicitTarget)
    setProperty(kFaciesTargetProp, target);
  updateFaciesTargetUi(target);
}

void ComposePage::setLayoutNames(const QStringList &names)
{
  if (!m_layoutList)
    return;
  const QString selected = m_layoutList->currentItem()
                                ? m_layoutList->currentItem()->text()
                                : QString();
  m_layoutList->blockSignals(true);
  m_layoutList->clear();
  m_layoutList->addItems(names);
  m_layoutList->blockSignals(false);
  // 选中态尽量留住（名单刷新不抢用户上下文）。
  const int row = names.indexOf(selected);
  if (row >= 0)
    m_layoutList->setCurrentRow(row);
  else if (!names.isEmpty())
    m_layoutList->setCurrentRow(0);
}
