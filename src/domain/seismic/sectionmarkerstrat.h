// 层：数据
#pragma once
#include "domain/seismic/seismicsectionobject.h"
#include "domain/sequenceframework.h"

#include <QString>
#include <QStringList>
#include <QVector>
#include <QtNumeric>

namespace paleo::seismicobj {

// 剖面层位曲线在某一显示列上的采样（供点位地层格架推断；不持久化）。
struct MarkerHorizonColumnSample {
  QString horizonName;
  double twtMs = qQNaN();
};

// 点位地层格架自动推断的输入快照。
struct MarkerStratInferInput {
  double twtMs = qQNaN();
  QVector<MarkerHorizonColumnSample> columnHorizons;
  SequenceFramework::Framework framework;
  QString frameworkAssetId;
  QString frameworkVersionId;
  QString schemeId;
  QString revision;
  QStringList mappingHorizons; // 浅→深；空则只填上下界面，不做单元归属
  double markerBedToleranceMs = 2.0;
  QString boundUtc;
};

// 纯函数：由点 TWT + 层位列采样 + 格架，推断 SectionPointStratPosition。
SectionPointStratPosition
inferMarkerStratPosition(const MarkerStratInferInput &in);

// 用推断结果生成显示名（单元路径优先，否则顶–底界面）。
QString
stratDisplayName(const SequenceFramework::Framework &fw,
                 const SectionPointStratPosition &strat,
                 const QString &fallbackStratumName = QString());

} // namespace paleo::seismicobj
