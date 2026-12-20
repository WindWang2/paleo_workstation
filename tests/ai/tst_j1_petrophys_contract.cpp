// 层：测试壳
// J1 合同回归（纯值，无模型 I/O、无 QGIS 运行时）：注册表精确版本与公式闭合性、
// 单位词表、严格解码（含不可信/伪造输入）、核前提与单位冲突（混合单位归一化等价）、
// 深度语义、井支策略、冻结计划 JSON 往返/防篡改/摘要、checked 资源估算、工具 schema
// 的单源投影与两档校验、typed 读取实参。
#include "../support/paleo_qtest_batch.h"
#include "../j1_petrophys_model.h"

#include "ai/chat/domaintools.h"
#include "ai/chat/petrophystools.h"
#include "services/algorithmcontract.h"
#include "services/petrophysatomresult.h"
#include "services/petrophyscapabilityspec.h"

#include <QCryptographicHash>
#include <QPair>
#include <QSet>
#include <QtTest>

#include <cmath>

using namespace j1_fixture;
using namespace paleo::petrophys_atom;

namespace
{

QJsonObject curve( const char *role, qlonglong curveId, qlonglong sourceId, const QString &unit,
                   const QString &depthUnit = QStringLiteral( "M" ), const QString &bore = QString(),
                   const QString &depthType = QStringLiteral( "MD" ), const QString &reference = QStringLiteral( "KB" ),
                   qlonglong total = 1000 )
{
  return { { QLatin1String( role ),
             syntheticInputRef( curveId, sourceId, unit, depthUnit, depthType, total, reference, bore ) } };
}

// 工具表面同样拒绝：机器码逐字一致，或由更靠前的通用形状门（必填/类型/枚举）先行拒绝。
void expectSurfaceRejection( const AiToolSpec &spec, const QJsonObject &args, const QString &code )
{
  const QString surface = spec.validateParameters( args );
  QVERIFY2( !surface.isEmpty(), "tool surface accepted rejected input" );
  QVERIFY2( surface == code || surface.startsWith( QStringLiteral( "缺少必填参数 " ) ) ||
               surface.startsWith( QStringLiteral( "参数 " ) ),
            qPrintable( code + QStringLiteral( " vs " ) + surface ) );
}

// 内置工具表里同名牌的数量（登记唯一性）。
int toolCount( const QString &name )
{
  int count = 0;
  for( const AiToolSpec &spec : builtinAiToolSpecs() )
    count += int( spec.name == name );
  return count;
}

QJsonObject merged( QJsonObject a, const QJsonObject &b )
{
  for( auto it = b.constBegin(); it != b.constEnd(); ++it )
    a.insert( it.key(), it.value() );
  return a;
}

QStringList ids( const QVector<Role> &roles )
{
  QStringList out;
  for( Role role : roles )
    out.append( roleId( role ) );
  return out;
}

QSet<QString> keySet( const QStringList &values )
{
  return QSet<QString>( values.begin(), values.end() );
}

QString decodeCode( const QJsonObject &args )
{
  CurveRequest request;
  return decodeCurveRequest( args, &request );
}

struct Row
{
  const char *name;
  QJsonObject args;
  const char *formulaId;
  int roles;
  bool inlineDensity;
  const char *driver; // "" = 缺省（单角色公式取该角色）
};

// 八个命名公式的合法 prepare 请求（数值 oracle 见 tst_j1_petrophys_inputs）。
QVector<Row> eightFormulaRows()
{
  return QVector<Row>{
      { "vsh-linear-fixed",
        prepareArgs( syntheticWellRef(), curve( "GR", 1, 1, "API" ),
                     { { "FORMULA", "vsh_linear" }, { "OUTPUT_MNEMONIC", "VSH" }, { "GR_BASELINE_MODE", "fixed" },
                       { "GR_MIN", 20 }, { "GR_MAX", 100 }, { "GR_BASELINE_UNIT", "API" } } ),
        "vsh_linear", 1, false, "" },
      { "vsh-larionov-young-window",
        prepareArgs( syntheticWellRef(), curve( "GR", 1, 1, "GAPI" ),
                     { { "FORMULA", "vsh_larionov_young" }, { "OUTPUT_MNEMONIC", "VSH" },
                       { "GR_BASELINE_MODE", "window_extrema" } } ),
        "vsh_larionov_young", 1, false, "" },
      { "vsh-larionov-old-fixed",
        prepareArgs( syntheticWellRef(), curve( "GR", 1, 1, "API" ),
                     { { "FORMULA", "vsh_larionov_old" }, { "OUTPUT_MNEMONIC", "VSHO" },
                       { "GR_BASELINE_MODE", "fixed" }, { "GR_MIN", 25 }, { "GR_MAX", 95 },
                       { "GR_BASELINE_UNIT", "API" } } ),
        "vsh_larionov_old", 1, false, "" },
      { "vsh-clavier-window",
        prepareArgs( syntheticWellRef(), curve( "GR", 1, 1, "API" ),
                     { { "FORMULA", "vsh_clavier" }, { "OUTPUT_MNEMONIC", "VSHC" },
                       { "GR_BASELINE_MODE", "window_extrema" } } ),
        "vsh_clavier", 1, false, "" },
      { "phi-density",
        prepareArgs( syntheticWellRef(), curve( "RHOB", 2, 1, "G/CC" ),
                     { { "FORMULA", "phi_density" }, { "OUTPUT_MNEMONIC", "PHID" }, { "RHO_MA", 2.65 },
                       { "RHO_FLUID", 1.0 }, { "DENSITY_UNIT", "G/CC" } } ),
        "phi_density", 1, false, "" },
      { "phi-neutron-percent",
        prepareArgs( syntheticWellRef(), curve( "NPHI", 3, 1, "%" ),
                     { { "FORMULA", "phi_neutron" }, { "OUTPUT_MNEMONIC", "PHIN" }, { "NEUTRON_UNIT", "%" } } ),
        "phi_neutron", 1, false, "" },
      { "phi-sonic-wyllie",
        prepareArgs( syntheticWellRef(), curve( "DT", 4, 1, "US/FT" ),
                     { { "FORMULA", "phi_sonic_wyllie" }, { "OUTPUT_MNEMONIC", "PHIS" }, { "DT_MA", 55.5 },
                       { "DT_FLUID", 189.0 }, { "SONIC_UNIT", "US/FT" }, { "CP", 1.0 } } ),
        "phi_sonic_wyllie", 1, false, "" },
      { "sw-archie-phi-curve",
        prepareArgs( syntheticWellRef(), merged( curve( "RT", 5, 1, "OHM.M" ), curve( "PHI", 6, 1, "V/V" ) ),
                     { { "FORMULA", "sw_archie" }, { "OUTPUT_MNEMONIC", "SW" },
                       { "ARCHIE_POROSITY_SOURCE", "phi_curve" }, { "POROSITY_UNIT", "V/V" },
                       { "ARCHIE_A", 1.0 }, { "ARCHIE_M", 2.0 }, { "ARCHIE_N", 2.0 }, { "RW", 0.1 },
                       { "RW_UNIT", "OHM.M" } }, 4, 0, "RT" ),
        "sw_archie", 2, false, "RT" },
      { "sw-archie-density-inline",
        prepareArgs( syntheticWellRef(), merged( curve( "RT", 5, 1, "OHMM" ), curve( "RHOB", 2, 1, "KG/M3" ) ),
                     { { "FORMULA", "sw_archie" }, { "OUTPUT_MNEMONIC", "SW" },
                       { "ARCHIE_POROSITY_SOURCE", "density_inline" }, { "RHO_MA", 2650.0 },
                       { "RHO_FLUID", 1000.0 }, { "DENSITY_UNIT", "KG/M3" }, { "ARCHIE_A", 0.62 },
                       { "ARCHIE_M", 2.15 }, { "ARCHIE_N", 2.0 }, { "RW", 0.08 }, { "RW_UNIT", "OHMM" } },
                     8, 2, "RHOB" ),
        "sw_archie", 2, true, "RHOB" },
      { "phi-neutron-fraction",
        prepareArgs( syntheticWellRef(), curve( "NPHI", 3, 1, "DEC" ),
                     { { "FORMULA", "phi_neutron" }, { "OUTPUT_MNEMONIC", "PHI" }, { "NEUTRON_UNIT", "DECIMAL" } } ),
        "phi_neutron", 1, false, "" }
  };
}

} // namespace

class TestJ1PetrophysContract : public QObject
{
  Q_OBJECT

private slots:
  // 注册表只暴露精确版本；每个可见公式选择都有真实 handler（InList 选项 ↔ 公式合同）。
  void registryExposesExactVersion()
  {
    const CapabilitySpec capability = CapabilityRegistry::spec( QString::fromLatin1( kCapabilityId ), 1 );
    QCOMPARE( capability.capabilityId, QString::fromLatin1( kCapabilityId ) );
    QCOMPARE( capability.contractVersion, 1 );
    QVERIFY( capability.kind == CapabilityKind::Compute );
    QCOMPARE( capability.algorithmId, QString::fromLatin1( kAlgorithmId ) );
    QCOMPARE( capability.algorithmContractVersion, kAlgorithmContractVersion );
    QVERIFY( capability.exposure == CapabilityExposure::Callable );
    QCOMPARE( capability.aliases, QStringList{ QString::fromLatin1( kToolName ) } );
    QCOMPARE( capability.publishEffect, QStringLiteral( "optional" ) );
    QVERIFY( capability.cancelSupported );
    QVERIFY( !capability.resumeSupported );
    QVERIFY( capability.restartable );
    QVERIFY( CapabilityRegistry::spec( QString::fromLatin1( kCapabilityId ), 2 ).capabilityId.isEmpty() );
    QString code;
    QCOMPARE( CapabilityRegistry::resolveAlias( QString::fromLatin1( kToolName ), &code ),
              QString::fromLatin1( kCapabilityId ) );
    QVERIFY( CapabilityRegistry::aliasCollisions().isEmpty() );
    QVERIFY( CapabilityRegistry::callableIds().contains( QString::fromLatin1( kCapabilityId ) ) );
    const AlgorithmSpec spec =
        AlgorithmSpecRegistry::specAtVersion( QString::fromLatin1( kAlgorithmId ), kAlgorithmContractVersion );
    QVERIFY( spec.complete );
    QCOMPARE( spec.contractVersion, kAlgorithmContractVersion );
    QCOMPARE( spec.implementationVersion, QString::fromLatin1( kImplementationVersion ) );
    QCOMPARE( spec.engine, QStringLiteral( "native_cpp" ) );
    QVERIFY( AlgorithmSpecRegistry::specAtVersion( QString::fromLatin1( kAlgorithmId ), 2 ).id.isEmpty() ); // 不回落
    // 输出端口：必需成组的 OUTPUT（las）与 QC（json）；kind=file 才能进 spec 编解码。
    QCOMPARE( spec.outputs.size(), 2 );
    QCOMPARE( spec.outputs.at( 0 ).id, QString::fromLatin1( kOutputPort ) );
    QCOMPARE( spec.outputs.at( 0 ).kind, QStringLiteral( "file" ) );
    QCOMPARE( spec.outputs.at( 0 ).constraints.value( QStringLiteral( "fileExtension" ) ).toString(),
              QStringLiteral( "las" ) );
    QCOMPARE( spec.outputs.at( 0 ).constraints.value( QStringLiteral( "resultType" ) ).toString(),
              QStringLiteral( "agent_result/las" ) );
    QCOMPARE( spec.outputs.at( 1 ).id, QString::fromLatin1( kQcPort ) );
    QCOMPARE( spec.outputs.at( 1 ).constraints.value( QStringLiteral( "fileExtension" ) ).toString(),
              QStringLiteral( "json" ) );
    QVERIFY( spec.outputs.at( 0 ).required && spec.outputs.at( 1 ).required );
    // typed 读取是 AiToolSpec-only 的 Read 工具，不是可执行能力。
    QVERIFY( !CapabilityRegistry::contains( QStringLiteral( "paleo.petrophysics_curve_read" ) ) );
  }

  void formulaTableIsClosed()
  {
    const QVector<FormulaContract> table = formulaContracts();
    QCOMPARE( table.size(), 8 );
    const AlgorithmSpec spec =
        AlgorithmSpecRegistry::specAtVersion( QString::fromLatin1( kAlgorithmId ), kAlgorithmContractVersion );
    QSet<QString> options;
    for( const AlgorithmParamField &field : spec.params )
      if( field.key == QLatin1String( key::kFormula ) )
      {
        QVERIFY( field.required && !field.applyDefaultWhenAbsent ); // 无默认公式
        for( const AlgorithmParamOption &option : field.options )
          options.insert( option.value.toString() );
      }
    QCOMPARE( options.size(), 8 );
    QSet<QString> unique;
    for( const FormulaContract &contract : table )
    {
      unique.insert( QString::fromLatin1( contract.id ) );
      QCOMPARE( formulaId( contract.formula ), QString::fromLatin1( contract.id ) );
      Formula parsed = Formula::VshLinear;
      QVERIFY( formulaFromId( QString::fromLatin1( contract.id ), &parsed ) );
      QVERIFY( parsed == contract.formula );
      QVERIFY( options.contains( QString::fromLatin1( contract.id ) ) ); // 可见选择都有真实 handler
      QVERIFY( contract.label != nullptr );
    }
    Formula parsed = Formula::VshLinear;
    QVERIFY( !formulaFromId( QStringLiteral( "vshGrLinear" ), &parsed ) ); // 核函数名不是公式 id
    QVERIFY( !formulaFromId( QStringLiteral( "GR*2" ), &parsed ) );      // 表达式不是公式 id
    QVERIFY( !formulaFromId( QStringLiteral( "expression" ), &parsed ) );
    QVERIFY( !formulaFromId( QString(), &parsed ) );
    QCOMPARE( ids( rolesForFormula( Formula::VshClavier, false ) ), QStringList{ QStringLiteral( "GR" ) } );
    QCOMPARE( ids( rolesForFormula( Formula::PhiDensity, false ) ), QStringList{ QStringLiteral( "RHOB" ) } );
    QCOMPARE( ids( rolesForFormula( Formula::PhiNeutron, false ) ), QStringList{ QStringLiteral( "NPHI" ) } );
    QCOMPARE( ids( rolesForFormula( Formula::PhiSonicWyllie, false ) ), QStringList{ QStringLiteral( "DT" ) } );
    QCOMPARE( ids( rolesForFormula( Formula::SwArchie, false ) ),
              ( QStringList{ QStringLiteral( "RT" ), QStringLiteral( "PHI" ) } ) );
    QCOMPARE( ids( rolesForFormula( Formula::SwArchie, true ) ),
              ( QStringList{ QStringLiteral( "RT" ), QStringLiteral( "RHOB" ) } ) );
    for( const Role role : { Role::GR, Role::RHOB, Role::NPHI, Role::DT, Role::RT, Role::PHI } )
    {
      Role back = Role::GR;
      QVERIFY( roleFromId( roleId( role ), &back ) );
      QVERIFY( back == role );
    }
    Role none = Role::GR;
    QVERIFY( !roleFromId( QStringLiteral( "SP" ), &none ) );
    QVERIFY( isVshFormula( Formula::VshLinear ) && isVshFormula( Formula::VshClavier ) );
    QVERIFY( !isVshFormula( Formula::SwArchie ) && !isVshFormula( Formula::PhiDensity ) );
    // 参数键的闭合集合与条件必填/禁止。
    const QSet<QString> vshKeys = keySet( applicableParams( Formula::VshLinear, false ) );
    QVERIFY( vshKeys.contains( QString::fromLatin1( key::kGrMin ) ) );
    QVERIFY( !vshKeys.contains( QString::fromLatin1( key::kRhoMa ) ) );
    QVERIFY( !vshKeys.contains( QString::fromLatin1( key::kSwClampToOne ) ) );
    const QSet<QString> archieKeys = keySet( applicableParams( Formula::SwArchie, false ) );
    QVERIFY( archieKeys.contains( QString::fromLatin1( key::kRhoMa ) ) );
    QVERIFY( archieKeys.contains( QString::fromLatin1( key::kPorosityUnit ) ) );
    QVERIFY( archieKeys.contains( QString::fromLatin1( key::kSwClampToOne ) ) );
    bool ok = false;
    const QSet<QString> fixed =
        keySet( requiredParams( Formula::VshLinear, false, QLatin1String( kBaselineFixed ), &ok ) );
    QVERIFY( ok );
    QVERIFY( fixed.contains( QString::fromLatin1( key::kGrMin ) ) &&
             fixed.contains( QString::fromLatin1( key::kGrBaselineUnit ) ) );
    const QSet<QString> window =
        keySet( requiredParams( Formula::VshClavier, false, QLatin1String( kBaselineWindowExtrema ), &ok ) );
    QVERIFY( ok );
    QVERIFY( !window.contains( QString::fromLatin1( key::kGrMin ) ) );
    requiredParams( Formula::VshLinear, false, QStringLiteral( "auto" ), &ok );
    QVERIFY( !ok );
    const QSet<QString> inlineDensity = keySet( requiredParams( Formula::SwArchie, true, QString(), &ok ) );
    QVERIFY( ok && inlineDensity.contains( QString::fromLatin1( key::kRhoMa ) ) &&
             !inlineDensity.contains( QString::fromLatin1( key::kPorosityUnit ) ) );
    const QSet<QString> phiCurve = keySet( requiredParams( Formula::SwArchie, false, QString(), &ok ) );
    QVERIFY( ok && phiCurve.contains( QString::fromLatin1( key::kPorosityUnit ) ) &&
             !phiCurve.contains( QString::fromLatin1( key::kRhoMa ) ) );
    QCOMPARE( optionalParams().size(), 5 );
  }

  // 单位词表：复用 wellnumeric 已知词表；空单位/未知单位不得按「标准单位」放行。
  void unitVocabularyIsClosed()
  {
    QCOMPARE( resolveDepthUnit( QStringLiteral( "M" ) ).scale, 1.0 );
    QVERIFY( resolveDepthUnit( QStringLiteral( "m" ) ).family == UnitFamily::DepthMetre );
    QCOMPARE( resolveDepthUnit( QStringLiteral( "METER" ) ).scale, 1.0 );
    QVERIFY( resolveDepthUnit( QStringLiteral( "FT" ) ).family == UnitFamily::DepthFoot );
    QCOMPARE( resolveDepthUnit( QStringLiteral( "ft." ) ).scale, 0.3048 );
    QVERIFY( resolveDepthUnit( QString() ).family == UnitFamily::Unknown );
    QVERIFY( resolveDepthUnit( QStringLiteral( "FATHOM" ) ).family == UnitFamily::Unknown );
    QCOMPARE( resolveDensityUnit( QStringLiteral( "G/CC" ) ).scale, 1.0 );
    QCOMPARE( resolveDensityUnit( QStringLiteral( "g/cm3" ) ).scale, 1.0 );
    QCOMPARE( resolveDensityUnit( QStringLiteral( "KG/M3" ) ).scale, 0.001 );
    QVERIFY( resolveDensityUnit( QString() ).family == UnitFamily::Unknown );
    QVERIFY( resolveDensityUnit( QStringLiteral( "LB/FT3" ) ).family == UnitFamily::Unknown );
    QCOMPARE( resolveAcousticUnit( QStringLiteral( "US/M" ) ).scale, 1.0 );
    QCOMPARE( resolveAcousticUnit( QStringLiteral( "US/FT" ) ).scale, 1.0 / 0.3048 );
    QVERIFY( resolveAcousticUnit( QString() ).family == UnitFamily::Unknown );
    QVERIFY( resolveAcousticUnit( QStringLiteral( "US" ) ).family == UnitFamily::Unknown );
    QVERIFY( resolvePorosityUnit( QStringLiteral( "%" ) ).family == UnitFamily::Percent );
    QVERIFY( resolvePorosityUnit( QStringLiteral( "PU" ) ).family == UnitFamily::Percent );
    QVERIFY( resolvePorosityUnit( QStringLiteral( "V/V" ) ).family == UnitFamily::Fraction );
    QVERIFY( resolvePorosityUnit( QStringLiteral( "DEC" ) ).family == UnitFamily::Fraction );
    QVERIFY( resolvePorosityUnit( QString() ).family == UnitFamily::Unknown );
    QVERIFY( resolvePorosityUnit( QStringLiteral( "%" ) ).scale == 1.0 );
    QVERIFY( resolveResistivityUnit( QStringLiteral( "OHM.M" ) ).family == UnitFamily::ResistivityMetre );
    QVERIFY( resolveResistivityUnit( QStringLiteral( "OHMM" ) ).family == UnitFamily::ResistivityMetre );
    QVERIFY( resolveResistivityUnit( QStringLiteral( "OHM.FT" ) ).family == UnitFamily::ResistivityFoot );
    QVERIFY( resolveResistivityUnit( QString() ).family == UnitFamily::Unknown );
    QVERIFY( resolveResistivityUnit( QStringLiteral( "MMHO" ) ).family == UnitFamily::Unknown );
    QVERIFY( resolveResponseUnit( QStringLiteral( "API" ) ).family == UnitFamily::Response );
    QCOMPARE( resolveResponseUnit( QStringLiteral( " gapi " ) ).canonicalUnit, QStringLiteral( "GAPI" ) );
    QVERIFY( resolveResponseUnit( QString() ).family == UnitFamily::Unknown );
    QVERIFY( resolveResponseUnit( QStringLiteral( "unknown" ) ).family == UnitFamily::Unknown );
    QCOMPARE( normalizeUnit( QStringLiteral( " m. " ) ), QStringLiteral( "M" ) );
  }

  void decodeAcceptsEightFormulas_data()
  {
    QTest::addColumn<QJsonObject>( "args" );
    QTest::addColumn<QString>( "formulaId" );
    QTest::addColumn<int>( "roles" );
    QTest::addColumn<bool>( "inlineDensity" );
    QTest::addColumn<QString>( "driver" );
    for( const Row &row : eightFormulaRows() )
      QTest::newRow( row.name ) << row.args << QString::fromLatin1( row.formulaId ) << row.roles << row.inlineDensity
                               << QString::fromLatin1( row.driver );
  }

  void decodeAcceptsEightFormulas()
  {
    QFETCH( QJsonObject, args );
    QFETCH( QString, formulaId );
    QFETCH( int, roles );
    QFETCH( bool, inlineDensity );
    QFETCH( QString, driver );
    CurveRequest request;
    const QString code = decodeCurveRequest( args, &request );
    QVERIFY2( code.isEmpty(), qPrintable( code ) );
    QCOMPARE( request.phase, QStringLiteral( "prepare" ) );
    QCOMPARE( paleo::petrophys_atom::formulaId( request.formula ), formulaId );
    QCOMPARE( request.roles.size(), roles );
    QCOMPARE( request.archieInlineDensity, inlineDensity );
    const QVector<Role> expected = rolesForFormula( request.formula, request.archieInlineDensity );
    QCOMPARE( roleId( request.driverRole ), driver.isEmpty() ? roleId( expected.first() ) : driver );
    QCOMPARE( request.sampleCount, driver == QLatin1String( "RHOB" ) ? 8 : 4 );
    QCOMPARE( request.firstSample, driver == QLatin1String( "RHOB" ) ? 2 : 0 );
    PetrophysCurvePlan plan;
    const QString finalized = finalizeCurvePlan( args, &plan );
    QVERIFY2( finalized.isEmpty(), qPrintable( finalized ) );
    QCOMPARE( paleo::petrophys_atom::formulaId( plan.formula ), formulaId );
    QCOMPARE( plan.roles.size(), roles );
    QVERIFY( plan.snapshotSha256.isEmpty() && !plan.axisResolved );
    QCOMPARE( plan.outputMnemonic, args.value( QStringLiteral( "parameters" ) ).toObject()
                                    .value( QStringLiteral( "OUTPUT_MNEMONIC" ) ).toString() );
    QCOMPARE( plan.depthUnit, QStringLiteral( "M" ) );
    QCOMPARE( plan.depthReference, QStringLiteral( "KB" ) );
  }

  // 混合单位：曲线与常数各自声明单位，归一化后与规范单位请求逐值等价。
  void mixedUnitsNormalizeToIdenticalCanonicalConstants()
  {
    // 非空返回类型的 lambda 里不能用 QCOMPARE（失败分支 return; 与返回类型冲突），
    // 所以先收集 {code, plan} 再在测试函数体内断言。
    struct DensityCase
    {
      QString code;
      PetrophysCurvePlan plan;
    };
    const auto density = [&]( const char *curveUnit, const char *constantUnit, double ma, double fluid ) {
      DensityCase result;
      const QJsonObject args = prepareArgs(
          syntheticWellRef(), curve( "RHOB", 2, 1, curveUnit ),
          { { "FORMULA", "phi_density" }, { "OUTPUT_MNEMONIC", "PHID" }, { "RHO_MA", ma }, { "RHO_FLUID", fluid },
            { "DENSITY_UNIT", constantUnit } } );
      result.code = decodeCode( args );
      if( result.code.isEmpty() )
        result.code = finalizeCurvePlan( args, &result.plan );
      return result;
    };
    const DensityCase canonicalCase = density( "G/CC", "G/CC", 2.71, 1.0 );
    QVERIFY2( canonicalCase.code.isEmpty(), qPrintable( canonicalCase.code ) );
    const PetrophysCurvePlan &canonical = canonicalCase.plan;
    QCOMPARE( canonical.canonical.value( QStringLiteral( "RHO_MA" ) ).toDouble(), 2.71 );
    QCOMPARE( canonical.canonical.value( QStringLiteral( "RHO_FLUID" ) ).toDouble(), 1.0 );
    QCOMPARE( canonical.roles.first().unit.scale, 1.0 );
    QCOMPARE( canonical.effectiveParameters.value( QLatin1String( key::kRhoMa ) ).toDouble(), 2.71 );
    QCOMPARE( canonical.effectiveParameters.value( QLatin1String( key::kQcLo ) ).toDouble(), 0.0 ); // AlgorithmSpec 默认
    QCOMPARE( canonical.effectiveParameters.value( QLatin1String( key::kQcHi ) ).toDouble(), 1.0 );
    QCOMPARE( canonical.effectiveParameters.value( QLatin1String( key::kQcBandEnabled ) ).toString(),
              QStringLiteral( "true" ) );
    const DensityCase metricCase = density( "KG/M3", "KG/M3", 2710.0, 1000.0 );
    const DensityCase crossedCase = density( "KG/M3", "G/CC", 2.71, 1.0 );
    const DensityCase crossed2Case = density( "G/CC", "KG/M3", 2710.0, 1000.0 );
    QVERIFY2( metricCase.code.isEmpty() && crossedCase.code.isEmpty() && crossed2Case.code.isEmpty(),
              qPrintable( metricCase.code + crossedCase.code + crossed2Case.code ) );
    const PetrophysCurvePlan &metric = metricCase.plan;
    const PetrophysCurvePlan &crossed = crossedCase.plan;
    const PetrophysCurvePlan &crossed2 = crossed2Case.plan;
    for( const PetrophysCurvePlan *plan : { &metric, &crossed, &crossed2 } )
    {
      QCOMPARE( plan->canonical.value( QStringLiteral( "RHO_MA" ) ).toDouble(), 2.71 );
      QCOMPARE( plan->canonical.value( QStringLiteral( "RHO_FLUID" ) ).toDouble(), 1.0 );
    }
    QCOMPARE( metric.roles.first().unit.scale, 0.001 );
    QCOMPARE( crossed.roles.first().unit.scale, 0.001 );
    QCOMPARE( crossed2.roles.first().unit.scale, 1.0 );
    // 声波：曲线 µs/ft、常数 µs/m → 规范 µs/m（确定换算），Cp 无量纲。
    const QJsonObject sonic = prepareArgs(
        syntheticWellRef(), curve( "DT", 4, 1, "US/FT" ),
        { { "FORMULA", "phi_sonic_wyllie" }, { "OUTPUT_MNEMONIC", "PHIS" }, { "DT_MA", 182.0 }, { "DT_FLUID", 620.0 },
          { "SONIC_UNIT", "US/M" }, { "CP", 1.2 } } );
    QCOMPARE( decodeCode( sonic ), QString() );
    PetrophysCurvePlan plan;
    QCOMPARE( finalizeCurvePlan( sonic, &plan ), QString() );
    QCOMPARE( plan.roles.first().unit.scale, 1.0 / 0.3048 );
    QCOMPARE( plan.canonical.value( QStringLiteral( "DT_MA" ) ).toDouble(), 182.0 );
    QCOMPARE( plan.canonical.value( QStringLiteral( "DT_FLUID" ) ).toDouble(), 620.0 );
    QCOMPARE( plan.canonical.value( QLatin1String( key::kCp ) ).toDouble(), 1.2 );
  }

  // 核前提与单位冲突：与实际核同强度；不沿遗留单位猜测或宽松校验执行。
  void kernelPreconditionsAndUnitConflictsAreRejectedBeforeExecution_data()
  {
    QTest::addColumn<QJsonObject>( "args" );
    QTest::addColumn<QString>( "code" );
    const QJsonObject rho = { { "FORMULA", "phi_density" }, { "OUTPUT_MNEMONIC", "PHID" } };
    const QJsonObject gr = { { "FORMULA", "vsh_linear" }, { "OUTPUT_MNEMONIC", "VSH" } };
    const QJsonObject sonic = { { "FORMULA", "phi_sonic_wyllie" }, { "OUTPUT_MNEMONIC", "PHIS" } };
    const QJsonObject archieBase = { { "FORMULA", "sw_archie" }, { "OUTPUT_MNEMONIC", "SW" },
                                     { "ARCHIE_POROSITY_SOURCE", "phi_curve" }, { "POROSITY_UNIT", "V/V" } };
    const auto rhoArgs = [&]( const QJsonObject &patch, const char *curveUnit = "G/CC" ) {
      return prepareArgs( syntheticWellRef(), curve( "RHOB", 2, 1, curveUnit ), merged( rho, patch ) );
    };
    const auto archieArgs = [&]( const QJsonObject &patch, const char *rtUnit = "OHM.M" ) {
      return prepareArgs( syntheticWellRef(), merged( curve( "RT", 5, 1, rtUnit ), curve( "PHI", 6, 1, "V/V" ) ),
                          merged( archieBase, patch ), 4, 0, "RT" );
    };
    const auto add = [&]( const char *name, const QJsonObject &args, const QString &code ) {
      QTest::newRow( name ) << args << code;
    };
    const QString invalid = QStringLiteral( "petrophysics_param_invalid" );
    add( "rho-ma-equals-fluid", rhoArgs( { { "RHO_MA", 1.0 }, { "RHO_FLUID", 1.0 }, { "DENSITY_UNIT", "G/CC" } } ), invalid );
    add( "rho-ma-below-fluid", rhoArgs( { { "RHO_MA", 0.9 }, { "RHO_FLUID", 1.0 }, { "DENSITY_UNIT", "G/CC" } } ), invalid );
    add( "rho-constant-unit-missing", rhoArgs( { { "RHO_MA", 2.65 }, { "RHO_FLUID", 1.0 } } ),
         QStringLiteral( "petrophysics_param_missing" ) );
    add( "rho-constant-unit-unknown",
         rhoArgs( { { "RHO_MA", 2.65 }, { "RHO_FLUID", 1.0 }, { "DENSITY_UNIT", "LB/FT3" } } ),
         QStringLiteral( "petrophysics_unit_unsupported" ) );
    add( "rho-constant-unit-empty", rhoArgs( { { "RHO_MA", 2.65 }, { "RHO_FLUID", 1.0 }, { "DENSITY_UNIT", "" } } ), invalid );
    // 曲线 kg/m³ 而密度常数 g/cc：各自声明，按确定换算归一化后前提仍成立 → 接受（见等价用例）；
    // 曲线单位为空：遗留「空=标准单位」假设不对外部合同放行。
    add( "rho-curve-unit-empty", rhoArgs( { { "RHO_MA", 2.65 }, { "RHO_FLUID", 1.0 }, { "DENSITY_UNIT", "G/CC" } }, "" ),
         QStringLiteral( "petrophysics_unit_unsupported" ) );
    add( "gr-baseline-unit-conflict",
         prepareArgs( syntheticWellRef(), curve( "GR", 1, 1, "API" ),
                      merged( gr, { { "GR_BASELINE_MODE", "fixed" }, { "GR_MIN", 20 }, { "GR_MAX", 100 },
                                    { "GR_BASELINE_UNIT", "GAPI" } } ) ),
         QStringLiteral( "petrophysics_unit_conflict" ) );
    add( "gr-baseline-equal",
         prepareArgs( syntheticWellRef(), curve( "GR", 1, 1, "API" ),
                      merged( gr, { { "GR_BASELINE_MODE", "fixed" }, { "GR_MIN", 100 }, { "GR_MAX", 100 },
                                    { "GR_BASELINE_UNIT", "API" } } ) ),
         invalid );
    add( "sonic-cp-below-one",
         prepareArgs( syntheticWellRef(), curve( "DT", 4, 1, "US/M" ),
                      merged( sonic, { { "DT_MA", 182.0 }, { "DT_FLUID", 620.0 }, { "SONIC_UNIT", "US/M" }, { "CP", 0.99 } } ) ),
         invalid );
    add( "sonic-constants-reversed",
         prepareArgs( syntheticWellRef(), curve( "DT", 4, 1, "US/M" ),
                      merged( sonic, { { "DT_MA", 620.0 }, { "DT_FLUID", 182.0 }, { "SONIC_UNIT", "US/M" }, { "CP", 1.0 } } ) ),
         invalid );
    add( "sonic-constant-unit-missing",
         prepareArgs( syntheticWellRef(), curve( "DT", 4, 1, "US/FT" ),
                      merged( sonic, { { "DT_MA", 182.0 }, { "DT_FLUID", 620.0 }, { "CP", 1.0 } } ) ),
         QStringLiteral( "petrophysics_param_missing" ) );
    add( "archie-a-zero", archieArgs( { { "ARCHIE_A", 0.0 }, { "ARCHIE_M", 2.0 }, { "ARCHIE_N", 2.0 }, { "RW", 0.1 },
                                        { "RW_UNIT", "OHM.M" } } ), invalid );
    add( "archie-n-negative", archieArgs( { { "ARCHIE_A", 1.0 }, { "ARCHIE_M", 2.0 }, { "ARCHIE_N", -2.0 }, { "RW", 0.1 },
                                           { "RW_UNIT", "OHM.M" } } ), invalid );
    add( "archie-rw-zero", archieArgs( { { "ARCHIE_A", 1.0 }, { "ARCHIE_M", 2.0 }, { "ARCHIE_N", 2.0 }, { "RW", 0.0 },
                                        { "RW_UNIT", "OHM.M" } } ), invalid );
    add( "archie-rw-unit-family", archieArgs( { { "ARCHIE_A", 1.0 }, { "ARCHIE_M", 2.0 }, { "ARCHIE_N", 2.0 }, { "RW", 0.1 },
                                               { "RW_UNIT", "OHM.FT" } } ), QStringLiteral( "petrophysics_unit_conflict" ) );
    add( "archie-rw-unit-empty", archieArgs( { { "ARCHIE_A", 1.0 }, { "ARCHIE_M", 2.0 }, { "ARCHIE_N", 2.0 }, { "RW", 0.1 },
                                              { "RW_UNIT", "" } } ), invalid );
    add( "archie-rt-unit-empty", archieArgs( { { "ARCHIE_A", 1.0 }, { "ARCHIE_M", 2.0 }, { "ARCHIE_N", 2.0 }, { "RW", 0.1 },
                                              { "RW_UNIT", "OHM.M" } }, "" ), QStringLiteral( "petrophysics_unit_unsupported" ) );
    add( "neutron-unit-class-conflict",
         prepareArgs( syntheticWellRef(), curve( "NPHI", 3, 1, "%" ),
                      { { "FORMULA", "phi_neutron" }, { "OUTPUT_MNEMONIC", "PHIN" }, { "NEUTRON_UNIT", "V/V" } } ),
         QStringLiteral( "petrophysics_unit_conflict" ) );
    add( "neutron-curve-unit-empty",
         prepareArgs( syntheticWellRef(), curve( "NPHI", 3, 1, "" ),
                      { { "FORMULA", "phi_neutron" }, { "OUTPUT_MNEMONIC", "PHIN" }, { "NEUTRON_UNIT", "%" } } ),
         QStringLiteral( "petrophysics_unit_unsupported" ) );
    const auto vshArgs = [&]( const QJsonObject &patch ) {
      QJsonObject parameters{ { "FORMULA", "vsh_linear" } };
      for( auto it = patch.constBegin(); it != patch.constEnd(); ++it )
        parameters.insert( it.key(), it.value() );
      return prepareArgs( syntheticWellRef(), curve( "GR", 1, 1, "API" ), parameters );
    };
    add( "mnemonic-too-long", vshArgs( { { "OUTPUT_MNEMONIC", "ABCDEFGHIJKLMNOPQ" }, { "GR_BASELINE_MODE", "window_extrema" } } ),
         QStringLiteral( "petrophysics_mnemonic_invalid" ) );
    add( "mnemonic-with-space", vshArgs( { { "OUTPUT_MNEMONIC", "V SH" }, { "GR_BASELINE_MODE", "window_extrema" } } ),
         QStringLiteral( "petrophysics_mnemonic_invalid" ) );
    add( "mnemonic-path-like", vshArgs( { { "OUTPUT_MNEMONIC", "../out/VSH" }, { "GR_BASELINE_MODE", "window_extrema" } } ),
         QStringLiteral( "petrophysics_mnemonic_invalid" ) );
    add( "mnemonic-depth", vshArgs( { { "OUTPUT_MNEMONIC", "DEPT" }, { "GR_BASELINE_MODE", "window_extrema" } } ),
         QStringLiteral( "petrophysics_mnemonic_invalid" ) ); // 深度道名不可被成果助记符占用
    add( "qc-band-inverted", vshArgs( { { "OUTPUT_MNEMONIC", "VSH" }, { "GR_BASELINE_MODE", "window_extrema" },
                                       { "QC_LO", 1.0 }, { "QC_HI", 1.0 } } ), invalid );
    add( "qc-band-crossed", vshArgs( { { "OUTPUT_MNEMONIC", "VSH" }, { "GR_BASELINE_MODE", "window_extrema" },
                                      { "QC_LO", 2.0 }, { "QC_HI", 1.0 } } ), invalid );
  }

  void kernelPreconditionsAndUnitConflictsAreRejectedBeforeExecution()
  {
    QFETCH( QJsonObject, args );
    QFETCH( QString, code );
    QCOMPARE( decodeCode( args ), code );
    // 工具表面同样拒绝（任何 provider/Task/operation 之前）。
    const AiToolSpec spec = aiToolSpec( QString::fromLatin1( kCurveTool ) );
    expectSurfaceRejection( spec, args, code );
    QCOMPARE( spec.validateExternalArguments( args ), QString() ); // 顶层标量形状合法
    QCOMPARE( dispatchAiTool( spec.name, args ).status, AiToolDispatchStatus::Disabled );
  }

  void rejectsUntrustedMalformedAndConflictingInput_data()
  {
    QTest::addColumn<QJsonObject>( "args" );
    QTest::addColumn<QString>( "code" );
    const QJsonObject parameters{ { "FORMULA", "vsh_linear" }, { "OUTPUT_MNEMONIC", "VSH" },
                                  { "GR_BASELINE_MODE", "window_extrema" } };
    const QJsonObject good = prepareArgs( syntheticWellRef(), curve( "GR", 1, 1, "API" ), parameters );
    const QJsonObject inputs = good.value( QStringLiteral( "inputs" ) ).toObject();
    const auto withInputs = [&]( QJsonObject patch ) {
      QJsonObject args = good;
      args.insert( QStringLiteral( "inputs" ), merged( inputs, patch ) );
      return args;
    };
    const auto withoutInput = [&]( const char *key ) {
      QJsonObject trimmed = inputs;
      trimmed.remove( QLatin1String( key ) );
      QJsonObject args = good;
      args.insert( QStringLiteral( "inputs" ), trimmed );
      return args;
    };
    const auto withParams = [&]( QJsonObject patch ) {
      QJsonObject trimmed = parameters;
      for( auto it = patch.constBegin(); it != patch.constEnd(); ++it )
        trimmed.insert( it.key(), it.value() );
      return prepareArgs( syntheticWellRef(), curve( "GR", 1, 1, "API" ), trimmed );
    };
    const auto add = [&]( const char *name, const QJsonObject &args, const QString &code ) {
      QTest::newRow( name ) << args << code;
    };
    for( const char *authority : { "actor", "approved", "caller_scope" } )
      add( authority, merged( good, { { QLatin1String( authority ), 1 } } ), QStringLiteral( "untrusted_authority" ) );
    add( "version-2", merged( good, { { "contract_version", 2 } } ), QStringLiteral( "unsupported_version" ) );
    add( "version-text", merged( good, { { "contract_version", "1" } } ), QStringLiteral( "unsupported_version" ) );
    add( "binding-follow", merged( good, { { "binding_mode", "follow-selection" } } ),
         QStringLiteral( "binding_mode_unsupported_in_v1" ) );
    add( "phase-execute", merged( good, { { "publish_intent", "execute" } } ), QStringLiteral( "petrophysics_phase_invalid" ) );
    QJsonObject noPhase = good;
    noPhase.remove( QStringLiteral( "publish_intent" ) );
    add( "phase-missing", noPhase, QStringLiteral( "petrophysics_phase_invalid" ) );
    add( "inputs-not-object", merged( good, { { "inputs", 3 } } ), QStringLiteral( "petrophysics_required_inputs" ) );
    add( "input-path", withInputs( { { "path", "/host/private/a.las" } } ), QStringLiteral( "petrophysics_required_inputs" ) );
    add( "input-unit-selection", withInputs( { { "unit_selection", QJsonObject() } } ),
         QStringLiteral( "petrophysics_required_inputs" ) ); // 不是地层截窗工具
    add( "input-strat-interval", withInputs( { { "interval", "S2" } } ), QStringLiteral( "petrophysics_required_inputs" ) );
    for( const char *key : { "well_ref", "roles", "window", "processed" } )
      add( key, withoutInput( key ), QStringLiteral( "petrophysics_required_inputs" ) );
    const QString invalidWindow = QStringLiteral( "petrophysics_invalid_window" );
    add( "window-extra-key",
         withInputs( { { "window", QJsonObject{ { "first_sample", 0 }, { "sample_count", 4 }, { "md_from", 100 } } } } ), invalidWindow );
    add( "window-text-int", withInputs( { { "window", QJsonObject{ { "first_sample", "0" }, { "sample_count", 4 } } } } ), invalidWindow );
    add( "window-fraction", withInputs( { { "window", QJsonObject{ { "first_sample", 0 }, { "sample_count", 4.5 } } } } ), invalidWindow );
    // 形状合法但越界（负起点、零长度、超 8192、越过曲线总长）是另一个机器码。
    const QString outOfRange = QStringLiteral( "petrophysics_window_out_of_range" );
    add( "window-negative", withInputs( { { "window", QJsonObject{ { "first_sample", -1 }, { "sample_count", 4 } } } } ), outOfRange );
    add( "window-zero", withInputs( { { "window", QJsonObject{ { "first_sample", 0 }, { "sample_count", 0 } } } } ), outOfRange );
    add( "window-over-8192", withInputs( { { "window", QJsonObject{ { "first_sample", 0 }, { "sample_count", 8193 } } } } ), outOfRange );
    add( "window-past-total", withInputs( { { "window", QJsonObject{ { "first_sample", 998 }, { "sample_count", 4 } } } } ),
         outOfRange );
    add( "processed-text", withInputs( { { "processed", "true" } } ), QStringLiteral( "petrophysics_required_inputs" ) );
    const QString invalidRef = QStringLiteral( "petrophysics_input_ref_invalid" );
    add( "well-ref-unavailable",
         withInputs( { { "well_ref", QJsonObject{ { "contract_version", 1 }, { "model_available", false } } } } ),
         QStringLiteral( "invalid_well_ref" ) );
    add( "well-ref-noncanonical", withInputs( { { "well_ref", merged( syntheticWellRef(), { { "extra", 1 } } ) } } ),
         QStringLiteral( "invalid_well_ref" ) );
    const QString invalidRoles = QStringLiteral( "petrophysics_roles_invalid" );
    add( "roles-empty", withInputs( { { "roles", QJsonObject() } } ), invalidRoles );
    add( "roles-not-object", withInputs( { { "roles", QJsonArray{ 1 } } } ), invalidRoles );
    add( "role-unknown", withInputs( { { "roles", curve( "SP", 9, 1, "MV" ) } } ), invalidRoles );
    add( "role-extra", withInputs( { { "roles", merged( curve( "GR", 1, 1, "API" ), curve( "RHOB", 2, 1, "G/CC" ) ) } } ), invalidRoles );
    const auto withRef = [&]( QJsonObject ref ) { return withInputs( { { "roles", QJsonObject{ { "GR", ref } } } } ); };
    add( "ref-empty", withRef( QJsonObject() ), invalidRef );
    add( "ref-extra-key", withRef( merged( syntheticInputRef( 1, 1, "API" ), { { "path", "/x.las" } } ) ), invalidRef );
    add( "ref-forged-well", withRef( syntheticInputRef( 1, 1, "API", "M", "MD", 1000, "KB", QString(), 8 ) ),
         QStringLiteral( "petrophysics_well_mismatch" ) );
    add( "ref-forged-document",
         withRef( [&] { QJsonObject ref = syntheticInputRef( 1, 1, "API" );
                       QJsonObject source = ref.value( QStringLiteral( "source_ref" ) ).toObject();
                       source.insert( QStringLiteral( "documentId" ), QStringLiteral( "other-doc" ) );
                       ref.insert( QStringLiteral( "source_ref" ), source );
                       return ref; }() ),
         invalidRef );
    QJsonObject padded = syntheticInputRef( 1, 1, "API" );
    padded.insert( QStringLiteral( "curve_id" ), QStringLiteral( "01" ) );
    add( "ref-noncanonical-id", withRef( padded ), invalidRef );
    padded = syntheticInputRef( 1, 1, "API" );
    padded.insert( QStringLiteral( "curve_id" ), 1.0 );
    add( "ref-numeric-id", withRef( padded ), invalidRef );
    padded = syntheticInputRef( 1, 1, "API" );
    padded.remove( QStringLiteral( "total_samples" ) );
    add( "ref-missing-total", withRef( padded ), invalidRef );
    add( "parameters-missing", [&] { QJsonObject args = good; args.remove( QStringLiteral( "parameters" ) ); return args; }(),
         QStringLiteral( "petrophysics_parameters_required" ) );
    add( "parameters-not-object", merged( good, { { "parameters", QJsonArray{} } } ),
         QStringLiteral( "petrophysics_required_inputs" ) );
    const QString invalid = QStringLiteral( "petrophysics_param_invalid" );
    add( "formula-unknown", withParams( { { "FORMULA", "vsh_gr" } } ), invalid );
    add( "formula-expression", withParams( { { "FORMULA", "GR>50" } } ), invalid );
    add( "formula-function-name", withParams( { { "FORMULA", "vshGrLinear" } } ), invalid );
    add( "formula-number", withParams( { { "FORMULA", 1 } } ), invalid );
    add( "param-unknown", withParams( { { "GR_AUTO_BASELINE", true } } ), QStringLiteral( "petrophysics_param_unknown" ) );
    add( "param-density-in-vsh", withParams( { { "RHO_MA", 2.65 } } ), QStringLiteral( "petrophysics_param_unknown" ) );
    add( "param-script", withParams( { { "SCRIPT", "import numpy" } } ), QStringLiteral( "petrophysics_param_unknown" ) );
    add( "param-output-path", withParams( { { "OUTPUT_PATH", "/tmp/x.las" } } ), QStringLiteral( "petrophysics_param_unknown" ) );
    // QJsonObject 插入 Undefined 即删键，所以这里的"缺席"要显式 remove 来构造。
    const auto withoutParam = [&]( const char *key ) {
      QJsonObject trimmed = parameters;
      trimmed.remove( QLatin1String( key ) );
      return prepareArgs( syntheticWellRef(), curve( "GR", 1, 1, "API" ), trimmed );
    };
    QVERIFY( !withoutParam( "FORMULA" ).value( QStringLiteral( "parameters" ) ).toObject().contains( QStringLiteral( "FORMULA" ) ) );
    add( "param-missing-formula", withoutParam( "FORMULA" ), QStringLiteral( "petrophysics_param_missing" ) );
    add( "param-missing-mnemonic", withoutParam( "OUTPUT_MNEMONIC" ), QStringLiteral( "petrophysics_param_missing" ) );
    // 窗口极值模式下给出固定基线 → 冲突，不静默忽略。
    add( "param-conflict-fixed-baseline-under-window",
         withParams( { { "GR_MIN", 20 }, { "GR_MAX", 100 }, { "GR_BASELINE_UNIT", "API" } } ),
         QStringLiteral( "petrophysics_param_conflict" ) );
    add( "param-number-as-text", withParams( { { "QC_LO", "0" } } ), invalid );
    add( "param-flag-as-bool", withParams( { { "QC_BAND_ENABLED", true } } ), invalid );
    add( "param-flag-unknown", withParams( { { "QC_BAND_ENABLED", "yes" } } ), invalid );
    add( "baseline-mode-unknown", withParams( { { "GR_BASELINE_MODE", "auto" } } ), invalid );
    add( "driver-unknown", prepareArgs( syntheticWellRef(), curve( "GR", 1, 1, "API" ), parameters, 4, 0, "RHOB" ),
         QStringLiteral( "petrophysics_driver_role_invalid" ) );
    const QJsonObject twoRoles = merged( curve( "RT", 5, 1, "OHM.M" ), curve( "PHI", 6, 1, "V/V" ) );
    const QJsonObject archie{ { "FORMULA", "sw_archie" }, { "OUTPUT_MNEMONIC", "SW" }, { "ARCHIE_POROSITY_SOURCE", "phi_curve" },
                              { "POROSITY_UNIT", "V/V" }, { "ARCHIE_A", 1.0 }, { "ARCHIE_M", 2.0 }, { "ARCHIE_N", 2.0 },
                              { "RW", 0.1 }, { "RW_UNIT", "OHM.M" } };
    add( "driver-missing-for-two-roles", prepareArgs( syntheticWellRef(), twoRoles, archie ),
         QStringLiteral( "petrophysics_driver_role_invalid" ) );
    // 继承阶段：唯一输入是 source_operation_id；输入/参数不可重述。
    const QJsonObject source{ { "source_operation_id", "op-1" } };
    const QJsonObject inherit{ { "client_request_id", "k" }, { "publish_intent", "compute-only" }, { "inputs", source } };
    add( "inherit-with-roles", merged( inherit, { { "inputs", merged( source, { { "roles", QJsonObject() } } ) } } ),
         QStringLiteral( "petrophysics_source_operation_required" ) );
    add( "inherit-with-parameters", merged( inherit, { { "parameters", QJsonObject{ { "FORMULA", "vsh_linear" } } } } ),
         QStringLiteral( "petrophysics_parameters_not_inheritable" ) );
    add( "inherit-source-empty", merged( inherit, { { "inputs", QJsonObject{ { "source_operation_id", "" } } } } ),
         QStringLiteral( "petrophysics_source_operation_required" ) );
    add( "inherit-source-path", merged( inherit, { { "inputs", QJsonObject{ { "source_operation_id", "../ops/1" } } } } ),
         QStringLiteral( "petrophysics_source_operation_required" ) );
    add( "inherit-source-forged-handle", merged( inherit, { { "inputs", QJsonObject{ { "source_operation_id", "{5f0d3c1e-0000-0000-0000-000000000000}" } } } } ),
         QStringLiteral( "petrophysics_source_operation_required" ) );
  }

  void rejectsUntrustedMalformedAndConflictingInput()
  {
    QFETCH( QJsonObject, args );
    QFETCH( QString, code );
    QCOMPARE( decodeCode( args ), code );
    expectSurfaceRejection( aiToolSpec( QString::fromLatin1( kCurveTool ) ), args, code );
    QCOMPARE( dispatchAiTool( QString::fromLatin1( kCurveTool ), args ).status, AiToolDispatchStatus::Disabled );
  }

  // 深度轴：只支持确实 Declared 的 MD、已知米/英尺单位与一致基准；字段名不构成语义。
  void depthSemanticsMustBeDeclaredMd()
  {
    const QJsonObject parameters{ { "FORMULA", "vsh_linear" }, { "OUTPUT_MNEMONIC", "VSH" },
                                  { "GR_BASELINE_MODE", "window_extrema" } };
    const auto codeFor = [&]( const QJsonObject &ref ) {
      return decodeCode( prepareArgs( syntheticWellRef(), QJsonObject{ { "GR", ref } }, parameters ) );
    };
    const QString unsupported = QStringLiteral( "petrophysics_depth_unsupported" );
    QCOMPARE( codeFor( syntheticInputRef( 1, 1, "API", "M", "TVD" ) ), unsupported );
    QCOMPARE( codeFor( syntheticInputRef( 1, 1, "API", "M", "TVDSS" ) ), unsupported );
    QCOMPARE( codeFor( syntheticInputRef( 1, 1, "API", "M", "TIME" ) ), unsupported );
    QCOMPARE( codeFor( syntheticInputRef( 1, 1, "API", "M", "" ) ), unsupported );
    QCOMPARE( codeFor( syntheticInputRef( 1, 1, "API", "M", "md" ) ), unsupported );
    QCOMPARE( codeFor( syntheticInputRef( 1, 1, "API", "" ) ), QStringLiteral( "petrophysics_depth_unit_unsupported" ) );
    QCOMPARE( codeFor( syntheticInputRef( 1, 1, "API", "FATHOM" ) ), QStringLiteral( "petrophysics_depth_unit_unsupported" ) );
    QCOMPARE( codeFor( syntheticInputRef( 1, 1, "API", "M", "MD", 1000, "" ) ),
              QStringLiteral( "petrophysics_depth_reference_required" ) );
    QCOMPARE( codeFor( syntheticInputRef( 1, 1, "API", "M", "MD", 1000, "unknown" ) ),
              QStringLiteral( "petrophysics_depth_reference_required" ) );
    // 两角色不同基准：不得拼接，也不自动改用默认基准。
    const QJsonObject archie{ { "FORMULA", "sw_archie" }, { "OUTPUT_MNEMONIC", "SW" }, { "ARCHIE_POROSITY_SOURCE", "phi_curve" },
                              { "POROSITY_UNIT", "V/V" }, { "ARCHIE_A", 1.0 }, { "ARCHIE_M", 2.0 }, { "ARCHIE_N", 2.0 },
                              { "RW", 0.1 }, { "RW_UNIT", "OHM.M" } };
    const auto twoRoles = [&]( const QString &phiReference, const QString &phiDepthUnit = "M" ) {
      return merged( curve( "RT", 5, 1, "OHM.M" ),
                     curve( "PHI", 6, 1, "V/V", phiDepthUnit, QString(), "MD", phiReference ) );
    };
    QCOMPARE( decodeCode( prepareArgs( syntheticWellRef(), twoRoles( "GL" ), archie, 4, 0, "RT" ) ),
              QStringLiteral( "petrophysics_depth_reference_mismatch" ) );
    QCOMPARE( decodeCode( prepareArgs( syntheticWellRef(), twoRoles( "kb" ), archie, 4, 0, "RT" ) ), QString() );
    // 同基准 + 合法的米/英尺不同单位 → 接受；输出轴单位取驱动角色的声明单位。
    const QJsonObject driven = prepareArgs( syntheticWellRef(), twoRoles( "kb", "FT" ), archie, 4, 0, "PHI" );
    QCOMPARE( decodeCode( driven ), QString() );
    PetrophysCurvePlan plan;
    QCOMPARE( finalizeCurvePlan( driven, &plan ), QString() );
    QCOMPARE( plan.depthUnit, QStringLiteral( "FT" ) );
    QCOMPARE( plan.depthReference, QStringLiteral( "kb" ) );
    QCOMPARE( plan.roles.at( 1 ).unit.family, UnitFamily::Fraction );
  }

  // 井支：单源可保持真实 well-level 来源（如实记未确认）；跨来源合成必须证明同一已确认井支。
  void wellborePolicyProvesSameConfirmedBore()
  {
    const QJsonObject archie{ { "FORMULA", "sw_archie" }, { "OUTPUT_MNEMONIC", "SW" }, { "ARCHIE_POROSITY_SOURCE", "phi_curve" },
                              { "POROSITY_UNIT", "V/V" }, { "ARCHIE_A", 1.0 }, { "ARCHIE_M", 2.0 }, { "ARCHIE_N", 2.0 },
                              { "RW", 0.1 }, { "RW_UNIT", "OHM.M" } };
    const auto roles = [&]( qlonglong rtSource, qlonglong phiSource, const QString &rtBore, const QString &phiBore ) {
      return merged( curve( "RT", 5, rtSource, "OHM.M", "M", rtBore ),
                     curve( "PHI", 6, phiSource, "V/V", "M", phiBore ) );
    };
    const auto planFor = [&]( const QJsonObject &r, PetrophysCurvePlan *plan ) {
      return finalizeCurvePlan( prepareArgs( syntheticWellRef(), r, archie, 4, 0, "RT" ), plan );
    };
    PetrophysCurvePlan plan;
    const QString unconfirmed = QStringLiteral( "petrophysics_wellbore_unconfirmed" );
    QCOMPARE( planFor( roles( 1, 1, "", "" ), &plan ), QString() ); // 单源、无井支：如实记录未确认
    QCOMPARE( plan.wellboreStatus, QStringLiteral( "unconfirmed" ) );
    QVERIFY( plan.wellboreKey.isEmpty() );
    QCOMPARE( planFor( roles( 1, 1, "main", "main" ), &plan ), QString() );
    QCOMPARE( plan.wellboreStatus, QStringLiteral( "confirmed" ) );
    QCOMPARE( plan.wellboreKey, QStringLiteral( "main" ) );
    QCOMPARE( planFor( roles( 1, 1, "main", "" ), &plan ), unconfirmed );
    // 跨来源：只凭同井/空井支不得拼接，不发「同一井支已确认」的虚假证据。
    QCOMPARE( planFor( roles( 1, 2, "", "" ), &plan ), unconfirmed );
    QCOMPARE( planFor( roles( 1, 2, "main", "" ), &plan ), unconfirmed );
    QCOMPARE( planFor( roles( 1, 2, "main", "side" ), &plan ), unconfirmed );
    QCOMPARE( planFor( roles( 1, 2, "side", "side" ), &plan ), QString() );
    QCOMPARE( plan.wellboreStatus, QStringLiteral( "confirmed" ) );
    QCOMPARE( plan.wellboreKey, QStringLiteral( "side" ) );
  }

  void planRoundTripsAndRejectsTampering_data()
  {
    QTest::addColumn<QJsonObject>( "args" );
    for( const Row &row : eightFormulaRows() )
      QTest::newRow( row.name ) << row.args;
  }

  void planRoundTripsAndRejectsTampering()
  {
    QFETCH( QJsonObject, args );
    CurveRequest request;
    QCOMPARE( decodeCurveRequest( args, &request ), QString() );
    PetrophysCurvePlan plan;
    QCOMPARE( finalizeCurvePlan( request, &plan ), QString() );
    plan.wellName = QStringLiteral( "J1-WELL" );
    QCOMPARE( validateCurvePlan( plan, false ), QString() );
    const QJsonObject json = plan.toJson();
    QCOMPARE( json.value( QStringLiteral( "schema" ) ).toString(), QString::fromLatin1( kPlanSchema ) );
    QVERIFY( !json.contains( QStringLiteral( "snapshot" ) ) && !json.contains( QStringLiteral( "sourceVerification" ) ) );
    PetrophysCurvePlan restored;
    QString code;
    QVERIFY2( PetrophysCurvePlan::fromJson( json, &restored, &code ), qPrintable( code ) );
    QCOMPARE( restored.toJson(), json ); // 规范往返
    QCOMPARE( curvePlanDigest( restored ), curvePlanDigest( plan ) );
    const auto rejected = [&]( QJsonObject tampered ) {
      PetrophysCurvePlan parsed;
      QString why;
      QVERIFY( !PetrophysCurvePlan::fromJson( tampered, &parsed, &why ) );
      QVERIFY( !why.isEmpty() );
      QVERIFY( !parsed.well.valid() );
    };
    QJsonObject tampered = json;
    tampered.insert( QStringLiteral( "operator_note" ), QStringLiteral( "trust me" ) );
    rejected( tampered ); // 未知键
    tampered = json;
    tampered.insert( QStringLiteral( "contract_version" ), 2 );
    rejected( tampered ); // 未知版本不回落
    tampered = json;
    tampered.insert( QStringLiteral( "formula" ), plan.formula == Formula::SwArchie ? "phi_density" : "sw_archie" );
    rejected( tampered ); // 公式与角色不一致
    tampered = json;
    tampered.insert( QStringLiteral( "driver_role" ), "SP" );
    rejected( tampered );
    tampered = json;
    tampered.remove( QStringLiteral( "canonical" ) );
    rejected( tampered );
    tampered = json;
    {
      QJsonObject output = tampered.value( QStringLiteral( "output" ) ).toObject();
      output.insert( QStringLiteral( "mnemonic" ), QStringLiteral( "bad name" ) );
      tampered.insert( QStringLiteral( "output" ), output );
    }
    rejected( tampered );
    tampered = json;
    {
      QJsonArray roles = tampered.value( QStringLiteral( "roles" ) ).toArray();
      const QJsonObject first = roles.first().toObject();
      QJsonObject ref = first.value( QStringLiteral( "ref" ) ).toObject();
      ref.insert( QStringLiteral( "depth_type" ), QStringLiteral( "TVD" ) );
      roles.replace( 0, merged( first, { { "ref", ref } } ) );
      tampered.insert( QStringLiteral( "roles" ), roles );
    }
    rejected( tampered );
    tampered = json;
    {
      QJsonArray roles = tampered.value( QStringLiteral( "roles" ) ).toArray();
      const QJsonObject first = roles.first().toObject();
      QJsonObject ref = first.value( QStringLiteral( "ref" ) ).toObject();
      ref.insert( QStringLiteral( "well_id" ), QStringLiteral( "8" ) );
      roles.replace( 0, merged( first, { { "ref", ref } } ) );
      tampered.insert( QStringLiteral( "roles" ), roles );
    }
    rejected( tampered ); // 冒名井
    tampered = json;
    tampered.insert( QStringLiteral( "snapshot" ), QJsonObject{ { "path", QStringLiteral( "../../etc/curves.bin" ) },
                                                               { "sha256", QString( 64, QLatin1Char( 'a' ) ) },
                                                               { "bytes", 10 } } );
    tampered.insert( QStringLiteral( "sourceVerification" ), QJsonObject{ { "path", QStringLiteral( "../../etc/curves.bin" ) },
                                                                           { "versionId", QStringLiteral( "v" ) } } );
    rejected( tampered ); // 伪造快照凭据（路径形状不符）
  }

  // 摘要 = 去 snapshot/sourceVerification 的规范 JSON 的 SHA-256；事实投影有界且不含路径。
  void planDigestAndFactsAreBoundedAndPathFree()
  {
    const QVector<Row> rows = eightFormulaRows();
    PetrophysCurvePlan plan;
    QCOMPARE( finalizeCurvePlan( rows.at( 0 ).args, &plan ), QString() );
    QJsonObject json = plan.toJson();
    json.remove( QStringLiteral( "snapshot" ) );
    json.remove( QStringLiteral( "sourceVerification" ) );
    QCOMPARE( curvePlanDigest( plan ),
              QString::fromLatin1( QCryptographicHash::hash( QJsonDocument( json ).toJson( QJsonDocument::Compact ),
                                                             QCryptographicHash::Sha256 ).toHex() ) );
    const QJsonObject facts = curvePlanFacts( plan );
    const QString text = QString::fromUtf8( QJsonDocument( facts ).toJson( QJsonDocument::Compact ) );
    QVERIFY( !text.contains( QLatin1String( ".paleo/" ) ) );
    QVERIFY( !text.contains( QLatin1String( "modelDirectory" ) ) );
    QVERIFY( !text.contains( QLatin1String( ".sqlite" ) ) );
    QCOMPARE( facts.value( QStringLiteral( "capability" ) ).toString(), QString::fromLatin1( kCapabilityId ) );
    QCOMPARE( facts.value( QStringLiteral( "formula" ) ).toString(), QStringLiteral( "vsh_linear" ) );
    QCOMPARE( facts.value( QStringLiteral( "materialized" ) ).toBool(), false );
    QCOMPARE( facts.value( QStringLiteral( "roles" ) ).toArray().size(), 1 );
    QCOMPARE( facts.value( QStringLiteral( "gr_baseline" ) ).toObject().value( QStringLiteral( "min" ) ).toDouble(), 20.0 );
    QVERIFY( facts.contains( QStringLiteral( "canonical_constants" ) ) );
    QVERIFY( facts.contains( QStringLiteral( "effective_parameters" ) ) );
    QVERIFY( facts.contains( QStringLiteral( "estimate" ) ) );
    QVERIFY( text.size() < 8192 );
    // 窗口极值：事实里明确「选中窗口极值」而非全井基线；固定基线另标。
    PetrophysCurvePlan window;
    QCOMPARE( finalizeCurvePlan( rows.at( 1 ).args, &window ), QString() );
    QVERIFY( window.grBaselineMode == QLatin1String( kBaselineWindowExtrema ) && !window.grBaselineResolved );
    QCOMPARE( curvePlanFacts( window ).value( QStringLiteral( "gr_baseline" ) ).toObject().value( QStringLiteral( "scope" ) ).toString(),
              QStringLiteral( "selected_window_not_whole_well" ) );
    QCOMPARE( facts.value( QStringLiteral( "gr_baseline" ) ).toObject().value( QStringLiteral( "scope" ) ).toString(),
              QStringLiteral( "explicit_fixed" ) );
  }

  void resourceEstimateIsChecked()
  {
    bool ok = false;
    const QVariantMap estimate = estimateCurveResources( 2, kMaxSamplesPerRole, &ok );
    QVERIFY( ok );
    QVERIFY( estimate.value( QStringLiteral( "snapshot_bytes" ) ).toLongLong() > 0 );
    QVERIFY( estimate.value( QStringLiteral( "snapshot_bytes" ) ).toLongLong() <= kMaxSnapshotBytes );
    QVERIFY( estimate.value( QStringLiteral( "output_bytes_estimate" ) ).toLongLong() <= kMaxOutputBytes );
    QCOMPARE( estimate.value( QStringLiteral( "read_byte_budget" ) ).toLongLong(), kReadByteBudget );
    QCOMPARE( estimate.value( QStringLiteral( "measurement" ) ).toString(), QStringLiteral( "structural_estimate_not_rss" ) );
    QVERIFY( estimate.value( QStringLiteral( "peak_bytes_estimate" ) ).toLongLong() >
             estimate.value( QStringLiteral( "sdk_sample_bytes" ) ).toLongLong() );
    for( const auto &bad : { QPair<int, int>{ 0, 10 }, QPair<int, int>{ 3, 10 }, QPair<int, int>{ 1, 0 },
                             QPair<int, int>{ 1, kMaxSamplesPerRole + 1 }, QPair<int, int>{ 1, -5 } } )
    {
      const QVariantMap rejected = estimateCurveResources( bad.first, bad.second, &ok );
      QVERIFY( !ok );
      QVERIFY( rejected.isEmpty() );
    }
    QCOMPARE( petrophysSnapshotRelativePath( QString( 64, QLatin1Char( 'b' ) ) ),
              QStringLiteral( ".paleo/capability-ops/petrophys-snapshots/" ) + QString( 64, QLatin1Char( 'b' ) ) +
                  QStringLiteral( "/curves.bin" ) );
    // 真实 operationId 形态：op-<无花括号 UUID>（OperationLog::accept）。
    QVERIFY( isOpaqueId( QStringLiteral( "op-1" ) ) &&
             isOpaqueId( QStringLiteral( "op-5f0d3c1e-0000-0000-0000-000000000000" ) ) );
    QVERIFY( !isOpaqueId( QStringLiteral( "{5f0d3c1e-0000-0000-0000-000000000000}" ) ) ); // 带花括号的句柄不是本工具的 id
    QVERIFY( !isOpaqueId( QStringLiteral( "../ops/1" ) ) && !isOpaqueId( QString() ) );
    QVERIFY( isValidMnemonic( QStringLiteral( "VSH_2" ) ) && !isValidMnemonic( QStringLiteral( "V-SH" ) ) );
    qlonglong value = 0;
    QVERIFY( isDecimalId( QStringLiteral( "9007199254740993" ), &value ) && value == 9007199254740993LL ); // 大整数精确
    QVERIFY( !isDecimalId( QStringLiteral( "9007199254740993.0" ), &value ) );
    QVERIFY( !isDecimalId( QStringLiteral( "1e3" ), &value ) && !isDecimalId( QStringLiteral( "007" ), &value ) );
  }

  // 工具 schema 是合同/AlgorithmSpec 的投影：不复制第二份枚举/值域/默认值表。
  void toolSchemaIsProjectedFromTheContract()
  {
    const AiToolSpec spec = aiToolSpec( QString::fromLatin1( kCurveTool ) );
    QVERIFY( !spec.name.isEmpty() );
    QVERIFY( isAiCapabilityTool( spec.name ) );
    QVERIFY( paleo::petrophys_tools::isPetrophysCurveTool( spec.name ) && paleo::petrophys_tools::isPetrophysTool( spec.name ) );
    QVERIFY( !spec.requiresLocalOrt && !spec.legacyAdapter );
    QVERIFY( spec.exposure == CapabilityExposure::Callable );
    QCOMPARE( toolCount( spec.name ), 1 ); // 不重复登记
    const QByteArray bytes = QJsonDocument( spec.toJsonSchema() ).toJson( QJsonDocument::Compact );
    QVERIFY2( bytes.size() < 16 * 1024, qPrintable( QStringLiteral( "%1 bytes" ).arg( bytes.size() ) ) );
    const QJsonObject schema = spec.toJsonSchema();
    QCOMPARE( schema.value( QStringLiteral( "type" ) ).toString(), QStringLiteral( "object" ) );
    QCOMPARE( schema.value( QStringLiteral( "additionalProperties" ) ).toBool(), false );
    const QJsonObject properties = schema.value( QStringLiteral( "properties" ) ).toObject();
    QCOMPARE( keySet( properties.keys() ),
              keySet( QStringList{ "client_request_id", "publish_intent", "inputs", "parameters", "contract_version",
                                   "binding_mode" } ) );
    const QJsonArray required = schema.value( QStringLiteral( "required" ) ).toArray();
    QCOMPARE( required.size(), 3 );
    for( const char *name : { "client_request_id", "publish_intent", "inputs" } )
      QVERIFY( required.contains( QJsonValue( QLatin1String( name ) ) ) );
    QCOMPARE( properties.value( QStringLiteral( "publish_intent" ) ).toObject().value( QStringLiteral( "enum" ) ).toArray(),
              ( QJsonArray{ "prepare", "compute-only", "publish" } ) );
    const QJsonObject inputs = properties.value( QStringLiteral( "inputs" ) ).toObject();
    QCOMPARE( inputs.value( QStringLiteral( "additionalProperties" ) ).toBool(), false );
    const QJsonObject inputProperties = inputs.value( QStringLiteral( "properties" ) ).toObject();
    QCOMPARE( keySet( inputProperties.keys() ),
              keySet( QStringList{ "well_ref", "roles", "driver_role", "window", "processed", "source_operation_id" } ) );
    const QJsonObject window = inputProperties.value( QStringLiteral( "window" ) ).toObject();
    QCOMPARE( window.value( QStringLiteral( "required" ) ).toArray(), ( QJsonArray{ "first_sample", "sample_count" } ) );
    QCOMPARE( window.value( QStringLiteral( "properties" ) ).toObject().value( QStringLiteral( "sample_count" ) ).toObject()
                  .value( QStringLiteral( "maximum" ) ).toInt(),
              kMaxSamplesPerRole );
    QCOMPARE( inputProperties.value( QStringLiteral( "roles" ) ).toObject().value( QStringLiteral( "maxProperties" ) ).toInt(),
              kMaxRoles );
    const QJsonObject parameters = properties.value( QStringLiteral( "parameters" ) ).toObject();
    QCOMPARE( parameters.value( QStringLiteral( "additionalProperties" ) ).toBool(), false );
    const QJsonObject parameterProperties = parameters.value( QStringLiteral( "properties" ) ).toObject();
    QSet<QString> unionKeys{ QString::fromLatin1( key::kFormula ), QString::fromLatin1( key::kOutputMnemonic ) };
    for( const FormulaContract &contract : formulaContracts() )
      for( const QString &name : applicableParams( contract.formula, contract.formula == Formula::SwArchie ) )
        unionKeys.insert( name );
    QCOMPARE( keySet( parameterProperties.keys() ), unionKeys );
    const AlgorithmSpec algorithm =
        AlgorithmSpecRegistry::specAtVersion( QString::fromLatin1( kAlgorithmId ), kAlgorithmContractVersion );
    for( const AlgorithmParamField &field : algorithm.params )
    {
      const QJsonObject projected = parameterProperties.value( field.key ).toObject();
      QVERIFY2( !projected.isEmpty(), qPrintable( field.key ) );
      QCOMPARE( projected.value( QStringLiteral( "type" ) ).toString(),
                field.type == AlgorithmParamField::Double
                    ? QStringLiteral( "number" )
                    : ( field.type == AlgorithmParamField::Int ? QStringLiteral( "integer" ) : QStringLiteral( "string" ) ) );
      if( !field.options.isEmpty() )
      {
        QStringList options;
        for( const QJsonValue value : projected.value( QStringLiteral( "enum" ) ).toArray() )
          options.append( value.toString() );
        QStringList expected;
        for( const AlgorithmParamOption &option : field.options )
          expected.append( option.value.toString() );
        QCOMPARE( options, expected );
      }
      if( field.hasMin )
      {
        // 合同为严格 > 0 的核输入投影成 exclusiveMinimum（AlgorithmParamField 只有含端点下界）。
        const QString bound = paramMinimumExclusive( field.key ) ? QStringLiteral( "exclusiveMinimum" )
                                                   : QStringLiteral( "minimum" );
        QCOMPARE( projected.value( bound ).toDouble(), field.minValue );
        QVERIFY( !projected.contains( bound == QLatin1String( "minimum" ) ? QStringLiteral( "exclusiveMinimum" )
                                                              : QStringLiteral( "minimum" ) ) );
      }
      if( field.applyDefaultWhenAbsent && field.defaultValue.isValid() )
        QCOMPARE( projected.value( QStringLiteral( "default" ) ).toVariant(), field.defaultValue );
      else
        QVERIFY( !projected.contains( QStringLiteral( "default" ) ) );
    }
    QCOMPARE( parameterProperties.value( QLatin1String( key::kFormula ) ).toObject().value( QStringLiteral( "enum" ) ).toArray().size(), 8 );
    QCOMPARE( parameterProperties.value( QLatin1String( key::kCp ) ).toObject().value( QStringLiteral( "minimum" ) ).toDouble(), 1.0 );
  }

  void inheritedPhasesAreAcceptedAndStrict()
  {
    const AiToolSpec spec = aiToolSpec( QString::fromLatin1( kCurveTool ) );
    const QJsonObject source{ { "source_operation_id", "op-1" } };
    const QJsonObject compute{ { "client_request_id", "k" }, { "publish_intent", "compute-only" }, { "inputs", source } };
    QVERIFY( spec.validateParameters( compute ).isEmpty() );
    QVERIFY( spec.validateExternalArguments( compute ).isEmpty() );
    QCOMPARE( dispatchAiTool( spec.name, compute ).status, AiToolDispatchStatus::Routed );
    const QJsonObject publish{ { "client_request_id", "k2" }, { "publish_intent", "publish" }, { "inputs", source } };
    QVERIFY( spec.validateParameters( publish ).isEmpty() );
    QVERIFY( spec.validateParameters( merged( publish, { { "parameters", QJsonObject{} } } ) ).isEmpty() ); // 空对象 = 省略
    QCOMPARE( spec.validateParameters( merged( publish, { { "parameters", QJsonObject{ { "FORMULA", "vsh_linear" } } } } ) ),
              QStringLiteral( "petrophysics_parameters_not_inheritable" ) );
    const Row row = eightFormulaRows().first();
    QVERIFY( spec.validateParameters( row.args ).isEmpty() );
    QVERIFY( spec.validateExternalArguments( row.args ).isEmpty() );
    QCOMPARE( dispatchAiTool( spec.name, row.args ).status, AiToolDispatchStatus::Routed );
    // 省略与显式 pinned-value 是同一意图。
    QVERIFY( spec.validateParameters( merged( row.args, { { "binding_mode", "pinned-value" }, { "contract_version", 1 } } ) ).isEmpty() );
    // 严格外部档：顶层 integer 须 JSON 原生整值。
    QCOMPARE( spec.validateExternalArguments( merged( row.args, { { "contract_version", 1.5 } } ) ),
              QStringLiteral( "invalid_integer_representation" ) );
    QCOMPARE( spec.validateParameters( merged( row.args, { { "contract_version", 0 } } ) ), QStringLiteral( "unsupported_version" ) );
    QString field;
    QCOMPARE( spec.validateExternalArguments( merged( row.args, { { "contract_version", "1" } } ), &field ),
              QStringLiteral( "invalid_integer_representation" ) );
    QCOMPARE( field, QStringLiteral( "contract_version" ) );
  }

  // typed 读取工具：纯 Read 的 AiToolSpec-only 工具，不被 compute 族吞掉。
  void readToolIsReadOnlyAiSpec()
  {
    const AiToolSpec read = aiToolSpec( QString::fromLatin1( kReadTool ) );
    QVERIFY( !read.name.isEmpty() );
    QVERIFY( !isAiCapabilityTool( read.name ) );
    QVERIFY( paleo::petrophys_tools::isPetrophysTool( read.name ) && !paleo::petrophys_tools::isPetrophysCurveTool( read.name ) );
    QCOMPARE( read.effects, unsigned( paleo::host::Read ) );
    QCOMPARE( read.effectsForArguments( QJsonObject() ), unsigned( paleo::host::Read ) );
    QVERIFY( !read.requiresLocalOrt && !read.legacyAdapter );
    QVERIFY( read.exposure == CapabilityExposure::Callable );
    QCOMPARE( toolCount( read.name ), 1 );
    const QJsonObject schema = read.toJsonSchema();
    QCOMPARE( schema.value( QStringLiteral( "additionalProperties" ) ).toBool(), false );
    QCOMPARE( schema.value( QStringLiteral( "required" ) ).toArray(), ( QJsonArray{ "operation_id" } ) );
    QCOMPARE( schema.value( QStringLiteral( "properties" ) ).toObject().value( QStringLiteral( "row_count" ) ).toObject()
                  .value( QStringLiteral( "maximum" ) ).toDouble(),
              double( kMaxReadRows ) );
    QCOMPARE( dispatchAiTool( read.name, { { "operation_id", "op-1" } } ).status, AiToolDispatchStatus::Routed );
    QCOMPARE( dispatchAiTool( read.name, { { "operation_id", "op-1" }, { "path", "/x.las" } } ).status,
              AiToolDispatchStatus::Disabled );
    QCOMPARE( dispatchAiTool( read.name, { { "operation_id", "op-1" }, { "port_id", "OUTPUT" } } ).status,
              AiToolDispatchStatus::Disabled );
    // compute 族的 effects 随阶段：publish 需要 CatalogPublish|Presentation；read 恒 Read。
    const AiToolSpec curve = aiToolSpec( QString::fromLatin1( kCurveTool ) );
    QCOMPARE( curve.effectsForArguments( { { "publish_intent", "prepare" } } ),
              unsigned( paleo::host::Read | paleo::host::PrivateStage ) );
    QCOMPARE( curve.effectsForArguments( { { "publish_intent", "publish" } } ),
              unsigned( paleo::host::Read | paleo::host::PrivateStage | paleo::host::CatalogPublish | paleo::host::Presentation ) );
    QCOMPARE( curve.effectsForArguments( { { "publish_intent", "execute" } } ), 0U );
    // 声明面 = 三阶段并集：能力目录 describe（无实参）不会把会发布的工具报成只读；
    // 逐次调用仍按 publish_intent 精确派生（prepare 不带发布效果）。
    QCOMPARE( curve.effects, unsigned( paleo::host::Read | paleo::host::PrivateStage |
                                            paleo::host::CatalogPublish | paleo::host::Presentation ) );
    QCOMPARE( curve.effects, curve.effectsForArguments( { { "publish_intent", "publish" } } ) );
    QVERIFY( curve.effectsForArguments( { { "publish_intent", "prepare" } } ) != curve.effects );
  }

  void readArgumentsAreStrict()
  {
    using paleo::petrophys_tools::ReadArguments;
    using paleo::petrophys_tools::decodeReadArguments;
    ReadArguments read;
    QCOMPARE( decodeReadArguments( { { "operation_id", "op-1" } }, &read ), QString() );
    QCOMPARE( read.operationId, QStringLiteral( "op-1" ) );
    QCOMPARE( read.firstRow, 0 );
    QCOMPARE( read.rowCount, 0 );
    QCOMPARE( decodeReadArguments( { { "operation_id", "op-1" }, { "first_row", 64 }, { "row_count", 16 } }, &read ), QString() );
    QCOMPARE( read.firstRow, 64 );
    QCOMPARE( read.rowCount, 16 );
    QCOMPARE( decodeReadArguments( { { "operation_id", "op-1" }, { "cursor", "128" } }, &read ), QString() );
    QCOMPARE( read.firstRow, 128 );
    const QString invalid = QStringLiteral( "petrophysics_read_page_invalid" );
    QCOMPARE( decodeReadArguments( { { "operation_id", "op-1" }, { "cursor", "128" }, { "first_row", 0 } }, &read ), invalid );
    QCOMPARE( decodeReadArguments( { { "operation_id", "op-1" }, { "first_row", "0" } }, &read ), invalid );
    QCOMPARE( decodeReadArguments( { { "operation_id", "op-1" }, { "first_row", -1 } }, &read ), invalid );
    QCOMPARE( decodeReadArguments( { { "operation_id", "op-1" }, { "first_row", 1.5 } }, &read ), invalid );
    QCOMPARE( decodeReadArguments( { { "operation_id", "op-1" }, { "row_count", 0 } }, &read ), invalid );
    QCOMPARE( decodeReadArguments( { { "operation_id", "op-1" }, { "row_count", kMaxReadRows + 1 } }, &read ), invalid );
    QCOMPARE( decodeReadArguments( { { "operation_id", "op-1" }, { "cursor", "-5" } }, &read ), invalid );
    QCOMPARE( decodeReadArguments( { { "operation_id", "op-1" }, { "cursor", "1.5" } }, &read ), invalid );
    QCOMPARE( decodeReadArguments( { { "operation_id", "op-1" }, { "port_id", "OUTPUT" } }, &read ), invalid );
    QCOMPARE( decodeReadArguments( { { "operation_id", "op-1" }, { "path", "/tmp/x.las" } }, &read ), invalid );
    QCOMPARE( decodeReadArguments( { { "operation_id", "op-1" }, { "approved", true } }, &read ),
              QStringLiteral( "untrusted_authority" ) ); // 读取工具同样不接受自授权限键
    QCOMPARE( decodeReadArguments( QJsonObject{}, &read ), QStringLiteral( "invalid_operation_id" ) );
    QCOMPARE( decodeReadArguments( { { "operation_id", "" } }, &read ), QStringLiteral( "invalid_operation_id" ) );
    QCOMPARE( decodeReadArguments( { { "operation_id", "../ops/1" } }, &read ), QStringLiteral( "invalid_operation_id" ) );
    QCOMPARE( decodeReadArguments( { { "operation_id", 5 } }, &read ), QStringLiteral( "invalid_operation_id" ) );
    QCOMPARE( paleo::petrophys_tools::validatePetrophysToolArguments( QStringLiteral( "paleo.other" ), QJsonObject() ),
              QStringLiteral( "tool_not_found" ) );
    // 枚举能力不读样本：纯就绪码只看阶段与 provider 在场。
    const QString curve = QString::fromLatin1( kCurveTool );
    using paleo::petrophys_tools::petrophysReadinessCode;
    QVERIFY( petrophysReadinessCode( nullptr, QString(), false, curve, { { "publish_intent", "publish" } }, true ).isEmpty() );
    QCOMPARE( petrophysReadinessCode( nullptr, QString(), false, curve, { { "publish_intent", "prepare" } }, false ),
              QStringLiteral( "catalog_unavailable" ) );
    QVERIFY( petrophysReadinessCode( nullptr, QString(), false, curve, { { "publish_intent", "compute-only" } }, false ).isEmpty() );
    QVERIFY( petrophysReadinessCode( nullptr, QString(), false, QString::fromLatin1( kReadTool ), QJsonObject(), false ).isEmpty() );
  }
};

PALEO_QTEST_GUILESS_MAIN( TestJ1PetrophysContract )
#include "tst_j1_petrophys_contract.moc"
