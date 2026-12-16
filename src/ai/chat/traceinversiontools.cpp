// 层：功能
// ai/chat/traceinversiontools.cpp — 见 traceinversiontools.h。
#include "traceinversiontools.h"
#include "../../catalog/datacatalog.h"
#include "../../catalog/datacatalog_api.h"
#include "io/areamodel.h"
#include "services/traceinversioncontract.h"

#include <QFileInfo>
#include <QHash>
#include <QJsonArray>

#include <cmath>
#include <limits>

namespace paleo::trace_inversion_tools
{
namespace
{

using namespace paleo::trace_inversion_atom;

const double kUnbounded = std::numeric_limits<double>::quiet_NaN();

bool samePath( const QString &left, const QString &right )
{
#ifdef Q_OS_WIN
  return left.compare( right, Qt::CaseInsensitive ) == 0;
#else
  return left == right;
#endif
}

bool linkLike( const QFileInfo &info )
{
#ifdef Q_OS_WIN
  return info.isSymLink() || info.isJunction();
#else
  return info.isSymLink();
#endif
}

bool validModelDir( const QString &projectDir )
{
  const QString project = QFileInfo( projectDir ).canonicalFilePath();
  if( project.isEmpty() )
    return false;
  const QFileInfo dir( paleo::area_model::directory( project ) );
  const QString root = dir.canonicalFilePath();
  const QFileInfo db( root + QStringLiteral( "/data.sqlite" ) );
  return !root.isEmpty() && !linkLike( dir ) && dir.isDir() && samePath( root, dir.canonicalFilePath() ) &&
         !linkLike( db ) && db.isFile() && samePath( db.canonicalFilePath(), root + QStringLiteral( "/data.sqlite" ) );
}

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
  static const QHash<QString, QString> descriptions{
      { QString::fromLatin1( key::kMethod ),
        QObject::tr( "反演方法（bandlimited=带限反褶积+去均值对数相对阻抗；sparse_spike=FISTA 稀疏脉冲+种子 1 递推相对阻抗）" ) },
      { QString::fromLatin1( key::kWaveletType ),
        QObject::tr( "子波类型：v1 仅支持显式 ricker（不支持无子波或自动提取）" ) },
      { QString::fromLatin1( key::kWaveletFreqHz ),
        QObject::tr( "Ricker 子波主频（Hz，>0 且须低于道 Nyquist 频率）" ) },
      { QString::fromLatin1( key::kWaveletLengthMs ),
        QObject::tr( "Ricker 子波请求时窗长度（ms，>0；吸附到奇数样点 [3,%1] 且 ≤ 道样点数）" ).arg( kMaxWaveletSamples ) },
      { QString::fromLatin1( key::kWaveletPhaseDeg ),
        QObject::tr( "子波相位旋转角度（度，[-180,180]，缺省 0）" ) },
      { QString::fromLatin1( key::kAmplitudeScale ),
        QObject::tr( "显式振幅标定系数（输入道振幅每单位反射系数的尺度，>0；无默认值，不作为已完成井震物理标定的证明）" ) },
      { QString::fromLatin1( key::kAmplitudeScaleBasis ),
        QObject::tr( "振幅标定来源说明（默认 caller_supplied_scale）" ) },
      { QString::fromLatin1( key::kMaxClampedFraction ),
        QObject::tr( "反射系数触及 ±0.45 保护阈值的最大允许比例（[0,1]，缺省 0.05）" ) },
      { QString::fromLatin1( key::kLambdaMode ),
        QObject::tr( "稀疏法 L1 正则模式（sparse_spike 必填；bandlimited 禁止）：fixed 或 auto_existing（0.05*max|A^T s|）" ) },
      { QString::fromLatin1( key::kLambda ),
        QObject::tr( "显式 L1 正则系数（>0；仅 LAMBDA_MODE=fixed 时必填，auto_existing 时禁止）" ) },
      { QString::fromLatin1( key::kMaxIterations ),
        QObject::tr( "FISTA 最大迭代次数（[8,%1]，缺省 200；仅 sparse_spike 可用）" ).arg( kMaxSparseIterations ) },
      { QString::fromLatin1( key::kRelativeTolerance ),
        QObject::tr( "FISTA 相对停机容差（[1e-9,1e-1]，缺省 1e-4；仅 sparse_spike 可用）" ) } };
  return descriptions.value( name );
}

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

QJsonObject inputsPropertySchema()
{
  QJsonObject samplingProps{
      { QStringLiteral( "sample_count" ), integerSchema( QObject::tr( "完整道样点数" ), kMinTraceSamples, kMaxTraceSamples ) },
      { QStringLiteral( "first_time" ), QJsonObject{ { QStringLiteral( "type" ), QStringLiteral( "number" ) } } },
      { QStringLiteral( "sample_interval" ), QJsonObject{ { QStringLiteral( "type" ), QStringLiteral( "number" ) },
                                                          { QStringLiteral( "exclusiveMinimum" ), 0 } } },
      { QStringLiteral( "time_unit" ), stringSchema( QObject::tr( "ms 或 s" ), { QStringLiteral( "ms" ), QStringLiteral( "s" ) } ) },
      { QStringLiteral( "time_type" ), stringSchema( QObject::tr( "仅支持 TWT" ), { QStringLiteral( "TWT" ) } ) },
      { QStringLiteral( "time_reference" ), stringSchema( QObject::tr( "时间参考面或 unknown" ) ) } };
  QJsonObject samplingObj{
      { QStringLiteral( "type" ), QStringLiteral( "object" ) },
      { QStringLiteral( "additionalProperties" ), false },
      { QStringLiteral( "required" ), QJsonArray::fromStringList( samplingProps.keys() ) },
      { QStringLiteral( "properties" ), samplingProps } };
  QJsonObject inputRefProps{
      { QStringLiteral( "contract_version" ), integerSchema( QObject::tr( "固定 1" ), 1, 1 ) },
      { QStringLiteral( "asset_id" ), stringSchema( QObject::tr( "Catalog 资产 ID" ) ) },
      { QStringLiteral( "version_id" ), stringSchema( QObject::tr( "Catalog 版本 ID" ) ) },
      { QStringLiteral( "survey_entity_id" ), stringSchema( QObject::tr( "地震工区实体 ID" ) ) },
      { QStringLiteral( "model_generation" ), stringSchema( QObject::tr( "当前模型代次" ) ) },
      { QStringLiteral( "volume" ), QJsonObject{ { QStringLiteral( "type" ), QStringLiteral( "object" ) } } },
      { QStringLiteral( "sampling" ), samplingObj },
      { QStringLiteral( "trace_count" ), stringSchema( QObject::tr( "十进制地震道总数" ) ) },
      { QStringLiteral( "amplitude_unit" ), stringSchema( QObject::tr( "振幅单位或 unknown" ) ) } };
  return {
      { QStringLiteral( "input_ref" ),
        QJsonObject{ { QStringLiteral( "type" ), QStringLiteral( "object" ) },
                     { QStringLiteral( "additionalProperties" ), false },
                     { QStringLiteral( "required" ), QJsonArray::fromStringList( inputRefProps.keys() ) },
                     { QStringLiteral( "properties" ), inputRefProps },
                     { QStringLiteral( "description" ),
                       QObject::tr( "paleo.trace_inversion_inputs 返回的 supported=true 的 input_ref 原样对象" ) } } },
      { QStringLiteral( "trace_index" ),
        QJsonObject{ { QStringLiteral( "type" ), QStringLiteral( "integer" ) },
                     { QStringLiteral( "minimum" ), 0 },
                     { QStringLiteral( "description" ),
                       QObject::tr( "文件道序号（0 起，须 < trace_count；非 SEG-Y trace number 或 inline/xline）" ) } } },
      { QStringLiteral( "source_operation_id" ),
        stringSchema( QObject::tr( "compute-only 继承 prepare 或 publish 提交已计算成果的持久 operationId" ) ) } };
}

AiToolSpec inputsToolSpec()
{
  AiToolSpec tool;
  tool.name = QString::fromLatin1( kInputsTool );
  tool.title = QObject::tr( "发现单道反演地震输入" );
  tool.description = QObject::tr(
      "只读：按既有 asset_id 与 version_id 从已投影 Catalog 关联和 Data_service 元数据分页发现可计算的"
      "原生地震体引用（ModelObjectRef、TWT 采样轴、真实 traceCount 与支持状态）。不读取振幅，不写模型或修复关联。" );
  tool.requiresLocalOrt = false;
  tool.effects = paleo::host::Read;
  tool.parameters = {
      { QStringLiteral( "asset_id" ), QStringLiteral( "string" ),
        QObject::tr( "paleo.query_project(topic='assets') 返回的资产 ID" ), true },
      { QStringLiteral( "version_id" ), QStringLiteral( "string" ),
        QObject::tr( "资产对应版本的精确 version_id" ), true },
      { QStringLiteral( "page_size" ), QStringLiteral( "integer" ),
        QObject::tr( "每页返回候选数（1–%1，缺省 %2）" ).arg( kMaxInputsPageSize ).arg( kDefaultInputsPageSize ),
        false, {}, 1, double( kMaxInputsPageSize ) },
      { QStringLiteral( "cursor" ), QStringLiteral( "string" ),
        QObject::tr( "上一页 next_cursor（绑定当前 Catalog 修订与模型代次）" ), false } };
  tool.resultSchemaJson = QStringLiteral(
      R"({"type":"object","required":["code"],"properties":{"ok":{"type":"boolean"},"code":{"type":"string"},"contract":{"type":"string"},"candidates":{"type":"array"},"page":{"type":"object"}}})");
  return tool;
}

AiToolSpec computeToolSpec()
{
  AiToolSpec tool;
  tool.name = QString::fromLatin1( kComputeTool );
  tool.title = QObject::tr( "单道相对阻抗反演" );
  tool.description = QObject::tr(
      "对已投影地震体的单条完整 TWT 道执行相对阻抗反演（bandlimited=对数去均值相对阻抗，sparse_spike=种子 1 "
      "递推相对阻抗；均固定 lowFreq=nullptr，不输出绝对声阻抗）。要求显式 Ricker 子波参数与正 amplitude_scale；"
      "prepare 物化不可变全道+子波快照并返回持久 operationId；compute-only 生成四端口私有成果"
      "（REFLECTIVITY.f32 / RELATIVE.f32 / WAVELET.json / QC.json）；publish 成组提交而不重算。" );
  tool.requiresLocalOrt = false;
  tool.effects = paleo::host::computeEffects( QStringLiteral( "publish" ) );
  tool.parameters = {
      { QStringLiteral( "client_request_id" ), QStringLiteral( "string" ),
        QObject::tr( "调用方请求号（幂等键）" ), true },
      { QStringLiteral( "publish_intent" ), QStringLiteral( "string" ),
        QObject::tr( "执行阶段：prepare / compute-only / publish" ), true,
        { QStringLiteral( "prepare" ), QStringLiteral( "compute-only" ), QStringLiteral( "publish" ) } },
      { QStringLiteral( "inputs" ), QStringLiteral( "object" ),
        QObject::tr( "prepare：{input_ref, trace_index}；compute-only：{source_operation_id} 或 {input_ref, trace_index}；publish：{source_operation_id}" ),
        true },
      { QStringLiteral( "parameters" ), QStringLiteral( "object" ),
        QObject::tr( "反演方法、Ricker 子波、amplitude_scale 与（sparse_spike 时）正则化参数；继承阶段省略" ),
        false },
      { QStringLiteral( "contract_version" ), QStringLiteral( "integer" ),
        QObject::tr( "能力契约版本；v1 仅接受 1" ), false },
      { QStringLiteral( "binding_mode" ), QStringLiteral( "string" ),
        QObject::tr( "绑定模式；v1 仅支持 pinned-value" ), false, { QStringLiteral( "pinned-value" ) } } };
  tool.resultSchemaJson = QStringLiteral(
      R"({"type":"object","required":["code"],"properties":{"ok":{"type":"boolean"},"code":{"type":"string"},"operationId":{"type":"string"},"execution":{"type":"string"},"commitState":{"type":"string"},"presentation":{"type":"string"},"computeCount":{"type":"integer"},"resultRef":{"type":"object"},"commitReceiptRef":{"type":"string"},"requestHash":{"type":"string"},"frozen":{"type":"object"}}})");
  return tool;
}

AiToolSpec readToolSpec()
{
  AiToolSpec tool;
  tool.name = QString::fromLatin1( kReadTool );
  tool.title = QObject::tr( "读取单道反演成果" );
  tool.description = QObject::tr(
      "只读：按样点窗口或游标认证读取 paleo.trace_relative_inversion 已计算或已发布成果中的真实 TWT、"
      "反射系数估计、相对阻抗（带明确 semantics 标识）、缺测状态与 QC 摘要。不接受路径、不触发重算或显示。" );
  tool.requiresLocalOrt = false;
  tool.effects = paleo::host::Read;
  tool.parameters = {
      { QStringLiteral( "operation_id" ), QStringLiteral( "string" ),
        QObject::tr( "paleo.trace_relative_inversion 返回的 operationId" ), true },
      { QStringLiteral( "first_sample" ), QStringLiteral( "integer" ),
        QObject::tr( "起始样号（0 起，缺省 0；提供 cursor 时须省略）" ), false, {}, 0, kUnbounded },
      { QStringLiteral( "sample_count" ), QStringLiteral( "integer" ),
        QObject::tr( "每页样点数（1–%1，缺省 %2）" ).arg( kMaxReadSamples ).arg( kDefaultReadSamples ),
        false, {}, 1, double( kMaxReadSamples ) },
      { QStringLiteral( "cursor" ), QStringLiteral( "string" ),
        QObject::tr( "上一页 next_cursor（绑定会话作用域与成果摘要）" ), false } };
  tool.resultSchemaJson = QStringLiteral(
      R"({"type":"object","required":["code"],"properties":{"ok":{"type":"boolean"},"code":{"type":"string"},"contract":{"type":"string"},"operation_id":{"type":"string"},"method":{"type":"string"},"relative_semantics":{"type":"string"},"page":{"type":"object"},"rows":{"type":"array"},"diagnostics":{"type":"object"}}})");
  return tool;
}

} // namespace

void appendAgentTraceInversionTools( QVector<AiToolSpec> &specs )
{
  specs.append( inputsToolSpec() );
  specs.append( computeToolSpec() );
  specs.append( readToolSpec() );
}

bool isTraceInversionTool( const QString &name )
{
  return isTraceInversionInputsTool( name ) || isTraceInversionComputeTool( name ) ||
         isTraceInversionReadTool( name );
}

bool isTraceInversionInputsTool( const QString &name )
{
  return name == QLatin1String( kInputsTool );
}

bool isTraceInversionComputeTool( const QString &name )
{
  return name == QLatin1String( kComputeTool );
}

bool isTraceInversionReadTool( const QString &name )
{
  return name == QLatin1String( kReadTool );
}

QJsonObject traceInversionToolSchema( const QString &name )
{
  Q_UNUSED( name )
  const AiToolSpec envelope = computeToolSpec();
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
  inputs.insert( QStringLiteral( "properties" ), inputsPropertySchema() );
  properties.insert( QStringLiteral( "inputs" ), inputs );

  QJsonObject parameters = properties.value( QStringLiteral( "parameters" ) ).toObject();
  parameters.insert( QStringLiteral( "additionalProperties" ), false );
  QJsonObject parameterProps;
  for( const AlgorithmParamField &field :
       AlgorithmSpecRegistry::specAtVersion( QString::fromLatin1( kAlgorithmId ), kAlgorithmContractVersion ).params )
    parameterProps.insert( field.key, paramSchema( field ) );
  parameters.insert( QStringLiteral( "properties" ), parameterProps );
  properties.insert( QStringLiteral( "parameters" ), parameters );

  schema.insert( QStringLiteral( "properties" ), properties );
  schema.insert( QStringLiteral( "required" ), required );
  schema.insert( QStringLiteral( "additionalProperties" ), false );
  return schema;
}

QString validateTraceInversionToolArguments( const QString &name, const QJsonObject &arguments )
{
  if( isTraceInversionInputsTool( name ) )
  {
    InputsRequest req;
    return decodeInputsRequest( arguments, &req );
  }
  if( isTraceInversionComputeTool( name ) )
  {
    InversionRequest req;
    return decodeInversionRequest( arguments, &req );
  }
  if( isTraceInversionReadTool( name ) )
  {
    ReadRequest req;
    return decodeReadRequest( arguments, &req );
  }
  return QStringLiteral( "tool_not_found" );
}

QString traceInversionReadinessCode( const DataCatalog *catalog, const QString &projectDir, bool hasSourceResolver,
                                     bool hasVersionSourceResolver, bool hasTaskService, bool hasRecovery,
                                     const QString &toolName, const QJsonObject &arguments, bool listing )
{
  if( !hasTaskService )
    return QStringLiteral( "task_service_unavailable" );
  if( isTraceInversionInputsTool( toolName ) )
  {
    if( !catalog || !catalog->isOpen() )
      return QStringLiteral( "catalog_unavailable" );
    if( !hasVersionSourceResolver )
      return QStringLiteral( "source_resolver_unavailable" );
    if( !validModelDir( projectDir ) )
      return QStringLiteral( "model_unavailable" );
    return {};
  }
  if( isTraceInversionReadTool( toolName ) )
  {
    return hasRecovery ? QString() : QStringLiteral( "host_unavailable" );
  }
  if( isTraceInversionComputeTool( toolName ) )
  {
    if( listing )
    {
      if( !catalog || !catalog->isOpen() )
        return QStringLiteral( "catalog_unavailable" );
      if( !hasSourceResolver )
        return QStringLiteral( "source_resolver_unavailable" );
      return {};
    }
    const QString phase = arguments.value( QStringLiteral( "publish_intent" ) ).toString();
    const QJsonObject inputs = arguments.value( QStringLiteral( "inputs" ) ).toObject();
    const bool needsLiveSource =
        phase == QLatin1String( "prepare" ) ||
        ( phase == QLatin1String( "compute-only" ) && !inputs.contains( QStringLiteral( "source_operation_id" ) ) );
    if( needsLiveSource )
    {
      if( !catalog || !catalog->isOpen() )
        return QStringLiteral( "catalog_unavailable" );
      if( !hasSourceResolver )
        return QStringLiteral( "source_resolver_unavailable" );
      if( !validModelDir( projectDir ) )
        return QStringLiteral( "model_unavailable" );
      return {};
    }
    return hasRecovery ? QString() : QStringLiteral( "host_unavailable" );
  }
  return QStringLiteral( "tool_not_found" );
}

} // namespace paleo::trace_inversion_tools
