// 层：视图
#pragma once

// 地震振幅色标预设 + LUT 采样——2D 剖面画布（D2.8）与连井剖面井间缝
// 共用同一实现（2026-10-11 用户要求井间缝地震与剖面色标观感一致；
// 井间缝原先自写的非对称红蓝 LUT 废弃）。

#include "../seismic3d/seismic3d_internal.h" // ToByte
#include "../../domain/seismic/seismiccolormaps.h"

#include <QRgb>

#include <algorithm>
#include <cmath>

namespace seismic {

enum class SectionColorMapType {
    RedWhiteBlue = 0,   // Standard bipolar seismic (Petrel dark-shoulder RWB, Zero=White)
    Grayscale = 1,      // Black/White density
    Rainbow = 2,        // Impedance / attribute spectrum
    // ---- D2.8：预设扩到 8 档 ----
    BlueWhiteRed = 3,   // 极性反转观感（Peak=Blue）
    BlackWhiteBlue = 4, // 经典纸面（Peak=Black, Trough=Blue）
    RedWhiteBlack = 5,  // Petrel 经典黑白红（Peak=Red, Trough=Black）
    GreenWhiteMagenta = 6,
    CyanWhiteOrange = 7
};

constexpr int kSectionColorMapCount = 8;

// finding-150：零幅值锚定白色的对称色带——k=1（零幅值）→ (255,255,255)，
// k=0（满幅）→ 端色 (r,g,b)。
inline QRgb WhiteAnchoredRamp(float k, float r, float g, float b) {
    return qRgba(ToByte(r + (1.0f - r) * k), ToByte(g + (1.0f - g) * k),
                 ToByte(b + (1.0f - b) * k), 255);
}

// D2.8：colormap 采样（t ∈ [-1,1] → RGB），预设 8 档，共用 Petrel 单一色标源
inline QRgb SampleColorMap(SectionColorMapType type, float t) {
    switch (type) {
    case SectionColorMapType::RedWhiteBlue:
        return static_cast<QRgb>(colormaps::sampleBipolar(colormaps::PetrelRampId::RedWhiteBlue, t));
    case SectionColorMapType::BlueWhiteRed:
        return static_cast<QRgb>(colormaps::sampleBipolar(colormaps::PetrelRampId::BlueWhiteRed, t));
    case SectionColorMapType::Grayscale: {
        const unsigned char g = ToByte((t + 1.0f) * 0.5f);
        return qRgba(g, g, g, 255);
    }
    case SectionColorMapType::BlackWhiteBlue:
        return static_cast<QRgb>(colormaps::sampleBipolar(colormaps::PetrelRampId::BlackWhiteBlue, t));
    case SectionColorMapType::RedWhiteBlack:
        return static_cast<QRgb>(colormaps::sampleBipolar(colormaps::PetrelRampId::BlackWhiteRed, t));
    case SectionColorMapType::GreenWhiteMagenta:
        return static_cast<QRgb>(colormaps::sampleBipolar(colormaps::PetrelRampId::GreenWhiteMagenta, t));
    case SectionColorMapType::CyanWhiteOrange:
        return static_cast<QRgb>(colormaps::sampleBipolar(colormaps::PetrelRampId::BrownWhiteTeal, t));
    case SectionColorMapType::Rainbow:
    default:
        return static_cast<QRgb>(colormaps::sampleUnipolar(colormaps::PetrelRampId::ImpedanceSpectrum,
                                                           (std::clamp(t, -1.0f, 1.0f) + 1.0f) * 0.5f));
    }
}

} // namespace seismic
