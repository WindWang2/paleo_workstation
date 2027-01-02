// 层：视图
#include "seismic3dinspectorwidget.h"

#include "../common/fitwidth.h"
#include "../paleofiledialog.h"
#include "../paleoprompt.h"
#include "../paleotheme.h"
#include "../paleotheme_tokens.h"
#include "seismic3dviewpanel.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDoubleSpinBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace seismic {
namespace {

QToolButton *makePillBtn(const QString &text, const QString &tip, QWidget *parent,
                         bool checkable = true) {
    auto *b = new QToolButton(parent);
    b->setText(text);
    b->setToolTip(tip);
    b->setCheckable(checkable);
    b->setAutoRaise(false);
    b->setFocusPolicy(Qt::TabFocus);
    b->setFont(PaleoTheme::bodyFont(PaleoTheme::tokens().labelPt));
    return b;
}

QFrame *makeSectionDivider(QWidget *parent) {
    auto *f = new QFrame(parent);
    f->setFrameShape(QFrame::HLine);
    f->setFrameShadow(QFrame::Plain);
    return f;
}

} // namespace

Seismic3DHistogramCanvas::Seismic3DHistogramCanvas(QWidget *parent)
    : QWidget(parent) {
    setMouseTracking(true);
    setMinimumHeight(156);
    setFocusPolicy(Qt::TabFocus);
    cmap_ = Seismic3DColorMap::preset(QStringLiteral("红白蓝"));
    tf_ = Seismic3DTransferFunction::preset(QStringLiteral("均匀半透明"));
}

void Seismic3DHistogramCanvas::setStats(const SeismicAmplitudeStats &stats) {
    stats_ = stats;
    update();
}

void Seismic3DHistogramCanvas::setClipWindow(float clipMin, float clipMax, bool perSliceMode) {
    clipMin_ = clipMin;
    clipMax_ = clipMax;
    perSliceMode_ = perSliceMode;
    update();
}

void Seismic3DHistogramCanvas::setColorMap(const Seismic3DColorMap &cmap) {
    cmap_ = cmap;
    update();
}

void Seismic3DHistogramCanvas::setTransferFunction(const Seismic3DTransferFunction &tf) {
    tf_ = tf.isValid() ? tf : Seismic3DTransferFunction::preset(QStringLiteral("均匀半透明"));
    update();
}

QRect Seismic3DHistogramCanvas::histRect() const {
    const auto &t = PaleoTheme::tokens();
    const int barH = 18;
    const int gap = t.spacingSm;
    const int labelH = 14;
    return QRect(t.spacingSm, t.spacingSm,
                 std::max(40, width() - t.spacingSm * 2),
                 std::max(40, height() - t.spacingSm * 2 - barH - gap - labelH));
}

QRect Seismic3DHistogramCanvas::stopBarRect() const {
    const auto &t = PaleoTheme::tokens();
    const int barH = 18;
    return QRect(t.spacingSm, height() - t.spacingSm - barH,
                 std::max(40, width() - t.spacingSm * 2), barH);
}

float Seismic3DHistogramCanvas::valueToX(float val) const {
    const QRect r = histRect();
    const float span = std::max(1e-6f, stats_.domMax - stats_.domMin);
    const float u = std::clamp((val - stats_.domMin) / span, 0.0f, 1.0f);
    return r.left() + u * r.width();
}

float Seismic3DHistogramCanvas::xToValue(float x) const {
    const QRect r = histRect();
    const float u = std::clamp((x - r.left()) / float(std::max(1, r.width())), 0.0f, 1.0f);
    return stats_.domMin + u * (stats_.domMax - stats_.domMin);
}

int Seismic3DHistogramCanvas::hitTfNode(const QPoint &pos) const {
    const QRect r = histRect();
    const auto &stops = tf_.stops();
    for (int i = stops.size() - 1; i >= 0; --i) {
        const QPointF pt(r.left() + stops[i].pos * r.width(),
                         r.bottom() - stops[i].alpha * r.height());
        if (std::hypot(pt.x() - pos.x(), pt.y() - pos.y()) <= 9.0)
            return i;
    }
    return -1;
}

int Seismic3DHistogramCanvas::hitColorStop(const QPoint &pos) const {
    const QRect sr = stopBarRect();
    if (!sr.adjusted(-6, -6, 6, 6).contains(pos))
        return -1;
    const auto &stops = cmap_.stops();
    for (int i = 0; i < stops.size(); ++i) {
        const float px = sr.left() + stops[i].pos * sr.width();
        if (std::abs(pos.x() - px) <= 8.0)
            return i;
    }
    return -1;
}

int Seismic3DHistogramCanvas::hitClipLine(const QPoint &pos) const {
    const QRect r = histRect();
    if (!r.adjusted(-8, 0, 8, 0).contains(pos))
        return -1;
    const float dMin = std::abs(pos.x() - valueToX(clipMin_));
    const float dMax = std::abs(pos.x() - valueToX(clipMax_));
    if (dMin > 9.0f && dMax > 9.0f)
        return -1;
    return dMin <= dMax ? 0 : 1;
}

void Seismic3DHistogramCanvas::paintEvent(QPaintEvent *) {
    QPainter p(this);
    const auto &t = PaleoTheme::tokens();
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRect hr = histRect();
    const QRect sr = stopBarRect();
    p.fillRect(hr, t.surfaceAlt);

    const float x0 = valueToX(clipMin_);
    const float x1 = valueToX(clipMax_);
    QColor bandCol = t.primary;
    bandCol.setAlpha(28);
    p.fillRect(QRectF(std::min(x0, x1), hr.top(), std::max(2.0f, std::abs(x1 - x0)), hr.height()),
               bandCol);

    // 64-bin amplitude histogram
    const float binW = float(hr.width()) / float(stats_.bins.size());
    for (std::size_t i = 0; i < stats_.bins.size(); ++i) {
        const float normH = stats_.valid ? std::pow(stats_.bins[i], 0.6f) : 0.0f;
        const float bh = normH * float(hr.height() - t.spacingXs);
        const float bx = hr.left() + float(i) * binW;
        const float centerVal = stats_.domMin + (float(i) + 0.5f) / 64.0f * (stats_.domMax - stats_.domMin);
        const bool inside = centerVal >= clipMin_ && centerVal <= clipMax_;
        p.fillRect(QRectF(bx, hr.bottom() - bh, std::max(1.0f, binW - 1.0f), bh),
                   inside ? t.textMuted : t.border);
    }

    // Clip lines (primary left, error right)
    p.setPen(QPen(perSliceMode_ ? t.warning : t.primary, 2));
    p.drawLine(QPointF(x0, hr.top()), QPointF(x0, hr.bottom()));
    p.setPen(QPen(perSliceMode_ ? t.warning : t.error, 2));
    p.drawLine(QPointF(x1, hr.top()), QPointF(x1, hr.bottom()));

    // Opacity TF polyline & nodes
    const auto &tfStops = tf_.stops();
    if (!tfStops.isEmpty()) {
        QPolygonF poly;
        for (const auto &st : tfStops)
            poly << QPointF(hr.left() + st.pos * hr.width(), hr.bottom() - st.alpha * hr.height());
        p.setPen(QPen(t.text, 2));
        p.drawPolyline(poly);
        for (const auto &pt : poly) {
            p.setBrush(t.surface);
            p.setPen(QPen(t.primary, 2));
            p.drawEllipse(pt, 4.5, 4.5);
        }
    }
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(t.border, 1));
    p.drawRect(hr);

    // Axis min / zero / max labels
    p.setFont(PaleoTheme::monoFont(t.labelPt));
    p.setPen(t.textMuted);
    const QRect lblRow(hr.left(), hr.bottom() + 2, hr.width(), 14);
    p.drawText(lblRow, Qt::AlignLeft | Qt::AlignVCenter, QString::number(stats_.domMin, 'f', 1));
    p.drawText(lblRow, Qt::AlignHCenter | Qt::AlignVCenter,
               stats_.bipolar ? QStringLiteral("0") : tr("中值"));
    p.drawText(lblRow, Qt::AlignRight | Qt::AlignVCenter, QString::number(stats_.domMax, 'f', 1));

    // Visual colormap stop bar
    const auto lut = cmap_.buildLut();
    QImage strip(std::max(1, sr.width()), std::max(1, sr.height()), QImage::Format_ARGB32_Premultiplied);
    for (int x = 0; x < strip.width(); ++x) {
        const int idx = std::clamp(static_cast<int>(float(x) / float(std::max(1, strip.width() - 1)) * 255.0f + 0.5f),
                                   0, 255);
        const QRgb c = lut[static_cast<std::size_t>(idx)];
        for (int y = 0; y < strip.height(); ++y)
            strip.setPixel(x, y, c);
    }
    p.drawImage(sr, strip);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(t.border, 1));
    p.drawRect(sr);

    for (const auto &st : cmap_.stops()) {
        const float px = sr.left() + st.pos * sr.width();
        p.setBrush(QColor(st.color));
        p.setPen(QPen(t.surface, 2));
        p.drawEllipse(QPointF(px, sr.center().y()), 5.0, 5.0);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(t.text, 1));
        p.drawEllipse(QPointF(px, sr.center().y()), 5.5, 5.5);
    }
}

void Seismic3DHistogramCanvas::mousePressEvent(QMouseEvent *event) {
    if (event->button() != Qt::LeftButton)
        return;
    const QPoint pos = event->position().toPoint();
    const int stopIdx = hitColorStop(pos);
    if (stopIdx >= 0) {
        const QColor cur(cmap_.stops().at(stopIdx).color);
        const QColor picked = QColorDialog::getColor(cur, this, tr("选择色标控制点颜色"));
        if (picked.isValid())
            emit colorStopEdited(stopIdx, picked.rgba());
        return;
    }
    const int nodeIdx = hitTfNode(pos);
    if (nodeIdx >= 0) {
        dragKind_ = DragKind::TfNode;
        dragNode_ = nodeIdx;
        return;
    }
    const int clipHit = hitClipLine(pos);
    if (clipHit == 0)
        dragKind_ = DragKind::ClipMin;
    else if (clipHit == 1)
        dragKind_ = DragKind::ClipMax;
}

void Seismic3DHistogramCanvas::mouseMoveEvent(QMouseEvent *event) {
    const QPoint pos = event->position().toPoint();
    if (dragKind_ == DragKind::None) {
        if (hitColorStop(pos) >= 0)
            setCursor(Qt::PointingHandCursor);
        else if (hitTfNode(pos) >= 0)
            setCursor(Qt::SizeAllCursor);
        else if (hitClipLine(pos) >= 0)
            setCursor(Qt::SizeHorCursor);
        else
            setCursor(Qt::ArrowCursor);
        return;
    }
    const QRect hr = histRect();
    if (dragKind_ == DragKind::TfNode && dragNode_ >= 0) {
        const float u = std::clamp(float(pos.x() - hr.left()) / float(std::max(1, hr.width())), 0.0f, 1.0f);
        const float a = std::clamp(float(hr.bottom() - pos.y()) / float(std::max(1, hr.height())), 0.0f, 1.0f);
        tf_.setStopPos(dragNode_, u);
        tf_.setStopAlpha(dragNode_, a);
        update();
        emit transferFunctionEdited(tf_);
    } else if (dragKind_ == DragKind::ClipMin) {
        const float v = xToValue(float(pos.x()));
        clipMin_ = v;
        update();
        emit clipDragged(clipMin_, clipMax_, true);
    } else if (dragKind_ == DragKind::ClipMax) {
        const float v = xToValue(float(pos.x()));
        clipMax_ = v;
        update();
        emit clipDragged(clipMin_, clipMax_, false);
    }
}

void Seismic3DHistogramCanvas::mouseReleaseEvent(QMouseEvent *) {
    dragKind_ = DragKind::None;
    dragNode_ = -1;
}

void Seismic3DHistogramCanvas::mouseDoubleClickEvent(QMouseEvent *event) {
    const QPoint pos = event->position().toPoint();
    const QRect hr = histRect();
    if (!hr.contains(pos) || hitTfNode(pos) >= 0)
        return;
    const float u = std::clamp(float(pos.x() - hr.left()) / float(std::max(1, hr.width())), 0.0f, 1.0f);
    const float a = std::clamp(float(hr.bottom() - pos.y()) / float(std::max(1, hr.height())), 0.0f, 1.0f);
    const auto lut = cmap_.buildLut();
    const QRgb c = lut[static_cast<std::size_t>(std::clamp(int(u * 255.0f + 0.5f), 0, 255))];
    tf_.addStop(u, c, a);
    update();
    emit transferFunctionEdited(tf_);
}

void Seismic3DHistogramCanvas::contextMenuEvent(QContextMenuEvent *event) {
    const int nodeIdx = hitTfNode(event->pos());
    if (nodeIdx <= 0 || nodeIdx >= tf_.stops().size() - 1 || tf_.stops().size() <= 2) {
        QWidget::contextMenuEvent(event);
        return;
    }
    QMenu menu(this);
    QAction *del = menu.addAction(tr("删除不透明度控制点"));
    if (menu.exec(event->globalPos()) == del) {
        tf_.removeStop(nodeIdx);
        update();
        emit transferFunctionEdited(tf_);
    }
}

// ============================================================================
// Seismic3DInspectorWidget
// ============================================================================

Seismic3DInspectorWidget::Seismic3DInspectorWidget(QWidget *parent)
    : QWidget(parent) {
    setObjectName(QStringLiteral("seismic3dInspectorWidget"));
    buildUi();
    populateColorMaps();
}

void Seismic3DInspectorWidget::buildUi() {
    const auto &t = PaleoTheme::tokens();
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(t.spacingSm, t.spacingSm, t.spacingSm, t.spacingSm);
    root->setSpacing(t.spacingSm);

    buildColorSection(root);
    root->addWidget(makeSectionDivider(this));
    buildClipSection(root);
    root->addWidget(makeSectionDivider(this));
    buildSweepBookmarkSection(root);
    root->addStretch(1);

    wireSignals();
}

void Seismic3DInspectorWidget::buildColorSection(QVBoxLayout *root) {
    const auto &t = PaleoTheme::tokens();
    auto *hdr1 = new QHBoxLayout();
    hdr1->setContentsMargins(0, 0, 0, 0);
    auto *lbl1 = new QLabel(tr("色标方案"), this);
    PaleoTheme::styleSectionTitle(lbl1);
    lblCmapKind_ = new QLabel(tr("双极性振幅"), this);
    PaleoTheme::styleMutedCaption(lblCmapKind_);
    hdr1->addWidget(lbl1, 1);
    hdr1->addWidget(lblCmapKind_);
    root->addLayout(hdr1);

    cboColorMap_ = new QComboBox(this);
    cboColorMap_->setObjectName(QStringLiteral("insp3dColorMap"));
    root->addWidget(cboColorMap_);

    auto *polRow = new QHBoxLayout();
    polRow->setContentsMargins(0, 0, 0, 0);
    polRow->setSpacing(t.spacingXs);
    btnInvertCmap_ = makePillBtn(tr("反转色标"), tr("首尾翻转色带方向"), this);
    btnFlipPolarity_ = makePillBtn(tr("极性反转 (-1×)"), tr("翻转地震振幅正负号"), this);
    polRow->addWidget(btnInvertCmap_, 1);
    polRow->addWidget(btnFlipPolarity_, 1);
    root->addLayout(polRow);

    root->addWidget(makeSectionDivider(this));

    auto *hdr2 = new QHBoxLayout();
    hdr2->setContentsMargins(0, 0, 0, 0);
    auto *lbl2 = new QLabel(tr("直方图与不透明度"), this);
    PaleoTheme::styleSectionTitle(lbl2);
    cboTfPreset_ = new QComboBox(this);
    cboTfPreset_->setObjectName(QStringLiteral("insp3dTfPreset"));
    cboTfPreset_->addItem(tr("切片实色 (100%)"));
    cboTfPreset_->addItems(Seismic3DTransferFunction::presetNames());
    hdr2->addWidget(lbl2, 1);
    hdr2->addWidget(cboTfPreset_);
    root->addLayout(hdr2);

    histCanvas_ = new Seismic3DHistogramCanvas(this);
    root->addWidget(histCanvas_);

    auto *hint = new QLabel(tr("拖竖线调裁剪 · 拖圆点调透明 · 点色点改色"), this);
    PaleoTheme::styleMutedCaption(hint);
    root->addWidget(hint);
}

void Seismic3DInspectorWidget::buildClipSection(QVBoxLayout *root) {
    const auto &t = PaleoTheme::tokens();
    auto *hdr3 = new QHBoxLayout();
    hdr3->setContentsMargins(0, 0, 0, 0);
    auto *lbl3 = new QLabel(tr("物理振幅裁剪 (Clip)"), this);
    PaleoTheme::styleSectionTitle(lbl3);
    chkSymmetric_ = new QCheckBox(tr("零点对称"), this);
    chkSymmetric_->setChecked(true);
    hdr3->addWidget(lbl3, 1);
    hdr3->addWidget(chkSymmetric_);
    root->addLayout(hdr3);

    auto *pillRow = new QHBoxLayout();
    pillRow->setContentsMargins(0, 0, 0, 0);
    pillRow->setSpacing(t.spacingXs);
    btnClipP99_ = makePillBtn(QStringLiteral("±P99"), tr("全局 99% 分位对称裁剪（推荐）"), this);
    btnClipP98_ = makePillBtn(QStringLiteral("±P98"), tr("全局 98% 分位对称裁剪"), this);
    btnClipP95_ = makePillBtn(QStringLiteral("±P95"), tr("全局 95% 分位对称裁剪"), this);
    btnClipRms3_ = makePillBtn(QStringLiteral("±3σ"), tr("全局 ±3×RMS 裁剪"), this);
    btnClipSliceMax_ = makePillBtn(tr("单片Max"), tr("旧版对照：每切片独立按最大值缩放"), this);
    for (auto *b : {btnClipP99_, btnClipP98_, btnClipP95_, btnClipRms3_, btnClipSliceMax_})
        pillRow->addWidget(b);
    root->addLayout(pillRow);

    auto *rangeRow = new QHBoxLayout();
    rangeRow->setContentsMargins(0, 0, 0, 0);
    rangeRow->setSpacing(t.spacingXs);
    spinClipMin_ = new QDoubleSpinBox(this);
    spinClipMin_->setDecimals(2);
    spinClipMin_->setRange(-1e9, 1e9);
    spinClipMin_->setFont(PaleoTheme::monoFont(t.labelPt));
    spinClipMax_ = new QDoubleSpinBox(this);
    spinClipMax_->setDecimals(2);
    spinClipMax_->setRange(-1e9, 1e9);
    spinClipMax_->setFont(PaleoTheme::monoFont(t.labelPt));
    rangeRow->addWidget(new QLabel(tr("Min"), this));
    rangeRow->addWidget(spinClipMin_, 1);
    rangeRow->addWidget(new QLabel(tr("Max"), this));
    rangeRow->addWidget(spinClipMax_, 1);
    root->addLayout(rangeRow);

    auto *gainRow = new QHBoxLayout();
    gainRow->setContentsMargins(0, 0, 0, 0);
    gainRow->setSpacing(t.spacingXs);
    sliderGain_ = new QSlider(Qt::Horizontal, this);
    sliderGain_->setRange(25, 400);
    sliderGain_->setValue(100);
    lblGain_ = new QLabel(QStringLiteral("1.00×"), this);
    lblGain_->setFont(PaleoTheme::monoFont(t.labelPt));
    gainRow->addWidget(new QLabel(tr("增益"), this));
    gainRow->addWidget(sliderGain_, 1);
    gainRow->addWidget(lblGain_);
    root->addLayout(gainRow);

    lblDiag_ = new QLabel(tr("全局一致标尺：三向切片交线颜色对齐，噪点不洗白"), this);
    lblDiag_->setWordWrap(true);
    PaleoTheme::styleMutedCaption(lblDiag_);
    root->addWidget(lblDiag_);
}

void Seismic3DInspectorWidget::buildSweepBookmarkSection(QVBoxLayout *root) {
    const auto &t = PaleoTheme::tokens();
    auto *lbl4 = new QLabel(tr("切片扫掠与视角书签"), this);
    PaleoTheme::styleSectionTitle(lbl4);
    root->addWidget(lbl4);

    auto *sweepRow = new QHBoxLayout();
    sweepRow->setContentsMargins(0, 0, 0, 0);
    sweepRow->setSpacing(t.spacingXs);
    cboSweepAxis_ = new QComboBox(this);
    cboSweepAxis_->addItems({QStringLiteral("T"), QStringLiteral("IL"), QStringLiteral("XL")});
    spinSweepFps_ = new QSpinBox(this);
    spinSweepFps_->setRange(1, 30);
    spinSweepFps_->setValue(8);
    spinSweepFps_->setSuffix(tr(" fps"));
    btnSweepPlay_ = makePillBtn(tr("扫掠"), tr("按轴向连续播放切片"), this, true);
    btnSweepExport_ = makePillBtn(tr("导出"), tr("导出扫掠 PNG 序列"), this, false);
    sweepRow->addWidget(cboSweepAxis_);
    sweepRow->addWidget(spinSweepFps_);
    sweepRow->addWidget(btnSweepPlay_, 1);
    sweepRow->addWidget(btnSweepExport_);
    root->addLayout(sweepRow);

    auto *bmRow = new QHBoxLayout();
    bmRow->setContentsMargins(0, 0, 0, 0);
    bmRow->setSpacing(t.spacingXs);
    cboBookmarks_ = new QComboBox(this);
    btnBmSave_ = makePillBtn(tr("存"), tr("保存当前视角书签"), this, false);
    btnBmDel_ = makePillBtn(tr("删"), tr("删除选中书签"), this, false);
    bmRow->addWidget(cboBookmarks_, 1);
    bmRow->addWidget(btnBmSave_);
    bmRow->addWidget(btnBmDel_);
    root->addLayout(bmRow);
}

void Seismic3DInspectorWidget::wireSignals() {
    connect(cboColorMap_, QOverload<int>::of(&QComboBox::activated), this, [this](int idx) {
        if (!panel_)
            return;
        if (idx <= 0) {
            panel_->setColorMap(Seismic3DColorMap::preset(QStringLiteral("红白蓝")));
        } else {
            panel_->setColorMap(Seismic3DColorMap::preset(cboColorMap_->itemText(idx)));
        }
    });
    connect(btnInvertCmap_, &QToolButton::toggled, this, [this](bool on) {
        if (!panel_)
            return;
        Seismic3DColorMap cm = panel_->effectiveColorMap();
        cm.setInverted(on);
        panel_->setColorMap(cm);
    });
    connect(btnFlipPolarity_, &QToolButton::toggled, this, [this](bool on) {
        if (panel_)
            panel_->setPolarityFlipped(on);
    });
    connect(cboTfPreset_, QOverload<int>::of(&QComboBox::activated), this, [this](int idx) {
        if (!panel_)
            return;
        if (idx <= 0) {
            panel_->setTransferFunctionEnabled(false);
        } else {
            panel_->setTransferFunction(
                Seismic3DTransferFunction::preset(Seismic3DTransferFunction::presetNames().value(idx - 1)));
        }
    });
    const auto wireClipBtn = [this](QToolButton *b, AmplitudeClipMode mode) {
        connect(b, &QToolButton::clicked, this, [this, mode] {
            if (panel_)
                panel_->setClipMode(mode);
        });
    };
    wireClipBtn(btnClipP99_, AmplitudeClipMode::P99);
    wireClipBtn(btnClipP98_, AmplitudeClipMode::P98);
    wireClipBtn(btnClipP95_, AmplitudeClipMode::P95);
    wireClipBtn(btnClipRms3_, AmplitudeClipMode::Rms3);
    wireClipBtn(btnClipSliceMax_, AmplitudeClipMode::PerSliceMax);
    connect(chkSymmetric_, &QCheckBox::toggled, this, [this](bool on) {
        if (panel_)
            panel_->setSymmetricClip(on);
    });
    connect(spinClipMin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double v) {
        if (!panel_)
            return;
        const float maxV = chkSymmetric_->isChecked() ? float(-v) : float(spinClipMax_->value());
        panel_->setClipRange(float(v), maxV);
    });
    connect(spinClipMax_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double v) {
        if (!panel_)
            return;
        const float minV = chkSymmetric_->isChecked() ? float(-v) : float(spinClipMin_->value());
        panel_->setClipRange(minV, float(v));
    });
    connect(sliderGain_, &QSlider::valueChanged, this, [this](int v) {
        if (panel_)
            panel_->setGain(v / 100.0f);
    });
    connect(histCanvas_, &Seismic3DHistogramCanvas::clipDragged, this,
            [this](float minV, float maxV, bool isMin) {
                if (!panel_)
                    return;
                if (panel_->isSymmetricClip()) {
                    const float half = std::max(1e-4f, std::abs(isMin ? minV : maxV));
                    panel_->setClipRange(-half, half);
                } else {
                    panel_->setClipRange(minV, maxV);
                }
            });
    connect(histCanvas_, &Seismic3DHistogramCanvas::transferFunctionEdited, this,
            [this](const Seismic3DTransferFunction &tf) {
                if (panel_)
                    panel_->setTransferFunction(tf);
            });
    connect(histCanvas_, &Seismic3DHistogramCanvas::colorStopEdited, this,
            [this](int index, QRgb color) {
                if (!panel_)
                    return;
                Seismic3DColorMap cm = panel_->effectiveColorMap();
                auto stops = cm.stops();
                if (index >= 0 && index < stops.size()) {
                    stops[index].color = color;
                    cm.setName(tr("自定义"));
                    cm.setStops(stops);
                    panel_->setColorMap(cm);
                }
            });
    connect(btnSweepPlay_, &QToolButton::toggled, this, [this](bool on) {
        if (!panel_)
            return;
        if (on) {
            const SgySliceType axis = cboSweepAxis_->currentIndex() == 1
                ? SgySliceType::Inline
                : (cboSweepAxis_->currentIndex() == 2 ? SgySliceType::Xline : SgySliceType::Time);
            panel_->startSweep(axis, spinSweepFps_->value());
            if (!panel_->isSweepRunning()) {
                const QSignalBlocker block(btnSweepPlay_);
                btnSweepPlay_->setChecked(false);
            }
        } else {
            panel_->pauseSweep();
        }
    });
    connect(btnSweepExport_, &QToolButton::clicked, this, [this] {
        if (!panel_)
            return;
        const QString dir = PaleoFileDialog::getExistingDirectory(this, tr("选择扫掠序列导出目录"));
        if (!dir.isEmpty())
            panel_->setSweepExportDir(dir);
    });
    connect(cboBookmarks_, QOverload<int>::of(&QComboBox::activated), this, [this](int idx) {
        if (panel_)
            panel_->applyCameraBookmark(idx);
    });
    connect(btnBmSave_, &QToolButton::clicked, this, [this] {
        if (!panel_)
            return;
        PaleoPrompt::TextOptions opt;
        opt.text = tr("视角 %1").arg(panel_->cameraBookmarkNames().size() + 1);
        const auto entered = PaleoPrompt::getText(this, tr("保存视角书签"), tr("视角名："), opt);
        if (entered && !entered->trimmed().isEmpty()) {
            panel_->saveCameraBookmark(entered->trimmed());
            rebuildBookmarks();
        }
    });
    connect(btnBmDel_, &QToolButton::clicked, this, [this] {
        if (!panel_)
            return;
        panel_->removeCameraBookmark(cboBookmarks_->currentIndex());
        rebuildBookmarks();
    });
}

void Seismic3DInspectorWidget::populateColorMaps() {
    const qreal dpr = devicePixelRatioF();
    cboColorMap_->clear();
    const auto rwb = Seismic3DColorMap::preset(QStringLiteral("红白蓝"));
    cboColorMap_->addItem(Seismic3DColorMap::swatchIcon(rwb, dpr), tr("默认 (Petrel 红白蓝)"));
    for (const QString &name : Seismic3DColorMap::presetNames()) {
        const auto cm = Seismic3DColorMap::preset(name);
        cboColorMap_->addItem(Seismic3DColorMap::swatchIcon(cm, dpr), name);
    }
}

void Seismic3DInspectorWidget::setTargetPanel(Seismic3DViewPanel *panel) {
    if (panel_ == panel) {
        syncFromPanel();
        return;
    }
    if (panelConn_)
        disconnect(panelConn_);
    if (panelDestroyConn_)
        disconnect(panelDestroyConn_);
    panel_ = panel;
    if (panel_) {
        panelConn_ = connect(panel_, &Seismic3DViewPanel::displayConfigChanged,
                             this, &Seismic3DInspectorWidget::syncFromPanel);
        panelDestroyConn_ = connect(panel_, &QObject::destroyed, this, [this] {
            panel_.clear();
            setEnabled(false);
        });
    }
    syncFromPanel();
}

void Seismic3DInspectorWidget::rebuildBookmarks() {
    const QSignalBlocker block(cboBookmarks_);
    cboBookmarks_->clear();
    if (panel_)
        cboBookmarks_->addItems(panel_->cameraBookmarkNames());
}

void Seismic3DInspectorWidget::syncFromPanel() {
    setEnabled(!panel_.isNull());
    if (!panel_)
        return;
    const Seismic3DColorMap cm = panel_->effectiveColorMap();
    {
        const QSignalBlocker b(cboColorMap_);
        int idx = cboColorMap_->findText(cm.name());
        cboColorMap_->setCurrentIndex(idx >= 0 ? idx : 0);
    }
    lblCmapKind_->setText(Seismic3DColorMap::isBipolarPreset(cm.name())
                              ? tr("双极性振幅")
                              : tr("单极性属性"));
    {
        const QSignalBlocker b(btnInvertCmap_);
        btnInvertCmap_->setChecked(cm.inverted());
    }
    {
        const QSignalBlocker b(btnFlipPolarity_);
        btnFlipPolarity_->setChecked(panel_->isPolarityFlipped());
    }
    {
        const QSignalBlocker b(cboTfPreset_);
        if (!panel_->isTransferFunctionEnabled())
            cboTfPreset_->setCurrentIndex(0);
    }
    const AmplitudeClipMode mode = panel_->clipMode();
    for (auto pair : {std::pair{btnClipP99_, AmplitudeClipMode::P99},
                      std::pair{btnClipP98_, AmplitudeClipMode::P98},
                      std::pair{btnClipP95_, AmplitudeClipMode::P95},
                      std::pair{btnClipRms3_, AmplitudeClipMode::Rms3},
                      std::pair{btnClipSliceMax_, AmplitudeClipMode::PerSliceMax}}) {
        const QSignalBlocker b(pair.first);
        pair.first->setChecked(mode == pair.second);
    }
    {
        const QSignalBlocker b(chkSymmetric_);
        chkSymmetric_->setChecked(panel_->isSymmetricClip());
    }
    {
        const QSignalBlocker b1(spinClipMin_);
        const QSignalBlocker b2(spinClipMax_);
        spinClipMin_->setValue(panel_->clipMin());
        spinClipMax_->setValue(panel_->clipMax());
    }
    {
        const QSignalBlocker b(sliderGain_);
        sliderGain_->setValue(qRound(panel_->gain() * 100.0f));
    }
    lblGain_->setText(QStringLiteral("%1×").arg(panel_->gain(), 0, 'f', 2));
    if (mode == AmplitudeClipMode::PerSliceMax) {
        lblDiag_->setText(tr("旧版对照：单片独立最大值易受噪点洗白且交线异色"));
        PaleoTheme::styleTextRole(lblDiag_, PaleoTheme::TextRole::Warning);
    } else {
        lblDiag_->setText(tr("全局一致标尺：三向切片交线颜色对齐，噪点不洗白"));
        PaleoTheme::styleTextRole(lblDiag_, PaleoTheme::TextRole::Muted);
    }
    histCanvas_->setStats(panel_->amplitudeStats());
    histCanvas_->setClipWindow(panel_->clipMin(), panel_->clipMax(),
                               mode == AmplitudeClipMode::PerSliceMax);
    histCanvas_->setColorMap(cm);
    histCanvas_->setTransferFunction(panel_->transferFunction());
    rebuildBookmarks();
}

} // namespace seismic
