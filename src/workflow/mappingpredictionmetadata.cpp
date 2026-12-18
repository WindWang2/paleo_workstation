// 层：功能
#include "mappingpredictionmetadata.h"

#include "../domain/faciescatalog.h"

#include <QCoreApplication>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>

#include <cmath>

namespace paleo::mapping {

paleo::VoidResult validateWellPredictionIntervals(
    const RemotePredictionRequest &request,
    const RemotePredictionResult &result,
    const QVariantList &schema,
    const QSet<int> &codes,
    const std::function<bool(const QVariantMap &)> &isSkipped,
    QVariantList &points) {
  bool valid = true;
  if (request.kind != QLatin1String("wells")) {
    return paleo::VoidResult::ok({});
  }
  for (int i = 0; i < points.size() && valid; ++i) {
    auto point = points[i].toMap();
    const auto intervals =
        QJsonDocument::fromJson(
            point.value(QStringLiteral("facies_intervals")).toString().toUtf8())
            .toVariant()
            .toList();
    if (isSkipped && isSkipped(point)) {
      const auto json = QJsonDocument::fromJson(
          point.value(QStringLiteral("facies_intervals")).toString().toUtf8());
      valid = json.isArray() && json.array().isEmpty();
      point.insert(QStringLiteral("horizon"), request.horizon);
      point.insert(QStringLiteral("depth_mock"), false);
      point.insert(QStringLiteral("predicted_intervals"), QStringLiteral("[]"));
      for (const auto &key : {"facies_name", "subfacies", "microfacies", "dominant_facies", "predicted_dominant"}) {
        point.insert(QLatin1String(key), QVariant());
      }
      point.insert(QStringLiteral("facies_label"),
                   QCoreApplication::translate("MappingWorkbench", "未预测"));
      point.insert(QStringLiteral("facies_scope"), QStringLiteral("formation"));
      point.insert(QStringLiteral("formation"), request.horizon);
      point.insert(QStringLiteral("coverage"), 0.0);
      points[i] = point;
      continue;
    }
    const double rangeTop = result.partialWellCoverage
        ? point.value(QStringLiteral("prediction_depth_top")).toDouble()
        : request.wells[i].toMap().value(QStringLiteral("depth_top")).toDouble();
    const double rangeBase = result.partialWellCoverage
        ? point.value(QStringLiteral("prediction_depth_bottom")).toDouble()
        : request.wells[i].toMap().value(QStringLiteral("depth_bottom")).toDouble();
    if (result.currentFormationOnly) {
      const auto frozen = QJsonDocument::fromJson(
          point.value(QStringLiteral("formation_intervals")).toString().toUtf8())
          .toVariant()
          .toList();
      const auto formation = frozen.value(0).toMap();
      valid = frozen.size() == 1 &&
          formation.value(QStringLiteral("name")).toString().compare(request.horizon, Qt::CaseInsensitive) == 0 &&
          formation.value(QStringLiteral("top")).toDouble() == rangeTop &&
          formation.value(QStringLiteral("bottom")).toDouble() == rangeBase;
    }
    double last = rangeTop;
    valid = valid && !intervals.isEmpty() && intervals.size() <= 10000;
    for (const auto &v : intervals) {
      const auto interval = v.toMap();
      bool topOk = false, bottomOk = false;
      const double top = interval.value(QStringLiteral("top")).toDouble(&topOk);
      const double bottom = interval.value(QStringLiteral("bottom")).toDouble(&bottomOk);
      valid = valid && topOk && bottomOk && std::isfinite(top) &&
              std::isfinite(bottom) && bottom >= top &&
              (result.partialWellCoverage ? top >= last - 1e-6 && bottom <= rangeBase + 1e-6
                                          : std::abs(top - last) < 1e-6) &&
              codes.contains(interval.value(QStringLiteral("code")).toInt());
      last = bottom;
    }
    valid = valid &&
            std::isfinite(rangeTop) && std::isfinite(rangeBase) && rangeBase > rangeTop &&
            (result.partialWellCoverage || std::abs(last - rangeBase) < 1e-6);
    if (!valid) {
      return paleo::VoidResult::error(
          QStringLiteral("mapping.prediction.invalid_interval"),
          QCoreApplication::translate("MappingWorkbench", "井 %1 的预测井段或层段范围不一致，未发布")
              .arg(point.value(QStringLiteral("name"), point.value(QStringLiteral("id"))).toString()));
    }
    for (const auto &key : {"log_version_id", "horizon", "depth_mock"}) {
      point.insert(
          QLatin1String(key),
          QLatin1String(key) == QLatin1String("horizon")
              ? QVariant(request.horizon)
              : (QLatin1String(key) == QLatin1String("depth_mock") && result.partialWellCoverage
                     ? QVariant(false)
                     : request.wells[i].toMap().value(QLatin1String(key))));
    }
    point.insert(QStringLiteral("predicted_intervals"), point.value(QStringLiteral("facies_intervals")));
    const auto attrs = FaciesCatalog::attributes(schema, point.value(QStringLiteral("facies_code")));
    for (auto a = attrs.cbegin(); a != attrs.cend(); ++a) {
      point.insert(a.key(), a.value());
    }
    points[i] = point;
  }
  return valid
      ? paleo::VoidResult::ok({})
      : paleo::VoidResult::error(
            QStringLiteral("mapping.prediction.invalid_interval"),
            QCoreApplication::translate("MappingWorkbench", "预测分类或请求层段不一致，未发布"));
}

QString formatAllWellsSkippedError(const QVariantList &points) {
  QStringList reasons;
  for (const auto &value : points) {
    const auto r = value.toMap().value(QStringLiteral("prediction_reason")).toString();
    if (!r.isEmpty() && !reasons.contains(r)) {
      reasons << r;
    }
  }
  const QString suffix = reasons.isEmpty()
      ? QString()
      : QCoreApplication::translate("MappingWorkbench", "：%1")
            .arg(reasons.join(QCoreApplication::translate("MappingWorkbench", "；")));
  return QCoreApplication::translate("MappingWorkbench", "所选井均无法预测%1").arg(suffix);
}

WellPredictionEvidenceSummary buildWellPredictionEvidence(
    const QVariantList &requestedWells,
    const QVariantList &points,
    const QString &horizon) {
  WellPredictionEvidenceSummary summary;
  QHash<QString, QVariantMap> requestedById;
  for (const auto &entry : requestedWells) {
    const auto row = entry.toMap();
    requestedById.insert(row.value(QStringLiteral("id")).toString(), row);
  }
  for (const auto &value : points) {
    const auto point = value.toMap();
    const auto model = point.value(QStringLiteral("prediction_model")).toString();
    if (!model.isEmpty()) {
      for (const auto &name : model.split(QStringLiteral("；"), Qt::SkipEmptyParts)) {
        if (!summary.modelNames.contains(name)) {
          summary.modelNames << name;
        }
      }
    }
    const auto requested = requestedById.value(point.value(QStringLiteral("id")).toString());
    const bool used = !point.value(QStringLiteral("facies_code")).isNull() &&
        point.value(QStringLiteral("prediction_status")).toString() != QStringLiteral("未预测");
    QVariantMap well{
        {QStringLiteral("id"), point.value(QStringLiteral("id"))},
        {QStringLiteral("entity_id"), point.value(QStringLiteral("id"))},
        {QStringLiteral("name"), point.value(QStringLiteral("name"), requested.value(QStringLiteral("name")))},
        {QStringLiteral("horizon"), horizon},
        {QStringLiteral("facies_code"), point.value(QStringLiteral("facies_code"))},
        {QStringLiteral("log_version_id"), requested.value(QStringLiteral("log_version_id"))},
        {QStringLiteral("source_version_ids"), requested.value(QStringLiteral("parents"))},
        {QStringLiteral("source_record_id"), point.value(QStringLiteral("id"))},
        {QStringLiteral("participating"), used}};
    if (!used) {
      well.insert(QStringLiteral("reason"), point.value(QStringLiteral("prediction_reason")));
      summary.skippedWells << well;
      ++summary.skippedCount;
    } else {
      summary.supportingWells << well;
      ++summary.predictedWellCount;
    }
  }
  return summary;
}

QVariantMap buildPredictionCommonParameters(
    const RemotePredictionRequest &request,
    const RemotePredictionResult &result,
    const QVariantList &schema) {
  return {
      {QStringLiteral("mock"), result.mock},
      {QStringLiteral("method"), result.method},
      {QStringLiteral("request_id"), request.id},
      {QStringLiteral("facies"), schema},
      {QStringLiteral("prediction_level"), QStringLiteral("micro_facies")},
      {QStringLiteral("facies_schema"), QStringLiteral("paleo_facies_hierarchy_v1")},
      {QStringLiteral("wells"), request.wells},
      {QStringLiteral("columns"), request.columns},
      {QStringLiteral("rows"), request.rows},
      {QStringLiteral("extent"), QVariantList{request.extent.left(), request.extent.top(),
                                              request.extent.width(), request.extent.height()}}};
}

} // namespace paleo::mapping
