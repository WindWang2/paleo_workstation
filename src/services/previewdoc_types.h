// 层：数据
#pragma once

// PreviewDoc 公开值类型（模块化 P1）：与 PreviewDocService 类声明拆开。

#include <QString>
#include <QVector>
#include <QStringList>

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


// PreviewDocService 公开值类型（原嵌套于类内；模块化 P1e 外提）。
// 类内保留 using 别名，既有 PreviewDocService::GeoJsonSummary 等写法继续可编译。

struct GeoJsonSummary
{
    bool hasBounds = false;
    double bounds[4] = {0, 0, 0, 0}; // [minX, minY, maxX, maxY]
    qint64 featureCount = 0;
    QStringList propKeys; // 排序去重
};

enum class ShaGatePolicy { MarkDownstreamStale, ReportOnly };

struct WorkbookSheetPreview
{
    QString name;
    QStringList headers;         // 首个非空行（表头）
    QVector<QStringList> rows;   // 表头之后的数据行（每行长度可与 headers 不齐）
};
struct WorkbookPreview
{
    bool ok = false;
    QString error;               // 文件级失败原因
    QString format;              // "spreadsheetml" | "xlsx" | "xml"
    QVector<WorkbookSheetPreview> sheets;
    QStringList issues;          // 文件级 issues
};

struct VdbPropertyTablePreview
{
    bool ok = false;
    QString error;
    QString typeCode;
    QString title;
    QString wellName;
    QString schemaSource;
    QStringList columns;
    QVector<QStringList> rows;
    int categoryCol = -1;
    int topDepthCol = -1;
    int bottomDepthCol = -1;
};

struct WaveletPreview
{
    bool ok = false;
    QString error;
    QString name;
    double sampleIntervalMs = 0.0;
    double t0Ms = 0.0;
    double amplitudeScale = 0.0;
    double peakAmplitude = 0.0;
    double dominantFreqHz = 0.0;
    QVector<double> timesMs;
    QVector<double> samples;
    QVector<double> freqsHz;
    QVector<double> amplitudes;
    QStringList metaLines;
};

struct FaultSummaryPreview
{
    bool ok = false;
    QString error;
    QString typeCode;
    QString verticalDomainLabel;
    QString zUnit;
    int faultCount = 0;
    int stickCount = 0;
    int pointCount = 0;
    QVector<QStringList> rows; // [断层名, 测网/测线, 棒号, 域, 点数, Z范围]
};

