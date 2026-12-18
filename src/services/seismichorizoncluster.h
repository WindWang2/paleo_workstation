// 层：数据
#pragma once
#include "../domain/seismicclustercontracts.h"
#include <functional>

enum class SeismicHorizonSource { TimeRaster, Scatter };

// 当前层位反射特征的确定性聚类，像元值是本次运行的簇号 1..clusterCount。
// Scatter 直接用 SMI 原始点的 Inline/Crossline/TWT 提取，逐道核对实际 XY；
// 输出按实际 XY 装入同尺寸北向上网格，同像元取距格心最近的原始点。
// 不外推层位，不填补测网外/缺道数据。调用方把工作放在任务线程。
SeismicClusterResult clusterSeismicHorizon(
    const QString &seismicPath, const QString &horizonPath,
    const QString &cacheDir, int clusterCount,
    const std::function<void(int)> &progress = {},
    const std::function<bool()> &cancel = {},
    SeismicHorizonSource source = SeismicHorizonSource::TimeRaster);

SeismicClusterResult clusterSeismicStratigraphicWindow(
    const QString &projectDir, const QString &targetUnitOrHorizon,
    const QString &schemeId, const QString &revision,
    int clusterCount,
    const std::function<void(int)> &progress = {},
    const std::function<bool()> &cancel = {});

namespace paleo::strat { struct UnitSelection; }
SeismicClusterResult clusterSeismicStratigraphicWindow(
    const QString &projectDir,const paleo::strat::UnitSelection &unit,const QString &seismicPath,
    int clusterCount,const std::function<void(int)> &progress={},
    const std::function<bool()> &cancel={});
