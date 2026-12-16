// 层：功能
// ai/chat/wellclustertools.cpp — 见 wellclustertools.h。
#include "wellclustertools.h"

#include "../../catalog/datacatalog.h"
#include "../../catalog/datacatalog_api.h"
#include "io/areamodel.h"
#include "services/wellclustercontract.h"

#include <QFileInfo>
#include <QJsonArray>

#include <cmath>
#include <limits>

namespace paleo::well_cluster_tools
{
namespace
{

using namespace paleo::well_cluster;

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

QJsonObject integerSchema( const QString &description, int minimum, int maximum )
{
  QJsonObject schema{ { QStringLiteral( "type" ), QStringLiteral( "integer" ) }, { QStringLiteral( "description" ), description } };
  schema.insert( QStringLiteral( "minimum" ), minimum );
  schema.insert( QStringLiteral( "maximum" ), maximum );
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
      { QStringLiteral( "unit" ), stringSchema( QObject::tr( "已声明物理单位（原样使用，不换算）" ) ) },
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

QJsonObject featureSchema()
{
  return {
      { QStringLiteral( "type" ), QStringLiteral( "object" ) },
      { QStringLiteral( "additionalProperties" ), false },
      { QStringLiteral( "required" ), QJsonArray{ QStringLiteral( "slot" ), QStringLiteral( "curve_name" ), QStringLiteral( "window" ) } },
      { QStringLiteral( "properties" ),
        QJsonObject{
            { QStringLiteral( "slot" ), integerSchema( QObject::tr( "特征列序 0..d-1，数组顺序须与 slot 一致" ), 0, kMaxFeatures - 1 ) },
            { QStringLiteral( "curve_name" ), stringSchema( QObject::tr( "well_curves 返回的真实曲线名（兼容验证，不按名找源）" ) ) },
            { QStringLiteral( "window" ),
              QJsonObject{ { QStringLiteral( "type" ), QStringLiteral( "object" ) },
                           { QStringLiteral( "additionalProperties" ), false },
                           { QStringLiteral( "required" ),
                             QJsonArray{ QStringLiteral( "input_ref" ), QStringLiteral( "first_sample" ), QStringLiteral( "sample_count" ) } },
                           { QStringLiteral( "properties" ),
                             QJsonObject{
                                 { QStringLiteral( "input_ref" ), curveInputRefSchema() },
                                 { QStringLiteral( "first_sample" ), integerSchema( QObject::tr( "起始样号（0 起）" ), 0, std::numeric_limits<int>::max() ) },
                                 { QStringLiteral( "sample_count" ), integerSchema( QObject::tr( "连续行窗样点数" ), kMinWindowRows, kMaxWindowRows ) } } } } } } } };
}

QJsonObject modelRefSchema()
{
  return {
      { QStringLiteral( "type" ), QStringLiteral( "object" ) },
      { QStringLiteral( "additionalProperties" ), false },
      { QStringLiteral( "description" ), QObject::tr( "成功 FIT 返回的 model_ref 对象（原样回传）" ) },
      { QStringLiteral( "required" ),
        QJsonArray{ QStringLiteral( "contract_version" ), QStringLiteral( "implementation_version" ),
                    QStringLiteral( "operation_id" ), QStringLiteral( "port_id" ),
                    QStringLiteral( "sha256" ), QStringLiteral( "byte_size" ) } },
      { QStringLiteral( "properties" ),
        QJsonObject{
            { QStringLiteral( "contract_version" ), integerSchema( QObject::tr( "合同版本" ), 1, 1 ) },
            { QStringLiteral( "implementation_version" ), stringSchema( QObject::tr( "实现版本" ) ) },
            { QStringLiteral( "operation_id" ), stringSchema( QObject::tr( "FIT compute-only 返回的 operationId" ) ) },
            { QStringLiteral( "port_id" ), stringSchema( QObject::tr( "端口" ), { QStringLiteral( "MODEL" ) } ) },
            { QStringLiteral( "sha256" ), stringSchema( QObject::tr( "model.json 的 SHA-256" ) ) },
            { QStringLiteral( "byte_size" ), stringSchema( QObject::tr( "model.json 字节数（十进制字符串）" ) ) } } } };
}

AiToolSpec computeToolSpec()
{
  AiToolSpec tool;
  tool.name = QString::fromLatin1( kComputeTool );
  tool.title = QObject::tr( "多曲线聚类模型拟合与应用" );
  tool.description = QObject::tr(
      "对同一口井 2–8 条有序曲线的显式连续行窗做原生聚类。mode=fit 用 KMeans 或对角 GMM 拟合并保存实际模型"
      "（中心/方差/权重）与训练变换（全样本 Welford 总体 mean/sd，常量列 sd=1）；mode=apply 用认证 model_ref "
      "把同一模型及训练变换应用到另一口井（可不同 MD 范围/起算面），只做 predict 不重拟合、不重估均值。"
      "簇码是模型中心的原始 0-based 顺序，无地质标签含义；confidence 在 KMeans 为相对平方距离 margin（k=1 恒 1）、"
      "在 GMM 为最大 posterior，均非地质置信度。prepare 物化不可变数值快照并返回持久 operationId；compute-only "
      "继承 prepare 生成四端口私有成果（MODEL.json/LABELS.las/ROWS.bin/QC.json）；publish 成组提交为 agent_result 而不重算。" );
  tool.requiresLocalOrt = false;
  tool.effects = paleo::host::computeEffects( QStringLiteral( "publish" ) );
  tool.parameters = {
      { QStringLiteral( "client_request_id" ), QStringLiteral( "string" ), QObject::tr( "调用方请求号（幂等键）" ), true },
      { QStringLiteral( "publish_intent" ), QStringLiteral( "string" ),
        QObject::tr( "执行阶段：prepare / compute-only / publish" ), true,
        { QStringLiteral( "prepare" ), QStringLiteral( "compute-only" ), QStringLiteral( "publish" ) } },
      { QStringLiteral( "inputs" ), QStringLiteral( "object" ),
        QObject::tr( "prepare：{mode, well_ref, features, processed[, model_ref]}；compute-only/publish：{source_operation_id}" ),
        true },
      { QStringLiteral( "parameters" ), QStringLiteral( "object" ),
        QObject::tr( "fit prepare 可选：{method, k, seed, max_iterations}；apply 与继承阶段须省略" ), false },
      { QStringLiteral( "contract_version" ), QStringLiteral( "integer" ), QObject::tr( "能力契约版本；v1 仅接受 1" ), false, {}, 1, 1 },
      { QStringLiteral( "binding_mode" ), QStringLiteral( "string" ), QObject::tr( "绑定模式；v1 仅支持 pinned-value" ), false,
        { QStringLiteral( "pinned-value" ) } } };
  tool.resultSchemaJson = QStringLiteral(
      R"({"type":"object","required":["code"],"properties":{"ok":{"type":"boolean"},"code":{"type":"string"},"operationId":{"type":"string"},"execution":{"type":"string"},"commitState":{"type":"string"},"presentation":{"type":"string"},"computeCount":{"type":"integer"},"resultRef":{"type":"object"},"commitReceiptRef":{"type":"string"},"requestHash":{"type":"string"},"frozen":{"type":"object"},"model_ref":{"type":"object"}}})");
  return tool;
}

AiToolSpec readToolSpec()
{
  AiToolSpec tool;
  tool.name = QString::fromLatin1( kReadTool );
  tool.title = QObject::tr( "读取聚类模型与逐行结果" );
  tool.description = QObject::tr(
      "只读：按 operation_id 认证读取 paleo.well_cluster 已计算或已发布成果。view=summary 返回模式、特征合同、"
      "行/缺测统计、模型语义（confidence 含义、迭代、似然回退事实、收敛原因未知）、变换摘要与 model_ref；"
      "view=model 按中心分页返回实际中心/方差/权重；view=samples 按原始行号分页返回 MD、簇码、confidence、"
      "平方距离与有效性（无效行 cluster=-1、数值为 null）。不接受文件路径，不触发重算或显示。" );
  tool.requiresLocalOrt = false;
  tool.effects = paleo::host::Read;
  tool.parameters = {
      { QStringLiteral( "operation_id" ), QStringLiteral( "string" ), QObject::tr( "paleo.well_cluster 返回的 operationId" ), true },
      { QStringLiteral( "view" ), QStringLiteral( "string" ), QObject::tr( "视图：summary / model / samples（缺省 summary）" ), false,
        { QStringLiteral( "summary" ), QStringLiteral( "model" ), QStringLiteral( "samples" ) } },
      { QStringLiteral( "first_index" ), QStringLiteral( "integer" ),
        QObject::tr( "model：起始中心序号；samples：起始原始行号（提供 cursor 时须省略）" ), false, {}, 0, kUnbounded },
      { QStringLiteral( "count" ), QStringLiteral( "integer" ),
        QObject::tr( "每页项数（model 1–%1 缺省 %2；samples 1–%3 缺省 %4）" )
            .arg( kMaxReadCenters )
            .arg( kDefaultReadCenters )
            .arg( kMaxReadRows )
            .arg( kDefaultReadRows ),
        false, {}, 1, double( kMaxReadRows ) },
      { QStringLiteral( "cursor" ), QStringLiteral( "string" ), QObject::tr( "上一页 next_cursor（绑定会话作用域、视图与成果摘要）" ), false } };
  tool.resultSchemaJson = QStringLiteral(
      R"({"type":"object","required":["code"],"properties":{"ok":{"type":"boolean"},"code":{"type":"string"},"contract":{"type":"string"},"view":{"type":"string"},"operation_id":{"type":"string"},"computed_by_operation_id":{"type":"string"},"page":{"type":"object"},"rows":{"type":"array"},"model_ref":{"type":"object"}}})");
  return tool;
}

} // namespace

void appendAgentWellClusterTools( QVector<AiToolSpec> &specs )
{
  specs.append( computeToolSpec() );
  specs.append( readToolSpec() );
}

bool isWellClusterTool( const QString &name )
{
  return isWellClusterComputeTool( name ) || isWellClusterReadTool( name );
}

bool isWellClusterComputeTool( const QString &name )
{
  return name == QLatin1String( kComputeTool );
}

bool isWellClusterReadTool( const QString &name )
{
  return name == QLatin1String( kReadTool );
}

QJsonObject wellClusterToolSchema( const QString &name )
{
  if( !isWellClusterComputeTool( name ) )
    return QJsonObject{};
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
  inputs.insert( QStringLiteral( "properties" ),
                  QJsonObject{
                      { QStringLiteral( "mode" ), stringSchema( QObject::tr( "fit 拟合新模型；apply 应用认证模型" ),
                                                               { QStringLiteral( "fit" ), QStringLiteral( "apply" ) } ) },
                      { QStringLiteral( "well_ref" ),
                        QJsonObject{ { QStringLiteral( "type" ), QStringLiteral( "object" ) },
                                     { QStringLiteral( "description" ), QObject::tr( "paleo.query_project 返回的完整 well_ref 对象" ) } } },
                      { QStringLiteral( "features" ),
                        QJsonObject{ { QStringLiteral( "type" ), QStringLiteral( "array" ) },
                                     { QStringLiteral( "description" ),
                                       QObject::tr( "2–8 个有序特征，按 slot 升序；MD 只作行坐标不进矩阵" ) },
                                     { QStringLiteral( "minItems" ), kMinFeatures },
                                     { QStringLiteral( "maxItems" ), kMaxFeatures },
                                     { QStringLiteral( "items" ), featureSchema() } } },
                      { QStringLiteral( "processed" ),
                        QJsonObject{ { QStringLiteral( "type" ), QStringLiteral( "boolean" ) },
                                     { QStringLiteral( "description" ), QObject::tr( "显式选择读取 processed (true) 或 raw (false) 曲线值" ) } } },
                      { QStringLiteral( "model_ref" ), modelRefSchema() },
                      { QStringLiteral( "source_operation_id" ),
                        stringSchema( QObject::tr( "compute-only 继承 prepare 或 publish 提交已计算成果的持久 operationId" ) ) } } );
  properties.insert( QStringLiteral( "inputs" ), inputs );

  QJsonObject parameters = properties.value( QStringLiteral( "parameters" ) ).toObject();
  parameters.insert( QStringLiteral( "additionalProperties" ), false );
  parameters.insert( QStringLiteral( "properties" ),
                     QJsonObject{
                         { QString::fromLatin1( key::kMethod ),
                           stringSchema( QObject::tr( "聚类方法（缺省 kmeans）" ), { QStringLiteral( "kmeans" ), QStringLiteral( "diag_gmm" ) } ) },
                         { QString::fromLatin1( key::kK ), integerSchema( QObject::tr( "请求簇数 1–32（缺省 2；实际簇数可更小）" ), kMinK, kMaxK ) },
                         { QString::fromLatin1( key::kSeed ),
                           stringSchema( QObject::tr( "随机种子：uint64 十进制字符串（缺省 \"42\"）" ) ) },
                         { QString::fromLatin1( key::kMaxIterations ),
                           integerSchema( QObject::tr( "最大迭代数 1–200（缺省 100；达到上限不等于收敛）" ), kMinIterations, kMaxIterations ) } } );
  properties.insert( QStringLiteral( "parameters" ), parameters );

  schema.insert( QStringLiteral( "properties" ), properties );
  schema.insert( QStringLiteral( "required" ), required );
  schema.insert( QStringLiteral( "additionalProperties" ), false );
  return schema;
}

QString validateWellClusterToolArguments( const QString &name, const QJsonObject &arguments )
{
  if( isWellClusterComputeTool( name ) )
  {
    WellClusterRequest req;
    return decodeWellClusterRequest( arguments, &req );
  }
  if( isWellClusterReadTool( name ) )
  {
    WellClusterReadRequest req;
    return decodeWellClusterReadRequest( arguments, &req );
  }
  return QStringLiteral( "tool_not_found" );
}

QString wellClusterReadinessCode( const DataCatalog *catalog, const QString &projectDir, bool hasSourceResolver,
                                  bool hasTaskService, bool hasRecovery, const QString &toolName,
                                  const QJsonObject &arguments, bool listing )
{
  if( !isWellClusterTool( toolName ) )
    return QStringLiteral( "tool_not_found" );
  if( !hasTaskService )
    return QStringLiteral( "task_service_unavailable" );
  if( isWellClusterReadTool( toolName ) )
    return hasRecovery ? QString() : QStringLiteral( "host_unavailable" );
  if( isWellClusterComputeTool( toolName ) )
  {
    if( listing )
    {
      if( !catalog || !catalog->isOpen() )
        return QStringLiteral( "catalog_unavailable" );
      return hasSourceResolver ? QString() : QStringLiteral( "source_resolver_unavailable" );
    }
    const QString phase = arguments.value( QStringLiteral( "publish_intent" ) ).toString();
    if( phase == QLatin1String( "prepare" ) )
    {
      // 新 prepare 需当前曲线/模型读能力；冻结 compute、已认证 read/replay/publish 不统一套“当前训练源在线”门。
      if( !catalog || !catalog->isOpen() )
        return QStringLiteral( "catalog_unavailable" );
      if( !hasSourceResolver )
        return QStringLiteral( "source_resolver_unavailable" );
      if( !validModelDir( projectDir ) )
        return QStringLiteral( "model_unavailable" );
      return hasRecovery ? QString() : QStringLiteral( "host_unavailable" );
    }
    return hasRecovery ? QString() : QStringLiteral( "host_unavailable" );
  }
  return QStringLiteral( "tool_not_found" );
}

} // namespace paleo::well_cluster_tools
