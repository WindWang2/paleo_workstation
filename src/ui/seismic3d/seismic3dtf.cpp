// 层：视图
// token 例外：DESIGN 数据符号例外：体渲染颜色/透明度传递函数预设，属于可导出的渲染数据。（tools/ui-token-exceptions.json 精确计数）。
#include "seismic3dtf.h"
#include "seismic3d_internal.h"

#include <QColor>
#include <QCoreApplication>

#include <algorithm>
#include <cmath>

namespace seismic {

namespace {

// 显示名走翻译；preset() 仍认源文案，QStringLiteral 调用不用改。
bool tfPresetIs(const QString &name, const char *id)
{
    return name == QString::fromUtf8(id)
        || name == QCoreApplication::translate("Seismic3DTransferFunction", id);
}

} // namespace

QStringList Seismic3DTransferFunction::presetNames()
{
    return {QCoreApplication::translate("Seismic3DTransferFunction", "均匀半透明"),
            QCoreApplication::translate("Seismic3DTransferFunction", "双峰高亮"),
            QCoreApplication::translate("Seismic3DTransferFunction", "正峰体"),
            QCoreApplication::translate("Seismic3DTransferFunction", "递进不透明")};
}

Seismic3DTransferFunction Seismic3DTransferFunction::preset(const QString &name)
{
    Seismic3DTransferFunction tf;
    const auto stop = [](float pos, const QColor &c, float alpha) {
        return Seismic3DTfStop{pos, c.rgba(), alpha};
    };
    if (tfPresetIs(name, "均匀半透明"))
    {
        // 软体透视：全值域低不透明度，适合整体构造浏览
        tf.setStops({stop(0.0f, QColor(25, 118, 210), 0.28f),
                     stop(0.5f, QColor(255, 255, 255), 0.16f),
                     stop(1.0f, QColor(220, 38, 38), 0.28f)});
    }
    else if (tfPresetIs(name, "双峰高亮"))
    {
        // 挖空中段、只留强负/强正反射（河道/礁体侦察）
        tf.setStops({stop(0.0f, QColor(25, 118, 210), 0.85f),
                     stop(0.34f, QColor(120, 160, 210), 0.0f),
                     stop(0.66f, QColor(226, 150, 150), 0.0f),
                     stop(1.0f, QColor(220, 38, 38), 0.85f)});
    }
    else if (tfPresetIs(name, "正峰体"))
    {
        // 压制负反射、亮出正反射（亮点/流体检波）
        tf.setStops({stop(0.0f, QColor(25, 118, 210), 0.0f),
                     stop(0.52f, QColor(255, 255, 255), 0.04f),
                     stop(1.0f, QColor(220, 38, 38), 0.92f)});
    }
    else // 递进不透明
    {
        tf.setStops({stop(0.0f, QColor(20, 20, 24), 0.0f),
                     stop(0.5f, QColor(140, 140, 150), 0.3f),
                     stop(1.0f, QColor(255, 255, 255), 1.0f)});
    }
    return tf;
}

void Seismic3DTransferFunction::setStops(const QVector<Seismic3DTfStop> &stops)
{
    stops_ = stops;
    std::sort(stops_.begin(), stops_.end(),
              [](const Seismic3DTfStop &a, const Seismic3DTfStop &b) { return a.pos < b.pos; });
}

void Seismic3DTransferFunction::setStopAlpha(int index, float alpha)
{
    if (index < 0 || index >= stops_.size())
        return;
    stops_[index].alpha = std::clamp(alpha, 0.0f, 1.0f);
}

void Seismic3DTransferFunction::setStopPos(int index, float pos)
{
    if (index < 0 || index >= stops_.size())
        return;
    const float lo = index > 0 ? stops_[index - 1].pos + 0.01f : 0.0f;
    const float hi = index + 1 < stops_.size() ? stops_[index + 1].pos - 0.01f : 1.0f;
    stops_[index].pos = std::clamp(pos, lo, std::max(lo, hi));
}

void Seismic3DTransferFunction::setStopColor(int index, QRgb color)
{
    if (index < 0 || index >= stops_.size())
        return;
    stops_[index].color = color;
}

int Seismic3DTransferFunction::addStop(float pos, QRgb color, float alpha)
{
    Seismic3DTfStop stop;
    stop.pos = std::clamp(pos, 0.0f, 1.0f);
    stop.color = color;
    stop.alpha = std::clamp(alpha, 0.0f, 1.0f);
    int insertAt = 0;
    while (insertAt < stops_.size() && stops_[insertAt].pos <= stop.pos)
        ++insertAt;
    stops_.insert(insertAt, stop);
    return insertAt;
}

bool Seismic3DTransferFunction::removeStop(int index)
{
    if (stops_.size() <= 2 || index < 0 || index >= stops_.size())
        return false;
    stops_.removeAt(index);
    return true;
}

unsigned char Seismic3DTransferFunction::valueToIndex(float v, float absMax)
{
    const float scale = absMax > 1e-8f ? 1.0f / absMax : 1.0f;
    const float t = (std::clamp(v * scale, -1.0f, 1.0f) + 1.0f) * 0.5f;
    return ToByte(t);
}

std::vector<unsigned char> Seismic3DTransferFunction::buildIndexBytes(const SgySliceImage &image)
{
    if (image.values.empty())
        return {};
    const float absMax = std::max(std::abs(image.valueMin), std::abs(image.valueMax));
    std::vector<unsigned char> bytes(image.values.size() * 2);
    for (std::size_t i = 0; i < image.values.size(); ++i)
    {
        const float v = image.values[i];
        if (std::isfinite(v))
        {
            bytes[i * 2 + 0] = valueToIndex(v, absMax);
            bytes[i * 2 + 1] = 255;
        }
        else
        {
            bytes[i * 2 + 0] = 0;
            bytes[i * 2 + 1] = 0; // 缺失掩码（shader discard）
        }
    }
    return bytes;
}

std::vector<unsigned char> Seismic3DTransferFunction::buildIndexBytes(const SgySliceImage &image,
                                                                      float clipMin, float clipMax,
                                                                      float gain,
                                                                      bool flipPolarity)
{
    if (image.values.empty())
        return {};
    const float lo = std::min(clipMin, clipMax);
    const float hi = std::max(clipMin, clipMax);
    const float span = std::max(1e-8f, hi - lo);
    std::vector<unsigned char> bytes(image.values.size() * 2);
    for (std::size_t i = 0; i < image.values.size(); ++i)
    {
        const float raw = image.values[i];
        if (std::isfinite(raw))
        {
            const float v = flipPolarity ? -raw : raw;
            float u = (v - lo) / span;
            if (gain != 1.0f)
                u = (u - 0.5f) * gain + 0.5f;
            bytes[i * 2 + 0] = ToByte(u);
            bytes[i * 2 + 1] = 255;
        }
        else
        {
            bytes[i * 2 + 0] = 0;
            bytes[i * 2 + 1] = 0;
        }
    }
    return bytes;
}

std::vector<unsigned char> Seismic3DTransferFunction::buildLutRgba() const
{
    std::vector<unsigned char> lut(256 * 4);
    if (stops_.isEmpty())
    {
        for (int i = 0; i < 256; ++i)
        {
            lut[std::size_t(i) * 4 + 0] = 128;
            lut[std::size_t(i) * 4 + 1] = 128;
            lut[std::size_t(i) * 4 + 2] = 128;
            lut[std::size_t(i) * 4 + 3] = 255;
        }
        return lut;
    }
    // #412：单 stop 不能插值（stops_[k+1] 越界）——整体取该 stop 的色与透明度。
    if (stops_.size() == 1)
    {
        const QColor c(stops_.first().color);
        for (int i = 0; i < 256; ++i)
        {
            lut[std::size_t(i) * 4 + 0] = ToByte(c.redF());
            lut[std::size_t(i) * 4 + 1] = ToByte(c.greenF());
            lut[std::size_t(i) * 4 + 2] = ToByte(c.blueF());
            lut[std::size_t(i) * 4 + 3] = ToByte(stops_.first().alpha);
        }
        return lut;
    }
    const int n = static_cast<int>(stops_.size());
    for (int i = 0; i < 256; ++i)
    {
        const float pos = i / 255.0f;
        int k = 0;
        while (k < n - 2 && stops_[k + 1].pos < pos)
            ++k;
        const float span = std::max(1e-6f, stops_[k + 1].pos - stops_[k].pos);
        const float t = std::clamp((pos - stops_[k].pos) / span, 0.0f, 1.0f);
        const QColor a(stops_[k].color);
        const QColor b(stops_[k + 1].color);
        const float lerpAlpha =
            stops_[k].alpha + t * (stops_[k + 1].alpha - stops_[k].alpha);
        lut[std::size_t(i) * 4 + 0] = ToByte(a.redF() + t * (b.redF() - a.redF()));
        lut[std::size_t(i) * 4 + 1] = ToByte(a.greenF() + t * (b.greenF() - a.greenF()));
        lut[std::size_t(i) * 4 + 2] = ToByte(a.blueF() + t * (b.blueF() - a.blueF()));
        lut[std::size_t(i) * 4 + 3] = ToByte(lerpAlpha);
    }
    return lut;
}

} // namespace seismic
