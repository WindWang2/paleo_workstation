// 层：测试壳
// J1 数值/存储层回归（真实 DataService 模型目录；无宿主、无 QGIS 运行时）：SDK 有界
// 读窗的身份/轴/单位复核、八公式数值对拍（独立手值 oracle + 原核口径）、窗口极值
// 基线、混合单位、米/英尺对齐（不外推/不跨缺失）、冻结快照内容寻址与计划绑定、
// LAS/QC 写出与反读、typed 行页。
#include "j1_petrophys_model.h"

#include "algorithms/petrophys.h"
#include "io/lasparser.h"
#include "services/petrophysatominputs.h"
#include "services/petrophysatomresult.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

#include <cmath>

using namespace j1_fixture;
using namespace paleo::petrophys_atom;

namespace
{

bool sameValue( double a, double b, double tolerance = 1e-12 )
{
  if( std::isnan( a ) || std::isnan( b ) )
    return std::isnan( a ) && std::isnan( b );
  return std::abs( a - b ) <= tolerance * std::max( 1.0, std::abs( a ) );
}

// 与生产 prepare 同序：解码 → 计划 → SDK 有界读窗 → 对齐归一化 → 快照。
QString materialize( ModelFixture &fixture, const QJsonObject &args, PetrophysCurvePlan *plan, FrozenSnapshot *snapshot )
{
  CurveRequest request;
  QString code = decodeCurveRequest( args, &request );
  if( !code.isEmpty() )
    return code;
  code = finalizeCurvePlan( request, plan );
  if( !code.isEmpty() )
    return code;
  plan->wellName = QStringLiteral( "J1-WELL" );
  // 与宿主 worker 同一编排函数（materializePetrophysPlan），不在测试里复制流程。
  code = materializePetrophysPlan( fixture.modelDirectory, fixture.project, plan );
  if( !code.isEmpty() )
    return code;
  return readPetrophysSnapshot( fixture.project, *plan, snapshot );
}

QByteArray fileBytes( const QString &path )
{
  QFile file( path );
  return file.open( QIODevice::ReadOnly ) ? file.readAll() : QByteArray();
}

QHash<QString, QJsonObject> formulaParameters()
{
  return { { QStringLiteral( "vsh_linear" ),
             QJsonObject{ { "FORMULA", "vsh_linear" }, { "OUTPUT_MNEMONIC", "VSH" }, { "GR_BASELINE_MODE", "fixed" },
                          { "GR_MIN", 20 }, { "GR_MAX", 100 }, { "GR_BASELINE_UNIT", "API" } } },
           { QStringLiteral( "vsh_larionov_young" ),
             QJsonObject{ { "FORMULA", "vsh_larionov_young" }, { "OUTPUT_MNEMONIC", "VSHY" },
                          { "GR_BASELINE_MODE", "window_extrema" } } },
           { QStringLiteral( "vsh_larionov_old" ),
             QJsonObject{ { "FORMULA", "vsh_larionov_old" }, { "OUTPUT_MNEMONIC", "VSHO" },
                          { "GR_BASELINE_MODE", "fixed" }, { "GR_MIN", 20 }, { "GR_MAX", 100 },
                          { "GR_BASELINE_UNIT", "API" } } },
           { QStringLiteral( "vsh_clavier" ),
             QJsonObject{ { "FORMULA", "vsh_clavier" }, { "OUTPUT_MNEMONIC", "VSHC" },
                          { "GR_BASELINE_MODE", "fixed" }, { "GR_MIN", 20 }, { "GR_MAX", 100 },
                          { "GR_BASELINE_UNIT", "API" } } },
           { QStringLiteral( "phi_density" ),
             QJsonObject{ { "FORMULA", "phi_density" }, { "OUTPUT_MNEMONIC", "PHID" }, { "RHO_MA", 2.65 },
                          { "RHO_FLUID", 1.0 }, { "DENSITY_UNIT", "G/CC" } } },
           { QStringLiteral( "phi_neutron" ),
             QJsonObject{ { "FORMULA", "phi_neutron" }, { "OUTPUT_MNEMONIC", "PHIN" }, { "NEUTRON_UNIT", "%" } } },
           { QStringLiteral( "phi_sonic_wyllie" ),
             QJsonObject{ { "FORMULA", "phi_sonic_wyllie" }, { "OUTPUT_MNEMONIC", "PHIS" }, { "DT_MA", 182.0 },
                          { "DT_FLUID", 620.0 }, { "SONIC_UNIT", "US/M" }, { "CP", 1.0 } } },
           { QStringLiteral( "sw_archie_phi" ),
             QJsonObject{ { "FORMULA", "sw_archie" }, { "OUTPUT_MNEMONIC", "SW" }, { "ARCHIE_POROSITY_SOURCE", "phi_curve" },
                          { "POROSITY_UNIT", "V/V" }, { "ARCHIE_A", 1.0 }, { "ARCHIE_M", 2.0 }, { "ARCHIE_N", 2.0 },
                          { "RW", 0.1 }, { "RW_UNIT", "OHM.M" } } },
           { QStringLiteral( "sw_archie_density" ),
             QJsonObject{ { "FORMULA", "sw_archie" }, { "OUTPUT_MNEMONIC", "SWD" },
                          { "ARCHIE_POROSITY_SOURCE", "density_inline" }, { "RHO_MA", 2.65 }, { "RHO_FLUID", 1.0 },
                          { "DENSITY_UNIT", "G/CC" }, { "ARCHIE_A", 1.0 }, { "ARCHIE_M", 2.0 }, { "ARCHIE_N", 2.0 },
                          { "RW", 0.1 }, { "RW_UNIT", "OHM.M" } } } };
}

QHash<QString, QStringList> formulaRoles()
{
  return { { QStringLiteral( "vsh_linear" ), { "GR" } },
           { QStringLiteral( "vsh_larionov_young" ), { "GR" } },
           { QStringLiteral( "vsh_larionov_old" ), { "GR" } },
           { QStringLiteral( "vsh_clavier" ), { "GR" } },
           { QStringLiteral( "phi_density" ), { "RHOB" } },
           { QStringLiteral( "phi_neutron" ), { "NPHI" } },
           { QStringLiteral( "phi_sonic_wyllie" ), { "DT" } },
           { QStringLiteral( "sw_archie_phi" ), { "RT", "PHI" } },
           { QStringLiteral( "sw_archie_density" ), { "RT", "RHOB" } } };
}

// 原核口径：直接以冻结快照的规范值与显式常数调用同一核（不复制方程）。
QVector<double> kernelReference( const PetrophysCurvePlan &plan, const FrozenSnapshot &snapshot )
{
  const int n = plan.sampleCount;
  QVector<double> out( n );
  const auto values = [&]( int index ) { return snapshot.curves.at( index ).values.constData(); };
  const QVariantMap &c = plan.canonical;
  const auto d = [&]( const char *name ) { return c.value( QString::fromLatin1( name ) ).toDouble(); };
  // GR 基线取冻结计划里已解析的值（固定基线来自常数；窗口极值在物化时解析）。
  const double grMin = plan.grBaselineMin, grMax = plan.grBaselineMax;
  const bool clamp = plan.effectiveParameters.value( QLatin1String( key::kSwClampToOne ).toString() ) ==
                     QLatin1String( "true" );
  switch( plan.formula )
  {
  case Formula::VshLinear:
    paleo::petrophys::vshGrLinear( values( 0 ), n, grMin, grMax, out.data() );
    break;
  case Formula::VshLarionovYoung:
    paleo::petrophys::vshGrLarionovYoung( values( 0 ), n, grMin, grMax, out.data() );
    break;
  case Formula::VshLarionovOld:
    paleo::petrophys::vshGrLarionovOld( values( 0 ), n, grMin, grMax, out.data() );
    break;
  case Formula::VshClavier:
    paleo::petrophys::vshGrClavier( values( 0 ), n, grMin, grMax, out.data() );
    break;
  case Formula::PhiDensity:
    paleo::petrophys::phiDensity( values( 0 ), n, d( "RHO_MA" ), d( "RHO_FLUID" ), out.data() );
    break;
  case Formula::PhiNeutron:
    paleo::petrophys::phiNeutron( values( 0 ), n, c.value( QStringLiteral( "NEUTRON_INPUT_PERCENT" ) ).toBool(),
                                  out.data() );
    break;
  case Formula::PhiSonicWyllie:
    paleo::petrophys::phiSonicWyllie( values( 0 ), n, d( "DT_MA" ), d( "DT_FLUID" ), d( "CP" ), out.data() );
    break;
  case Formula::SwArchie:
  {
    QVector<double> phi( n );
    if( plan.archieInlineDensity )
      paleo::petrophys::phiDensity( values( 1 ), n, d( "RHO_MA" ), d( "RHO_FLUID" ), phi.data() );
    else
      paleo::petrophys::phiNeutron( values( 1 ), n, c.value( QStringLiteral( "POROSITY_INPUT_PERCENT" ) ).toBool(),
                                    phi.data() );
    paleo::petrophys::swArchie( phi.constData(), values( 0 ), n, d( "ARCHIE_A" ), d( "ARCHIE_M" ), d( "ARCHIE_N" ),
                                d( "RW" ), out.data(), clamp );
    break;
  }
  }
  return out;
}

QString sha256Hex( const QByteArray &bytes )
{
  return QString::fromLatin1( QCryptographicHash::hash( bytes, QCryptographicHash::Sha256 ).toHex() );
}

} // namespace

class TestJ1PetrophysInputs : public QObject
{
  Q_OBJECT

private slots:
  // 九条调用（八个核；Archie 两种孔隙度来源）经真实 SDK 读窗 + 冻结快照 + 计算；
  // 数值与独立手值 oracle（GR 20/40/100、NPHI 25%、Archie 0.2/10/1/2/2/0.1）及原核逐值对拍。
  void eightFormulasMatchHandOracleAndKernels_data()
  {
    QTest::addColumn<QString>( "formula" );
    const QStringList ordered{ "vsh_linear", "vsh_larionov_young", "vsh_larionov_old", "vsh_clavier", "phi_density",
                              "phi_neutron", "phi_sonic_wyllie", "sw_archie_phi", "sw_archie_density" };
    for( const QString &formula : ordered )
      QTest::newRow( qPrintable( formula ) ) << formula;
  }

  void eightFormulasMatchHandOracleAndKernels()
  {
    QFETCH( QString, formula );
    ModelFixture fixture;
    QVERIFY2( fixture.open( { standardSource() } ), qPrintable( fixture.error ) );
    const QStringList roles = formulaRoles().value( formula );
    const QJsonObject args = fixture.arguments( formulaParameters().value( formula ), roles, 5, 0,
                                               roles.size() == 2 ? QStringLiteral( "RT" ) : QString() );
    PetrophysCurvePlan plan;
    FrozenSnapshot snapshot;
    const QString code = materialize( fixture, args, &plan, &snapshot );
    QVERIFY2( code.isEmpty(), qPrintable( code ) );
    QTemporaryDir attempt;
    QVERIFY( attempt.isValid() );
    ComputeResult result;
    QCOMPARE( computePetrophysCurve( plan, snapshot, attempt.path(), QStringLiteral( "op-1" ), {}, &result ),
              QString() );
    QVERIFY( result.ok );
    QCOMPARE( result.values.size(), 5 );
    const QVector<double> reference = kernelReference( plan, snapshot );
    for( int i = 0; i < 5; ++i )
      QVERIFY2( sameValue( result.values.at( i ), reference.at( i ) ),
                qPrintable( QStringLiteral( "%1 row %2: %3 vs %4" ).arg( formula ).arg( i ).arg( result.values.at( i ) ).arg( reference.at( i ) ) ) );
    if( formula == QLatin1String( "vsh_linear" ) )
    {
      QCOMPARE( result.values.at( 0 ), 0.0 );
      QCOMPARE( result.values.at( 1 ), 0.25 );
      QCOMPARE( result.values.at( 2 ), 1.0 );
      QVERIFY( std::isnan( result.values.at( 3 ) ) );
      QCOMPARE( result.values.at( 4 ), 0.5 );
    }
    else if( formula == QLatin1String( "phi_neutron" ) )
    {
      QCOMPARE( result.values.at( 0 ), 0.25 );
      QCOMPARE( result.values.at( 1 ), 0.30 );
      QCOMPARE( result.values.at( 2 ), 0.15 );
      QCOMPARE( result.values.at( 3 ), 0.40 );
      QVERIFY( std::isnan( result.values.at( 4 ) ) );
    }
    else if( formula == QLatin1String( "sw_archie_phi" ) )
    {
      QCOMPARE( result.values.at( 0 ), 0.5 ); // φ=0.2, Rt=10, a=1, m=n=2, Rw=0.1 → 0.5
      QVERIFY( std::isnan( result.values.at( 4 ) ) );
    }
    else if( formula == QLatin1String( "sw_archie_density" ) )
    {
      // φD = (2.65 − ρb)/1.65。行0 ρb = ρma → φ = 0 → Sw 无定义（核域约定：φ ≤ 0 → NaN，
      // 不钳成 1）；行1 ρb = 2.30 → φ = 0.35/1.65，Rt = 2 → (0.1/(φ²·2))^(1/2) ≈ 1.054 → 钳到 1。
      QVERIFY( std::isnan( result.values.at( 0 ) ) );
      QCOMPARE( result.values.at( 1 ), 1.0 );
      QVERIFY( std::isnan( result.values.at( 4 ) ) );
    }
    else if( formula == QLatin1String( "phi_density" ) )
    {
      QVERIFY( result.values.at( 0 ) < 1e-12 ); // ρb=ρma → 0
      QVERIFY( sameValue( result.values.at( 1 ), ( 2.65 - 2.30 ) / 1.65 ) );
    }
    else if( formula == QLatin1String( "phi_sonic_wyllie" ) )
      QVERIFY( sameValue( result.values.at( 0 ), ( 182.0 - 182.0 ) / ( 620.0 - 182.0 ) ) );
    QCOMPARE( plan.mdFirst, 100.0 );
    QCOMPARE( plan.mdLast, 104.0 );
    for( const RolePlan &role : plan.roles )
    {
      QCOMPARE( role.samples, 5 );
      QCOMPARE( role.missing, 1 );
      QCOMPARE( role.uncovered, 0 );
      QVERIFY( !role.resampled );
    }
    const QVariantMap metrics = plan.readMetrics;
    QCOMPARE( metrics.value( QStringLiteral( "windows" ) ).toLongLong(), plan.roles.size() );
    QCOMPARE( metrics.value( QStringLiteral( "legacy_bytes" ) ).toLongLong(), 0 );
    QCOMPARE( metrics.value( QStringLiteral( "legacy_policy" ) ).toString(), QStringLiteral( "maxLegacyBytes=0" ) );
    QVERIFY( metrics.value( QStringLiteral( "charged_bytes" ) ).toLongLong() <= kReadByteBudget );
    QVERIFY( metrics.value( QStringLiteral( "payload_bytes" ) ).toLongLong() > 0 );
  }

  // 窗口极值基线只取冻结 GR 窗口的非空极值（继承 GR 曲线单位），不是全井基线。
  void windowExtremaBaselineComesFromTheFrozenWindow()
  {
    LogSource source;
    source.fileName = QStringLiteral( "gr.las" );
    source.depths = ramp( 4, 100.0, 1.0 );
    source.curves = { { QStringLiteral( "GR" ), QStringLiteral( "GAPI" ), QStringLiteral( "gamma" ),
                        { 30, 60, 90, kNull } } };
    const QJsonObject parameters{ { "FORMULA", "vsh_linear" }, { "OUTPUT_MNEMONIC", "VSH" },
                                 { "GR_BASELINE_MODE", "window_extrema" } };
    ModelFixture fixture;
    QVERIFY2( fixture.open( { source } ), qPrintable( fixture.error ) );
    PetrophysCurvePlan plan;
    FrozenSnapshot snapshot;
    QString code = materialize( fixture, fixture.arguments( parameters, { "GR" }, 4 ), &plan, &snapshot );
    QVERIFY2( code.isEmpty(), qPrintable( code ) );
    // 选中窗口极值在物化时解析并随计划摘要冻结：compute 只消费，不再推导。
    QVERIFY( plan.grBaselineResolved );
    QCOMPARE( plan.grBaselineMin, 30.0 );
    QCOMPARE( plan.grBaselineMax, 90.0 );
    QCOMPARE( plan.grBaselineUnit, QStringLiteral( "GAPI" ) );
    QTemporaryDir attempt;
    ComputeResult result;
    QCOMPARE( computePetrophysCurve( plan, snapshot, attempt.path(), QStringLiteral( "op-1" ), {}, &result ), QString() );
    QCOMPARE( result.values.at( 0 ), 0.0 );
    QCOMPARE( result.values.at( 1 ), 0.5 );
    QCOMPARE( result.values.at( 2 ), 1.0 );
    QVERIFY( std::isnan( result.values.at( 3 ) ) );
    const QJsonObject baseline =
        QJsonDocument::fromJson( result.qcJson ).object().value( QStringLiteral( "gr_baseline" ) ).toObject();
    QCOMPARE( baseline.value( QStringLiteral( "min" ) ).toDouble(), 30.0 );
    QCOMPARE( baseline.value( QStringLiteral( "max" ) ).toDouble(), 90.0 );
    QCOMPARE( baseline.value( QStringLiteral( "unit" ) ).toString(), QStringLiteral( "GAPI" ) );
    QCOMPARE( baseline.value( QStringLiteral( "scope" ) ).toString(),
              QStringLiteral( "selected_window_extrema_not_whole_well_sand_shale" ) );
    // 全缺失 / 常数 GR → 极值退化：在 prepare 物化时即失败（不进入 compute），不发布成功曲线。
    for( const QVector<double> &degenerate : { QVector<double>{ kNull, kNull, kNull, kNull },
                                              QVector<double>{ 50, 50, 50, 50 } } )
    {
      LogSource bad = source;
      bad.curves[0].values = degenerate;
      ModelFixture other;
      QVERIFY2( other.open( { bad } ), qPrintable( other.error ) );
      PetrophysCurvePlan badPlan;
      FrozenSnapshot badSnapshot;
      QCOMPARE( materialize( other, other.arguments( parameters, { "GR" }, 4 ), &badPlan, &badSnapshot ),
                QStringLiteral( "petrophysics_baseline_degenerate" ) );
      QVERIFY( badPlan.snapshotSha256.isEmpty() ); // 失败不留下半物化的快照引用
    }
  }

  // 曲线与常数各用不同声明单位（g/cc↔kg/m³、µs/ft↔µs/m），归一化后数值等价。
  void mixedUnitsProduceEquivalentValues()
  {
    LogSource metric = standardSource( QStringLiteral( "metric.las" ) );
    metric.curves[1].unit = QStringLiteral( "KG/M3" );
    for( double &value : metric.curves[1].values )
      if( !std::isnan( value ) )
        value *= 1000.0;
    metric.curves[3].unit = QStringLiteral( "US/FT" );
    for( double &value : metric.curves[3].values )
      if( !std::isnan( value ) )
        value *= 0.3048; // µs/m → µs/ft
    ModelFixture canonical, other;
    QVERIFY2( canonical.open( { standardSource( QStringLiteral( "canon.las" ) ) } ), qPrintable( canonical.error ) );
    QVERIFY2( other.open( { metric } ), qPrintable( other.error ) );
    const auto run = []( ModelFixture &fixture, const QJsonObject &parameters, const QString &formula ) {
      ComputeResult result;
      PetrophysCurvePlan plan;
      FrozenSnapshot snapshot;
      QTemporaryDir attempt;
      const QString code =
          materialize( fixture, fixture.arguments( parameters, formulaRoles().value( formula ), 5 ), &plan, &snapshot );
      if( code.isEmpty() && attempt.isValid() )
        computePetrophysCurve( plan, snapshot, attempt.path(), QStringLiteral( "op-1" ), {}, &result );
      return result;
    };
    const QString density = QStringLiteral( "phi_density" ), sonic = QStringLiteral( "phi_sonic_wyllie" );
    QJsonObject metricDensity = formulaParameters().value( density );
    metricDensity.insert( QStringLiteral( "RHO_MA" ), 2650.0 );
    metricDensity.insert( QStringLiteral( "RHO_FLUID" ), 1000.0 );
    metricDensity.insert( QStringLiteral( "DENSITY_UNIT" ), QStringLiteral( "KG/M3" ) );
    const ComputeResult a = run( canonical, formulaParameters().value( density ), density );
    const ComputeResult b = run( other, metricDensity, density );
    QVERIFY( a.ok && b.ok );
    for( int i = 0; i < 5; ++i )
      QVERIFY( sameValue( a.values.at( i ), b.values.at( i ) ) );
    QVERIFY( a.values.at( 1 ) < 0.5 && a.values.at( 1 ) > 0.15 ); // 非平凡
  }

  // 同井支同 MD 基准、米/英尺不等网格：确定换算 + 无外推线性重采样；未覆盖区如实缺测。
  void feetSourceIsResampledOntoTheMetreDriverWithoutExtrapolation()
  {
    LogSource rt;
    rt.fileName = QStringLiteral( "rt.las" );
    rt.depths = ramp( 4, 100.0, 1.0 );
    rt.curves = { { QStringLiteral( "RT" ), QStringLiteral( "OHM.M" ), QStringLiteral( "resistivity" ), { 10, 2, 20, 5 } } };
    LogSource phi;
    phi.fileName = QStringLiteral( "phi.las" );
    phi.depthUnit = QStringLiteral( "FT" );
    phi.depths = { 328.0, 328.5, 329.0, 329.5 }; // ≈ 99.975–100.432 m
    phi.curves = { { QStringLiteral( "PHI" ), QStringLiteral( "V/V" ), QStringLiteral( "porosity" ), { 0.2, 0.25, 0.3, 0.35 } } };
    const QHash<QString, QString> bores{ { QStringLiteral( "rt.las" ), QStringLiteral( "main" ) },
                                        { QStringLiteral( "phi.las" ), QStringLiteral( "main" ) } };
    ModelFixture fixture;
    QVERIFY2( fixture.open( { rt, phi }, bores ), qPrintable( fixture.error ) );
    QCOMPARE( fixture.ref( "RT", "main" ).value( QStringLiteral( "wellbore_key" ) ).toString(), QStringLiteral( "main" ) );
    QCOMPARE( fixture.ref( "PHI", "main" ).value( QStringLiteral( "depth_unit" ) ).toString(), QStringLiteral( "FT" ) );
    const QJsonObject parameters = formulaParameters().value( QStringLiteral( "sw_archie_phi" ) );
    PetrophysCurvePlan plan;
    FrozenSnapshot snapshot;
    QString code = materialize( fixture, fixture.arguments( parameters, { "RT", "PHI" }, 4, 0, "RT", "main" ), &plan, &snapshot );
    QVERIFY2( code.isEmpty(), qPrintable( code ) );
    QCOMPARE( plan.wellboreStatus, QStringLiteral( "confirmed" ) );
    QCOMPARE( plan.wellboreKey, QStringLiteral( "main" ) );
    QCOMPARE( plan.depthUnit, QStringLiteral( "M" ) );
    QCOMPARE( plan.mdFirst, 100.0 );
    QCOMPARE( plan.mdLast, 103.0 );
    QCOMPARE( snapshot.depths.size(), 4 ); // 驱动轴行序/样本数保持
    QVERIFY( !plan.roles.at( 0 ).resampled );
    QVERIFY( plan.roles.at( 1 ).resampled );
    QCOMPARE( plan.roles.at( 1 ).uncovered, 3 ); // 101–103 m 超出英尺源覆盖
    QCOMPARE( plan.roles.at( 1 ).missing, 3 );
    const double t = ( 100.0 / 0.3048 - 328.0 ) / 0.5; // 100 m 落在 328.0–328.5 ft 之间
    const double expectedPhi = 0.2 + ( 0.25 - 0.2 ) * t;
    QVERIFY( sameValue( snapshot.curves.at( 1 ).values.at( 0 ), expectedPhi ) );
    for( int i = 1; i < 4; ++i )
      QVERIFY( std::isnan( snapshot.curves.at( 1 ).values.at( i ) ) );
    QTemporaryDir attempt;
    ComputeResult result;
    QCOMPARE( computePetrophysCurve( plan, snapshot, attempt.path(), QStringLiteral( "op-1" ), {}, &result ), QString() );
    QVERIFY( sameValue( result.values.at( 0 ), std::sqrt( 0.1 / ( expectedPhi * expectedPhi * 10.0 ) ) ) );
    for( int i = 1; i < 4; ++i )
      QVERIFY( std::isnan( result.values.at( i ) ) );
    // 精确同轴（同为米、同一深度）：直接复用，不重采样。
    LogSource phiMetric = phi;
    phiMetric.fileName = QStringLiteral( "phi_m.las" );
    phiMetric.depthUnit = QStringLiteral( "M" );
    phiMetric.depths = rt.depths;
    ModelFixture shared;
    QVERIFY2( shared.open( { rt, phiMetric },
                           { { QStringLiteral( "rt.las" ), QStringLiteral( "main" ) },
                             { QStringLiteral( "phi_m.las" ), QStringLiteral( "main" ) } } ),
              qPrintable( shared.error ) );
    PetrophysCurvePlan sharedPlan;
    FrozenSnapshot sharedSnapshot;
    code = materialize( shared, shared.arguments( parameters, { "RT", "PHI" }, 4, 0, "RT", "main" ), &sharedPlan,
                        &sharedSnapshot );
    QVERIFY2( code.isEmpty(), qPrintable( code ) );
    QVERIFY( !sharedPlan.roles.at( 1 ).resampled );
    QCOMPARE( sharedPlan.roles.at( 1 ).uncovered, 0 );
    QCOMPARE( sharedPlan.roles.at( 1 ).missing, 0 );
  }

  // 跨来源无确认井支：在任何 SDK 数值读取之前拒绝；同名井/空井支不构成拼接证据。
  void crossSourceWithoutConfirmedBoreIsRejectedBeforeRead()
  {
    LogSource rt;
    rt.fileName = QStringLiteral( "rt.las" );
    rt.depths = ramp( 4, 100.0, 1.0 );
    rt.curves = { { QStringLiteral( "RT" ), QStringLiteral( "OHM.M" ), QStringLiteral( "resistivity" ), { 10, 2, 20, 5 } } };
    LogSource phi;
    phi.fileName = QStringLiteral( "phi.las" );
    phi.depths = rt.depths;
    phi.curves = { { QStringLiteral( "PHI" ), QStringLiteral( "V/V" ), QStringLiteral( "porosity" ), { 0.2, 0.25, 0.3, 0.35 } } };
    ModelFixture fixture;
    QVERIFY2( fixture.open( { rt, phi } ), qPrintable( fixture.error ) );
    QVERIFY( !fixture.ref( "RT" ).contains( QStringLiteral( "wellbore_key" ) ) );
    QVERIFY( !fixture.ref( "PHI" ).contains( QStringLiteral( "wellbore_key" ) ) );
    QVERIFY( fixture.ref( "RT" ).value( QStringLiteral( "source_ref" ) ).toObject().value( QStringLiteral( "sourceId" ) ) !=
             fixture.ref( "PHI" ).value( QStringLiteral( "source_ref" ) ).toObject().value( QStringLiteral( "sourceId" ) ) );
    const QJsonObject parameters = formulaParameters().value( QStringLiteral( "sw_archie_phi" ) );
    PetrophysCurvePlan plan;
    FrozenSnapshot snapshot;
    QCOMPARE( materialize( fixture, fixture.arguments( parameters, { "RT", "PHI" }, 4, 0, "RT" ), &plan, &snapshot ),
              QStringLiteral( "petrophysics_wellbore_unconfirmed" ) );
    // 只确认一侧：另一侧仍是井级引用 → 同样拼不出同一井支的两角色。
    QVERIFY2( fixture.confirmBore( QStringLiteral( "rt.las" ), QStringLiteral( "main" ) ), qPrintable( fixture.error ) );
    QVERIFY( fixture.collectRefs( QStringLiteral( "main" ) ) );
    QVERIFY( fixture.ref( "PHI", "main" ).isEmpty() );
    // RT 带已确认井支键、PHI 仍是井级引用：有键/无键混用是自相矛盾的声称 → 不受理。
    const QJsonObject mixedRoles{ { QStringLiteral( "RT" ), fixture.ref( "RT", "main" ) },
                                  { QStringLiteral( "PHI" ), fixture.ref( "PHI" ) } };
    QCOMPARE( materialize( fixture, prepareArgs( fixture.well, mixedRoles, parameters, 4, 0, "RT" ), &plan, &snapshot ),
              QStringLiteral( "petrophysics_wellbore_unconfirmed" ) );
    // 不存在的键拿不到引用：空对象不是合法 input_ref。
    QCOMPARE( materialize( fixture, fixture.arguments( parameters, { "RT", "PHI" }, 4, 0, "RT", "main" ), &plan, &snapshot ),
              QStringLiteral( "petrophysics_input_ref_invalid" ) );
  }

  // 数值相同、单位不同的两条轴不是"精确同轴"：英尺窗必须换算后再重采样，
  // 不会把英尺当成米直接复用（那样会算出看似合法的 Sw）。
  void numericallyEqualFootAxisIsNotAnExactAxis()
  {
    LogSource rt;
    rt.fileName = QStringLiteral( "rt.las" );
    rt.depths = ramp( 3, 100.0, 1.0 );
    rt.curves = { { QStringLiteral( "RT" ), QStringLiteral( "OHM.M" ), QStringLiteral( "resistivity" ), { 10, 2, 20 } } };
    LogSource phi;
    phi.fileName = QStringLiteral( "phi_ft.las" );
    phi.depthUnit = QStringLiteral( "FT" );
    phi.depths = rt.depths; // 与驱动轴数值逐位相同，但单位是英尺（≈30.5–31.1 m）
    phi.curves = { { QStringLiteral( "PHI" ), QStringLiteral( "V/V" ), QStringLiteral( "porosity" ), { 0.2, 0.25, 0.3 } } };
    const QHash<QString, QString> bores{ { QStringLiteral( "rt.las" ), QStringLiteral( "main" ) },
                                        { QStringLiteral( "phi_ft.las" ), QStringLiteral( "main" ) } };
    ModelFixture fixture;
    QVERIFY2( fixture.open( { rt, phi }, bores ), qPrintable( fixture.error ) );
    PetrophysCurvePlan plan;
    FrozenSnapshot snapshot;
    QString code = materialize( fixture, fixture.arguments( formulaParameters().value( QStringLiteral( "sw_archie_phi" ) ),
                                                           { "RT", "PHI" }, 3, 0, "RT", "main" ), &plan, &snapshot );
    QVERIFY2( code.isEmpty(), qPrintable( code ) );
    QVERIFY( plan.roles.at( 1 ).resampled ); // 没有被当成精确同轴
    QCOMPARE( plan.roles.at( 1 ).uncovered, 3 ); // 100–102 m 全部落在英尺源覆盖（≈30.5–31.1 m）之外
    QCOMPARE( plan.roles.at( 1 ).missing, 3 );
    for( double value : snapshot.curves.at( 1 ).values )
      QVERIFY( std::isnan( value ) );
    QTemporaryDir attempt;
    ComputeResult result;
    QCOMPARE( computePetrophysCurve( plan, snapshot, attempt.path(), QStringLiteral( "op-1" ), {}, &result ),
              QStringLiteral( "petrophysics_all_missing" ) ); // 不发布看似成功的空曲线
  }

  // 非驱动角色的源网格与驱动轴不同（非均匀采样）：落在驱动节点之间的源缺测不进入对齐结果，
  // 所以 sourceNull > missing 是合法的，不能据此判计划无效。
  void sourceNullBetweenDriverNodesIsNotAPlanError()
  {
    LogSource rt;
    rt.fileName = QStringLiteral( "rt.las" );
    rt.depths = ramp( 4, 100.0, 1.0 ); // 100 / 101 / 102 / 103 m
    rt.curves = { { QStringLiteral( "RT" ), QStringLiteral( "OHM.M" ), QStringLiteral( "resistivity" ), { 10, 2, 20, 5 } } };
    LogSource phi;
    phi.fileName = QStringLiteral( "phi_nu.las" );
    phi.depths = { 100.0, 100.5, 101.0, 103.0 }; // 非均匀网格；100.5 m 缺测落在驱动节点 100 与 101 之间
    phi.curves = { { QStringLiteral( "PHI" ), QStringLiteral( "V/V" ), QStringLiteral( "porosity" ),
                     { 0.20, kNull, 0.24, 0.28 } } };
    const QHash<QString, QString> bores{ { QStringLiteral( "rt.las" ), QStringLiteral( "main" ) },
                                        { QStringLiteral( "phi_nu.las" ), QStringLiteral( "main" ) } };
    ModelFixture fixture;
    QVERIFY2( fixture.open( { rt, phi }, bores ), qPrintable( fixture.error ) );
    PetrophysCurvePlan plan;
    FrozenSnapshot snapshot;
    QString code = materialize( fixture, fixture.arguments( formulaParameters().value( QStringLiteral( "sw_archie_phi" ) ),
                                                           { "RT", "PHI" }, 4, 0, "RT", "main" ), &plan, &snapshot );
    QVERIFY2( code.isEmpty(), qPrintable( code ) );
    QVERIFY( plan.roles.at( 1 ).resampled );
    QCOMPARE( plan.roles.at( 1 ).sourceNull, 1 ); // 源窗里确有一个缺测
    QCOMPARE( plan.roles.at( 1 ).missing, 0 );    // 但它落在驱动节点之间，不污染任何驱动节点
    QCOMPARE( plan.roles.at( 1 ).uncovered, 0 );
    QCOMPARE( plan.roles.at( 1 ).resampleMissing, 0 );
    // 100 / 101 / 103 m 恰在源结点上；102 m 在 101–103 m 之间线性插值 = 0.26。
    const double phiAtNodes[4] = { 0.20, 0.24, 0.26, 0.28 };
    const double rtAtNodes[4] = { 10, 2, 20, 5 };
    QTemporaryDir attempt;
    ComputeResult result;
    QCOMPARE( computePetrophysCurve( plan, snapshot, attempt.path(), QStringLiteral( "op-1" ), {}, &result ), QString() );
    for( int i = 0; i < 4; ++i )
    {
      QVERIFY( sameValue( snapshot.curves.at( 1 ).values.at( i ), phiAtNodes[i] ) );
      QVERIFY( sameValue( result.values.at( i ), std::sqrt( 0.1 / ( phiAtNodes[i] * phiAtNodes[i] * rtAtNodes[i] ) ) ) );
    }
  }

  // 读窗复核：模型头变化、伪造曲线/来源修订、乱序/重复深度轴、取消——均在计算前失败。
  void boundedReadRechecksHeadOwnershipAndAxis()
  {
    ModelFixture fixture;
    QVERIFY2( fixture.open( { standardSource() } ), qPrintable( fixture.error ) );
    const QJsonObject parameters = formulaParameters().value( QStringLiteral( "phi_density" ) );
    CurveRequest request;
    QCOMPARE( decodeCurveRequest( fixture.arguments( parameters, { "RHOB" }, 5 ), &request ), QString() );
    PetrophysCurvePlan plan;
    QCOMPARE( finalizeCurvePlan( request, &plan ), QString() );
    plan.wellName = QStringLiteral( "J1-WELL" );
    const Materialization materialized = materializePetrophysWindows( fixture.modelDirectory, plan );
    QVERIFY2( materialized.ok, qPrintable( materialized.code ) );
    QCOMPARE( materialized.windows.size(), 1 );
    QCOMPARE( materialized.windows.first().curveName, QStringLiteral( "RHOB" ) );
    QCOMPARE( materialized.windows.first().values.at( 1 ), 2.30 );
    QVERIFY( std::isnan( materialized.windows.first().values.at( 4 ) ) );
    QVERIFY( materialized.windows.first().quality.at( 4 ) & 1U ); // 来源空值位保留
    QCOMPARE( materialized.io.windows, 1 );
    const Materialization cancelled = materializePetrophysWindows( fixture.modelDirectory, plan, [] { return true; } );
    QVERIFY( !cancelled.ok );
    QCOMPARE( cancelled.code, QStringLiteral( "cancelled" ) );
    QCOMPARE( cancelled.io.chargedBytes(), 0 );
    // 模型头在准备后变化（同井再导入一份 LAS）：不混入未冻结的新值。
    LogSource extra;
    extra.fileName = QStringLiteral( "extra.las" );
    extra.depths = ramp( 2, 200.0, 1.0 );
    extra.curves = { { QStringLiteral( "SP" ), QStringLiteral( "MV" ), QStringLiteral( "spontaneous" ), { -50, -60 } } };
    const QString extraPath = fixture.temp.filePath( extra.fileName );
    QVERIFY( document_fixture::write( extraPath, lasBytes( extra ) ) );
    QVERIFY2( fixture.importModel( extraPath ), qPrintable( fixture.error ) );
    QCOMPARE( materializePetrophysWindows( fixture.modelDirectory, plan ).code, QStringLiteral( "petrophysics_model_changed" ) );
    // 伪造曲线 id / 来源修订：读取响应复核拒绝。
    ModelFixture fresh;
    QVERIFY2( fresh.open( { standardSource() } ), qPrintable( fresh.error ) );
    CurveRequest freshRequest;
    QCOMPARE( decodeCurveRequest( fresh.arguments( parameters, { "RHOB" }, 5 ), &freshRequest ), QString() );
    PetrophysCurvePlan honest;
    QCOMPARE( finalizeCurvePlan( freshRequest, &honest ), QString() );
    PetrophysCurvePlan forged = honest;
    forged.roles.first().ref.curveId = fresh.ref( "GR" ).value( QStringLiteral( "curve_id" ) ).toString().toLongLong();
    QCOMPARE( materializePetrophysWindows( fresh.modelDirectory, forged ).code, QStringLiteral( "petrophysics_semantics_changed" ) );
    PetrophysCurvePlan revised = honest;
    revised.roles.first().ref.source.fileRevisionId = QString( 64, QLatin1Char( 'b' ) );
    QCOMPARE( materializePetrophysWindows( fresh.modelDirectory, revised ).code, QStringLiteral( "petrophysics_source_changed" ) );
    // 乱序 / 重复深度轴（typed 导入原样进模型）：明确拒绝，不自动排序或修正。
    for( const QVector<double> &depths : { QVector<double>{ 100, 102, 101, 103 }, QVector<double>{ 100, 101, 101, 102 } } )
    {
      ModelFixture odd;
      LogSource source;
      source.fileName = QStringLiteral( "odd" );
      source.depths = depths;
      source.curves = { { QStringLiteral( "RHOB" ), QStringLiteral( "G/CC" ), QStringLiteral( "density" ),
                         { 2.3, 2.4, 2.5, 2.6 } } };
      QVERIFY2( odd.importTyped( source ) && odd.bindModel(), qPrintable( odd.error ) );
      PetrophysCurvePlan oddPlan;
      FrozenSnapshot oddSnapshot;
      QCOMPARE( materialize( odd, odd.arguments( parameters, { "RHOB" }, 4 ), &oddPlan, &oddSnapshot ),
                QStringLiteral( "petrophysics_axis_invalid" ) );
    }
  }

  // 快照内容寻址：同内容同目录；被改/缺失/与计划不符一律不可用，不回落当前曲线。
  void snapshotIsContentAddressedAndBoundToThePlan()
  {
    ModelFixture fixture;
    QVERIFY2( fixture.open( { standardSource() } ), qPrintable( fixture.error ) );
    const QJsonObject args = fixture.arguments( formulaParameters().value( QStringLiteral( "phi_density" ) ), { "RHOB" }, 5 );
    PetrophysCurvePlan plan, again;
    FrozenSnapshot snapshot, same;
    QString code = materialize( fixture, args, &plan, &snapshot );
    QVERIFY2( code.isEmpty(), qPrintable( code ) );
    code = materialize( fixture, args, &again, &same );
    QVERIFY2( code.isEmpty(), qPrintable( code ) );
    QCOMPARE( again.snapshotSha256, plan.snapshotSha256 ); // 同内容去重
    QCOMPARE( same.depths, snapshot.depths );
    const QString file = fixture.project + QLatin1Char( '/' ) + plan.snapshotPath;
    QVERIFY( QFileInfo::exists( file ) );
    QCOMPARE( QFileInfo( file ).size(), plan.snapshotBytes );
    QCOMPARE( fileBytes( file ).size(), plan.snapshotBytes );
    FrozenSnapshot restored;
    QCOMPARE( readPetrophysSnapshot( fixture.project, plan, &restored ), QString() );
    QCOMPARE( restored.depths, snapshot.depths );
    QCOMPARE( restored.curves.first().values.size(), snapshot.curves.first().values.size() );
    for( int i = 0; i < snapshot.curves.first().values.size(); ++i )
      QVERIFY( sameValue( restored.curves.first().values.at( i ), snapshot.curves.first().values.at( i ) ) ); // 含 NaN，逐值比
    QCOMPARE( verifyPetrophysSnapshot( fixture.project, plan ), QString() );
    {
      QFile tampered( file );
      QVERIFY( tampered.open( QIODevice::ReadWrite ) );
      QVERIFY( tampered.seek( tampered.size() - 8 ) );
      char byte = 0;
      QVERIFY( tampered.read( &byte, 1 ) == 1 );
      QVERIFY( tampered.seek( tampered.size() - 8 ) );
      const char flipped = char( byte ^ 0x01 );
      QCOMPARE( tampered.write( &flipped, 1 ), 1 );
    }
    QCOMPARE( readPetrophysSnapshot( fixture.project, plan, &restored ), QStringLiteral( "petrophysics_snapshot_unavailable" ) );
    code = materialize( fixture, args, &again, &same ); // 重新写入（内容寻址，同一路径）
    QVERIFY2( code.isEmpty(), qPrintable( code ) );
    QCOMPARE( verifyPetrophysSnapshot( fixture.project, plan ), QString() );
    PetrophysCurvePlan edited = plan;
    edited.outputMnemonic = QStringLiteral( "OTHER" );
    QCOMPARE( readPetrophysSnapshot( fixture.project, edited, &restored ), QStringLiteral( "petrophysics_snapshot_unavailable" ) );
    PetrophysCurvePlan escaped = plan;
    escaped.snapshotPath = QStringLiteral( "../curves.bin" );
    QCOMPARE( readPetrophysSnapshot( fixture.project, escaped, &restored ), QStringLiteral( "petrophysics_snapshot_unavailable" ) );
    QVERIFY( QFile::remove( file ) );
    QCOMPARE( readPetrophysSnapshot( fixture.project, plan, &restored ), QStringLiteral( "petrophysics_snapshot_unavailable" ) );
  }

  // LAS 用既有 LasWriter 写出、既有 LasParser 反读；QC 事实完整有界；全缺失不发布空曲线。
  void computeWritesReadableLasAndBoundedQc()
  {
    ModelFixture fixture;
    QVERIFY2( fixture.open( { standardSource() } ), qPrintable( fixture.error ) );
    QTemporaryDir attempt;
    QVERIFY( attempt.isValid() );
    PetrophysCurvePlan plan;
    FrozenSnapshot snapshot;
    QString code = materialize( fixture,
                                fixture.arguments( formulaParameters().value( QStringLiteral( "vsh_linear" ) ), { "GR" }, 5 ),
                                &plan, &snapshot );
    QVERIFY2( code.isEmpty(), qPrintable( code ) );
    ComputeResult result;
    QCOMPARE( computePetrophysCurve( plan, snapshot, attempt.path(), QStringLiteral( "op-1" ), {}, &result ), QString() );
    const QString las = attempt.filePath( QStringLiteral( "OUTPUT.las" ) );
    const QString qcPath = attempt.filePath( QStringLiteral( "QC.json" ) );
    QVERIFY( QFileInfo::exists( las ) && QFileInfo::exists( qcPath ) );
    QStringList names;
    QList<LasCurve> curves;
    QString error;
    QVERIFY2( LasParser::parse( las, names, curves, &error ), qPrintable( error ) );
    QCOMPARE( names, ( QStringList{ QStringLiteral( "DEPT" ), QStringLiteral( "VSH" ) } ) );
    QCOMPARE( curves.at( 0 ).unit, QStringLiteral( "M" ) );
    QCOMPARE( curves.at( 1 ).unit, QStringLiteral( "v/v" ) );
    QCOMPARE( curves.at( 0 ).values.size(), 5 );
    QCOMPARE( curves.at( 0 ).values, ramp( 5, 100.0, 1.0 ) );
    QCOMPARE( curves.at( 1 ).values.at( 0 ), 0.0 );
    QCOMPARE( curves.at( 1 ).values.at( 1 ), 0.25 );
    QCOMPARE( curves.at( 1 ).values.at( 2 ), 1.0 );
    QVERIFY( std::isnan( curves.at( 1 ).values.at( 3 ) ) );
    QCOMPARE( curves.at( 1 ).values.at( 4 ), 0.5 );
    QCOMPARE( result.outputSha256, sha256Hex( fileBytes( las ) ) );
    QCOMPARE( result.qcSha256, sha256Hex( fileBytes( qcPath ) ) );
    const QJsonObject qc = QJsonDocument::fromJson( result.qcJson ).object();
    QCOMPARE( qc.value( QStringLiteral( "schema" ) ).toString(), QString::fromLatin1( kQcSchema ) );
    QCOMPARE( qc.value( QStringLiteral( "operation_id" ) ).toString(), QStringLiteral( "op-1" ) );
    QCOMPARE( qc.value( QStringLiteral( "formula" ) ).toString(), QStringLiteral( "vsh_linear" ) );
    QCOMPARE( qc.value( QStringLiteral( "wellbore" ) ).toObject().value( QStringLiteral( "status" ) ).toString(),
              QStringLiteral( "unconfirmed" ) );
    QCOMPARE( qc.value( QStringLiteral( "output" ) ).toObject().value( QStringLiteral( "sha256" ) ).toString(),
              result.outputSha256 );
    const QJsonObject stats = qc.value( QStringLiteral( "result" ) ).toObject();
    QCOMPARE( stats.value( QStringLiteral( "valid" ) ).toInt(), 4 );
    QCOMPARE( stats.value( QStringLiteral( "missing" ) ).toInt(), 1 );
    QVERIFY( stats.value( QStringLiteral( "stddev_note" ) ).toString().contains( QLatin1String( "not a confidence" ) ) );
    QCOMPARE( qc.value( QStringLiteral( "qc_band" ) ).toObject().value( QStringLiteral( "anomaly_interval_count" ) ).toInt(), 0 );
    QCOMPARE( qc.value( QStringLiteral( "roles" ) ).toArray().size(), 1 );
    const QJsonObject role = qc.value( QStringLiteral( "roles" ) ).toArray().first().toObject();
    QCOMPARE( role.value( QStringLiteral( "missing" ) ).toInt(), 1 );
    QCOMPARE( role.value( QStringLiteral( "source_null" ) ).toInt(), 1 );
    QCOMPARE( role.value( QStringLiteral( "alignment" ) ).toString(), QStringLiteral( "exact" ) );
    QVERIFY( qc.value( QStringLiteral( "output" ) ).toObject().contains( QStringLiteral( "text_precision_note" ) ) );
    QVERIFY( result.qcJson.size() <= kMaxQcBytes );
    QCOMPARE( result.summary.value( QStringLiteral( "result_kind" ) ).toString(),
              QStringLiteral( "agent_result_computed_curve" ) );
    // 越界区间：φD 对高于骨架密度的曲线给出负值。行0（3.1）与行4（2.7）越界，
    // 中间三行在带内 → 两段独立区间（缺失不得把两侧越界段连通，这里由带内样本隔开）。
    LogSource dense = standardSource( QStringLiteral( "dense.las" ) );
    dense.curves[1].values = { 3.1, 2.4, 2.5, 2.6, 2.7 };
    ModelFixture high;
    QVERIFY2( high.open( { dense } ), qPrintable( high.error ) );
    PetrophysCurvePlan densityPlan;
    FrozenSnapshot densitySnapshot;
    code = materialize( high, high.arguments( formulaParameters().value( QStringLiteral( "phi_density" ) ), { "RHOB" }, 5 ),
                       &densityPlan, &densitySnapshot );
    QVERIFY2( code.isEmpty(), qPrintable( code ) );
    ComputeResult negative;
    QCOMPARE( computePetrophysCurve( densityPlan, densitySnapshot, attempt.path(), QStringLiteral( "op-1" ), {}, &negative ),
              QString() );
    const QJsonObject band =
        QJsonDocument::fromJson( negative.qcJson ).object().value( QStringLiteral( "qc_band" ) ).toObject();
    QCOMPARE( band.value( QStringLiteral( "anomaly_interval_count" ) ).toInt(), 2 );
    const QJsonArray intervals = band.value( QStringLiteral( "anomaly_intervals" ) ).toArray();
    QCOMPARE( intervals.size(), 2 );
    QCOMPARE( intervals.at( 0 ).toObject().value( QStringLiteral( "from_index" ) ).toInt(), 0 );
    QCOMPARE( intervals.at( 1 ).toObject().value( QStringLiteral( "from_index" ) ).toInt(), 4 );
    QVERIFY( negative.values.at( 0 ) < 0.0 && negative.values.at( 4 ) < 0.0 );
    // 全缺失：不发布成功空曲线，失败只清自己的 attempt 成员。
    LogSource empty = standardSource( QStringLiteral( "empty.las" ) );
    empty.curves[0].values = { kNull, kNull, kNull, kNull, kNull };
    ModelFixture none;
    QVERIFY2( none.open( { empty } ), qPrintable( none.error ) );
    PetrophysCurvePlan emptyPlan;
    FrozenSnapshot emptySnapshot;
    code = materialize( none, none.arguments( formulaParameters().value( QStringLiteral( "vsh_linear" ) ), { "GR" }, 5 ),
                        &emptyPlan, &emptySnapshot );
    QVERIFY2( code.isEmpty(), qPrintable( code ) );
    // 用全新私有目录：证明全缺失失败后目录里没有留下任何 OUTPUT/QC 成员。
    QTemporaryDir emptyAttempt;
    QVERIFY( emptyAttempt.isValid() );
    QVERIFY( QDir( emptyAttempt.path() ).entryList( QDir::AllEntries | QDir::NoDotAndDotDot ).isEmpty() );
    ComputeResult allMissing;
    QCOMPARE( computePetrophysCurve( emptyPlan, emptySnapshot, emptyAttempt.path(), QStringLiteral( "op-1" ), {},
                                     &allMissing ),
              QStringLiteral( "petrophysics_all_missing" ) );
    QVERIFY( QDir( emptyAttempt.path() ).entryList( QDir::AllEntries | QDir::NoDotAndDotDot ).isEmpty() );
  }

  // 深度文本精度折叠（步长细于 6 位小数）：写出前失败，不产出 MD 轴不再递增的文件。
  void depthFinerThanTextPrecisionIsRejectedBeforeWriting()
  {
    LogSource tiny;
    tiny.fileName = QStringLiteral( "tiny" );
    tiny.depths = { 100, 100.0000001, 100.0000002, 100.0000003, 100.0000004 };
    tiny.curves = { { QStringLiteral( "GR" ), QStringLiteral( "API" ), QStringLiteral( "gamma" ), { 20, 40, 60, 80, 100 } } };
    ModelFixture fixture;
    QVERIFY2( fixture.importTyped( tiny ) && fixture.bindModel(), qPrintable( fixture.error ) );
    QTemporaryDir attempt;
    PetrophysCurvePlan plan;
    FrozenSnapshot snapshot;
    const QString code = materialize( fixture, fixture.arguments( formulaParameters().value( QStringLiteral( "vsh_linear" ) ), { "GR" }, 5 ),
                                     &plan, &snapshot );
    QVERIFY2( code.isEmpty(), qPrintable( code ) );
    ComputeResult folded;
    QCOMPARE( computePetrophysCurve( plan, snapshot, attempt.path(), QStringLiteral( "op-1" ), {}, &folded ),
              QStringLiteral( "petrophysics_depth_precision_loss" ) );
    QVERIFY( !QFileInfo::exists( attempt.filePath( QStringLiteral( "OUTPUT.las" ) ) ) );
  }

  // typed 行页：有限、合法 JSON（NaN→null+状态）、游标连续、与成果字节交叉核对。
  void typedReadPageIsBoundedLegalJson()
  {
    ModelFixture fixture;
    QVERIFY2( fixture.open( { standardSource() } ), qPrintable( fixture.error ) );
    QTemporaryDir attempt;
    PetrophysCurvePlan plan;
    FrozenSnapshot snapshot;
    QString code = materialize( fixture,
                                fixture.arguments( formulaParameters().value( QStringLiteral( "vsh_linear" ) ), { "GR" }, 5 ),
                                &plan, &snapshot );
    QVERIFY2( code.isEmpty(), qPrintable( code ) );
    ComputeResult result;
    QCOMPARE( computePetrophysCurve( plan, snapshot, attempt.path(), QStringLiteral( "op-1" ), {}, &result ), QString() );
    const QByteArray las = fileBytes( attempt.filePath( QStringLiteral( "OUTPUT.las" ) ) );
    const QByteArray qc = fileBytes( attempt.filePath( QStringLiteral( "QC.json" ) ) );
    const QJsonObject first = buildCurveReadPage( plan, las, qc, { 0, 2 }, QStringLiteral( "op-1" ), &code );
    QVERIFY2( code.isEmpty(), qPrintable( code ) );
    QCOMPARE( first.value( QStringLiteral( "rows" ) ).toArray().size(), 2 );
    QCOMPARE( first.value( QStringLiteral( "page" ) ).toObject().value( QStringLiteral( "has_more" ) ).toBool(), true );
    QCOMPARE( first.value( QStringLiteral( "page" ) ).toObject().value( QStringLiteral( "next_cursor" ) ).toString(),
              QStringLiteral( "2" ) );
    QCOMPARE( first.value( QStringLiteral( "curve" ) ).toObject().value( QStringLiteral( "mnemonic" ) ).toString(),
              QStringLiteral( "VSH" ) );
    const QJsonObject last = buildCurveReadPage( plan, las, qc, { 2, 8 }, QStringLiteral( "op-1" ), &code );
    QVERIFY2( code.isEmpty(), qPrintable( code ) );
    QCOMPARE( last.value( QStringLiteral( "rows" ) ).toArray().size(), 3 );
    QCOMPARE( last.value( QStringLiteral( "page" ) ).toObject().value( QStringLiteral( "has_more" ) ).toBool(), false );
    QVERIFY( last.value( QStringLiteral( "page" ) ).toObject().value( QStringLiteral( "next_cursor" ) ).isNull() );
    const QJsonArray rows = last.value( QStringLiteral( "rows" ) ).toArray();
    const QJsonObject missing = rows.at( 1 ).toObject(); // 原第 3 行缺测
    QCOMPARE( missing.value( QStringLiteral( "md" ) ).toDouble(), 103.0 );
    QVERIFY( missing.value( QStringLiteral( "value" ) ).isNull() );
    QCOMPARE( missing.value( QStringLiteral( "status" ) ).toString(), QStringLiteral( "missing" ) );
    QCOMPARE( rows.at( 0 ).toObject().value( QStringLiteral( "value" ) ).toDouble(), 1.0 );
    const QString text = QString::fromUtf8( QJsonDocument( last ).toJson( QJsonDocument::Compact ) );
    QVERIFY( !text.contains( QLatin1String( "NaN" ) ) && !text.contains( QLatin1String( "Infinity" ) ) );
    QVERIFY( last.value( QStringLiteral( "qc" ) ).toObject().contains( QStringLiteral( "result" ) ) );
    QVERIFY( buildCurveReadPage( plan, las, qc, { 0, 2 }, QStringLiteral( "op-2" ), &code ).isEmpty() );
    QCOMPARE( code, QStringLiteral( "petrophysics_result_mismatch" ) );
    QByteArray edited = las;
    edited[edited.size() - 3] = '7';
    QVERIFY( buildCurveReadPage( plan, edited, qc, { 0, 2 }, QStringLiteral( "op-1" ), &code ).isEmpty() );
    QCOMPARE( code, QStringLiteral( "petrophysics_result_mismatch" ) );
    QVERIFY( buildCurveReadPage( plan, las, "{\"schema\":", { 0, 2 }, QStringLiteral( "op-1" ), &code ).isEmpty() );
    QCOMPARE( code, QStringLiteral( "petrophysics_qc_invalid" ) );
    QVERIFY( buildCurveReadPage( plan, las, qc, { 0, 0 }, QStringLiteral( "op-1" ), &code ).isEmpty() );
    QCOMPARE( code, QStringLiteral( "petrophysics_read_page_invalid" ) );
    QVERIFY( buildCurveReadPage( plan, QByteArray(), qc, { 0, 2 }, QStringLiteral( "op-1" ), &code ).isEmpty() );
    QCOMPARE( code, QStringLiteral( "petrophysics_result_invalid" ) );
  }
};

QTEST_GUILESS_MAIN( TestJ1PetrophysInputs )
#include "tst_j1_petrophys_inputs.moc"
