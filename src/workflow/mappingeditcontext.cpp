// 层：功能
#include "../ai/chat/llmclient.h"
#include "../catalog/datacatalog.h"
#include "../domain/faciestaxonomy.h"
#include "../qgis/mappingartifactwriter.h"
#include "../qgis/qgislayerservice.h"
#include "../qgis/wellattributestore.h"
#include "mappingexplanationservice.h"
#include "mappingworkbench.h"
#include "mappingreadcache.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QTimer>
#include <QUuid>

void MappingWorkbench::setRetiredAnalysisHorizons(const QSet<QString> &horizons) {
  if (!m_readCache->setRetiredHorizons(horizons)) return;
  emit changed();
}

void MappingWorkbench::setAnalysisUnit(const paleo::strat::UnitSelection &unit) {
  if (m_as->unit() == unit)
    return;
  cancelClusterWellPreview();
  if (!m_ps->session().request.id.isEmpty() || !m_ps->readyId().isEmpty())
    cancelPrediction();
  if (!m_as->setUnitValue(unit))
    return; // 走组件入口：真实改变时推进 unitRevision
  clearEditEvidence();
}

void MappingWorkbench::setManualEvidenceRequired(bool required) {
  if (m_es->manual() == required)
    return;
  m_es->manual() = required;
  if (!required) {
    m_es->draft().clear();
    clearEditEvidence();
  }
}

void MappingWorkbench::clearEditEvidence(const QString &layerId) {
  if (!layerId.isEmpty()) m_es->draft().remove(layerId);
  m_es->edit().clear();
  emit editEvidenceChanged();
}

QVariantMap MappingWorkbench::editEvidence(const QString &horizon) const {
  return m_es->edit().value("horizon").toString() == horizon ? m_es->edit() : QVariantMap{};
}

QVariantMap MappingWorkbench::editEvidenceForLayer(const QString &layerId) const {
  const auto it = m_es->draft().constFind(layerId);
  return it == m_es->draft().cend() ? editEvidence(declaration(layerId).horizon) : it.value();
}

bool MappingWorkbench::needsEditEvidence(const QString &layerId) const {
  // 编图过程不必需预先填写解释说明；仅当调用方显式开启严格手动依据模式
  // (setManualEvidenceRequired(true)) 时才要求先设置本次依据。
  return m_es->manual() && editEvidenceForLayer(layerId).isEmpty();
}

bool MappingWorkbench::setEditEvidence(const QString &horizon, const QVariantMap &context, QString *error) {
  if (!readyForAnalysisResult(horizon, error))
    return false;
  auto reject = [error](const QString &message) {
    if (error)
      *error = message;
    return false;
  };
  const auto text = context.value("text").toString().trimmed();
  const auto reason = context.value("reason").toString().trimmed();
  if (text.isEmpty() || text.size() + reason.size() > 9000)
    return reject(tr("请填写解释说明，说明与修改目的合计不超过 9000 字"));
  QVariantList references;
  QSet<QString> seen;
  for (const auto &id : context.value("source_versions").toStringList()) {
    if (seen.contains(id))
      continue;
    seen.insert(id);
    const auto version = m_catalog->versionById(id);
    const auto sourceHorizon = version.extra.value("horizon").toString();
    if (version.id.isEmpty() || sourceHorizon != horizon)
      return reject(tr("参考证据必须为本层位已保存的图件版本，请重新选取"));
    // 统一走 DataCatalog 路径解析（外链版本原样用 version.path，受管版本走
    // resolveManagedPath 安全校验）；不要用 QDir::filePath 拼外链绝对路径。
    const QString resolved = DataCatalog::resolvedVersionPath(m_dir, version);
    if (resolved.isEmpty() || !QFileInfo::exists(resolved))
      return reject(tr("参考证据文件已不存在，请重新选取"));
    references << QVariantMap{
        {"source_version", id},
        {"source_asset", version.assetId},
        {"source_horizon", sourceHorizon},
        {"source_title", version.extra.value("title", m_catalog->assetById(version.assetId).displayName)},
        {"role", "REFERENCES"},
        {"type", "reference"},
        {"text", text}};
  }
  if (references.size() > 16)
    return reject(tr("本次解释最多引用 16 个参考版本"));
  const auto layerId = context.value("layer").toString();
  if (!layerId.isEmpty() && (!layerId.startsWith("draft.") || declaration(layerId).horizon != horizon))
    return reject(tr("请先选择当前层位的工作副本"));
  QVariantMap note{{"horizon", horizon},
                    {"text", text},
                    {"reason", reason},
                    {"references", references},
                    {"source_versions", context.value("source_versions")}};
  if (layerId.isEmpty()) m_es->edit() = note;
  else m_es->draft().insert(layerId, note);
  emit editEvidenceChanged();
  return true;
}

void MappingWorkbench::setLlmConfig(const LlmConfig &config) {
  if (m_xs->service())
    m_xs->service()->setLlmConfig(config);
}

bool MappingWorkbench::aiExplanationAvailable() const {
  return m_xs->service() && m_xs->service()->aiAvailable();
}

void MappingWorkbench::setAutoExplainEnabled(bool enabled) {
  if (!m_xs->service())
    return;
  if (!enabled)
    m_xs->pending().clear();
  m_xs->service()->setEnabled(enabled);
}

bool MappingWorkbench::autoExplainEnabled() const {
  return m_xs->service() && m_xs->service()->enabled();
}

bool MappingWorkbench::explanationBusy() const {
  return m_xs->service() && m_xs->service()->busy();
}

QString MappingWorkbench::explanationStatus() const {
  return m_xs->service() ? m_xs->service()->statusText() : QString();
}

QVariantMap MappingWorkbench::lastAutoExplanation(const QString &horizon) const {
  return m_xs->lastAuto().value(horizon);
}

QString MappingWorkbench::draftExplanationsPath(const QString &layerId) const {
  if (m_dir.isEmpty() || !layerId.startsWith(QLatin1String("draft.")))
    return {};
  const auto version = versionForLayer(layerId);
  QString workingPath = version.extra.value(QStringLiteral("working_path")).toString();
  if (workingPath.isEmpty())
    workingPath = QStringLiteral("artifacts/working/%1/features.gpkg").arg(layerId);
  const QString fullPath = QDir(m_dir).filePath(workingPath);
  const QString workingRoot = QDir::cleanPath(QDir(m_dir).absoluteFilePath(QStringLiteral("artifacts/working")));
  const QString parentDir = QDir::cleanPath(QFileInfo(fullPath).absolutePath());
  if (!parentDir.startsWith(workingRoot + QLatin1Char('/')))
    return {};
  return QDir(parentDir).filePath(QStringLiteral("auto-explanations.json"));
}

QHash<QString, QVariantMap> MappingWorkbench::loadDraftExplanations(const QString &layerId) const {
  if (m_xs->loaded().contains(layerId))
    return m_xs->generated().value(layerId);
  m_xs->loaded().insert(layerId);
  QHash<QString, QVariantMap> loaded = m_xs->generated().value(layerId);
  const QString sidecar = draftExplanationsPath(layerId);
  if (!sidecar.isEmpty()) {
    QFile file(sidecar);
    if (file.open(QIODevice::ReadOnly) && file.size() <= 16LL * 1024 * 1024) {
      const auto doc = QJsonDocument::fromJson(file.readAll());
      if (doc.isObject()) {
        const auto entries = doc.object().value(QStringLiteral("entries")).toVariant().toMap();
        for (auto it = entries.cbegin(); it != entries.cend(); ++it)
          if (!loaded.contains(it.key()) && it.value().typeId() == QMetaType::QVariantMap)
            loaded.insert(it.key(), it.value().toMap());
      }
    }
  }
  const auto stored = versionForLayer(layerId).extra.value(QStringLiteral("auto_explanations")).toMap();
  for (auto it = stored.cbegin(); it != stored.cend(); ++it)
    if (!loaded.contains(it.key()) && it.value().typeId() == QMetaType::QVariantMap)
      loaded.insert(it.key(), it.value().toMap());
  if (!loaded.isEmpty())
    m_xs->generated().insert(layerId, loaded);
  return loaded;
}

bool MappingWorkbench::saveDraftExplanations(const QString &layerId, QString *error) const {
  const QString sidecar = draftExplanationsPath(layerId);
  if (sidecar.isEmpty() || !m_catalog || m_catalog->refusesWrites())
    return true;
  const auto entries = m_xs->generated().value(layerId);
  QVariantMap serialized;
  for (auto it = entries.cbegin(); it != entries.cend(); ++it)
    serialized.insert(it.key(), it.value());
  // #1091：草稿目录已删除时不得 mkpath 复活孤儿目录。
  const QString parentDir = QFileInfo(sidecar).absolutePath();
  if (!QFileInfo::exists(parentDir)) {
    if (error)
      *error = tr("草稿目录已不存在，自动解释未写入：%1").arg(parentDir);
    return false;
  }
  QSaveFile out(sidecar);
  out.setDirectWriteFallback(false);
  const auto bytes = QJsonDocument(QJsonObject{
      {QStringLiteral("schema"), QStringLiteral("paleo.mapping.auto_explanations.v1")},
      {QStringLiteral("layer_id"), layerId},
      {QStringLiteral("entries"), QJsonObject::fromVariantMap(serialized)}}).toJson(QJsonDocument::Compact);
  if (out.open(QIODevice::WriteOnly) && out.write(bytes) == bytes.size() && out.commit())
    return true;
  if (error) {
    const QString detail = out.errorString();
    *error = detail.isEmpty() ? tr("自动解释草稿未能写入：%1").arg(sidecar)
                              : tr("自动解释草稿未能写入：%1（%2）").arg(sidecar, detail);
  }
  return false;
}

QVariantMap MappingWorkbench::generatedExplanationForFeature(const QString &layerId,
                                                             const QString &featureUid) const {
  if (layerId.isEmpty() || featureUid.isEmpty())
    return {};
  const auto entries = loadDraftExplanations(layerId);
  return entries.value(featureUid);
}

QVariantMap MappingWorkbench::explanationForTarget(const QString &id, const QString &featureUid) const {
  if (id.isEmpty()) return {};
  const auto key = featureUid.isEmpty() ? QStringLiteral("__map__") : featureUid;
  const auto record = loadDraftExplanations(id).value(key);
  if (record.isEmpty() || !explanationTargetMatches(MappingExplanationResult::fromVariantMap(record))) return {};
  auto result = record;
  const auto version = versionForLayer(id);
  const auto archived = version.extra.value("auto_explanations").toMap().value(key).toMap();
  if (archived.value("request_id") == result.value("request_id")) result.insert("saved_version", version.versionNumber);
  return result;
}

bool MappingWorkbench::adoptExplanation(const QString &id, const QString &featureUid, const QString &requestId) {
  if (!m_catalog || m_catalog->refusesWrites() || !id.startsWith("draft.") || requestId.isEmpty()) return false;
  const auto current = explanationForTarget(id, featureUid);
  if (current.value("request_id").toString() != requestId) return false;
  auto &record = m_xs->generated()[id][featureUid.isEmpty() ? QStringLiteral("__map__") : featureUid];
  const QVariantMap previous = record;
  record.remove("pending_adoption");
  record.insert("adopted", true);
  QString writeError;
  if (!saveDraftExplanations(id, &writeError)) {
    record = previous;
    emit errorOccurred(writeError.isEmpty() ? tr("自动解释草稿未能写入") : writeError);
    return false;
  }
  emit displayChanged(id);
  return true;
}

bool MappingWorkbench::hasPendingExplanationAdoption(const QString &id) const {
  if (!id.startsWith("draft.")) return false;
  const auto entries = loadDraftExplanations(id);
  const auto archived = versionForLayer(id).extra.value("auto_explanations").toMap();
  for (auto it = entries.cbegin(); it != entries.cend(); ++it)
    if (it->value("adopted").toBool() && it->value("request_id") != archived.value(it.key()).toMap().value("request_id") &&
        explanationTargetMatches(MappingExplanationResult::fromVariantMap(it.value()))) return true;
  return false;
}

void MappingWorkbench::refreshLastExplanation(const QString &layerId) {
  if (m_xs->lastAuto().isEmpty())
    return;
  const auto horizon = declaration(layerId).horizon;
  const auto record = m_xs->lastAuto().value(horizon);
  if (record.value(QStringLiteral("layer_id")).toString() == layerId &&
      !record.value(QStringLiteral("feature_uid")).toString().isEmpty() &&
      !explanationTargetMatches(MappingExplanationResult::fromVariantMap(record))) {
    m_xs->lastAuto().remove(horizon);
    emit explanationStatusChanged();
  }
}

void MappingWorkbench::scheduleAutoExplanation(const QString &layerId,
                                               const QString &featureUid,
                                               const QString &kind,
                                               int beforeCode) {
  if (!autoExplainEnabled() || layerId.isEmpty())
    return;
  const auto horizon = declaration(layerId).horizon;
  if (horizon.isEmpty() || !editEvidenceForLayer(layerId).isEmpty())
    return;
  for (auto &existing : m_xs->pending()) {
    if (existing.layerId == layerId && existing.featureUid == featureUid) {
      existing.kind = kind;
      if (beforeCode != 0)
        existing.beforeCode = beforeCode;
      break;
    }
  }
  const bool found = std::any_of(m_xs->pending().cbegin(), m_xs->pending().cend(),
                                 [&](const PendingExplainItem &item) {
                                   return item.layerId == layerId && item.featureUid == featureUid;
                                 });
  if (!found)
    m_xs->pending().append({layerId, featureUid, kind, beforeCode});
  if (!m_xs->flushFlag()) {
    m_xs->flushFlag() = true;
    QTimer::singleShot(0, this, &MappingWorkbench::flushPendingExplanations);
  }
}

void MappingWorkbench::flushPendingExplanations() {
  m_xs->flushFlag() = false;
  if (!m_xs->service() || !m_xs->service()->enabled()) {
    m_xs->pending().clear();
    return;
  }
  const auto items = std::move(m_xs->pending());
  m_xs->pending().clear();
  // #1092：同一批刷新按层位只读一次 Formations 全表，再交给各图斑快照。
  QHash<QString, QHash<QString, QVariantMap>> formationsByHorizon;
  QSet<QString> formationsLoaded;
  for (const auto &item : items) {
    const auto horizon = declaration(item.layerId).horizon;
    if (horizon.isEmpty() || !editEvidenceForLayer(item.layerId).isEmpty())
      continue;
    if (!formationsLoaded.contains(horizon)) {
      QHash<QString, QVariantMap> rows;
      if (m_layers) {
        for (const auto &value : WellAttributeStore::rows(
                 m_dir, m_layers, WellAttributeStore::Table::Formations, {}, horizon)) {
          const auto row = value.toMap();
          rows.insert(row.value(QStringLiteral("well_id")).toString(), row);
        }
      }
      formationsByHorizon.insert(horizon, rows);
      formationsLoaded.insert(horizon);
    }
    MappingExplanationRequest request;
    if (!captureExplanationSnapshot(horizon, item.layerId, item.featureUid, item.kind,
                                    item.beforeCode, {}, false, &request, nullptr,
                                    &formationsByHorizon[horizon]))
      continue;
    m_xs->service()->enqueue(std::move(request));
  }
}

bool MappingWorkbench::requestBackgroundExplanation(const QString &horizon,
                                                    const QString &layerId,
                                                    const QList<qint64> &featureIds,
                                                    const QStringList &referenceVersionIds,
                                                    bool applyToEditBasis,
                                                    QString *error) {
  if (!m_xs->service()) {
    if (error)
      *error = tr("后台解释服务尚未初始化");
    return false;
  }
  if (horizon.isEmpty()) {
    if (error)
      *error = tr("请先选择层位");
    return false;
  }
  QString featureUid;
  if (!layerId.isEmpty() && !featureIds.isEmpty()) {
    const auto summary = featureEvidenceSummary(layerId, {featureIds.first()});
    featureUid = summary.value(QStringLiteral("feature_uid")).toString();
  }
  MappingExplanationRequest request;
  if (!captureExplanationSnapshot(horizon, layerId, featureUid,
                                  QStringLiteral("manual_request"), 0,
                                  referenceVersionIds, applyToEditBasis, &request, error))
    return false;
  m_xs->service()->enqueue(std::move(request));
  return true;
}

void MappingWorkbench::cancelBackgroundExplanation() {
  m_xs->pending().clear();
  if (m_xs->service())
    m_xs->service()->cancelAll();
}

void MappingWorkbench::onBackgroundExplanationReady(const MappingExplanationResult &result) {
  if (result.generator == QLatin1String("queue_dropped")) {
    emit errorOccurred(result.fallbackReason.isEmpty()
                           ? tr("后台解释队列已满，较早的请求已被丢弃")
                           : result.fallbackReason);
    return;
  }
  if (result.cancelled || result.text.trimmed().isEmpty())
    return;
  if (m_dir != result.projectDir || !explanationTargetMatches(result))
    return;
  if (!result.layerId.isEmpty()) {
    if (declaration(result.layerId).layerId.isEmpty())
      return;
    const QString sidecar = draftExplanationsPath(result.layerId);
    if (sidecar.isEmpty() || !QFileInfo::exists(QFileInfo(sidecar).absolutePath()))
      return;
  }
  auto record = result.toVariantMap();
  record.insert(QStringLiteral("materialized"), false);
  if (!result.layerId.isEmpty() && result.versionId != versionForLayer(result.layerId).id)
    record.insert(QStringLiteral("pending_adoption"), true);
  const QString key = result.featureUid.isEmpty() ? QStringLiteral("__map__") : result.featureUid;
  if (!result.layerId.isEmpty()) {
    loadDraftExplanations(result.layerId);
    auto &entries = m_xs->generated()[result.layerId];
    const bool hadPrevious = entries.contains(key);
    const QVariantMap previous = entries.value(key);
    entries.insert(key, record);
    QString writeError;
    if (!saveDraftExplanations(result.layerId, &writeError)) {
      if (hadPrevious)
        entries.insert(key, previous);
      else
        entries.remove(key);
      emit errorOccurred(writeError.isEmpty() ? tr("自动解释草稿未能写入") : writeError);
      return;
    }
  }
  if (!result.horizon.isEmpty())
    m_xs->lastAuto().insert(result.horizon, record);
  emit autoExplanationReady(result.horizon, record);
  emit explanationStatusChanged();
  if (!result.layerId.isEmpty())
    emit displayChanged(result.layerId);
}

QString MappingWorkbench::createBlankMap(const QString &horizon, QString *error, const QVariantMap &boundary) {
  if (!readyForAnalysisResult(horizon, error))
    return {};
  QVariantList schema;
  if (!FaciesTaxonomy::normalize(facies(horizon), &schema, error))
    return {};
  const auto draft = "draft." + QUuid::createUuid().toString(QUuid::WithoutBraces);
  const auto relative = QStringLiteral("artifacts/working/%1/features.gpkg").arg(draft);
  const auto path = QDir(m_dir).filePath(relative);
  if (!QDir().mkpath(QFileInfo(path).absolutePath()) ||
      !MappingArtifactWriter::emptyFacies(path, schema, error, boundary.value("crs").toString())) {
    QDir(QFileInfo(path).absolutePath()).removeRecursively();
    return {};
  }
  const auto activeUnit = m_as->unit();
  const bool matchesActiveUnit = activeUnit.isValid() && horizon == paleo::strat::analysisLayerKey(activeUnit);
  const QString displayUnit = matchesActiveUnit ? paleo::strat::unitDisplayPath(activeUnit) : horizon;
  QVariantMap extra{{"draft_id", draft},
                          {"working_path", relative},
                          {"facies", schema},
                          {"requires_edit_evidence", false},
                          {"hierarchy_model", "shared-polygon-partition-v1"},
                          {"method", "manual-blank-map"},
                          {"display_mode", "micro_facies"}};
  if (matchesActiveUnit) {
    extra.insert(QStringLiteral("unit_display_name"), displayUnit);
    extra.insert(QStringLiteral("strat_level"), activeUnit.isSecondaryInterval() ? 2 : 1);
  }
  if (!boundary.isEmpty())
    extra.insert("initial_boundary", QVariantMap{{"layer", boundary.value("layer")}, {"name", boundary.value("name")},
        {"crs", boundary.value("crs")}, {"digest", QString::fromLatin1(boundary.value("digest").toByteArray())}});
  const auto product = record(path, horizon, "edited_facies", tr("%1 新建古地理图").arg(displayUnit), "vector",
                              {}, extra, error, "|layername=features", draft);
  if (product.isEmpty()) {
    QDir(QFileInfo(path).absolutePath()).removeRecursively();
    return {};
  }
  auto declaration = m_layers->declaration(product);
  declaration.layerId = draft;
  declaration.source = path + "|layername=features";
  declaration.title += tr(" · 工作副本");
  declaration.group = "05_PaleoMap";
  if (!m_layers->declare(declaration, error)) {
    const auto registered = versionForLayer(product);
    m_layers->removeDeclaration(product);
    if (m_catalog && !registered.assetId.isEmpty()) {
      QString dropError;
      m_catalog->removeAsset(registered.assetId, &dropError);
      const QString bytes = DataCatalog::resolvedVersionPath(m_dir, registered);
      if (!bytes.isEmpty()) {
        QFile::setPermissions(bytes, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        QFile::remove(bytes);
      }
    }
    QDir(QFileInfo(path).absolutePath()).removeRecursively();
    if (error && error->isEmpty())
      *error = tr("空白古地理图已撤回：图层声明失败");
    return {};
  }
  emit productReady(horizon, draft);
  return draft;
}
