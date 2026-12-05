// 层：功能
#pragma once

#include <QJsonObject>
#include <QString>
#include <vector>

#include "domain/stratigraphywebtypes.h"

namespace paleo::data {
struct InterpretationDocument;
}

namespace paleo::stratigraphy_web {

QJsonObject computeClustering(paleo::data::InterpretationDocument &document,
                              const std::vector<long long> &wellIds,
                              ClusterMethod method, int count, double sensitivity,
                              const QString &runId);
QJsonObject computeSequence(paleo::data::InterpretationDocument &document,
                            const std::vector<long long> &wellIds,
                            long long referenceWellId, const QString &runId);
QJsonObject computeCrosswell(paleo::data::InterpretationDocument &document,
                             const std::vector<long long> &wellIds,
                             const QString &runId);

} // namespace paleo::stratigraphy_web
