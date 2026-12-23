// 层：数据
#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QVector>
#include <QtNumeric>

namespace paleo::seismicobj {

enum class SectionKind {
  Inline = 0,
  Crossline = 1,
  ArbitraryLine = 2,
  WellLine = 3,
  TimeSlice = 4,
};

QString sectionKindToString(SectionKind kind);
SectionKind sectionKindFromString(const QString &text);
QString sectionKindDisplayName(SectionKind kind);

enum class MarkerSymbolShape {
  Diamond = 0,
  Triangle = 1,
  Star = 2,
  Target = 3,
  Pin = 4,
};

QString markerSymbolShapeToString(MarkerSymbolShape shape);
MarkerSymbolShape markerSymbolShapeFromString(const QString &text);

// 深度值来源（剖面点位 depthM）。
enum class DepthSource {
  Unknown = 0,
  TimeDepthModel = 1,
  ConstantVelocity = 2,
  Manual = 3
};

// 点位坐标归一化时，以哪一域为权威输入。
enum class MarkerCoordDomain {
  Auto = 0,     // 同步 tracePos；缺平面则由剖面推；有平面则保留并刷新 distanceM
  Section = 1,  // 以 traceFrac 为准，重算平面坐标
  Map = 2       // 以 mapX/mapY 为准，反投影到剖面
};

enum class StratBindingMode {
  Unbound = 0,
  Auto = 1,
  Manual = 2
};

// 点在地层格架中的位置（保存绑定结果 + 来源指纹）。
struct SectionPointStratPosition {
  QString frameworkAssetId;
  QString frameworkVersionId;
  QString unitId;
  QString unitPath;  // 绑定时的格架单元路径（SequenceFramework::unitPath），供导出 unit_path
  QString markerBedId;
  QString topHorizonName;
  QString bottomHorizonName;
  double topTwtMs = qQNaN();
  double bottomTwtMs = qQNaN();
  double relativePosition = qQNaN();
  QString schemeId;
  QString revision;
  StratBindingMode mode = StratBindingMode::Unbound;
  bool stale = false;
  QString boundUtc;

  QJsonObject toJsonObject() const;
  static SectionPointStratPosition fromJsonObject(const QJsonObject &obj);
  bool operator==(const SectionPointStratPosition &other) const;
  bool isBound() const { return mode != StratBindingMode::Unbound; }
};

// 剖面上的特殊点位标注（构造高点、岩性异常、井位标志、断层断点或自定义点位）。
// 同时携带剖面坐标（tracePos / traceFrac / distanceM / twtMs / depthM）与平面坐标（mapX / mapY）。
struct SectionPointMarker {
  QString id;
  QString name;
  QString category = QStringLiteral("自定义");
  double tracePos = 0.0;
  double traceFrac = 0.0;
  double distanceM = 0.0;
  double twtMs = 0.0;
  double depthM = qQNaN();
  double mapX = qQNaN();
  double mapY = qQNaN();
  QString stratumName;
  QString note;
  QString colorHex = QStringLiteral("#E53935");
  bool visible = true;
  MarkerSymbolShape symbolShape = MarkerSymbolShape::Diamond;
  QString wellId;
  QString evidenceId;
  QString createdUtc;
  QString updatedUtc;
  DepthSource depthSource = DepthSource::Unknown;
  SectionPointStratPosition strat;

  QJsonObject toJsonObject() const;
  static SectionPointMarker fromJsonObject(const QJsonObject &obj);
  bool operator==(const SectionPointMarker &other) const;
};

// 剖面上的区间/异常带标注（河道带、强振幅异常体、断块区、储层目标段等）。
struct SectionZoneAnnotation {
  QString id;
  QString name;
  QString category = QStringLiteral("异常带");
  double startFrac = 0.0;
  double endFrac = 0.0;
  double topTwtMs = qQNaN();
  double bottomTwtMs = qQNaN();
  QString colorHex = QStringLiteral("#D97706");
  QString stratumName;
  QString note;
  bool visible = true;
  QString updatedUtc;

  SectionZoneAnnotation normalized() const;
  QJsonObject toJsonObject() const;
  static SectionZoneAnnotation fromJsonObject(const QJsonObject &obj);
  bool operator==(const SectionZoneAnnotation &other) const;
};

// 沿剖面采样的一条工程地震层位 TWT 序列（供刷新地层属性统计使用）。
struct HorizonProfileSample {
  QString horizonId;
  QString name;
  QString colorHex;
  QVector<double> twtMsSamples;
};

// 剖面关联的地层属性（层位顶底、岩性、地震/沉积相、平均时间与厚度、扩展键值属性）。
struct SectionStratumAttribute {
  QString id;
  QString horizonId;
  QString name;
  QString topHorizonName;
  QString bottomHorizonName;
  QString lithology;
  QString facies;
  double avgTwtMs = qQNaN();
  double minTwtMs = qQNaN();
  double maxTwtMs = qQNaN();
  double sampleCoverage = qQNaN();
  double thicknessMs = qQNaN();
  double thicknessM = qQNaN();
  QString colorHex = QStringLiteral("#2E7D32");
  QVariantMap properties;

  QJsonObject toJsonObject() const;
  static SectionStratumAttribute fromJsonObject(const QJsonObject &obj);
  bool operator==(const SectionStratumAttribute &other) const;
};

// 剖面在平面图上的测线几何（坐标系、折线顶点、累计距离、总长与主方位角），
// 提供「剖面分数位置 ↔ 平面 XY」及「平面任意点 → 剖面投影」双向换算。
struct SectionPlanarGeometry {
  QString crs;
  QVector<QPair<double, double>> polyline;
  QVector<double> cumulativeDistancesM;
  double totalLengthM = 0.0;
  double azimuthDeg = 0.0;
  QString startLabel = QStringLiteral("A");
  QString endLabel = QStringLiteral("A'");
  QStringList vertexWellIds;
  bool visibleOnMap = true;

  bool isValid() const { return polyline.size() >= 2; }
  void recomputeMetrics();
  bool pointAtFraction(double frac, double *outX, double *outY,
                       double *outDistM = nullptr) const;
  bool projectMapPoint(double x, double y, double *outFrac,
                       double *outDistM = nullptr,
                       double *outPerpDistM = nullptr,
                       QPair<double, double> *outSnapped = nullptr) const;

  QJsonObject toJsonObject() const;
  static SectionPlanarGeometry fromJsonObject(const QJsonObject &obj);
  bool operator==(const SectionPlanarGeometry &other) const;
};

// 剖面视图默认显示态（色标、显示模式、增益、垂直单位与初始视口范围）。
struct SectionDisplayDefaults {
  QString colorMapId;
  QString displayMode;
  double gain = 1.0;
  QString verticalUnit = QStringLiteral("ms");
  double viewStartFrac = 0.0;
  double viewEndFrac = 1.0;
  double viewTopTwtMs = qQNaN();
  double viewBottomTwtMs = qQNaN();

  QJsonObject toJsonObject() const;
  static SectionDisplayDefaults fromJsonObject(const QJsonObject &obj);
  bool operator==(const SectionDisplayDefaults &other) const;
};

// 剖面本身的数据摘要信息（类型、来源地震体、线号、道数×样点数、时窗、关联井、网格路径）。
struct SectionProfileMeta {
  SectionKind kind = SectionKind::ArbitraryLine;
  QString sourceVolumePath;
  QString sourceAssetId;
  int lineIndex = -1;
  int traceCount = 0;
  int sampleCount = 0;
  double startTimeMs = 0.0;
  double sampleIntervalMs = 2.0;
  double endTimeMs = 0.0;
  QString verticalUnit = QStringLiteral("ms");
  QStringList wellIds;
  QVector<QPair<int, int>> gridPath; // (inline, xline)
  SectionDisplayDefaults displayDefaults;

  QJsonObject toJsonObject() const;
  static SectionProfileMeta fromJsonObject(const QJsonObject &obj);
  bool operator==(const SectionProfileMeta &other) const;
};

// 地震剖面一级数据对象：整合剖面基本信息、平面测线信息、地层属性集合、点位与区间标注集合。
struct SeismicSectionObject {
  int schemaVersion = 3;
  QString id;
  QString name;
  QString lineCode;
  QString description;
  QStringList tags;
  QString createdUtc;
  QString updatedUtc;
  SectionProfileMeta profile;
  SectionPlanarGeometry planar;
  QVector<SectionStratumAttribute> strata;
  QVector<SectionPointMarker> markers;
  QVector<SectionZoneAnnotation> zones;

  bool isValid() const { return !id.isEmpty() && !name.isEmpty(); }
  const SectionPointMarker *findMarker(const QString &markerId) const;
  SectionPointMarker *findMarker(const QString &markerId);
  const SectionZoneAnnotation *findZone(const QString &zoneId) const;
  SectionZoneAnnotation *findZone(const QString &zoneId);
  const SectionStratumAttribute *findStratum(const QString &stratumId) const;
  SectionStratumAttribute *findStratum(const QString &stratumId);

  QJsonObject toJsonObject() const;
  static SeismicSectionObject fromJsonObject(const QJsonObject &obj);
  QByteArray toJson() const;
  static SeismicSectionObject fromJson(const QByteArray &data, bool *ok = nullptr);
  bool operator==(const SeismicSectionObject &other) const;
};

struct SeismicSectionCollection {
  int schemaVersion = 2;
  QVector<SeismicSectionObject> sections;

  const SeismicSectionObject *findById(const QString &sectionId) const;
  SeismicSectionObject *findById(const QString &sectionId);
  void upsert(const SeismicSectionObject &section);
  bool remove(const QString &sectionId);

  QByteArray toJson() const;
  static SeismicSectionCollection fromJson(const QByteArray &data, bool *ok = nullptr);
  bool operator==(const SeismicSectionCollection &other) const;
};

} // namespace paleo::seismicobj
