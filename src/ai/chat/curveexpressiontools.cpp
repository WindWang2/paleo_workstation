// 层：功能
// ai/chat/curveexpressiontools.cpp — 见 curveexpressiontools.h。
#include "curveexpressiontools.h"

#include "../../catalog/datacatalog.h"
#include "../../catalog/datacatalog_api.h"
#include "domaintools.h"
#include "io/areamodel.h"
#include "services/algorithmspec.h"
#include "services/curveexpressioncapabilityspec.h"
#include "services/curveexpressioncontract.h"

#include <QFileInfo>
#include <QHash>
#include <QJsonArray>

#include <limits>

namespace paleo::curve_expr_tools
{
namespace
{

using namespace paleo::curve_expr_atom;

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

QJsonObject curveWindowSchema( bool withAlias )
{
  QJsonObject props{
      { QStringLiteral( "input_ref" ),
        QJsonObject{ { QStringLiteral( "type" ), QStringLiteral( "object" ) },
                     { QStringLiteral( "description" ),
                       QObject::tr( "query_project(topic='well_curves') 返回的 metadataReady=true input_ref" ) } } },
      { QStringLiteral( "first_sample" ),
        stringSchema( QObject::tr( "起始样本下标（0 起规范十进制字符串，防整数精度丢失）" ) ) },
      { QStringLiteral( "sample_count" ),
        QJsonObject{ { QStringLiteral( "type" ), QStringLiteral( "integer" ) },
                     { QStringLiteral( "minimum" ), 1 },
                     { QStringLiteral( "maximum" ), kMaxSamples } } } };
  QJsonArray req{ QStringLiteral( "input_ref" ), QStringLiteral( "first_sample" ),
                  QStringLiteral( "sample_count" ) };
  if( withAlias )
  {
    props.insert( QStringLiteral( "alias" ),
                  stringSchema( QObject::tr( "表达式数学别名 [A-Za-z_][A-Za-z0-9_]{0,31}（不与保留函数重名）" ) ) );
    req.prepend( QStringLiteral( "alias" ) );
  }
  return { { QStringLiteral( "type" ), QStringLiteral( "object" ) },
           { QStringLiteral( "additionalProperties" ), false },
           { QStringLiteral( "required" ), req },
           { QStringLiteral( "properties" ), props } };
}

QJsonObject inputsSchema()
{
  return {
      { QStringLiteral( "well_ref" ),
        QJsonObject{ { QStringLiteral( "type" ), QStringLiteral( "object" ) },
                     { QStringLiteral( "description" ),
                       QObject::tr( "query_project(wells/well_details) 返回的完整 well_ref 对象" ) } } },
      { QStringLiteral( "axis" ), curveWindowSchema( false ) },
      { QStringLiteral( "variables" ),
        QJsonObject{ { QStringLiteral( "type" ), QStringLiteral( "array" ) },
                     { QStringLiteral( "minItems" ), 0 },
                     { QStringLiteral( "maxItems" ), kMaxVariables },
                     { QStringLiteral( "items" ), curveWindowSchema( true ) },
                     { QStringLiteral( "description" ),
                       QObject::tr( "0–8 个别名绑定（常量表达式可空数组或省略；与 axis 严格同井/同基准/逐点同 MD）" ) } } },
      { QStringLiteral( "processed" ),
        QJsonObject{ { QStringLiteral( "type" ), QStringLiteral( "boolean" ) },
                     { QStringLiteral( "description" ),
                       QObject::tr( "true=处理值，false=原始值；均保留源质量位" ) } } },
      { QStringLiteral( "source_operation_id" ),
        stringSchema( QObject::tr( "compute-only 继承 prepare 或 publish 提交已计算成果的持久 operationId" ) ) } };
}

QString paramDescription( const QString &keyName )
{
  static const QHash<QString, QString> map{
      { QString::fromLatin1( key::kExpression ),
        QObject::tr( "受限 curveexpr 数学表达式（≤4096 UTF-8 字节、≤1024 AST 节点、深度≤128；"
                     "仅十进制常量/+ - * / ^ ! == != < <= > >= && || 及 "
                     "where/min/max/abs/ln/log10/sqrt/exp/pow/clamp；非短路求值）" ) },
      { QString::fromLatin1( key::kOutputMnemonic ),
        QObject::tr( "输出助记符 [A-Za-z][A-Za-z0-9_]{0,15}（不能为 DEPT/VALID）" ) },
      { QString::fromLatin1( key::kOutputDescription ),
        QObject::tr( "可选单行输出说明（≤256 字节）" ) },
      { QString::fromLatin1( key::kOutputUnitAnnotation ),
        QObject::tr( "可选输出单位注记（≤64 字节；状态恒为 caller_declared_unverified 且不做量纲证明，LAS 权威单位留空）" ) } };
  return map.value( keyName );
}

AiToolSpec computeToolSpec()
{
  AiToolSpec tool;
  tool.name = QString::fromLatin1( kComputeTool );
  tool.title = QObject::tr( "测井曲线受限表达式计算" );
  tool.description = QObject::tr(
      "在明确 WellRef、已声明 MD 真实参考轴（axis）及 0–8 个严格同轴曲线别名上，"
      "使用既有纯 C++ 受限 curveexpr DSL（四则/幂/比较/三值逻辑及 where/min/max/abs/ln/log10/sqrt/exp/pow/clamp）"
      "逐点计算一条派生曲线。不插值、不自动换算值单位、输出单位默认 unknown（不证明量纲）；"
      "where 返回选中支，但全 AST 仍求值计成本。prepare 冻结不可变快照，"
      "compute-only 产出三端口（expression.las/rows.bin/qc.json），publish 提交 agent_result 而不重算。" );
  tool.requiresLocalOrt = false;
  tool.effects = paleo::host::computeEffects( QStringLiteral( "publish" ) );
  tool.parameters = {
      { QStringLiteral( "client_request_id" ), QStringLiteral( "string" ),
        QObject::tr( "调用方请求号（幂等键）" ), true },
      { QStringLiteral( "publish_intent" ), QStringLiteral( "string" ),
        QObject::tr( "执行阶段：prepare / compute-only / publish" ), true,
        { QStringLiteral( "prepare" ), QStringLiteral( "compute-only" ), QStringLiteral( "publish" ) } },
      { QStringLiteral( "inputs" ), QStringLiteral( "object" ),
        QObject::tr( "prepare：{well_ref, axis, variables?, processed}；继承阶段：{source_operation_id}" ),
        true },
      { QStringLiteral( "parameters" ), QStringLiteral( "object" ),
        QObject::tr( "prepare 必填：{EXPRESSION, OUTPUT_MNEMONIC, OUTPUT_DESCRIPTION?, OUTPUT_UNIT_ANNOTATION?}；"
                     "compute-only/publish 省略" ),
        false },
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
  tool.title = QObject::tr( "读取曲线表达式计算成果" );
  tool.description = QObject::tr(
      "只读：按 summary / recipe / samples 认证读取 paleo.curve_expression 已计算或已发布成果。"
      "samples 从二进制 rows.bin 解码真实米制 MD、float64 结果或 null+numeric_status(finite/nan/pos_inf/neg_inf)、"
      "输入缺测位图与单位未验证状态；支持有界分页游标，不接受文件路径，不触发重算或显示。" );
  tool.requiresLocalOrt = false;
  tool.effects = paleo::host::Read;
  tool.parameters = {
      { QStringLiteral( "operation_id" ), QStringLiteral( "string" ),
        QObject::tr( "paleo.curve_expression 返回的持久 operationId" ), true },
      { QStringLiteral( "view" ), QStringLiteral( "string" ),
        QObject::tr( "读取视图：summary=统计摘要；recipe=完整配方与来源；samples=逐行数值与缺测位（缺省）" ),
        false, { QStringLiteral( "summary" ), QStringLiteral( "recipe" ), QStringLiteral( "samples" ) } },
      { QStringLiteral( "first_row" ), QStringLiteral( "integer" ),
        QObject::tr( "起始相对行号（0 起，仅 view=samples 且未给 cursor 时可用）" ),
        false, {}, 0, double( kMaxSamples - 1 ) },
      { QStringLiteral( "row_count" ), QStringLiteral( "integer" ),
        QObject::tr( "每页行数（1–%1，缺省 %2，仅 view=samples）" ).arg( kMaxReadRows ).arg( kDefaultReadRows ),
        false, {}, 1, double( kMaxReadRows ) },
      { QStringLiteral( "cursor" ), QStringLiteral( "string" ),
        QObject::tr( "上一页 next_cursor（绑定作用域、视图与工件摘要）" ), false } };
  tool.resultSchemaJson = QStringLiteral(
      R"({"type":"object","required":["code"],"properties":{"ok":{"type":"boolean"},"code":{"type":"string"},"contract":{"type":"string"},"view":{"type":"string"},"operation_id":{"type":"string"},"page":{"type":"object"},"rows":{"type":"array"},"unit_honesty":{"type":"object"}}})");
  return tool;
}

} // namespace

void appendAgentCurveExpressionTools( QVector<AiToolSpec> &specs )
{
  specs.append( computeToolSpec() );
  specs.append( readToolSpec() );
}

bool isCurveExpressionTool( const QString &name )
{
  return isCurveExpressionComputeTool( name ) || isCurveExpressionReadTool( name );
}

bool isCurveExpressionComputeTool( const QString &name )
{
  return name == QLatin1String( kComputeTool );
}

bool isCurveExpressionReadTool( const QString &name )
{
  return name == QLatin1String( kReadTool );
}

QJsonObject curveExpressionToolSchema( const QString &name )
{
  Q_UNUSED( name )
  const AiToolSpec envelope = computeToolSpec();
  QJsonObject properties;
  QJsonArray required;
  for( const AiToolParamSpec &param : envelope.parameters )
  {
    properties.insert( param.name, param.toJsonSchema() );
    if( param.required )
      required.append( param.name );
  }
  QJsonObject inputs = properties.value( QStringLiteral( "inputs" ) ).toObject();
  inputs.insert( QStringLiteral( "additionalProperties" ), false );
  inputs.insert( QStringLiteral( "properties" ), inputsSchema() );
  properties.insert( QStringLiteral( "inputs" ), inputs );

  const AlgorithmSpec spec =
      AlgorithmSpecRegistry::specAtVersion( QLatin1String( kAlgorithmId ), kAlgorithmContractVersion );
  QJsonObject paramProps;
  for( const AlgorithmParamField &f : spec.params )
  {
    QJsonObject p{ { QStringLiteral( "type" ), QStringLiteral( "string" ) },
                   { QStringLiteral( "description" ), paramDescription( f.key ) } };
    if( f.key == QLatin1String( key::kExpression ) )
      p.insert( QStringLiteral( "maxLength" ), kMaxExpressionBytes );
    else if( f.key == QLatin1String( key::kOutputMnemonic ) )
      p.insert( QStringLiteral( "maxLength" ), kMaxMnemonicLength );
    else if( f.key == QLatin1String( key::kOutputDescription ) )
      p.insert( QStringLiteral( "maxLength" ), kMaxTextLength );
    else if( f.key == QLatin1String( key::kOutputUnitAnnotation ) )
      p.insert( QStringLiteral( "maxLength" ), kMaxUnitAnnotationLength );
    paramProps.insert( f.key, p );
  }
  QJsonObject parameters = properties.value( QStringLiteral( "parameters" ) ).toObject();
  parameters.insert( QStringLiteral( "additionalProperties" ), false );
  parameters.insert( QStringLiteral( "properties" ), paramProps );
  properties.insert( QStringLiteral( "parameters" ), parameters );

  return { { QStringLiteral( "type" ), QStringLiteral( "object" ) },
           { QStringLiteral( "properties" ), properties },
           { QStringLiteral( "required" ), required },
           { QStringLiteral( "additionalProperties" ), false } };
}

QString validateCurveExpressionToolArguments( const QString &name, const QJsonObject &arguments,
                                              QString *field )
{
  if( isCurveExpressionComputeTool( name ) )
  {
    CurveExpressionRequest req;
    return decodeCurveExpressionRequest( arguments, &req, nullptr, field );
  }
  if( isCurveExpressionReadTool( name ) )
  {
    CurveExpressionReadRequest req;
    return decodeCurveExpressionReadRequest( arguments, &req, field );
  }
  return QStringLiteral( "tool_not_found" );
}

QJsonObject curveExpressionValidationErrorPayload( const QString &name, const QJsonObject &arguments )
{
  if( isCurveExpressionComputeTool( name ) )
  {
    CurveExpressionRequest req;
    CompileFailure diag;
    QString field;
    QString code = decodeCurveExpressionRequest( arguments, &req, &diag, &field );
    if( code.isEmpty() && !arguments.contains( QStringLiteral( "client_request_id" ) ) )
    {
      code = QStringLiteral( "client_request_id_required" );
      field = QStringLiteral( "client_request_id" );
    }
    if( code.isEmpty() )
      code = QStringLiteral( "curve_expression_invalid_request" );
    QJsonObject payload{ { QStringLiteral( "ok" ), false }, { QStringLiteral( "code" ), code } };
    if( !field.isEmpty() )
      payload.insert( QStringLiteral( "field" ), field );
    if( !diag.code.isEmpty() )
      payload.insert( QStringLiteral( "diagnostic" ), diag.toJson() );
    return payload;
  }
  if( isCurveExpressionReadTool( name ) )
  {
    CurveExpressionReadRequest req;
    QString field;
    QString code = decodeCurveExpressionReadRequest( arguments, &req, &field );
    if( code.isEmpty() )
      code = QStringLiteral( "curve_expression_read_invalid_argument" );
    QJsonObject payload{ { QStringLiteral( "ok" ), false }, { QStringLiteral( "code" ), code } };
    if( !field.isEmpty() )
      payload.insert( QStringLiteral( "field" ), field );
    return payload;
  }
  return QJsonObject{ { QStringLiteral( "ok" ), false }, { QStringLiteral( "code" ), QStringLiteral( "tool_not_found" ) } };
}

QString curveExpressionReadinessCode( const DataCatalog *catalog, const QString &projectDir,
                                      bool hasSourceResolver, bool hasTaskService,
                                      bool hasRecovery, const QString &toolName,
                                      const QJsonObject &arguments, bool listing )
{
  if( !hasTaskService )
    return QStringLiteral( "task_service_unavailable" );
  if( isCurveExpressionReadTool( toolName ) )
    return hasRecovery ? QString() : QStringLiteral( "host_unavailable" );
  if( isCurveExpressionComputeTool( toolName ) )
  {
    if( !hasRecovery )
      return QStringLiteral( "host_unavailable" );
    if( listing || arguments.value( QStringLiteral( "publish_intent" ) ).toString() != QLatin1String( "prepare" ) )
      return {};
    if( !catalog || !catalog->isOpen() )
      return QStringLiteral( "catalog_unavailable" );
    if( !hasSourceResolver )
      return QStringLiteral( "curve_expression_source_resolver_unavailable" );
    if( !validModelDir( projectDir ) )
      return QStringLiteral( "curve_expression_model_unavailable" );
    return {};
  }
  return QStringLiteral( "tool_not_found" );
}

} // namespace paleo::curve_expr_tools
