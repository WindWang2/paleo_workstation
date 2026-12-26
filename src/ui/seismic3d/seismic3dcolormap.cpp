// 层：视图
// token 例外：DESIGN 数据符号例外：地震振幅/属性色带预设（包含白色中点），主题不得改写数值映射。（tools/ui-token-exceptions.json 精确计数）。
#include "seismic3dcolormap.h"
#include "seismic3d_internal.h"
#include "../seismicsection/seismiccolormap.h"

#include <QColor>
#include <QCoreApplication>
#include <algorithm>
#include <cmath>

namespace seismic {

namespace {
// 复用 2D 地震色标单一事实源（SampleColorMap），按 9 点采样转为控制点列表，
// 使 3D 切片与 2D 剖面在 7 套共享预设上保持一致（同时修复原“黑-白-蓝”负端误白）。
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

// 显示名走翻译；preset() 仍认源文案，QStringLiteral 调用不用改。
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
            QCoreApplication::translate("Seismic3DColorMap", "蓝白红"),
            QCoreApplication::translate("Seismic3DColorMap", "灰度"),
            QCoreApplication::translate("Seismic3DColorMap", "彩虹谱"),
            QCoreApplication::translate("Seismic3DColorMap", "黑-白-蓝"),
            QCoreApplication::translate("Seismic3DColorMap", "绿-白-品红"),
            QCoreApplication::translate("Seismic3DColorMap", "青-白-橙"),
            QCoreApplication::translate("Seismic3DColorMap", "发热体")};
}

Seismic3DColorMap Seismic3DColorMap::preset(const QString &name)
{
    Seismic3DColorMap cmap;
    cmap.setName(name);
    const auto stop = [](float pos, const QColor &c) {
        return Seismic3DColorStop{pos, c.rgba()};
    };
    if (cmapPresetIs(name, "红白蓝"))
    {
        cmap.setStops(sampleSectionStops(SectionColorMapType::RedWhiteBlue));
    }
    else if (cmapPresetIs(name, "蓝白红"))
    {
        cmap.setStops(sampleSectionStops(SectionColorMapType::BlueWhiteRed));
    }
    else if (cmapPresetIs(name, "灰度"))
    {
        cmap.setStops(sampleSectionStops(SectionColorMapType::Grayscale));
    }
    else if (cmapPresetIs(name, "彩虹谱"))
    {
        cmap.setStops(sampleSectionStops(SectionColorMapType::Rainbow));
    }
    else if (cmapPresetIs(name, "黑-白-蓝"))
    {
        cmap.setStops(sampleSectionStops(SectionColorMapType::BlackWhiteBlue));
    }
    else if (cmapPresetIs(name, "绿-白-品红"))
    {
        cmap.setStops(sampleSectionStops(SectionColorMapType::GreenWhiteMagenta));
    }
    else if (cmapPresetIs(name, "青-白-橙"))
    {
        cmap.setStops(sampleSectionStops(SectionColorMapType::CyanWhiteOrange));
    }
    else // 3D 独有：发热体（黑-红-黄-白）
    {
        cmap.setStops({stop(0.0f, QColor(10, 10, 30)), stop(0.35f, QColor(183, 28, 28)),
                       stop(0.7f, QColor(251, 192, 45)), stop(1.0f, QColor(255, 255, 255))});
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
    // 单 stop 无从插值（stops_[k+1] 越界——QVector operator[] 无边界检查），
    // 同 #412 对 Seismic3DTransferFunction::buildLutRgba 的守卫：整体取该 stop 色。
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
        // 找到插值区间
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
            ? qRgba(48, 49, 49, 255) // NaN=缺失（DESIGN.md #303131）
            : lut[static_cast<std::size_t>(std::clamp(int((std::clamp(raw * baseScale * gain * contrast, -1.0f, 1.0f) + 1.0f) * 127.5f), 0, 255))];
        image.rgba[i * 4 + 0] = static_cast<unsigned char>(qRed(c));
        image.rgba[i * 4 + 1] = static_cast<unsigned char>(qGreen(c));
        image.rgba[i * 4 + 2] = static_cast<unsigned char>(qBlue(c));
        image.rgba[i * 4 + 3] = static_cast<unsigned char>(qAlpha(c));
    }
}

} // namespace seismic
