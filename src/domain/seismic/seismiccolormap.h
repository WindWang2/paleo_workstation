// 层：数据
#pragma once

// 转发到 vendor/sbm 的上游实现（Seismic-Body-Management @ aae56c77）。
// 仅服务 sbm 底层渲染契约；Paleo 2D/3D 地震 UI 色标统一以
// src/ui/seismicsection/seismiccolormap.h 的 SampleColorMap 为单一事实源。
// 新代码优先走 Engine/Sdk.h 的 sdk::Dataset facade。
#include "Render/ColorMap.h"
