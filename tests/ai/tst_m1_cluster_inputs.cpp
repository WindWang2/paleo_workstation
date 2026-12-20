// 层：测试壳
// M1 输入测试：真实 LAS/SDK 导入 → 生产 query_project refs → prepare 冻结；行/缺测掩码、轴换算与逐点相同门、
// 质量/名称/单位/修订拒绝、预算门，以及 APPLY prepare 对 FIT MODEL 的认证解析。
#include "../m1_cluster_fixture.h"
#include "workflow/capabilitygateway.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QtTest>
#include "../support/paleo_qtest_batch.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

using namespace m1_fixture;
using namespace paleo::well_cluster;

namespace
{

ClusterFixture::TypedCurve makeCurve( const std::string &name, const std::string &unit, const std::vector<double> &depths,
                                      const std::vector<double> &vals, const std::vector<unsigned char> &qual = {} )
{
  ClusterFixture::TypedCurve tc;
  tc.curve.curveName = name;
  tc.curve.curveUnit = unit;
  tc.curve.sampleValues = vals;
  tc.depths = depths;
  tc.quality = qual;
  return tc;
}

paleo::data::DepthInfo depthInfo( const std::string &unit, const std::string &mdRef )
{
  return { "MD", unit, mdRef, "", "" };
}

QJsonObject feature( int slot, const QString &name, const QJsonObject &inputRef, int first, int count )
{
  return { { QStringLiteral( "slot" ), slot }, { QStringLiteral( "curve_name" ), name },
           { QStringLiteral( "window" ), QJsonObject{ { QStringLiteral( "input_ref" ), inputRef }, { QStringLiteral( "first_sample" ), first },
                                                     { QStringLiteral( "sample_count" ), count } } } };
}

QJsonObject fitArgs( const QJsonObject &wellRef, const QJsonArray &features, const QString &reqId )
{
  return { { QStringLiteral( "client_request_id" ), reqId }, { QStringLiteral( "publish_intent" ), QStringLiteral( "prepare" ) },
           { QStringLiteral( "contract_version" ), 1 }, { QStringLiteral( "binding_mode" ), QStringLiteral( "pinned-value" ) },
           { QStringLiteral( "inputs" ), QJsonObject{ { QStringLiteral( "mode" ), QStringLiteral( "fit" ) },
                                                     { QStringLiteral( "well_ref" ), wellRef }, { QStringLiteral( "features" ), features },
                                                     { QStringLiteral( "processed" ), true } } } };
}

// 在模型上为井声明一个井支键；bindSource 时把它确认绑定到该井第 sourceIndex 个来源的 "file" 成员。
bool declareBore( ClusterFixture &fix, const QString &wellName, const QString &key, bool bindSource, int sourceIndex,
                  QString *why )
{
  const CatalogEntity well = [&]() {
    for( const CatalogEntity &entity : fix.catalog.storedEntities( QStringLiteral( "well" ) ) )
      if( entity.name == wellName )
        return entity;
    return CatalogEntity{};
  }();
  const qlonglong wellId = well.extra.value( QStringLiteral( "areaModelWellId" ) ).toLongLong();
  paleo::data::DataService sdk;
  std::string whyStd;
  if( wellId <= 0 || !sdk.openProject( paleo::area_model::directory( fix.project ).toStdString(), whyStd ) )
  {
    *why = QStringLiteral( "well/model unavailable: " ) + QString::fromStdString( whyStd );
    return false;
  }
  paleo::data::WellboreDeclaration declaration;
  declaration.wellbore = { { wellId, key.toStdString() }, "declared bore" };
  if( bindSource )
  {
    std::vector<paleo::data::DataEntry> curves;
    if( !sdk.listData( "curves", wellId, curves, whyStd ) || curves.empty() )
    {
      *why = QString::fromStdString( whyStd );
      return false;
    }
    std::vector<long long> sources;
    for( const paleo::data::DataEntry &c : curves )
      if( std::find( sources.begin(), sources.end(), c.sourceId ) == sources.end() )
        sources.push_back( c.sourceId );
    if( sourceIndex >= int( sources.size() ) )
    {
      *why = QStringLiteral( "source index out of range" );
      return false;
    }
    declaration.source = paleo::data::SourceWellboreKey{ sources[size_t( sourceIndex )], "file" };
  }
  const bool ok = sdk.registerWellbore( declaration, whyStd );
  sdk.closeProject();
  if( !ok )
  {
    *why = QString::fromStdString( whyStd );
    return false;
  }
  return registerAreaWells( fix.catalog, why ) && registerAreaSources( fix.catalog, why );
}

QJsonObject withWellboreKey( QJsonObject inputRef, const QString &key )
{
  if( key.isEmpty() )
    inputRef.remove( QStringLiteral( "wellbore_key" ) );
  else
    inputRef.insert( QStringLiteral( "wellbore_key" ), key );
  return inputRef;
}

// 从持久日志取 prepare 记录的冻结计划（只读）。
bool planOfRecord( const QString &projectDir, const QString &operationId, WellClusterPlan *plan, QString *code )
{
  paleo::capability::OperationLog log( projectDir + QStringLiteral( "/.paleo/capability-ops" ), projectDir, {} );
  const auto found = log.lookupRecordById( operationId );
  if( found.code != QLatin1String( "found" ) )
  {
    *code = found.code;
    return false;
  }
  return WellClusterPlan::fromJson( found.record.frozenRequest.value( QStringLiteral( "plan" ) ).toObject(), plan, code );
}

// 记录 manifest 中某端口的工程相对路径（测试直读私有文件做篡改/比对）。
QString artifactRelativePath( const QString &projectDir, const QString &operationId, const QString &portId )
{
  paleo::capability::OperationLog log( projectDir + QStringLiteral( "/.paleo/capability-ops" ), projectDir, {} );
  const auto found = log.lookupRecordById( operationId );
  if( found.code != QLatin1String( "found" ) )
    return {};
  for( const QJsonValue &v : found.record.artifactManifest.value( QStringLiteral( "ports" ) ).toArray() )
    if( v.toObject().value( QStringLiteral( "portId" ) ).toString() == portId )
      return v.toObject().value( QStringLiteral( "path" ) ).toString();
  return {};
}

} // namespace

class TestM1ClusterInputs : public QObject
{
  Q_OBJECT

private slots:
  void realLasPrepareFreezesRowsMasksAndContentAddressedSnapshot()
  {
    ClusterFixture fix;
    QVERIFY2( fix.initProject(), qPrintable( fix.error ) );
    // 21 行；GR 首行 NULL、RHOB 第 10 行 NULL、DT 末行 NULL → 有效行 18。
    QVector<double> depths, gr, rhob, dt;
    for( int i = 0; i < 21; ++i )
    {
      depths.append( 1000.0 + i );
      gr.append( i == 0 ? std::numeric_limits<double>::quiet_NaN() : 60.0 + ( i % 4 ) );
      rhob.append( i == 10 ? std::numeric_limits<double>::quiet_NaN() : 2.4 - ( i % 2 ) * 0.05 );
      dt.append( i == 20 ? std::numeric_limits<double>::quiet_NaN() : 300.0 - ( i % 3 ) );
    }
    const QString lasPath = fix.temp.filePath( QStringLiteral( "w1.las" ) );
    QVERIFY2( fix.importLasWithOptionalRef( QStringLiteral( "w1.las" ), QStringLiteral( "W1" ), QStringLiteral( "M" ), QStringLiteral( "KB" ),
                                            QStringLiteral( "KB" ), depths,
                                            { { QStringLiteral( "GR" ), { QStringLiteral( "GAPI" ), gr } },
                                              { QStringLiteral( "RHOB" ), { QStringLiteral( "G/CC" ), rhob } },
                                              { QStringLiteral( "DT" ), { QStringLiteral( "US/M" ), dt } } } ),
              qPrintable( fix.error ) );
    const QJsonObject wellRef = fix.queryWellRef( QStringLiteral( "W1" ) );
    QVERIFY( !wellRef.isEmpty() );
    const auto curves = fix.queryCurveRefs( wellRef );
    QCOMPARE( curves.size(), 3 );
    const QJsonArray features{ feature( 0, QStringLiteral( "GR" ), curves.value( QStringLiteral( "GR" ) ), 0, 21 ),
                               feature( 1, QStringLiteral( "RHOB" ), curves.value( QStringLiteral( "RHOB" ) ), 0, 21 ),
                               feature( 2, QStringLiteral( "DT" ), curves.value( QStringLiteral( "DT" ) ), 0, 21 ) };
    const ToolResult prep = fix.runTool( QStringLiteral( "paleo.well_cluster" ), fitArgs( wellRef, features, QStringLiteral( "prep-las" ) ) );
    QVERIFY2( prep.ok, qPrintable( prep.raw ) );
    const QString prepId = prep.json.value( QStringLiteral( "operationId" ) ).toString();
    QCOMPARE( prep.json.value( QStringLiteral( "execution" ) ).toString(), QStringLiteral( "prepared" ) );
    const QJsonObject frozen = prep.json.value( QStringLiteral( "frozen" ) ).toObject();
    QCOMPARE( frozen.value( QStringLiteral( "rows" ) ).toInt(), 21 );
    QCOMPARE( frozen.value( QStringLiteral( "valid_rows" ) ).toInt(), 18 );
    QCOMPARE( frozen.value( QStringLiteral( "mode" ) ).toString(), QStringLiteral( "fit" ) );
    QCOMPARE( frozen.value( QStringLiteral( "features" ) ).toArray().size(), 3 );
    QCOMPARE( frozen.value( QStringLiteral( "features" ) ).toArray().at( 1 ).toObject().value( QStringLiteral( "curve_name" ) ).toString(),
              QStringLiteral( "RHOB" ) );
    QVERIFY( !frozen.contains( QStringLiteral( "snapshot_path" ) ) ); // 路径不回给模型
    const QString snapSha = frozen.value( QStringLiteral( "snapshot_sha256" ) ).toString();
    QCOMPARE( snapSha.size(), 64 );

    // 从持久日志取计划并只读解码快照：逐行核对掩码、MD、原值与特征计数。
    WellClusterPlan plan;
    QString code;
        QVERIFY2( planOfRecord( fix.project, prepId, &plan, &code ), qPrintable( code ) );
    QVERIFY( plan.materialized );
    QCOMPARE( plan.rows, 21 );
    QCOMPARE( plan.validRows, 18 );
    QCOMPARE( plan.mdReference, QStringLiteral( "KB" ) );
    QCOMPARE( plan.parentVersionIds().size(), 1 );
    QCOMPARE( plan.features.at( 0 ).missingCount, qint64( 1 ) );
    QCOMPARE( plan.features.at( 1 ).missingCount, qint64( 1 ) );
    QCOMPARE( plan.features.at( 2 ).missingCount, qint64( 1 ) );
    FrozenClusterSnapshot snap;
    QCOMPARE( readWellClusterSnapshot( fix.project, plan, &snap ), QString() );
    QCOMPARE( snap.rows(), 21 );
    QCOMPARE( snap.features(), 3 );
    for( int i = 0; i < 21; ++i )
    {
      QCOMPARE( snap.valid[size_t( i )], quint8( i == 0 || i == 10 || i == 20 ? 0 : 1 ) );
      QCOMPARE( snap.mdM[size_t( i )], 1000.0 + i );
      QCOMPARE( rowIsValid( snap, i ), snap.valid[size_t( i )] != 0 );
    }
    QCOMPARE( snap.values[0][5], gr.at( 5 ) );
    QCOMPARE( snap.values[1][15], rhob.at( 15 ) );
    QCOMPARE( snap.values[2][7], dt.at( 7 ) );
    const CompactMatrix compact = compactValidRows( snap );
    QCOMPARE( compact.matrix.rows(), size_t( 18 ) );
    QCOMPARE( compact.sourceRow[0], quint64( 1 ) ); // 原始行 0 无效 → compact 首行来自原始行 1
    QCOMPARE( compact.sourceRow[9], quint64( 11 ) );
    QCOMPARE( compact.sourceRow[17], quint64( 19 ) );
    // 内容寻址快照位于受管命名空间；字节与摘要一致。
    const QString snapPath = QDir( fix.project ).filePath( plan.snapshotPath );
    QCOMPARE( plan.snapshotPath, QStringLiteral( ".paleo/capability-ops/well-cluster-snapshots/" ) + snapSha + QStringLiteral( "/snapshot.bin" ) );
    QFile snapFile( snapPath );
    QVERIFY( snapFile.open( QIODevice::ReadOnly ) );
    const QByteArray snapBytes = snapFile.readAll();
    QCOMPARE( snapBytes.size(), qsizetype( plan.snapshotBytes ) );
    QCOMPARE( QString::fromLatin1( QCryptographicHash::hash( snapBytes, QCryptographicHash::Sha256 ).toHex() ), snapSha );
    QVERIFY( snap.modelBytes.isEmpty() );
    snapFile.close();
    // 篡改快照字节即 corrupt；删掉即 missing。
    QVERIFY( QFile::remove( lasPath ) ); // 源 LAS 离线不影响只读解码
    QCOMPARE( verifyWellClusterSnapshot( fix.project, plan ), QString() );
    {
      QFile f( snapPath );
      QVERIFY( f.open( QIODevice::ReadWrite ) );
      QByteArray b = f.readAll();
      b[40] = char( b[40] ^ 0x55 );
      f.seek( 0 );
      f.write( b );
    }
    QCOMPARE( verifyWellClusterSnapshot( fix.project, plan ), QStringLiteral( "cluster_snapshot_corrupt" ) );
    QVERIFY( QFile::remove( snapPath ) );
    QCOMPARE( readWellClusterSnapshot( fix.project, plan, &snap ), QStringLiteral( "cluster_snapshot_missing" ) );
  }

  void depthUnitConversionAndPointwiseAxisGates()
  {
    ClusterFixture fix;
    QVERIFY2( fix.initProject(), qPrintable( fix.error ) );
    // 井 A：深度 ft（起算面 KB）；prepare 后 MD 换算到 m（×0.3048），特征值不换算。
    std::vector<double> depthsFt{ 3280.84, 3284.12, 3287.40, 3290.68, 3293.96 };
    std::vector<double> gr{ 60, 62, 61, 90, 95 };
    std::vector<double> rhob{ 2.5, 2.49, 2.51, 2.3, 2.28 };
    QVERIFY2( fix.importTypedDataset( QStringLiteral( "ft.txt" ), QStringLiteral( "WA" ), depthInfo( "ft", "KB" ),
                                      { makeCurve( "GR", "gAPI", depthsFt, gr ), makeCurve( "RHOB", "g/cc", depthsFt, rhob ) } ),
              qPrintable( fix.error ) );
    const QJsonObject wellA = fix.queryWellRef( QStringLiteral( "WA" ) );
    const auto curvesA = fix.queryCurveRefs( wellA );
    QCOMPARE( curvesA.size(), 2 );
    QCOMPARE( curvesA.value( QStringLiteral( "GR" ) ).value( QStringLiteral( "depth_unit" ) ).toString().toLower(), QStringLiteral( "ft" ) );
    const QJsonArray ok{ feature( 0, QStringLiteral( "GR" ), curvesA.value( QStringLiteral( "GR" ) ), 0, 5 ),
                         feature( 1, QStringLiteral( "RHOB" ), curvesA.value( QStringLiteral( "RHOB" ) ), 0, 5 ) };
    const ToolResult prep = fix.runTool( QStringLiteral( "paleo.well_cluster" ), fitArgs( wellA, ok, QStringLiteral( "prep-ft" ) ) );
    QVERIFY2( prep.ok, qPrintable( prep.raw ) );
    WellClusterPlan plan;
    QString code;
        QVERIFY2( planOfRecord( fix.project, prep.json.value( QStringLiteral( "operationId" ) ).toString(), &plan, &code ), qPrintable( code ) );
    QCOMPARE( plan.validRows, 5 );
    QCOMPARE( plan.features.at( 0 ).unit, QStringLiteral( "gAPI" ) ); // 声明单位原样冻结
    QVERIFY( std::abs( plan.features.at( 0 ).depthScaleToM - 0.3048 ) < 1e-12 );
    QVERIFY( std::abs( plan.firstMdM - 3280.84 * 0.3048 ) < 1e-9 );
    QVERIFY( std::abs( plan.lastMdM - 3293.96 * 0.3048 ) < 1e-9 );
    QVERIFY( std::abs( plan.minStepM - 3.28 * 0.3048 ) < 1e-9 );
    FrozenClusterSnapshot snap;
    QCOMPARE( readWellClusterSnapshot( fix.project, plan, &snap ), QString() );
    QCOMPARE( snap.values[0][3], 90.0 );

    // 井 B：同井两来源，GR 的轴与 RHOB 逐点不同（第 3 行偏 0.5 m）→ cluster_axis_mismatch。
    std::vector<double> d1{ 1000, 1001, 1002, 1003, 1004 };
    std::vector<double> d2{ 1000, 1001, 1002.5, 1003, 1004 };
    QVERIFY2( fix.importTypedDataset( QStringLiteral( "axis.txt" ), QStringLiteral( "WB" ), depthInfo( "m", "KB" ),
                                      { makeCurve( "GR", "gAPI", d1, gr ), makeCurve( "RHOB", "g/cc", d2, rhob ) } ),
              qPrintable( fix.error ) );
    const QJsonObject wellB = fix.queryWellRef( QStringLiteral( "WB" ) );
    const auto curvesB = fix.queryCurveRefs( wellB );
    QCOMPARE( curvesB.size(), 2 );
    const QJsonArray mismatch{ feature( 0, QStringLiteral( "GR" ), curvesB.value( QStringLiteral( "GR" ) ), 0, 5 ),
                               feature( 1, QStringLiteral( "RHOB" ), curvesB.value( QStringLiteral( "RHOB" ) ), 0, 5 ) };
    QCOMPARE( fix.runTool( QStringLiteral( "paleo.well_cluster" ), fitArgs( wellB, mismatch, QStringLiteral( "prep-axis" ) ) ).code(),
              QStringLiteral( "cluster_axis_mismatch" ) );
    // 混井：井 B 的 RHOB 与井 A 的 well_ref → cluster_well_mismatch（解码期）。
    const QJsonArray mixed{ feature( 0, QStringLiteral( "GR" ), curvesA.value( QStringLiteral( "GR" ) ), 0, 5 ),
                            feature( 1, QStringLiteral( "RHOB" ), curvesB.value( QStringLiteral( "RHOB" ) ), 0, 5 ) };
    QCOMPARE( fix.runTool( QStringLiteral( "paleo.well_cluster" ), fitArgs( wellA, mixed, QStringLiteral( "prep-mixed" ) ) ).code(),
              QStringLiteral( "cluster_well_mismatch" ) );
    // 显式窗口：first_sample/sample_count 不默认取全曲线；越界明确拒绝。
    // 导入井 B 后模型头已变：旧 well_ref 被拒（model_revision_changed），须用刷新后的公开 refs。
    const QJsonArray staleWindow{ feature( 0, QStringLiteral( "GR" ), curvesA.value( QStringLiteral( "GR" ) ), 1, 3 ),
                                  feature( 1, QStringLiteral( "RHOB" ), curvesA.value( QStringLiteral( "RHOB" ) ), 1, 3 ) };
    QCOMPARE( fix.runTool( QStringLiteral( "paleo.well_cluster" ), fitArgs( wellA, staleWindow, QStringLiteral( "prep-stale" ) ) ).code(),
              QStringLiteral( "model_revision_changed" ) );
    const QJsonObject wellA2 = fix.queryWellRef( QStringLiteral( "WA" ) );
    const auto curvesA2 = fix.queryCurveRefs( wellA2 );
    const QJsonArray window{ feature( 0, QStringLiteral( "GR" ), curvesA2.value( QStringLiteral( "GR" ) ), 1, 3 ),
                             feature( 1, QStringLiteral( "RHOB" ), curvesA2.value( QStringLiteral( "RHOB" ) ), 1, 3 ) };
    const ToolResult windowPrep = fix.runTool( QStringLiteral( "paleo.well_cluster" ), fitArgs( wellA2, window, QStringLiteral( "prep-win" ) ) );
    QVERIFY2( windowPrep.ok, qPrintable( windowPrep.raw ) );
    QCOMPARE( windowPrep.json.value( QStringLiteral( "frozen" ) ).toObject().value( QStringLiteral( "rows" ) ).toInt(), 3 );
    QVERIFY2( planOfRecord( fix.project, windowPrep.json.value( QStringLiteral( "operationId" ) ).toString(), &plan, &code ), qPrintable( code ) );
    QVERIFY( std::abs( plan.firstMdM - 3284.12 * 0.3048 ) < 1e-9 );
    const QJsonArray beyond{ feature( 0, QStringLiteral( "GR" ), curvesA2.value( QStringLiteral( "GR" ) ), 3, 3 ),
                             feature( 1, QStringLiteral( "RHOB" ), curvesA2.value( QStringLiteral( "RHOB" ) ), 3, 3 ) };
    QCOMPARE( fix.runTool( QStringLiteral( "paleo.well_cluster" ), fitArgs( wellA2, beyond, QStringLiteral( "prep-beyond" ) ) ).code(),
              QStringLiteral( "cluster_window_out_of_range" ) );
  }

  void semanticQualityNameUnitRevisionAndNoValidRowsGates()
  {
    ClusterFixture fix;
    QVERIFY2( fix.initProject(), qPrintable( fix.error ) );
    const std::vector<double> d{ 1000, 1001, 1002, 1003, 1004, 1005 };
    const std::vector<double> good{ 60, 62, 61, 90, 95, 70 };
    const std::vector<double> den{ 2.5, 2.49, 2.51, 2.3, 2.28, 2.4 };
    std::vector<double> allNull( 6, -999.25 );
    std::vector<double> withNan{ 60, std::numeric_limits<double>::quiet_NaN(), 61, 90, 95, 70 };
    std::vector<double> withInf{ 60, 62, std::numeric_limits<double>::infinity(), 90, 95, 70 };
    QVERIFY2( fix.importTypedDataset(
                  QStringLiteral( "gates.txt" ), QStringLiteral( "WG" ), depthInfo( "m", "KB" ),
                  { makeCurve( "GR", "gAPI", d, good ), makeCurve( "RHOB", "g/cc", d, den ), makeCurve( "GR_QUAL", "gAPI", d, good, { 0U, 0U, 8U, 0U, 0U, 0U } ),
                    makeCurve( "GR_NULL", "gAPI", d, allNull ), makeCurve( "GR_NAN", "gAPI", d, withNan ), makeCurve( "GR_INF", "gAPI", d, withInf ),
                    makeCurve( "GR_FLAG", "gAPI", d, good, { 0U, 2U, 4U, 6U, 0U, 1U } ), makeCurve( "NOSPACE", "g/cc", d, den ) } ),
              qPrintable( fix.error ) );
    // 未声明 MD 起算面的井：well_curves 不给 input_ref（metadataReady=false），无法构造请求。
    QVERIFY2( fix.importTypedDataset( QStringLiteral( "noref.txt" ), QStringLiteral( "WN" ), paleo::data::DepthInfo{},
                                      { makeCurve( "GR", "gAPI", d, good ), makeCurve( "RHOB", "g/cc", d, den ) } ),
              qPrintable( fix.error ) );
    QVERIFY( fix.queryCurveRefs( fix.queryWellRef( QStringLiteral( "WN" ) ) ).isEmpty() );

    const QJsonObject well = fix.queryWellRef( QStringLiteral( "WG" ) );
    const auto curves = fix.queryCurveRefs( well );
    QCOMPARE( curves.size(), 8 );
    const auto tryPrep = [&]( const QString &reqId, const QJsonArray &features ) {
      return fix.runTool( QStringLiteral( "paleo.well_cluster" ), fitArgs( well, features, reqId ) );
    };
    QVERIFY2( tryPrep( "g-ok", QJsonArray{ feature( 0, "GR", curves.value( "GR" ), 0, 6 ), feature( 1, "RHOB", curves.value( "RHOB" ), 0, 6 ) } ).ok,
              "baseline prepare must succeed" );
    // 未知质量位（bit 3）整请求拒绝；源 NULL/NaN/Inf 使该行退出矩阵；阈值异常/人工编辑标记只记录不删行。
    QCOMPARE( tryPrep( "g-qual", QJsonArray{ feature( 0, "GR_QUAL", curves.value( "GR_QUAL" ), 0, 6 ), feature( 1, "RHOB", curves.value( "RHOB" ), 0, 6 ) } ).code(),
              QStringLiteral( "cluster_quality_unknown" ) );
    const ToolResult flagPrep = tryPrep( "g-flag", QJsonArray{ feature( 0, "GR_FLAG", curves.value( "GR_FLAG" ), 0, 6 ), feature( 1, "RHOB", curves.value( "RHOB" ), 0, 6 ) } );
    QVERIFY2( flagPrep.ok, qPrintable( flagPrep.raw ) );
    WellClusterPlan plan;
    QString code;
        QVERIFY2( planOfRecord( fix.project, flagPrep.json.value( QStringLiteral( "operationId" ) ).toString(), &plan, &code ), qPrintable( code ) );
    QCOMPARE( plan.validRows, 5 ); // 行 5 源 NULL（quality bit0）
    QCOMPARE( plan.features.at( 0 ).missingCount, qint64( 1 ) );
    QCOMPARE( plan.features.at( 0 ).outOfRangeCount, qint64( 2 ) ); // 行 1、3 带 bit1
    QCOMPARE( plan.features.at( 0 ).editedCount, qint64( 2 ) );      // 行 2、3 带 bit2
    QCOMPARE( plan.features.at( 1 ).outOfRangeCount, qint64( 0 ) );
    FrozenClusterSnapshot snap;
    QCOMPARE( readWellClusterSnapshot( fix.project, plan, &snap ), QString() );
    QCOMPARE( snap.valid[4], quint8( 1 ) ); // 人工编辑行仍参与（标记只记录）
    QCOMPARE( snap.valid[5], quint8( 0 ) );
    for( const QString &name : { QStringLiteral( "GR_NULL" ), QStringLiteral( "GR_NAN" ), QStringLiteral( "GR_INF" ) } )
    {
      const ToolResult r = tryPrep( "g-" + name, QJsonArray{ feature( 0, name, curves.value( name ), 0, 6 ), feature( 1, "RHOB", curves.value( "RHOB" ), 0, 6 ) } );
      if( name == QLatin1String( "GR_NULL" ) )
      {
        QVERIFY( !r.ok );
        QCOMPARE( r.code(), QStringLiteral( "cluster_no_valid_rows" ) );
      }
      else
      {
        QVERIFY2( r.ok, qPrintable( r.raw ) );
        QCOMPARE( r.json.value( QStringLiteral( "frozen" ) ).toObject().value( QStringLiteral( "valid_rows" ) ).toInt(), 5 );
      }
    }
    // 曲线名/单位/修订不符：名称是兼容验证不是按名找源；声明单位改变即语义变化。
    QCOMPARE( tryPrep( "g-name", QJsonArray{ feature( 0, "GRX", curves.value( "GR" ), 0, 6 ), feature( 1, "RHOB", curves.value( "RHOB" ), 0, 6 ) } ).code(),
              QStringLiteral( "cluster_curve_mismatch" ) );
    {
      QJsonObject ref = curves.value( "GR" );
      ref.insert( QStringLiteral( "unit" ), QStringLiteral( "API" ) );
      QCOMPARE( tryPrep( "g-unit", QJsonArray{ feature( 0, "GR", ref, 0, 6 ), feature( 1, "RHOB", curves.value( "RHOB" ), 0, 6 ) } ).code(),
                QStringLiteral( "cluster_semantics_changed" ) );
      ref = curves.value( "GR" );
      ref.insert( QStringLiteral( "file_revision_id" ), QString( 64, '0' ) );
      QVERIFY( tryPrep( "g-rev", QJsonArray{ feature( 0, "GR", ref, 0, 6 ), feature( 1, "RHOB", curves.value( "RHOB" ), 0, 6 ) } ).code() !=
               QString() );
      ref = curves.value( "GR" );
      ref.insert( QStringLiteral( "source_version_id" ), QStringLiteral( "ver-missing" ) );
      QCOMPARE( tryPrep( "g-ver", QJsonArray{ feature( 0, "GR", ref, 0, 6 ), feature( 1, "RHOB", curves.value( "RHOB" ), 0, 6 ) } ).code(),
                QStringLiteral( "input_version_missing" ) );
      ref = curves.value( "GR" );
      ref.insert( QStringLiteral( "depth_reference" ), QStringLiteral( "?" ) );
      QCOMPARE( tryPrep( "g-dref", QJsonArray{ feature( 0, "GR", ref, 0, 6 ), feature( 1, "RHOB", curves.value( "RHOB" ), 0, 6 ) } ).code(),
                QStringLiteral( "cluster_depth_reference_required" ) );
    }
    // 预算门：账本限额低于 prepare 预留即拒绝，且不留租约。
    const qint64 prevLimit = paleo::capability::ProcessBudgetLedger::instance().limit();
    paleo::capability::ProcessBudgetLedger::instance().setLimit( 4096 );
    const ToolResult budgetFail = tryPrep( "g-budget", QJsonArray{ feature( 0, "GR", curves.value( "GR" ), 0, 6 ), feature( 1, "RHOB", curves.value( "RHOB" ), 0, 6 ) } );
    paleo::capability::ProcessBudgetLedger::instance().setLimit( prevLimit );
    QVERIFY( !budgetFail.ok );
    QCOMPARE( budgetFail.code(), QStringLiteral( "budget_exceeded" ) );
    QCOMPARE( paleo::capability::ProcessBudgetLedger::instance().reserved(), qint64( 0 ) );
    // 超工作量乘积预拒（最大窗×最大 K×最大迭代）：用 65536 行 GMM k=32 it=200。
    QVERIFY( !estimateComputeResources( kMaxWindowRows, kMaxWindowRows, 8, kMaxK, kMaxIterations, true, false ).ok );
  }

  void applyPrepareResolvesAuthenticatedFitModelOnly()
  {
    ClusterFixture fix;
    QVERIFY2( fix.initProject(), qPrintable( fix.error ) );
    QVector<double> depths, gr, rhob;
    twoClusterCurves( 24, &depths, &gr, &rhob );
    QVERIFY2( fix.importLasWithOptionalRef( QStringLiteral( "a.las" ), QStringLiteral( "WA" ), QStringLiteral( "M" ), QStringLiteral( "KB" ), QStringLiteral( "KB" ), depths,
                                            { { QStringLiteral( "GR" ), { QStringLiteral( "GAPI" ), gr } }, { QStringLiteral( "RHOB" ), { QStringLiteral( "G/CC" ), rhob } } } ),
              qPrintable( fix.error ) );
    QVector<double> depthsB, grB, rhobB;
    twoClusterCurves( 30, &depthsB, &grB, &rhobB );
    for( double &d : depthsB )
      d += 500.0; // 新井不同 MD 范围
    QVERIFY2( fix.importLasWithOptionalRef( QStringLiteral( "b.las" ), QStringLiteral( "WB" ), QStringLiteral( "FT" ), QStringLiteral( "GL" ), QStringLiteral( "GL" ), depthsB,
                                            { { QStringLiteral( "GR" ), { QStringLiteral( "GAPI" ), grB } }, { QStringLiteral( "RHOB" ), { QStringLiteral( "G/CC" ), rhobB } } } ),
              qPrintable( fix.error ) );
    const QJsonObject wellA = fix.queryWellRef( QStringLiteral( "WA" ) );
    const auto curvesA = fix.queryCurveRefs( wellA );
    const QJsonObject wellB = fix.queryWellRef( QStringLiteral( "WB" ) );
    const auto curvesB = fix.queryCurveRefs( wellB );
    QCOMPARE( curvesB.size(), 2 );
    const ToolResult prepA = fix.runTool( QStringLiteral( "paleo.well_cluster" ),
                                          fitPrepareArgs( wellA, { "GR", "RHOB" }, curvesA, 0, 24, QStringLiteral( "fit-p" ) ) );
    QVERIFY2( prepA.ok, qPrintable( prepA.raw ) );
    const ToolResult compA = fix.runTool( QStringLiteral( "paleo.well_cluster" ),
                                          inheritArgs( QStringLiteral( "fit-c" ), QStringLiteral( "compute-only" ), prepA.json.value( QStringLiteral( "operationId" ) ).toString() ) );
    QVERIFY2( compA.ok, qPrintable( compA.raw ) );
    const QString fitId = compA.json.value( QStringLiteral( "operationId" ) ).toString();
    const QJsonObject modelRef = compA.json.value( QStringLiteral( "model_ref" ) ).toObject();
    QCOMPARE( modelRef.value( QStringLiteral( "operation_id" ) ).toString(), fitId );
    QCOMPARE( modelRef.value( QStringLiteral( "port_id" ) ).toString(), QStringLiteral( "MODEL" ) );

    // 正常 APPLY prepare：新井（不同 MD 范围/起算面/深度单位）不被无因拒绝；模型字节复制进 APPLY 自己的快照。
    const ToolResult applyPrep = fix.runTool( QStringLiteral( "paleo.well_cluster" ),
                                              applyPrepareArgs( wellB, { "GR", "RHOB" }, curvesB, 0, 30, modelRef, QStringLiteral( "apply-p" ) ) );
    QVERIFY2( applyPrep.ok, qPrintable( applyPrep.raw ) );
    WellClusterPlan apply;
    QString code;
        QVERIFY2( planOfRecord( fix.project, applyPrep.json.value( QStringLiteral( "operationId" ) ).toString(), &apply, &code ), qPrintable( code ) );
    QCOMPARE( apply.mode, QStringLiteral( "apply" ) );
    QCOMPARE( apply.sourceModel.fitOperationId, fitId );
    QVERIFY( apply.sourceModel.publishedModelVersionId.isEmpty() ); // FIT 未发布：模型来源只是 operation evidence
    QCOMPARE( apply.parentVersionIds().size(), 1 );
    QVERIFY( std::abs( apply.firstMdM - depthsB.first() * 0.3048 ) < 1e-9 );
    FrozenClusterSnapshot snap;
    QCOMPARE( readWellClusterSnapshot( fix.project, apply, &snap ), QString() );
    QCOMPARE( QString::fromLatin1( QCryptographicHash::hash( snap.modelBytes, QCryptographicHash::Sha256 ).toHex() ), modelRef.value( QStringLiteral( "sha256" ) ).toString() );

    const auto tryApply = [&]( const QJsonObject &ref, const QString &reqId ) {
      return fix.runTool( QStringLiteral( "paleo.well_cluster" ), applyPrepareArgs( wellB, { "GR", "RHOB" }, curvesB, 0, 30, ref, reqId ) );
    };
    // 篡改摘要/字节数 → 不匹配；不存在/不可用的记录 → untrusted；指向 prepare 记录 → source_result_unavailable。
    QJsonObject bad = modelRef;
    bad.insert( QStringLiteral( "sha256" ), QString( 64, '0' ) );
    QCOMPARE( tryApply( bad, "apply-bad-sha" ).code(), QStringLiteral( "cluster_model_mismatch" ) );
    bad = modelRef;
    bad.insert( QStringLiteral( "byte_size" ), QStringLiteral( "4096" ) );
    QCOMPARE( tryApply( bad, "apply-bad-size" ).code(), QStringLiteral( "cluster_model_mismatch" ) );
    bad = modelRef;
    bad.insert( QStringLiteral( "operation_id" ), QStringLiteral( "op-nonexistent" ) );
    QCOMPARE( tryApply( bad, "apply-missing" ).code(), QStringLiteral( "untrusted_result_ref" ) );
    bad = modelRef;
    bad.insert( QStringLiteral( "operation_id" ), prepA.json.value( QStringLiteral( "operationId" ) ).toString() );
    QCOMPARE( tryApply( bad, "apply-prepare-record" ).code(), QStringLiteral( "source_result_unavailable" ) );
    // 篡改磁盘上的 FIT model.json（认证读全文 SHA 失配）→ 拒绝；恢复字节后再次可用。
    const QString modelPath = QDir( fix.project ).filePath( artifactRelativePath( fix.project, fitId, QStringLiteral( "MODEL" ) ) );
    QVERIFY2( !modelPath.isEmpty(), "MODEL artifact path missing from manifest" );
    QFile modelFile( modelPath );
    QVERIFY( modelFile.open( QIODevice::ReadOnly ) );
    const QByteArray original = modelFile.readAll();
    modelFile.close();
    QCOMPARE( QString::fromLatin1( QCryptographicHash::hash( original, QCryptographicHash::Sha256 ).toHex() ), modelRef.value( QStringLiteral( "sha256" ) ).toString() );
    {
      QFile f( modelPath );
      QVERIFY( f.open( QIODevice::ReadWrite ) );
      QByteArray b = f.readAll();
      b[30] = char( b[30] ^ 0x01 );
      f.seek( 0 );
      f.write( b );
    }
    QVERIFY( tryApply( modelRef, "apply-tampered" ).code() != QString() );
    {
      QFile f( modelPath );
      QVERIFY( f.open( QIODevice::WriteOnly | QIODevice::Truncate ) );
      f.write( original );
    }
    QVERIFY2( tryApply( modelRef, "apply-restored" ).ok, qPrintable( fix.error ) );
    // 特征合同：调换 slot、单位不符、processed 改变 → 拒绝（按 slot 核对，不按名猜）。
    const ToolResult swapped = fix.runTool( QStringLiteral( "paleo.well_cluster" ),
                                            applyPrepareArgs( wellB, { "RHOB", "GR" }, curvesB, 0, 30, modelRef, QStringLiteral( "apply-swapped" ) ) );
    QVERIFY( !swapped.ok );
    QCOMPARE( swapped.code(), QStringLiteral( "cluster_feature_contract_mismatch" ) );
    QJsonObject refUnit = curvesB.value( QStringLiteral( "GR" ) );
    refUnit.insert( QStringLiteral( "unit" ), QStringLiteral( "API" ) );
    QJsonObject args = applyPrepareArgs( wellB, { "GR", "RHOB" }, curvesB, 0, 30, modelRef, QStringLiteral( "apply-unit" ) );
    {
      QJsonObject inputs = args.value( QStringLiteral( "inputs" ) ).toObject();
      QJsonArray feats = inputs.value( QStringLiteral( "features" ) ).toArray();
      QJsonObject f0 = feats.at( 0 ).toObject();
      QJsonObject w = f0.value( QStringLiteral( "window" ) ).toObject();
      w.insert( QStringLiteral( "input_ref" ), refUnit );
      f0.insert( QStringLiteral( "window" ), w );
      feats.replace( 0, f0 );
      inputs.insert( QStringLiteral( "features" ), feats );
      args.insert( QStringLiteral( "inputs" ), inputs );
    }
    QVERIFY( !fix.runTool( QStringLiteral( "paleo.well_cluster" ), args ).ok );
    args = applyPrepareArgs( wellB, { "GR", "RHOB" }, curvesB, 0, 30, modelRef, QStringLiteral( "apply-processed" ) );
    {
      QJsonObject inputs = args.value( QStringLiteral( "inputs" ) ).toObject();
      inputs.insert( QStringLiteral( "processed" ), true );
      args.insert( QStringLiteral( "inputs" ), inputs );
    }
    QCOMPARE( fix.runTool( QStringLiteral( "paleo.well_cluster" ), args ).code(), QStringLiteral( "cluster_feature_contract_mismatch" ) );
    // APPLY 冒充 FIT：指向 APPLY 的 compute 记录 → cluster_model_mismatch。
    const ToolResult applyComp = fix.runTool( QStringLiteral( "paleo.well_cluster" ),
                                              inheritArgs( QStringLiteral( "apply-c" ), QStringLiteral( "compute-only" ), applyPrep.json.value( QStringLiteral( "operationId" ) ).toString() ) );
    QVERIFY2( applyComp.ok, qPrintable( applyComp.raw ) );
    QJsonObject forged = modelRef;
    forged.insert( QStringLiteral( "operation_id" ), applyComp.json.value( QStringLiteral( "operationId" ) ).toString() );
    const QJsonObject forgedRef = applyComp.json.value( QStringLiteral( "model_ref" ) ).toObject(); // APPLY 回包仍指原 FIT
    QCOMPARE( forgedRef.value( QStringLiteral( "operation_id" ) ).toString(), fitId );
    QCOMPARE( tryApply( forged, "apply-forged" ).code(), QStringLiteral( "cluster_model_mismatch" ) );
    // 另一调用方作用域无法用同一引用。
    fix.chat.toolRunner()->setResultSession( QStringLiteral( "other-session" ) );
    QVERIFY( !tryApply( modelRef, "apply-other-scope" ).ok );
    fix.chat.toolRunner()->setResultSession( QStringLiteral( "m1-test-session" ) );
    // Read 权限撤销：record 存在但无 Read → 拒绝。
    fix.allowRead = false;
    QVERIFY( !tryApply( modelRef, "apply-no-read" ).ok );
    fix.allowRead = true;
  }

  void wellboreScopedAdmissionIsConfirmedConflictAndAmbiguous()
  {
    ClusterFixture fix;
    QVERIFY2( fix.initProject(), qPrintable( fix.error ) );
    const std::vector<double> d{ 1000, 1001, 1002, 1003, 1004, 1005, 1006, 1007 };
    const std::vector<double> gr{ 60, 62, 61, 58, 90, 95, 92, 88 };
    const std::vector<double> den{ 2.5, 2.49, 2.51, 2.5, 2.3, 2.28, 2.31, 2.3 };
    // 井支路径要求真实 LAS 来源（currentWellboreLas：RAW/`.las`/well_log/当前版本），typed 数据集不满足。
    QVector<double> qd, qgr, qden;
    for( double v : d ) qd.append( v );
    for( double v : gr ) qgr.append( v );
    for( double v : den ) qden.append( v );
    QVERIFY2( fix.importLasWithOptionalRef( QStringLiteral( "wb_a.las" ), QStringLiteral( "WB" ), QStringLiteral( "M" ), QStringLiteral( "KB" ),
                                            QStringLiteral( "KB" ), qd,
                                            { { QStringLiteral( "GR" ), { QStringLiteral( "GAPI" ), qgr } },
                                              { QStringLiteral( "RHOB" ), { QStringLiteral( "G/CC" ), qden } } } ),
              qPrintable( fix.error ) );
    QString why;
    QVERIFY2( declareBore( fix, QStringLiteral( "WB" ), QStringLiteral( "bore-1" ), true, 0, &why ), qPrintable( why ) );

    // 公开查询：带 wellbore_key 的 input_ref 携带已确认键；不带键的仍是井级引用。
    QJsonObject well = fix.queryWellRef( QStringLiteral( "WB" ) );
    QHash<QString, QJsonObject> keyed = fix.queryCurveRefs( well, QStringLiteral( "bore-1" ) );
    QCOMPARE( keyed.size(), 2 );
    QCOMPARE( keyed.value( QStringLiteral( "GR" ) ).value( QStringLiteral( "wellbore_key" ) ).toString(), QStringLiteral( "bore-1" ) );
    QHash<QString, QJsonObject> unkeyed = fix.queryCurveRefs( well );
    QVERIFY( !unkeyed.value( QStringLiteral( "GR" ) ).contains( QStringLiteral( "wellbore_key" ) ) );

    // 1. 井支级请求：全部特征证明同一井支 → 受理，计划记录 wellbore 作用域。
    QJsonArray keyedFeatures{ feature( 0, "GR", keyed.value( "GR" ), 0, 8 ), feature( 1, "RHOB", keyed.value( "RHOB" ), 0, 8 ) };
    const ToolResult keyedPrep = fix.runTool( QStringLiteral( "paleo.well_cluster" ), fitArgs( well, keyedFeatures, QStringLiteral( "bore-ok" ) ) );
    QVERIFY2( keyedPrep.ok, qPrintable( keyedPrep.raw ) );
    WellClusterPlan plan;
    QString code;
    QVERIFY2( planOfRecord( fix.project, keyedPrep.json.value( QStringLiteral( "operationId" ) ).toString(), &plan, &code ), qPrintable( code ) );
    QCOMPARE( plan.wellboreScope, QStringLiteral( "wellbore" ) );
    QCOMPARE( plan.wellboreKey, QStringLiteral( "bore-1" ) );
    QVERIFY( keyedPrep.json.value( QStringLiteral( "frozen" ) ).toObject().value( QStringLiteral( "wellbore_key" ) ).toString() == QLatin1String( "bore-1" ) );

    // 2. 键与来源实际绑定的井支不符（映射与 LAS 来源当前性均通过）→ worker 侧拒绝，不自动确认。
    QJsonArray forgedKey{ feature( 0, "GR", withWellboreKey( keyed.value( "GR" ), QStringLiteral( "bore-9" ) ), 0, 8 ),
                          feature( 1, "RHOB", withWellboreKey( keyed.value( "RHOB" ), QStringLiteral( "bore-9" ) ), 0, 8 ) };
    QCOMPARE( fix.runTool( QStringLiteral( "paleo.well_cluster" ), fitArgs( well, forgedKey, QStringLiteral( "bore-forged" ) ) ).code(),
              QStringLiteral( "cluster_wellbore_unconfirmed" ) );

    // 3. 再声明一个无来源绑定的井支：井级请求在"多井支 + 已有确认键"下歧义 → 拒绝。
    QVERIFY2( declareBore( fix, QStringLiteral( "WB" ), QStringLiteral( "bore-2" ), false, 0, &why ), qPrintable( why ) );
    well = fix.queryWellRef( QStringLiteral( "WB" ) );
    unkeyed = fix.queryCurveRefs( well );
    QJsonArray wellLevel{ feature( 0, "GR", unkeyed.value( "GR" ), 0, 8 ), feature( 1, "RHOB", unkeyed.value( "RHOB" ), 0, 8 ) };
    QCOMPARE( fix.runTool( QStringLiteral( "paleo.well_cluster" ), fitArgs( well, wellLevel, QStringLiteral( "bore-ambiguous" ) ) ).code(),
              QStringLiteral( "cluster_wellbore_ambiguous" ) );
    // 井支级请求仍明确（显式键消歧）。
    keyed = fix.queryCurveRefs( well, QStringLiteral( "bore-1" ) );
    keyedFeatures = QJsonArray{ feature( 0, "GR", keyed.value( "GR" ), 0, 8 ), feature( 1, "RHOB", keyed.value( "RHOB" ), 0, 8 ) };
    QVERIFY2( fix.runTool( QStringLiteral( "paleo.well_cluster" ), fitArgs( well, keyedFeatures, QStringLiteral( "bore-ok-2" ) ) ).ok,
              qPrintable( fix.error ) );

    // 4. 第二个来源（同井、同轴、不同曲线）绑定到另一井支：井级请求混装两个已确认井支 → 冲突。
    QVERIFY2( fix.importLasWithOptionalRef( QStringLiteral( "wb_b.las" ), QStringLiteral( "WB" ), QStringLiteral( "M" ), QStringLiteral( "KB" ),
                                            QStringLiteral( "KB" ), qd,
                                            { { QStringLiteral( "DT" ), { QStringLiteral( "US/M" ), QVector<double>{ 300, 298, 301, 300, 280, 275, 278, 280 } } } } ),
              qPrintable( fix.error ) );
    QVERIFY2( declareBore( fix, QStringLiteral( "WB" ), QStringLiteral( "bore-3" ), true, 1, &why ), qPrintable( why ) );
    well = fix.queryWellRef( QStringLiteral( "WB" ) );
    unkeyed = fix.queryCurveRefs( well );
    QJsonArray mixed{ feature( 0, "GR", unkeyed.value( "GR" ), 0, 8 ), feature( 1, "DT", unkeyed.value( "DT" ), 0, 8 ) };
    QCOMPARE( fix.runTool( QStringLiteral( "paleo.well_cluster" ), fitArgs( well, mixed, QStringLiteral( "bore-conflict" ) ) ).code(),
              QStringLiteral( "cluster_wellbore_conflict" ) );
    // 同一井支内混装仍不允许（第二个来源绑定的是 bore-3，不是 bore-1）。
    QCOMPARE( fix.runTool( QStringLiteral( "paleo.well_cluster" ),
                           fitArgs( well, QJsonArray{ feature( 0, "GR", withWellboreKey( unkeyed.value( "GR" ), QStringLiteral( "bore-1" ) ), 0, 8 ),
                                                      feature( 1, "DT", withWellboreKey( unkeyed.value( "DT" ), QStringLiteral( "bore-1" ) ), 0, 8 ) },
                                  QStringLiteral( "bore-mixed-keyed" ) ) )
                 .code(),
              QStringLiteral( "cluster_wellbore_unconfirmed" ) );
  }
};

PALEO_QTEST_MAIN( TestM1ClusterInputs )
#include "tst_m1_cluster_inputs.moc"
