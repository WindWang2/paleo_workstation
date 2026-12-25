// 层：功能
#include "mapversioncontroller.h"
#include "workflowerrors_internal.h"
#include "mapversionvalidation_internal.h"
#include "mappingsamples.h"
#include "../domain/interpretationevidence.h"
#include "../qgis/mappingfeatureidentity.h"
#include "../qgis/mappingartifactwriter.h"
#include "../metadata/managedpath.h"
#include "../domain/shaequals.h"
#include "../domain/predictionevidence.h"

#include "../domain/timedeptool.h"
#include "../io/wellfileparsers.h"
#include "../catalog/datacatalog_api.h"
#include "../catalog/catalogversionunit.h"
#include "../metadata/layermanifest.h"
#include "../metadata/paleoprojectstore.h"
#include "../qgis/qgislayerservice.h"
#include "../qgis/qgiseditingservice.h"
#include "../services/projectdata.h"

#include <QDebug>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonArray>
#include <QUuid>
#include <QJsonDocument>
#include <QSet>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QDir>
#include <QScopeGuard>

#include <gdal.h>

#include <cmath>
#include <limits>

namespace
{
using paleo::workflow_detail::setError;

// #972：证据层的分析层段身份随证据一并冻结。界线名约束图和无层段旧版本
// 继续按显式 legacy 兼容口径保存；但只要证据给出了单元身份，地图版本就必须
// 能归属唯一有效单元。混用多个有效单元、已退役血缘或损坏/断裂血缘在提交
// 编辑前拒绝——否则 unit_selection 只能沉默或歧义，后续影响分析无法追责。
struct FrozenUnits
{
  paleo::strat::UnitSelection unit;
  QString error;

  static QString label( const paleo::strat::UnitSelection &unit )
  {
    return !unit.intervalId.isEmpty() ? unit.intervalId : paleo::strat::layerToken( unit );
  }

  bool add( const DataCatalog *catalog, const CatalogVersion &version, const QString &layerId )
  {
    paleo::strat::UnitSelection resolved;
    const auto lineage = analysisResultUnitLineage( catalog, version, &resolved );
    switch ( lineage )
    {
    case AnalysisUnitLineage::Consistent:
    case AnalysisUnitLineage::UnscopedLegacy:
      break;
    case AnalysisUnitLineage::RetiredLineage:
      error = MapVersionController::tr( "证据图层 %1 的分析层段血缘已退役，不能用于保存新版本" ).arg( layerId );
      return false;
    case AnalysisUnitLineage::MalformedUnit:
      error = MapVersionController::tr( "证据图层 %1 的分析层段声明损坏，已拒绝保存" ).arg( layerId );
      return false;
    case AnalysisUnitLineage::BrokenLineage:
      error = MapVersionController::tr( "证据图层 %1 的父版本血缘缺失，已拒绝保存" ).arg( layerId );
      return false;
    case AnalysisUnitLineage::ConflictingUnits:
      error = MapVersionController::tr( "证据图层 %1 的血缘跨多个分析层段，已拒绝保存" ).arg( layerId );
      return false;
    }
    // 无层段的证据层（旧版本）不构成冲突：只有两边都有层段且不同才算。
    if ( unit.isValid() && resolved.isValid() && !( unit == resolved ) )
    {
      error = MapVersionController::tr( "证据图层 %1 属于分析层段 %2，与本地图已归属的 %3 不一致，已拒绝保存" )
                  .arg( layerId, label( resolved ), label( unit ) );
      return false;
    }
    if ( !unit.isValid() )
      unit = resolved;
    return true;
  }

  void freeze( QVariantMap *provenance ) const
  {
    if ( unit.isValid() )
      provenance->insert( "unit_selection", paleo::strat::toMap( unit ) );
  }
};
} // namespace

MapVersionController::MapVersionController( MapVersionStore *store, QgisLayerService *layers,
                                            QObject *parent )
  : QObject( parent )
  , m_store( store )
  , m_layers( layers )
{
}

void MapVersionController::setCatalog(DataCatalog *catalog) { cancelSnapshot(); ++m_snapshotEpoch; m_catalog = catalog; }

bool MapVersionController::captureVersion(const QString &horizon, const QVariantMap &provenance,
    QVector<LayerDeclaration> *declarations, QVariantMap *frozen, QString *error, bool featurePrevalidated) {

  // 单槽收尾上下文：另一层位尚有未完成的引用保留/工作副本提交时不得静默
  // 覆盖（会丢挂起收尾并导致重复建版）——先要求完成/放弃该层位收尾。
  if (m_saveCapture && m_saveCapture->version > 0 &&
      m_saveCapture->horizon != horizon && !m_saveCapture->pendingStage.isEmpty()) {
    const QString pendingHorizon = m_saveCapture->horizon;
    setError(error, tr("层位 %1 尚有未完成的版本收尾（引用保留/工作副本提交），"
                       "请先在 %1 重试保存或放弃后再保存 %2")
                        .arg(pendingHorizon, horizon));
    return false;
  }

  QVariantMap frozenProvenance = provenance;
  // unit_selection/unit_conflicts 是控制器从证据层冻结出的事实，不是调用方
  // 可声明的元数据。先清除入参副本，避免无层段 legacy 图件继承调用方带来
  // 的过期/伪造归属；有唯一有效单元时再由 FrozenUnits 权威写回。
  frozenProvenance.remove( QStringLiteral( "unit_selection" ) );
  frozenProvenance.remove( QStringLiteral( "unit_conflicts" ) );

  // 本函数只提交编辑并释放自己结束的 edit 锁。其他任务的锁按所有者保留。
  QVector<QPair<QString, QPointer<QObject>>> horizonVectorLayers;
  QVector<LayerDeclaration> declared;
  bool declaredOk = false;
  QStringList droppedLayers; // #480：实例化失败的幽灵层保持容忍语义（孤立 edit
                             // 标记仍经 horizonVectorLayers 释放），但不再静默——
                             // 记入 frozen provenance 披露缺层，并留痕日志。
  if ( m_layers )
  {
    declaredOk = m_layers->tryDeclared( &declared, error );
    if ( declaredOk )
    {
      for ( const LayerDeclaration &d : declared )
      {
        if ( d.horizon == horizon && d.type.compare( QStringLiteral( "vector" ), Qt::CaseInsensitive ) == 0 )
        {
          const auto inspected = paleo::qgis::inspectVectorLayer( m_layers, d.layerId, true );
          const auto info = inspected.valueOr( paleo::qgis::VectorLayerSummary{} );
          if ( !info.layer )
          {
            droppedLayers << d.layerId;
            qWarning( "MapVersionController: declared layer '%s' failed to instantiate,"
                      " the version snapshot will not contain it: %s",
                      qPrintable( d.layerId ), qPrintable( inspected.message() ) );
          }
          horizonVectorLayers.append( { d.layerId, info.layer } );
        }
      }
    }
  }

  auto releaseCommittedEditLocks = [&]() {
    if (!m_projectStore) return;
    for (const auto &item : horizonVectorLayers) {
      const auto info = paleo::qgis::inspectVectorLayerObj(item.second.data());
      if (info.layer && info.editable) continue;
      m_projectStore->releaseLayerBusy(item.first, QStringLiteral("edit"));
      if (info.layer) m_projectStore->releaseLayerBusy(info.nativeId, QStringLiteral("edit"));
    }
  };
  if (m_projectStore) {
    for (const auto &entry : m_projectStore->busyLayers()) {
      for (const auto &item : horizonVectorLayers) {
        const auto info = paleo::qgis::inspectVectorLayerObj(item.second.data());
        const bool same = entry.layerId == item.first || (info.layer && entry.layerId == info.nativeId);
        if (!same) continue;
        // "edit" is the live session, or an orphan with no editable layer.
        // A foreign computation still blocks. Orphans are released only after
        // this attempt, and only when the layer is still not editable.
        if (entry.taskId == QLatin1String("edit")) continue;
        setError(error, entry.reason);
        return false;
      }
    }
  }

  if ( m_layers && !declaredOk )
    return false; // 清单读失败时不得在未提交编辑的情况下出版本

  // Validate persisted business JSON before committing the native edit buffer.
  MapVersionEvidenceScan scan;
  if (!featurePrevalidated) for (const auto &item : horizonVectorLayers) {
    if (!item.second) continue;
    bool hasEv = false, requireIdentity = false;
    qint64 count = 0;
    QVector<paleo::qgis::EvidenceFeatureRow> rows;
    paleo::qgis::readLayerEvidenceFeatures(item.second.data(),
        item.first.startsWith(QStringLiteral("draft.")),
        &hasEv, &count, &requireIdentity, &rows);
    if (!hasEv) { scan.featureCount += count; continue; }
    scan.layerUids.clear();
    for (const auto &row : rows)
      if (!scan.append(row, horizon, m_catalog, error, requireIdentity)) return {};
  }
  if (!featurePrevalidated) frozenProvenance.insert("feature_summary", scan.summary());

  // #438：成果目录 Blocking / 损坏证据校验必须在 commitChanges / undo 清空之前。
  // 失败时编辑缓冲与撤销栈保持原样，map_versions 也不写新行。
  QVariantList versionSnapshots;
  FrozenUnits units; // #972：证据层的分析层段身份
  if (m_catalog) {
    QHash<QString, CatalogVersion> byLayer;
    for (const auto &version : m_catalog->versions()) {
      const QString layer = version.extra.value("layer_id").toString();
      const QString draft = version.extra.value("draft_id").toString();
      if (!layer.isEmpty()) byLayer.insert(layer, version);
      if (!draft.isEmpty()) byLayer.insert(draft, version);
    }
    for (const auto &decl : declared) {
      if (decl.horizon != horizon) continue;
      CatalogVersion version = byLayer.value(decl.layerId);
      const auto id = paleo::qgis::layerCustomVersionId(m_layers, decl.layerId);
      if (!id.isEmpty()) version = m_catalog->versionById(id);
      if (version.id.isEmpty()) continue;
      const QVariant evidence = version.extra.value("evidence");
      if (evidence.isValid() && evidence.typeId() != QMetaType::QVariantMap) {
        setError(error, tr("成果版本的证据字段损坏：%1").arg(version.id));
        return {};
      }
      const auto map = evidence.toMap();
      const auto findings = paleo::evidence::validate(map) + map.value("quality_issues").toList();
      for (const auto &entry : findings)
        if (entry.toMap().value("severity").toString() == "Blocking") {
          setError(error, tr("成果证据存在阻断性来源错误：%1").arg(version.id));
          return {};
        }
      versionSnapshots << QVariantMap{{"layer_id", decl.layerId}, {"version_id", version.id},
                                     {"asset_id", version.assetId}, {"sha256", version.sha256},
                                     {"evidence", map}, {"stale", version.extra.value("stale")}};
      if ( !units.add( m_catalog, version, decl.layerId ) )
      {
        setError( error, units.error );
        return {};
      }
    }
  }
  frozenProvenance.insert("evidence_snapshot", versionSnapshots);
  frozenProvenance.insert("catalog_bound", !versionSnapshots.isEmpty());
  units.freeze( &frozenProvenance ); // #972
  if (!featurePrevalidated)
    frozenProvenance.insert("cited_sources", scan.citedSources(m_catalog));
  if (!droppedLayers.isEmpty())
    frozenProvenance.insert("dropped_layers", droppedLayers); // #480：缺层披露
  if (m_catalog) {
    for (const auto &entry : frozenProvenance.value(QStringLiteral("cited_sources")).toList()) {
      const auto id = entry.toMap().value(QStringLiteral("version_id")).toString();
      if (id.isEmpty()) continue;
      if (m_catalog->versionById(id).id.isEmpty()) {
        setError(error, tr("图斑证据引用的来源版本缺失：%1").arg(id));
        return {};
      }
    }
  }

  if (frozenProvenance.value(QStringLiteral("save_attempt_id")).toString().isEmpty())
    frozenProvenance.insert(QStringLiteral("save_attempt_id"),
                            QUuid::createUuid().toString(QUuid::WithoutBraces));
  auto capture = std::make_shared<MapVersionSaveCapture>();
  capture->horizon = horizon;
  capture->projectDirectory = m_store ? m_store->projectDirectory() : QString();
  capture->epoch = m_snapshotEpoch;
  capture->attemptId = frozenProvenance.value(QStringLiteral("save_attempt_id")).toString();
  for (const auto &item : horizonVectorLayers) {
    MapVersionSaveCapture::Layer captured;
    captured.id = item.first;
    captured.layer = item.second;
    if (item.second) {
      const auto info = paleo::qgis::inspectVectorLayerObj(item.second.data());
      captured.hadEditBuffer = info.editable;
      captured.undoCount = info.undoCount;
    }
    capture->layers << captured;
    if (captured.hadEditBuffer) capture->pendingLayers << captured.id;
  }
  m_saveCapture = capture;
  *declarations = declared; *frozen = frozenProvenance;
  return true;
}
void MapVersionController::noteOutcome(SaveOutcome::Kind kind, int version, const QString &horizon,
                                       const QString &message, const QString &stage) {
  m_lastOutcome = {};
  m_lastOutcome.kind = kind;
  m_lastOutcome.version = version;
  m_lastOutcome.horizon = horizon;
  m_lastOutcome.message = message;
  m_lastOutcome.stage = stage;
  if (m_saveCapture) {
    m_lastOutcome.committedLayers = m_saveCapture->committedLayers;
    m_lastOutcome.pendingLayers = m_saveCapture->pendingLayers;
  }
}
bool MapVersionController::resumePendingWorkCommit(const QString &horizon, MapVersion *out, QString *error) {
  if (!m_saveCapture || m_saveCapture->version <= 0 || m_saveCapture->horizon != horizon) return false;
  if (!m_store || m_saveCapture->epoch != m_snapshotEpoch ||
      m_saveCapture->projectDirectory != m_store->projectDirectory()) {
    m_saveCapture.reset();
    return false;
  }
  // #1006：引用保留先于工作副本提交，避免引用未完成时撤销栈已被清空。
  const bool workOnly = m_saveCapture->pendingStage == QLatin1String("work_commit");
  if (!workOnly) {
    QString retainError;
    if (m_saveFault == SaveFault::RetainCitations)
      retainError = tr("引用保留未完成");
    if (m_saveFault == SaveFault::RetainCitations ||
        !retainMapCitations(m_catalog, horizon, m_saveCapture->version, m_saveCapture->provenance, &retainError)) {
      if (out) *out = m_store->latest(horizon);
      const auto message = tr("版本已保存（v%1），引用保留未完成：%2")
                               .arg(m_saveCapture->version).arg(retainError);
      setError(error, message);
      m_saveCapture->pendingStage = QStringLiteral("retain");
      noteOutcome(SaveOutcome::Kind::SavedFollowUpPending, m_saveCapture->version, horizon, message,
                  QStringLiteral("retain"));
      return true;
    }
    m_saveCapture->pendingStage = QStringLiteral("work_commit");
  }
  for (const auto &layer : m_saveCapture->layers) {
    if (!layer.hadEditBuffer) continue;
    const auto info = paleo::qgis::inspectVectorLayerObj(layer.layer.data());
    if (!info.layer) { m_saveCapture.reset(); return false; }
    if (!info.editable) continue;
    if (info.undoCount != layer.undoCount) { m_saveCapture.reset(); return false; }
  }
  QString commitError;
  const bool committed = commitCapturedEdits(&commitError);
  if (!committed) {
    if (out) *out = m_store->latest(horizon);
    const auto message = tr("版本已保存（v%1），后续工作副本提交未完成：%2")
                             .arg(m_saveCapture->version).arg(commitError);
    setError(error, message);
    m_saveCapture->pendingStage = QStringLiteral("work_commit");
    noteOutcome(SaveOutcome::Kind::SavedFollowUpPending, m_saveCapture->version, horizon, message,
                QStringLiteral("work_commit"));
    return true;
  }
  const auto saved = m_store->latest(horizon);
  if (out) *out = saved;
  QVector<LayerDeclaration> declaredLayers;
  if (m_layers) m_layers->tryDeclared(&declaredLayers, nullptr);
  rememberImmutableAssets(saved, declaredLayers);
  if (error) error->clear();
  noteOutcome(SaveOutcome::Kind::Saved, out ? out->version : m_saveCapture->version, horizon, {},
              QStringLiteral("complete"));
  m_saveCapture.reset();
  return true;
}
bool MapVersionController::commitCapturedEdits(QString *error) {
  if (!m_saveCapture) return false;
  if (m_saveFault == SaveFault::WorkCommit) {
    setError(error, tr("工作副本提交未完成"));
    return false;
  }
  bool commitFailed = false;
  QStringList committedWithEdits;
  QVector<QPointer<QObject>> proofs;
  for (const auto &item : m_saveCapture->layers)
    if (item.layer && item.id.startsWith(QStringLiteral("draft.")))
      proofs << paleo::qgis::createEvidenceCommitProof(item.layer, m_saveCapture->horizon, m_catalog);
  const auto expireProofs = qScopeGuard([&] {
    for (auto &proof : proofs) if (proof) { paleo::qgis::releaseEvidenceCommitProofGuard(proof); delete proof.data(); }
  });
  m_saveCapture->committedLayers.clear();
  m_saveCapture->pendingLayers.clear();
  for (const auto &item : m_saveCapture->layers) {
    const auto info = paleo::qgis::inspectVectorLayerObj(item.layer.data());
    if (!info.layer) continue;
    if (!info.editable) {
      if (item.hadEditBuffer) m_saveCapture->committedLayers << item.id;
      continue;
    }
    bool layerCommitted = true;
    if (m_editSvc) {
      if (const auto r = paleo::qgis::commitVectorLayerViaEditService(m_editSvc, info.layer); !r) {
        setError(error, r.message());
        layerCommitted = false;
      }
    } else if (m_projectStore) {
      const auto res = m_projectStore->enqueueWrite([vl = info.layer]() -> PaleoProjectStore::WriteResult {
        QString nativeId;
        if (!paleo::qgis::commitVectorLayerChanges(vl, &nativeId, nullptr))
          return {false, QObject::tr("commitChanges failed for layer '%1'").arg(nativeId)};
        return {true, QString()};
      });
      if (!res.ok) {
        if (error && error->isEmpty())
          *error = tr("图层 %1 提交编辑失败：%2").arg(item.id, res.error);
        layerCommitted = false;
      }
    } else {
      QStringList commitErrors;
      if (!paleo::qgis::commitVectorLayerChanges(info.layer, nullptr, &commitErrors)) {
        if (error && error->isEmpty())
          *error = tr("图层 %1 提交编辑失败：%2").arg(item.id, commitErrors.join(QLatin1Char(';')));
        layerCommitted = false;
      }
    }
    if (layerCommitted) {
      paleo::qgis::clearVectorLayerUndoStack(info.layer);
      m_saveCapture->committedLayers << item.id;
      if (item.hadEditBuffer) committedWithEdits << item.id;
    } else {
      commitFailed = true;
      m_saveCapture->pendingLayers << item.id;
    }
  }
  auto releaseCommittedEditLocks = [&]() {
    if (!m_projectStore) return;
    for (const auto &item : m_saveCapture->layers) {
      const auto info = paleo::qgis::inspectVectorLayerObj(item.layer.data());
      if (info.layer && info.editable) continue;
      m_projectStore->releaseLayerBusy(item.id, QStringLiteral("edit"));
      if (info.layer) m_projectStore->releaseLayerBusy(info.nativeId, QStringLiteral("edit"));
    }
  };
  if (commitFailed) {
    if (error)
      *error = tr("版本已保存，部分工作层已提交、其余编辑仍可撤销：已提交 %1；未提交 %2。%3")
                   .arg(committedWithEdits.join(QChar(0x3001)),
                        m_saveCapture->pendingLayers.join(QChar(0x3001)), *error);
    releaseCommittedEditLocks();
    return false;
  }
  releaseCommittedEditLocks();
  return true;
}
void MapVersionController::releaseSnapshotTokens(const QString &horizon) {
  if (!m_projectStore || !m_layers) return;
  for (const auto &decl : m_layers->declared()) {
    if (decl.horizon != horizon || decl.type != "vector") continue;
    const auto info = paleo::qgis::inspectVectorLayer(m_layers, decl.layerId).valueOr({});
    if (info.layer && info.editable) continue;
    m_projectStore->releaseLayerBusy(decl.layerId, QStringLiteral("edit"));
    if (info.layer) m_projectStore->releaseLayerBusy(info.nativeId, QStringLiteral("edit"));
  }
}

void MapVersionController::setSaveFaultForTest(SaveFault fault) {
  m_saveFault = fault;
  if (!m_store) return;
  if (fault == SaveFault::Verify || fault == SaveFault::Sql) {
    const auto stage = fault == SaveFault::Verify ? QStringLiteral("verify") : QStringLiteral("sql");
    m_store->setSaveFaultProbe([stage](const QString &name) { return name != stage; });
  } else {
    m_store->setSaveFaultProbe({});
  }
}
bool MapVersionController::tryReuseImmutable(const QString &layerId, LayerDeclaration *declaration) {
  if (!m_layers || !m_store || !declaration) return false;
  const auto info = paleo::qgis::inspectVectorLayer(m_layers, layerId).valueOr({});
  if (!info.layer || info.editable) return false;
  const QString source = QFileInfo(info.source.section(QLatin1Char('|'), 0, 0)).canonicalFilePath();
  const auto reuse = m_reuseBySource.constFind(source);
  if (reuse == m_reuseBySource.cend() || reuse->projectDirectory != m_store->projectDirectory()) return false;
  QString hashError;
  const QString sourceHash = paleo::managedpath::sha256FileHex(source, &hashError);
  ++m_lastMetrics.sourceHashes;
  if (!paleo::domain::shaEquals(sourceHash, reuse->sourceSha256)) return false;
  const QString snapshot = QFileInfo(reuse->snapshotPath).canonicalFilePath();
  if (snapshot.isEmpty() || snapshot == source) return false;
  const QString snapshotHash = paleo::managedpath::sha256FileHex(snapshot, &hashError);
  ++m_lastMetrics.destinationHashes;
  if (!paleo::domain::shaEquals(snapshotHash, reuse->snapshotSha256)) return false;
  declaration->source = snapshot + QStringLiteral("|layername=features");
  ++m_lastMetrics.reusedImmutableAssets;
  return true;
}
void MapVersionController::rememberImmutableAssets(const MapVersion &version,
                                                  const QVector<LayerDeclaration> &declared) {
  if (!m_store || !m_layers || version.version <= 0) return;
  const auto provenance = QJsonDocument::fromJson(version.provenance.toUtf8()).object();
  QHash<QString, QJsonObject> saved;
  for (const auto &entry : provenance.value(QStringLiteral("saved_layers")).toArray()) {
    const auto object = entry.toObject();
    saved.insert(object.value(QStringLiteral("layer_id")).toString(), object);
  }
  for (const auto &decl : declared) {
    if (decl.horizon != version.horizon || !saved.contains(decl.layerId)) continue;
    const auto info = paleo::qgis::inspectVectorLayer(m_layers, decl.layerId).valueOr({});
    if (!info.layer || info.editable) continue;
    const QString source = QFileInfo(info.source.section(QLatin1Char('|'), 0, 0)).canonicalFilePath();
    const auto snapshot = saved.value(decl.layerId);
    const QString snapshotPath = QFileInfo(m_store->projectDirectory(), snapshot.value(QStringLiteral("path")).toString())
                                     .absoluteFilePath();
    if (source.isEmpty() || QFileInfo(snapshotPath).canonicalFilePath() == source) continue;
    QString hashError;
    ImmutableAssetReuse reuse;
    reuse.projectDirectory = m_store->projectDirectory();
    reuse.sourceSha256 = paleo::managedpath::sha256FileHex(source, &hashError);
    reuse.snapshotPath = snapshotPath;
    reuse.snapshotSha256 = snapshot.value(QStringLiteral("sha256")).toString();
    if (reuse.sourceSha256.size() == 64 && reuse.snapshotSha256.size() == 64)
      m_reuseBySource.insert(source, reuse);
  }
}
MapVersion MapVersionController::saveVersion( const QString &horizon, const QVariantMap &provenance,
                                              QString *error )
{
  m_lastMetrics = {};
  MapVersion resumed;
  if (resumePendingWorkCommit(horizon, &resumed, error)) return resumed;
  QVector<LayerDeclaration> declared; QVariantMap frozenProvenance;
  if (!captureVersion(horizon, provenance, &declared, &frozenProvenance, error)) {
    noteOutcome(SaveOutcome::Kind::Rejected, 0, horizon, error ? *error : QString(), QStringLiteral("validate"));
    return {};
  }
  if (m_saveFault == SaveFault::Export) {
    setError(error, tr("地图矢量导出失败"));
    noteOutcome(SaveOutcome::Kind::Rejected, 0, horizon, error ? *error : QString(), QStringLiteral("export"));
    return {};
  }
  const QString json = QString::fromUtf8(QJsonDocument::fromVariant(frozenProvenance).toJson(QJsonDocument::Compact));
  const auto clearAllTokens = [&] { releaseSnapshotTokens(horizon); };
  QTemporaryDir vectorStaging;
  if (!vectorStaging.isValid()) {
    setError(error, tr("无法创建地图版本矢量暂存目录")); clearAllTokens();
    noteOutcome(SaveOutcome::Kind::Rejected, 0, horizon, error ? *error : QString(), QStringLiteral("export"));
    return {};
  }
  QElapsedTimer exportTimer; exportTimer.start();
  QVector<LayerDeclaration> snapshotDeclarations = declared;
  for (auto &decl : snapshotDeclarations) {
    if (decl.horizon != horizon || decl.type.compare("vector", Qt::CaseInsensitive) != 0) continue;
    if (!m_layers) continue;
    if (tryReuseImmutable(decl.layerId, &decl)) continue;
    const QString path = vectorStaging.filePath(QString::number(&decl - snapshotDeclarations.data()) + ".gpkg");
    if (!paleo::qgis::inspectVectorLayer(m_layers, decl.layerId).valueOr({}).layer) continue;
    if (const auto r = paleo::qgis::snapshotVectorLayerById(m_layers, decl.layerId, path); !r) {
      setError(error, r.message());
      clearAllTokens();
      noteOutcome(SaveOutcome::Kind::Rejected, 0, horizon, error ? *error : QString(), QStringLiteral("export"));
      return {};
    }
    decl.source = path + "|layername=features";
    ++m_lastMetrics.providerExports;
    ++m_lastMetrics.identityNormalizations;
  }
  m_lastMetrics.providerExportMs = exportTimer.elapsed();
  MapSnapshotAccounting accounting;
  QElapsedTimer sqlTimer; sqlTimer.start();
  MapVersion v;
  if ( m_projectStore )
  {
    QString storeErr;
    const auto res = m_projectStore->enqueueWrite( [&]() -> PaleoProjectStore::WriteResult {
      if ( !m_store )
        return { false, QObject::tr( "MapVersionStore is null" ) };
      v = m_store->saveVersion( horizon, json, &storeErr, snapshotDeclarations, &accounting );
      if ( v.version <= 0 )
        return { false, storeErr.isEmpty() ? QObject::tr( "saveVersion failed" ) : storeErr };
      return { true, QString() };
    } );
    if ( !res.ok )
    {
      if ( error && error->isEmpty() )
        *error = res.error;
      clearAllTokens();
      noteOutcome(SaveOutcome::Kind::Rejected, 0, horizon, error ? *error : QString(), QStringLiteral("durable"));
      return MapVersion();
    }
  }
  else if ( m_store )
  {
    v = m_store->saveVersion( horizon, json, error, snapshotDeclarations, &accounting );
  }
  m_lastMetrics.sqlRegisterMs = sqlTimer.elapsed();
  m_lastMetrics.sourceHashes += accounting.sourceHashes;
  m_lastMetrics.destinationHashes += accounting.destinationHashes;
  m_lastMetrics.bytesCopied += accounting.bytesCopied;
  m_lastMetrics.files += accounting.files;
  if (v.version <= 0) {
    clearAllTokens();
    noteOutcome(SaveOutcome::Kind::Rejected, 0, horizon, error ? *error : QString(), QStringLiteral("durable"));
    return {};
  }
  if (m_saveCapture) {
    m_saveCapture->version = v.version;
    m_saveCapture->pendingStage = QStringLiteral("retain");
    m_saveCapture->provenance = frozenProvenance;
  }
  QString retainError;
  if (m_saveFault == SaveFault::RetainCitations)
    retainError = tr("引用保留未完成");
  if (m_saveFault == SaveFault::RetainCitations ||
      !retainMapCitations(m_catalog, horizon, v.version, frozenProvenance, &retainError)) {
    qWarning("MapVersionController: retainMapCitations failed after saveVersion(%s v%d): %s",
             qPrintable(horizon), v.version, qPrintable(retainError));
    const auto message = tr("版本已保存（v%1），引用保留未完成：%2").arg(v.version).arg(retainError);
    noteOutcome(SaveOutcome::Kind::SavedFollowUpPending, v.version, horizon, message, QStringLiteral("retain"));
    setError(error, message);
    emit versionSaved(horizon, v.version);
    return v;
  }
  QString commitError;
  if (!commitCapturedEdits(&commitError)) {
    const auto message = tr("版本已保存（v%1），后续工作副本提交未完成：%2").arg(v.version).arg(commitError);
    setError(error, message);
    if (m_saveCapture) m_saveCapture->pendingStage = QStringLiteral("work_commit");
    noteOutcome(SaveOutcome::Kind::SavedFollowUpPending, v.version, horizon, message, QStringLiteral("work_commit"));
    emit versionSaved(horizon, v.version);
    return v;
  }
  clearAllTokens();
  rememberImmutableAssets(v, declared);
  if (error) error->clear();
  noteOutcome(SaveOutcome::Kind::Saved, v.version, horizon, {}, QStringLiteral("complete"));
  if (m_saveCapture && m_saveCapture->pendingLayers.isEmpty()) m_saveCapture.reset();
  emit versionSaved( horizon, v.version );
  return v;
}

QString MapVersionController::publish( const QString &horizon, const QString &residualSummary,
                                       QString *error )
{
  if ( !m_store )
  {
    if ( error )
      *error = tr( "未绑定版本存储" );
    return QString();
  }
  // #394：只读双保险——store 层同位拒绝，这里先行拦截省一次清单读。
  if ( m_store->isReadOnly() )
  {
    if ( error )
      *error = tr( "工程目录被另一个实例锁定——本实例只读，发布被拒绝" );
    return QString();
  }
  // Revalidate the saved evidence manifest; current warnings never rewrite its facts.
  const auto saved = m_store->latest(horizon);
  const auto provenance = QJsonDocument::fromJson(saved.provenance.toUtf8()).object();
  if (provenance.value("catalog_bound").toBool() && (!m_catalog || !m_catalog->isOpen())) {
    setError(error, tr("保存版本引用的资料目录不可用，请重新打开工程后发布")); return {};
  }
  if (provenance.contains("cited_sources") && !provenance.value("cited_sources").isArray()) {
    setError(error, tr("保存版本的人工来源清单格式损坏，发布被拒绝")); return {};
  }
  for (const auto &entry : provenance.value("cited_sources").toArray()) {
    const auto id = entry.toObject().value("version_id").toString();
    if (id.isEmpty()) continue;
    if (m_catalog && m_catalog->versionById(id).id.isEmpty()) {
      setError(error, tr("保存证据的来源版本已缺失：%1").arg(id)); return {};
    }
  }
  for (const auto &entry : provenance.value("evidence_snapshot").toArray()) {
    const auto row = entry.toObject();
    const auto evidence = row.value("evidence").toObject().toVariantMap();
    for (const auto &finding : paleo::evidence::validate(evidence))
      if (finding.toMap().value("severity").toString() == "Blocking") {
        setError(error, finding.toMap().value("message").toString()); return {};
      }
    if (m_catalog) {
      if (m_catalog->versionById(row.value("version_id").toString()).id.isEmpty()) {
        setError(error, tr("保存成果的目录版本已缺失：%1").arg(row.value("version_id").toString())); return {};
      }
      for (const auto &input : evidence.value("inputs").toList()) {
        const auto id = input.toMap().value("version_id").toString();
        if (id.isEmpty() || m_catalog->versionById(id).id.isEmpty()) {
          setError(error, tr("保存证据的来源版本已缺失：%1").arg(id)); return {};
        }
      }
    }
  }
  QVector<LayerDeclaration> declared;
  if ( m_layers && !m_layers->tryDeclared( &declared, error ) )
    return QString(); // 清单读失败时不得发布空快照
  const QString dir = m_store->publish( horizon, declared, residualSummary, error );
  if ( !dir.isEmpty() )
    emit published( horizon, m_store->latest( horizon ).version, dir );
  return dir;
}

QString MapVersionController::residualSummaryJson( const ProjectDataFacade *projectData,
                                                   const QString &horizon )
{
  QJsonObject summary;
  summary.insert( QStringLiteral( "horizon" ), horizon );
  QJsonArray rows;
  QJsonArray missing;
  int total = 0, covered = 0;

  if ( projectData )
  {
    // 结构面栅格：走到采样步的井才需要它；无栅格的井记入 missing（缺的是
    // 残差本身，不是原因——发布门按「每口井都有残差或原因」卡住）。
    const HorizonRasterInfo raster = projectData->horizonRasterDecl( horizon );
    GDALAllRegister();
    GDALDatasetH ds = raster.valid
                          ? GDALOpen( raster.path.toUtf8().constData(), GA_ReadOnly )
                          : nullptr;
    const MappingSamples::ResidualInputs inputs(*projectData,horizon);

    for ( const ProjectWell &well : projectData->wells() )
    {
      ++total;
      QJsonObject row;
      row.insert( QStringLiteral( "well_id" ), well.id );
      row.insert( QStringLiteral( "name" ), well.name );
      row.insert( QStringLiteral( "kind" ), QStringLiteral( "reason" ) );

      QString topsError;
      const QVector<WellTop> tops=inputs.tops(well.id,topsError);
      const WellTop *pick = nullptr;
      for ( const WellTop &top : tops )
        if ( top.horizon == horizon )
          pick = &top;

      QString tdError;bool mdOnly=false;
      const QVector<TdSample> td=pick?inputs.timeDepth(well.id,mdOnly,tdError):QVector<TdSample>{};
      if(!topsError.isEmpty()) {
        row.insert(QStringLiteral("reason"),topsError);
        missing.append(well.name);rows.append(row);continue;
      }
      if ( !pick || ( qIsNaN( pick->tvd ) && qIsNaN( pick->md ) ) )
      {
        row.insert( QStringLiteral( "reason" ),
                    tr( "无 %1 分层" ).arg( horizon ) );
      }
      else if ( td.isEmpty() )
      {
        row.insert(QStringLiteral("reason"),tdError.isEmpty()?tr("无时深表"):tdError);
      }
      else
      {
        const TimeDepthTool::TdResult tdResult=MappingSamples::timeForTop(td,*pick,mdOnly);
        if ( !tdResult.ok() )
        {
          row.insert( QStringLiteral( "reason" ),
                      TimeDepthTool::reasonText( tdResult.status ) );
        }
        else if ( !ds )
        {
          // 层位还没有时间栅格 — 残差无从评起，这口井不算覆盖。
          missing.append( well.name );
          row.insert( QStringLiteral( "reason" ),
                      tr( "层位 %1 还没有时间栅格" ).arg( horizon ) );
          rows.append( row );
          continue;
        }
        else
        {
          // T25：与验证表同一点——分层 X/Y 优先，井口兜底（不是永远井口）。
          double sx = well.surfaceX, sy = well.surfaceY;
          MappingSamples::pickSamplePoint( well, pick, &sx, &sy );
          double rasterMs = qQNaN();
          const MappingSamples::SampleOutcome cell = MappingSamples::sampleRasterAt( ds, sx, sy, &rasterMs );
          switch ( cell )
          {
            case MappingSamples::SampleOutcome::Outside:
              row.insert( QStringLiteral( "reason" ), tr( "井位不在测网内" ) );
              break;
            case MappingSamples::SampleOutcome::Nodata:
              row.insert( QStringLiteral( "reason" ), tr( "井位落在空道" ) );
              break;
            case MappingSamples::SampleOutcome::Ok:
              row.insert( QStringLiteral( "kind" ), QStringLiteral( "residual" ) );
              row.insert( QStringLiteral( "residual_ms" ), tdResult.timeMs - rasterMs );
              break;
          }
        }
      }
      ++covered;
      rows.append( row );
    }
    if ( ds )
      GDALClose( ds );
  }

  summary.insert( QStringLiteral( "wells_total" ), total );
  summary.insert( QStringLiteral( "covered" ), covered );
  summary.insert( QStringLiteral( "missing" ), missing );
  summary.insert( QStringLiteral( "rows" ), rows );
  return QString::fromUtf8( QJsonDocument( summary ).toJson( QJsonDocument::Compact ) );
}

// B 包 staleness-lite：发布门 advisory 的数据口径——遍历资产的全部版本，
// 只数 stage==DERIVED 且 extra["stale"] 为真的（RAW/INTERMEDIATE 不计；
// OUTPUT 是发布产物本身，不在「下游待重算」语义里）。只读，绝不改 catalog。
int MapVersionController::staleDerivedCount( const DataCatalog *catalog )
{
  if ( !catalog || !catalog->isOpen() )
    return 0;
  int stale = 0;
  for ( const CatalogAsset &a : catalog->assets() )
    for ( const CatalogVersion &v : catalog->versionsForAsset( a.id ) )
      if ( v.stage == QLatin1String( "DERIVED" ) &&
           v.extra.value( QStringLiteral( "stale" ) ).toBool() )
        ++stale;
  return stale;
}

QString MapVersionController::stalePublishAdvisory( const DataCatalog *catalog )
{
  const int stale = staleDerivedCount( catalog );
  if ( stale <= 0 )
    return QString();
  // advisory 文案（规格定稿）：如实计数 + 明确不阻断——可见但不拦发布。
  return QObject::tr( "存在过时下游产物（%1 个）——不阻断本次发布，请确认后继续" )
      .arg( stale );
}
