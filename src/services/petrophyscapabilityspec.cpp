// 层：数据
// services/petrophyscapabilityspec.cpp — 见 petrophyscapabilityspec.h。
#include "petrophyscapabilityspec.h"

namespace paleo::petrophys_atom
{
namespace
{

// 无默认值：缺省时既不报缺也不补值——是否必填由合同按公式/模式判定。
AlgorithmParamField optionalParam( const QString &name, AlgorithmParamField::Type type )
{
  AlgorithmParamField field;
  field.key = name;
  field.type = type;
  field.required = false;
  field.applyDefaultWhenAbsent = false;
  return field;
}

AlgorithmParamField mandatoryParam( const QString &name, AlgorithmParamField::Type type )
{
  // 必填且无默认值：validateAndFillParams 对缺席直接报 missing_required。
  AlgorithmParamField field = optionalParam( name, type );
  field.required = true;
  return field;
}

AlgorithmParamField doubleParam( const QString &name, bool hasMin, double minimum )
{
  AlgorithmParamField field = optionalParam( name, AlgorithmParamField::Double );
  field.hasMin = hasMin;
  field.minValue = minimum;
  return field;
}

AlgorithmParamField defaultedDouble( const QString &name, double value )
{
  AlgorithmParamField field = optionalParam( name, AlgorithmParamField::Double );
  field.applyDefaultWhenAbsent = true;
  field.defaultValue = value;
  return field;
}

AlgorithmParamField listParam( const QString &name, const QStringList &values, const QString &def )
{
  AlgorithmParamField field = optionalParam( name, AlgorithmParamField::InList );
  if( !def.isEmpty() )
  {
    field.applyDefaultWhenAbsent = true;
    field.defaultValue = def;
  }
  for( const auto &value : values )
  {
    AlgorithmParamOption option;
    option.label = value;
    option.value = value;
    field.options.append( option );
  }
  return field;
}

void appendDensityKeys( QStringList *keys )
{
  *keys << QString::fromLatin1( key::kRhoMa ) << QString::fromLatin1( key::kRhoFluid )
        << QString::fromLatin1( key::kDensityUnit );
}

AlgoPort rolePort( Role role, const QString &unitFamily )
{
  AlgoPort port;
  port.id = roleId( role );
  port.kind = QStringLiteral( "curve" );
  port.required = false; // 具体角色由公式决定
  port.axis = QStringLiteral( "MD" );
  port.constraints = { { QStringLiteral( "unitFamily" ), unitFamily },
                       { QStringLiteral( "selection" ), QStringLiteral( "host_resolved_input_ref" ) } };
  return port;
}

AlgoPort filePort( const QString &id, const QString &extension, const QString &resultType )
{
  AlgoPort port;
  port.id = id;
  port.kind = QStringLiteral( "file" );
  port.required = true;
  port.unit = QString::fromLatin1( kOutputUnit );
  port.axis = QStringLiteral( "MD" );
  port.constraints = { { QStringLiteral( "fileExtension" ), extension },
                       { QStringLiteral( "resultType" ), resultType },
                       { QStringLiteral( "maxBytes" ),
                         QVariant::fromValue<qlonglong>( kMaxOutputBytes ) } };
  return port;
}

} // namespace

QVector<FormulaContract> formulaContracts()
{
  return {
      { Formula::VshLinear, "vsh_linear", "Vsh from GR (linear gamma-ray index)", { Role::GR } },
      { Formula::VshLarionovYoung, "vsh_larionov_young", "Vsh from GR (Larionov, young rocks)", { Role::GR } },
      { Formula::VshLarionovOld, "vsh_larionov_old", "Vsh from GR (Larionov, old rocks)", { Role::GR } },
      { Formula::VshClavier, "vsh_clavier", "Vsh from GR (Clavier)", { Role::GR } },
      { Formula::PhiDensity, "phi_density", "Density porosity", { Role::RHOB } },
      { Formula::PhiNeutron, "phi_neutron", "Neutron porosity", { Role::NPHI } },
      { Formula::PhiSonicWyllie, "phi_sonic_wyllie", "Sonic porosity (Wyllie time-average)", { Role::DT } },
      { Formula::SwArchie, "sw_archie", "Water saturation (Archie)", { Role::RT, Role::PHI } }
  };
}

bool formulaFromId( const QString &id, Formula *formula )
{
  for( const FormulaContract &contract : formulaContracts() )
  {
    if( id != QLatin1String( contract.id ) )
      continue;
    if( formula )
      *formula = contract.formula;
    return true;
  }
  return false;
}

QString formulaId( Formula formula )
{
  for( const FormulaContract &contract : formulaContracts() )
    if( contract.formula == formula )
      return QString::fromLatin1( contract.id );
  return {};
}

QString formulaLabel( Formula formula )
{
  for( const FormulaContract &contract : formulaContracts() )
    if( contract.formula == formula )
      return QString::fromLatin1( contract.label );
  return {};
}

QString roleId( Role role )
{
  switch( role )
  {
  case Role::GR:
    return QStringLiteral( "GR" );
  case Role::RHOB:
    return QStringLiteral( "RHOB" );
  case Role::NPHI:
    return QStringLiteral( "NPHI" );
  case Role::DT:
    return QStringLiteral( "DT" );
  case Role::RT:
    return QStringLiteral( "RT" );
  case Role::PHI:
    return QStringLiteral( "PHI" );
  }
  return {};
}

bool roleFromId( const QString &id, Role *role )
{
  for( const Role candidate : { Role::GR, Role::RHOB, Role::NPHI, Role::DT, Role::RT, Role::PHI } )
  {
    if( id != roleId( candidate ) )
      continue;
    if( role )
      *role = candidate;
    return true;
  }
  return false;
}

QVector<Role> rolesForFormula( Formula formula, bool archieInlineDensity )
{
  if( formula != Formula::SwArchie )
  {
    for( const FormulaContract &contract : formulaContracts() )
      if( contract.formula == formula )
        return contract.roles;
    return {};
  }
  // Archie：RT 恒为第一角色；第二角色由孔隙度来源决定。
  return archieInlineDensity ? QVector<Role>{ Role::RT, Role::RHOB }
                             : QVector<Role>{ Role::RT, Role::PHI };
}

bool isVshFormula( Formula formula )
{
  return formula == Formula::VshLinear || formula == Formula::VshLarionovYoung ||
         formula == Formula::VshLarionovOld || formula == Formula::VshClavier;
}

QStringList optionalParams()
{
  return { QString::fromLatin1( key::kOutputDescription ), QString::fromLatin1( key::kQcBandEnabled ),
           QString::fromLatin1( key::kQcLo ), QString::fromLatin1( key::kQcHi ),
           QString::fromLatin1( key::kSwClampToOne ) };
}

bool paramMinimumExclusive( const QString &name )
{
  return name == QLatin1String( key::kArchieA ) || name == QLatin1String( key::kArchieM ) ||
         name == QLatin1String( key::kArchieN ) || name == QLatin1String( key::kRw );
}

QStringList applicableParams( Formula formula, bool archieInlineDensity )
{
  // Archie 两种孔隙度来源的键都在闭合集合内；哪一侧必填、哪一侧禁止由
  // requiredParams 按模式判定，这里不按来源裁剪。
  Q_UNUSED( archieInlineDensity )
  QStringList keys{ QString::fromLatin1( key::kFormula ), QString::fromLatin1( key::kOutputMnemonic ) };
  for( const QString &name : optionalParams() )
  {
    // SW_CLAMP_TO_ONE 只属于 Archie；出现在其它公式里按未知参数拒绝，不静默忽略。
    if( name == QLatin1String( key::kSwClampToOne ) && formula != Formula::SwArchie )
      continue;
    keys.append( name );
  }
  if( isVshFormula( formula ) )
    keys << QString::fromLatin1( key::kGrBaselineMode ) << QString::fromLatin1( key::kGrMin )
         << QString::fromLatin1( key::kGrMax ) << QString::fromLatin1( key::kGrBaselineUnit );
  if( formula == Formula::PhiDensity || formula == Formula::SwArchie )
    appendDensityKeys( &keys );
  if( formula == Formula::PhiNeutron )
    keys << QString::fromLatin1( key::kNeutronUnit );
  if( formula == Formula::PhiSonicWyllie )
    keys << QString::fromLatin1( key::kDtMa ) << QString::fromLatin1( key::kDtFluid )
         << QString::fromLatin1( key::kSonicUnit ) << QString::fromLatin1( key::kCp );
  if( formula == Formula::SwArchie )
    keys << QString::fromLatin1( key::kArchiePorositySource ) << QString::fromLatin1( key::kArchieA )
         << QString::fromLatin1( key::kArchieM ) << QString::fromLatin1( key::kArchieN )
         << QString::fromLatin1( key::kRw ) << QString::fromLatin1( key::kRwUnit )
         << QString::fromLatin1( key::kPorosityUnit );
  return keys;
}

QStringList requiredParams( Formula formula, bool archieInlineDensity,
                            const QString &grBaselineMode, bool *ok )
{
  bool modeValid = true;
  QStringList keys{ QString::fromLatin1( key::kFormula ), QString::fromLatin1( key::kOutputMnemonic ) };
  if( isVshFormula( formula ) )
  {
    keys << QString::fromLatin1( key::kGrBaselineMode );
    if( grBaselineMode == QLatin1String( kBaselineFixed ) )
      keys << QString::fromLatin1( key::kGrMin ) << QString::fromLatin1( key::kGrMax )
           << QString::fromLatin1( key::kGrBaselineUnit );
    else if( grBaselineMode != QLatin1String( kBaselineWindowExtrema ) )
      modeValid = false;
  }
  if( formula == Formula::PhiDensity || ( formula == Formula::SwArchie && archieInlineDensity ) )
    appendDensityKeys( &keys );
  if( formula == Formula::PhiNeutron )
    keys << QString::fromLatin1( key::kNeutronUnit );
  if( formula == Formula::PhiSonicWyllie )
    keys << QString::fromLatin1( key::kDtMa ) << QString::fromLatin1( key::kDtFluid )
         << QString::fromLatin1( key::kSonicUnit ) << QString::fromLatin1( key::kCp );
  if( formula == Formula::SwArchie )
  {
    keys << QString::fromLatin1( key::kArchiePorositySource ) << QString::fromLatin1( key::kArchieA )
         << QString::fromLatin1( key::kArchieM ) << QString::fromLatin1( key::kArchieN )
         << QString::fromLatin1( key::kRw ) << QString::fromLatin1( key::kRwUnit );
    if( !archieInlineDensity )
      keys << QString::fromLatin1( key::kPorosityUnit );
  }
  if( ok )
    *ok = modeValid;
  return keys;
}

CapabilitySpec petrophysCurveCapabilitySpec()
{
  CapabilitySpec spec;
  spec.capabilityId = QLatin1String( kCapabilityId );
  spec.contractVersion = kContractVersion;
  spec.kind = CapabilityKind::Compute;
  spec.algorithmId = QLatin1String( kAlgorithmId );
  spec.algorithmContractVersion = kAlgorithmContractVersion;
  spec.exposure = CapabilityExposure::Callable;
  spec.exposureReason = QStringLiteral(
      "one explicit well, a declared-MD sample window and one of eight named petrophysics "
      "kernels over host-resolved managed curve references; prepare freezes a bounded numeric "
      "snapshot, compute-only keeps a private LAS+QC output set, publish only commits an "
      "already computed source operation" );
  spec.aliases = { QString::fromLatin1( kToolName ) };
  spec.publishEffect = QStringLiteral( "optional" );
  spec.cancelSupported = true;
  spec.resumeSupported = false; // 无检查点；可从冻结快照确定性重跑
  spec.restartable = true;
  spec.operatorShapes = { QStringLiteral( "md-window:scalar" ) };
  return spec;
}

void appendPetrophysCurveSpec( QVector<AlgorithmSpec> *specs )
{
  if( !specs )
    return;
  AlgorithmSpec spec;
  spec.id = QLatin1String( kAlgorithmId );
  spec.displayName = QStringLiteral( "Petrophysics curve (agent v1)" );
  spec.engine = QStringLiteral( "native_cpp" );
  spec.complete = true;
  spec.contractVersion = kAlgorithmContractVersion;
  spec.implementationVersion = QLatin1String( kImplementationVersion );
  spec.executionShape = AlgorithmExecutionShape::Scalar;
  spec.reproducibility = AlgorithmReproducibility::Deterministic;
  spec.cancelSupported = true;
  spec.inputs = { rolePort( Role::GR, QStringLiteral( "gamma_ray_response" ) ),
                  rolePort( Role::RHOB, QStringLiteral( "density" ) ),
                  rolePort( Role::NPHI, QStringLiteral( "porosity" ) ),
                  rolePort( Role::DT, QStringLiteral( "acoustic_slowness" ) ),
                  rolePort( Role::RT, QStringLiteral( "resistivity" ) ),
                  rolePort( Role::PHI, QStringLiteral( "porosity" ) ) };
  spec.outputs = { filePort( QString::fromLatin1( kOutputPort ), QStringLiteral( "las" ),
                             QStringLiteral( "agent_result/las" ) ),
                   filePort( QString::fromLatin1( kQcPort ), QStringLiteral( "json" ),
                             QStringLiteral( "agent_result/json" ) ) };
  QStringList formulas;
  for( const FormulaContract &contract : formulaContracts() )
    formulas.append( QString::fromLatin1( contract.id ) );
  AlgorithmParamField formula = listParam( QString::fromLatin1( key::kFormula ), formulas, QString() );
  formula.required = true; // 闭合公式集合；无默认公式
  spec.params = { formula,
                  mandatoryParam( QString::fromLatin1( key::kOutputMnemonic ), AlgorithmParamField::String ),
                  optionalParam( QString::fromLatin1( key::kOutputDescription ), AlgorithmParamField::String ),
                  listParam( QString::fromLatin1( key::kQcBandEnabled ), { QStringLiteral( "true" ), QStringLiteral( "false" ) },
                             QStringLiteral( "true" ) ),
                  defaultedDouble( QString::fromLatin1( key::kQcLo ), 0.0 ),
                  defaultedDouble( QString::fromLatin1( key::kQcHi ), 1.0 ),
                  listParam( QString::fromLatin1( key::kGrBaselineMode ),
                             { QString::fromLatin1( kBaselineFixed ), QString::fromLatin1( kBaselineWindowExtrema ) },
                             QString() ),
                  doubleParam( QString::fromLatin1( key::kGrMin ), false, 0.0 ),
                  doubleParam( QString::fromLatin1( key::kGrMax ), false, 0.0 ),
                  optionalParam( QString::fromLatin1( key::kGrBaselineUnit ), AlgorithmParamField::String ),
                  doubleParam( QString::fromLatin1( key::kRhoMa ), false, 0.0 ),
                  doubleParam( QString::fromLatin1( key::kRhoFluid ), false, 0.0 ),
                  optionalParam( QString::fromLatin1( key::kDensityUnit ), AlgorithmParamField::String ),
                  doubleParam( QString::fromLatin1( key::kDtMa ), false, 0.0 ),
                  doubleParam( QString::fromLatin1( key::kDtFluid ), false, 0.0 ),
                  optionalParam( QString::fromLatin1( key::kSonicUnit ), AlgorithmParamField::String ),
                  doubleParam( QString::fromLatin1( key::kCp ), true, 1.0 ),
                  optionalParam( QString::fromLatin1( key::kNeutronUnit ), AlgorithmParamField::String ),
                  listParam( QString::fromLatin1( key::kArchiePorositySource ),
                             { QString::fromLatin1( kPorosityPhiCurve ), QString::fromLatin1( kPorosityDensityInline ) },
                             QString() ),
                  optionalParam( QString::fromLatin1( key::kPorosityUnit ), AlgorithmParamField::String ),
                  doubleParam( QString::fromLatin1( key::kArchieA ), true, 0.0 ),
                  doubleParam( QString::fromLatin1( key::kArchieM ), true, 0.0 ),
                  doubleParam( QString::fromLatin1( key::kArchieN ), true, 0.0 ),
                  doubleParam( QString::fromLatin1( key::kRw ), true, 0.0 ),
                  optionalParam( QString::fromLatin1( key::kRwUnit ), AlgorithmParamField::String ),
                  listParam( QString::fromLatin1( key::kSwClampToOne ), { QStringLiteral( "true" ), QStringLiteral( "false" ) },
                             QStringLiteral( "true" ) ) };
  specs->append( spec );
}

} // namespace paleo::petrophys_atom
