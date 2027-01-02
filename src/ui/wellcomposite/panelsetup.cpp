// 层：视图
// 综合图面板·UI 搭建（工具条/深度读数条/隐藏道管理条/位置图例）——自 wellcompositepanel.cpp 拆出（方向 66，行为零变更）
#include "wellcompositepanel.h"
#include "editsession.h"
#include "../../workflow/wellfaciesworkflow.h"
#include "../paleoviewport.h"
#include "../paleotheme.h"
#include "curveconfigdialog.h"
#include "depthtools.h"
#include "editsession.h"
#include "exportengine.h"
#include "hiddentrackbar.h"
#include "wellpositionlegendwidget.h"
#include <QBoxLayout>
#include <QCheckBox>
#include <QDialog>
#include <QEvent>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMenu>
#include <QSet>
#include <QVBoxLayout>

namespace {
// 顶部读数行：深度读数 + 缩放读数 + 悬停/状态文字。
// zoom 也走这一行——compactToolbar 只留常用控件，m_lblZoom 不在其中会被
// 收进「更多」菜单并隐藏，而 zoomChanged/scaleRatioChanged 仍持续写它
// （#803：缩放读数永久消失且连接死写）。
QWidget *appendReadout(QVBoxLayout *root, QLabel *depth, QLabel *zoom, QLabel *status, bool skip) {
  if (skip) return nullptr;
  auto *bar = new QWidget(root->parentWidget());
  bar->setObjectName(QStringLiteral("wellCompositeReadoutBar"));
  auto *row = new QHBoxLayout(bar);
  row->setContentsMargins(0, 0, 0, 0);
  row->addWidget(depth); row->addWidget(zoom); row->addWidget(status, 1);
  status->setWordWrap(true); root->addWidget(bar);
  depth->show(); zoom->show(); status->show();
  return bar;
}
void compactToolbar(QWidget *topBar, QBoxLayout *layout, const QSet<QWidget *> &frequent) {
  auto *more = new QToolButton(topBar);
  more->setObjectName(QStringLiteral("wellPreviewOptions"));
  more->setText(WellComposite::WellCompositePanel::tr("更多"));
  more->setPopupMode(QToolButton::InstantPopup);
  auto *menu = new QMenu(more); more->setMenu(menu);
  const auto controls = topBar->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly);
  for (auto *control : controls) {
    if(control->property("omitFromWellOptions").toBool()){layout->removeWidget(control);control->hide();continue;}
    if (control == more || frequent.contains(control)) continue;
    layout->removeWidget(control); control->hide();
    // Proxy actions retain the original widgets' ownership and findChild API.
    if (auto *button = qobject_cast<QToolButton *>(control)) {
      auto *action = button->menu() ? menu->addMenu(button->menu()) : menu->addAction(button->text());
      action->setText(button->text()); action->setToolTip(button->toolTip());
      action->setCheckable(button->isCheckable());
      QObject::connect(menu, &QMenu::aboutToShow, action, [button, action] {
        action->setEnabled(button->isEnabled()); action->setChecked(button->isChecked());
      });
      if (!button->menu()) QObject::connect(action, &QAction::triggered, button, &QToolButton::click);
    } else if (auto *combo = qobject_cast<QComboBox *>(control)) {
      auto *choices = menu->addMenu(combo->accessibleName());
      QObject::connect(menu, &QMenu::aboutToShow, choices, [combo, choices] { choices->setEnabled(combo->isEnabled()); });
      QObject::connect(choices, &QMenu::aboutToShow, combo, [combo, choices] {
        choices->clear();
        for (int i = 0; i < combo->count(); ++i) {
          auto *action = choices->addAction(combo->itemText(i)); action->setCheckable(true);
          action->setChecked(i == combo->currentIndex());
          QObject::connect(action, &QAction::triggered, combo, [combo, i] { combo->setCurrentIndex(i); });
        }
      });
    }
  }
  layout->addWidget(more);
}
}

namespace WellComposite
{
void WellCompositePanel::setupUi()
{
  const auto &tok = PaleoTheme::tokens();
  auto *rootLay = new QVBoxLayout(this);
  rootLay->setContentsMargins(0, 0, 0, 0); rootLay->setSpacing(0);
  // 置顶工具栏（紧凑单行，把主高度让给曲线道画布）
  m_topBar = new QWidget(this); auto *topBar = m_topBar;
  topBar->setObjectName(QStringLiteral("wellCompositeTopBar"));
  PaleoTheme::styleSurfaceContainer(topBar, PaleoTheme::SurfaceRole::Surface);
  auto *topLay = new QHBoxLayout(topBar);
  topLay->setContentsMargins(tok.spacingSm, tok.spacingXs / 2, tok.spacingSm, tok.spacingXs / 2);
  topLay->setSpacing(tok.spacingXs);

  // 井名 Badge（样式由 setWellName 统一收口，此处仅占位）
  m_lblWellName = new QLabel(topBar);
  m_lblWellName->setObjectName(QStringLiteral("lblWellName"));
  topLay->addWidget(m_lblWellName);

  // 比例尺选择（可编辑，且随着放大/缩小联动动态更新）
  auto *lblScaleTitle = new QLabel(tr("比例尺:"), topBar);
  PaleoTheme::styleMutedCaption(lblScaleTitle);
  topLay->addWidget(lblScaleTitle);

  m_scaleCombo = new QComboBox(topBar);
  m_scaleCombo->setObjectName(QStringLiteral("scaleCombo"));
  m_scaleCombo->setAccessibleName(tr("比例尺"));
  m_scaleCombo->setEditable(true); m_scaleCombo->setMinimumContentsLength(6);
  m_scaleCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  m_scaleCombo->addItems({QStringLiteral("1:200"), QStringLiteral("1:500"),
                          QStringLiteral("1:1000"), QStringLiteral("1:2000"), tr("自适应")});
  m_scaleCombo->setCurrentText(QStringLiteral("1:500"));
  topLay->addWidget(m_scaleCombo);

  // 缩放控制组
  auto *lblZoomTitle = new QLabel(tr("深度缩放:"), topBar);
  lblZoomTitle->setContentsMargins(PaleoTheme::tokens().spacingSm, 0, 0, 0);
  PaleoTheme::styleMutedCaption(lblZoomTitle);
  topLay->addWidget(lblZoomTitle);

  // goal/ui-experience-polish：旧 btnStyle 字面量（含 :checked 蓝染底）收敛进
  // 同一活体出口；checked 档换 token 范式（surfaceAltRaised 底 + primary
  // 描边/字，同 ribbonStyleSheet）——主题化收口递延债清偿。
  const auto themedBtnStyle = [] {
    const auto &t = PaleoTheme::tokens();
    return PaleoTheme::metricStyleSheet(QStringLiteral(
               "QToolButton { background: %1; border: 1px solid %2; border-radius: {rounded.sm}px; "
               "padding: {spacing.xs}px {spacing.sm}px; font-size: {typography.label}pt; color: %3; }"
               "QToolButton:hover { background: %4; border-color: %5; }"
               "QToolButton:pressed { background: %2; }"
               "QToolButton:disabled { color: %5; }"
               "QToolButton#btnPredictFacies:enabled { color: %7; }"
               "QToolButton:checked { background: %6; border-color: %7; color: %7; }"))
        .arg(t.surface.name(), t.border.name(), t.text.name(),
             t.surfaceAlt.name(), t.textDisabled.name(),
             t.surfaceAltRaised.name(), t.primaryText.name());
  };

  m_btnZoomOut = new QToolButton(topBar);
  m_btnZoomOut->setObjectName(QStringLiteral("btnCompZoomOut"));
  m_btnZoomOut->setText(tr("缩小"));
  m_btnZoomOut->setToolTip(tr("缩小深度 (Ctrl+滚轮下)"));
  PaleoTheme::styleToolButton(m_btnZoomOut);
  topLay->addWidget(m_btnZoomOut);

  m_lblZoom = new QLabel(QStringLiteral("100% (1:500)"), topBar);
  m_lblZoom->setObjectName(QStringLiteral("lblCompZoomFactor"));
  m_lblZoom->setFont(PaleoTheme::monoFont(PaleoTheme::tokens().labelPt));
  PaleoTheme::styleTextRole(m_lblZoom, PaleoTheme::TextRole::Normal);
  m_lblZoom->setAlignment(Qt::AlignCenter);
  topLay->addWidget(m_lblZoom);

  m_btnZoomIn = new QToolButton(topBar);
  m_btnZoomIn->setObjectName(QStringLiteral("btnCompZoomIn"));
  m_btnZoomIn->setText(tr("放大"));
  m_btnZoomIn->setToolTip(tr("放大深度 (Ctrl+滚轮上)"));
  PaleoTheme::styleToolButton(m_btnZoomIn);
  topLay->addWidget(m_btnZoomIn);

  m_btnResetZoom = new QToolButton(topBar);
  m_btnResetZoom->setObjectName(QStringLiteral("btnCompResetZoom"));
  m_btnResetZoom->setText(tr("全井适应"));
  m_btnResetZoom->setToolTip(tr("点击此键恢复全井段；双击照片放大查看，双击其他道体位置复位"));
  PaleoTheme::styleToolButton(m_btnResetZoom);
  topLay->addWidget(m_btnResetZoom);

  // ---- 深度交互组（D2.x）----
  m_btnGoto = new QToolButton(topBar);
  m_btnGoto->setObjectName(QStringLiteral("btnCompGoto"));
  m_btnGoto->setText(tr("跳深度"));
  m_btnGoto->setToolTip(tr("跳转到指定深度 (Ctrl+G)"));
  PaleoTheme::styleToolButton(m_btnGoto);
  topLay->addWidget(m_btnGoto);

  m_btnBookmarks = new QToolButton(topBar);
  m_btnBookmarks->setObjectName(QStringLiteral("btnCompBookmarks"));
  m_btnBookmarks->setText(tr("书签"));
  m_btnBookmarks->setToolTip(tr("深度书签：添加/跳转/删除"));
  m_btnBookmarks->setPopupMode(QToolButton::InstantPopup);
  PaleoTheme::styleToolButton(m_btnBookmarks);
  auto *bmMenu = new QMenu(m_btnBookmarks);
  m_btnBookmarks->setMenu(bmMenu);
  connect(bmMenu, &QMenu::aboutToShow, this, &WellCompositePanel::onBookmarkMenuAboutToShow);
  topLay->addWidget(m_btnBookmarks);

  m_btnSnap = new QToolButton(topBar);
  m_btnSnap->setObjectName(QStringLiteral("btnCompSnap"));
  m_btnSnap->setText(tr("吸附"));
  m_btnSnap->setToolTip(tr("深度标尺吸附整刻度与标志层线（D2.1）"));
  m_btnSnap->setCheckable(true);
  m_btnSnap->setChecked(false);
  PaleoTheme::styleToolButton(m_btnSnap);
  topLay->addWidget(m_btnSnap);

  setupLayoutButtons(topBar, topLay, themedBtnStyle); // 测井道配置 + 恢复默认

  setupFaciesChrome(topBar, topLay, themedBtnStyle);

  // ---- D4.x 导出菜单 ----
  m_btnExport = new QToolButton(topBar);
  m_btnExport->setObjectName(QStringLiteral("btnCompExport"));
  m_btnExport->setText(tr("导出"));
  m_btnExport->setToolTip(tr("导出 PDF/PNG/SVG、打印、导出预设管理"));
  m_btnExport->setPopupMode(QToolButton::InstantPopup);
  PaleoTheme::styleToolButton(m_btnExport);
  auto *exportMenu = new QMenu(m_btnExport);
  QAction *actPdf = exportMenu->addAction(tr("导出 PDF…"));
  QAction *actPng = exportMenu->addAction(tr("导出 PNG (300dpi)…"));
  QAction *actSvg = exportMenu->addAction(tr("导出 SVG…"));
  exportMenu->addSeparator();
  QAction *actPrint = exportMenu->addAction(tr("打印…"));
  QAction *actPreset = exportMenu->addAction(tr("导出预设…"));
  connect(actPdf, &QAction::triggered, this, [this]() { exportCurrent(ExportEngine::Format::Pdf); });
  connect(actPng, &QAction::triggered, this, [this]() { exportCurrent(ExportEngine::Format::Png); });
  connect(actSvg, &QAction::triggered, this, [this]() { exportCurrent(ExportEngine::Format::Svg); });
  connect(actPrint, &QAction::triggered, this, [this]() { printCurrent(); });
  connect(actPreset, &QAction::triggered, this, [this]() { manageExportPresets(); });
  m_btnExport->setMenu(exportMenu);
  topLay->addWidget(m_btnExport);

  // ---- D3.1/D3.14 编辑模式开关 ----
  m_btnEdit = new QToolButton(topBar);
  m_btnEdit->setObjectName(QStringLiteral("btnCompEdit"));
  m_btnEdit->setText(tr("TOPs 编辑"));
  m_btnEdit->setToolTip(tr("进入标志层/区间编辑模式：标志层线可拖拽改顶深，区间可编辑"));
  m_btnEdit->setCheckable(true);
  PaleoTheme::styleToolButton(m_btnEdit);
  topLay->addWidget(m_btnEdit);

  // ---- D1 保存派生版本：意图信号 → 壳 derivedsink 落 catalog DERIVED ----
  m_btnSaveDerived = new QToolButton(topBar);
  m_btnSaveDerived->setObjectName(QStringLiteral("btnCompSaveDerived"));
  m_btnSaveDerived->setText(tr("保存派生"));
  m_btnSaveDerived->setToolTip(
      tr("将当前编辑保存为派生版本。父版本为源井数据的原始版本，"
         "审计记录写入派生文件的「编辑审计」工作表"));
  PaleoTheme::styleToolButton(m_btnSaveDerived);
  connect(m_btnSaveDerived, &QToolButton::clicked, this, [this]() {
    if (!saveDerived() && (!m_editSession || !m_editSession->isDirty()))
      m_lblStatus->setText(tr("无可保存的编辑（先在 TOPs 编辑模式修改数据）"));
  });
  topLay->addWidget(m_btnSaveDerived);

  topLay->addStretch(1);

  // D2.11 当前深度读数条：大字号 mono 深度 + 最近标志层名
  m_lblReadout = new QLabel(QStringLiteral("— m"), topBar);
  m_lblReadout->setObjectName(QStringLiteral("lblCompReadout"));
  {
    QFont f = PaleoTheme::monoFont(PaleoTheme::tokens().titlePt);
    f.setWeight(QFont::Medium);
    m_lblReadout->setFont(f);
  }
  m_lblReadout->setContentsMargins(PaleoTheme::tokens().spacingSm, 0,
                                   PaleoTheme::tokens().spacingSm, 0);
  PaleoTheme::styleTextRole(m_lblReadout, PaleoTheme::TextRole::Normal);
  topLay->addWidget(m_lblReadout);

  for (const auto &entry : {qMakePair(QStringLiteral("btnWellAttributes"), tr("岩性与相属性")),
                            qMakePair(QStringLiteral("btnWellFormations"), tr("分层沉积相属性")),
                            qMakePair(QStringLiteral("btnWellFactors"), tr("井点因子属性"))}) {
    auto *button = new QToolButton(topBar);
    button->setObjectName(entry.first); button->setText(entry.second);
    button->setAccessibleName(entry.second); button->setEnabled(false);
    button->setToolTip(tr("请先打开工程并绑定当前井"));
    PaleoTheme::styleToolButton(button);
    topLay->addWidget(button);
  }

  // 状态信息显示（悬停深度等）
  m_lblStatus = new QLabel(tr("就绪 | 支持按住拖拽漫游，Ctrl+滚轮缩放"), topBar);
  m_lblStatus->setObjectName(QStringLiteral("lblStatus"));
  PaleoTheme::styleMutedCaption(m_lblStatus);
  topLay->addWidget(m_lblStatus);
  compactToolbar(topBar, topLay, {m_lblWellName, m_scaleCombo, m_btnResetZoom, m_btnGoto, m_btnConfigCurves, m_btnPredictFacies, m_btnExport});
  m_topBarRow = new PaleoToolRow(topBar, this); rootLay->addWidget(m_topBarRow);
  m_readoutBar = appendReadout(rootLay, m_lblReadout, m_lblZoom, m_lblStatus, m_wholeWellPreview);
  m_faciesStatus = new QLabel(this);
  m_faciesStatus->setObjectName(QStringLiteral("lblFaciesPredictionStatus"));
  m_faciesStatus->setWordWrap(true);
  if (!m_wholeWellPreview) rootLay->addWidget(m_faciesStatus);

  m_canvas = new WellCompositeCanvas(this);
  m_canvas->setObjectName(QStringLiteral("wellCompositeCanvas"));
  rootLay->addWidget(m_canvas, 1);

  // D1.10 隐藏道管理条
  m_hiddenBar = new HiddenTrackBar(this);
  if (!m_wholeWellPreview) rootLay->addWidget(m_hiddenBar);

  // 底部位置显示与比例尺图例综合控制栏
  m_legendWidget = new WellPositionLegendWidget(this);
  m_legendWidget->setObjectName(QStringLiteral("wellPositionLegendWidget"));
  if (m_wholeWellPreview) setupPreviewFooter(rootLay); else rootLay->addWidget(new PaleoToolRow(m_legendWidget, this));

  // ---- 事件与信号绑定 ----
  connect(m_btnZoomIn, &QToolButton::clicked, m_canvas, &WellCompositeCanvas::zoomIn);
  connect(m_btnZoomOut, &QToolButton::clicked, m_canvas, &WellCompositeCanvas::zoomOut);
  connect(m_btnResetZoom, &QToolButton::clicked, m_canvas, [this] { m_canvas->setScaleRatio(QStringLiteral("自适应")); m_canvas->resetZoom(); });
  connect(m_btnConfigCurves, &QToolButton::clicked, this, &WellCompositePanel::openCurveConfigDialog);
  connect(m_btnGoto, &QToolButton::clicked, this, &WellCompositePanel::openGotoDepthDialog);
  connect(m_btnSnap, &QToolButton::toggled, m_canvas, &WellCompositeCanvas::setSnapEnabled);
  connect(m_btnEdit, &QToolButton::toggled, this, &WellCompositePanel::setEditMode);

  connect(m_canvas, &WellCompositeCanvas::zoomChanged, this, [this](double z) {
    m_lblZoom->setText(QStringLiteral("%1% (%2)").arg(qRound(z * 100)).arg(m_canvas->scaleRatio()));
  });

  connect(m_scaleCombo, &QComboBox::currentTextChanged, this, [this](const QString &scaleText) {
    m_canvas->setScaleRatio(scaleText);
  });

  if (m_scaleCombo->lineEdit())
  {
    connect(m_scaleCombo->lineEdit(), &QLineEdit::editingFinished, this, [this]() {
      m_canvas->setScaleRatio(m_scaleCombo->currentText());
    });
  }

  connect(m_canvas, &WellCompositeCanvas::scaleRatioChanged, this, [this](const QString &ratio) {
    if (m_scaleCombo->currentText() != ratio)
    {
      m_scaleCombo->blockSignals(true);
      m_scaleCombo->setEditText(ratio);
      m_scaleCombo->blockSignals(false);
    }
    m_lblZoom->setText(QStringLiteral("%1% (%2)")
                           .arg(qRound(m_canvas->zoomFactor() * 100))
                           .arg(ratio));
  });

  connect(m_canvas, &WellCompositeCanvas::depthHovered, this, [this](double d) {
    // D2.11 读数条：深度 + 最近标志层名；D1 追加 TVD/TWT（壳喂表后自动）
    m_lblReadout->setText(DepthTools::readoutText(qMax(0.0, d), m_canvas->markerLines(), m_depthFeet) +
                          depthReadoutSuffix(qMax(0.0, d)));

    if (d > 0.0)
    {
      m_lblStatus->setText(tr("当前测深: %1 | 井深跨度: %2 - %3")
                               .arg(DepthTools::formatDepthWithUnit(d, m_depthFeet),
                                    DepthTools::formatDepthWithUnit(m_canvas->minDepth(), m_depthFeet),
                                    DepthTools::formatDepthWithUnit(m_canvas->maxDepth(), m_depthFeet)));
    }
    else
    {
      m_lblStatus->setText(tr("井深跨度: %1 - %2 | Ctrl+滚轮缩放 / 拖拽漫游")
                               .arg(DepthTools::formatDepthWithUnit(m_canvas->minDepth(), m_depthFeet),
                                    DepthTools::formatDepthWithUnit(m_canvas->maxDepth(), m_depthFeet)));
    }
  });

  // ---- 道操作意图接线（D1.5/D1.6/D1.10）----
  connect(m_canvas, &WellCompositeCanvas::trackCsvRequested, this, &WellCompositePanel::onTrackCsvRequested);
  connect(m_canvas, &WellCompositeCanvas::trackConfigRequested, this, &WellCompositePanel::onTrackConfigRequested);
  connect(m_canvas, &WellCompositeCanvas::trackDuplicationRequested, this, &WellCompositePanel::onTrackDuplicateRequested);
  connect(m_canvas, &WellCompositeCanvas::trackVisibilityChanged, this, &WellCompositePanel::onTrackVisibilityChanged);
  connect(m_canvas, &WellCompositeCanvas::trackOrderChanged, this, &WellCompositePanel::onTrackOrderOrWidthChanged);
  connect(m_canvas, &WellCompositeCanvas::trackWidthChanged, this, &WellCompositePanel::onTrackOrderOrWidthChanged);
  connectDefaultLayoutButton();
  connect(m_canvas, &WellCompositeCanvas::gotoDepthRequested, this, &WellCompositePanel::openGotoDepthDialog);
  connect(m_hiddenBar, &HiddenTrackBar::trackRestoreIndexRequested, this, [this](int i) {
    // 恢复序列（置可见 + 重排 + 广播）所有权在画布——面板只转发请求（#989）。
    m_canvas->restoreTrackVisibility(i);
  });

  // ---- 深度交互接线（D2.2/D2.3）----
  connect(m_canvas, &WellCompositeCanvas::intervalSelected, this, &WellCompositePanel::onIntervalSelected);
  connect(m_canvas, &WellCompositeCanvas::pinCreateRequested, this, &WellCompositePanel::onPinCreateRequested);
  connect(m_canvas, &WellCompositeCanvas::pinEditRequested, this, &WellCompositePanel::onPinEditRequested);

  // ---- 编辑接线（D3.1）----
  connect(m_canvas, &WellCompositeCanvas::markerMoved, this, &WellCompositePanel::onMarkerMoved);

  connect(m_canvas, &WellCompositeCanvas::viewportChanged,
          m_legendWidget, &WellPositionLegendWidget::updateViewport);
  connect(m_canvas, &WellCompositeCanvas::depthHovered,
          m_legendWidget, &WellPositionLegendWidget::updateHoverDepth);
  connect(m_legendWidget, &WellPositionLegendWidget::requestScrollDepth, this,
          [this](double depth) { m_canvas->setScrollDepth(depth); });

  auto syncScaleToLegend = [this]() {
    if (m_legendWidget && m_canvas)
      m_legendWidget->updateScale(m_canvas->pxPerMeter(), m_canvas->scaleRatio());
  };
  connect(m_canvas, &WellCompositeCanvas::scaleRatioChanged, this, syncScaleToLegend);
  connect(m_canvas, &WellCompositeCanvas::zoomChanged, this, [syncScaleToLegend](double) {
    syncScaleToLegend();
  });

  syncScaleToLegend();
  m_legendWidget->updateViewport(m_canvas->visibleTopDepth(),
                                 m_canvas->visibleBottomDepth(),
                                 m_canvas->visibleDepthSpan());

  // 井名徽章初始态（样式与文字收口在 setWellName）
  setWellName(QString(), false);
}

} // namespace WellComposite

namespace WellComposite
{
namespace
{
// 启用时放回用法说明；禁用时说明是未加载还是已经是默认布局。
// setEnabled 状态没变时不发 EnabledChange，装井后的「仍禁用」靠信号再同步。
class DefaultLayoutTip final : public QObject
{
public:
  explicit DefaultLayoutTip(WellCompositePanel *panel, QToolButton *button)
    : QObject(button), m_panel(panel), m_button(button)
  {
    button->installEventFilter(this);
    sync();
  }

  void sync()
  {
    if (!m_panel || !m_button)
      return;
    if (m_button->isEnabled())
    {
      m_button->setToolTip(WellCompositePanel::tr(
          "一键恢复默认测井查看：深度道、地层道、岩性道、三个测井曲线道（有 GR 时含 GR）、"
          "沉积相（相/亚相/微相）、层序（有数据时）"));
      return;
    }
    const WellCompositeCanvas *canvas = m_panel->canvas();
    if (!canvas || canvas->trackCount() == 0)
      m_button->setToolTip(WellCompositePanel::tr("尚未加载井，不能恢复默认布局"));
    else
      m_button->setToolTip(WellCompositePanel::tr("当前已是默认布局"));
  }

protected:
  bool eventFilter(QObject *watched, QEvent *event) override
  {
    if (watched == m_button && event->type() == QEvent::EnabledChange)
      sync();
    return QObject::eventFilter(watched, event);
  }

private:
  WellCompositePanel *m_panel = nullptr;
  QToolButton *m_button = nullptr;
};
} // namespace

void WellCompositePanel::setupLayoutButtons(QWidget *topBar, QBoxLayout *topLay, const std::function<QString()> &style)
{
  Q_UNUSED(style);
  // 测井道配置与排列管理按钮
  m_btnConfigCurves = new QToolButton(topBar);
  m_btnConfigCurves->setObjectName(QStringLiteral("btnConfigCurves"));
  m_btnConfigCurves->setText(tr("测井道配置"));
  m_btnConfigCurves->setToolTip(tr("打开测井道配置与排列管理：支持调整所有井道顺序、合并与解散测井曲线道"));
  PaleoTheme::styleToolButton(m_btnConfigCurves);
  topLay->addWidget(m_btnConfigCurves);
  // 一键恢复默认测井查看（仅当前布局偏离默认模板时可用）
  m_btnDefaultLayout = new QToolButton(topBar);
  m_btnDefaultLayout->setObjectName(QStringLiteral("btnDefaultLayout"));
  m_btnDefaultLayout->setText(tr("恢复默认"));
  m_btnDefaultLayout->setAccessibleName(tr("恢复默认测井查看"));
  m_btnDefaultLayout->setToolTip(tr("尚未加载井，不能恢复默认布局"));
  m_btnDefaultLayout->setEnabled(false);
  PaleoTheme::styleToolButton(m_btnDefaultLayout);
  topLay->addWidget(m_btnDefaultLayout);
}

void WellCompositePanel::connectDefaultLayoutButton()
{
  connect(m_btnDefaultLayout, &QToolButton::clicked, this, &WellCompositePanel::restoreDefaultLayout);
  auto *tip = new DefaultLayoutTip(this, m_btnDefaultLayout);
  connect(m_canvas, &WellCompositeCanvas::trackRemoved, this, [this, tip](int) {
    updateDefaultLayoutButton();
    tip->sync();
    // 隐藏道条按画布道绝对下标恢复：删道后必须重建索引，否则旧 chip 指向错道。
    if (m_hiddenBar)
      m_hiddenBar->setTracks(currentSpecs());
  });
  // 这些信号的原连接已先调用 updateDefaultLayoutButton，这里只补 tooltip。
  connect(m_canvas, &WellCompositeCanvas::trackVisibilityChanged, this, [tip](int) { tip->sync(); });
  connect(m_canvas, &WellCompositeCanvas::trackOrderChanged, this, [tip] { tip->sync(); });
  connect(m_canvas, &WellCompositeCanvas::trackWidthChanged, this, [tip](int) { tip->sync(); });
  connect(this, &WellCompositePanel::wellLoaded, this, [tip](const QString &) { tip->sync(); });
  connect(this, &WellCompositePanel::faciesDataChanged, this,
          [tip](const ComprehensiveWellData &) { tip->sync(); });
}
} // namespace WellComposite
