// 层：测试壳
// M1 操作测试：真实工具链 FIT→重启→读→新井 APPLY→读→显式发布；同键重放/异输入冲突、重复发布、游标/篡改/作用域隔离、
// 已发布 FIT 的版本血缘，以及恢复视图。
#include "../m1_cluster_fixture.h"
#include "workflow/wellclusteroperation.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QtTest>
#include "../support/paleo_qtest_batch.h"

#include <cmath>
#include <vector>

using namespace m1_fixture;
using namespace paleo::well_cluster;

namespace
{

struct Project
{
  ClusterFixture fix;
  QJsonObject wellA, wellB;
  QHash<QString, QJsonObject> curvesA, curvesB;
  QVector<double> grA, rhobA, grB, rhobB;
  QString lasA, lasB;
};

bool setup( Project &p, QString *why )
{
  if( !p.fix.initProject() )
  {
    *why = p.fix.error;
    return false;
  }
  QVector<double> depthsA;
  twoClusterCurves( 24, &depthsA, &p.grA, &p.rhobA );
  p.rhobA[12] = std::numeric_limits<double>::quiet_NaN(); // 中间缺测行
  p.lasA = p.fix.temp.filePath( QStringLiteral( "a.las" ) );
  if( !p.fix.importLasWithOptionalRef( QStringLiteral( "a.las" ), QStringLiteral( "WA" ), QStringLiteral( "M" ), QStringLiteral( "KB" ), QStringLiteral( "KB" ), depthsA,
                                       { { QStringLiteral( "GR" ), { QStringLiteral( "GAPI" ), p.grA } },
                                         { QStringLiteral( "RHOB" ), { QStringLiteral( "G/CC" ), p.rhobA } } } ) )
  {
    *why = p.fix.error;
    return false;
  }
  QVector<double> depthsB;
  twoClusterCurves( 30, &depthsB, &p.grB, &p.rhobB );
  for( double &d : depthsB )
    d += 800.0; // 新井更深
  p.lasB = p.fix.temp.filePath( QStringLiteral( "b.las" ) );
  if( !p.fix.importLasWithOptionalRef( QStringLiteral( "b.las" ), QStringLiteral( "WB" ), QStringLiteral( "M" ), QStringLiteral( "KB" ), QStringLiteral( "KB" ), depthsB,
                                       { { QStringLiteral( "GR" ), { QStringLiteral( "GAPI" ), p.grB } },
                                         { QStringLiteral( "RHOB" ), { QStringLiteral( "G/CC" ), p.rhobB } } } ) )
  {
    *why = p.fix.error;
    return false;
  }
  p.wellA = p.fix.queryWellRef( QStringLiteral( "WA" ) );
  p.wellB = p.fix.queryWellRef( QStringLiteral( "WB" ) );
  p.curvesA = p.fix.queryCurveRefs( p.wellA );
  p.curvesB = p.fix.queryCurveRefs( p.wellB );
  if( p.wellA.isEmpty() || p.wellB.isEmpty() || p.curvesA.size() != 2 || p.curvesB.size() != 2 )
  {
    *why = QStringLiteral( "missing well/curve refs" );
    return false;
  }
  return true;
}

QJsonArray readAllRows( const std::function<ToolResult( const QJsonObject & )> &run, const QString &operationId, const QString &view,
                        int count, int quota, int *pages, QString *problem )
{
  QJsonArray rows;
  QString cursor;
  int n = 0;
  do
  {
    QJsonObject args{ { QStringLiteral( "operation_id" ), operationId }, { QStringLiteral( "view" ), view }, { QStringLiteral( "count" ), count } };
    if( !cursor.isEmpty() )
      args.insert( QStringLiteral( "cursor" ), cursor );
    const ToolResult rd = run( args );
    if( !rd.ok )
    {
      *problem = rd.code() + ": " + rd.raw;
      return rows;
    }
    for( const QJsonValue &v : rd.json.value( QStringLiteral( "rows" ) ).toArray() )
      rows.append( v );
    const QJsonObject pg = rd.json.value( QStringLiteral( "page" ) ).toObject();
    cursor = pg.value( QStringLiteral( "has_more" ) ).toBool() ? pg.value( QStringLiteral( "next_cursor" ) ).toString() : QString();
    ++n;
  } while( !cursor.isEmpty() && n < 40 );
  *pages = n;
  return rows;
}

} // namespace

class TestM1ClusterOperations : public QObject
{
  Q_OBJECT

private slots:
  void lifecycleFitRestartReadApplyPublish()
  {
    Project p;
    QString why;
    QVERIFY2( setup( p, &why ), qPrintable( why ) );
    const int versionsBefore = int( p.fix.catalog.versions().size() );

    // 1. FIT prepare（真实公开 refs）
    const ToolResult prepA = p.fix.runTool( QStringLiteral( "paleo.well_cluster" ),
                                            fitPrepareArgs( p.wellA, { "GR", "RHOB" }, p.curvesA, 0, 24, QStringLiteral( "fit-prep" ) ) );
    QVERIFY2( prepA.ok, qPrintable( prepA.raw ) );
    const QString prepId = prepA.json.value( QStringLiteral( "operationId" ) ).toString();
    QCOMPARE( prepA.json.value( QStringLiteral( "execution" ) ).toString(), QStringLiteral( "prepared" ) );
    QCOMPARE( prepA.json.value( QStringLiteral( "commitState" ) ).toString(), QStringLiteral( "not_requested" ) );
    QCOMPARE( int( p.fix.catalog.versions().size() ), versionsBefore );
    QVERIFY( !prepA.json.contains( QStringLiteral( "model_ref" ) ) ); // prepare 不产出模型

    // 2. 重启等价：新 Host/Runner；源 LAS 离线后 compute-only 仅读冻结快照。
    QVERIFY( QFile::remove( p.lasA ) );
    paleo::capability::CapabilityHost restartedHost;
    AiChatController restartedChat;
    p.fix.bindHostInstance( &restartedHost, &restartedChat, false );
    const auto run = [&]( const QJsonObject &args, int quota = 0 ) { return ClusterFixture::runOn( restartedChat, QStringLiteral( "paleo.well_cluster" ), args, quota ); };
    const auto read = [&]( const QJsonObject &args, int quota = 0 ) { return ClusterFixture::runOn( restartedChat, QStringLiteral( "paleo.well_cluster_read" ), args, quota ); };
    QVERIFY( restartedHost.recovery() );
    {
      const QJsonObject got = restartedHost.recovery()->get( restartedHost.callerScope( paleo::host::Caller::Agent, QStringLiteral( "m1-test-session" ) ), prepId );
      QCOMPARE( got.value( QStringLiteral( "execution" ) ).toString(), QStringLiteral( "prepared" ) );
    }

    // 3. compute-only：不发布、不新增版本；回包带 model_ref 与真实数学事实。
    const ToolResult fit = run( inheritArgs( QStringLiteral( "fit-comp" ), QStringLiteral( "compute-only" ), prepId ) );
    QVERIFY2( fit.ok, qPrintable( fit.raw ) );
    const QString fitId = fit.json.value( QStringLiteral( "operationId" ) ).toString();
    QCOMPARE( fit.json.value( QStringLiteral( "execution" ) ).toString(), QStringLiteral( "succeeded" ) );
    QCOMPARE( fit.json.value( QStringLiteral( "commitState" ) ).toString(), QStringLiteral( "not_requested" ) );
    QCOMPARE( int( p.fix.catalog.versions().size() ), versionsBefore );
    const QJsonObject modelRef = fit.json.value( QStringLiteral( "model_ref" ) ).toObject();
    QCOMPARE( modelRef.value( QStringLiteral( "operation_id" ) ).toString(), fitId );
    QCOMPARE( modelRef.value( QStringLiteral( "contract_version" ) ).toInt(), 1 );
    QCOMPARE( modelRef.value( QStringLiteral( "implementation_version" ) ).toString(), QStringLiteral( "1" ) );
    QCOMPARE( fit.json.value( QStringLiteral( "mode" ) ).toString(), QStringLiteral( "fit" ) );
    QCOMPARE( fit.json.value( QStringLiteral( "k_effective" ) ).toInt(), 2 );
    QCOMPARE( fit.json.value( QStringLiteral( "rows" ) ).toInt(), 24 );
    QCOMPARE( fit.json.value( QStringLiteral( "valid_rows" ) ).toInt(), 23 );
    QCOMPARE( fit.json.value( QStringLiteral( "convergence" ) ).toString(), QStringLiteral( "unknown" ) );
    QCOMPARE( fit.json.value( QStringLiteral( "confidence_semantics" ) ).toString(), QStringLiteral( "relative_squared_distance_margin" ) );
    QCOMPARE( fit.json.value( QStringLiteral( "ports" ) ).toObject().size(), 4 );

    // 4. summary / model / samples 认证读（紧预算分页拼接）。
    const ToolResult summary = read( { { QStringLiteral( "operation_id" ), fitId } }, 16384 );
    QVERIFY2( summary.ok, qPrintable( summary.raw ) );
    QVERIFY( !summary.json.value( QStringLiteral( "features" ) ).toArray().at( 1 ).toObject().value( QStringLiteral( "input_ref" ) ).toObject().isEmpty() );
    // 窄预算下折叠重元数据仍返回合法 summary（compact：仅 slot/曲线名/单位），不截 JSON。
    const ToolResult narrow = read( { { QStringLiteral( "operation_id" ), fitId } }, 4096 );
    QVERIFY2( narrow.ok, qPrintable( narrow.raw ) );
    QCOMPARE( narrow.json.value( QStringLiteral( "rows" ) ).toObject().value( QStringLiteral( "valid" ) ).toInt(), 23 );
    QCOMPARE( narrow.json.value( QStringLiteral( "model_ref" ) ).toObject().value( QStringLiteral( "operation_id" ) ).toString(), fitId );
    QCOMPARE( summary.json.value( QStringLiteral( "view" ) ).toString(), QStringLiteral( "summary" ) );
    QCOMPARE( summary.json.value( QStringLiteral( "computed_by_operation_id" ) ).toString(), fitId );
    QCOMPARE( summary.json.value( QStringLiteral( "model_ref" ) ).toObject().value( QStringLiteral( "operation_id" ) ).toString(), fitId );
    QCOMPARE( summary.json.value( QStringLiteral( "rows" ) ).toObject().value( QStringLiteral( "valid" ) ).toInt(), 23 );
    QCOMPARE( summary.json.value( QStringLiteral( "rows" ) ).toObject().value( QStringLiteral( "excluded" ) ).toInt(), 1 );
    QCOMPARE( summary.json.value( QStringLiteral( "model" ) ).toObject().value( QStringLiteral( "k_effective" ) ).toInt(), 2 );
    QCOMPARE( summary.json.value( QStringLiteral( "model" ) ).toObject().value( QStringLiteral( "convergence" ) ).toString(), QStringLiteral( "unknown" ) );
    QCOMPARE( summary.json.value( QStringLiteral( "features" ) ).toArray().size(), 2 );
    QCOMPARE( summary.json.value( QStringLiteral( "features" ) ).toArray().at( 1 ).toObject().value( QStringLiteral( "missing_count" ) ).toInt(), 1 );
    QVERIFY( !summary.json.contains( QStringLiteral( "apply_source" ) ) );
    int pages = 0;
    QString problem;
    const QJsonArray centers = readAllRows( read, fitId, QStringLiteral( "model" ), 1, 4096, &pages, &problem );
    QVERIFY2( problem.isEmpty(), qPrintable( problem ) );
    QCOMPARE( centers.size(), 2 );
    QCOMPARE( pages, 2 );
    // 独立 oracle：中心 ≈ 训练标准化空间的簇均值（上半/下半各一簇）。
    std::vector<double> gr, rh;
    for( int i = 0; i < 24; ++i )
      if( i != 12 )
      {
        gr.push_back( p.grA[i] );
        rh.push_back( p.rhobA[i] );
      }
    auto meanOf = []( const std::vector<double> &v ) { double s = 0; for( double x : v ) s += x; return s / double( v.size() ); };
    auto sdOf = [&]( const std::vector<double> &v ) { const double m = meanOf( v ); double s = 0; for( double x : v ) s += ( x - m ) * ( x - m ); return std::sqrt( s / double( v.size() ) ); };
    std::vector<double> grUpper( gr.begin(), gr.begin() + 12 ), rhUpper( rh.begin(), rh.begin() + 12 );
    std::vector<double> grLower( gr.begin() + 12, gr.end() ), rhLower( rh.begin() + 12, rh.end() );
    const double gm = meanOf( gr ), rm = meanOf( rh ), gs = sdOf( gr ), rs = sdOf( rh );
    const double expectedUpper[2] = { ( meanOf( grUpper ) - gm ) / gs, ( meanOf( rhUpper ) - rm ) / rs };
    const double expectedLower[2] = { ( meanOf( grLower ) - gm ) / gs, ( meanOf( rhLower ) - rm ) / rs };
    const QJsonObject c0 = centers.at( 0 ).toObject(), c1 = centers.at( 1 ).toObject();
    const auto closeTo = [&]( const QJsonObject &center, const double ( &expected )[2] ) {
      return std::abs( center.value( QStringLiteral( "center" ) ).toArray().at( 0 ).toDouble() - expected[0] ) < 1e-6 &&
             std::abs( center.value( QStringLiteral( "center" ) ).toArray().at( 1 ).toDouble() - expected[1] ) < 1e-6;
    };
    QVERIFY( ( closeTo( c0, expectedUpper ) && closeTo( c1, expectedLower ) ) || ( closeTo( c0, expectedLower ) && closeTo( c1, expectedUpper ) ) );
    QVERIFY( !c0.contains( QStringLiteral( "variance" ) ) ); // KMeans 无方差
    QCOMPARE( c0.value( QStringLiteral( "weight" ) ).toDouble() + c1.value( QStringLiteral( "weight" ) ).toDouble(), 1.0 );
    const QJsonArray rowsA = readAllRows( read, fitId, QStringLiteral( "samples" ), 5, 4096, &pages, &problem );
    QVERIFY2( problem.isEmpty(), qPrintable( problem ) );
    QCOMPARE( rowsA.size(), 24 );
    QVERIFY( pages >= 5 );
    int upperLabel = -1, lowerLabel = -1;
    for( int i = 0; i < 24; ++i )
    {
      const QJsonObject r = rowsA.at( i ).toObject();
      QCOMPARE( r.value( QStringLiteral( "row" ) ).toInt(), i );
      QVERIFY( std::abs( r.value( QStringLiteral( "md_m" ) ).toDouble() - ( 1000.0 + 0.5 * i ) ) < 1e-9 );
      if( i == 12 )
      {
        QVERIFY( !r.value( QStringLiteral( "valid" ) ).toBool() );
        QCOMPARE( r.value( QStringLiteral( "cluster" ) ).toInt(), -1 );
        QVERIFY( r.value( QStringLiteral( "confidence" ) ).isNull() );
        QVERIFY( r.value( QStringLiteral( "dist2" ) ).isNull() );
        continue;
      }
      QVERIFY( r.value( QStringLiteral( "valid" ) ).toBool() );
      const int label = r.value( QStringLiteral( "cluster" ) ).toInt();
      QVERIFY( label == 0 || label == 1 );
      if( i < 12 )
        upperLabel = upperLabel < 0 ? label : upperLabel;
      else
        lowerLabel = lowerLabel < 0 ? label : lowerLabel;
      QVERIFY( r.value( QStringLiteral( "confidence" ) ).toDouble() >= 0.0 && r.value( QStringLiteral( "confidence" ) ).toDouble() <= 1.0 );
    }
    QVERIFY( upperLabel >= 0 && lowerLabel >= 0 && upperLabel != lowerLabel );

    // 5. 新井 APPLY：prepare → compute（源 LAS 离线），MODEL 与 FIT 逐字节一致，类码身份不变。
    const ToolResult applyPrep = run( applyPrepareArgs( p.wellB, { "GR", "RHOB" }, p.curvesB, 0, 30, modelRef, QStringLiteral( "apply-prep" ) ) );
    QVERIFY2( applyPrep.ok, qPrintable( applyPrep.raw ) );
    QCOMPARE( applyPrep.json.value( QStringLiteral( "frozen" ) ).toObject().value( QStringLiteral( "mode" ) ).toString(), QStringLiteral( "apply" ) );
    QVERIFY( QFile::remove( p.lasB ) );
    const ToolResult apply = run( inheritArgs( QStringLiteral( "apply-comp" ), QStringLiteral( "compute-only" ), applyPrep.json.value( QStringLiteral( "operationId" ) ).toString() ) );
    QVERIFY2( apply.ok, qPrintable( apply.raw ) );
    const QString applyId = apply.json.value( QStringLiteral( "operationId" ) ).toString();
    QCOMPARE( apply.json.value( QStringLiteral( "mode" ) ).toString(), QStringLiteral( "apply" ) );
    QCOMPARE( apply.json.value( QStringLiteral( "model_ref" ) ).toObject().value( QStringLiteral( "operation_id" ) ).toString(), fitId ); // 仍指原 FIT
    QCOMPARE( apply.json.value( QStringLiteral( "source_fit_operation_id" ) ).toString(), fitId );
    QCOMPARE( apply.json.value( QStringLiteral( "model_ref" ) ).toObject().value( QStringLiteral( "sha256" ) ).toString(), modelRef.value( QStringLiteral( "sha256" ) ).toString() );
    QCOMPARE( int( p.fix.catalog.versions().size() ), versionsBefore );
    const QJsonArray rowsB = readAllRows( read, applyId, QStringLiteral( "samples" ), 7, 4096, &pages, &problem );
    QVERIFY2( problem.isEmpty(), qPrintable( problem ) );
    QCOMPARE( rowsB.size(), 30 );
    for( int i = 0; i < 30; ++i )
    {
      const QJsonObject r = rowsB.at( i ).toObject();
      QCOMPARE( r.value( QStringLiteral( "row" ) ).toInt(), i );
      QVERIFY( r.value( QStringLiteral( "valid" ) ).toBool() );
      QCOMPARE( r.value( QStringLiteral( "cluster" ) ).toInt(), i < 15 ? upperLabel : lowerLabel );
      QVERIFY( std::abs( r.value( QStringLiteral( "md_m" ) ).toDouble() - ( 1800.0 + 0.5 * i ) ) < 1e-9 );
    }
    // APPLY 的 model 视图：认证复制的 FIT 模型（同一中心顺序），model_ref 仍指原 FIT。
    const QJsonArray centersB = readAllRows( read, applyId, QStringLiteral( "model" ), 2, 8192, &pages, &problem );
    QVERIFY2( problem.isEmpty(), qPrintable( problem ) );
    QCOMPARE( centersB.size(), 2 );
    QCOMPARE( centersB.at( 0 ).toObject().value( QStringLiteral( "center" ) ), c0.value( QStringLiteral( "center" ) ) );

    // 6. 显式 publish 一次：四端口 agent_result，MODEL 版本摘要等于 FIT 模型。
    const ToolResult pub = run( inheritArgs( QStringLiteral( "apply-pub" ), QStringLiteral( "publish" ), applyId ) );
    QVERIFY2( pub.ok, qPrintable( pub.raw ) );
    QCOMPARE( pub.json.value( QStringLiteral( "commitState" ) ).toString(), QStringLiteral( "committed" ) );
    QVERIFY( !pub.json.value( QStringLiteral( "commitReceiptRef" ) ).toString().isEmpty() );
    QCOMPARE( int( p.fix.catalog.versions().size() ), versionsBefore + 4 );
    QSet<QString> ports;
    for( const CatalogVersion &v : p.fix.catalog.versions() )
    {
      if( v.extra.value( QStringLiteral( "capability_id" ) ).toString() != QLatin1String( kCapabilityId ) )
        continue;
      QCOMPARE( v.stage, QStringLiteral( "DERIVED" ) );
      ports.insert( v.extra.value( QStringLiteral( "port_id" ) ).toString() );
      QCOMPARE( v.extra.value( QStringLiteral( "mode" ) ).toString(), QStringLiteral( "apply" ) );
      QCOMPARE( v.extra.value( QStringLiteral( "source_fit_operation_id" ) ).toString(), fitId );
      const QString absFile = v.managed ? QDir( p.fix.project ).filePath( v.path ) : v.path;
      QFile f( absFile );
      QVERIFY( f.open( QIODevice::ReadOnly ) );
      QCOMPARE( QString::fromLatin1( QCryptographicHash::hash( f.readAll(), QCryptographicHash::Sha256 ).toHex() ), v.sha256 );
      if( v.extra.value( QStringLiteral( "port_id" ) ).toString() == QLatin1String( "MODEL" ) )
        QCOMPARE( v.sha256, modelRef.value( QStringLiteral( "sha256" ) ).toString() );
    }
    QCOMPARE( ports, ( QSet<QString>{ "MODEL", "LABELS", "ROWS", "QC" } ) );
    // 以 publish operationId 读取也能认证，computed_by 指向 compute 记录。
    const ToolResult pubRead = read( { { QStringLiteral( "operation_id" ), pub.json.value( QStringLiteral( "operationId" ) ).toString() },
                                       { QStringLiteral( "view" ), QStringLiteral( "samples" ) }, { QStringLiteral( "first_index" ), 3 }, { QStringLiteral( "count" ), 2 } } );
    QVERIFY2( pubRead.ok, qPrintable( pubRead.raw ) );
    QCOMPARE( pubRead.json.value( QStringLiteral( "computed_by_operation_id" ) ).toString(), applyId );
    QCOMPARE( pubRead.json.value( QStringLiteral( "rows" ) ).toArray().size(), 2 );
    QCOMPARE( pubRead.json.value( QStringLiteral( "rows" ) ).toArray().at( 0 ).toObject().value( QStringLiteral( "row" ) ).toInt(), 3 );
    QVERIFY( pubRead.json.value( QStringLiteral( "operation" ) ).toObject().contains( QStringLiteral( "receipt" ) ) );
    // 重复发布（不同请求号）拒绝；同请求号重放在只读模式下返回已提交收据。
    const ToolResult dup = run( inheritArgs( QStringLiteral( "apply-pub-2" ), QStringLiteral( "publish" ), applyId ) );
    QVERIFY( !dup.ok );
    QCOMPARE( dup.code(), QStringLiteral( "cluster_already_published" ) );
    p.fix.catalog.setLockedReadOnly( true );
    paleo::capability::CapabilityHost readOnlyHost;
    AiChatController readOnlyChat;
    p.fix.bindHostInstance( &readOnlyHost, &readOnlyChat, true );
    const ToolResult replay = ClusterFixture::runOn( readOnlyChat, QStringLiteral( "paleo.well_cluster" ),
                                                     inheritArgs( QStringLiteral( "apply-pub" ), QStringLiteral( "publish" ), applyId ) );
    QVERIFY2( replay.ok, qPrintable( replay.raw ) );
    QCOMPARE( replay.json.value( QStringLiteral( "operationId" ) ).toString(), pub.json.value( QStringLiteral( "operationId" ) ).toString() );
    QCOMPARE( replay.json.value( QStringLiteral( "commitState" ) ).toString(), QStringLiteral( "committed" ) );
    p.fix.catalog.setLockedReadOnly( false );
    p.fix.rewire( false );
    QCOMPARE( int( p.fix.catalog.versions().size() ), versionsBefore + 4 );
    const QJsonObject got = p.fix.host.recovery()->get( p.fix.host.callerScope( paleo::host::Caller::Agent, QStringLiteral( "m1-test-session" ) ),
                                                        pub.json.value( QStringLiteral( "operationId" ) ).toString() );
    QCOMPARE( got.value( QStringLiteral( "commitState" ) ).toString(), QStringLiteral( "committed" ) );

    // 7. 发布 FIT 后，新 APPLY 的血缘父版本包含已验证的 FIT MODEL 版本。
    const ToolResult pubFit = p.fix.runTool( QStringLiteral( "paleo.well_cluster" ), inheritArgs( QStringLiteral( "fit-pub" ), QStringLiteral( "publish" ), fitId ) );
    QVERIFY2( pubFit.ok, qPrintable( pubFit.raw ) );
    QCOMPARE( pubFit.json.value( QStringLiteral( "commitState" ) ).toString(), QStringLiteral( "committed" ) );
    QCOMPARE( int( p.fix.catalog.versions().size() ), versionsBefore + 8 );
    QString fitModelVersionId;
    for( const CatalogVersion &v : p.fix.catalog.versions() )
      if( v.extra.value( QStringLiteral( "capability_id" ) ).toString() == QLatin1String( kCapabilityId ) &&
          v.extra.value( QStringLiteral( "mode" ) ).toString() == QLatin1String( "fit" ) && v.extra.value( QStringLiteral( "port_id" ) ).toString() == QLatin1String( "MODEL" ) )
        fitModelVersionId = v.id;
    QVERIFY( !fitModelVersionId.isEmpty() );
    const ToolResult applyPrep2 = p.fix.runTool( QStringLiteral( "paleo.well_cluster" ),
                                                 applyPrepareArgs( p.wellB, { "GR", "RHOB" }, p.curvesB, 0, 30, modelRef, QStringLiteral( "apply-prep-2" ) ) );
    QVERIFY2( applyPrep2.ok, qPrintable( applyPrep2.raw ) );
    paleo::well_cluster::WellClusterPlan plan2;
    QString code;
    const WellClusterRecordAccess access = paleo::well_cluster::lookupWellClusterRecord(
        p.fix.project + QStringLiteral( "/.paleo/capability-ops" ), p.fix.project, p.fix.session.documentId(),
        p.fix.host.callerScope( paleo::host::Caller::Agent, QStringLiteral( "m1-test-session" ) ), applyPrep2.json.value( QStringLiteral( "operationId" ) ).toString() );
    QVERIFY( access.ok );
    QVERIFY2( WellClusterPlan::fromJson( access.record.frozenRequest.value( QStringLiteral( "plan" ) ).toObject(), &plan2, &code ), qPrintable( code ) );
    QCOMPARE( plan2.sourceModel.publishedModelVersionId, fitModelVersionId );
    QVERIFY( plan2.parentVersionIds().contains( fitModelVersionId ) );
    // model_ref 也可指向 FIT 的 publish 记录：解析回同一 FIT 身份。
    QJsonObject pubRef = modelRef;
    pubRef.insert( QStringLiteral( "operation_id" ), pubFit.json.value( QStringLiteral( "operationId" ) ).toString() );
    const ToolResult applyPrep3 = p.fix.runTool( QStringLiteral( "paleo.well_cluster" ),
                                                 applyPrepareArgs( p.wellB, { "GR", "RHOB" }, p.curvesB, 0, 30, pubRef, QStringLiteral( "apply-prep-3" ) ) );
    QVERIFY2( applyPrep3.ok, qPrintable( applyPrep3.raw ) );
  }

  void idempotencyCursorTamperAndScopeIsolation()
  {
    Project p;
    QString why;
    QVERIFY2( setup( p, &why ), qPrintable( why ) );
    // 同键同输入 → 重放同一 operation；同键异输入 → idempotency_conflict。
    const QJsonObject args = fitPrepareArgs( p.wellA, { "GR", "RHOB" }, p.curvesA, 0, 24, QStringLiteral( "same-key" ) );
    const ToolResult first = p.fix.runTool( QStringLiteral( "paleo.well_cluster" ), args );
    QVERIFY2( first.ok, qPrintable( first.raw ) );
    const ToolResult again = p.fix.runTool( QStringLiteral( "paleo.well_cluster" ), args );
    QVERIFY2( again.ok, qPrintable( again.raw ) );
    QCOMPARE( again.json.value( QStringLiteral( "operationId" ) ).toString(), first.json.value( QStringLiteral( "operationId" ) ).toString() );
    QCOMPARE( again.json.value( QStringLiteral( "execution" ) ).toString(), QStringLiteral( "prepared" ) );
    const ToolResult conflict = p.fix.runTool( QStringLiteral( "paleo.well_cluster" ),
                                               fitPrepareArgs( p.wellA, { "GR", "RHOB" }, p.curvesA, 0, 24, QStringLiteral( "same-key" ), {}, 3 ) );
    QVERIFY( !conflict.ok );
    QCOMPARE( conflict.code(), QStringLiteral( "idempotency_conflict" ) );
    const ToolResult prep = first;
    const ToolResult comp = p.fix.runTool( QStringLiteral( "paleo.well_cluster" ),
                                           inheritArgs( QStringLiteral( "comp-1" ), QStringLiteral( "compute-only" ), prep.json.value( QStringLiteral( "operationId" ) ).toString() ) );
    QVERIFY2( comp.ok, qPrintable( comp.raw ) );
    const QString compId = comp.json.value( QStringLiteral( "operationId" ) ).toString();
    // 游标绑定视图/作用域/成果：跨视图、跨操作、跨会话、越界均拒绝。
    const ToolResult page1 = p.fix.runTool( QStringLiteral( "paleo.well_cluster_read" ),
                                            { { QStringLiteral( "operation_id" ), compId }, { QStringLiteral( "view" ), QStringLiteral( "samples" ) }, { QStringLiteral( "count" ), 4 } } );
    QVERIFY2( page1.ok, qPrintable( page1.raw ) );
    const QString cursor = page1.json.value( QStringLiteral( "page" ) ).toObject().value( QStringLiteral( "next_cursor" ) ).toString();
    QVERIFY( !cursor.isEmpty() );
    QCOMPARE( p.fix.runTool( QStringLiteral( "paleo.well_cluster_read" ),
                             { { QStringLiteral( "operation_id" ), compId }, { QStringLiteral( "view" ), QStringLiteral( "model" ) }, { QStringLiteral( "cursor" ), cursor } } )
                 .code(),
              QStringLiteral( "cursor_view_mismatch" ) );
    QCOMPARE( p.fix.runTool( QStringLiteral( "paleo.well_cluster_read" ),
                             { { QStringLiteral( "operation_id" ), prep.json.value( QStringLiteral( "operationId" ) ).toString() }, { QStringLiteral( "view" ), QStringLiteral( "samples" ) },
                               { QStringLiteral( "cursor" ), cursor } } )
                 .code(),
              QStringLiteral( "cluster_result_unavailable" ) ); // prepare 记录尚无成果，先于游标作用域判定
    QCOMPARE( p.fix.runTool( QStringLiteral( "paleo.well_cluster_read" ),
                             { { QStringLiteral( "operation_id" ), compId }, { QStringLiteral( "view" ), QStringLiteral( "samples" ) }, { QStringLiteral( "cursor" ), QStringLiteral( "garbage" ) } } )
                 .code(),
              QStringLiteral( "invalid_cursor" ) );
    QCOMPARE( p.fix.runTool( QStringLiteral( "paleo.well_cluster_read" ),
                             { { QStringLiteral( "operation_id" ), compId }, { QStringLiteral( "view" ), QStringLiteral( "samples" ) }, { QStringLiteral( "first_index" ), 24 } } )
                 .code(),
              QStringLiteral( "cluster_read_out_of_range" ) );
    QCOMPARE( p.fix.runTool( QStringLiteral( "paleo.well_cluster_read" ),
                             { { QStringLiteral( "operation_id" ), compId }, { QStringLiteral( "view" ), QStringLiteral( "model" ) }, { QStringLiteral( "first_index" ), 2 } } )
                 .code(),
              QStringLiteral( "cluster_read_out_of_range" ) );
    // prepare 记录尚无成果：读取明确报不可用。
    QCOMPARE( p.fix.runTool( QStringLiteral( "paleo.well_cluster_read" ), { { QStringLiteral( "operation_id" ), prep.json.value( QStringLiteral( "operationId" ) ).toString() } } )
                 .code(),
              QStringLiteral( "cluster_result_unavailable" ) );
    // 极小预算明确报 page_budget_too_small。
    QCOMPARE( p.fix.runTool( QStringLiteral( "paleo.well_cluster_read" ), { { QStringLiteral( "operation_id" ), compId } }, 128 ).code(),
              QStringLiteral( "page_budget_too_small" ) );
    // 另一调用方作用域 / Read 撤销。
    p.fix.chat.toolRunner()->setResultSession( QStringLiteral( "other-session" ) );
    QCOMPARE( p.fix.runTool( QStringLiteral( "paleo.well_cluster_read" ), { { QStringLiteral( "operation_id" ), compId } } ).code(),
              QStringLiteral( "operation_not_found" ) );
    p.fix.chat.toolRunner()->setResultSession( QStringLiteral( "m1-test-session" ) );
    p.fix.allowRead = false;
    QVERIFY( !p.fix.runTool( QStringLiteral( "paleo.well_cluster_read" ), { { QStringLiteral( "operation_id" ), compId } } ).ok );
    p.fix.allowRead = true;
    // 篡改 ROWS 字节：认证读取报变化。
    paleo::capability::OperationLog log( p.fix.project + QStringLiteral( "/.paleo/capability-ops" ), p.fix.project, {} );
    QString rowsRel;
    for( const QJsonValue &v : log.lookupRecordById( compId ).record.artifactManifest.value( QStringLiteral( "ports" ) ).toArray() )
      if( v.toObject().value( QStringLiteral( "portId" ) ).toString() == QLatin1String( "ROWS" ) )
        rowsRel = v.toObject().value( QStringLiteral( "path" ) ).toString();
    QVERIFY( !rowsRel.isEmpty() );
    const QString rowsPath = QDir( p.fix.project ).filePath( rowsRel );
    {
      QFile f( rowsPath );
      QVERIFY( f.open( QIODevice::ReadWrite ) );
      QByteArray b = f.readAll();
      b[100] = char( b[100] ^ 0x7F );
      f.seek( 0 );
      f.write( b );
    }
    const QString tamperedCode = p.fix.runTool( QStringLiteral( "paleo.well_cluster_read" ),
                                                { { QStringLiteral( "operation_id" ), compId }, { QStringLiteral( "view" ), QStringLiteral( "samples" ) } } )
                                     .code();
    QVERIFY2( tamperedCode == QLatin1String( "result_changed" ) || tamperedCode == QLatin1String( "artifact_changed" ) ||
                  tamperedCode == QLatin1String( "artifact_tampered" ) || tamperedCode.contains( QLatin1String( "integrity" ) ) ||
                  tamperedCode == QLatin1String( "cluster_result_invalid" ),
              qPrintable( tamperedCode ) );
    // 破坏冻结快照：新 compute-only 在输入校验期即报快照错误。
    QVERIFY( QDir( p.fix.project + QStringLiteral( "/.paleo/capability-ops/well-cluster-snapshots" ) ).removeRecursively() );
    const ToolResult missingSnap = p.fix.runTool( QStringLiteral( "paleo.well_cluster" ),
                                                  inheritArgs( QStringLiteral( "comp-miss" ), QStringLiteral( "compute-only" ), prep.json.value( QStringLiteral( "operationId" ) ).toString() ) );
    QVERIFY( !missingSnap.ok );
    QVERIFY( missingSnap.code() == QLatin1String( "cluster_snapshot_missing" ) || missingSnap.code() == QLatin1String( "cluster_snapshot_corrupt" ) );
    // 已发布/已有成果读取不因快照删除失效（成果字节不依赖快照）。
    QVERIFY( p.fix.runTool( QStringLiteral( "paleo.well_cluster_read" ), { { QStringLiteral( "operation_id" ), compId }, { QStringLiteral( "view" ), QStringLiteral( "summary" ) } } ).ok );
  }

  void gmmFitExposesRollbackAndChunkFlagsHonestly()
  {
    Project p;
    QString why;
    QVERIFY2( setup( p, &why ), qPrintable( why ) );
    const ToolResult prep = p.fix.runTool( QStringLiteral( "paleo.well_cluster" ),
                                           fitPrepareArgs( p.wellA, { "GR", "RHOB" }, p.curvesA, 0, 24, QStringLiteral( "gmm-prep" ), QStringLiteral( "diag_gmm" ), 2, QStringLiteral( "9" ), 5 ) );
    QVERIFY2( prep.ok, qPrintable( prep.raw ) );
    const ToolResult comp = p.fix.runTool( QStringLiteral( "paleo.well_cluster" ),
                                           inheritArgs( QStringLiteral( "gmm-comp" ), QStringLiteral( "compute-only" ), prep.json.value( QStringLiteral( "operationId" ) ).toString() ) );
    QVERIFY2( comp.ok, qPrintable( comp.raw ) );
    QCOMPARE( comp.json.value( QStringLiteral( "method" ) ).toString(), QStringLiteral( "diag_gmm" ) );
    QCOMPARE( comp.json.value( QStringLiteral( "confidence_semantics" ) ).toString(), QStringLiteral( "maximum_posterior" ) );
    QCOMPARE( comp.json.value( QStringLiteral( "convergence" ) ).toString(), QStringLiteral( "unknown" ) ); // 达上限不宣称收敛
    QVERIFY( comp.json.contains( QStringLiteral( "likelihood_decreased" ) ) );
    QVERIFY( comp.json.contains( QStringLiteral( "chunked_em" ) ) );
    const ToolResult summary = p.fix.runTool( QStringLiteral( "paleo.well_cluster_read" ), { { QStringLiteral( "operation_id" ), comp.json.value( QStringLiteral( "operationId" ) ).toString() } } );
    QVERIFY2( summary.ok, qPrintable( summary.raw ) );
    const QJsonObject model = summary.json.value( QStringLiteral( "model" ) ).toObject();
    QVERIFY( model.contains( QStringLiteral( "bic" ) ) );
    QCOMPARE( model.value( QStringLiteral( "objective" ) ).toString(), QStringLiteral( "observed_log_likelihood" ) );
    QVERIFY( model.value( QStringLiteral( "chunked_em" ) ).isBool() );
    QVERIFY( model.value( QStringLiteral( "likelihood_decreased" ) ).isBool() );
    QCOMPARE( model.value( QStringLiteral( "transform" ) ).toObject().value( QStringLiteral( "kind" ) ).toString(), QStringLiteral( "welford_population_standardize_v1" ) );
    QCOMPARE( model.value( QStringLiteral( "transform" ) ).toObject().value( QStringLiteral( "mean" ) ).toArray().size(), 2 );
  }
};

PALEO_QTEST_MAIN( TestM1ClusterOperations )
#include "tst_m1_cluster_operations.moc"
