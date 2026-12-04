// 层：功能
#include "factorevidenceconfirmation.h"

#include "analysisresultsync.h"
#include "catalog/datacatalog.h"
#include "paleo_data/service.h"
#include "services/subintervalfactors.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QVariantMap>

namespace paleo::factor_evidence
{

namespace
{

// 与 syncAnalysisResults 生成的绑定 id 同口径：catalog.<versionId>。
QString expectedBindingId( const QString &versionId ) { return QStringLiteral( "catalog." ) + versionId; }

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
  for( const auto &b : bindings )
    if( b.id == id.toStdString() && b.assetRef == versionId.toStdString() &&
        b.schemeRevision.value == unit.revision.toStdString() &&
        b.interval.value == unit.intervalId.toStdString() && b.subInterval.empty() && b.aggregate )
      return true;
  if( reason )
    *reason = QStringLiteral( "目标绑定 %1 尚未登记" ).arg( id );
  return false;
}

bool writePendingFlag( DataCatalog *catalog, const QString &versionId, const QVariantMap &pending )
{
  QString error;
  if( pending.isEmpty() )
    return catalog->updateVersionExtra( versionId, QStringLiteral( "evidence_pending" ), QVariant(), &error );
  return catalog->updateVersionExtra( versionId, QStringLiteral( "evidence_pending" ), pending, &error );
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
  if( syncError.isEmpty() && bindingExists( projectDir, unit, versionId, &reason ) )
  {
    out.evidenceConfirmed = true;
    if( catalog->versionById( versionId ).extra.contains( QStringLiteral( "evidence_pending" ) ) )
      writePendingFlag( catalog, versionId, {} );
    return out;
  }
  out.pendingReason = syncError.isEmpty() ? reason : syncError;
  QVariantMap pending;
  pending.insert( QStringLiteral( "step" ), QStringLiteral( "ds_binding" ) );
  pending.insert( QStringLiteral( "error" ), out.pendingReason );
  pending.insert( QStringLiteral( "bindingId" ), out.bindingId );
  pending.insert( QStringLiteral( "unitKey" ),
                  paleo::strat::analysisLayerKey( unit ) );
  writePendingFlag( catalog, versionId, pending );
  return out;
}
} // namespace

Confirmation confirmVersionEvidence( DataCatalog *catalog, const QString &projectDir,
                                     const QString &versionId, const paleo::strat::UnitSelection &unit )
{
  // 单次确认（发布尾部即时调用）：跑一次既有幂等投影后核验目标绑定。
  return verifyAfterProjection( catalog, projectDir, versionId, unit,
                                syncAnalysisResults( catalog, projectDir ) );
}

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
