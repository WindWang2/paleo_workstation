// 层：数据
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace seismic::colormaps {

enum class PetrelRampId {
  RedWhiteBlue = 0,
  BlackWhiteRed,
  BlueWhiteRed,
  BlackWhiteBlue,
  BrownWhiteTeal,
  GreenWhiteMagenta,
  CoherenceAntTrack,
  SweetnessThermal,
  ImpedanceSpectrum
};

struct ColorStop {
  float pos = 0.0f;
  std::uint8_t r = 0;
  std::uint8_t g = 0;
  std::uint8_t b = 0;
};

inline std::uint32_t packArgb(std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a = 255) {
  return (std::uint32_t(a) << 24) | (std::uint32_t(r) << 16) |
         (std::uint32_t(g) << 8) | std::uint32_t(b);
}

inline std::uint8_t toByte(float v) {
  return static_cast<std::uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
}

inline std::vector<ColorStop> stopsForRamp(PetrelRampId id) {
  switch (id) {
  case PetrelRampId::RedWhiteBlue:
    return {
        {0.00f, 10, 27, 77},   {0.18f, 22, 74, 158},  {0.36f, 74, 144, 217},
        {0.50f, 255, 255, 255},{0.64f, 232, 106, 80}, {0.82f, 194, 29, 29},
        {1.00f, 79, 8, 16}};
  case PetrelRampId::BlackWhiteRed:
    return {
        {0.00f, 11, 13, 16},   {0.22f, 57, 65, 74},   {0.40f, 154, 164, 174},
        {0.50f, 255, 255, 255},{0.66f, 214, 90, 49},  {0.84f, 185, 28, 28},
        {1.00f, 112, 14, 18}};
  case PetrelRampId::BlueWhiteRed:
    return {
        {0.00f, 79, 8, 16},    {0.18f, 194, 29, 29},  {0.36f, 232, 106, 80},
        {0.50f, 255, 255, 255},{0.64f, 74, 144, 217}, {0.82f, 22, 74, 158},
        {1.00f, 10, 27, 77}};
  case PetrelRampId::BlackWhiteBlue:
    return {
        {0.00f, 10, 27, 77},   {0.18f, 22, 74, 158},  {0.36f, 74, 144, 217},
        {0.50f, 255, 255, 255},{0.66f, 154, 164, 174},{0.84f, 57, 65, 74},
        {1.00f, 11, 13, 16}};
  case PetrelRampId::BrownWhiteTeal:
    return {
        {0.00f, 84, 48, 5},    {0.24f, 191, 129, 45}, {0.42f, 238, 216, 174},
        {0.50f, 255, 255, 255},{0.58f, 178, 226, 220},{0.76f, 53, 151, 143},
        {1.00f, 0, 60, 48}};
  case PetrelRampId::GreenWhiteMagenta:
    return {
        {0.00f, 74, 12, 78},   {0.25f, 178, 34, 168}, {0.50f, 255, 255, 255},
        {0.75f, 28, 158, 68},  {1.00f, 10, 68, 28}};
  case PetrelRampId::CoherenceAntTrack:
    return {
        {0.00f, 9, 10, 12},    {0.38f, 42, 47, 54},
        {0.70f, 176, 183, 192},{1.00f, 248, 250, 252}};
  case PetrelRampId::SweetnessThermal:
    return {
        {0.00f, 18, 21, 46},   {0.28f, 106, 27, 109}, {0.58f, 212, 72, 59},
        {0.84f, 245, 166, 35}, {1.00f, 255, 249, 176}};
  case PetrelRampId::ImpedanceSpectrum:
  default:
    return {
        {0.00f, 36, 25, 99},   {0.20f, 31, 95, 184},  {0.42f, 42, 166, 160},
        {0.64f, 167, 209, 41}, {0.84f, 242, 142, 28}, {1.00f, 184, 29, 36}};
  }
}

inline std::uint32_t sampleStops(const std::vector<ColorStop> &stops, float u) {
  if (stops.empty())
    return packArgb(128, 128, 128);
  const float pos = std::clamp(u, 0.0f, 1.0f);
  if (stops.size() == 1 || pos <= stops.front().pos)
    return packArgb(stops.front().r, stops.front().g, stops.front().b);
  if (pos >= stops.back().pos)
    return packArgb(stops.back().r, stops.back().g, stops.back().b);
  std::size_t k = 0;
  while (k + 2 < stops.size() && stops[k + 1].pos < pos)
    ++k;
  const float span = std::max(1e-6f, stops[k + 1].pos - stops[k].pos);
  const float f = std::clamp((pos - stops[k].pos) / span, 0.0f, 1.0f);
  const auto &a = stops[k];
  const auto &b = stops[k + 1];
  const std::uint8_t r = toByte((float(a.r) + f * float(int(b.r) - int(a.r))) / 255.0f);
  const std::uint8_t g = toByte((float(a.g) + f * float(int(b.g) - int(a.g))) / 255.0f);
  const std::uint8_t bl = toByte((float(a.b) + f * float(int(b.b) - int(a.b))) / 255.0f);
  return packArgb(r, g, bl);
}

inline std::uint32_t sampleUnipolar(PetrelRampId id, float u) {
  return sampleStops(stopsForRamp(id), u);
}

inline std::uint32_t sampleBipolar(PetrelRampId id, float t) {
  const float clamped = std::clamp(t, -1.0f, 1.0f);
  const float signedMag = std::pow(std::abs(clamped), 0.78f);
  const float pos = 0.5f + (clamped < 0.0f ? -0.5f : 0.5f) * signedMag;
  std::uint32_t argb = sampleStops(stopsForRamp(id), pos);
  if (clamped != 0.0f && (id == PetrelRampId::RedWhiteBlue || id == PetrelRampId::BlueWhiteRed)) {
    std::uint8_t r = static_cast<std::uint8_t>((argb >> 16) & 0xFF);
    std::uint8_t g = static_cast<std::uint8_t>((argb >> 8) & 0xFF);
    std::uint8_t b = static_cast<std::uint8_t>(argb & 0xFF);
    const bool wantBlue = (id == PetrelRampId::RedWhiteBlue) ? (clamped < 0.0f) : (clamped > 0.0f);
    if (wantBlue && b <= r) {
      r = static_cast<std::uint8_t>(std::max(0, int(b) - 1));
      g = static_cast<std::uint8_t>(std::min(int(g), int(r)));
      argb = packArgb(r, g, b);
    } else if (!wantBlue && r <= b) {
      b = static_cast<std::uint8_t>(std::max(0, int(r) - 1));
      g = static_cast<std::uint8_t>(std::min(int(g), int(b)));
      argb = packArgb(r, g, b);
    }
  }
  return argb;
}

} // namespace seismic::colormaps
