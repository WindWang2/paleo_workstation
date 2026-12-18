// 层：功能
#pragma once

#include "../ai/remotepredictionservice.h"
#include "../domain/result.h"

#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

namespace paleo::mapping {

struct WellPredictionEvidenceSummary {
  QVariantList supportingWells;
  QVariantList skippedWells;
  QStringList modelNames;
  int predictedWellCount = 0;
  int skippedCount = 0;
};

// Validates and enriches per-well interval predictions (pure Qt/domain contract; no QGIS dependency).
paleo::VoidResult validateWellPredictionIntervals(
    const RemotePredictionRequest &request,
    const RemotePredictionResult &result,
    const QVariantList &schema,
    const QSet<int> &codes,
    const std::function<bool(const QVariantMap &)> &isSkipped,
    QVariantList &points);

QString formatAllWellsSkippedError(const QVariantList &points);

WellPredictionEvidenceSummary buildWellPredictionEvidence(
    const QVariantList &requestedWells,
    const QVariantList &points,
    const QString &horizon);

QVariantMap buildPredictionCommonParameters(
    const RemotePredictionRequest &request,
    const RemotePredictionResult &result,
    const QVariantList &schema);

} // namespace paleo::mapping
