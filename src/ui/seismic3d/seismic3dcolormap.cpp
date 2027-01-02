// 层：视图
#include "seismic3dcolormap.h"
#include "seismic3d_internal.h"
#include "../paleotheme_tokens.h"
#include "../seismicsection/seismiccolormap.h"
#include "../../domain/seismic/seismiccolormaps.h"

#include <QColor>
#include <QCoreApplication>
#include <QImage>
#include <QPainter>
#include <QPixmap>

#include <algorithm>
#include <cmath>

namespace seismic {

namespace {

QVector<Seismic3DColorStop> rampStops(colormaps::PetrelRampId id)
{
    const auto raw = colormaps::stopsForRamp(id);
    QVector<Seismic3DColorStop> out;
    out.reserve(static_cast<int>(raw.size()));
    for (const auto &st : raw)
        out.push_back(Seismic3DColorStop{st.pos, qRgba(st.r, st.g, st.b, 255)});
    return out;
}

QVector<Seismic3DColorStop> sampleSectionStops(SectionColorMapType type)
{
    constexpr int kSamples = 9;
    QVector<Seismic3DColorStop> out;
    out.reserve(kSamples);
    for (int i = 0; i < kSamples; ++i)
    {
        const float pos = static_cast<float>(i) / static_cast<float>(kSamples - 1);
        const float t = pos * 2.0f - 1.0f;
        out.push_back(Seismic3DColorStop{pos, SampleColorMap(type, t)});
    }
    return out;
}

QString cmapPresetLabel(const char *id)
{
    return QCoreApplication::translate("Seismic3DColorMap", id);
}

bool cmapPresetIs(const QString &name, const char *id)
{
    return name == QString::fromUtf8(id) || name == cmapPresetLabel(id);
}

} // namespace

QStringList Seismic3DColorMap::presetNames()
{
    return {QCoreApplication::translate("Seismic3DColorMap", "红白蓝"),
            QCoreApplication::translate("Seismic3DColorMap", "黑-白-红"),
            QCoreApplication::translate("Seismic3DColorMap", "蓝白红"),
            QCoreApplication::translate("Seismic3DColorMap", "灰度"),
            QCoreApplication::translate("Seismic3DColorMap", "棕-白-青蓝"),
            QCoreApplication::translate("Seismic3DColorMap", "相干/蚂蚁体"),
            QCoreApplication::translate("Seismic3DColorMap", "甜点热力谱"),
            QCoreApplication::translate("Seismic3DColorMap", "彩虹谱")};
}

bool Seismic3DColorMap::isBipolarPreset(const QString &name)
{
    return !(cmapPresetIs(name, "相干/蚂蚁体") ||
             cmapPresetIs(name, "甜点热力谱") ||
             cmapPresetIs(name, "彩虹谱") ||
             cmapPresetIs(name, "波阻抗彩虹谱") ||
             cmapPresetIs(name, "发热体"));
}

Seismic3DColorMap Seismic3DColorMap::preset(const QString &name)
{
    Seismic3DColorMap cmap;
    cmap.setName(name);
    if (cmapPresetIs(name, "红白蓝") || cmapPresetIs(name, "Petrel 深肩红白蓝"))
    {
        cmap.setStops(rampStops(colormaps::PetrelRampId::RedWhiteBlue));
    }
    else if (cmapPresetIs(name, "黑-白-红") || cmapPresetIs(name, "红-白-黑") ||
             cmapPresetIs(name, "Petrel 经典黑白红"))
    {
        cmap.setStops(rampStops(colormaps::PetrelRampId::BlackWhiteRed));
    }
    else if (cmapPresetIs(name, "蓝白红"))
    {
        cmap.setStops(rampStops(colormaps::PetrelRampId::BlueWhiteRed));
    }
    else if (cmapPresetIs(name, "灰度"))
    {
        cmap.setStops(sampleSectionStops(SectionColorMapType::Grayscale));
    }
    else if (cmapPresetIs(name, "棕-白-青蓝") || cmapPresetIs(name, "青-白-橙"))
    {
        cmap.setStops(rampStops(colormaps::PetrelRampId::BrownWhiteTeal));
    }
    else if (cmapPresetIs(name, "黑-白-蓝"))
    {
        cmap.setStops(rampStops(colormaps::PetrelRampId::BlackWhiteBlue));
    }
    else if (cmapPresetIs(name, "绿-白-品红"))
    {
        cmap.setStops(rampStops(colormaps::PetrelRampId::GreenWhiteMagenta));
    }
    else if (cmapPresetIs(name, "相干/蚂蚁体"))
    {
        cmap.setStops(rampStops(colormaps::PetrelRampId::CoherenceAntTrack));
    }
    else if (cmapPresetIs(name, "甜点热力谱") || cmapPresetIs(name, "发热体"))
    {
        cmap.setStops(rampStops(colormaps::PetrelRampId::SweetnessThermal));
    }
    else // "彩虹谱" / "波阻抗彩虹谱"
    {
        cmap.setStops(rampStops(colormaps::PetrelRampId::ImpedanceSpectrum));
    }
    return cmap;
}

void Seismic3DColorMap::setStops(const QVector<Seismic3DColorStop> &stops)
{
    stops_ = stops;
    std::sort(stops_.begin(), stops_.end(),
              [](const Seismic3DColorStop &a, const Seismic3DColorStop &b) { return a.pos < b.pos; });
}

std::vector<QRgb> Seismic3DColorMap::buildLut() const
{
    std::vector<QRgb> lut(256);
    if (stops_.isEmpty())
    {
        for (auto &c : lut)
            c = qRgba(128, 128, 128, 255);
        return lut;
    }
    const int n = static_cast<int>(stops_.size());
    if (n == 1)
    {
        const QColor c(stops_.first().color);
        for (auto &px : lut)
            px = qRgba(c.red(), c.green(), c.blue(), 255);
        return lut;
    }
    for (int i = 0; i < 256; ++i)
    {
        float pos = i / 255.0f;
        if (inverted_)
            pos = 1.0f - pos;
        int k = 0;
        while (k < n - 2 && stops_[k + 1].pos < pos)
            ++k;
        const float span = std::max(1e-6f, stops_[k + 1].pos - stops_[k].pos);
        const float t = std::clamp((pos - stops_[k].pos) / span, 0.0f, 1.0f);
        const QColor a(stops_[k].color);
        const QColor b(stops_[k + 1].color);
        lut[static_cast<std::size_t>(i)] = qRgba(
            ToByte(a.red() / 255.0f + t * (b.red() - a.red()) / 255.0f),
            ToByte(a.green() / 255.0f + t * (b.green() - a.green()) / 255.0f),
            ToByte(a.blue() / 255.0f + t * (b.blue() - a.blue()) / 255.0f), 255);
    }
    return lut;
}

void Seismic3DColorMap::colorizeSlice(SgySliceImage &image, float gain, float contrast) const
{
    if (image.values.empty())
        return;
    const std::vector<QRgb> lut = buildLut();
    const float absMax = std::max(std::abs(image.valueMin), std::abs(image.valueMax));
    const float baseScale = absMax > 1e-8f ? 1.0f / absMax : 1.0f;

    if (image.rgba.size() < image.values.size() * 4)
        image.rgba.resize(image.values.size() * 4);
    for (std::size_t i = 0; i < image.values.size(); ++i)
    {
        const float raw = image.values[i];
        const QRgb c = !std::isfinite(raw)
            ? qRgba(48, 49, 49, 255)
            : lut[static_cast<std::size_t>(std::clamp(
                  int((std::clamp(raw * baseScale * gain * contrast, -1.0f, 1.0f) + 1.0f) * 127.5f),
                  0, 255))];
        image.rgba[i * 4 + 0] = static_cast<unsigned char>(qRed(c));
        image.rgba[i * 4 + 1] = static_cast<unsigned char>(qGreen(c));
        image.rgba[i * 4 + 2] = static_cast<unsigned char>(qBlue(c));
        image.rgba[i * 4 + 3] = static_cast<unsigned char>(qAlpha(c));
    }
}

void Seismic3DColorMap::colorizeSlicePhysical(SgySliceImage &image, float clipMin, float clipMax,
                                              float gain, bool flipPolarity,
                                              float cutoutMinFrac, float cutoutMaxFrac) const
{
    if (image.values.empty())
        return;
    const std::vector<QRgb> lut = buildLut();
    const float lo = std::min(clipMin, clipMax);
    const float hi = std::max(clipMin, clipMax);
    const float span = std::max(1e-8f, hi - lo);
    const float absClip = std::max({std::abs(lo), std::abs(hi), 1e-8f});
    const bool useCutout = cutoutMinFrac > 0.0f || cutoutMaxFrac < 1.0f;

    if (image.rgba.size() < image.values.size() * 4)
        image.rgba.resize(image.values.size() * 4);

    for (std::size_t i = 0; i < image.values.size(); ++i)
    {
        const float raw = image.values[i];
        if (!std::isfinite(raw))
        {
            image.rgba[i * 4 + 0] = 48;
            image.rgba[i * 4 + 1] = 49;
            image.rgba[i * 4 + 2] = 49;
            image.rgba[i * 4 + 3] = useCutout ? 0 : 255;
            continue;
        }
        const float v = flipPolarity ? -raw : raw;
        float u = (v - lo) / span;
        if (gain != 1.0f)
            u = (u - 0.5f) * gain + 0.5f;
        const int idx = std::clamp(static_cast<int>(std::clamp(u, 0.0f, 1.0f) * 255.0f + 0.5f),
                                   0, 255);
        const QRgb c = lut[static_cast<std::size_t>(idx)];
        unsigned char alpha = static_cast<unsigned char>(qAlpha(c));
        if (useCutout)
        {
            const float aFrac = std::abs(raw) / absClip;
            if (aFrac < cutoutMinFrac || aFrac > cutoutMaxFrac)
                alpha = 0;
        }
        image.rgba[i * 4 + 0] = static_cast<unsigned char>(qRed(c));
        image.rgba[i * 4 + 1] = static_cast<unsigned char>(qGreen(c));
        image.rgba[i * 4 + 2] = static_cast<unsigned char>(qBlue(c));
        image.rgba[i * 4 + 3] = alpha;
    }
}

QIcon Seismic3DColorMap::swatchIcon(const Seismic3DColorMap &cmap, qreal dpr, QSize size)
{
    const qreal safeDpr = std::max<qreal>(1.0, dpr);
    const int pw = std::max(8, qRound(size.width() * safeDpr));
    const int ph = std::max(6, qRound(size.height() * safeDpr));
    QImage img(pw, ph, QImage::Format_ARGB32_Premultiplied);
    const auto lut = cmap.buildLut();
    for (int x = 0; x < pw; ++x)
    {
        const int idx = std::clamp(static_cast<int>(float(x) / float(std::max(1, pw - 1)) * 255.0f + 0.5f),
                                   0, 255);
        const QRgb c = lut[static_cast<std::size_t>(idx)];
        for (int y = 0; y < ph; ++y)
            img.setPixel(x, y, c);
    }
    QPainter p(&img);
    p.setPen(QPen(PaleoTheme::tokens().border, std::max(1, qRound(safeDpr))));
    p.drawRect(0, 0, pw - 1, ph - 1);
    p.end();
    QPixmap pm = QPixmap::fromImage(img);
    pm.setDevicePixelRatio(safeDpr);
    return QIcon(pm);
}

} // namespace seismic
