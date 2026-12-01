// 层：测试壳
#include <QtTest>

#include "l1_synthetic_trace_fixture.h"
#include "services/timedepthdependencies.h"

#include <QSqlDatabase>
#include <QSqlQuery>

#include <cmath>
#include <cstring>
#include <limits>

using namespace l1_fixture;
using namespace paleo::synthetic_atom;

class TestL1SyntheticInputs : public QObject
{
  Q_OBJECT

private:
  static SyntheticFixture::TypedCurve makeCurve( const std::string &name, const std::string &unit,
                                                   const std::vector<double> &depths, const std::vector<double> &vals,
                                                   const std::vector<unsigned char> &qual = {} )
  {
    SyntheticFixture::TypedCurve tc;
    tc.curve.curveName = name;
    tc.curve.curveUnit = unit;
    tc.curve.sampleValues = vals;
    tc.depths = depths;
    tc.quality = qual;
    return tc;
  }

  static paleo::data::TimeDepthTable makeTd( const std::string &name, const std::string &depthUnit,
                                             const std::string &mdRef, const std::string &timeUnit,
                                             const std::string &timeType, const std::string &timeRef,
                                             const std::string &timeSign,
                                             const std::vector<std::pair<double, double>> &pairs )
  {
    paleo::data::TimeDepthTable t;
    t.relationName = name;
    t.depthInfo = { "MD", depthUnit, mdRef, "", "" };
    t.timeUnit = timeUnit;
    t.timeType = timeType;
    t.timeReference = timeRef;
    t.timeSign = timeSign;
    for( const auto &p : pairs )
      t.depthTimePairs.push_back( { p.first, p.second, 0.0, 0.0, 0.0 } );
    return t;
  }

private slots:
  void realLasAndMdReferenceGates()
  {
    // 1. 合法路径：真实 LAS 导入 + 显式 saveLogSetDepthInfo("KB") + 已确认 TD("KB")
    SyntheticFixture okFix;
    QVERIFY2( okFix.initProject(), qPrintable( okFix.error ) );
    const QVector<double> depths{ 1000, 1500, 2000, 2500, 3000 };
    const QVector<double> acVals{ 240, 240, 200, 200, 200 };
    const QVector<double> denVals{ 2.3, 2.3, 2.5, 2.5, 2.5 };
    QVERIFY2( okFix.importLasWithOptionalRef(
                  QStringLiteral( "ok.las" ), QStringLiteral( "W1" ), QStringLiteral( "M" ),
                  QStringLiteral( "KB" ), QStringLiteral( "KB" ), depths,
                  { { QStringLiteral( "DT" ), { QStringLiteral( "US/M" ), acVals } },
                    { QStringLiteral( "RHOB" ), { QStringLiteral( "G/CC" ), denVals } } } ),
              qPrintable( okFix.error ) );
    QVERIFY2( okFix.importTypedDataset(
                  QStringLiteral( "td.txt" ), QStringLiteral( "W1" ), {}, {},
                  { makeTd( "td-kb", "m", "KB", "ms", "TWT", "SRD", "", { { 1000, 800 }, { 3000, 2400 } } ) } ),
              qPrintable( okFix.error ) );

    const QJsonObject wellRef = okFix.queryWellRef( QStringLiteral( "W1" ) );
    QVERIFY( !wellRef.isEmpty() );
    const auto curves = okFix.queryCurveRefs( wellRef );
    QVERIFY( curves.contains( QStringLiteral( "DT" ) ) );
    QVERIFY( curves.contains( QStringLiteral( "RHOB" ) ) );

    const ToolResult tdDisc =
        okFix.runTool( QStringLiteral( "paleo.synthetic_inputs" ), { { QStringLiteral( "well_ref" ), wellRef } } );
    QVERIFY2( tdDisc.ok, qPrintable( tdDisc.raw ) );
    QCOMPARE( tdDisc.json.value( QStringLiteral( "candidates" ) ).toArray().size(), 0 );
    QVERIFY( tdDisc.json.value( QStringLiteral( "missing_selection" ) ).toBool() );

    // 确认 TD 绑定
    const QString wellId = wellRef.value( QStringLiteral( "catalog_entity_id" ) ).toString();
    const qlonglong modelWellId = wellRef.value( QStringLiteral( "model_well_id" ) ).toString().toLongLong();
    paleo::data::DataService sdk;
    std::string why;
    QVERIFY( sdk.openProjectReadOnly( paleo::area_model::directory( okFix.project ).toStdString(), why ) );
    std::vector<paleo::data::DataEntry> tds;
    QVERIFY( sdk.listData( "time_depth", modelWellId, tds, why ) && tds.size() == 1 );
    sdk.closeProject();
    paleo::document::InterpretationContext ctx{ okFix.session.documentId(), QStringLiteral( "area-model" ),
                                                paleo::document::RelationPurpose::WellTie };
    QVERIFY2( okFix.confirmTdRelation( wellId, tds[0].id, QStringLiteral( "td-kb-bind" ), ctx ),
              qPrintable( okFix.error ) );

    const ToolResult tdDisc2 =
        okFix.runTool( QStringLiteral( "paleo.synthetic_inputs" ), { { QStringLiteral( "well_ref" ), wellRef } } );
    QVERIFY2( tdDisc2.ok, qPrintable( tdDisc2.raw ) );
    const QJsonArray cands = tdDisc2.json.value( QStringLiteral( "candidates" ) ).toArray();
    QCOMPARE( cands.size(), 1 );
    const QJsonObject tdRef = cands.at( 0 ).toObject().value( QStringLiteral( "td_ref" ) ).toObject();
    QVERIFY( !tdRef.isEmpty() );

    const ToolResult prep = okFix.runTool(
        QStringLiteral( "paleo.synthetic_trace" ),
        { { QStringLiteral( "client_request_id" ), QStringLiteral( "req-las-ok" ) },
          { QStringLiteral( "publish_intent" ), QStringLiteral( "prepare" ) },
          { QStringLiteral( "inputs" ),
            QJsonObject{
                { QStringLiteral( "well_ref" ), wellRef },
                { QStringLiteral( "ac" ), QJsonObject{ { QStringLiteral( "input_ref" ), curves[QStringLiteral( "DT" )] },
                                                       { QStringLiteral( "first_sample" ), 0 },
                                                       { QStringLiteral( "sample_count" ), 5 } } },
                { QStringLiteral( "den" ), QJsonObject{ { QStringLiteral( "input_ref" ), curves[QStringLiteral( "RHOB" )] },
                                                        { QStringLiteral( "first_sample" ), 0 },
                                                        { QStringLiteral( "sample_count" ), 5 } } },
                { QStringLiteral( "td_ref" ), tdRef },
                { QStringLiteral( "processed" ), true } } } } );
    QVERIFY2( prep.ok, qPrintable( prep.raw ) );
    QCOMPARE( prep.json.value( QStringLiteral( "execution" ) ).toString(), QStringLiteral( "prepared" ) );

    // 2. 拒绝对照：只有 DEPT+unit 但无显式 mdReference（well_curves 不给 input_ref）
    SyntheticFixture noRefFix;
    QVERIFY( noRefFix.initProject() );
    QVERIFY( noRefFix.importLasWithOptionalRef(
        QStringLiteral( "noref.las" ), QStringLiteral( "W2" ), QStringLiteral( "M" ), QString(), QString(), depths,
        { { QStringLiteral( "DT" ), { QStringLiteral( "US/M" ), acVals } },
          { QStringLiteral( "RHOB" ), { QStringLiteral( "G/CC" ), denVals } } } ) );
    const QJsonObject noRefWell = noRefFix.queryWellRef( QStringLiteral( "W2" ) );
    QVERIFY( noRefFix.queryCurveRefs( noRefWell ).isEmpty() );

    // 3. 拒绝对照：曲线声明 KB 而 TD 声明 GL（起算面不一致）
    QVERIFY2( okFix.importTypedDataset(
                  QStringLiteral( "td-gl.txt" ), QStringLiteral( "W1" ), {}, {},
                  { makeTd( "td-gl", "m", "GL", "ms", "TWT", "SRD", "", { { 1000, 800 }, { 3000, 2400 } } ) } ),
              qPrintable( okFix.error ) );
    QVERIFY( sdk.openProjectReadOnly( paleo::area_model::directory( okFix.project ).toStdString(), why ) );
    tds.clear();
    QVERIFY( sdk.listData( "time_depth", modelWellId, tds, why ) && tds.size() == 2 );
    sdk.closeProject();
    paleo::document::InterpretationContext ctxGl{ okFix.session.documentId(), QStringLiteral( "area-model" ),
                                                  paleo::document::RelationPurpose::Mapping };
    QVERIFY( okFix.confirmTdRelation( wellId, tds[1].id, QStringLiteral( "td-gl-bind" ), ctxGl ) );
    const QJsonObject wellRefAfterGl = okFix.queryWellRef( QStringLiteral( "W1" ) );
    const auto curvesAfterGl = okFix.queryCurveRefs( wellRefAfterGl );
    const ToolResult tdDisc3 =
        okFix.runTool( QStringLiteral( "paleo.synthetic_inputs" ), { { QStringLiteral( "well_ref" ), wellRefAfterGl } } );
    QVERIFY2( tdDisc3.ok, qPrintable( tdDisc3.raw ) );
    QCOMPARE( tdDisc3.json.value( QStringLiteral( "candidates" ) ).toArray().size(), 2 );
    QJsonObject glTdRef;
    for( const QJsonValue &v : tdDisc3.json.value( QStringLiteral( "candidates" ) ).toArray() )
    {
      if( v.toObject().value( QStringLiteral( "binding_id" ) ).toString() == QLatin1String( "td-gl-bind" ) )
        glTdRef = v.toObject().value( QStringLiteral( "td_ref" ) ).toObject();
    }
    QVERIFY( !glTdRef.isEmpty() );
    const ToolResult mismatchRef = okFix.runTool(
        QStringLiteral( "paleo.synthetic_trace" ),
        { { QStringLiteral( "client_request_id" ), QStringLiteral( "req-gl-mismatch" ) },
          { QStringLiteral( "publish_intent" ), QStringLiteral( "prepare" ) },
          { QStringLiteral( "inputs" ),
            QJsonObject{
                { QStringLiteral( "well_ref" ), wellRefAfterGl },
                { QStringLiteral( "ac" ), QJsonObject{ { QStringLiteral( "input_ref" ), curvesAfterGl[QStringLiteral( "DT" )] },
                                                       { QStringLiteral( "first_sample" ), 0 },
                                                       { QStringLiteral( "sample_count" ), 5 } } },
                { QStringLiteral( "den" ), QJsonObject{ { QStringLiteral( "input_ref" ), curvesAfterGl[QStringLiteral( "RHOB" )] },
                                                        { QStringLiteral( "first_sample" ), 0 },
                                                        { QStringLiteral( "sample_count" ), 5 } } },
                { QStringLiteral( "td_ref" ), glTdRef },
                { QStringLiteral( "processed" ), true } } } } );
    QVERIFY( !mismatchRef.ok );
    QCOMPARE( mismatchRef.code(), QStringLiteral( "synthetic_depth_reference_mismatch" ) );
  }

  void unitsAndNegatedSignEquivalence()
  {
    // 对照组（m, us/m, g/cm3, ms, TWT, ""）vs 换算组（ft, us/ft, kg/m3, s, OWT, "negated"）
    auto runCase = [&]( const QString &mdUnit, const QString &acUnit, const QString &denUnit,
                        const QString &tdMdUnit, const QString &tdTimeUnit, const QString &tdTimeType,
                        const QString &tdSign, double mdFactor, double acFactor, double denFactor,
                        double timeFactor, double signFactor ) -> std::vector<float> {
      SyntheticFixture fix;
      if( !fix.initProject() )
        return {};
      std::vector<double> mdM{ 1000, 1500, 1900, 2000, 2500, 3000 };
      std::vector<double> acM{ 240, 240, 240, 200, 200, 200 };
      std::vector<double> denM{ 2.30, 2.30, 2.30, 2.50, 2.50, 2.50 };
      std::vector<double> mdOut, acOut, denOut;
      for( size_t i = 0; i < mdM.size(); ++i )
      {
        mdOut.push_back( mdM[i] / mdFactor );
        acOut.push_back( acM[i] / acFactor );
        denOut.push_back( denM[i] / denFactor );
      }
      const std::vector<std::pair<double, double>> tdPairs{
          { 1000.0 / mdFactor, signFactor * ( 800.0 / timeFactor ) },
          { 3000.0 / mdFactor, signFactor * ( 2400.0 / timeFactor ) } };
      if( !fix.importTypedDataset(
              QStringLiteral( "unit-case.txt" ), QStringLiteral( "WU" ),
              { "MD", mdUnit.toStdString(), "KB", "", "" },
              { makeCurve( "AC", acUnit.toStdString(), mdOut, acOut ),
                makeCurve( "DEN", denUnit.toStdString(), mdOut, denOut ) },
              { makeTd( "td", tdMdUnit.toStdString(), "KB", tdTimeUnit.toStdString(), tdTimeType.toStdString(), "SRD",
                        tdSign.toStdString(), tdPairs ) } ) )
        return {};
      const QJsonObject wellRef = fix.queryWellRef( QStringLiteral( "WU" ) );
      const auto curves = fix.queryCurveRefs( wellRef );
      const QString wellId = wellRef.value( QStringLiteral( "catalog_entity_id" ) ).toString();
      const qlonglong modelWellId = wellRef.value( QStringLiteral( "model_well_id" ) ).toString().toLongLong();
      paleo::data::DataService sdk;
      std::string why;
      if( !sdk.openProjectReadOnly( paleo::area_model::directory( fix.project ).toStdString(), why ) )
        return {};
      std::vector<paleo::data::DataEntry> tds;
      if( !sdk.listData( "time_depth", modelWellId, tds, why ) || tds.empty() )
        return {};
      sdk.closeProject();
      paleo::document::InterpretationContext ctx{ fix.session.documentId(), QStringLiteral( "area-model" ),
                                                  paleo::document::RelationPurpose::WellTie };
      if( !fix.confirmTdRelation( wellId, tds[0].id, QStringLiteral( "td-u" ), ctx ) )
        return {};
      const auto disc = fix.runTool( QStringLiteral( "paleo.synthetic_inputs" ), { { QStringLiteral( "well_ref" ), wellRef } } );
      const QJsonObject tdRef = disc.json.value( QStringLiteral( "candidates" ) ).toArray().at( 0 ).toObject().value( QStringLiteral( "td_ref" ) ).toObject();
      const auto prep = fix.runTool(
          QStringLiteral( "paleo.synthetic_trace" ),
          { { QStringLiteral( "client_request_id" ), QStringLiteral( "prep-u" ) },
            { QStringLiteral( "publish_intent" ), QStringLiteral( "prepare" ) },
            { QStringLiteral( "inputs" ),
              QJsonObject{
                  { QStringLiteral( "well_ref" ), wellRef },
                  { QStringLiteral( "ac" ), QJsonObject{ { QStringLiteral( "input_ref" ), curves[QStringLiteral( "AC" )] },
                                                         { QStringLiteral( "first_sample" ), 0 },
                                                         { QStringLiteral( "sample_count" ), 6 } } },
                  { QStringLiteral( "den" ), QJsonObject{ { QStringLiteral( "input_ref" ), curves[QStringLiteral( "DEN" )] },
                                                          { QStringLiteral( "first_sample" ), 0 },
                                                          { QStringLiteral( "sample_count" ), 6 } } },
                  { QStringLiteral( "td_ref" ), tdRef },
                  { QStringLiteral( "processed" ), true } } } } );
      if( !prep.ok )
        return {};
      const auto comp = fix.runTool(
          QStringLiteral( "paleo.synthetic_trace" ),
          { { QStringLiteral( "client_request_id" ), QStringLiteral( "comp-u" ) },
            { QStringLiteral( "publish_intent" ), QStringLiteral( "compute-only" ) },
            { QStringLiteral( "inputs" ), QJsonObject{ { QStringLiteral( "source_operation_id" ), prep.json.value( QStringLiteral( "operationId" ) ).toString() } } } } );
      if( !comp.ok )
        return {};
      const auto read = fix.runTool(
          QStringLiteral( "paleo.synthetic_trace_read" ),
          { { QStringLiteral( "operation_id" ), comp.json.value( QStringLiteral( "operationId" ) ).toString() },
            { QStringLiteral( "first_sample" ), 0 },
            { QStringLiteral( "sample_count" ), 128 } } );
      if( !read.ok )
        return {};
      std::vector<float> amps;
      for( const QJsonValue &rv : read.json.value( QStringLiteral( "rows" ) ).toArray() )
        amps.push_back( float( rv.toObject().value( QStringLiteral( "amplitude" ) ).toDouble() ) );
      return amps;
    };

    const auto canonical = runCase( QStringLiteral( "m" ), QStringLiteral( "us/m" ), QStringLiteral( "g/cm3" ),
                                    QStringLiteral( "m" ), QStringLiteral( "ms" ), QStringLiteral( "TWT" ),
                                    QString(), 1.0, 1.0, 1.0, 1.0, 1.0 );
    const auto converted = runCase( QStringLiteral( "ft" ), QStringLiteral( "us/ft" ), QStringLiteral( "kg/m3" ),
                                    QStringLiteral( "ft" ), QStringLiteral( "s" ), QStringLiteral( "OWT" ),
                                    QStringLiteral( "negated" ), 0.3048, 1.0 / 0.3048, 0.001, 2000.0, -1.0 );
    QVERIFY( !canonical.empty() );
    QCOMPARE( converted.size(), canonical.size() );
    for( size_t i = 0; i < canonical.size(); ++i )
      QVERIFY2( std::abs( canonical[i] - converted[i] ) < 1e-4f,
                qPrintable( QStringLiteral( "idx %1 diff %2 vs %3" ).arg( i ).arg( canonical[i] ).arg( converted[i] ) ) );
  }

  void wellboreAndNumericDomainRejections()
  {
    SyntheticFixture fix;
    QVERIFY( fix.initProject() );
    const std::vector<double> md{ 1000, 1500, 2000, 2500 };
    const std::vector<double> mdMismatch{ 1000, 1501, 2000, 2500 };
    const std::vector<double> acGood{ 240, 240, 200, 200 };
    const std::vector<double> denGood{ 2.3, 2.3, 2.5, 2.5 };
    const std::vector<double> acUnderflow{ 1e-40, 240, 200, 200 }; // double > 0 但 float32 下溢到 0（<=1e-6 零速度域）
    const std::vector<double> acOverflow{ 1e40, 240, 200, 200 };  // double 有限但 float32 溢出 Inf
    const std::vector<double> denZero{ 2.3, 0.0, 2.5, 2.5 };
    const std::vector<double> acNan{ 240, std::numeric_limits<double>::quiet_NaN(), 200, 200 };

    QVERIFY( fix.importTypedDataset(
        QStringLiteral( "branch-a.txt" ), QStringLiteral( "WB" ), { "MD", "m", "KB", "", "" },
        { makeCurve( "AC_OK", "us/m", md, acGood ),
          makeCurve( "DEN_OK", "g/cm3", md, denGood ),
          makeCurve( "DEN_MISMATCH", "g/cm3", mdMismatch, denGood ),
          makeCurve( "AC_UNDER", "us/m", md, acUnderflow ),
          makeCurve( "AC_OVER", "us/m", md, acOverflow ),
          makeCurve( "DEN_ZERO", "g/cm3", md, denZero ),
          makeCurve( "AC_NAN", "us/m", md, acNan ),
          makeCurve( "AC_QUAL_BAD", "us/m", md, acGood, { 0U, 8U, 0U, 0U } ),
          makeCurve( "AC_SRC_NULL", "us/m", md, acGood, { 0U, 1U, 0U, 0U } ) },
        { makeTd( "td-short", "m", "KB", "ms", "TWT", "SRD", "", { { 1200, 960 }, { 2400, 1920 } } ),
          makeTd( "td-ok", "m", "KB", "ms", "TWT", "SRD", "", { { 1000, 800 }, { 2500, 2000 } } ) } ) );

    const QJsonObject wellRef = fix.queryWellRef( QStringLiteral( "WB" ) );
    const auto curves = fix.queryCurveRefs( wellRef );
    const QString wellId = wellRef.value( QStringLiteral( "catalog_entity_id" ) ).toString();
    const qlonglong modelWellId = wellRef.value( QStringLiteral( "model_well_id" ) ).toString().toLongLong();
    paleo::data::DataService sdk;
    std::string why;
    QVERIFY( sdk.openProjectReadOnly( paleo::area_model::directory( fix.project ).toStdString(), why ) );
    std::vector<paleo::data::DataEntry> tds;
    QVERIFY( sdk.listData( "time_depth", modelWellId, tds, why ) && tds.size() == 2 );
    sdk.closeProject();

    paleo::document::InterpretationContext ctxShort{ fix.session.documentId(), QStringLiteral( "area-model" ),
                                                     paleo::document::RelationPurpose::Mapping };
    paleo::document::InterpretationContext ctxOk{ fix.session.documentId(), QStringLiteral( "area-model" ),
                                                  paleo::document::RelationPurpose::WellTie };
    QVERIFY( fix.confirmTdRelation( wellId, tds[0].id, QStringLiteral( "td-short-b" ), ctxShort ) );
    QVERIFY( fix.confirmTdRelation( wellId, tds[1].id, QStringLiteral( "td-ok-b" ), ctxOk ) );

    const ToolResult disc = fix.runTool( QStringLiteral( "paleo.synthetic_inputs" ), { { QStringLiteral( "well_ref" ), wellRef } } );
    QJsonObject tdShortRef, tdOkRef;
    for( const QJsonValue &v : disc.json.value( QStringLiteral( "candidates" ) ).toArray() )
    {
      if( v.toObject().value( QStringLiteral( "binding_id" ) ).toString() == QLatin1String( "td-short-b" ) )
        tdShortRef = v.toObject().value( QStringLiteral( "td_ref" ) ).toObject();
      if( v.toObject().value( QStringLiteral( "binding_id" ) ).toString() == QLatin1String( "td-ok-b" ) )
        tdOkRef = v.toObject().value( QStringLiteral( "td_ref" ) ).toObject();
    }

    auto tryPrep = [&]( const QString &reqId, const QString &acName, const QString &denName,
                        const QJsonObject &tdRef ) {
      return fix.runTool(
          QStringLiteral( "paleo.synthetic_trace" ),
          { { QStringLiteral( "client_request_id" ), reqId },
            { QStringLiteral( "publish_intent" ), QStringLiteral( "prepare" ) },
            { QStringLiteral( "inputs" ),
              QJsonObject{
                  { QStringLiteral( "well_ref" ), wellRef },
                  { QStringLiteral( "ac" ), QJsonObject{ { QStringLiteral( "input_ref" ), curves[acName] },
                                                         { QStringLiteral( "first_sample" ), 0 },
                                                         { QStringLiteral( "sample_count" ), 4 } } },
                  { QStringLiteral( "den" ), QJsonObject{ { QStringLiteral( "input_ref" ), curves[denName] },
                                                          { QStringLiteral( "first_sample" ), 0 },
                                                          { QStringLiteral( "sample_count" ), 4 } } },
                  { QStringLiteral( "td_ref" ), tdRef },
                  { QStringLiteral( "processed" ), true } } } } );
    };

    QCOMPARE( tryPrep( "r1", "AC_OK", "DEN_MISMATCH", tdOkRef ).code(), QStringLiteral( "synthetic_axis_mismatch" ) );
    QCOMPARE( tryPrep( "r2", "AC_UNDER", "DEN_OK", tdOkRef ).code(), QStringLiteral( "synthetic_ac_out_of_domain" ) );
    QCOMPARE( tryPrep( "r3", "AC_OVER", "DEN_OK", tdOkRef ).code(), QStringLiteral( "synthetic_missing_sample" ) );
    QCOMPARE( tryPrep( "r4", "AC_OK", "DEN_ZERO", tdOkRef ).code(), QStringLiteral( "synthetic_den_out_of_domain" ) );
    QCOMPARE( tryPrep( "r5", "AC_NAN", "DEN_OK", tdOkRef ).code(), QStringLiteral( "synthetic_missing_sample" ) );
    QCOMPARE( tryPrep( "r6", "AC_QUAL_BAD", "DEN_OK", tdOkRef ).code(), QStringLiteral( "synthetic_quality_unknown" ) );
    QCOMPARE( tryPrep( "r7", "AC_SRC_NULL", "DEN_OK", tdOkRef ).code(), QStringLiteral( "synthetic_missing_sample" ) );
    QCOMPARE( tryPrep( "r8", "AC_OK", "DEN_OK", tdShortRef ).code(), QStringLiteral( "synthetic_td_coverage_insufficient" ) );

    // 预算拒止：收紧 ProcessBudgetLedger 低于 96 MiB 保守 TD 预留 → 读取 TD 前即拒绝
    const qint64 prevLimit = paleo::capability::ProcessBudgetLedger::instance().limit();
    paleo::capability::ProcessBudgetLedger::instance().setLimit( 16LL * 1024 * 1024 );
    const ToolResult budgetFail = tryPrep( "r-budget", "AC_OK", "DEN_OK", tdOkRef );
    paleo::capability::ProcessBudgetLedger::instance().setLimit( prevLimit );
    QVERIFY( !budgetFail.ok );
    QCOMPARE( budgetFail.code(), QStringLiteral( "budget_exceeded" ) );
    QCOMPARE( paleo::capability::ProcessBudgetLedger::instance().reserved(), qint64( 0 ) );
  }

  void tdDiscoveryBoundsCursorAndNoMutations()
  {
    SyntheticFixture fix;
    QVERIFY( fix.initProject() );
    QVERIFY( fix.preparedWellSource( QStringLiteral( "td-many.txt" ), { QStringLiteral( "WM" ) },
                                     { QStringLiteral( "td1" ), QStringLiteral( "td2" ) } ) );
    const QJsonObject wellRef = fix.queryWellRef( QStringLiteral( "WM" ) );
    const QString wellId = wellRef.value( QStringLiteral( "catalog_entity_id" ) ).toString();
    const qlonglong modelWellId = wellRef.value( QStringLiteral( "model_well_id" ) ).toString().toLongLong();

    paleo::data::DataService sdk;
    std::string why;
    QVERIFY( sdk.openProjectReadOnly( paleo::area_model::directory( fix.project ).toStdString(), why ) );
    std::vector<paleo::data::DataEntry> tds;
    QVERIFY( sdk.listData( "time_depth", modelWellId, tds, why ) && tds.size() == 2 );
    sdk.closeProject();

    // 制造大量无效/未确认邻居槽位（超过 kInputsSlotScanCap=64），以及 2 个合法确认槽位
    paleo::document::SourceRecord srcRec;
    for( const auto &r : fix.session.sources() )
      if( r.ref.modelStoreId == QLatin1String( "area-model" ) && r.ref.sourceId == tds[0].sourceId )
        srcRec = r;
    QVERIFY( srcRec.ref.valid() );
    paleo::data::DataObjectDescriptor desc0;
    QVERIFY( sdk.openProjectReadOnly( paleo::area_model::directory( fix.project ).toStdString(), why ) );
    QVERIFY( sdk.describeDataObject( paleo::data::DataObjectKind::TimeDepth, tds[0].id, desc0, why ) );
    sdk.closeProject();
    paleo::document::ModelObjectRef obj0{ srcRec.ref, paleo::document::ObjectKind::TimeDepth, tds[0].id,
                                         QString::fromStdString( desc0.revision ) };

    // 提交真实 StratigraphicScheme（含子层序），构造 70 个未确认（Pending）槽位跨越 kInputsSlotScanCap=64
    QVector<paleo::document::InterpretationContext> pendingCtxs;
    pendingCtxs.reserve( 70 );
    {
      paleo::data::DataService model;
      QVERIFY( model.openProject( paleo::area_model::directory( fix.project ).toStdString(), why ) );
      for( int i = 0; i < 70; ++i )
      {
        paleo::data::StratigraphicScheme s;
        s.id = QStringLiteral( "l1-scheme-%1" ).arg( i ).toStdString();
        s.name = QStringLiteral( "L1 scheme %1" ).arg( i ).toStdString();
        s.boundaries = { { "", "TOP", 1 }, { "", "BASE", 2 } };
        std::vector<paleo::data::FrameworkIssue> issues;
        paleo::data::StratigraphicScheme outS;
        QVERIFY2( model.commitStratigraphicScheme( s, {}, outS, issues, why ), why.c_str() );
        pendingCtxs.append( paleo::document::InterpretationContext{
            fix.session.documentId(), QStringLiteral( "area-model" ), paleo::document::RelationPurpose::WellColumn,
            QString::fromStdString( outS.id ), QString::fromStdString( outS.revision.value ),
            QString::fromStdString( outS.intervals.at( 0 ).id.value ),
            QString::fromStdString( outS.subIntervals.at( 0 ).id.value ) } );
      }
      model.closeProject();
    }
    for( int i = 0; i < pendingCtxs.size(); ++i )
    {
      paleo::document::RelationUseSpec use{ pendingCtxs.at( i ), wellId, modelWellId,
                                            paleo::document::RelationKind::TimeDepth };
      auto reg = fix.session.command( paleo::document::SourceCommand::Kind::RegisterBinding );
      reg.binding.id = QStringLiteral( "pending-%1" ).arg( i, 3, 10, QLatin1Char( '0' ) );
      QVERIFY2( paleo::document::setRelationBinding( reg.binding, use, obj0 ), qPrintable( fix.error ) );
      QVERIFY2( fix.executeSessionCommand( reg ), qPrintable( fix.error ) );
    }
    QVERIFY( fix.confirmTdRelation( wellId, tds[0].id, QStringLiteral( "valid-a" ),
                                    { fix.session.documentId(), QStringLiteral( "area-model" ),
                                      paleo::document::RelationPurpose::WellTie } ) );
    QVERIFY( fix.confirmTdRelation( wellId, tds[1].id, QStringLiteral( "valid-b" ),
                                    { fix.session.documentId(), QStringLiteral( "area-model" ),
                                      paleo::document::RelationPurpose::Mapping } ) );

    const QJsonObject wellRefAfter = fix.queryWellRef( QStringLiteral( "WM" ) );
    QVERIFY( !wellRefAfter.isEmpty() );
    const qint64 revBefore = fix.catalog.catalogRevision();
    QString cursor;
    QStringList foundBindings;
    int pages = 0;
    do
    {
      QJsonObject args{ { QStringLiteral( "well_ref" ), wellRefAfter }, { QStringLiteral( "page_size" ), 1 } };
      if( !cursor.isEmpty() )
        args.insert( QStringLiteral( "cursor" ), cursor );
      const ToolResult page = fix.runTool( QStringLiteral( "paleo.synthetic_inputs" ), args );
      QVERIFY2( page.ok, qPrintable( page.raw ) );
      ++pages;
      for( const QJsonValue &v : page.json.value( QStringLiteral( "candidates" ) ).toArray() )
      {
        const QJsonObject item = v.toObject();
        QCOMPARE( item.value( QStringLiteral( "selection_code" ) ).toString(), QStringLiteral( "selection_unvalidated" ) );
        foundBindings.append( item.value( QStringLiteral( "binding_id" ) ).toString() );
      }
      const QJsonObject p = page.json.value( QStringLiteral( "page" ) ).toObject();
      cursor = p.value( QStringLiteral( "has_more" ) ).toBool() ? p.value( QStringLiteral( "next_cursor" ) ).toString()
                                                                 : QString();
    } while( !cursor.isEmpty() && pages < 10 );

    QCOMPARE( fix.catalog.catalogRevision(), revBefore ); // 零写入
    QVERIFY( pages >= 2 );
    foundBindings.sort();
    QCOMPARE( foundBindings, ( QStringList{ QStringLiteral( "valid-a" ), QStringLiteral( "valid-b" ) } ) );
  }
};

QTEST_MAIN( TestL1SyntheticInputs )
#include "tst_l1_synthetic_inputs.moc"
