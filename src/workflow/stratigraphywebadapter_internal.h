// 层：功能
#pragma once

#include <QJsonObject>
#include <QString>
#include <optional>
#include <vector>

#include "algorithms/stratigraphy/clustering.h"
#include "algorithms/stratigraphy/sequence_engine.h"

namespace paleo::data {
struct InterpretationClustering;
struct InterpretationDocument;
struct WellInterpretation;
}

namespace paleo::stratigraphy_web {

std::vector<WellEvidence> collectWellEvidence(const paleo::data::InterpretationDocument &document,
                                              const std::vector<long long> &wellIds);

std::optional<ReferenceWell> makeReferenceWell(const paleo::data::WellInterpretation &well);
std::optional<SequenceInput> makeSequenceInput(const paleo::data::WellInterpretation &target,
                                               const paleo::data::WellInterpretation &reference);

void applyClustering(paleo::data::InterpretationDocument &document,
                     const std::vector<long long> &wellIds,
                     const std::vector<WellEvidence> &evidence,
                     ClusterMethod method, int count, double sensitivity,
                     const QString &runId);

void applySequencePrediction(paleo::data::WellInterpretation &well,
                             const SequencePrediction &prediction,
                             const ReferenceWell &reference,
                             const QString &runId);

QJsonObject clusteringPayload(const paleo::data::InterpretationClustering &clustering,
                              const PairMatrix &matrix,
                              const ClusterDiagnostics &diagnostics);
QJsonObject sequencePayload(const SequencePrediction &prediction);

} // namespace paleo::stratigraphy_web
