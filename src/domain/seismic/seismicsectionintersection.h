// 层：数据
#pragma once

#include "domain/seismic/seismicsectionobject.h"

#include <QString>
#include <QVector>
#include <QtNumeric>

namespace paleo::seismicobj {

// 相交剖面处同一层位的 TWT 闭合差（otherTwtMs - thisTwtMs）。
struct SectionHorizonTieDiff {
  QString horizonName;
  double thisTwtMs = qQNaN();
  double otherTwtMs = qQNaN();
  double deltaMs = qQNaN();

  bool operator==(const SectionHorizonTieDiff &other) const;
};

// 两条地震剖面平面测线的实时派生交点及层位闭合信息（不落库）。
struct SectionIntersection {
  QString otherSectionId;
  QString otherSectionName;
  QString otherLineCode;
  double thisFrac = 0.0;
  double thisDistanceM = 0.0;
  double otherFrac = 0.0;
  double otherDistanceM = 0.0;
  double mapX = 0.0;
  double mapY = 0.0;
  QVector<SectionHorizonTieDiff> horizonDiffs;

  bool operator==(const SectionIntersection &other) const;
};

// 按 horizonId 或层位名匹配两剖面的平均/给定 TWT，返回闭合差列表。
QVector<SectionHorizonTieDiff> computeHorizonTieDiffs(
    const QVector<SectionStratumAttribute> &thisStrata,
    const QVector<SectionStratumAttribute> &otherStrata);

// 计算 target 剖面与 candidates 集合中所有相交剖面的交点（按 thisFrac 升序排列）。
QVector<SectionIntersection> computeSectionIntersections(
    const SeismicSectionObject &target,
    const QVector<SeismicSectionObject> &candidates,
    bool visibleOnMapOnly = true);

} // namespace paleo::seismicobj
