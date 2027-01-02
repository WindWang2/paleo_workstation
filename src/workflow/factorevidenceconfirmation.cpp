// 层：功能
#include "factorevidenceconfirmation.h"

#include "analysisresultsync.h"
#include "../catalog/datacatalog_write.h"
#include "paleo_data/service.h"
#include "services/subintervalfactors.h"

#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QVariantMap>

namespace paleo::factor_evidence
{

namespace
{

// 与 syncAnalysisResults 生成的绑定 id 同口径：catalog.<versionId>。
QString expectedBindingId( const QString &versionId ) { return QStringLiteral( "catalog." ) + versionId; }

// 有效绑定态：current / candidate / review_required；stale 与 legacy_unresolved
// 是失效/历史态，不能当作证据已确认（WF-07-F07）。
bool validBindingStatus( const std::string &status )
{
  return status == "current" || status == "candidate" || status == "review_required";
}

bool bindingExists( const QString &projectDir, const paleo::strat::UnitSelection &unit,
                    const QString &versionId, QString *reason )
{
  paleo::data::DataService ds;
  QString openError;
  if( !paleo::strat::openProjectDataService( projectDir, ds, &openError ) )
  {
    if( reason )
      *reason = openError.isEmpty() ? QStringLiteral( "Data Service 不可用" ) : openError;
    return false;
  }
  std::vector<paleo::data::SubIntervalResultBinding> bindings;
  std::string detail;
  if( !ds.listSubIntervalResults( unit.schemeId.toStdString(),
                                  {},
                                  bindings, detail ) )
  {
    if( reason )
      *reason = QString::fromStdString( detail.empty() ? QStringLiteral( "绑定查询失败" ).toStdString() : detail );
    return false;
  }
  const QString id = expectedBindingId( versionId );
  QString staleStatus;
  for( const auto &b : bindings )
    if( b.id == id.toStdString() && b.assetRef == versionId.toStdString() &&
        b.schemeRevision.value == unit.revision.toStdString() &&
        b.interval.value == unit.intervalId.toStdString() && b.subInterval.empty() && b.aggregate )
    {
      if( validBindingStatus( b.status ) )
        return true;
      staleStatus = QString::fromStdString( b.status );
    }
  if( reason )
    *reason = staleStatus.isEmpty()
        ? QStringLiteral( "目标绑定 %1 尚未登记" ).arg( id )
        : QStringLiteral( "目标绑定 %1 已失效（status=%2）" ).arg( id, staleStatus );
  return false;
}

bool writePendingFlag( DataCatalog *catalog, const QString &versionId, const QVariantMap &pending )
{
  QString error;
  if( pending.isEmpty() )
    return catalog->updateVersionExtra( versionId, QStringLiteral( "evidence_pending" ), QVariant(), &error );
  return catalog->updateVersionExtra( versionId, QStringLiteral( "evidence_pending" ), pending, &error );
}

QString qcEvidenceId( const QString &versionId )
{
  return QStringLiteral( "catalog." ) + versionId + QStringLiteral( "/qc" );
}

bool &evidencePublishFailureFlag()
{
  static bool fail = false;
  return fail;
}

QString qcBindingFingerprint( const QString &versionId, const QString &qcSha )
{
  return versionId + QLatin1Char( '|' ) + qcSha;
}

// QC 绑定必须同时匹配当前版本、方案修订、层段、有效态与含当前 qc_sha256 的指纹；
// 旧/失效绑定（status=stale 或指纹过期）不算已确认（WF-07-F07）。
QString findQcBinding( const std::vector<paleo::data::SubIntervalResultBinding> &bindings,
                       const QString &versionId, const paleo::strat::UnitSelection &unit,
                       const QString &qcSha )
{
  const std::string fingerprint = qcBindingFingerprint( versionId, qcSha ).toStdString();
  const QString prefix = qcEvidenceId( versionId );
  for( const auto &b : bindings )
    if( QString::fromStdString( b.id ).startsWith( prefix ) &&
        b.assetRef == versionId.toStdString() &&
        b.schemeRevision.value == unit.revision.toStdString() &&
        b.interval.value == unit.intervalId.toStdString() && b.subInterval.empty() && b.aggregate &&
        validBindingStatus( b.status ) && b.inputFingerprint == fingerprint )
      return QString::fromStdString( b.id );
  return {};
}

// 插值旁路 QC 不是独立受管版本。有 qc_path 时用稳定 id 登记一条证据，
// 重试先查再插，避免第二条绑定。
bool ensureQcSidecarEvidence( const QString &projectDir, const QString &versionId,
                              const paleo::strat::UnitSelection &unit, const QVariantMap &extra,
                              QString *qcRefId, QString *reason )
{
  const QString qcPath = extra.value( QStringLiteral( "qc_path" ) ).toString();
  if( qcPath.isEmpty() )
    return true;
  paleo::data::DataService ds;
  QString openError;
  if( !paleo::strat::openProjectDataService( projectDir, ds, &openError ) )
  {
    if( reason )
      *reason = openError.isEmpty() ? QStringLiteral( "Data Service 不可用" ) : openError;
    return false;
  }
  std::vector<paleo::data::SubIntervalResultBinding> bindings;
  std::string detail;
  if( !ds.listSubIntervalResults( unit.schemeId.toStdString(), {}, bindings, detail ) )
  {
    if( reason )
      *reason = QString::fromStdString( detail.empty() ? std::string( "绑定查询失败" ) : detail );
    return false;
  }
  const QString qcSha = extra.value( QStringLiteral( "qc_sha256" ) ).toString();
  const QString existingId = findQcBinding( bindings, versionId, unit, qcSha );
  if( !existingId.isEmpty() )
  {
    if( qcRefId )
      *qcRefId = existingId;
    return true;
  }
  const QString baseId = qcEvidenceId( versionId );
  QString bindingId = baseId;
  for( const auto &b : bindings )
    if( b.id == baseId.toStdString() )
    {
      // 旧绑定已失效/指纹过期：先置 stale，再以内容摘要后缀登记新绑定（id 主键不可复用）。
      std::string invalidateError;
      if( !ds.invalidateSubIntervalResult( baseId.toStdString(), invalidateError ) )
      {
        // 置 stale 失败时不得继续登记第二条 current 绑定（旧绑定会永久滞留有效态）。
        if( reason )
          *reason = invalidateError.empty()
              ? QStringLiteral( "QC 证据旧绑定失效失败" )
              : QString::fromStdString( invalidateError );
        return false;
      }
      bindingId = baseId + QLatin1Char( '.' ) + QString::fromLatin1(
          QCryptographicHash::hash( ( qcSha + QLatin1Char( '|' ) + unit.revision ).toUtf8(),
                                    QCryptographicHash::Sha256 ).toHex().left( 12 ) );
      break;
    }
  paleo::data::SubIntervalResultBinding binding, stored;
  binding.id = bindingId.toStdString();
  binding.kind = "single_factor";
  binding.schemeId = unit.schemeId.toStdString();
  binding.schemeRevision.value = unit.revision.toStdString();
  binding.interval.value = unit.intervalId.toStdString();
  binding.aggregate = true;
  binding.assetRef = versionId.toStdString();
  binding.status = "current";
  binding.inputFingerprint = qcBindingFingerprint( versionId, qcSha ).toStdString();
  const QVariantMap payload{ { QStringLiteral( "role" ), QStringLiteral( "qc_sidecar" ) },
                             { QStringLiteral( "qc_path" ), qcPath },
                             { QStringLiteral( "qc_sha256" ), qcSha },
                             { QStringLiteral( "versionId" ), versionId },
                             { QStringLiteral( "evidenceRef" ), bindingId } };
  binding.detailJson = QJsonDocument( QJsonObject::fromVariantMap( payload ) ).toJson( QJsonDocument::Compact ).toStdString();
  std::string error;
  if( ds.bindSubIntervalResult( binding, stored, error ) )
  {
    if( qcRefId )
      *qcRefId = bindingId;
    return true;
  }
  bindings.clear();
  std::string again;
  if( ds.listSubIntervalResults( unit.schemeId.toStdString(), {}, bindings, again ) )
  {
    const QString found = findQcBinding( bindings, versionId, unit, qcSha );
    if( !found.isEmpty() )
    {
      if( qcRefId )
        *qcRefId = found;
      return true;
    }
  }
  if( reason )
    *reason = QString::fromStdString( error.empty() ? std::string( "QC 证据登记失败" ) : error );
  return false;
}

bool writeEvidenceReferences( DataCatalog *catalog, const QString &versionId, const QString &qcRefId,
                              QString *reason )
{
  QString error;
  if( !catalog->updateVersionExtra( versionId, QStringLiteral( "evidence_ref" ),
                                    expectedBindingId( versionId ), &error ) )
  {
    if( reason )
      *reason = error.isEmpty() ? QStringLiteral( "证据引用写入失败" ) : error;
    return false;
  }
  if( qcRefId.isEmpty() )
    return true;
  if( !catalog->updateVersionExtra( versionId, QStringLiteral( "qc_evidence_ref" ), qcRefId, &error ) )
  {
    if( reason )
      *reason = error.isEmpty() ? QStringLiteral( "QC 证据引用写入失败" ) : error;
    return false;
  }
  return true;
}

void rememberPending( Confirmation &out, DataCatalog *catalog, const QString &versionId,
                      const paleo::strat::UnitSelection &unit )
{
  if( out.pendingReason.isEmpty() )
    out.pendingReason = QStringLiteral( "权威证据未确认" );
  // 合并既有 evidence_pending（保留发布时写入的 kind/payloadRef 等键），
  // 重试失败不能把元数据整体清掉（WF-07-F10）。
  QVariantMap pending;
  if( catalog )
    pending = catalog->versionById( versionId ).extra.value( QStringLiteral( "evidence_pending" ) ).toMap();
  pending.insert( QStringLiteral( "step" ), QStringLiteral( "ds_binding" ) );
  pending.insert( QStringLiteral( "error" ), out.pendingReason );
  pending.insert( QStringLiteral( "bindingId" ), out.bindingId );
  pending.insert( QStringLiteral( "unitKey" ), paleo::strat::analysisLayerKey( unit ) );
  if( catalog )
    writePendingFlag( catalog, versionId, pending );
}

} // namespace

namespace
{
// 投影已跑完之后的单版本核验：确认判定只认绑定存在（不把同步函数返回空字符串
// 当作全部确认）；未确认则沿既有扩展记录接缝持久化 {step,error,bindingId,
// unitKey}。只读目录写不进标记——状态仍如实返回，绑定查询是权威事实。
Confirmation verifyAfterProjection( DataCatalog *catalog, const QString &projectDir,
                                    const QString &versionId, const paleo::strat::UnitSelection &unit,
                                    const QString &syncError )
{
  Confirmation out;
  out.versionId = versionId;
  out.bindingId = expectedBindingId( versionId );
  out.catalogCommitted = !versionId.isEmpty() && catalog && catalog->versionById( versionId ).id == versionId;
  if( !out.catalogCommitted || !unit.isValid() || unit.schemeId.isEmpty() )
  {
    out.pendingReason = !out.catalogCommitted ? QStringLiteral( "受管版本不存在：%1" ).arg( versionId )
                                              : QStringLiteral( "冻结单元身份无效，无法登记证据" );
    return out;
  }
  QString reason;
  const auto extra = catalog->versionById( versionId ).extra;
  if( syncError.isEmpty() && bindingExists( projectDir, unit, versionId, &reason ) )
  {
    QString sidecarError;
    const bool hasQc = !extra.value( QStringLiteral( "qc_path" ) ).toString().isEmpty();
    QString qcRefId = qcEvidenceId( versionId );
    if( !ensureQcSidecarEvidence( projectDir, versionId, unit, extra, &qcRefId, &sidecarError ) ||
        !writeEvidenceReferences( catalog, versionId, hasQc ? qcRefId : QString(), &sidecarError ) )
    {
      out.pendingReason = sidecarError;
      rememberPending( out, catalog, versionId, unit );
      return out;
    }
    out.evidenceConfirmed = true;
    if( catalog->versionById( versionId ).extra.contains( QStringLiteral( "evidence_pending" ) ) )
      writePendingFlag( catalog, versionId, {} );
    return out;
  }
  out.pendingReason = syncError.isEmpty() ? reason : syncError;
  rememberPending( out, catalog, versionId, unit );
  return out;
}
} // namespace

Confirmation confirmVersionEvidence( DataCatalog *catalog, const QString &projectDir,
                                     const QString &versionId, const paleo::strat::UnitSelection &unit )
{
  // 单次确认（发布尾部即时调用）：跑一次既有幂等投影后核验目标绑定。
  // 测试注入在投影前失败，避免把故障伪装成已有绑定。
  if( evidencePublishFailureFlag() )
    return verifyAfterProjection( catalog, projectDir, versionId, unit,
                                  QStringLiteral( "注入的 Data Service 故障" ) );
  return verifyAfterProjection( catalog, projectDir, versionId, unit,
                                syncAnalysisResults( catalog, projectDir ) );
}

bool mappingEvidenceReady( DataCatalog *catalog, const QString &projectDir, const QString &versionId,
                           const paleo::strat::UnitSelection &unit, const QString &kind,
                           const QString &payloadRef, QString *reason )
{
  if( !unit.isValid() )
    return true;
  if( versionId.isEmpty() )
  {
    if( reason )
      *reason = QStringLiteral( "受管版本不存在" );
    return false;
  }
  const auto result = publishMappingEvidence( catalog, projectDir, versionId, unit, kind, payloadRef );
  if( result.evidenceConfirmed )
    return true;
  if( reason )
    *reason = result.pendingReason.isEmpty() ? QStringLiteral( "权威证据未确认" ) : result.pendingReason;
  return false;
}

void setEvidencePublishFailureForTest( bool fail ) { evidencePublishFailureFlag() = fail; }

Confirmation publishMappingEvidence( DataCatalog *catalog, const QString &projectDir,
                                     const QString &versionId, const paleo::strat::UnitSelection &unit,
                                     const QString &kind, const QString &payloadRef )
{
  auto result = confirmVersionEvidence( catalog, projectDir, versionId, unit );
  if( !result.evidenceConfirmed && catalog && catalog->versionById( versionId ).id == versionId )
  {
    const auto existing = catalog->versionById( versionId ).extra.value( QStringLiteral( "evidence_pending" ) ).toMap();
    if( !existing.isEmpty() )
    {
      QVariantMap pending = existing;
      if( !kind.isEmpty() )
        pending.insert( QStringLiteral( "kind" ), kind );
      if( !payloadRef.isEmpty() )
        pending.insert( QStringLiteral( "payloadRef" ), payloadRef );
      QString error;
      catalog->updateVersionExtra( versionId, QStringLiteral( "evidence_pending" ), pending, &error );
    }
  }
  return result;
}

QStringList pendingEvidenceVersions( DataCatalog *catalog )
{
  QStringList out;
  if( !catalog )
    return out;
  for( const auto &v : catalog->versions() )
    if( v.extra.contains( QStringLiteral( "evidence_pending" ) ) )
      out.append( v.id );
  return out;
}

int retryPendingEvidence( DataCatalog *catalog, const QString &projectDir, QString *error )
{
  if( !catalog )
  {
    if( error )
      *error = QStringLiteral( "catalog 不可用" );
    return -1;
  }
  // 先解析工作清单（含无单元历史版本——如实保留、计数，不虚构身份补登记）。
  const QStringList pending = pendingEvidenceVersions( catalog );
  QVector<QPair<QString, paleo::strat::UnitSelection>> targets;
  int remaining = 0;
  for( const auto &versionId : pending )
  {
    const auto version = catalog->versionById( versionId );
    if( version.id.isEmpty() )
      continue;
    const auto unit = paleo::strat::fromMap( version.extra.value( QStringLiteral( "unitSelection" ) ).toMap() );
    if( !unit.isValid() )
    {
      ++remaining; // 无冻结单元的历史产物不能补登记；标记保留并如实计数。
      continue;
    }
    targets.append( { versionId, unit } );
  }
  if( targets.isEmpty() )
    return remaining;
  // 一次全量投影（幂等、按绑定 id 去重），再逐版本核验——N 个待确认版本
  // 只付一次同步代价，重复到达收敛到同一结果。
  const QString syncError = syncAnalysisResults( catalog, projectDir );
  QString firstError;
  for( const auto &target : targets )
  {
    const auto result = verifyAfterProjection( catalog, projectDir, target.first, target.second, syncError );
    if( !result.evidenceConfirmed )
    {
      ++remaining;
      if( firstError.isEmpty() )
        firstError = result.pendingReason;
    }
  }
  if( error && remaining > 0 )
    *error = firstError;
  return remaining;
}

} // namespace paleo::factor_evidence
