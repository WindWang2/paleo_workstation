// 层：功能
// ai/chat/petrophystools.cpp — 见 petrophystools.h。
#include "petrophystools.h"
#include "../../catalog/datacatalog.h"
#include "../../catalog/datacatalog_api.h"
#include "domaintools.h"
#include "io/areamodel.h"
#include "services/petrophysatomcontract.h"
#include "services/petrophysatomresult.h"
#include "services/petrophyscapabilityspec.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QSet>

#include <cmath>
#include <limits>

namespace paleo::petrophys_tools
{

namespace
{

using namespace paleo::petrophys_atom;

const double kUnbounded = std::numeric_limits<double>::quiet_NaN();

QJsonObject stringSchema( const QString &description, const QStringList &values = {} )
{
  QJsonObject schema{ { QStringLiteral( "type" ), QStringLiteral( "string" ) },
                      { QStringLiteral( "description" ), description } };
  if( !values.isEmpty() )
  {
    QJsonArray allowed;
    for( const QString &value : values )
      allowed.append( value );
    schema.insert( QStringLiteral( "enum" ), allowed );
  }
  return schema;
}

QJsonObject integerSchema( const QString &description, double minimum, double maximum )
{
  QJsonObject schema{ { QStringLiteral( "type" ), QStringLiteral( "integer" ) },
                      { QStringLiteral( "description" ), description } };
  if( std::isfinite( minimum ) )
    schema.insert( QStringLiteral( "minimum" ), minimum );
  if( std::isfinite( maximum ) )
    schema.insert( QStringLiteral( "maximum" ), maximum );
  return schema;
}

QString paramDescription( const QString &name )
{
  // 只是说明文字；键、枚举、值域与默认值一律由 AlgorithmSpec 投影。
  static const QHash<QString, QString> descriptions{
      { QString::fromLatin1( key::kFormula ),
        QObject::tr( "闭合公式 id（八种之一；无默认公式，不接受表达式或函数名）" ) },
      { QString::fromLatin1( key::kOutputMnemonic ),
        QObject::tr( "输出曲线助记符：[A-Za-z0-9_]{1,16}" ) },
      { QString::fromLatin1( key::kOutputDescription ),
        QObject::tr( "输出曲线描述（可省略；缺省为公式标签）" ) },
      { QString::fromLatin1( key::kGrBaselineMode ),
        QObject::tr( "GR 基线：fixed=显式 GR_MIN/GR_MAX；window_extrema=本次选中窗口内非空 GR 的极值"
                     "（继承 GR 曲线单位，不是全井纯砂/泥岩基线）" ) },
      { QString::fromLatin1( key::kGrMin ), QObject::tr( "GR 基线下限（fixed 模式必填；须 GR_MAX > GR_MIN）" ) },
      { QString::fromLatin1( key::kGrMax ), QObject::tr( "GR 基线上限（fixed 模式必填；须 GR_MAX > GR_MIN）" ) },
      { QString::fromLatin1( key::kGrBaselineUnit ),
        QObject::tr( "GR 基线单位（fixed 模式必填；须与 GR 曲线声明单位一致，API/计数率等不可互换）" ) },
      { QString::fromLatin1( key::kRhoMa ), QObject::tr( "骨架密度 ρma（须 ρma > ρf）" ) },
      { QString::fromLatin1( key::kRhoFluid ), QObject::tr( "流体密度 ρf（须 ρma > ρf）" ) },
      { QString::fromLatin1( key::kDensityUnit ),
        QObject::tr( "RHO_MA 与 RHO_FLUID 的单位：G/CC 或 KG/M3（必填；与密度曲线单位一起确定换算）" ) },
      { QString::fromLatin1( key::kDtMa ), QObject::tr( "骨架声波时差 Δtma（须 Δtf > Δtma）" ) },
      { QString::fromLatin1( key::kDtFluid ), QObject::tr( "流体声波时差 Δtf（须 Δtf > Δtma）" ) },
      { QString::fromLatin1( key::kSonicUnit ),
        QObject::tr( "DT_MA 与 DT_FLUID 的单位：US/M 或 US/FT（必填；与声波曲线单位一起确定换算）" ) },
      { QString::fromLatin1( key::kCp ), QObject::tr( "Wyllie 压实校正因子 Cp（无量纲，≥1；1=不校正）" ) },
      { QString::fromLatin1( key::kNeutronUnit ),
        QObject::tr( "NPHI 曲线的声明单位：% / PERCENT / PCT / PU 或 V/V / DEC / DECIMAL / FRACTION（须与曲线一致）" ) },
      { QString::fromLatin1( key::kArchiePorositySource ),
        QObject::tr( "孔隙度来源：phi_curve=PHI 角色曲线；density_inline=由 RHOB 角色与密度常数内联计算"
                     "（同一原子内的两步既有核）" ) },
      { QString::fromLatin1( key::kPorosityUnit ),
        QObject::tr( "PHI 曲线的声明单位（词表同 NEUTRON_UNIT；phi_curve 必填）" ) },
      { QString::fromLatin1( key::kArchieA ), QObject::tr( "Archie a（无量纲，>0）" ) },
      { QString::fromLatin1( key::kArchieM ), QObject::tr( "Archie 胶结指数 m（无量纲，>0）" ) },
      { QString::fromLatin1( key::kArchieN ), QObject::tr( "Archie 饱和度指数 n（无量纲，>0）" ) },
      { QString::fromLatin1( key::kRw ), QObject::tr( "地层水电阻率 Rw（>0）" ) },
      { QString::fromLatin1( key::kRwUnit ),
        QObject::tr( "RW 单位：OHM.M / OHMM / OHM-M 或 OHM.FT / OHMFT / OHM-FT（必填；须与 RT 曲线同族）" ) },
      { QString::fromLatin1( key::kSwClampToOne ), QObject::tr( "是否把 Sw 钳制到 ≤1（缺省 true）" ) },
      { QString::fromLatin1( key::kQcBandEnabled ), QObject::tr( "是否统计越界区间（缺省 true）" ) },
      { QString::fromLatin1( key::kQcLo ), QObject::tr( "QC 越界带下限（缺省 0；是显式默认而非专家阈值）" ) },
      { QString::fromLatin1( key::kQcHi ), QObject::tr( "QC 越界带上限（缺省 1；是显式默认而非专家阈值）" ) }
  };
  return descriptions.value( name );
}

// AlgorithmSpec 字段 → JSON schema：枚举、值域、默认值单源投影。
QJsonObject paramSchema( const AlgorithmParamField &field )
{
  QJsonObject schema;
  switch( field.type )
  {
  case AlgorithmParamField::Double:
    schema.insert( QStringLiteral( "type" ), QStringLiteral( "number" ) );
    break;
  case AlgorithmParamField::Int:
    schema.insert( QStringLiteral( "type" ), QStringLiteral( "integer" ) );
    break;
  default:
    schema.insert( QStringLiteral( "type" ), QStringLiteral( "string" ) );
    break;
  }
  if( field.hasMin )
    // AlgorithmParamField 只有含端点下界；合同为严格 > 0 的核输入投影成 exclusiveMinimum。
    schema.insert( paramMinimumExclusive( field.key ) ? QStringLiteral( "exclusiveMinimum" )
                                              : QStringLiteral( "minimum" ),
                   field.minValue );
  if( field.hasMax )
    schema.insert( QStringLiteral( "maximum" ), field.maxValue );
  if( !field.options.isEmpty() )
  {
    QJsonArray allowed;
    for( const AlgorithmParamOption &option : field.options )
      allowed.append( option.value.toString() );
    schema.insert( QStringLiteral( "enum" ), allowed );
  }
  if( field.applyDefaultWhenAbsent && field.defaultValue.isValid() )
    schema.insert( QStringLiteral( "default" ), QJsonValue::fromVariant( field.defaultValue ) );
  schema.insert( QStringLiteral( "description" ), paramDescription( field.key ) );
  return schema;
}

QStringList allRoleIds()
{
  QStringList roles;
  for( const Role role : { Role::GR, Role::RHOB, Role::NPHI, Role::DT, Role::RT, Role::PHI } )
    roles.append( roleId( role ) );
  return roles;
}

QJsonObject inputsSchema()
{
  QStringList notes;
  for( const FormulaContract &contract : formulaContracts() )
  {
    QStringList roles;
    for( Role role : rolesForFormula( contract.formula, false ) )
      roles.append( roleId( role ) );
    QString note = QString::fromLatin1( contract.id ) + QLatin1Char( '=' ) + roles.join( QLatin1Char( '+' ) );
    if( contract.formula == Formula::SwArchie )
    {
      roles.last() = roleId( Role::RHOB );
      note += QStringLiteral( "（density_inline 时 " ) + roles.join( QLatin1Char( '+' ) ) + QLatin1Char( ')' );
    }
    notes.append( note );
  }
  // WellRef 是对象（与解码器同口径）：九个键必填、类型固定、不收额外键。
  QJsonObject wellRefProperties;
  for( const char *key : { "document_id", "catalog_entity_id", "model_store_id", "model_store_identity",
                          "model_generation", "model_well_id", "model_head" } )
    wellRefProperties.insert( QLatin1String( key ), stringSchema( QObject::tr( "宿主返回的原样值" ) ) );
  wellRefProperties.insert( QStringLiteral( "contract_version" ), integerSchema( QObject::tr( "宿主返回的原样值" ), 1, 1 ) );
  wellRefProperties.insert( QStringLiteral( "model_available" ), QJsonObject{ { QStringLiteral( "type" ), QStringLiteral( "boolean" ) } } );
  return { { QStringLiteral( "well_ref" ),
             QJsonObject{ { QStringLiteral( "type" ), QStringLiteral( "object" ) },
                           { QStringLiteral( "additionalProperties" ), false },
                           { QStringLiteral( "required" ), QJsonArray::fromStringList( wellRefProperties.keys() ) },
                           { QStringLiteral( "properties" ), wellRefProperties },
                           { QStringLiteral( "description" ),
                             QObject::tr( "wells/well_details 返回的 WellRef 原样对象（contract_version / document_id / "
                                          "catalog_entity_id / model_store_id / model_store_identity / model_generation / "
                                          "model_well_id / model_head / model_available）" ) } } },
           { QStringLiteral( "roles" ),
             QJsonObject{ { QStringLiteral( "type" ), QStringLiteral( "object" ) },
                           { QStringLiteral( "minProperties" ), 1 },
                           { QStringLiteral( "maxProperties" ), kMaxRoles },
                           { QStringLiteral( "additionalProperties" ),
                             QJsonObject{ { QStringLiteral( "type" ), QStringLiteral( "object" ) },
                                           { QStringLiteral( "description" ),
                                             QObject::tr( "well_curves 返回的 metadataReady=true 的 input_ref 原样对象" ) } } },
                           { QStringLiteral( "description" ),
                             QObject::tr( "曲线角色键 ∈ {%1}，恰为公式所需角色；各角色须同一 MD 基准，跨来源须带同一"
                                           "已确认 wellbore_key。公式→角色：%2" )
                                 .arg( allRoleIds().join( QLatin1String( ", " ) ),
                                       notes.join( QLatin1String( "; " ) ) ) } } },
           { QStringLiteral( "driver_role" ),
             stringSchema( QObject::tr( "输出采样轴所属角色（两角色公式必填）：其它角色精确同轴直接复用；同基准"
                                        "不同网格先做确定的米/英尺换算再无外推线性重采样" ),
                           allRoleIds() ) },
           { QStringLiteral( "window" ),
             QJsonObject{ { QStringLiteral( "type" ), QStringLiteral( "object" ) },
                           { QStringLiteral( "additionalProperties" ), false },
                           { QStringLiteral( "required" ), QJsonArray{ QStringLiteral( "first_sample" ),
                                                                       QStringLiteral( "sample_count" ) } },
                           { QStringLiteral( "properties" ),
                             QJsonObject{ { QStringLiteral( "first_sample" ),
                                            integerSchema( QObject::tr( "起始样本下标（0 起；各角色同一索引窗，"
                                                                        "须 first+count ≤ input_ref.total_samples）" ),
                                                           0, kUnbounded ) },
                                          { QStringLiteral( "sample_count" ),
                                            integerSchema( QObject::tr( "样本数（每角色上限 %1）" ).arg( kMaxSamplesPerRole ),
                                                           1, kMaxSamplesPerRole ) } } } } },
           { QStringLiteral( "processed" ),
             QJsonObject{ { QStringLiteral( "type" ), QStringLiteral( "boolean" ) },
                           { QStringLiteral( "description" ),
                             QObject::tr( "true 读处理值（人工修改已应用），false 读原始值；两种模式都保留质量位" ) } } },
           { QStringLiteral( "source_operation_id" ),
             stringSchema( QObject::tr( "compute-only：prepare 的持久 operationId；publish：已计算操作的 operationId"
                                        "（继承阶段唯一输入）" ) ) } };
}

AiToolSpec curveTool()
{
  AiToolSpec tool;
  tool.name = QString::fromLatin1( kCurveTool );
  tool.title = QObject::tr( "测井岩石物理曲线" );
  tool.description = QObject::tr(
      "对一口明确的井、一个已声明 MD 的有限采样窗，用闭合的八种命名公式之一计算一条派生曲线："
      "GR 线性 / Larionov 年轻岩 / Larionov 老岩 / Clavier 泥质含量（Vsh）、密度 / 中子 / 声波 Wyllie "
      "孔隙度、Archie 含水饱和度。先用 query_project（wells/well_details 取 WellRef，well_curves 取 "
      "metadataReady=true 的 input_ref），再显式给出角色、驱动轴、raw/processed、采样 first/count 与全部"
      "地质常数（值+单位）；单位只按已声明词表确定换算，不猜。prepare 物化有界数值快照并回包冻结事实，"
      "返回持久 operationId；compute-only 只接受 prepare 的 source_operation_id（重启后仍按同一冻结输入"
      "计算）；publish 成组提交 LAS+QC 为受管 agent_result 版本，不重复计算。成果是受管计算曲线，不写入 "
      "Data_service 测井模型，不自动设主选、编辑地层或改变显示。" );
  tool.requiresLocalOrt = false;
  // 声明面取三阶段的并集：能力目录 describe（无实参）不能把会发布的工具报成只读；
  // 逐次调用的效果仍由 effectsForArguments 按 publish_intent 精确派生。
  tool.effects = paleo::host::computeEffects( QStringLiteral( "publish" ) );
  tool.parameters = {
      { QStringLiteral( "client_request_id" ), QStringLiteral( "string" ),
        QObject::tr( "调用方请求号（同一意图的幂等键；重放返回原操作事实）" ), true },
      { QStringLiteral( "publish_intent" ), QStringLiteral( "string" ),
        QObject::tr( "执行阶段：prepare 物化有界数值快照并回包冻结事实；compute-only 按冻结快照计算（私有"
                     "成果，不发布）；publish 成组提交已计算的 LAS+QC" ),
        true, { QStringLiteral( "prepare" ), QStringLiteral( "compute-only" ), QStringLiteral( "publish" ) } },
      { QStringLiteral( "inputs" ), QStringLiteral( "object" ),
        QObject::tr( "prepare：{well_ref, roles, driver_role, window, processed}；compute-only/publish："
                     "{source_operation_id}" ),
        true },
      { QStringLiteral( "parameters" ), QStringLiteral( "object" ),
        QObject::tr( "prepare 必填：公式与显式地质常数（值+单位；形状见 parameters.properties，默认值只来自 "
                     "AlgorithmSpec）；compute-only/publish 省略" ),
        false },
      { QStringLiteral( "contract_version" ), QStringLiteral( "integer" ),
        QObject::tr( "能力契约版本；缺省 1（v1 仅接受 1）" ), false },
      { QStringLiteral( "binding_mode" ), QStringLiteral( "string" ),
        QObject::tr( "绑定模式；v1 仅支持 pinned-value（可省略，省略等同 pinned-value）" ), false,
        { QStringLiteral( "pinned-value" ) } } // v1 只支持这一种，schema 不宣传会被拒的取值
  };
  tool.resultSchemaJson = QStringLiteral(
      R"({"type":"object","required":["code"],"properties":{"ok":{"type":"boolean"},"code":{"type":"string"},"operationId":{"type":"string"},"execution":{"type":"string"},"commitState":{"type":"string"},"presentation":{"type":"string"},"computeCount":{"type":"integer"},"resultRef":{"type":"object"},"commitReceiptRef":{"type":"string"},"requestHash":{"type":"string"},"frozen":{"type":"object"}}})");
  return tool;
}

AiToolSpec readTool()
{
  AiToolSpec tool;
  tool.name = QString::fromLatin1( kCurveReadTool );
  tool.title = QObject::tr( "读取岩石物理曲线成果" );
  tool.description = QObject::tr(
      "只读：按行读取 paleo.petrophysics_curve 已计算或已发布成果（OUTPUT）中的实际 MD、数值与缺测状态，"
      "并带回 QC 摘要。只接受 operation_id 与有限行窗或上一页 cursor，不收路径；沿宿主当前授权与成果认证链"
      "读取，原数值来源离线也可读。读取不触发计算、发布或显示；成果不属本能力或认证不符时明确报错。" );
  tool.requiresLocalOrt = false;
  tool.effects = paleo::host::Read;
  tool.parameters = {
      { QStringLiteral( "operation_id" ), QStringLiteral( "string" ),
        QObject::tr( "paleo.petrophysics_curve 返回的 operationId（已计算或已发布）" ), true },
      { QStringLiteral( "first_row" ), QStringLiteral( "integer" ),
        QObject::tr( "起始行（0 起；缺省 0；给了 cursor 时须省略）" ), false, {}, 0, kUnbounded },
      { QStringLiteral( "row_count" ), QStringLiteral( "integer" ),
        QObject::tr( "每页行数（1–%1，缺省 %2）" ).arg( kMaxReadRows ).arg( kDefaultReadRows ), false, {}, 1,
        double( kMaxReadRows ) },
      { QStringLiteral( "cursor" ), QStringLiteral( "string" ),
        QObject::tr( "上一页的 next_cursor（继续读同一成果；成果已变化时报 result_changed）" ), false }
  };
  tool.resultSchemaJson = QStringLiteral(
      R"({"type":"object","required":["code"],"properties":{"ok":{"type":"boolean"},"code":{"type":"string"},"operation_id":{"type":"string"},"formula":{"type":"string"},"curve":{"type":"object"},"artifact":{"type":"object"},"page":{"type":"object"},"rows":{"type":"array","items":{"type":"object"}},"qc":{"type":"object"}}})");
  return tool;
}

} // namespace

void appendAgentPetrophysTools( QVector<AiToolSpec> &specs )
{
  specs.append( curveTool() );
  specs.append( readTool() );
}

bool isPetrophysTool( const QString &name )
{
  return isPetrophysCurveTool( name ) || name == QLatin1String( kCurveReadTool );
}

bool isPetrophysCurveTool( const QString &name )
{
  return name == QLatin1String( kCurveTool );
}

QJsonObject petrophysToolSchema( const QString &name )
{
  // 信封骨架就地构建（不经 AiToolSpec::toJsonSchema——那会按名委派回本函数）。
  Q_UNUSED( name )
  const AiToolSpec envelope = curveTool();
  QJsonObject schema{ { QStringLiteral( "type" ), QStringLiteral( "object" ) } };
  QJsonObject properties;
  QJsonArray required;
  for( const AiToolParamSpec &parameter : envelope.parameters )
  {
    properties.insert( parameter.name, parameter.toJsonSchema() );
    if( parameter.required )
      required.append( parameter.name );
  }
  QJsonObject inputs = properties.value( QStringLiteral( "inputs" ) ).toObject();
  inputs.insert( QStringLiteral( "additionalProperties" ), false );
  inputs.insert( QStringLiteral( "properties" ), inputsSchema() );
  properties.insert( QStringLiteral( "inputs" ), inputs );
  QJsonObject parameters = properties.value( QStringLiteral( "parameters" ) ).toObject();
  parameters.insert( QStringLiteral( "additionalProperties" ), false );
  QJsonObject parameterProperties;
  for( const AlgorithmParamField &field : AlgorithmSpecRegistry::specAtVersion(
           QString::fromLatin1( kAlgorithmId ), kAlgorithmContractVersion ).params )
    parameterProperties.insert( field.key, paramSchema( field ) );
  parameters.insert( QStringLiteral( "properties" ), parameterProperties );
  properties.insert( QStringLiteral( "parameters" ), parameters );
  schema.insert( QStringLiteral( "properties" ), properties );
  schema.insert( QStringLiteral( "required" ), required );
  schema.insert( QStringLiteral( "additionalProperties" ), false );
  return schema;
}

QString validatePetrophysToolArguments( const QString &name, const QJsonObject &arguments )
{
  if( isPetrophysCurveTool( name ) )
  {
    CurveRequest request;
    return decodeCurveRequest( arguments, &request );
  }
  if( name == QLatin1String( kCurveReadTool ) )
  {
    ReadArguments read;
    return decodeReadArguments( arguments, &read );
  }
  return QStringLiteral( "tool_not_found" );
}

QString decodeReadArguments( const QJsonObject &arguments, ReadArguments *out )
{
  *out = ReadArguments{};
  for( const char *authority : { "actor", "approved", "caller_scope" } )
    if( arguments.contains( QLatin1String( authority ) ) )
      return QStringLiteral( "untrusted_authority" ); // 读取工具同样不接受自授权限键
  static const QSet<QString> allowed{ QStringLiteral( "operation_id" ), QStringLiteral( "first_row" ),
                                      QStringLiteral( "row_count" ), QStringLiteral( "cursor" ) };
  for( auto it = arguments.constBegin(); it != arguments.constEnd(); ++it )
    if( !allowed.contains( it.key() ) )
      return QStringLiteral( "petrophysics_read_page_invalid" );
  const QJsonValue id = arguments.value( QStringLiteral( "operation_id" ) );
  if( !id.isString() || !isOpaqueId( id.toString() ) )
    return QStringLiteral( "invalid_operation_id" );
  out->operationId = id.toString();
  const QJsonValue first = arguments.value( QStringLiteral( "first_row" ) );
  const QJsonValue count = arguments.value( QStringLiteral( "row_count" ) );
  const QJsonValue cursor = arguments.value( QStringLiteral( "cursor" ) );
  const auto nativeInteger = []( const QJsonValue &value, double minimum, double maximum ) {
    return value.isDouble() && std::isfinite( value.toDouble() ) && value.toDouble() == std::floor( value.toDouble() ) &&
           value.toDouble() >= minimum && value.toDouble() <= maximum;
  };
  if( !cursor.isUndefined() )
  {
    qlonglong row = 0;
    if( !cursor.isString() || !isDecimalId( cursor.toString(), &row, true ) || !first.isUndefined() )
      return QStringLiteral( "petrophysics_read_page_invalid" );
    out->firstRow = row;
  }
  else if( !first.isUndefined() )
  {
    if( !nativeInteger( first, 0, 1e9 ) )
      return QStringLiteral( "petrophysics_read_page_invalid" );
    out->firstRow = qlonglong( first.toDouble() );
  }
  if( !count.isUndefined() )
  {
    if( !nativeInteger( count, 1, kMaxReadRows ) )
      return QStringLiteral( "petrophysics_read_page_invalid" );
    out->rowCount = int( count.toDouble() );
  }
  return {};
}

QString petrophysReadinessCode( DataCatalog *catalog, const QString &projectDir, bool sourceResolver,
                                const QString &name, const QJsonObject &args, bool listing )
{
  // 只有需要新读取曲线的 prepare 才依赖当前数值 provider；compute-only 继承、publish、
  // 终态重放与成果读取不受 provider 离线牵连。
  if( !isPetrophysCurveTool( name ) || listing ||
      args.value( QStringLiteral( "publish_intent" ) ).toString() != QLatin1String( "prepare" ) )
    return {};
  if( !catalog || !catalog->isOpen() )
    return QStringLiteral( "catalog_unavailable" );
  if( !sourceResolver )
    return QStringLiteral( "petrophysics_source_resolver_unavailable" );
  // 只核对模型存储在场，不读样本、不运行公式。
  const QDir directory( paleo::area_model::directory( projectDir ) );
  if( projectDir.isEmpty() || !QFileInfo( directory.absolutePath() ).isDir() ||
      !QFileInfo::exists( directory.filePath( QStringLiteral( "data.sqlite" ) ) ) )
    return QStringLiteral( "petrophysics_model_unavailable" );
  return {};
}

} // namespace paleo::petrophys_tools
