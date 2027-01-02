// 层：功能
// constraintworkflow_edit.cpp — 约束线参数更新 / 语义切换 / 删除 / 闭合撤销、批量导入、
// CRS 迁移、约束加载与约束 IDW 发布（PR-2.1 自 constraintworkflow.cpp 拆出，函数体逐字一致）。
#include "constraintworkflow_internal.h"

#include "../qgis/layervocabulary.h"
#include "../services/jobrunner.h"
#include "capabilitygateway.h"
#include "workflows.h"
#include "closureeditstack.h" // #742 会话外绘制撤销
#include <QPointer>
#include <memory>
#include "constraintjobs.h" // #558：job 族完整定义（原内嵌 workflows.h）
#include "constraintanalysisidentity.h" // P3：单因素/插值稳定单元身份
#include "factorevidenceconfirmation.h" // P3：证据确认收口
#include "workflows_internal.h"
#include "../algorithms/geostat/kriging.h"     // KrigingParams / KrigingResult（方向18）
#include "../algorithms/geostat/sgs.h"         // SgsParams / SgsResult（方向18）
#include "../algorithms/geostat/variogram.h"   // 变差函数模型（方向18）
#include "../algorithms/paleoalgorithms.h"    // #1012 约束 IDW 像元预算
#include "../algorithms/rasterout.h"          // PaleoRasterOut / createFloatRaster
#include "../catalog/datacatalog.h"
#include "../algorithms/singlefactor/cartographicworkfile.h"
#include "../domain/arearules.h"
#include "../domain/singlefactorrequest.h"  // 制图工作场不进融合/分相
#include "../metadata/constraintstore.h"
#include "../metadata/paleoprojectstore.h"
#include "../qgis/constraintlayerops.h"
#include "../qgis/factorcontour.h"
#include "../qgis/factorjobops.h"
#include "../qgis/factorstylewriter.h"
#include "../qgis/qgiseditingservice.h"    // 拓扑提交门（geometryCommitError）
#include "../qgis/qgislayerservice.h"
#include "../qgis/qgisprocessingservice.h"
#include "../services/jobrunner.h"
#include "../domain/singlefactordef.h"
#include "boundarysemantics.h"             // 相界地质语义类型词表
#include "derivedassets.h"
#include "algorithmpublish.h"
#include "mappingworkflow.h"
#include "io/areamodel.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QUuid>
#include <QVariantList>
#include <gdal.h>
#include <ogr_spatialref.h>
#include <cpl_conv.h>
#include <algorithm>
#include <cmath>
#include <cstring>

using namespace paleo::constraint_detail;

static bool toLegacyBool(const paleo::VoidResult &r, QString *out) { if (!r && out) *out = r.message(); return static_cast<bool>(r); }

bool ConstraintWorkflow::updateConstraintLine(const QString &id, const QVariantMap &lineParams, QString *error)
{
  return updateConstraintLines({id}, lineParams, error);
}

bool ConstraintWorkflow::updateConstraintLines(const QStringList &ids, const QVariantMap &patch, QString *error)
{
  if (ids.isEmpty() || ids.contains(QString()))
  {
    paleo::workflow_detail::setError(error, tr("缺少约束 id"));
    return false;
  }
  ConstraintStore *cs = constraintStore();
  auto rows = cs ? cs->load() : m_inMemoryConstraints;
  QString horizon;
  QSet<QString> pending(ids.cbegin(), ids.cend());
  QHash<QString, QVariantMap> updates;
  for (QVariantMap &row : rows)
  {
    const QString id = row.value(QStringLiteral("id")).toString();
    if (!pending.contains(id))
      continue;
    const QString h = row.value(QStringLiteral("horizon")).toString();
    if (!horizon.isEmpty() && horizon != h)
    {
      paleo::workflow_detail::setError(error, tr("批量编辑仅允许同一层位的约束"));
      return false;
    }
    horizon = h;
    paleo::qgis::ConstraintGeomKind geomKind = paleo::qgis::ConstraintGeomKind::Unknown;
    paleo::qgis::inspectConstraintWkt(row.value(QStringLiteral("wkt")).toString(), &geomKind, nullptr);
    if (geomKind != paleo::qgis::ConstraintGeomKind::Line)
    {
      paleo::workflow_detail::setError(error, tr("约束语义改型仅适用于线要素"));
      return false;
    }
    const QByteArray json = row.value(QStringLiteral("params_json")).toString().toUtf8();
    QJsonParseError parseError;
    const auto doc = QJsonDocument::fromJson(json, &parseError);
    if (!json.isEmpty() && (parseError.error != QJsonParseError::NoError || !doc.isObject()))
    {
      paleo::workflow_detail::setError(error, tr("约束参数 JSON 无效：%1").arg(id));
      return false;
    }
    QVariantMap params = doc.object().toVariantMap();
    for (auto it = patch.cbegin(); it != patch.cend(); ++it)
      if (it.key() != QLatin1String("geometryAzimuth"))
        params.insert(it.key(), it.value());
    if (patch.contains(QStringLiteral("geometryAzimuth")))
    {
      const double angle = patch.value(QStringLiteral("geometryAzimuth")).toDouble();
      bool closed = false;
      QString rotatedWkt;
      if (!paleo::qgis::rotateLineWktAzimuth(
              row.value(QStringLiteral("wkt")).toString(), angle, &closed, &rotatedWkt))
      {
        paleo::workflow_detail::setError(
            error, closed ? tr("闭合约束线没有唯一方向角")
                          : tr("方向角仅适用于非空约束折线，范围为 0–360 度"));
        return false;
      }
      row.insert(QStringLiteral("wkt"), rotatedWkt);
    }
    const QString text = lineParamsJson(row.value(QStringLiteral("type")).toString(), params, error);
    if (text.isEmpty())
      return false;
    row.insert(QStringLiteral("type"), storageTypeForSemantic(semanticForStoredType(row.value(QStringLiteral("type")).toString(), params)));
    row.insert(QStringLiteral("params_json"), text);
    row.insert(QStringLiteral("schema_version"), 1);
    updates.insert(id, row);
    pending.remove(id);
  }
  if (!pending.isEmpty())
  {
    paleo::workflow_detail::setError(error, tr("找不到约束 %1").arg(*pending.cbegin()));
    return false;
  }
  // P4：可开会话时（UI 启动器或已绑定编辑服务）语义改型也走会话，进撤销栈；
  // 未绑定任何会话来源的裸用路径（测试壳/批处理）维持事务化直写。
  if (canStartConstraintSession() && !ensureConstraintSession(horizon, error))
    return false;
  const QString layerId = QStringLiteral("constraints.%1").arg(horizon);
  bool loaded = false, editable = false, hasSession = false;
  paleo::qgis::constraintLayerEditState(m_layers.data(), layerId, &loaded, &editable, &hasSession);
  if (editable)
  {
    if (!cs || !hasSession)
    {
      paleo::workflow_detail::setError(error, tr("约束编辑尚未接入 store 同步会话"));
      return false;
    }
    if (!toLegacyBool(paleo::qgis::updateConstraintFeaturesInSession(
            m_layers.data(), layerId, updates, patch.contains(QStringLiteral("geometryAzimuth"))), error))
      return false;
    // A rejected store transaction reverts the native command synchronously.
    const auto persisted = cs->load(horizon);
    QSet<QString> verified;
    for (const QVariantMap &row : persisted)
    {
      const QString id = row.value(QStringLiteral("id")).toString();
      if (!updates.contains(id))
        continue;
      const auto expected = updates.value(id);
      if (row.value(QStringLiteral("params_json")) != expected.value(QStringLiteral("params_json")) ||
          row.value(QStringLiteral("type")) != expected.value(QStringLiteral("type")) ||
          !paleo::qgis::wktsEqual(row.value(QStringLiteral("wkt")).toString(),
                                  expected.value(QStringLiteral("wkt")).toString()))
      {
        paleo::workflow_detail::setError(error, tr("约束参数未写入 store"));
        return false;
      }
      verified.insert(id);
    }
    if (verified.size() != updates.size())
    {
      paleo::workflow_detail::setError(error, tr("约束参数未写入 store"));
      return false;
    }
  }
  else if (cs)
  {
    QVector<QVariantMap> horizonRows;
    for (const QVariantMap &row : rows)
      if (row.value(QStringLiteral("horizon")).toString() == horizon)
        horizonRows.append(row);
    if (!cs->replaceHorizon(horizon, horizonRows, error))
      return false;
    if (loaded)
      paleo::qgis::reloadAndRepaintVectorLayer(m_layers.data(), layerId);
  }
  else
    m_inMemoryConstraints = rows;
  for (auto it = updates.cbegin(); it != updates.cend(); ++it)
    notifyConstraintLineUpdated(it.key());
  return true;
}

bool ConstraintWorkflow::switchConstraintSemantic(const QString &id, const QString &semantic, QString *error)
{
  return updateConstraintLines({id}, {{QStringLiteral("semantic"), semantic}}, error);
}

bool ConstraintWorkflow::removeConstraint( const QString &constraintId, QString *error )
{
  return removeConstraintInternal( constraintId, error, ModifyOrigin::User );
}

bool ConstraintWorkflow::removeConstraintInternal( const QString &constraintId, QString *error,
                                                   ModifyOrigin origin )
{
  if ( constraintId.trimmed().isEmpty() )
  {
    paleo::workflow_detail::setError( error, tr( "缺少约束 id" ) );
    return false;
  }
  ConstraintStore *cs = constraintStore();
  if ( !cs )
  {
    const auto removed = std::remove_if(
        m_inMemoryConstraints.begin(), m_inMemoryConstraints.end(),
        [&constraintId]( const QVariantMap &rec ) {
          return rec.value( QStringLiteral( "id" ) ).toString() == constraintId;
        } );
    if ( removed == m_inMemoryConstraints.end() )
    {
      paleo::workflow_detail::setError( error, tr( "找不到约束 %1" ).arg( constraintId ) );
      return false;
    }
    m_inMemoryConstraints.erase( removed, m_inMemoryConstraints.end() );
    emit constraintRemoved( constraintId );
    return true;
  }
  // 一次定位：行、层位、fid 全部来自同一份读取（旧实现 4 次全量 load）。
  QVariantMap target;
  for ( const QVariantMap &row : cs->load() )
  {
    if ( row.value( QStringLiteral( "id" ) ).toString() == constraintId )
    {
      target = row;
      break;
    }
  }
  if ( target.isEmpty() )
  {
    paleo::workflow_detail::setError( error, tr( "找不到约束 %1" ).arg( constraintId ) );
    return false;
  }
  const QString rowHorizon = target.value( QStringLiteral( "horizon" ) ).toString();
  // P4：同 updateConstraintLines——可开会话时删除也走会话（可撤销）。
  // W2：仅用户入口允许开会话；闭包重放绝不开启另一种编辑会话。
  if ( origin == ModifyOrigin::User )
  {
    if ( canStartConstraintSession() && !ensureConstraintSession( rowHorizon, error ) )
      return false;
  }
  const QString layerId = QStringLiteral( "constraints.%1" ).arg( rowHorizon );
  bool editable = false, hasSession = false;
  paleo::qgis::constraintLayerEditState( m_layers.data(), layerId, nullptr, &editable, &hasSession );
  if ( editable )
  {
    if ( !cs || !hasSession )
    {
      paleo::workflow_detail::setError( error, tr( "约束编辑尚未接入 store 同步会话" ) );
      return false;
    }
    if ( origin == ModifyOrigin::ClosureReplay )
    {
      paleo::workflow_detail::setError(
          error, tr( "该层位正在原生编辑会话中，请先保存或取消后再重放撤销/重做" ) );
      return false;
    }
    if ( !toLegacyBool(paleo::qgis::deleteConstraintFeatureInSession(
             m_layers.data(), layerId, target.value( QStringLiteral( "fid" ) ).toLongLong()), error ) )
      return false;
    // 会话命令结束同步写 store：按层位读回一份，既做删除验证也是视图
    // 同步的输入（不再全库重读）。
    const QVector<QVariantMap> remaining = cs->load( rowHorizon );
    for ( const auto &row : remaining )
      if ( row.value( QStringLiteral( "id" ) ).toString() == constraintId )
      {
        paleo::workflow_detail::setError( error, tr( "删除约束未写入 store" ) );
        return false;
      }
    noteSelfWrite( cs );
    syncConstraintGeometryViews( m_layers.data(), cs, rowHorizon,
                                 m_geometryTypes->lookup( cs, rowHorizon, &remaining ) );
    const auto pruned = std::remove_if(
        m_inMemoryConstraints.begin(), m_inMemoryConstraints.end(),
        [&constraintId]( const QVariantMap &rec ) {
          return rec.value( QStringLiteral( "id" ) ).toString() == constraintId;
        } );
    m_inMemoryConstraints.erase( pruned, m_inMemoryConstraints.end() );
    emit constraintRemoved( constraintId );
    return true;
  }
  // 直写删除（无会话；闭包重放也走这里——重放不开会话）。
  if ( !cs->remove( constraintId, error ) )
    return false;
  noteSelfWrite( cs );
  {
    // 视图同步：一次按层位读回，兼作几何类型缓存的输入。
    const QVector<QVariantMap> rows = cs->load( rowHorizon );
    syncConstraintGeometryViews( m_layers.data(), cs, rowHorizon,
                                 m_geometryTypes->lookup( cs, rowHorizon, &rows ) );
  }
  const auto removed = std::remove_if(
      m_inMemoryConstraints.begin(), m_inMemoryConstraints.end(),
      [&constraintId]( const QVariantMap &rec ) {
        return rec.value( QStringLiteral( "id" ) ).toString() == constraintId;
      } );
  m_inMemoryConstraints.erase( removed, m_inMemoryConstraints.end() );
  emit constraintRemoved( constraintId );
  return true;
}

bool ConstraintWorkflow::closureGuard( const QString &storeKey, QString *error ) const
{
  // W1：闭包携带归属存储身份。空 key = 绘制时无存储的内存工作流；此后若
  // 绑定了工程存储，该条目不再适用（重放只会对着新库找不到目标）——如实
  // 拒绝并保留条目，而非静默失败。换库/换工程后 key 不符同样拒绝。
  if ( storeKey.isEmpty() )
  {
    if ( constraintStore() )
    {
      paleo::workflow_detail::setError(
          error, tr( "该撤销条目绘制于无存储会话，当前已绑定工程存储，条目保留原位" ) );
      return false;
    }
    return true;
  }
  ConstraintStore *cs = constraintStore();
  if ( !cs || constraintStoreKey( cs ) != storeKey )
  {
    paleo::workflow_detail::setError(
        error, tr( "约束绘制所属工程已切换，撤销/重做条目保留原位" ) );
    return false;
  }
  return true;
}

bool ConstraintWorkflow::closureUndoDraw( const QString &constraintId, const QString &storeKey )
{
  QString error;
  return closureGuard( storeKey, &error ) &&
         removeConstraintInternal( constraintId, &error, ModifyOrigin::ClosureReplay );
}

bool ConstraintWorkflow::closureRedoDraw( QString *current, const QString &horizon, const QString &wkt,
                                          const QString &type, int faciesCode,
                                          const QVariantMap &lineParams, const QString &storeKey )
{
  // W2：重放以原参数重画并更新闭包内共享的业务 id（合法的 id 再分配），
  // 绝不进入会话路径或以行号/几何相等猜回对象。
  if ( !current )
    return false;
  QString error;
  if ( !closureGuard( storeKey, &error ) )
    return false;
  QString again;
  if ( !addConstraintInternal( horizon, wkt, type, faciesCode, nullptr, &again, lineParams,
                               ModifyOrigin::ClosureReplay ) )
    return false;
  *current = again;
  return true;
}

int ConstraintWorkflow::nextConstraintSeq( ConstraintStore *store )
{
  // W4：编号索引。首次（或换库）一次全库扫描建索引；此后仅当 revision 与
  // 记录不符（他人写入/会话持久化/另一实例）才重扫并入已知最大值；自身
  // 写入经 noteSelfWrite 记录 revision，不把缓存顶掉。
  const QString key = constraintStoreKey( store );
  const quint64 revision = ConstraintStore::revision( store->gpkgPath() );
  const auto scan = [store] {
    int maxSeq = 0;
    for ( const QVariantMap &row : store->load() )
    {
      const QString id = row.value( QStringLiteral( "id" ) ).toString();
      if ( !id.startsWith( QLatin1String( "c-" ) ) )
        continue;
      bool ok = false;
      const int num = id.mid( 2 ).toInt( &ok );
      if ( ok && num > maxSeq )
        maxSeq = num;
    }
    return maxSeq;
  };
  if ( !m_seqIndex.seeded || m_seqIndex.storeKey != key )
  {
    m_seqIndex = SequenceIndex{ key, revision, scan(), true };
  }
  else if ( m_seqIndex.revision != revision )
  {
    m_seqIndex.maxSeq = std::max( m_seqIndex.maxSeq, scan() );
    m_seqIndex.revision = revision;
  }
  m_inMemorySeq = std::max( m_inMemorySeq, m_seqIndex.maxSeq );
  return ++m_seqIndex.maxSeq;
}

void ConstraintWorkflow::noteSelfWrite( ConstraintStore *store )
{
  // 自身写入（append/remove/会话持久化）后把当前 revision 记为已知，
  // 同实例的下一笔操作不必因自己的写而重扫编号索引。
  if ( m_seqIndex.seeded && m_seqIndex.storeKey == constraintStoreKey( store ) )
    m_seqIndex.revision = ConstraintStore::revision( store->gpkgPath() );
}

void ConstraintWorkflow::seedConstraintGeometry( ConstraintStore *store, const QString &horizon,
                                                 const QString &wkt )
{
  // W4：新增行的几何类型直接并入同库缓存条目并把 revision 记为已知——
  // 单条绘制后不再全量重读重解析整层位。换库或首条（无缓存条目）不动
  // 缓存，由 lookup 按需定型（正确性优先）。
  const QString key = constraintStoreKey( store );
  auto it = m_geometryTypes->byHorizon.find( horizon );
  if ( it == m_geometryTypes->byHorizon.end() || it->storeKey != key )
    return;
  paleo::qgis::ConstraintGeomKind geomKind = paleo::qgis::ConstraintGeomKind::Unknown;
  bool isNullOrEmpty = true;
  paleo::qgis::inspectConstraintWkt( wkt, &geomKind, &isNullOrEmpty );
  it->all.insert( geomKind );
  if ( !isNullOrEmpty )
    it->present.insert( geomKind );
  it->revision = ConstraintStore::revision( store->gpkgPath() );
}

bool ConstraintWorkflow::importConstraintBatch( const QString &horizon,
                                                const QVector<paleo::ImportedConstraintRecord> &records,
                                                QString *error, QStringList *createdOut )
{
  if ( createdOut )
    createdOut->clear();
  if ( horizon.isEmpty() || records.isEmpty() )
  {
    paleo::workflow_detail::setError( error, tr( "批量导入缺少层位或记录" ) );
    return false;
  }
  QgisLayerService *layers = m_layers.data();
  if ( !layers )
  {
    paleo::workflow_detail::setError( error, tr( "constraint workflow is not bound to a layer service" ) );
    return false;
  }
  ConstraintStore *cs = constraintStore();
  if ( !cs ) {
    // 无存储兜底（测试壳/内存工作流）：失败回滚已写入内存的约束（WF-06-F03）。
    QStringList localCreated;
    for ( const auto &record : records ) {
      QString cid;
      if ( !addConstraint( horizon, record.wkt, record.type, -1, error, &cid, record.params ) ) {
        for ( const QString &id : localCreated ) removeConstraint( id, nullptr );
        return false;
      }
      localCreated << cid;
    }
    if ( createdOut ) *createdOut << localCreated; return true;
  }
  // 预验证（W4）：所有可判定的拒绝条件在写库前批量发现——层位 subset、
  // 活会话互斥（会话快照提交会把批外写入整层覆盖）、几何提交门、参数 JSON。
  QString subsetError;
  const QString subset = paleo::workflow_detail::constraintHorizonSubsetSuffix( horizon, &subsetError );
  if ( subset.isEmpty() )
  {
    paleo::workflow_detail::setError( error, subsetError );
    return false;
  }
  bool editing = false;
  paleo::qgis::constraintLayerEditState(
      layers, QStringLiteral( "constraints.%1" ).arg( horizon ), nullptr, &editing, nullptr );
  if ( editing )
  {
    paleo::workflow_detail::setError( error, tr( "该层位正在约束编辑会话中，请先保存或取消再导入" ) );
    return false;
  }
  QVector<ConstraintStore::BatchAppend> batch;
  batch.reserve( records.size() );
  for ( const auto &record : records )
  {
    if ( record.wkt.trimmed().isEmpty() )
    {
      paleo::workflow_detail::setError( error, tr( "constraint geometry WKT is empty" ) );
      return false;
    }
    if ( const QString geomErr = paleo::qgis::validateConstraintGeometry(
             record.wkt, tr( "constraint geometry" ) );
         !geomErr.isEmpty() )
    {
      paleo::workflow_detail::setError( error, geomErr );
      return false;
    }
    ConstraintStore::BatchAppend row;
    row.horizon = horizon;
    row.wkt = record.wkt;
    row.type = record.type;
    row.faciesCode = -1;
    if ( !record.params.isEmpty() || isPersistedConstraintType( record.type ) )
    {
      row.paramsJson = lineParamsJson( record.type, record.params, error );
      if ( row.paramsJson.isEmpty() )
        return false;
      row.type = storageTypeForSemantic( semanticForStoredType( record.type, record.params ) );
      row.schemaVersion = 1;
    }
    batch.append( row );
  }
  if ( !cs->ensureSchema( error ) )
    return false;
  // 一次编号扫描，整批连续分配（appendBatch 负责批内唯一 + 存量查重）。
  for ( auto &row : batch )
    row.id = QStringLiteral( "c-%1" ).arg( nextConstraintSeq( cs ) );
  if ( !cs->appendBatch( batch, error ) )
    return false;
  noteSelfWrite( cs );
  // 内存投影 + 几何缓存：一次合并更新，不逐条重读。
  for ( const auto &row : batch )
  {
    Constraint c;
    c.id = row.id;
    c.type = row.type;
    c.wkt = row.wkt;
    c.targetFaciesCode = row.faciesCode;
    QVariantMap rec = c.toMap();
    if ( !row.paramsJson.isEmpty() )
    {
      rec.insert( QStringLiteral( "params_json" ), row.paramsJson );
      rec.insert( QStringLiteral( "schema_version" ), row.schemaVersion );
    }
    rec.insert( QStringLiteral( "horizon" ), horizon );
    rec.insert( QStringLiteral( "facies_code" ), row.faciesCode );
    m_inMemoryConstraints.append( rec );
    seedConstraintGeometry( cs, horizon, row.wkt );
    if ( createdOut )
      *createdOut << row.id;
  }
  LayerDeclaration decl;
  decl.layerId = QStringLiteral( "constraints.%1" ).arg( horizon );
  decl.horizon = horizon;
  decl.title = constraintLayerTitle( horizon );
  decl.type = QStringLiteral( "vector" );
  decl.source = constraintSource( cs, m_geometryTypes->lookup( cs, horizon ), subset );
  decl.group = PaleoLayerVocabulary::kConstraintsGroup;
  if ( !layers->declare( decl, error ) )
  {
    // 批已提交：声明失败＝「已保存、呈现未完成」（W4），不回滚持久批；
    // 快照/重载路径（loadConstraints）按 store 事实恢复呈现。与单条部分
    // 完成同口径：内存已发布、逐条发 constraintAdded。
    const QString declareError = error ? *error : QString();
    paleo::workflow_detail::setError(
        error, tr( "约束已批量保存，但图层声明失败：%1（重新加载后可见）" ).arg( declareError ) );
    for ( const auto &row : batch )
      notifyConstraintAdded( row.id );
    return true;
  }
  syncConstraintGeometryViews( layers, cs, horizon, m_geometryTypes->lookup( cs, horizon ) );
  for ( const auto &row : batch )
    notifyConstraintAdded( row.id );
  return true;
}

int ConstraintWorkflow::constraintLayerCrsState() const
{
  // 0=无层/无库 1=legacy CRS-less 2=已登记 SRS（master #488 的存储契约探测）。
  ConstraintStore *store = constraintStore();
  if ( !store )
    return 0;
  const ConstraintStore::CrsStorageStatus status = store->inspectCrsStorage();
  if ( !status.layerExists )
    return 0;
  return status.legacyNoCrs ? 1 : 2;
}

bool ConstraintWorkflow::migrateConstraintLayerCrs( QString *error, QString *backupPath )
{
  ConstraintStore *store = constraintStore();
  if ( !store )
  {
    if ( error )
      *error = tr( "约束库未绑定" );
    return false;
  }
  return store->migrateLegacyCrs( error, backupPath );
}

QRectF ConstraintWorkflow::lastFactorComputeDomain( const QString &horizon ) const
{
  // 已提取井点样本的层位：点层包围盒 ±10%（与 paleo_constraint_idw 的
  // 网格 pad 同口径）作为「最近计算域」。域是运行时刻从井点算出的下界，
  // 页面只把它当作已知的最近域——未提取/换层位时返回空，保持域未知。
  if ( horizon.isEmpty() || m_preparedWellFactors.value( "horizon" ) != horizon )
    return QRectF();
  QgisLayerService *layers = m_layers.data();
  const QString pointsLayerId = m_preparedWellFactors.value( "points_layer_id" ).toString();
  if ( !layers || pointsLayerId.isEmpty() )
    return QRectF();
  QRectF padded;
  return paleo::qgis::paddedVectorLayerExtent( layers, pointsLayerId, &padded ) ? padded : QRectF();
}

QVector<QVariantMap> ConstraintWorkflow::loadConstraints( const QString &horizon )
{
  ConstraintStore *cs = constraintStore();
  if ( !cs )
  {
    QVector<QVariantMap> res;
    for ( const QVariantMap &m : m_inMemoryConstraints )
    {
      if ( horizon.isEmpty() || m.value( QStringLiteral( "horizon" ) ).toString() == horizon )
        res.append( m );
    }
    return res;
  }

  QVector<QVariantMap> loaded = cs->load( horizon );

  if ( horizon.isEmpty() )
  {
    m_inMemoryConstraints.clear();
  }
  else
  {
    for ( int i = m_inMemoryConstraints.size() - 1; i >= 0; --i )
    {
      if ( m_inMemoryConstraints.at( i ).value( QStringLiteral( "horizon" ) ).toString() == horizon )
        m_inMemoryConstraints.removeAt( i );
    }
  }

  int maxSeq = m_inMemorySeq;
  for ( const QVariantMap &rec : loaded )
  {
    m_inMemoryConstraints.append( rec );
    const QString id = rec.value( QStringLiteral( "id" ) ).toString();
    if ( id.startsWith( QStringLiteral( "c-" ) ) )
    {
      bool ok = false;
      int num = id.mid( 2 ).toInt( &ok );
      if ( ok && num > maxSeq )
        maxSeq = num;
    }
  }
  m_inMemorySeq = maxSeq;

  QgisLayerService *layers = m_layers.data();
  if ( layers && !loaded.isEmpty() )
  {
    if ( !horizon.isEmpty() )
    {
      bool hasSession = false;
      paleo::qgis::constraintLayerEditState(
          layers, QStringLiteral( "constraints.%1" ).arg( horizon ), nullptr, nullptr, &hasSession );
      if ( hasSession )
        return loaded; // the temporary provider belongs to the live session
      LayerDeclaration decl;
      decl.layerId = QStringLiteral( "constraints.%1" ).arg( horizon );
      decl.horizon = horizon;
      decl.title = constraintLayerTitle(horizon);
      decl.type = QStringLiteral( "vector" );
      const QString subset = paleo::workflow_detail::constraintHorizonSubsetSuffix( horizon );
      if ( !subset.isEmpty() )
      {
        decl.source = constraintSource(cs, m_geometryTypes->lookup(cs, horizon, &loaded), subset);
        decl.group = PaleoLayerVocabulary::kConstraintsGroup;
        QString declareError;
        if ( !layers->declare( decl, &declareError ) )
        {
          qWarning() << "[ConstraintWorkflow] constraint layer declare failed:"
                     << decl.layerId << declareError;
          paleo::workflow_detail::raiseToErrorHub(
              ErrorHub::Level::Warning, QStringLiteral( "constraint" ),
              QObject::tr( "图层声明失败 %1：%2" ).arg( decl.layerId, declareError ), QString() );
        }
      }
      syncConstraintGeometryViews( layers, cs, horizon, m_geometryTypes->lookup( cs, horizon, &loaded ) );
    }
    else
    {
      QSet<QString> horizons;
      for ( const QVariantMap &rec : loaded )
      {
        const QString h = rec.value( QStringLiteral( "horizon" ) ).toString();
        if ( !h.isEmpty() )
          horizons.insert( h );
      }
      for ( const QString &h : horizons )
      {
        bool hasSession = false;
        paleo::qgis::constraintLayerEditState(
            layers, QStringLiteral( "constraints.%1" ).arg( h ), nullptr, nullptr, &hasSession );
        if ( hasSession )
          continue;
        LayerDeclaration decl;
        decl.layerId = QStringLiteral( "constraints.%1" ).arg( h );
        decl.horizon = h;
        decl.title = constraintLayerTitle(h);
        decl.type = QStringLiteral( "vector" );
        const QString subset = paleo::workflow_detail::constraintHorizonSubsetSuffix( h );
        if ( !subset.isEmpty() )
        {
          decl.source = constraintSource(cs, m_geometryTypes->lookup(cs, h), subset);
          decl.group = PaleoLayerVocabulary::kConstraintsGroup;
          QString declareError;
          if ( !layers->declare( decl, &declareError ) )
          {
            qWarning() << "[ConstraintWorkflow] constraint layer declare failed:"
                       << decl.layerId << declareError;
            paleo::workflow_detail::raiseToErrorHub(
                ErrorHub::Level::Warning, QStringLiteral( "constraint" ),
                QObject::tr( "图层声明失败 %1：%2" ).arg( decl.layerId, declareError ), QString() );
          }
        }
        syncConstraintGeometryViews(layers, cs, h, m_geometryTypes->lookup(cs, h));
      }
    }
  }

  return loaded;
}

bool ConstraintWorkflow::runConstraintIDW( const QString &horizon, const QString &pointsLayerId,
                                          const QString &field, double cellSize, QString *error,
                                          const QVariantMap &inputParams )
{
  QgisProcessingService *proc = m_proc.data();
  QgisLayerService *layers = m_layers.data();
  if (factorBusy()) {
    paleo::workflow_detail::setError(error, tr("已有单因素任务"));
    return false;
  }
  if ( !proc || !layers )
  {
    paleo::workflow_detail::setError( error, tr( "constraint workflow is not bound to services" ) );
    return false;
  }
  if ( pointsLayerId.isEmpty() )
  {
    paleo::workflow_detail::setError( error, tr( "没有井点图层" ) );
    return false;
  }
  if ( field.isEmpty() )
  {
    paleo::workflow_detail::setError( error, tr( "插值字段为空" ) );
    return false;
  }
  if ( !( cellSize > 0.0 ) )
  {
    paleo::workflow_detail::setError( error, tr( "像元大小必须是正数" ) );
    return false;
  }
  // P3/W1：正式约束 IDW 入口冻结稳定分析单元（DS 实体核验；拒绝伪造
  // subinterval/错修订/aggregate；工程已有方案时缺单元直接拒绝）。成果键
  // =layerToken，约束/井点键=父单元上界面——UI 只传键的旧接缝在此补齐完整
  // 单元上下文，引擎不再接受任意 horizon 冒充单元身份。
  QVariantMap identityParams = inputParams;
  paleo::constraint_identity::FrozenAnalysisIdentity identity;
  if ( !paleo::constraint_identity::resolveAnalysisIdentity(
          projectDir(), horizon, identityParams,
          identity, error ) )
    return false;
  identity.enrichParams( identityParams ); // 冻结身份回写上下文（发布 extra 与证据收口同源）
  const QString analysisKey = identity.analysisLayerKey;
  const QString constraintKey = identity.constraintHorizon;

  bool overBudget = false;
  if ( !toLegacyBool(paleo::qgis::checkLayerGridBudget( layers, pointsLayerId, cellSize, &overBudget ), error ) )
    return false;
  if ( overBudget )
  {
    paleo::workflow_detail::setError(
        error, tr( "单因素网格超过 400 万像元，请增大像元大小或缩小输入范围" ) );
    return false;
  }

  // T26：IDW 单因素栅格落 artifacts/derived + DERIVED 版本（父版本 = 井点图层
  // 与约束图层的文件源版本）。
  QString regErr;
  DerivedAssetRegistrar registrar = paleo::workflow_detail::derivedRegistrarOf( this, &regErr );
  if ( !registrar.isBound() )
  {
    paleo::workflow_detail::setError( error, regErr );
    return false;
  }
  const DerivedStaging st = registrar.stage(
      QStringLiteral( "constraint_idw_raster" ), tr( "%1 约束 IDW" ).arg( analysisKey ),
      QStringLiteral( "IDW_%1.tif" ).arg( analysisKey ), &regErr );
  if ( !st.isValid() )
  {
    paleo::workflow_detail::setError( error, regErr );
    return false;
  }

  QString paramCode;
  const QVariantMap effective = paleo::capability::effectiveScalarParams(
      QStringLiteral("paleo:paleo_constraint_idw"), 1,
      {{QStringLiteral("FIELD"), field}, {QStringLiteral("CELL_SIZE"), cellSize}}, &paramCode);
  if (paramCode != QLatin1String("ok"))
  {
    paleo::workflow_detail::setError(error, paramCode);
    return false;
  }
  QVariantMap params = effective;
  QString pointsPath;
  if ( !toLegacyBool(paleo::qgis::insertLayerParam( layers, pointsLayerId, QStringLiteral( "INPUT" ), &params, &pointsPath ), error ) )
    return false;
  QStringList parentPaths{ pointsPath };
  params.insert( QStringLiteral( "FIELD" ), field );
  params.insert( QStringLiteral( "CELL_SIZE" ), cellSize );
  params.insert( QStringLiteral( "OUTPUT" ), st.absolutePath );
  params.insert( QStringLiteral( "LOCAL_GRID_WKT" ), DataCatalog::localGridCrsWkt() );

  QVector<LayerDeclaration> declared;
  QString manifestErr;
  if ( !layers->tryDeclared( &declared, &manifestErr ) )
  {
    paleo::workflow_detail::setError( error, manifestErr.isEmpty() ? tr( "无法读取图层清单" ) : manifestErr );
    return false;
  }
  const QString constraintLayerId = QStringLiteral( "constraints.%1" ).arg( constraintKey );
  const bool hasConstraints = std::any_of(
      declared.cbegin(), declared.cend(),
      [&constraintLayerId]( const LayerDeclaration &d ) { return d.layerId == constraintLayerId; } );
  std::shared_ptr<QObject> frozenConstraintsOwner;
  if ( hasConstraints )
  {
    const auto frozenPath = constraintSnapshotPath( constraintKey );
    QString constraintErr, constraintPath; const bool frozen = !frozenPath.isEmpty();
    const auto inserted = frozen
        ? toLegacyBool(paleo::qgis::insertFrozenVectorLayerParam(frozenPath + QStringLiteral("|layername=features"),
              QStringLiteral("constraints"), QStringLiteral("CONSTRAINTS"), &params, &frozenConstraintsOwner), &constraintErr)
        : toLegacyBool(paleo::qgis::insertLayerParam(layers, constraintLayerId, QStringLiteral("CONSTRAINTS"), &params, &constraintPath), &constraintErr);
    if ( !inserted )
    {
      paleo::workflow_detail::setError(error, constraintErr.isEmpty() ? (frozen ? tr("无法加载约束快照 %1").arg(frozenPath) : tr("无法加载约束图层 %1").arg(constraintLayerId)) : constraintErr);
      return false;
    }
    parentPaths.append(frozen ? frozenPath : constraintPath);
  }

  return runFactorAlgorithm(
      analysisKey, QStringLiteral("paleo:paleo_constraint_idw"), params,
      [=, this](const QVariantMap &results, QString *error) mutable {
        const auto fingerprint = results.value("_derived_fingerprint")
                                     .value<DerivedFileFingerprint>();

        if (results.isEmpty())
          return false;

        const QString outPath = paleo::workflow_detail::outputPathOf(results);
        if (outPath.isEmpty()) {
          paleo::workflow_detail::setError(
              error, tr("constraint IDW returned no output path"));
          return false;
        }
        QVariantMap idwExtra;
        idwExtra.insert(QStringLiteral("field"), field);
        idwExtra.insert(QStringLiteral("cell_size"), cellSize);
        idwExtra.insert(QStringLiteral("constrained"), hasConstraints);
        // P3/W2：冻结单元身份贯穿发布 extra（unitSelection/subIntervalId/
        // schemeId/schemeRevision/horizon=analysisKey）——证据投影按此绑定。
        const QVariantMap publishId = identity.publishIdentity();
        for (auto it = publishId.cbegin(); it != publishId.cend(); ++it)
          idwExtra.insert(it.key(), it.value());
        idwExtra.insert(QStringLiteral("manifest_layer_id"),
                        QStringLiteral("factor.%1.idw").arg(analysisKey));
        idwExtra.insert(QStringLiteral("kind"), QStringLiteral("single_factor_raster"));
        // algo-atom P1：经统一 publishArtifacts（等价 commitExternal）
        const AlgorithmRunResult runResult =
            paleo::runResultFromProcessingOutput( results );
        QString commitErr;
        if ( !paleo::publishArtifacts(
                 registrar, st, runResult,
                 registrar.parentVersionIdsFor( parentPaths ),
                 QStringLiteral( "paleo:paleo_constraint_idw" ), idwExtra,
                 &commitErr,
                 fingerprint.sha256.isEmpty() ? nullptr : &fingerprint ) )
        {
          paleo::workflow_detail::setError( error, commitErr );
          return false;
        }

        // 证据未确认不发 factorDone。版本与 evidence_pending 已留下，不回滚。
        finalizeFactorEvidence( st.versionId, identityParams );
        const QString blocked = property( "factorEvidenceBlocked" ).toString();
        setProperty( "factorEvidenceBlocked", QString() );
        if ( !blocked.isEmpty() )
          return paleo::workflow_detail::setError( error, blocked ), false;
        const auto pub=catalog()?catalog()->versionById(st.versionId):CatalogVersion{}; const auto pubPath=DataCatalog::resolvedVersionPath(projectDir(),pub); // 归并后实际落位（WF-06-F05）
        LayerDeclaration decl; decl.layerId = QStringLiteral("factor.%1.idw").arg(analysisKey); decl.horizon = analysisKey;
        decl.type = QStringLiteral("raster"); decl.source = pubPath.isEmpty()?st.absolutePath:pubPath;
        decl.group = QStringLiteral("04_SingleFactor"); ++m_publishGeneration;
        if (!layers->declare(decl, error)) return false;
        paleo::workflow_detail::stampLayerAssetLink(layers, decl.layerId, pub.assetId.isEmpty()?st.assetId:pub.assetId);
        emit factorDone(analysisKey, decl.layerId);
        return true;
      },
      error);
}
