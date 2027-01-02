// 层：视图
#pragma once

#include <QIcon>
#include <QRgb>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVector>
#include <vector>

#include "domain/seismic/sgyvolume.h"

namespace seismic {

// D3.5 三维 colormap：预设 + 自定义控制点 → 256 档 LUT → 切片重着色
struct Seismic3DColorStop
{
    float pos = 0.0f;   // 0..1（0=负峰，1=正峰）
    QRgb color = 0;     // 预乘无关的 ARGB
};

class Seismic3DColorMap
{
public:
    // 预设名列表（Petrel 风格 8 档：双极性振幅 + 单极性属性）
    static QStringList presetNames();
    static Seismic3DColorMap preset(const QString &name);
    static bool isBipolarPreset(const QString &name);

    QString name() const { return name_; }
    void setName(const QString &name) { name_ = name; }

    const QVector<Seismic3DColorStop> &stops() const { return stops_; }
    void setStops(const QVector<Seismic3DColorStop> &stops); // 自动按 pos 排序

    bool inverted() const { return inverted_; }
    void setInverted(bool inverted) { inverted_ = inverted; }

    // 256 档 LUT（线性插值控制点；inverted 交换首尾）
    std::vector<QRgb> buildLut() const;

    // 传统归一化切片重着色（保留供单测与显式旧调用）
    void colorizeSlice(SgySliceImage &image, float gain, float contrast) const;

    // 物理振幅窗口重着色（Petrel 全局 ±P99/±P98/手动裁剪 + 极性反转 + 可选带外抠除）
    void colorizeSlicePhysical(SgySliceImage &image, float clipMin, float clipMax,
                               float gain = 1.0f, bool flipPolarity = false,
                               float cutoutMinFrac = 0.0f, float cutoutMaxFrac = 1.0f) const;

    // HiDPI 渐变色带预览图标（供下拉框/按钮 swatch 使用）
    static QIcon swatchIcon(const Seismic3DColorMap &cmap, qreal dpr = 1.0,
                            QSize size = QSize(32, 12));

private:
    QString name_;
    QVector<Seismic3DColorStop> stops_;
    bool inverted_ = false;
};

} // namespace seismic
