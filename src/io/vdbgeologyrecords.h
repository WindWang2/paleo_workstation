// 层：数据
// io 角色：解析
#pragma once

#include "../domain/faultset.h"
#include "../domain/result.h"
#include "../domain/vdbtypes.h"

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVector>

namespace paleo::io::vdbgeo {

// ---- 解释层位（VDB_313 时间3D / VDB_314 深度3D / VDB_315 时间2D / VDB_316 深度2D）----
struct VdbHorizonPoint {
  double x = 0.0, y = 0.0, z = 0.0;
  double lon = 0.0, lat = 0.0;
  bool hasXY = false, hasLonLat = false;
  QString surveyOrLine; // Survey_Name 或 Line_Name
  QString inlineId;     // Inline / Line
  QString xlineOrTrace; // Crossline / Trace
};

struct VdbHorizonData {
  QString typeCode; // VDB_313 / VDB_314 / VDB_315 / VDB_316
  QString strataName;
  paleo::fault::VerticalDomain verticalDomain = paleo::fault::VerticalDomain::TwtMs;
  int dimension = 3; // 2 or 3
  QString zUnit;     // "ms" or "m"
  QVector<VdbHorizonPoint> points;
  double zMin = 0.0, zMax = 0.0;
};

bool isVdbHorizonCode(const QString &typeCode);
bool isVdbFaultCode(const QString &typeCode);
bool isVdbFaultPolygonCode(const QString &typeCode);
bool isVdbHorizonGridCode(const QString &typeCode);
bool isVdbSeismicCode(const QString &typeCode);
bool isVdbWaveletCode(const QString &typeCode);

paleo::Result<VdbHorizonData> parseVdbHorizonJson(const QString &typeCode, const QByteArray &jsonBytes,
                                                  bool strictVdb314UntypedFields = false);
paleo::Result<QByteArray> encodeVdbHorizonJson(const VdbHorizonData &data);
// 导出散点文本（供 HorizonBinner / 2D 栅格预览使用）与 GeoJSON 点集。
QByteArray horizonToScatterText(const VdbHorizonData &data);
QByteArray horizonToGeoJson(const VdbHorizonData &data);

// ---- 断层（VDB_301 时间3D / VDB_302 深度3D / VDB_303 时间2D / VDB_304 深度2D）----
struct VdbFaultPoint {
  double x = 0.0, y = 0.0, z = 0.0;
  double lon = 0.0, lat = 0.0;
  bool hasXY = false, hasLonLat = false;
  QString inlineOrLine;
  QString xlineOrTrace;
};

struct VdbFaultStick {
  QString stickId;
  QString surveyOrLine;
  QVector<VdbFaultPoint> points;
};

struct VdbFaultData {
  QString typeCode; // VDB_301 / VDB_302 / VDB_303 / VDB_304
  QString faultName;
  QString surveyOrLine;
  paleo::fault::VerticalDomain verticalDomain = paleo::fault::VerticalDomain::TwtMs;
  int dimension = 3; // 2 or 3
  QString zUnit;     // "ms" or "m"
  int pointCount = 0;
  double xMin = 0.0, xMax = 0.0;
  double yMin = 0.0, yMax = 0.0;
  double zMin = 0.0, zMax = 0.0;
  QVector<VdbFaultStick> sticks;
};

paleo::Result<QVector<VdbFaultData>> parseVdbFaultJson(const QString &typeCode, const QByteArray &jsonBytes);
paleo::Result<QByteArray> encodeVdbFaultJson(const QVector<VdbFaultData> &faults);
// 转为 GeoJSON LineString/MultiLineString（可直接拖入 2D 地图查看平面位置与域属性）。
QByteArray faultsToGeoJson(const QVector<VdbFaultData> &faults);

// ---- 断层多边形（VDB_308 / VDB_2208）----
struct VdbPolygonVertex {
  double x = 0.0, y = 0.0, z = 0.0;
  double lon = 0.0, lat = 0.0;
  bool hasXY = false, hasLonLat = false, hasZ = false;
};

struct VdbFaultPolygon {
  QString typeCode;
  QString strataName;
  QString faultName;
  QString faultProperty;
  QString indexId;
  bool closed = false; // 原始输入首尾点是否已闭合
  QVector<VdbPolygonVertex> vertices;
};

paleo::Result<QVector<VdbFaultPolygon>> parseVdbFaultPolygonJson(const QString &typeCode,
                                                                 const QByteArray &jsonBytes);
paleo::Result<QByteArray> encodeVdbFaultPolygonJson(const QVector<VdbFaultPolygon> &polygons);
// 转为标准闭合 GeoJSON Polygon FeatureCollection（若未闭合则自动补首点并在 closed_input 属性留痕）。
paleo::Result<QByteArray> faultPolygonsToGeoJson(const QVector<VdbFaultPolygon> &polygons,
                                                 bool preferLonLat = false);
paleo::Result<QVector<VdbFaultPolygon>> faultPolygonsFromGeoJson(const QByteArray &geoJsonBytes,
                                                                 const QString &typeCode = QStringLiteral("VDB_308"));

// ---- 层位网格（VDB_305 时间域 / VDB_306 深度域）----
struct VdbHorizonGridCell {
  int inlineNumber = 0;
  int crosslineNumber = 0;
  double value = 0.0; // TWT (ms) 或 Depth (m)
  double confidence = 1.0;
};

struct VdbHorizonGrid {
  QString typeCode; // VDB_305 / VDB_306
  QString horizonName;
  paleo::fault::VerticalDomain verticalDomain = paleo::fault::VerticalDomain::TwtMs;
  QString zUnit; // "ms" or "m"
  QVector<VdbHorizonGridCell> cells;
  double zMin = 0.0, zMax = 0.0;
};

paleo::Result<VdbHorizonGrid> parseVdbHorizonGridJson(const QString &typeCode, const QByteArray &jsonBytes);
paleo::Result<QByteArray> encodeVdbHorizonGridJson(const VdbHorizonGrid &grid);
QByteArray horizonGridToCsv(const VdbHorizonGrid &grid);
bool looksLikeZmapGrid(const QByteArray &bytes, const QString &fileName = {});
paleo::Result<VdbHorizonGrid> zmapGridToHorizonGrid(const paleo::vdb::VdbZmapGrid &zmap);
paleo::Result<paleo::vdb::VdbZmapGrid> horizonGridToZmapGrid(const VdbHorizonGrid &grid);
QByteArray zmapGridToCsv(const paleo::vdb::VdbZmapGrid &zmap);

// ---- 地震子波（VDB_2268 主编目；VDB_2217 只读历史兼容）----
// 严格保留 VDB V2.0 标准表原文拼写 Welborel_No；Vec_Value 长度上限 2000 字符（超限显式报错）。
struct VdbWaveletData {
  QString typeCode = QStringLiteral("VDB_2268");
  QString waveletName;
  QString waveletType;
  QString phaseType;
  QString polarity;
  QString desc;
  QString dataSource;
  double mainFrequency = 0.0;
  bool hasMainFrequency = false;
  double bandwidthLow = 0.0;
  bool hasBandwidthLow = false;
  double bandwidthHigh = 0.0;
  bool hasBandwidthHigh = false;
  double phaseAngle = 0.0;
  bool hasPhaseAngle = false;
  int sampleRateMs = 0; // VDB_2268 仅允许 1 / 2 / 4 ms
  int waveletLength = 0;
  QVector<double> samples;
  double t0Ms = 0.0;
  double amplitudeScale = 0.0;
  QString surveyName;
  int inlineNo = 0;
  bool hasInlineNo = false;
  int crosslineNo = 0;
  bool hasCrosslineNo = false;
  int cdpNo = 0;
  bool hasCdpNo = false;
  QString welborelNo; // 严格保留 VDB 标准字段原文拼写 Welborel_No
  bool isLegacyFormat = false;
};

inline constexpr int kVdbWaveletVecValueMaxChars = 2000;

paleo::Result<VdbWaveletData> parseVdbWaveletJson(const QString &typeCode, const QByteArray &jsonBytes);
paleo::Result<QByteArray> encodeVdbWaveletJson(const VdbWaveletData &wavelet);

} // namespace paleo::io::vdbgeo
