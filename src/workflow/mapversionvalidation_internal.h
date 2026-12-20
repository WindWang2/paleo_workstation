// 层：功能
#pragma once
#include "../catalog/datacatalog.h"
#include "../domain/interpretationevidence.h"
#include "../qgis/mapversionlayerops.h"
#include <QSet>
#include <QStringList>
#include <QVector>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>

class MapVersionController;

// Thin pure-Qt façade over paleo::qgis EvidenceCommitProof.
class MapVersionEvidenceCommitProof final {
public:
  static bool validFor(QObject *layer, const QString &horizon, const DataCatalog *catalog) {
    return paleo::qgis::isEvidenceCommitProofValid(layer, horizon, catalog);
  }
};

// Shared by synchronous saves and the cancellable owner-thread query. No live
// layer is retained here; each feature is consumed once and only indexes/counts
// survive the batch. Catalog answers are deduplicated by immutable version ID.
struct MapVersionEvidenceScan {
  QSet<QString> layerUids, inputVersions;
  QVariantMap statuses;
  qint64 featureCount = 0;

  bool append(const paleo::qgis::EvidenceFeatureRow &row, const QString &horizon,
              DataCatalog *catalog, QString *error, bool requireStableIdentity = false) {
    const auto fail = [&](const QString &message) { if (error) *error = message; return false; };
    ++featureCount;
    const auto &uid = row.uid;
    if (requireStableIdentity && uid.isEmpty())
      return fail(QObject::tr("图元身份缺失，请修复工作副本后保存"));
    if (!uid.isEmpty() && layerUids.contains(uid))
      return fail(QObject::tr("证据图层中存在重复图元身份，请在工作副本中复核后保存"));
    if (!uid.isEmpty()) layerUids.insert(uid);
    for (const auto &rawPair : {QPair<bool, QString>{row.hasParents, row.parentsRaw},
                                QPair<bool, QString>{row.hasRoots, row.rootsRaw}}) {
      if (!rawPair.first || rawPair.second.isEmpty()) continue;
      QJsonParseError parse; const auto json = QJsonDocument::fromJson(rawPair.second.toUtf8(), &parse);
      if (parse.error != QJsonParseError::NoError || !json.isArray())
        return fail(QObject::tr("图元来源身份损坏，原关联未覆盖"));
      for (const auto &parent : json.array()) if (!parent.isString() || parent.toString().trimmed().isEmpty())
        return fail(QObject::tr("图元来源身份损坏，原关联未覆盖"));
    }
    QVariantList records; QVariantMap interpretation;
    if (row.hasEvidence && !paleo::evidence::decodeRecords(row.evidenceRaw, &records, error)) return false;
    if (row.hasInterpretation && !paleo::evidence::decodeInterpretation(row.interpretationRaw, &interpretation, error)) return false;
    const QVariantMap target{{"horizon", horizon}, {"feature_uid", uid}, {"geometry_hash", row.geometryHash}};
    if (!interpretation.isEmpty() && (interpretation.value("feature_uid") != target.value("feature_uid") ||
        interpretation.value("horizon") != target.value("horizon")))
      return fail(QObject::tr("解释身份或层位与当前图斑不一致，请先复核"));
    for (const auto &finding : paleo::evidence::check(records, interpretation, target))
      if (finding.toMap().value("severity").toString() == "Blocking")
        return fail(finding.toMap().value("message").toString());
    const auto status = interpretation.value("status", "Proposed").toString();
    statuses.insert(status, statuses.value(status).toLongLong() + 1);
    for (const auto &entry : records) {
      const auto rec = entry.toMap(); const auto source = rec.value("source_version").toString();
      if (!rec.value("feature_uid").toString().isEmpty() && rec.value("feature_uid").toString() != uid)
        return fail(QObject::tr("证据关联指向其他图元，不能提交"));
      if (rec.value("unlinked", rec.value("tombstone", false)).toBool() || source.isEmpty() || inputVersions.contains(source)) continue;
      if (catalog && catalog->versionById(source).id.isEmpty())
        return fail(QObject::tr("图斑证据引用的来源版本缺失：%1").arg(source));
      inputVersions.insert(source);
    }
    return true;
  }
  QVariantList citedSources(DataCatalog *catalog) const {
    QStringList ids = inputVersions.values();
    ids.sort();
    QVariantList out;
    for (const auto &id : ids) {
      QVariantMap row{{"version_id", id}};
      if (catalog) {
        const auto version = catalog->versionById(id);
        if (!version.id.isEmpty()) {
          row.insert("asset_id", version.assetId);
          row.insert("sha256", version.sha256);
          row.insert("horizon", version.extra.value("horizon").toString());
        }
      }
      out << row;
    }
    return out;
  }
  QVariantMap summary() const { return {{"feature_count", featureCount}, {"statuses", statuses}}; }
};

// Append-only retention on the cited catalog version. The frozen cited_sources
// list is the publish gate; this extra only stops a later purge. A missing
// update must not pretend the map row was never saved.
inline QStringList mapResultRetention(const QVariant &value) {
  QStringList tokens = value.toStringList();
  if (!tokens.isEmpty()) return tokens;
  for (const auto &entry : value.toList()) {
    const auto token = entry.toString();
    if (!token.isEmpty()) tokens << token;
  }
  return tokens;
}
struct MapVersionSaveCapture {
  QString horizon;
  QString projectDirectory;
  quint64 epoch = 0;
  QString attemptId;
  int version = 0;
  struct Layer {
    QString id;
    QPointer<QObject> layer;
    bool hadEditBuffer = false;
    int undoCount = 0;
  };
  QVector<Layer> layers;
  QStringList committedLayers;
  QStringList pendingLayers;
  // #1087：区分工作副本提交与引用保留两个待补步骤，避免 retain 失败后
  // 下次保存把已提交层当成完成并跳过 retain 重试。
  QString pendingStage; // "work_commit" | "retain"
  QVariantMap provenance;
};

inline bool retainMapCitations(DataCatalog *catalog, const QString &horizon, int version,
                                const QVariantMap &provenance, QString *error) {
  if (!catalog || version <= 0) return true;
  const auto token = horizon + QLatin1Char('/') + QString::number(version);
  for (const auto &entry : provenance.value(QStringLiteral("cited_sources")).toList()) {
    const auto id = entry.toMap().value(QStringLiteral("version_id")).toString();
    if (id.isEmpty()) continue;
    const auto current = catalog->versionById(id);
    if (current.id.isEmpty()) {
      if (error) *error = QObject::tr("图斑证据引用的来源版本缺失：%1").arg(id);
      return false;
    }
    auto tokens = mapResultRetention(current.extra.value(QStringLiteral("retained_by_map_results")));
    if (tokens.contains(token)) continue;
    tokens << token;
    QVariantList stored;
    for (const auto &item : tokens) stored << item;
    if (!catalog->updateVersionExtra(id, {{QStringLiteral("retained_by_map_results"), stored}}, error))
      return false;
  }
  return true;
}
