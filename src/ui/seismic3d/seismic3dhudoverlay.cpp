// 层：视图
#include "seismic3dhudoverlay.h"

#include "../paleotheme.h"
#include "../paleotheme_tokens.h"
#include "seismicslicerenderer.h"

#include <QCoreApplication>
#include <QFont>
#include <QFontMetrics>
#include <QImage>
#include <QPainter>
#include <QVector>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace seismic {
namespace {

constexpr int kNarrowThresholdPx = 540;
constexpr int kTriadSizePx = 84;
constexpr int kSlimRailW = 10;
constexpr int kSlimRailH = 112;
constexpr int kBarW = 14;
constexpr int kBarH = 118;
constexpr int kExpandedCardW = 92;
constexpr int kExpandedCardH = 152;

QString hudTr(const char *text) {
    return QCoreApplication::translate("Seismic3DHud", text);
}

QPointF projectWorld(const glm::vec3 &world, const glm::mat4 &view,
                     const glm::mat4 &proj, const QRect &rect, bool *visible) {
    const glm::vec4 clip = proj * view * glm::vec4(world, 1.0f);
    if (clip.w <= 1e-4f) {
        if (visible)
            *visible = false;
        return {};
    }
    const glm::vec3 ndc = glm::vec3(clip) / clip.w;
    if (visible)
        *visible = (ndc.z >= -1.0f && ndc.z <= 1.0f);
    return QPointF(rect.left() + (ndc.x * 0.5f + 0.5f) * rect.width(),
                   rect.top() + (1.0f - (ndc.y * 0.5f + 0.5f)) * rect.height());
}

QString fmtAmp(float v, bool bipolar) {
    const float mag = std::abs(v);
    if (!bipolar && mag >= 100.0f)
        return QString::number(v, 'f', 0);
    if (mag >= 1000.0f)
        return QString::number(v, 'g', 4);
    if (mag >= 10.0f)
        return QString::number(v, 'f', 1);
    return QString::number(v, 'f', 2);
}

void drawEmptyCard(QPainter *p, const QRect &vpRect) {
    const auto &t = PaleoTheme::tokens();
    const QString title = hudTr("未装载三维地震体或解释曲面");
    const QString sub = hudTr("从左侧「工区数据」打开地震体或断层曲面即可浏览");
    const QFont titleF = PaleoTheme::bodyFont(t.bodyPt);
    const QFont subF = PaleoTheme::bodyFont(t.labelPt);
    QFont titleBold = titleF;
    titleBold.setWeight(QFont::DemiBold);
    const QFontMetrics tfm(titleBold);
    const QFontMetrics sfm(subF);
    const int cw = std::min(vpRect.width() - t.spacingLg,
                            std::max(tfm.horizontalAdvance(title), sfm.horizontalAdvance(sub)) + t.spacingLg * 2);
    const int ch = tfm.height() + sfm.height() + t.spacingMd + t.spacingSm;
    QRect card(0, 0, cw, ch);
    card.moveCenter(vpRect.center());
    QColor bg = t.surface;
    bg.setAlpha(236);
    p->setPen(QPen(t.border, 1));
    p->setBrush(bg);
    p->drawRoundedRect(card, t.radiusSm, t.radiusSm);
    p->setFont(titleBold);
    p->setPen(t.text);
    p->drawText(card.adjusted(t.spacingMd, t.spacingSm, -t.spacingMd, 0),
                Qt::AlignHCenter | Qt::AlignTop, title);
    p->setFont(subF);
    p->setPen(t.textMuted);
    p->drawText(card.adjusted(t.spacingMd, 0, -t.spacingMd, -t.spacingSm),
                Qt::AlignHCenter | Qt::AlignBottom, sub);
}

void drawAxisTriad(QPainter *p, const QRect &vpRect, const glm::mat4 &view, bool isProperty) {
    const auto &t = PaleoTheme::tokens();
    const QRect box = seismic3DTriadRect(vpRect);
    const QPointF center = box.center();
    const float len = 28.0f;

    QColor bg = t.surface;
    bg.setAlpha(212);
    p->setPen(QPen(t.border, 1));
    p->setBrush(bg);
    p->drawEllipse(box.adjusted(t.spacingXs, t.spacingXs, -t.spacingXs, -t.spacingXs));

    struct AxisDef {
        glm::vec3 dir;
        QString label;
        QColor color;
        float depth = 0.0f;
        QPointF tip;
    };
    std::array<AxisDef, 3> axes{{
        {glm::vec3(1.0f, 0.0f, 0.0f), isProperty ? hudTr("I") : hudTr("XL"), t.error},
        {glm::vec3(0.0f, 0.0f, 1.0f), isProperty ? hudTr("J") : hudTr("IL"), t.success},
        {glm::vec3(0.0f, -1.0f, 0.0f), isProperty ? hudTr("K") : hudTr("Z"), t.primaryText},
    }};
    for (auto &ax : axes) {
        const glm::vec3 v = glm::mat3(view) * ax.dir;
        ax.depth = v.z;
        ax.tip = QPointF(center.x() + v.x * len, center.y() - v.y * len);
    }
    std::sort(axes.begin(), axes.end(),
              [](const AxisDef &a, const AxisDef &b) { return a.depth < b.depth; });

    QFont f = PaleoTheme::monoFont(t.labelPt);
    f.setWeight(QFont::Bold);
    p->setFont(f);
    for (const auto &ax : axes) {
        p->setPen(QPen(ax.color, 2));
        p->drawLine(center, ax.tip);
        p->setBrush(ax.color);
        p->setPen(Qt::NoPen);
        p->drawEllipse(ax.tip, 3.0, 3.0);
        const QPointF dir2 = ax.tip - center;
        const float mag = static_cast<float>(std::hypot(dir2.x(), dir2.y()));
        const QPointF labelPos = mag > 1e-3f
            ? center + dir2 * ((len + 12.0f) / mag)
            : ax.tip;
        p->setPen(t.text);
        QRect lr(0, 0, 24, 16);
        lr.moveCenter(labelPos.toPoint());
        p->drawText(lr, Qt::AlignCenter, ax.label);
    }
    p->setBrush(t.textMuted);
    p->setPen(Qt::NoPen);
    p->drawEllipse(center, 2.5, 2.5);
}

QImage buildVerticalLutImage(const std::vector<QRgb> &lut, int w, int h) {
    QImage img(w, h, QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < h; ++y) {
        const float f = 1.0f - float(y) / float(std::max(1, h - 1));
        const int idx = std::clamp(static_cast<int>(f * 255.0f + 0.5f), 0,
                                   static_cast<int>(lut.size()) - 1);
        const QRgb c = lut[static_cast<std::size_t>(idx)];
        for (int x = 0; x < w; ++x)
            img.setPixel(x, y, c);
    }
    return img;
}

void drawColorbar(QPainter *p, const QRect &vpRect, const Seismic3DHudState &st) {
    if (st.lut.empty() || (!st.hasSeismic && !st.hasProperty))
        return;
    const auto &t = PaleoTheme::tokens();
    const bool expanded = vpRect.width() >= kNarrowThresholdPx || st.colorbarHovered;
    if (!expanded) {
        const QRect rail = seismic3DColorbarHitRect(vpRect, false);
        p->drawImage(rail, buildVerticalLutImage(st.lut, kSlimRailW, kSlimRailH));
        p->setBrush(Qt::NoBrush);
        p->setPen(QPen(t.border, 1));
        p->drawRect(rail);
        return;
    }

    const QRect card = seismic3DColorbarHitRect(vpRect, true);
    QColor bg = t.surface;
    bg.setAlpha(228);
    p->setPen(QPen(t.border, 1));
    p->setBrush(bg);
    p->drawRoundedRect(card, t.radiusSm, t.radiusSm);

    const QFont monoF = PaleoTheme::monoFont(t.labelPt);
    p->setFont(monoF);
    const QString badge = st.clipBadge.isEmpty()
        ? (st.bipolar ? hudTr("±P99") : hudTr("P99"))
        : st.clipBadge;
    p->setPen(t.primaryText);
    p->drawText(card.adjusted(t.spacingXs, t.spacingXs, -t.spacingXs, 0),
                Qt::AlignTop | Qt::AlignRight, badge);

    const QRect bar(card.right() - t.spacingSm - kBarW, card.bottom() - t.spacingSm - kBarH,
                    kBarW, kBarH);
    p->drawImage(bar, buildVerticalLutImage(st.lut, kBarW, kBarH));
    p->setBrush(Qt::NoBrush);
    p->setPen(QPen(t.border, 1));
    p->drawRect(bar);

    p->setPen(t.text);
    const int labelW = bar.left() - card.left() - t.spacingXs;
    const QString maxTxt = (st.bipolar && st.clipMax > 0.0f ? QStringLiteral("+") : QString()) +
                           fmtAmp(st.clipMax, st.bipolar);
    const QString midTxt = st.bipolar ? QStringLiteral("0.00")
                                      : fmtAmp((st.clipMin + st.clipMax) * 0.5f, false);
    const QString minTxt = fmtAmp(st.clipMin, st.bipolar);
    p->drawText(QRect(card.left() + t.spacingXs, bar.top() - t.spacingXs, labelW, 16),
                Qt::AlignRight | Qt::AlignVCenter, maxTxt);
    p->setPen(t.textMuted);
    p->drawText(QRect(card.left() + t.spacingXs, bar.center().y() - 8, labelW, 16),
                Qt::AlignRight | Qt::AlignVCenter, midTxt);
    p->setPen(t.text);
    p->drawText(QRect(card.left() + t.spacingXs, bar.bottom() - 12, labelW, 16),
                Qt::AlignRight | Qt::AlignVCenter, minTxt);
}

void drawBoundsTicks(QPainter *p, const QRect &vpRect, const glm::mat4 &view,
                     const glm::mat4 &proj, const Seismic3DHudState &st) {
    if (!st.frameVisible || vpRect.width() < 480 || (!st.hasSeismic && !st.hasProperty))
        return;
    const auto &t = PaleoTheme::tokens();
    const float h = SeismicSliceRenderer::HorizontalScale() * 0.5f;
    const float v = SeismicSliceRenderer::HeightScale() * 0.5f;
    const bool isProp = !st.hasSeismic && st.hasProperty;

    struct Tick {
        glm::vec3 pos;
        QString text;
    };
    const std::array<Tick, 4> ticks{{
        {glm::vec3(0.0f, -v, h), isProp
            ? QStringLiteral("I %1–%2").arg(st.xlMin).arg(st.xlMax)
            : QStringLiteral("XL %1–%2").arg(st.xlMin).arg(st.xlMax)},
        {glm::vec3(-h, -v, 0.0f), isProp
            ? QStringLiteral("J %1–%2").arg(st.ilMin).arg(st.ilMax)
            : QStringLiteral("IL %1–%2").arg(st.ilMin).arg(st.ilMax)},
        {glm::vec3(-h, v, -h), isProp
            ? QStringLiteral("K 0")
            : QStringLiteral("0 ms")},
        {glm::vec3(-h, -v, -h), isProp
            ? QStringLiteral("K %1").arg(qRound(st.twtMaxMs))
            : QStringLiteral("%1 ms").arg(qRound(st.twtMaxMs))},
    }};

    p->setFont(PaleoTheme::monoFont(t.labelPt));
    const QFontMetrics fm(p->font());
    QVector<QRect> placed;
    placed.append(seismic3DTriadRect(vpRect).adjusted(-t.spacingXs, -t.spacingXs, t.spacingXs, t.spacingXs));
    placed.append(seismic3DColorbarHitRect(vpRect, true).adjusted(-t.spacingXs, -t.spacingXs, t.spacingXs, t.spacingXs));

    QColor bg = t.surface;
    bg.setAlpha(210);
    for (const auto &tk : ticks) {
        bool vis = false;
        const QPointF pt = projectWorld(tk.pos, view, proj, vpRect, &vis);
        if (!vis)
            continue;
        QRect chip = fm.boundingRect(tk.text).adjusted(-t.spacingXs, -2, t.spacingXs, 2);
        chip.moveCenter(pt.toPoint());
        if (!vpRect.adjusted(t.spacingXs, t.spacingXs, -t.spacingXs, -t.spacingXs).contains(chip))
            continue;
        bool overlap = false;
        for (const QRect &r : placed) {
            if (r.intersects(chip)) {
                overlap = true;
                break;
            }
        }
        if (overlap)
            continue;
        placed.append(chip);
        p->setPen(QPen(t.border, 1));
        p->setBrush(bg);
        p->drawRoundedRect(chip, t.radiusSm, t.radiusSm);
        p->setPen(t.text);
        p->drawText(chip, Qt::AlignCenter, tk.text);
    }
}

} // namespace

QRect seismic3DTriadRect(const QRect &vpRect) {
    const auto &t = PaleoTheme::tokens();
    return QRect(vpRect.left() + t.spacingSm,
                 vpRect.bottom() - t.spacingSm - kTriadSizePx,
                 kTriadSizePx, kTriadSizePx);
}

QRect seismic3DColorbarHitRect(const QRect &vpRect, bool expanded) {
    const auto &t = PaleoTheme::tokens();
    if (!expanded) {
        return QRect(vpRect.right() - t.spacingSm - kSlimRailW,
                     vpRect.bottom() - t.spacingSm - kSlimRailH,
                     kSlimRailW, kSlimRailH);
    }
    return QRect(vpRect.right() - t.spacingSm - kExpandedCardW,
                 vpRect.bottom() - t.spacingSm - kExpandedCardH,
                 kExpandedCardW, kExpandedCardH);
}

std::optional<SeismicCameraController::PresetView> hitTestSeismic3DTriad(
    const QPointF &pos, const QRect &vpRect, const glm::mat4 &view) {
    const QRect box = seismic3DTriadRect(vpRect);
    if (!box.contains(pos.toPoint()))
        return std::nullopt;
    const QPointF center = box.center();
    const float len = 28.0f;
    struct Candidate {
        glm::vec3 dir;
        SeismicCameraController::PresetView preset;
    };
    const std::array<Candidate, 3> candidates{{
        {glm::vec3(1.0f, 0.0f, 0.0f), SeismicCameraController::PresetView::Side},
        {glm::vec3(0.0f, 0.0f, 1.0f), SeismicCameraController::PresetView::Front},
        {glm::vec3(0.0f, -1.0f, 0.0f), SeismicCameraController::PresetView::Top},
    }};
    float bestDist = 18.0f;
    std::optional<SeismicCameraController::PresetView> hit;
    for (const auto &c : candidates) {
        const glm::vec3 v = glm::mat3(view) * c.dir;
        const QPointF tip(center.x() + v.x * len, center.y() - v.y * len);
        const float d = static_cast<float>(std::hypot(pos.x() - tip.x(), pos.y() - tip.y()));
        if (d < bestDist) {
            bestDist = d;
            hit = c.preset;
        }
    }
    if (!hit)
        return SeismicCameraController::PresetView::Isometric;
    return hit;
}

void drawSeismic3DHud(QPainter *p, const QRect &vpRect,
                      const glm::mat4 &view, const glm::mat4 &proj,
                      const Seismic3DHudState &state) {
    if (!p || vpRect.isEmpty())
        return;
    p->save();
    p->setRenderHint(QPainter::Antialiasing, true);
    if (!state.hasSeismic && !state.hasProperty && !state.hasFault) {
        drawEmptyCard(p, vpRect);
        p->restore();
        return;
    }
    if (state.hudVisible) {
        const bool isProperty = !state.hasSeismic && state.hasProperty;
        drawAxisTriad(p, vpRect, view, isProperty);
        if (!state.hasFault) {
            drawBoundsTicks(p, vpRect, view, proj, state);
            drawColorbar(p, vpRect, state);
        }
    }
    p->restore();
}

} // namespace seismic
