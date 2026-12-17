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

  QJsonObject toJsonObject() const;
  static SectionPointMarker fromJsonObject(const QJsonObject &obj);
  bool operator==(const SectionPointMarker &other) const;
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
  double thicknessMs = qQNaN();
  double thicknessM = qQNaN();
  QString colorHex = QStringLiteral("#1B73D0");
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

  QJsonObject toJsonObject() const;
  static SectionProfileMeta fromJsonObject(const QJsonObject &obj);
  bool operator==(const SectionProfileMeta &other) const;
};

// 地震剖面一级数据对象：整合剖面基本信息、平面测线信息、地层属性集合与特殊点位标注集合。
struct SeismicSectionObject {
  QString id;
  QString name;
  QString description;
  QStringList tags;
  QString createdUtc;
  QString updatedUtc;
  SectionProfileMeta profile;
  SectionPlanarGeometry planar;
  QVector<SectionStratumAttribute> strata;
  QVector<SectionPointMarker> markers;

  bool isValid() const { return !id.isEmpty() && !name.isEmpty(); }
  const SectionPointMarker *findMarker(const QString &markerId) const;
  SectionPointMarker *findMarker(const QString &markerId);
  const SectionStratumAttribute *findStratum(const QString &stratumId) const;
  SectionStratumAttribute *findStratum(const QString &stratumId);

  QJsonObject toJsonObject() const;
  static SeismicSectionObject fromJsonObject(const QJsonObject &obj);
  QByteArray toJson() const;
  static SeismicSectionObject fromJson(const QByteArray &data, bool *ok = nullptr);
  bool operator==(const SeismicSectionObject &other) const;
};

struct SeismicSectionCollection {
  int schemaVersion = 1;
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
