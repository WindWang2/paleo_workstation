// 层：视图
// PR-2.4：自 seismic3dviewpanel.cpp 析出——buildUi 与显示控制行
//（buildDisplayBar / buildColorControls / buildRenderControls /
// buildSweepControls / buildViewControls）。方法体逐字搬迁。
#include "seismic3dviewpanel.h"
#include "seismic3dviewpanel_agent.h"
#include "ui/common/fitwidth.h"
#include "../paleoviewport.h" // PaleoToolRow：单行工具条横向滚动，最小宽 0

#include "../paleotheme.h"
#include "domain/seismic/sgysectionbuilder.h"
#include "seismic3dtfeditor.h"
#include "services/paleotaskservice.h" // PaleoTask 完整类型（QPointer 在途句柄）

#include <QApplication>
#include <QCheckBox>
#include <QCoreApplication>
#include "../paleodialog.h"
#include <QMenu>
#include <QWidgetAction>
#include <QFormLayout>
#include <QLineEdit>
#include <QRegularExpression>
#include <QTextEdit>
#include <QComboBox>
#include <QDoubleSpinBox>
#include "../paleofiledialog.h"
#include <QDir>
#include <QHBoxLayout>
#include "../paleoprompt.h"
#include <QVBoxLayout>
#include <QGridLayout>
#include "../notifications/paleonotify.h"
#include <QSettings>
#include <QToolButton>
#include <QSlider>
#include <QSpinBox>
#include <QLabel>
#include <QFrame>
#include <QShowEvent>
#include <QTimer>

#include "../../qgis/qgisuiutils.h"

#if defined(Q_OS_UNIX)
#include <unistd.h>
#elif defined(Q_OS_WINDOWS)
#include <windows.h>
#endif
#include "seismic3dviewpanel_internal.h"

namespace seismic {

void Seismic3DViewPanel::buildUi() {
    auto *mainLay = new QVBoxLayout(this);
    mainLay->setContentsMargins(0, 0, 0, 0);
    mainLay->setSpacing(0);

    // 1. 紧凑单行顶栏（高频视角/切片/色标/解释/截图 + 低频「工具 ▾」弹出面板）
    topBar_ = new QWidget(this);
    PaleoTheme::styleSurfaceContainer(topBar_, PaleoTheme::SurfaceRole::SurfaceAlt);
    auto *topLay = new QHBoxLayout(topBar_);
    topLay->setContentsMargins(PaleoTheme::tokens().spacingSm, 2, PaleoTheme::tokens().spacingSm, 2);
    topLay->setSpacing(PaleoTheme::tokens().spacingXs);

    btnIso_ = createToolBtn(tr("等轴"), tr("切换至等轴测视角"));
    btnTop_ = createToolBtn(tr("俯视"), tr("切换至俯视 (平面) 视角"));
    btnFront_ = createToolBtn(tr("正视"), tr("切换至正视视角"));
    btnSide_ = createToolBtn(tr("侧视"), tr("切换至侧视视角"));
    btnFit_ = createToolBtn(tr("复位"), tr("居中并重置相机视角"));

    topLay->addWidget(btnIso_);
    topLay->addWidget(btnTop_);
    topLay->addWidget(btnFront_);
    topLay->addWidget(btnSide_);
    topLay->addWidget(btnFit_);

    auto *sep = new QFrame(topBar_);
    sep->setFrameShape(QFrame::VLine);
    topLay->addWidget(sep);

    btnFrame_ = createToolBtn(tr("包围盒"), tr("显示/隐藏工区三维包围线框"), true, true);
    btnInline_ = createToolBtn(tr("IL"), tr("显示/隐藏纵测线 (Inline) 切片"), true, true);
    btnCrossline_ = createToolBtn(tr("XL"), tr("显示/隐藏横测线 (Crossline) 切片"), true, true);
    btnTime_ = createToolBtn(tr("Z"), tr("显示/隐藏水平时间 (Time) 切片"), true, true);

    topLay->addWidget(btnFrame_);
    topLay->addWidget(btnInline_);
    topLay->addWidget(btnCrossline_);
    topLay->addWidget(btnTime_);

    qualityLabel_ = new QLabel(topBar_);
    qualityLabel_->setObjectName(QStringLiteral("seismic3DLodLabel"));
    {
        QFont f = PaleoTheme::monoFont();
        f.setPointSize(PaleoTheme::tokens().labelPt);
        qualityLabel_->setFont(f);
    }
    qualityLabel_->setContentsMargins(PaleoTheme::tokens().spacingXs, 0,
                                      PaleoTheme::tokens().spacingXs, 0);
    PaleoTheme::styleTextRole(qualityLabel_, PaleoTheme::TextRole::Muted);
    qualityLabel_->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    qualityLabel_->setVisible(false);

    // 顶栏按钮按内容 Preferred 占位（不被挤成 0px），但单行最小宽约 700px；
    // 包进 PaleoToolRow（横向滚动、最小宽 0），窄 dock / 2×2 分屏可自由收窄。
    mainLay->addWidget(new PaleoToolRow(topBar_, this));

    // 2. Center Viewport（最大化垂直高度给三维 OpenGL 立体画布）
    viewport_ = new Seismic3DViewportWidget(this);
    viewport_->setObjectName(QStringLiteral("seismic3DViewport"));
    mainLay->addWidget(viewport_, 1);

    // 3. 单行三列紧凑滑块栏（IL / XL / Z 横排，把 3 行压缩为 1 行）
    buildBottomSliceBar(mainLay);

    // Connections - Toolbar
    connect(btnIso_, &QToolButton::clicked, this, [this]() {
        viewport_->setPresetView(SeismicCameraController::PresetView::Isometric);
    });
    connect(btnTop_, &QToolButton::clicked, this, [this]() {
        viewport_->setPresetView(SeismicCameraController::PresetView::Top);
    });
    connect(btnFront_, &QToolButton::clicked, this, [this]() {
        viewport_->setPresetView(SeismicCameraController::PresetView::Front);
    });
    connect(btnSide_, &QToolButton::clicked, this, [this]() {
        viewport_->setPresetView(SeismicCameraController::PresetView::Side);
    });
    connect(btnFit_, &QToolButton::clicked, this, [this]() {
        viewport_->fitToBounds();
    });

    connect(btnFrame_, &QToolButton::toggled, this, [this](bool checked) { agentBridge().noteUserField(QStringLiteral("frame")); viewport_->setFrameVisible(checked); });
    connect(btnInline_, &QToolButton::toggled, this, [this](bool checked) { agentBridge().noteUserField(QStringLiteral("plane:inline")); viewport_->setSlotVisible(SeismicSliceSlot::Inline, checked); });
    connect(btnCrossline_, &QToolButton::toggled, this, [this](bool checked) { agentBridge().noteUserField(QStringLiteral("plane:crossline")); viewport_->setSlotVisible(SeismicSliceSlot::Crossline, checked); });
    connect(btnTime_, &QToolButton::toggled, this, [this](bool checked) { agentBridge().noteUserField(QStringLiteral("plane:time")); viewport_->setSlotVisible(SeismicSliceSlot::Time, checked); });

    // Connections - Sliders & Spinboxes
    connect(inlineSlider_, &QSlider::valueChanged, inlineSpin_, &QSpinBox::setValue);
    connect(inlineSpin_, QOverload<int>::of(&QSpinBox::valueChanged), inlineSlider_, &QSlider::setValue);
    connect(inlineSlider_, &QSlider::valueChanged, this, &Seismic3DViewPanel::onInlineSliderChanged);

    connect(xlineSlider_, &QSlider::valueChanged, xlineSpin_, &QSpinBox::setValue);
    connect(xlineSpin_, QOverload<int>::of(&QSpinBox::valueChanged), xlineSlider_, &QSlider::setValue);
    connect(xlineSlider_, &QSlider::valueChanged, this, &Seismic3DViewPanel::onCrosslineSliderChanged);

    connect(timeSlider_, &QSlider::valueChanged, timeSpin_, &QSpinBox::setValue);
    connect(timeSpin_, QOverload<int>::of(&QSpinBox::valueChanged), timeSlider_, &QSlider::setValue);
    connect(timeSlider_, &QSlider::valueChanged, this, &Seismic3DViewPanel::onTimeSliderChanged);

    // LOD 交互（主线4）：按下即请求粗层，松手静止后升细层
    for (QSlider *slider : {inlineSlider_, xlineSlider_, timeSlider_}) {
        connect(slider, &QSlider::sliderPressed, this, &Seismic3DViewPanel::onSliderPressed);
        connect(slider, &QSlider::sliderReleased, this, &Seismic3DViewPanel::onSliderReleased);
    }
    lodRefineTimer_ = new QTimer(this);
    lodRefineTimer_->setSingleShot(true);
    lodRefineTimer_->setInterval(350);
    connect(lodRefineTimer_, &QTimer::timeout, this, [this]() {
        if (!pagedPath_.isEmpty() && activeLod_ != 0)
            switchLod(0, /*refreshAfter=*/true);
    });

    connect(viewport_, &Seismic3DViewportWidget::glReady, this, [this]() {
        auto vol = volume();
        if (!vol || !vol->IsLoaded()) return;
        // D7.1：GL 前设置的 TF 在 GL 就绪后补传 LUT（值纹理随切片重喂）
        if (tfActive_)
            viewport_->setTransferFunction(tf_.buildLutRgba(), true);
        if (!viewport_->isSlotReady(SeismicSliceSlot::Inline)) {
            requestSliceUpdate(SeismicSliceSlot::Inline, SgySliceType::Inline, currentInline());
        }
        if (!viewport_->isSlotReady(SeismicSliceSlot::Crossline)) {
            requestSliceUpdate(SeismicSliceSlot::Crossline, SgySliceType::Xline, currentCrossline());
        }
        if (!viewport_->isSlotReady(SeismicSliceSlot::Time)) {
            requestSliceUpdate(SeismicSliceSlot::Time, SgySliceType::Time, currentTimeSample());
        }
    });

    // D3.x 显示控制行（colormap/透明度/值域/体渲染/截图/帧率/相机书签）
    buildDisplayBar();

    // D3.2：切片面拖动 → 滑杆（重提取 + 广播 changed 信号联动 2D）
    connect(viewport_, &Seismic3DViewportWidget::sliceDragged, this,
            [this](SeismicSliceSlot slot, int newIndex) {
        if (slot == SeismicSliceSlot::Inline)
            inlineSlider_->setValue(newIndex);
        else if (slot == SeismicSliceSlot::Crossline)
            xlineSlider_->setValue(newIndex);
        else if (slot == SeismicSliceSlot::Time)
            timeSlider_->setValue(newIndex);
    });

    // D3.9 GL 看门狗：显示后 3 秒仍无 GL 上下文 → 2D 拼接回退（不崩不空白）。
    // 计时在首个 showEvent 才武装——3D dock 构造时是隐藏的，QOpenGLWidget
    // 要等真正可见才会建上下文，提前计时必误判成 GL 失败。
    glWatchTimer_ = new QTimer(this);
    glWatchTimer_->setSingleShot(true);
    glWatchTimer_->setInterval(3000);
    connect(glWatchTimer_, &QTimer::timeout, this, [this]() {
        if (viewport_->isGlReady())
            return;
        if (!viewport_->isVisible())
            return; // 又藏起来了——下次 showEvent 再武装
        // 工程加载期 GUI 线程拥塞：首帧 paint 可能晚于 3s 才调度，
        // initializeGL 未获机会时 isGlReady 为假是「没轮到」而非「建不出」。
        // 一次性判决会把可用 GL 永久处死（回退不可逆）——有界重试留给真失败。
        if (glWatchRetries_ < kGlWatchMaxRetries) {
            ++glWatchRetries_;
            glWatchTimer_->start();
            return;
        }
        activateFallback();
    });
}

// ---- D3.x 显示控制行 ----
// #554：按控件族机械拆分（构建+接线一体，可独立调用；入栏顺序不变）。
void Seismic3DViewPanel::buildBottomSliceBar(QVBoxLayout *mainLay) {
    auto *bottomBar = new QWidget(this);
    PaleoTheme::styleSurfaceContainer(bottomBar, PaleoTheme::SurfaceRole::Surface);
    auto *bottomLay = new QHBoxLayout(bottomBar);
    const auto &t = PaleoTheme::tokens();
    bottomLay->setContentsMargins(t.spacingSm, 3, t.spacingSm, 3);
    bottomLay->setSpacing(t.spacingXs);

    const QFont monoFont = PaleoTheme::monoFont();
    auto makeAxisLabel = [bottomBar](const QString &text, const QString &tip) {
        auto *lbl = new QLabel(text, bottomBar);
        QFont f = lbl->font();
        f.setWeight(QFont::Medium);
        lbl->setFont(f);
        lbl->setToolTip(tip);
        PaleoTheme::styleTextRole(lbl, PaleoTheme::TextRole::Normal);
        return lbl;
    };
    auto addSep = [bottomBar, bottomLay]() {
        auto *sep = new QFrame(bottomBar);
        sep->setFrameShape(QFrame::VLine);
        bottomLay->addWidget(sep);
    };

    // Inline
    bottomLay->addWidget(makeAxisLabel(tr("IL:"), tr("纵测线 (Inline) 索引")));
    inlineSlider_ = new QSlider(Qt::Horizontal, bottomBar);
    inlineSlider_->setObjectName(QStringLiteral("inlineSlider"));
    inlineSlider_->setMinimumWidth(48);
    inlineSpin_ = new QSpinBox(bottomBar);
    inlineSpin_->setObjectName(QStringLiteral("inlineSpin"));
    inlineSpin_->setFont(monoFont);
    paleo::ui::fitWidthAtLeast(inlineSpin_, 64);
    bottomLay->addWidget(inlineSlider_, 1);
    bottomLay->addWidget(inlineSpin_);

    addSep();

    // Crossline
    bottomLay->addWidget(makeAxisLabel(tr("XL:"), tr("横测线 (Crossline) 索引")));
    xlineSlider_ = new QSlider(Qt::Horizontal, bottomBar);
    xlineSlider_->setObjectName(QStringLiteral("xlineSlider"));
    xlineSlider_->setMinimumWidth(48);
    xlineSpin_ = new QSpinBox(bottomBar);
    xlineSpin_->setObjectName(QStringLiteral("xlineSpin"));
    xlineSpin_->setFont(monoFont);
    paleo::ui::fitWidthAtLeast(xlineSpin_, 64);
    bottomLay->addWidget(xlineSlider_, 1);
    bottomLay->addWidget(xlineSpin_);

    addSep();

    // Time
    bottomLay->addWidget(makeAxisLabel(tr("Z:"), tr("水平时间切片采样索引")));
    timeSlider_ = new QSlider(Qt::Horizontal, bottomBar);
    timeSlider_->setObjectName(QStringLiteral("timeSlider"));
    timeSlider_->setMinimumWidth(48);
    timeSpin_ = new QSpinBox(bottomBar);
    timeSpin_->setObjectName(QStringLiteral("timeSpin"));
    timeSpin_->setFont(monoFont);
    paleo::ui::fitWidthAtLeast(timeSpin_, 64);
    timeMsLabel_ = new QLabel(QStringLiteral("0.0 ms"), bottomBar);
    timeMsLabel_->setObjectName(QStringLiteral("timeMsLabel"));
    timeMsLabel_->setFont(monoFont);
    PaleoTheme::styleTextRole(timeMsLabel_, PaleoTheme::TextRole::Muted);
    timeMsLabel_->setFixedWidth(timeMsLabel_->fontMetrics().horizontalAdvance(QStringLiteral("99999.9 ms")) + timeMsLabel_->fontMetrics().averageCharWidth()); // #881
    bottomLay->addWidget(timeSlider_, 1);
    bottomLay->addWidget(timeSpin_);
    bottomLay->addWidget(timeMsLabel_);

    // 三列滑块 + 三个数值框的单行底栏同样包进 PaleoToolRow，避免硬撑窗格宽。
    mainLay->addWidget(new PaleoToolRow(bottomBar, this));
}

void Seismic3DViewPanel::ensureMemoryHintBar() {
    if (memoryHintBar_)
        return;
    const auto &t = PaleoTheme::tokens();
    memoryHintBar_ = new QWidget(this);
    memoryHintBar_->setObjectName(QStringLiteral("seismic3DMemoryHintBar"));
    PaleoTheme::styleSurfaceContainer(memoryHintBar_, PaleoTheme::SurfaceRole::SurfaceAlt);
    auto *lay = new QHBoxLayout(memoryHintBar_);
    lay->setContentsMargins(t.spacingSm, 2, t.spacingSm, 2);
    lay->setSpacing(t.spacingXs);

    memoryHintLabel_ = new QLabel(memoryHintBar_);
    memoryHintLabel_->setFont(PaleoTheme::bodyFont(t.labelPt));
    PaleoTheme::styleTextRole(memoryHintLabel_, PaleoTheme::TextRole::Warning);
    memoryHintLabel_->setWordWrap(false);
    memoryHintLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    lay->addWidget(memoryHintLabel_, 1);

    auto *btnDismiss = createToolBtn(QStringLiteral("×"), tr("收起提示"));
    btnDismiss->setObjectName(QStringLiteral("btnDismissMemoryHint"));
    connect(btnDismiss, &QToolButton::clicked, memoryHintBar_, &QWidget::hide);
    lay->addWidget(btnDismiss);

    if (auto *mainLay = qobject_cast<QVBoxLayout *>(layout()))
        mainLay->addWidget(memoryHintBar_);
}

void Seismic3DViewPanel::buildDisplayBar() {
    auto *toolsMenu = new QMenu(this);
    displayBar_ = new QWidget(toolsMenu);
    PaleoTheme::styleSurfaceContainer(displayBar_, PaleoTheme::SurfaceRole::Surface);
    auto *panelLay = new QVBoxLayout(displayBar_);
    const auto &t = PaleoTheme::tokens();
    panelLay->setContentsMargins(t.spacingSm, t.spacingSm, t.spacingSm, t.spacingSm);
    panelLay->setSpacing(t.spacingXs);

    auto makeRow = [panelLay, &t]() {
        auto *row = new QHBoxLayout();
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(t.spacingXs);
        panelLay->addLayout(row);
        return row;
    };

    auto *colorLay = makeRow();
    auto *renderLay = makeRow();
    auto *sweepLay = makeRow();
    auto *viewLay = makeRow();

    buildColorControls(colorLay, displayBar_);      // D3.5/D3.3 色标 + 透明度/值域
    buildRenderControls(renderLay, displayBar_);    // D7.1/D3.1/D7.2/D7.3 TF/体渲染/剖面/解释
    buildSweepControls(sweepLay, displayBar_);      // D7.4 扫掠
    buildViewControls(viewLay, displayBar_);        // D3.10/D3.6/D3.7 帧率/书签/截图

    auto *wa = new QWidgetAction(toolsMenu);
    wa->setDefaultWidget(displayBar_);
    toolsMenu->addAction(wa);

    btnToolsMenu_ = createToolBtn(tr("工具"), tr("显示参数、传递函数、体渲染、斜剖面/栅栏、扫掠动画与视角书签"));
    btnToolsMenu_->setObjectName(QStringLiteral("btn3dToolsMenu"));
    btnToolsMenu_->setPopupMode(QToolButton::InstantPopup);
    btnToolsMenu_->setMenu(toolsMenu);

    // 将高频色标、解释层位菜单、截图与「工具 ▾」收口至单行 topBar_
    if (auto *topLay = qobject_cast<QHBoxLayout *>(topBar_->layout())) {
        colorLay->removeWidget(cboColorMap_);
        renderLay->removeWidget(btnOverlay_);
        viewLay->removeWidget(btnShot_);
        auto *sep = new QFrame(topBar_);
        sep->setFrameShape(QFrame::VLine);
        topLay->addWidget(sep);
        cboColorMap_->setParent(topBar_);
        cboColorMap_->setToolTip(tr("三维切片色标"));
        topLay->addWidget(cboColorMap_);
        btnOverlay_->setParent(topBar_);
        topLay->addWidget(btnOverlay_);
        btnShot_->setParent(topBar_);
        topLay->addWidget(btnShot_);
        topLay->addWidget(btnToolsMenu_);
        topLay->addStretch(1);
        topLay->addWidget(qualityLabel_);
    }
}

// D3.5 colormap（默认引擎预烘焙 + 8 预设 + 自定义）+ D3.3 透明度/值域
void Seismic3DViewPanel::buildColorControls(QHBoxLayout *lay, QWidget *bar) {
    cboColorMap_ = new QComboBox(bar);
    cboColorMap_->setObjectName(QStringLiteral("cbo3dColorMap"));
    cboColorMap_->addItem(tr("默认（引擎）"));
    cboColorMap_->addItems(Seismic3DColorMap::presetNames());
    cboColorMap_->addItem(tr("自定义…"));
    lay->addWidget(cboColorMap_);
    btnCmapEdit_ = createToolBtn(tr("编辑…"), tr("自定义 colormap 控制点（位置→颜色）"));
    lay->addWidget(btnCmapEdit_);
    auto *lblAlpha = new QLabel(tr("透明度:"), bar);
    PaleoTheme::styleMutedCaption(lblAlpha);
    lay->addWidget(lblAlpha);
    sliderAlpha_ = new QSlider(Qt::Horizontal, bar);
    sliderAlpha_->setRange(10, 100);
    sliderAlpha_->setValue(100);
    paleo::ui::fitWidthAtLeast(sliderAlpha_, 70);
    lay->addWidget(sliderAlpha_);
    auto *lblRange = new QLabel(tr("值域:"), bar);
    PaleoTheme::styleMutedCaption(lblRange);
    lay->addWidget(lblRange);
    spinRangeMin_ = new QDoubleSpinBox(bar);
    spinRangeMin_->setRange(0.0, 0.9);
    spinRangeMin_->setSingleStep(0.05);
    spinRangeMin_->setValue(0.0);
    paleo::ui::fitWidthAtLeast(spinRangeMin_, 64);
    spinRangeMax_ = new QDoubleSpinBox(bar);
    spinRangeMax_->setRange(0.1, 1.0);
    spinRangeMax_->setSingleStep(0.05);
    spinRangeMax_->setValue(1.0);
    paleo::ui::fitWidthAtLeast(spinRangeMax_, 64);
    lay->addWidget(spinRangeMin_);
    lay->addWidget(new QLabel(QStringLiteral("–"), bar));
    lay->addWidget(spinRangeMax_);
    connect(cboColorMap_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (idx >= cboColorMap_->count() - 1) {
            openCustomColorMapEditor(); // 标签先拨回上一档，避免「自定义…」对不上画面
            return;
        }
        agentBridge().noteUserField(QStringLiteral("color"));
        if (idx <= 0) {
            customCmapActive_ = false;
            cboColorMap_->setProperty("paleo.cmapApplied", idx);
            // 默认：恢复引擎预烘焙 rgba（缓存里保留的原始副本重传）
            for (int slot = 0; slot < 3; ++slot)
                if (cachedReady_[static_cast<std::size_t>(slot)])
                    recolorizeSlice(static_cast<SeismicSliceSlot>(slot));
            return;
        }
        cmap_ = Seismic3DColorMap::preset(cboColorMap_->itemText(idx));
        customCmapActive_ = true;
        cboColorMap_->setProperty("paleo.cmapApplied", idx);
        for (int slot = 0; slot < 3; ++slot)
            if (cachedReady_[static_cast<std::size_t>(slot)])
                recolorizeSlice(static_cast<SeismicSliceSlot>(slot));
    });
    connect(btnCmapEdit_, &QToolButton::clicked, this, [this]() {
        // QWidgetAction 内按钮不会自动收起父 QMenu；先关闭「工具」弹出面板，
        // 避免 Qt::Popup 抓取与模态对话框争抢焦点。
        if (btnToolsMenu_ && btnToolsMenu_->menu())
            btnToolsMenu_->menu()->close();
        // 控制点编辑：每行 "位置 颜色(#RRGGBB)"，0=负峰 1=正峰
        PaleoDialog dlg(this);
        dlg.setHeaderTitle(tr("自定义 colormap 控制点（位置 0..1，颜色 #RRGGBB）"));
        auto *edit = new QTextEdit(&dlg);
        edit->setFont(PaleoTheme::monoFont(PaleoTheme::tokens().bodyPt));
        QStringList lines;
        for (const auto &stop : cmap_.stops())
            lines << QStringLiteral("%1 %2").arg(stop.pos, 0, 'f', 2)
                         .arg(QColor(stop.color).name());
        if (lines.isEmpty())
            lines << QStringLiteral("0.00 #1976d2\n0.50 #ffffff\n1.00 #dc2626");
        edit->setPlainText(lines.join(QLatin1Char('\n')));
        dlg.contentLayout()->addWidget(edit, 1);
        if (dlg.exec() != QDialog::Accepted)
            return;
        QVector<Seismic3DColorStop> stops;
        const auto rows = edit->toPlainText().split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        for (const QString &row : rows) {
            const auto parts = row.simplified().split(QRegularExpression(QStringLiteral("[ ,\\t]+")), Qt::SkipEmptyParts);
            if (parts.size() != 2)
                continue;
            bool okP = false;
            const double pos = parts[0].toDouble(&okP);
            const QColor c(parts[1]);
            if (okP && c.isValid() && pos >= 0.0 && pos <= 1.0)
                stops.push_back({float(pos), c.rgba()});
        }
        if (stops.size() >= 2)
            applyCustomColorStops(stops);
        else
            showInlineWarning(tr("自定义色标至少需要两个合法控制点（位置 0..1，颜色 #RRGGBB），画面未改"));
    });
    connect(sliderAlpha_, &QSlider::valueChanged, this, [this](int v) {
        setSliceAlpha(v / 100.0f);
    });
    const auto rangeChanged = [this]() {
        setValueRange(float(spinRangeMin_->value()), float(spinRangeMax_->value()));
        if (!customCmapActive_) {
            customCmapActive_ = true; // 值域裁剪需要重着色路径
            if (cmap_.stops().isEmpty())
                cmap_ = Seismic3DColorMap::preset(QStringLiteral("红白蓝"));
        }
        for (int slot = 0; slot < 3; ++slot)
            if (cachedReady_[static_cast<std::size_t>(slot)])
                recolorizeSlice(static_cast<SeismicSliceSlot>(slot));
    };
    connect(spinRangeMin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
            [rangeChanged](double) { rangeChanged(); });
    connect(spinRangeMax_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
            [rangeChanged](double) { rangeChanged(); });
}

// D7.1 传递函数 / D3.1 体渲染堆叠 / D7.2 任意剖面 / D7.3 解释 overlay
void Seismic3DViewPanel::buildRenderControls(QHBoxLayout *lay, QWidget *bar) {
    // D7.1 传递函数（GPU LUT 体渲染）
    btnTf_ = createToolBtn(tr("传递函数"), tr("体渲染传递函数：色彩+不透明度 LUT 实时作用于 3D 体\n（GPU 侧取色，修改零取数零重烘焙）"), true);
    lay->addWidget(btnTf_);
    btnTfEdit_ = createToolBtn(tr("TF…"), tr("编辑传递函数曲线（不透明度分段线性）"));
    lay->addWidget(btnTfEdit_);
    // D3.1 体渲染（切片堆叠）
    btnStack_ = createToolBtn(tr("体渲染"), tr("切片堆叠体渲染：16 层水平切片半透明叠渲；\n拖动滑杆期间自动降到 4 层（交互降采样），静止后精渲"), true);
    lay->addWidget(btnStack_);
    // D7.2 任意剖面（两点斜剖面 / 多点栅栏）
    btnOblique_ = createToolBtn(tr("斜剖面"), tr("任意斜剖面：顶面拾取起止两点 → 后端取数 → 剖面贴入 3D 场景"), true);
    lay->addWidget(btnOblique_);
    btnFence_ = createToolBtn(tr("栅栏"), tr("栅栏剖面：顶面拾取多段折线，回车/双击提交 → 折线剖面贴入 3D 场景"), true);
    lay->addWidget(btnFence_);
    btnSectionClear_ = createToolBtn(tr("清除剖面"), tr("移除 3D 场景中的任意剖面与顶面路径线"));
    lay->addWidget(btnSectionClear_);
    // D7.3 解释 overlay：层位面/井轨迹/井名标注 checkable 菜单
    btnOverlay_ = createToolBtn(tr("解释"), tr("层位面/井轨迹/井名标注的 3D 叠显与显隐"));
    btnOverlay_->setObjectName(QStringLiteral("btn3dOverlayMenu"));
    overlayMenu_ = new QMenu(this);
    btnOverlay_->setPopupMode(QToolButton::InstantPopup);
    btnOverlay_->setMenu(overlayMenu_);
    lay->addWidget(btnOverlay_);
    connect(btnTf_, &QToolButton::toggled, this, [this](bool on) {
        setTransferFunctionEnabled(on);
    });
    // D7.2 任意剖面：斜剖面/栅栏互斥；拾取结束（提交/取消）回写按钮态。
    // D-07（full-audit-20261020）：无体不可入拾取时按钮弹回——按钮态必须
    // 反映可操作真值，不得卡按下态等一个不会来的 sectionPickModeChanged。
    connect(btnOblique_, &QToolButton::toggled, this, [this](bool on) {
        if (on) {
            btnFence_->setChecked(false);
            if (!enterObliqueSectionPick()) {
                btnOblique_->setChecked(false);
                showInlineWarning(tr("斜剖面拾取需要先加载地震体"));
            }
        } else if (viewport_ && viewport_->isSectionPickMode()) {
            viewport_->setSectionPickMode(false);
        }
    });
    connect(btnFence_, &QToolButton::toggled, this, [this](bool on) {
        if (on) {
            btnOblique_->setChecked(false);
            if (!enterFenceSectionPick()) {
                btnFence_->setChecked(false);
                showInlineWarning(tr("栅栏剖面拾取需要先加载地震体"));
            }
        } else if (viewport_ && viewport_->isSectionPickMode()) {
            viewport_->setSectionPickMode(false);
        }
    });
    if (viewport_) {
        QObject::connect(viewport_, &Seismic3DViewportWidget::sectionPickModeChanged,
                         this, [this](bool active) {
                             if (!active) {
                                 btnOblique_->setChecked(false);
                                 btnFence_->setChecked(false);
                             }
                         });
        QObject::connect(viewport_, &Seismic3DViewportWidget::sectionPathCommitted,
                         this, [this](const std::vector<glm::ivec2> &points) {
                             requestLineSection(points);
                         });
    }
    connect(btnSectionClear_, &QToolButton::clicked, this, [this]() {
        clearLineSection();
    });
    connect(btnTfEdit_, &QToolButton::clicked, this, [this]() {
        // QWidgetAction 内按钮不会自动收起父 QMenu；先关闭「工具」弹出面板，
        // 避免 Qt::Popup 抓取与模态对话框争抢焦点。
        if (btnToolsMenu_ && btnToolsMenu_->menu())
            btnToolsMenu_->menu()->close();
        // 编辑器对话框：预设 + 曲线（变更实时生效——每拖一下只重传 256B LUT）
        if (!tf_.isValid())
            tf_ = Seismic3DTransferFunction::preset(QStringLiteral("均匀半透明"));
        PaleoDialog dlg(this);
        dlg.setHeaderTitle(tr("体渲染传递函数（0=负峰 1=正峰）"));
        dlg.setModal(false);
        dlg.setAcceptButton(QString());
        dlg.setRejectButton(tr("关闭"));
        auto *presetRow = new QWidget(&dlg);
        auto *presetLay = new QHBoxLayout(presetRow);
        presetLay->setContentsMargins(0, 0, 0, 0);
        presetLay->setSpacing(PaleoTheme::tokens().spacingXs);
        presetLay->addWidget(new QLabel(tr("预设:"), presetRow));
        auto *cboPreset = new QComboBox(presetRow);
        cboPreset->addItem(QString());
        cboPreset->addItems(Seismic3DTransferFunction::presetNames());
        presetLay->addWidget(cboPreset);
        dlg.addHeaderWidget(presetRow);
        auto *editor = new Seismic3DTfEditorWidget(&dlg);
        editor->setTransferFunction(tf_);
        dlg.contentLayout()->addWidget(editor, 1);
        auto *hint = new QLabel(
            tr("拖圆点调位置/不透明度；双击插入停靠点；右键删除。"), &dlg);
        PaleoTheme::styleMutedCaption(hint);
        dlg.contentLayout()->addWidget(hint);
        connect(cboPreset, &QComboBox::activated, this, [this, editor](int idx) {
            if (idx <= 0)
                return;
            const auto tf = Seismic3DTransferFunction::preset(
                Seismic3DTransferFunction::presetNames().value(idx - 1));
            editor->setTransferFunction(tf);
            setTransferFunction(tf);
        });
        connect(editor, &Seismic3DTfEditorWidget::transferFunctionChanged, this,
                [this](const Seismic3DTransferFunction &tf) {
                    setTransferFunction(tf); // 实时（拖动中逐帧生效）
                });
        dlg.exec();
    });
    connect(btnStack_, &QToolButton::toggled, this, [this](bool on) {
        setStackModeEnabled(on);
    });
}

// D7.4 扫掠动画：轴向 + 帧率 + 播放/暂停 + PNG 序列导出
void Seismic3DViewPanel::buildSweepControls(QHBoxLayout *lay, QWidget *bar) {
    cboSweepAxis_ = new QComboBox(bar);
    cboSweepAxis_->setObjectName(QStringLiteral("cbo3dSweepAxis"));
    cboSweepAxis_->addItem(tr("T"));
    cboSweepAxis_->addItem(tr("IL"));
    cboSweepAxis_->addItem(tr("XL"));
    cboSweepAxis_->setToolTip(tr("扫掠轴向：时间切片 / 纵测线 / 横测线"));
    paleo::ui::fitWidthAtLeast(cboSweepAxis_, 48);
    lay->addWidget(cboSweepAxis_);
    spinSweepFps_ = new QSpinBox(bar);
    spinSweepFps_->setObjectName(QStringLiteral("spin3dSweepFps"));
    spinSweepFps_->setRange(1, 30);
    spinSweepFps_->setValue(8);
    spinSweepFps_->setSuffix(tr(" fps"));
    spinSweepFps_->setToolTip(tr("扫掠帧率（播放中可调，即时生效）"));
    paleo::ui::fitWidthAtLeast(spinSweepFps_, 64);
    lay->addWidget(spinSweepFps_);
    btnSweepPlay_ = createToolBtn(tr("扫掠"), tr("切片动画扫掠：按轴向逐帧推进\n（当前帧异步取数 + 前向预取，UI 不阻塞）"), true);
    lay->addWidget(btnSweepPlay_);
    btnSweepExport_ = createToolBtn(tr("导出序列"), tr("选择目录并导出扫掠 PNG 序列（frame_NNNNN.png）"));
    lay->addWidget(btnSweepExport_);
    connect(btnSweepPlay_, &QToolButton::toggled, this, [this](bool on) {
        if (on) {
            const SgySliceType axis = cboSweepAxis_->currentIndex() == 1
                ? SgySliceType::Inline
                : (cboSweepAxis_->currentIndex() == 2 ? SgySliceType::Xline
                                                      : SgySliceType::Time);
            startSweep(axis, spinSweepFps_->value());
            if (!isSweepRunning()) // 无体/空轴——按钮弹回
                btnSweepPlay_->setChecked(false);
        } else {
            pauseSweep();
        }
    });
    connect(cboSweepAxis_, QOverload<int>::of(&QComboBox::activated), this, [this](int idx) {
        if (!isSweepRunning())
            return;
        const SgySliceType axis = idx == 1
            ? SgySliceType::Inline
            : (idx == 2 ? SgySliceType::Xline : SgySliceType::Time);
        startSweep(axis, spinSweepFps_->value()); // 换轴重起
    });
    connect(spinSweepFps_, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int fps) {
        if (sweepTimer_ && sweepTimer_->isActive())
            sweepTimer_->setInterval(1000 / std::clamp(fps, 1, 60));
    });
    connect(btnSweepExport_, &QToolButton::clicked, this, [this]() {
        // QWidgetAction 内按钮不会自动收起父 QMenu；先关闭「工具」弹出面板，
        // 避免 Qt::Popup 抓取与模态对话框争抢焦点。
        if (btnToolsMenu_ && btnToolsMenu_->menu())
            btnToolsMenu_->menu()->close();
        const QString dir = PaleoFileDialog::getExistingDirectory(
            this, tr("选择扫掠 PNG 序列导出目录"));
        if (dir.isEmpty())
            return;
        setSweepExportDir(dir);
        paleo::qgis::logMessage(
            tr("扫掠序列将导出到：%1（frame_NNNNN.png，播放期间逐帧落盘）").arg(dir),
            QStringLiteral("Seismic3D"), paleo::qgis::LogLevel::Info);
    });
}

// D3.10 帧率（debug）+ D3.6 相机书签 + D3.7 截图
void Seismic3DViewPanel::buildViewControls(QHBoxLayout *lay, QWidget *bar) {
    chkFps_ = new QCheckBox(tr("fps"), bar);
    chkFps_->setFont(PaleoTheme::bodyFont(PaleoTheme::tokens().labelPt));
    PaleoTheme::styleTextRole(chkFps_, PaleoTheme::TextRole::Muted);
    chkFps_->setToolTip(tr("显示帧率读数（调试）"));
    lay->addWidget(chkFps_);
    lay->addStretch();
    auto *lblCam = new QLabel(tr("视角:"), bar);
    PaleoTheme::styleMutedCaption(lblCam);
    lay->addWidget(lblCam);
    cboCamBookmark_ = new QComboBox(bar);
    paleo::ui::fitWidthAtLeast(cboCamBookmark_, 90);
    lay->addWidget(cboCamBookmark_);
    btnCamSave_ = createToolBtn(tr("存"), tr("保存当前视角为书签"));
    btnCamDel_ = createToolBtn(tr("删"), tr("删除选中的视角书签"));
    lay->addWidget(btnCamSave_);
    lay->addWidget(btnCamDel_);
    btnShot_ = createToolBtn(tr("截图"), tr("导出当前三维视口为 PNG"));
    btnShot_->setObjectName(QStringLiteral("btn3dScreenshot"));
    lay->addWidget(btnShot_);
    connect(chkFps_, &QCheckBox::toggled, viewport_, &Seismic3DViewportWidget::setFpsVisible);
    connect(btnShot_, &QToolButton::clicked, this, [this]() {
        if (fallbackActive_) {
            PaleoNotify::information(this, tr("三维截图"), tr("当前处于 2D 回退模式，请使用右键另存。"));
            return;
        }
        const QString path = PaleoFileDialog::getSaveFileName(
            this, tr("导出三维视口截图"), QStringLiteral("seismic3d.png"),
            tr("PNG 图像 (*.png)"));
        if (path.isEmpty())
            return;
        const QImage img = viewport_->grabViewportImage();
        if (img.isNull()) {
            PaleoNotify::warning(this, tr("截图失败"), tr("OpenGL 帧缓冲不可用。"));
            return;
        }
        if (img.save(path, "PNG"))
            PaleoNotify::information(this, tr("已导出"), tr("三维视口已保存到:\n%1").arg(path));
        else
            PaleoNotify::critical(this, tr("导出失败"), tr("保存 PNG 失败。"));
    });
    connect(btnCamSave_, &QToolButton::clicked, this, [this]() {
        // QWidgetAction 内按钮不会自动收起父 QMenu；先关闭「工具」弹出面板，
        // 避免 Qt::Popup 抓取与模态对话框争抢焦点。
        if (btnToolsMenu_ && btnToolsMenu_->menu())
            btnToolsMenu_->menu()->close();
        PaleoPrompt::TextOptions opt;
        opt.text = tr("视角 %1").arg(camBookmarks_.size() + 1);
        const auto entered = PaleoPrompt::getText(this, tr("保存视角书签"), tr("视角名："), opt);
        if (!entered || entered->trimmed().isEmpty())
            return;
        const QString name = *entered;
        saveCameraBookmark(name.trimmed());
    });
    connect(btnCamDel_, &QToolButton::clicked, this, [this]() {
        const int idx = cboCamBookmark_->currentIndex();
        if (idx < 0 || idx >= camBookmarks_.size())
            return;
        camBookmarks_.removeAt(idx);
        cboCamBookmark_->removeItem(idx);
        persistCameraBookmarks(); // 持久化重写（与保存侧同一序列化点）
    });
    connect(cboCamBookmark_, QOverload<int>::of(&QComboBox::activated), this, [this](int idx) {
        applyCameraBookmark(idx);
    });
    // 恢复持久化的相机书签（#463：与保存侧按当前字段集对称——name + 6 个
    // 数字段 yaw,pitch,distance,target.x,target.y,target.z。字段演进不得让
    // 用户书签跨会话清空：缺失字段按 CameraState 默认补齐并计 warning，
    // 未知多余字段忽略；无法解析的条目单独跳过，其余书签照常恢复。）
    QSettings settings;
    const QStringList entries = settings.value(QStringLiteral("seismic/3dCamBookmarks")).toStringList();
    QList<CamBookmark> restored;
    constexpr int kNumericFields = 6;    // 当前格式
    constexpr int kLegacyNumericFields = 5; // 5 字段退化输入（防御性宽容：仓库历史无此格式，纯损坏/前向容错）
    int padded = 0, extraIgnored = 0, skipped = 0;
    const SeismicCameraController::CameraState defaults{};
    for (const QString &e : entries) {
        const qsizetype separator = e.lastIndexOf(QLatin1Char('|'));
        if (separator <= 0) {
            ++skipped;
            continue;
        }
        const auto nums = e.mid(separator + 1).split(QLatin1Char(','));
        bool numOk = nums.size() >= kLegacyNumericFields;
        float fields[kNumericFields] = {defaults.yaw, defaults.pitch, defaults.distance,
                                        defaults.target.x, defaults.target.y, defaults.target.z};
        for (int i = 0; numOk && i < qMin<int>(nums.size(), kNumericFields); ++i)
            fields[i] = nums[i].toFloat(&numOk);
        if (!numOk) {
            ++skipped; // 结构坏/字段数低于已知旧格式/非数字——只丢这一条
            continue;
        }
        if (nums.size() < kNumericFields) {
            ++padded; // 旧格式：缺失尾部字段保持默认（如 target.z = 0）
        } else if (nums.size() > kNumericFields) {
            ++extraIgnored; // 未来新增字段（降级读旧版二进制）——忽略未知尾部
        }
        CamBookmark bm;
        bm.name = e.left(separator);
        bm.state.yaw = fields[0];
        bm.state.pitch = fields[1];
        bm.state.distance = fields[2];
        bm.state.target = glm::vec3(fields[3], fields[4], fields[5]);
        restored.append(bm);
    }
    if (padded || extraIgnored || skipped)
        qWarning() << "seismic/3dCamBookmarks restored with legacy-padded entries:"
                   << padded << ", unknown extra fields ignored:" << extraIgnored
                   << ", unparseable entries skipped:" << skipped;
    for (const CamBookmark &bm : std::as_const(restored)) {
        camBookmarks_.append(bm);
        cboCamBookmark_->addItem(bm.name);
    }
}

} // namespace seismic
