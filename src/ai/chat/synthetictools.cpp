// 层：功能
// ai/chat/synthetictools.cpp — 见 synthetictools.h。
#include "synthetictools.h"

#include "../../catalog/datacatalog.h"
#include "../../catalog/datacatalog_api.h"
#include "io/areamodel.h"
#include "services/synthetictracecontract.h"

#include <QFileInfo>
#include <QJsonArray>

#include <cmath>
#include <limits>

namespace paleo::synthetic_tools
{
namespace
{

using namespace paleo::synthetic_atom;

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
    for( const QString &v : values )
      allowed.append( v );
    schema.insert( QStringLiteral( "enum" ), allowed );
  }
  return schema;
}

QJsonObject curveInputRefSchema()
{
  QJsonObject props{
      { QStringLiteral( "source_ref" ), QJsonObject{ { QStringLiteral( "type" ), QStringLiteral( "object" ) } } },
      { QStringLiteral( "source_version_id" ), stringSchema( QObject::tr( "Catalog 来源版本 ID" ) ) },
      { QStringLiteral( "well_id" ), stringSchema( QObject::tr( "模型井十进制 ID" ) ) },
      { QStringLiteral( "log_set_id" ), stringSchema( QObject::tr( "模型曲线组十进制 ID" ) ) },
      { QStringLiteral( "curve_id" ), stringSchema( QObject::tr( "模型曲线十进制 ID" ) ) },
      { QStringLiteral( "unit" ), stringSchema( QObject::tr( "已声明物理单位" ) ) },
      { QStringLiteral( "depth_type" ), stringSchema( QObject::tr( "仅支持 MD" ), { QStringLiteral( "MD" ) } ) },
      { QStringLiteral( "depth_unit" ), stringSchema( QObject::tr( "已声明深度单位（m/ft）" ) ) },
      { QStringLiteral( "depth_reference" ), stringSchema( QObject::tr( "已声明 MD 起算面" ) ) },
      { QStringLiteral( "total_samples" ), stringSchema( QObject::tr( "十进制曲线总样点数" ) ) },
      { QStringLiteral( "wellbore_key" ), stringSchema( QObject::tr( "可选已确认井支键" ) ) } };
  return { { QStringLiteral( "type" ), QStringLiteral( "object" ) },
           { QStringLiteral( "additionalProperties" ), false },
           { QStringLiteral( "required" ),
             QJsonArray{ QStringLiteral( "source_ref" ), QStringLiteral( "source_version_id" ),
                         QStringLiteral( "well_id" ),    QStringLiteral( "log_set_id" ),
                         QStringLiteral( "curve_id" ),   QStringLiteral( "unit" ),
                         QStringLiteral( "depth_type" ), QStringLiteral( "depth_unit" ),
                         QStringLiteral( "depth_reference" ), QStringLiteral( "total_samples" ) } },
           { QStringLiteral( "properties" ), props } };
}

QJsonObject curveWindowSchema()
{
  return {
      { QStringLiteral( "type" ), QStringLiteral( "object" ) },
      { QStringLiteral( "additionalProperties" ), false },
      { QStringLiteral( "required" ),
        QJsonArray{ QStringLiteral( "input_ref" ), QStringLiteral( "first_sample" ), QStringLiteral( "sample_count" ) } },
      { QStringLiteral( "properties" ),
        QJsonObject{
            { QStringLiteral( "input_ref" ), curveInputRefSchema() },
            { QStringLiteral( "first_sample" ),
              QJsonObject{ { QStringLiteral( "type" ), QStringLiteral( "integer" ) }, { QStringLiteral( "minimum" ), 0 } } },
            { QStringLiteral( "sample_count" ),
              QJsonObject{ { QStringLiteral( "type" ), QStringLiteral( "integer" ) },
                           { QStringLiteral( "minimum" ), kMinCurveSamples },
                           { QStringLiteral( "maximum" ), kMaxCurveSamples } } } } } };
}

QJsonObject tdRefSchema()
{
  return {
      { QStringLiteral( "type" ), QStringLiteral( "object" ) },
      { QStringLiteral( "additionalProperties" ), false },
      { QStringLiteral( "required" ),
        QJsonArray{ QStringLiteral( "contract_version" ), QStringLiteral( "binding_id" ),
                    QStringLiteral( "use" ), QStringLiteral( "object_ref" ) } },
      { QStringLiteral( "properties" ),
        QJsonObject{
            { QStringLiteral( "contract_version" ),
              QJsonObject{ { QStringLiteral( "type" ), QStringLiteral( "integer" ) },
                           { QStringLiteral( "minimum" ), 1 },
                           { QStringLiteral( "maximum" ), 1 } } },
            { QStringLiteral( "binding_id" ), stringSchema( QObject::tr( "已确认主选择 binding ID" ) ) },
            { QStringLiteral( "use" ), QJsonObject{ { QStringLiteral( "type" ), QStringLiteral( "object" ) } } },
            { QStringLiteral( "object_ref" ), QJsonObject{ { QStringLiteral( "type" ), QStringLiteral( "object" ) } } } } } };
}

QJsonObject inputsPropertySchema()
{
  return {
      { QStringLiteral( "well_ref" ),
        QJsonObject{ { QStringLiteral( "type" ), QStringLiteral( "object" ) },
                     { QStringLiteral( "description" ),
                       QObject::tr( "paleo.query_project 返回的完整 well_ref 对象" ) } } },
      { QStringLiteral( "ac" ), curveWindowSchema() },
      { QStringLiteral( "den" ), curveWindowSchema() },
      { QStringLiteral( "td_ref" ), tdRefSchema() },
      { QStringLiteral( "processed" ),
        QJsonObject{ { QStringLiteral( "type" ), QStringLiteral( "boolean" ) },
                     { QStringLiteral( "description" ), QObject::tr( "显式选择读取 processed (true) 或 raw (false) 曲线" ) } } },
      { QStringLiteral( "source_operation_id" ),
        stringSchema( QObject::tr( "compute-only 继承 prepare 或 publish 提交已计算成果的持久 operationId" ) ) } };
}

AiToolSpec inputsToolSpec()
{
  AiToolSpec tool;
  tool.name = QString::fromLatin1( kInputsTool );
  tool.title = QObject::tr( "发现合成地震记录时深选择" );
  tool.description = QObject::tr(
      "只读：对给定 well_ref 分页列出当前文档中已持久化、Confirmed+primary 且对应 use 唯一的"
      "类型化 TimeDepth 候选（td_ref）。不读取曲线或时深样点，不创建、切换或确认选择。"
      "曲线窗引用由 paleo.query_project(topic='well_curves') 分页获取。" );
  tool.requiresLocalOrt = false;
  tool.effects = paleo::host::Read;
  tool.parameters = {
      { QStringLiteral( "well_ref" ), QStringLiteral( "object" ),
        QObject::tr( "paleo.query_project 返回的完整 well_ref 对象" ), true },
      { QStringLiteral( "page_size" ), QStringLiteral( "integer" ),
        QObject::tr( "每页返回候选数（1–%1，缺省 %2）" ).arg( kMaxInputsPageSize ).arg( kDefaultInputsPageSize ),
        false, {}, 1, double( kMaxInputsPageSize ) },
      { QStringLiteral( "cursor" ), QStringLiteral( "string" ),
        QObject::tr( "上一页 next_cursor（绑定文档/epoch/Catalog 修订与模型头）" ), false } };
  tool.resultSchemaJson = QStringLiteral(
      R"({"type":"object","required":["code"],"properties":{"ok":{"type":"boolean"},"code":{"type":"string"},"contract":{"type":"string"},"candidates":{"type":"array"},"page":{"type":"object"}}})");
  return tool;
}

AiToolSpec computeToolSpec()
{
  AiToolSpec tool;
  tool.name = QString::fromLatin1( kComputeTool );
  tool.title = QObject::tr( "井曲线合成地震记录" );
  tool.description = QObject::tr(
      "基于已声明 MD/单位/起算面的 AC、DEN 同轴连续窗口及已确认逐井 TimeDepth 选择，"
      "计算固定 2 ms 步长零相位 Ricker 归一化合成地震记录（0 < ricker_hz < 250，缺省 25 Hz）。"
      "prepare 物化不可变数值快照并返回持久 operationId；compute-only 仅继承 prepare 生成三端口私有成果"
      "（TIME.f64le / AMPLITUDE.f32le / QC.json）；publish 成组提交为 agent_result 而不重算。" );
  tool.requiresLocalOrt = false;
  tool.effects = paleo::host::computeEffects( QStringLiteral( "publish" ) );
  tool.parameters = {
      { QStringLiteral( "client_request_id" ), QStringLiteral( "string" ),
        QObject::tr( "调用方请求号（幂等键）" ), true },
      { QStringLiteral( "publish_intent" ), QStringLiteral( "string" ),
        QObject::tr( "执行阶段：prepare / compute-only / publish" ), true,
        { QStringLiteral( "prepare" ), QStringLiteral( "compute-only" ), QStringLiteral( "publish" ) } },
      { QStringLiteral( "inputs" ), QStringLiteral( "object" ),
        QObject::tr( "prepare：{well_ref, ac, den, td_ref, processed}；compute-only/publish：{source_operation_id}" ),
        true },
      { QStringLiteral( "parameters" ), QStringLiteral( "object" ),
        QObject::tr( "prepare 可选：{ricker_hz}（0 < Hz < 250，缺省 25）；继承阶段省略" ), false },
      { QStringLiteral( "contract_version" ), QStringLiteral( "integer" ),
        QObject::tr( "能力契约版本；v1 仅接受 1" ), false, {}, 1, 1 },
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
  tool.title = QObject::tr( "读取合成地震记录成果" );
  tool.description = QObject::tr(
      "只读：按样点窗口或游标认证读取 paleo.synthetic_trace 已计算或已发布成果中的真实 TWT(ms)、"
      "归一化无量纲振幅、有限 QC 摘要及当前性三态。不接受文件路径，不触发重算或显示。" );
  tool.requiresLocalOrt = false;
  tool.effects = paleo::host::Read;
  tool.parameters = {
      { QStringLiteral( "operation_id" ), QStringLiteral( "string" ),
        QObject::tr( "paleo.synthetic_trace 返回的 operationId" ), true },
      { QStringLiteral( "first_sample" ), QStringLiteral( "integer" ),
        QObject::tr( "起始样号（0 起，缺省 0；提供 cursor 时须省略）" ), false, {}, 0, kUnbounded },
      { QStringLiteral( "sample_count" ), QStringLiteral( "integer" ),
        QObject::tr( "每页样点数（1–%1，缺省 %2）" ).arg( kMaxReadSamples ).arg( kDefaultReadSamples ),
        false, {}, 1, double( kMaxReadSamples ) },
      { QStringLiteral( "cursor" ), QStringLiteral( "string" ),
        QObject::tr( "上一页 next_cursor（绑定会话作用域与成果摘要）" ), false } };
  tool.resultSchemaJson = QStringLiteral(
      R"({"type":"object","required":["code"],"properties":{"ok":{"type":"boolean"},"code":{"type":"string"},"contract":{"type":"string"},"operation_id":{"type":"string"},"page":{"type":"object"},"rows":{"type":"array"},"axis":{"type":"object"},"amplitude":{"type":"object"},"currentness":{"type":"object"}}})");
  return tool;
}

} // namespace

void appendAgentSyntheticTools( QVector<AiToolSpec> &specs )
{
  specs.append( inputsToolSpec() );
  specs.append( computeToolSpec() );
  specs.append( readToolSpec() );
}

bool isSyntheticTool( const QString &name )
{
  return isSyntheticInputsTool( name ) || isSyntheticComputeTool( name ) || isSyntheticReadTool( name );
}

bool isSyntheticInputsTool( const QString &name )
{
  return name == QLatin1String( kInputsTool );
}

bool isSyntheticComputeTool( const QString &name )
{
  return name == QLatin1String( kComputeTool );
}

bool isSyntheticReadTool( const QString &name )
{
  return name == QLatin1String( kReadTool );
}

QJsonObject syntheticToolSchema( const QString &name )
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
  QJsonObject rickerProp{ { QStringLiteral( "type" ), QStringLiteral( "number" ) },
                          { QStringLiteral( "exclusiveMinimum" ), kMinExclusiveRickerHz },
                          { QStringLiteral( "exclusiveMaximum" ), kMaxExclusiveRickerHz },
                          { QStringLiteral( "default" ), kDefaultRickerHz },
                          { QStringLiteral( "description" ),
                            QObject::tr( "Ricker 子波主频（Hz，0 < ricker_hz < 250，缺省 25）" ) } };
  parameters.insert( QStringLiteral( "properties" ),
                     QJsonObject{ { QString::fromLatin1( key::kRickerHz ), rickerProp } } );
  properties.insert( QStringLiteral( "parameters" ), parameters );

  schema.insert( QStringLiteral( "properties" ), properties );
  schema.insert( QStringLiteral( "required" ), required );
  schema.insert( QStringLiteral( "additionalProperties" ), false );
  return schema;
}

QString validateSyntheticToolArguments( const QString &name, const QJsonObject &arguments )
{
  if( isSyntheticInputsTool( name ) )
  {
    SyntheticInputsRequest req;
    return decodeSyntheticInputsRequest( arguments, &req );
  }
  if( isSyntheticComputeTool( name ) )
  {
    SyntheticTraceRequest req;
    return decodeSyntheticTraceRequest( arguments, &req );
  }
  if( isSyntheticReadTool( name ) )
  {
    SyntheticReadRequest req;
    return decodeSyntheticReadRequest( arguments, &req );
  }
  return QStringLiteral( "tool_not_found" );
}

QString syntheticReadinessCode( const DataCatalog *catalog, const QString &projectDir,
                                bool hasSourceResolver, bool hasTdProvider,
                                bool hasTaskService, bool hasRecovery,
                                const QString &toolName, const QJsonObject &arguments, bool listing )
{
  if( !hasTaskService )
    return QStringLiteral( "task_service_unavailable" );
  if( isSyntheticInputsTool( toolName ) )
  {
    if( !catalog || !catalog->isOpen() )
      return QStringLiteral( "catalog_unavailable" );
    if( !hasTdProvider )
      return QStringLiteral( "td_provider_unavailable" );
    if( !validModelDir( projectDir ) )
      return QStringLiteral( "model_unavailable" );
    return {};
  }
  if( isSyntheticReadTool( toolName ) )
  {
    return hasRecovery ? QString() : QStringLiteral( "host_unavailable" );
  }
  if( isSyntheticComputeTool( toolName ) )
  {
    if( listing )
    {
      if( !catalog || !catalog->isOpen() )
        return QStringLiteral( "catalog_unavailable" );
      if( !hasSourceResolver )
        return QStringLiteral( "source_resolver_unavailable" );
      if( !hasTdProvider )
        return QStringLiteral( "td_provider_unavailable" );
      return {};
    }
    const QString phase = arguments.value( QStringLiteral( "publish_intent" ) ).toString();
    if( phase == QLatin1String( "prepare" ) )
    {
      if( !catalog || !catalog->isOpen() )
        return QStringLiteral( "catalog_unavailable" );
      if( !hasSourceResolver )
        return QStringLiteral( "source_resolver_unavailable" );
      if( !hasTdProvider )
        return QStringLiteral( "td_provider_unavailable" );
      if( !validModelDir( projectDir ) )
        return QStringLiteral( "model_unavailable" );
      return {};
    }
    return hasRecovery ? QString() : QStringLiteral( "host_unavailable" );
  }
  return QStringLiteral( "tool_not_found" );
}

} // namespace paleo::synthetic_tools
