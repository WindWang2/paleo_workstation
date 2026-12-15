// 层：数据
#pragma once

// PreviewDoc 公开值类型（模块化 P1）：与 PreviewDocService 类声明拆开。

#include <QString>
#include <QVector>

struct AreaPlanarRange
{
    bool valid = false;
    double minX = 0, minY = 0, maxX = 0, maxY = 0;
    QString coordinateSystem, coordinateUnit;
};
struct AreaPlanarRanges
{
    AreaPlanarRange wells;    // 有井口坐标的井 → 最小外接矩形
    AreaPlanarRange seismic;  // 可换算地震体 → 并集矩形
    AreaPlanarRange merged;   // 工区范围 = 井 ∪ 地震；约定未确认/冲突时无效
    // 服务侧 status 原文（complete / partial / unavailable /
    // conventions-unconfirmed / conventions-mismatch），界面提示直显。
    QString status;
};

// 一条地震测线的时间剖面预览（列优先振幅：column * samples + sample）。
// 时间 = firstTimeMs + sample * sampleIntervalMs；缺道列是 NaN。
struct SurveyLinePreview
{
    bool ok = false;
    QString error;
    int columns = 0, samples = 0;
    double firstTimeMs = 0, sampleIntervalMs = 0;
    QVector<float> amplitudes;
    QString title;   // 如「INLINE 3200 时间剖面」
};

