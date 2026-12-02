// 层：数据
#pragma once

#include "types.h"

#include <span>

// 层：数据
namespace paleo::singlefactor
{

// 连续局部方向 IDW。调用前必须 resolveParameters，且 autosApplied 为真。
// 不分配像元×井或像元×方向采样矩阵；查询按批处理。
// 硬屏障默认 grid_connectivity_v1（有限端可绕行）；同分量内权重与克里金邻域
// 使用 FaultPathMetric 绕行距离，直线不得穿过屏障实体（D2-01）。
// 落在屏障格/线上的井仍按 labelHardBarriers 记为 ambiguous 并拒绝插值（D2-02）。
QueryResult evaluateAt( const PreparedInput &input, std::span<const Point2> queryPoints,
                        const ResolvedParameters &parameters, const Control &control );

SurfaceResult evaluateLocalIdw( const PreparedInput &input, const GridSpec &grid,
                                const ResolvedParameters &parameters, const Control &control );

} // namespace paleo::singlefactor
