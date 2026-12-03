// 层：功能
#include "domaintools.h"
#include "geostatictools.h"
#include "planpreviewtool.h"
#include "pythonanalysistools.h"
#include "../../services/toolresultprotocol.h"
#include "../../services/pythonnumerictablequery.h"
#include "../../services/pythonseismictracequery.h"

#include <QJsonArray>
#include <QJsonDocument>

#include <cmath>
#include <limits>

#include "../../catalog/catalogroles.h"
#include "../../services/artifactversioncapability.h"
void appendAgentOperationTools(QVector<AiToolSpec> &specs);
#include "mapdisplaytools.h" // I3：精确名称集合（isMapDisplayTool）与五工具声明
#include "mapobservationtools.h" // J2：精确名称集合（isMapObservationTool）与四观测工具
#include "services/mapobservationcontract.h" // J2：isMapObservationTool 唯一定义
#include "capabilityinspectiontool.h" // I5：能力目录只读检查工具（paleo.capability_inspect）
#include "toolselectiontools.h" // M3：有预算的按需工具声明选择（paleo.select_tools）
#include "navigationtools.h" // I4：精确名称集合（isNavigationTool）与六工具声明
#include "welldisplaytools.h" // K2：精确名称集合（isWellDisplayTool）与七工具声明/嵌套严格校验
#include "seismicdisplaytools.h" // L2：精确名称集合（isSeismicDisplayTool）与七工具声明/嵌套严格校验
#include "seismic3ddisplaytools.h" // M5：精确名称集合与八工具声明/嵌套严格校验
#include "wellsectiondisplaytools.h" // M2：精确名称集合（isWellSectionDisplayTool）与八工具声明/严格校验
#include "unitonnxtools.h" // I2：unit.onnx_predict（工具工厂与形状/就绪校验在本文件族）
#include "petrophystools.h" // J1：paleo.petrophysics_curve / paleo.petrophysics_curve_read（工具工厂、嵌套 schema、严格校验、就绪委托）
#include "traceinversiontools.h" // K1：受管单道相对阻抗反演原子（inputs / compute / read）
#include "synthetictools.h" // L1：受管井曲线合成地震记录原子（inputs / compute / read）
#include "curveexpressiontools.h" // M4：受管测井曲线受限表达式计算原子（compute / read）
#include "wellclustertools.h" // M1：受管多曲线原生聚类模型原子（compute / read）
#include "../../domain/wellfaciesrequest.h"
#include "../../domain/wellref.h"
#include "../../services/projectquerytopics.h"
#include "../tileinference.h"     // G3：网格上限与 schema 单源
#include "../horizonsuggest.h"    // G3：PW-013 建议输入上限与 schema 单源

// ai/chat — 领域工具表实现（方向51）。
//
// 工具对应 src/ai 的推理能力与 catalog 只读查询面：
//   1. paleo.tile_classification        → tileinference.h + PaleoOnnxService
//   2. paleo.horizon_tracking_suggestion → horizonsuggest.h:suggestHorizonTracking
//   3. paleo.well_facies_prediction      → wellfaciesservice.h:WellFaciesService
//   4. paleo.query_project               → catalog/datacatalog.h 只读查询（方向77）
//   5. paleo.asset_lineage               → services/derivationgraph.h 血缘闭包（方向77）
// 描述的名字/入参/出参就是它们的真实签名轮廓；没有一项是本方向新发明的能力。

namespace {
bool jsonTypeMatches(const QString &expected, const QJsonValue &value) {
  if (expected == QLatin1String("string"))
    return value.isString();
  if (expected == QLatin1String("number"))
    return value.isDouble();
  if (expected == QLatin1String("integer")) {
    // PW-060：整数须是有限整值且落在 int 域；文本须整串可解析（"12" 可，"abc"/1.5 不可）。
    if (value.isDouble()) {
      const double d = value.toDouble();
      return std::isfinite(d) && d == std::floor(d) &&
             d >= double(std::numeric_limits<int>::min()) &&
             d <= double(std::numeric_limits<int>::max());
    }
    if (value.isString()) {
      bool ok = false;
      value.toString().trimmed().toInt(&ok);
      return ok;
    }
    return false;
  }
  if (expected == QLatin1String("boolean"))
    return value.isBool();
  if (expected == QLatin1String("object"))
    return value.isObject();
  if (expected == QLatin1String("array"))
    return value.isArray();
  return true; // 未知类型：不挡（表由本目录维护，类型词有限）
}

// G3/W3：严格外部档的整数表示——必须是 JSON 原生 double（模型输出里
// "16" 文本、1.5、1e300、null/bool 均拒），有限、整值且落在 int 域。
// 宽松档（jsonTypeMatches 的文本整数口径）只保留给宿主内部兼容调用。
bool strictIntegerValue(const QJsonValue &value) {
  if (!value.isDouble())
    return false;
  const double d = value.toDouble();
  return std::isfinite(d) && d == std::floor(d) &&
         d >= double(std::numeric_limits<int>::min()) &&
         d <= double(std::numeric_limits<int>::max());
}

const QList<paleo::query::QueryTopicRule> &modelQueryTopics() {
  static const auto topics = [] {
    auto rules = paleo::query::queryTopicRules();
    // Typed topics retain their own SourceRef and decimal-ID decoders.
    rules.append(paleo::query::QueryTopicRule{"numeric_table_projection", {"source_ref", "table_id"},
        {"topic", "source_ref", "table_id", "max_bytes"}});
    rules.append(paleo::query::QueryTopicRule{"seismic_trace_descriptor", {"source_ref", "volume_id"},
        {"topic", "source_ref", "volume_id", "max_bytes"}});
    return rules;
  }();
  return topics;
}

QJsonObject queryTopicCondition(const paleo::query::QueryTopicRule &rule,
                                const QJsonObject &properties) {
  QJsonObject fields;
  for (auto it = properties.constBegin(); it != properties.constEnd(); ++it)
    if (!rule.allowed.contains(it.key())) fields.insert(it.key(), false);
  if (rule.allowed.contains("page_size"))
    fields.insert("page_size", QJsonObject{{"type", "integer"},
        {"minimum", rule.pageSizeMin}, {"maximum", rule.pageSizeMax}, {"default", rule.pageSizeDefault}});
  if (rule.allowed.contains("max_bytes"))
    fields.insert("max_bytes", QJsonObject{{"type", "integer"},
        {"minimum", rule.maxBytesMin}, {"maximum", rule.maxBytesMax}, {"default", rule.maxBytesDefault}});
  QJsonArray required;
  for (const auto &key : rule.required) required.append(key);
  const QJsonObject when{{"properties", QJsonObject{{"topic", QJsonObject{{"const", rule.topic}}}}}};
  QJsonObject then{{"properties", fields}};
  if (!required.isEmpty()) then.insert("required", required);
  return {{"if", when}, {"then", then}};
}

// G3/W4：带数值域的参数规格（C++20 不允许位置+指定混合初始化，统一走
// 具名构造；域值与运行期检查同源）。
AiToolParamSpec boundedParameter(const QString &name, const QString &type,
                                 const QString &description, bool required,
                                 double minimum, double maximum) {
  AiToolParamSpec spec{name, type, description, required, {}};
  spec.minimum = minimum;
  spec.maximum = maximum;
  return spec;
}
} // namespace

QJsonObject AiToolParamSpec::toJsonSchema() const {
  QJsonObject schema;
  schema.insert(QStringLiteral("type"), type);
  if (!description.isEmpty())
    schema.insert(QStringLiteral("description"), description);
  if (!enumValues.isEmpty()) {
    QJsonArray allowed;
    for (const QString &value : enumValues)
      allowed.append(value);
    schema.insert(QStringLiteral("enum"), allowed);
  }
  if (std::isfinite(minimum))
    schema.insert(QStringLiteral("minimum"), minimum);
  if (std::isfinite(maximum))
    schema.insert(QStringLiteral("maximum"), maximum);
  return schema;
}

QJsonObject AiToolSpec::toJsonSchema() const {
  if(isPythonAnalysisTool(name))return pythonAnalysisToolSchema(name);
  if(paleo::geostat_atom::isGeostatAtomTool(name))return paleo::geostat_atom::geostatAtomToolSchema(name);
  if(paleo::petrophys_tools::isPetrophysCurveTool(name))return paleo::petrophys_tools::petrophysToolSchema(name);
  if(paleo::trace_inversion_tools::isTraceInversionComputeTool(name))return paleo::trace_inversion_tools::traceInversionToolSchema(name);
  if(paleo::synthetic_tools::isSyntheticComputeTool(name))return paleo::synthetic_tools::syntheticToolSchema(name);
  if(paleo::curve_expr_tools::isCurveExpressionComputeTool(name))return paleo::curve_expr_tools::curveExpressionToolSchema(name);
  if(paleo::well_cluster_tools::isWellClusterComputeTool(name))return paleo::well_cluster_tools::wellClusterToolSchema(name);
  if(paleo::agent::mapobs::isMapObservationTool(name))return paleo::agent::mapobs::mapObservationToolSchema(name);
  if(paleo::agent::welldisplay::isWellDisplayTool(name))return paleo::agent::welldisplay::wellDisplayToolSchema(*this);
  if(paleo::agent::seismicdisplay::isSeismicDisplayTool(name))return paleo::agent::seismicdisplay::seismicDisplayToolSchema(*this);
  if(name==QLatin1String(paleo::chat::kSelectToolsTool))return paleo::chat::toolSelectionParametersSchema();
  if(paleo::agent::seismic3ddisplay::isSeismic3DDisplayTool(name))return paleo::agent::seismic3ddisplay::seismic3DDisplayToolSchema(*this);
  if(paleo::agent::wellsectiondisplay::isWellSectionDisplayTool(name))return paleo::agent::wellsectiondisplay::wellSectionDisplayToolSchema(*this);
  if(name==QLatin1String("paleo.well_facies_prediction"))return paleo::wellfacies::requestJsonSchema();
  QJsonObject schema;
  schema.insert(QStringLiteral("type"), QStringLiteral("object"));
  QJsonObject properties;
  QJsonArray required;
  for (const AiToolParamSpec &parameter : parameters) {
    properties.insert(parameter.name, parameter.toJsonSchema());
    if (parameter.required)
      required.append(parameter.name);
  }
  schema.insert(QStringLiteral("properties"), properties);
  if (!required.isEmpty())
    schema.insert(QStringLiteral("required"), required);
  schema.insert(QStringLiteral("additionalProperties"), false);
  if (name==QLatin1String("paleo.query_project")) {
    properties.insert("source_ref",paleo::python::numericTableProjectionSourceSchema());
    schema.insert("properties",properties);
    QJsonArray conditions;
    const auto topics = properties.value("topic").toObject().value("enum").toArray();
    for (const auto &rule : modelQueryTopics())
      if (topics.contains(rule.topic)) conditions.append(queryTopicCondition(rule, properties));
    schema.insert("allOf", conditions);
  }
  if (name==QLatin1String("paleo.horizon_tracking_suggestion")) {
    // G3/W4：seeds 元素形状此前只有描述文本；运行期（aichattoolrunner 的
    // PW-013 检查）一直限制整数线号/非负样点与种子数上限——这里把既有
    // 规则反映进 schema，运行期检查保留不删。具名构造见上。
    QJsonObject axis{{"type", "integer"}, {"minimum", -kMaxLineNumberAbs}, {"maximum", kMaxLineNumberAbs}};
    QJsonObject sample{{"type", "integer"}, {"minimum", 0}, {"maximum", kMaxLineNumberAbs}};
    QJsonObject itemProperties{{"inline", axis}, {"xline", axis}, {"sample_index", sample}};
    QJsonObject item{{"type", "object"}, {"additionalProperties", false},
      {"required", QJsonArray{"inline", "xline", "sample_index"}},
      {"properties", itemProperties}};
    auto horizonProperties=schema.value("properties").toObject();
    auto seeds=horizonProperties.value("seeds").toObject();
    seeds.insert(QStringLiteral("minItems"), 1);
    seeds.insert(QStringLiteral("maxItems"), kMaxSuggestSeeds);
    seeds.insert(QStringLiteral("items"),item);
    horizonProperties.insert("seeds",seeds);
    schema.insert("properties",horizonProperties);
  }
  return schema;
}

QJsonObject AiToolSpec::toChatFunction() const {
  QJsonObject function;
  function.insert(QStringLiteral("name"), name);
  function.insert(QStringLiteral("description"), description);
  function.insert(QStringLiteral("parameters"), toJsonSchema());
  return function;
}

QJsonObject AiToolSpec::modelResultSchema() const {
  return paleo::chat::toolResultEnvelopeSchema(
      QJsonDocument::fromJson(resultSchemaJson.toUtf8()).object());
}
unsigned AiToolSpec::effectsForIntent(const QString &intent) const {
  if(isPythonAnalysisTool(name)) {
    const auto phase=paleo::host::computeEffects(intent);return phase?phase|paleo::host::LocalExecute:0u;
  }
  if (isAiCapabilityTool(name) || name == QLatin1String("paleo.tile_classification_v2"))
    return paleo::host::computeEffects(intent);
  return effects;
}
unsigned AiToolSpec::effectsForArguments(const QJsonObject &arguments) const {
  auto result=effectsForIntent(arguments.value("publish_intent").toString());
  if(name==QLatin1String("paleo.query_project") && arguments.value("topic")==QLatin1String("well_facies_models"))
    result|=paleo::host::ExternalTransfer;
  return result;
}

QString AiToolSpec::validateParameters(const QJsonObject &arguments) const {
  if(name==QLatin1String(paleo::chat::kSelectToolsTool))return paleo::chat::validateToolSelectionArguments(arguments);
  if(isPythonAnalysisTool(name))return validatePythonAnalysisArguments(name,arguments);
  if(name==QLatin1String("paleo.query_project")&&arguments.value("topic")==QLatin1String("seismic_trace_descriptor")) {
    paleo::document::SourceRef source;qlonglong volumeId=0;
    return paleo::python::seismicTraceDescriptorQueryArguments(arguments,source,volumeId);
  }
  if(name==QLatin1String("paleo.query_project")&&arguments.value("topic")==QLatin1String("numeric_table_projection")) {
    paleo::document::SourceRef source;qlonglong tableId=0;
    return paleo::python::numericTableProjectionQueryArguments(arguments,source,tableId);
  }
  if(name==QLatin1String("paleo.query_project")&&arguments.value("topic")==QLatin1String("well_curves")) {
    paleo::document::WellRef well;
    if(!arguments.value("well_ref").isObject()||!paleo::document::wellRefFromJson(arguments.value("well_ref").toObject(),well)||!well.modelAvailable)
      return QStringLiteral("invalid_well_ref");
  }
  // G3/W2：主题字段/预算契约（services/projectquerytopics）不在本宽松档
  // 执行——分派层保持既有口径（tst_agent_readiness 钉住 runner 链对
  // unsupported_topic_argument 的机器码 payload）；同一契约在严格外部档
  // （validateExternalArguments，模型边界）、runner 分派
  // （aichattoolrunner_query/_models）与服务入口（ProjectQueryCapability）
  // 三处执行。
  if(name==QLatin1String("paleo.tile_classification_v2")) {
    const auto phase=arguments.value("publish_intent").toString();
    const QStringList required=phase==QLatin1String("prepare")?QStringList{"model","source_version_id"}:QStringList{"source_operation_id"};
    for(const auto &key:required)if(!arguments.value(key).isString() || arguments.value(key).toString().isEmpty())
      return QStringLiteral("tile_required_input:")+key;
  }
  if(name==QLatin1String("paleo.well_facies_prediction")) {
    paleo::wellfacies::Request request;QString code;
    return paleo::wellfacies::requestFromJson(arguments,request,&code)?QString():code;
  }
  if (name==QLatin1String("paleo.query_project") && (arguments.value("topic").toString()==QLatin1String("version") || arguments.value("topic").toString()==QLatin1String("version_parents"))) {
    if (!arguments.value("version_id").isString() || arguments.value("version_id").toString().isEmpty())
      return QObject::tr("topic=version/version_parents 须给精确 version_id");
    const auto revision=arguments.value("catalog_revision");
    if (arguments.contains("catalog_revision") && (!revision.isDouble() || !std::isfinite(revision.toDouble()) ||
        std::floor(revision.toDouble())!=revision.toDouble() || revision.toDouble()<0 ||
        revision.toDouble()>double(std::numeric_limits<int>::max())))
      return QObject::tr("catalog_revision 须为整数");
  }
  for (const AiToolParamSpec &parameter : parameters) {
    const bool present = arguments.contains(parameter.name);
    // 地统计 publish 的契约文本只要求 source_operation_id。parameters 在 schema
    // 里仍是必填（prepare 不能省），但 publish 省略时必须能进宿主，不能在这里被拒。
    const bool geostatPublishOmitsParameters =
        paleo::geostat_atom::isGeostatAtomTool(name) &&
        arguments.value(QStringLiteral("publish_intent")).toString() == QLatin1String("publish") &&
        parameter.name == QLatin1String("parameters");
    if (parameter.required && !present && !geostatPublishOmitsParameters)
      return QObject::tr("缺少必填参数 %1").arg(parameter.name);
    if (!present)
      continue;
    if (!jsonTypeMatches(parameter.type, arguments.value(parameter.name)))
      return QObject::tr("参数 %1 类型应为 %2").arg(parameter.name,
                                                    parameter.type);
    // 封闭词表（方向77）：词表外取值在本地就拒，省一轮工具往返。
    if (parameter.type == QLatin1String("string") &&
        !parameter.enumValues.isEmpty() &&
        !parameter.enumValues.contains(arguments.value(parameter.name).toString()))
      return QObject::tr("参数 %1 取值须为：%2")
        .arg(parameter.name, parameter.enumValues.join(QLatin1String("、")));
  }
  for (auto it = arguments.begin(); it != arguments.end(); ++it) {
    bool known = false;
    for (const AiToolParamSpec &parameter : parameters)
      if (parameter.name == it.key()) {
        known = true;
        break;
      }
    if (!known)
    {
      // K2：未知键先交严格契约校验——自授权限键（approved/actor/scope 等）给出
      // 机器码 unsupported_argument，而不是泛化的"未知参数"文案。
      if (paleo::agent::welldisplay::isWellDisplayTool(name))
      {
        const QString code = paleo::agent::welldisplay::validateWellDisplayArguments(name, arguments);
        if (!code.isEmpty())
          return code;
      }
      // L2：同口径——地震剖面显示原子的未知键/句柄/patch 形状给出机器码。
      if (paleo::agent::seismicdisplay::isSeismicDisplayTool(name))
      {
        const QString code = paleo::agent::seismicdisplay::validateSeismicDisplayArguments(name, arguments);
        if (!code.isEmpty())
          return code;
      }
      if (paleo::agent::seismic3ddisplay::isSeismic3DDisplayTool(name))
      {
        const QString code = paleo::agent::seismic3ddisplay::validateSeismic3DDisplayArguments(name, arguments);
        if (!code.isEmpty())
          return code;
      }
      // M2：同口径——连井图件显示与检查原子的未知键/句柄/patch 形状给出机器码。
      if (paleo::agent::wellsectiondisplay::isWellSectionDisplayTool(name))
      {
        const QString code = paleo::agent::wellsectiondisplay::validateWellSectionDisplayArguments(name, arguments);
        if (!code.isEmpty())
          return code;
      }
      // J1：未知键先交严格解码器——自授权限键（approved/actor/caller_scope）等
      // 必须给出机器码（untrusted_authority），而不是泛化的"未知参数"文案。
      if (paleo::petrophys_tools::isPetrophysTool(name))
      {
        const QString code = paleo::petrophys_tools::validatePetrophysToolArguments(name, arguments);
        if (!code.isEmpty())
          return code;
      }
      if (paleo::trace_inversion_tools::isTraceInversionTool(name))
      {
        const QString code = paleo::trace_inversion_tools::validateTraceInversionToolArguments(name, arguments);
        if (!code.isEmpty())
          return code;
      }
      if (paleo::synthetic_tools::isSyntheticTool(name))
      {
        const QString code = paleo::synthetic_tools::validateSyntheticToolArguments(name, arguments);
        if (!code.isEmpty())
          return code;
      }
      if (paleo::curve_expr_tools::isCurveExpressionTool(name))
      {
        const QString code = paleo::curve_expr_tools::validateCurveExpressionToolArguments(name, arguments);
        if (!code.isEmpty())
          return code;
      }
      if (paleo::well_cluster_tools::isWellClusterTool(name))
      {
        const QString code = paleo::well_cluster_tools::validateWellClusterToolArguments(name, arguments);
        if (!code.isEmpty())
          return code;
      }
      return QObject::tr("未知参数 %1").arg(it.key());
    }
  }
  // 通用字段（必填/类型/枚举/未知键）先过，再查 I2 的内容形状（阶段相关
  // 的 inputs 结构、契约版本与绑定模式）。
  if (isUnitOnnxTool(name))
    return validateUnitOnnxToolArguments(arguments);
  // J1：compute 与 typed 读取两个工具共用同一严格解码器（宿主 capture 对 compute 再判一次）。
  if(paleo::petrophys_tools::isPetrophysTool(name))
    return paleo::petrophys_tools::validatePetrophysToolArguments(name,arguments);
  if(paleo::trace_inversion_tools::isTraceInversionTool(name))
    return paleo::trace_inversion_tools::validateTraceInversionToolArguments(name,arguments);
  if(paleo::synthetic_tools::isSyntheticTool(name))
    return paleo::synthetic_tools::validateSyntheticToolArguments(name,arguments);
  if(paleo::curve_expr_tools::isCurveExpressionTool(name))
    return paleo::curve_expr_tools::validateCurveExpressionToolArguments(name,arguments);
  if(paleo::well_cluster_tools::isWellClusterTool(name))
    return paleo::well_cluster_tools::validateWellClusterToolArguments(name,arguments);
  return QString();
}

QString AiToolSpec::validateExternalArguments(const QJsonObject &arguments, QString *field) const {
  if (field) field->clear();
  const auto fail = [field](const QString &code, const QString &name) {
    if (field)
      *field = name;
    return code;
  };
  if (name == QLatin1String(paleo::chat::kSelectToolsTool))
    return paleo::chat::validateToolSelectionArguments(arguments, field);
  // J2：四观测工具先走独立严格契约校验，保证缺失必填/枚举/类型错乱也给出
  // 精确机器错误码（如 invalid_parameter_enum / unsupported_sampling_method）。
  if (paleo::agent::mapobs::isMapObservationTool(name)) {
    QString obsField;
    const QString obsCode = paleo::agent::mapobs::validateMapObservationArguments(name, arguments, &obsField);
    if (!obsCode.isEmpty())
      return fail(obsCode, obsField);
  }
  // K2：七工具先走独立严格契约校验——句柄/token 形状、嵌套 patch 形状、互斥
  // 分支与量程关系同样给出精确机器码与字段。
  if (paleo::agent::welldisplay::isWellDisplayTool(name)) {
    QString wdField;
    const QString wdCode = paleo::agent::welldisplay::validateWellDisplayArguments(name, arguments, &wdField);
    if (!wdCode.isEmpty())
      return fail(wdCode, wdField);
  }
  // L2：七工具先走独立严格契约校验——句柄/token 形状、patch 形状、视窗模式
  // 互斥分支与量程关系同样给出精确机器码与字段。
  if (paleo::agent::seismicdisplay::isSeismicDisplayTool(name)) {
    QString sdField;
    const QString sdCode = paleo::agent::seismicdisplay::validateSeismicDisplayArguments(name, arguments, &sdField);
    if (!sdCode.isEmpty())
      return fail(sdCode, sdField);
  }
  if (paleo::agent::seismic3ddisplay::isSeismic3DDisplayTool(name)) {
    QString s3dField;
    const QString s3dCode = paleo::agent::seismic3ddisplay::validateSeismic3DDisplayArguments(name, arguments, &s3dField);
    if (!s3dCode.isEmpty())
      return fail(s3dCode, s3dField);
  }
  // M2：八工具先走独立严格契约校验——句柄/token 形状、patch 形状、互斥分支与量程关系。
  if (paleo::agent::wellsectiondisplay::isWellSectionDisplayTool(name)) {
    QString wsField;
    const QString wsCode = paleo::agent::wellsectiondisplay::validateWellSectionDisplayArguments(name, arguments, &wsField);
    if (!wsCode.isEmpty())
      return fail(wsCode, wsField);
  }
  if (paleo::trace_inversion_tools::isTraceInversionTool(name)) {
    const QString invCode = paleo::trace_inversion_tools::validateTraceInversionToolArguments(name, arguments);
    if (!invCode.isEmpty())
      return fail(invCode, {});
  }
  if (paleo::synthetic_tools::isSyntheticTool(name)) {
    const QString synCode = paleo::synthetic_tools::validateSyntheticToolArguments(name, arguments);
    if (!synCode.isEmpty())
      return fail(synCode, {});
  }
  if (paleo::curve_expr_tools::isCurveExpressionTool(name)) {
    QString ceField;
    const QString ceCode = paleo::curve_expr_tools::validateCurveExpressionToolArguments(name, arguments, &ceField);
    if (!ceCode.isEmpty())
      return fail(ceCode, ceField);
  }
  if (paleo::well_cluster_tools::isWellClusterTool(name)) {
    const QString wcCode = paleo::well_cluster_tools::validateWellClusterToolArguments(name, arguments);
    if (!wcCode.isEmpty())
      return fail(wcCode, {});
  }
  // W2：主题字段/预算域（query_project 非 typed 主题；typed 主题的专业
  // 解析器在 validateParameters（宽松档）已先行，这里不重复）。
  if (name == QLatin1String("paleo.query_project")) {
    QString topicField;
    const QString topicCode = paleo::query::validateQueryTopicArguments(arguments, &topicField);
    if (!topicCode.isEmpty())
      return fail(topicCode, topicField);
  }
  for (const AiToolParamSpec &parameter : parameters) {
    if (!arguments.contains(parameter.name))
      continue;
    const QJsonValue value = arguments.value(parameter.name);
    // W3：严格表示——integer/number 必须是 JSON 原生数值。整数文本
    // （"16"）只属宿主内部宽松档；新外部模型请求在此明确失败，
    // 不带着「校验通过但解码成另一值」的表示进入 provider。
    if (parameter.type == QLatin1String("integer")) {
      if (!strictIntegerValue(value))
        return fail(QStringLiteral("invalid_integer_representation"), parameter.name);
    } else if (parameter.type == QLatin1String("number")) {
      if (!value.isDouble() || !std::isfinite(value.toDouble()))
        return fail(QStringLiteral("invalid_number_representation"), parameter.name);
    }
    if (value.isDouble() && std::isfinite(value.toDouble())) {
      if (std::isfinite(parameter.minimum) && value.toDouble() < parameter.minimum)
        return fail(QStringLiteral("argument_out_of_range"), parameter.name);
      if (std::isfinite(parameter.maximum) && value.toDouble() > parameter.maximum)
        return fail(QStringLiteral("argument_out_of_range"), parameter.name);
    }
  }
  if (name == QLatin1String("paleo.horizon_tracking_suggestion")) {
    if (arguments.value("model").toString().isEmpty())
      return fail(QStringLiteral("missing_required_field"), QStringLiteral("model"));
    const auto seeds = arguments.value("seeds").toArray();
    if (seeds.isEmpty() || seeds.size() > kMaxSuggestSeeds)
      return fail(QStringLiteral("argument_out_of_range"), QStringLiteral("seeds"));
    const qint64 diameter = qint64(arguments.value("radius").toInt()) * 2 + 1;
    const qint64 expanded = qint64(seeds.size()) * diameter * diameter;
    if (expanded > 20000 || expanded * arguments.value("window_samples").toInt() > 8'000'000)
      return QStringLiteral("tracking_expansion_budget");
    for (qsizetype index = 0; index < seeds.size(); ++index) {
      const auto element = seeds.at(index);
      const auto path = QStringLiteral("seeds.%1").arg(index);
      if (!element.isObject()) return fail(QStringLiteral("invalid_seed_shape"), path);
      const auto seed = element.toObject();
      for (const auto &key : seed.keys())
        if (key != QLatin1String("inline") && key != QLatin1String("xline") &&
            key != QLatin1String("sample_index"))
          return fail(QStringLiteral("unsupported_seed_field"), path + '.' + key);
      for (const auto &key : {QStringLiteral("inline"), QStringLiteral("xline"), QStringLiteral("sample_index")}) {
        const auto value = seed.value(key);
        const auto coordinate = path + '.' + key;
        if (value.isUndefined()) return fail(QStringLiteral("missing_required_field"), coordinate);
        if (!strictIntegerValue(value)) return fail(QStringLiteral("invalid_integer_representation"), coordinate);
        const int minimum = key == QLatin1String("sample_index") ? 0 : -kMaxLineNumberAbs;
        if (value.toInt() < minimum || value.toInt() > kMaxLineNumberAbs)
          return fail(QStringLiteral("argument_out_of_range"), coordinate);
      }
    }
  }
  return QString();
}

QVector<AiToolSpec> builtinAiToolSpecs() {
  // 1) tile 分类：existing capability (tileinference + PaleoOnnxService)
  AiToolSpec tile;
  tile.name = QStringLiteral("paleo.tile_classification");
  tile.title = QObject::tr("地震相 tile 分类");
  tile.description = QObject::tr(
    "对给定网格做逐像素/tile 相分类：按 tile 切片读域 → 本地 ONNX 模型推理 → "
    "缝合出等尺寸与请求网格一致的相码图（255 = 无数据）与置信度掩膜。");
  tile.requiresLocalOrt = true;
  tile.effects = paleo::host::Read | paleo::host::PrivateStage | paleo::host::CatalogPublish | paleo::host::Presentation;
  tile.legacyAdapter = true;
  tile.parameters = {
    {QStringLiteral("model"), QStringLiteral("string"),
     QObject::tr("模型名（PaleoOnnxService 命名，位于工程 models/ 目录）"), true},
    boundedParameter(QStringLiteral("grid_columns"), QStringLiteral("integer"),
     QObject::tr("整图网格列数"), true, 1, kMaxTileGridSide),
    boundedParameter(QStringLiteral("grid_rows"), QStringLiteral("integer"),
     QObject::tr("整图网格行数"), true, 1, kMaxTileGridSide),
    {QStringLiteral("tile_rows"), QStringLiteral("integer"),
     QObject::tr("tile 行数（缺省 128）"), false},
    {QStringLiteral("tile_columns"), QStringLiteral("integer"),
     QObject::tr("tile 列数（缺省 128）"), false},
    {QStringLiteral("halo"), QStringLiteral("integer"),
     QObject::tr("tile 四周冗余像素（缺省 8，用于消缝合接缝）"), false},
  };
  tile.resultSchemaJson = QStringLiteral(
    R"({"type":"object","required":["tool","horizon","rows","columns","classes","layer_ids"],"properties":{"tool":{"type":"string"},"horizon":{"type":"string"},"note":{"type":"string"},"rows":{"type":"integer"},"columns":{"type":"integer"},"classes":{"type":"integer"},"tiles_done":{"type":"integer"},"inference_ms":{"type":"number"},"classified_pixels":{"type":"integer"},"nodata_pixels":{"type":"integer"},"mean_confidence":{"type":"number"},"class_histogram":{"type":"object","additionalProperties":{"type":"integer"}},"layer_ids":{"type":"array","items":{"type":"string"}}}})");

  // 2) 层位自动追踪建议
  AiToolSpec horizon;
  horizon.name = QStringLiteral("paleo.horizon_tracking_suggestion");
  horizon.title = QObject::tr("层位追踪建议");
  horizon.description = QObject::tr(
    "从种子点（井位/人工拾取）出发逐道扩张给出层位拾取建议与置信度；"
    "输出的是建议，须逐条接受/否决后才可能落库——不会自动写解释。");
  horizon.requiresLocalOrt = true;
  horizon.parameters = {
    {QStringLiteral("model"), QStringLiteral("string"),
     QObject::tr("道窗 scorer 模型名"), true},
    boundedParameter(QStringLiteral("window_samples"), QStringLiteral("integer"),
     QObject::tr("每道的取窗样本数"), true, 2, kMaxSuggestWindow),
    boundedParameter(QStringLiteral("radius"), QStringLiteral("integer"),
     QObject::tr("种子向 inline/xline 双向扩张的道数半径"), true, 1, kMaxSuggestRadius),
    {QStringLiteral("seeds"), QStringLiteral("array"),
     QObject::tr("种子点列表，元素形如 {\"inline\":0,\"xline\":0,\"sample_index\":0}，"
                 "至多 %1 颗").arg(kMaxSuggestSeeds),
     true},
  };
  horizon.resultSchemaJson = QStringLiteral(
    R"({"type":"object","properties":{"suggestions":{"type":"array","items":{"type":"object","properties":{"inline":{"type":"integer"},"xline":{"type":"integer"},"sample_index":{"type":"integer"},"score":{"type":"number"},"confidence":{"type":"number"},"is_seed":{"type":"boolean"}}}}}})");

  // 3) 测井相预测（HTTP 远端，需用户配置的端点 + 密钥）
  AiToolSpec facies;
  facies.name = QStringLiteral("paleo.well_facies_prediction");
  facies.title = QObject::tr("测井相预测");
  facies.description = QObject::tr(
    "先用 query_project 的 well_facies_models 与 well_facies_inputs 取得精确模型、井和固定层段引用，"
    "再将所选真实 SDK 曲线发送到已配置的测井相端点。每次出现和有效连续段分别预测；"
    "需要声明特征单位、MD 基准、模型版本和稳定请求键。结果保存在私有操作工件中，"
    "不会登记目录成果；取消不能证明远端回滚。未知提交只查询原任务，不重新发送。");
  facies.requiresLocalOrt = false;
  facies.effects = paleo::host::Read | paleo::host::PrivateStage | paleo::host::ExternalTransfer;
  // Input schema and validation both belong to the typed domain request.
  facies.resultSchemaJson = QStringLiteral(
    R"({"type":"object","properties":{"contract":{"const":"paleo.well-facies.result.v2"},"code":{"type":"string"},"status":{"enum":["succeeded","failed","external_unknown","result_unavailable"]},"execution":{"enum":["succeeded","failed","external_unknown","partial"]},"executionScope":{"const":"batch_summary"},"inputOperationId":{"type":"string"},"inputOperation":{"type":"object"},"inputHash":{"type":"string"},"featureSchemaHash":{"type":"string"},"segments":{"type":"array","items":{"type":"object"}},"coverage":{"type":"object"},"retryAdvice":{"type":"string"}}})");

  // 4) 工程数据问答（方向77：只读——catalog 实体/资产/角色/版本摘要，
  // 不做任何推理，不写任何库）。
  AiToolSpec query;
  query.name = QStringLiteral("paleo.query_project");
  query.title = QObject::tr("工程数据查询");
  query.description = QObject::tr(
    "只读查询当前工程的目录事实：井清单（含计划井）、层位清单、资产清单、"
    "单井关联明细或计数摘要。回答「工程里有哪些井/层位/资产、某井有什么"
    "曲线」类问题用这只工具；结果带版本路径（可追溯），不写任何数据。"
    "清单按页返回，hasMore=true 时用 nextCursor 续查；count 为筛选总数，"
    "returnedCount 为本页条目数。井深按来源原值返回，未给出的单位不能推断。");
  query.requiresLocalOrt = false;
  QStringList topics;
  for (const auto &rule : modelQueryTopics()) topics.append(rule.topic);
  query.parameters = {
    {QStringLiteral("topic"), QStringLiteral("string"),
     QObject::tr("查询主题：summary=计数摘要；wells=井清单；horizons=层位"
                 "资产清单；assets=资产清单；well_details=单井关联明细；well_curves=精确井曲线元数据续页；"
                 "numeric_table_projection=精确源表的显式数值投影声明；seismic_trace_descriptor=精确地震体的采样声明；version=严格版本摘要；version_parents=完整父引用续页"),
     true,
     topics},
    {QStringLiteral("source_ref"),QStringLiteral("object"),QObject::tr("numeric_table_projection/seismic_trace_descriptor 的精确 SourceRef；只读声明元数据，不扫描数值或自动推断类型、单位"),false},
    {QStringLiteral("volume_id"),QStringLiteral("string"),QObject::tr("seismic_trace_descriptor 的精确体十进制标识；不按名称、坐标或近邻道回退"),false},
    {QStringLiteral("table_id"),QStringLiteral("string"),QObject::tr("numeric_table_projection 的精确源表十进制标识；不按工作表名回退"),false},
    {QStringLiteral("model_name"),QStringLiteral("string"),QObject::tr("local_models：精确本地模型名；缺省分页列出输入特征、权重指纹和输出声明，实际可用性以 prepare 为准"),false},
    {QStringLiteral("well_ref"),QStringLiteral("object"),QObject::tr("well_facies_inputs/well_curves 所属精确 WellRef；元数据查询不读曲线数值，well_curves 返回可解析的 input_ref，不表示已验收数值或执行"),false},
    {QStringLiteral("wellbore_key"),QStringLiteral("string"),QObject::tr("well_curves 可指定 well_details 中的井筒标识；返回该井筒已确认 LAS 来源的曲线引用及待确认数量"),false},
    {QStringLiteral("model_id"),QStringLiteral("string"),QObject::tr("well_facies_models 精确模型详情；缺省只列 id/version/readiness"),false},
    {QStringLiteral("version_id"),QStringLiteral("string"),
     QObject::tr("version 和 version_parents 的精确目录版本标识。version 返回成果类型和已登记的分析层段。"),false},
    {QStringLiteral("catalog_revision"),QStringLiteral("integer"),
     QObject::tr("目录修订条件（version/version_parents；缺省使用本次宿主目录修订）"),false},
    {QStringLiteral("well_name"), QStringLiteral("string"),
     QObject::tr("井名（well_details 未给 well_id 时使用；按目录规范化匹配）"), false},
    {QStringLiteral("well_id"), QStringLiteral("string"),
     QObject::tr("精确井实体标识；well_details 优先使用此字段"), false},
    {QStringLiteral("cursor"), QStringLiteral("string"),
     QObject::tr("上一页的 nextCursor；保持主题、筛选及页预算不变"), false},
    {QStringLiteral("page_size"), QStringLiteral("integer"),
     QObject::tr("每页条目预算：目录页1–256，缺省50；well_curves页1–16，缺省16；local_models页1–64，缺省16"), false},
    {QStringLiteral("max_bytes"), QStringLiteral("integer"),
     QObject::tr("完整JSON页字节预算：目录页2048–65536；local_models页1024–32768；缺省8192"), false},
    {QStringLiteral("role"), QStringLiteral("string"),
     // 角色清单单源：catalogRoles() 生成（分组名+清单），不再手写串。
     // 「等」字保留——工程 project_area.json 自定义角色不在词表内。
     QObject::tr("关联角色过滤（词表角色按分组：%1 等），作用于 well_details")
         .arg(catalogRoleListForAi()),
     false},
    {QStringLiteral("asset_type"), QStringLiteral("string"),
     QObject::tr("资产类型过滤（如 well_log/horizon/seismic），作用于 assets"),
     false},
  };
  query.resultSchemaJson = QStringLiteral(
    R"({"type":"object","properties":{"tool":{"type":"string"},"topic":{"type":"string"},)"
    R"("count":{"type":"integer"},"wells":{"type":"array","items":{"type":"object"}},)"
    R"("horizons":{"type":"array","items":{"type":"object"}},"assets":{"type":"array","items":{"type":"object"}},)"
    R"("links":{"type":"array","items":{"type":"object"}},"entities":{"type":"object"},)"
    R"("assets_by_type":{"type":"object"},"revision":{"type":"integer"}}})");
  auto querySchema=QJsonDocument::fromJson(query.resultSchemaJson.toUtf8()).object();
  auto queryProperties=querySchema.value("properties").toObject();
  queryProperties.insert("version",paleo::capability::ArtifactVersionCapability::resultSchema());
  queryProperties.insert("contract",QJsonObject{{"type","string"}});
  queryProperties.insert("returnedCount",QJsonObject{{"type","integer"}});
  queryProperties.insert("totalCount",QJsonObject{{"type",QJsonArray{"integer","null"}}});
  queryProperties.insert("hasMore",QJsonObject{{"type","boolean"}});
  queryProperties.insert("nextCursor",QJsonObject{{"type",QJsonArray{"string","null"}}});
  queryProperties.insert("coverage",QJsonObject{{"type","object"}});
  queryProperties.insert("parents",QJsonObject{{"type","array"},{"items",QJsonObject{{"type","object"}}}});
  queryProperties.insert("curves",QJsonObject{{"type","array"},{"items",QJsonObject{{"type","object"}}}});
  queryProperties.insert("metadataOnly",QJsonObject{{"type","boolean"}});
  queryProperties.insert("numericPayloadBytes",QJsonObject{{"type","string"}});
  queryProperties.insert("sourceMetadataBytes",QJsonObject{{"type","string"}});
  queryProperties.insert("metadataTextBytes",QJsonObject{{"type","string"}});
  queryProperties.insert("metadataReadBudgetBytes",QJsonObject{{"type","string"}});
  querySchema.insert("properties",queryProperties);
  query.resultSchemaJson=QString::fromUtf8(QJsonDocument(querySchema).toJson(QJsonDocument::Compact));

  // 5) 派生血缘闭包（方向77：只读——「这个图件是从哪些源来的」）。
  AiToolSpec lineage;
  lineage.name = QStringLiteral("paleo.asset_lineage");
  lineage.title = QObject::tr("资产血缘查询");
  lineage.description = QObject::tr(
    "只读分页查询某资产的派生血缘：分别追溯上游与下游版本。节点带版本路径与阶段；"
    "selection 只含本页节点，跨页边保留版本引用。hasMore=true 时用 nextCursor "
    "继续，未续完不视为完整闭包。");
  lineage.requiresLocalOrt = false;
  lineage.parameters = {
    {QStringLiteral("asset"), QStringLiteral("string"),
     QObject::tr("资产名或 id（versionId / assetId / 显示名，按此序解析）"),
     true},
    boundedParameter(QStringLiteral("upstream_depth"), QStringLiteral("integer"),
     QObject::tr("上游追溯深度（缺省 3，0-12）"), false, 0, 12),
    boundedParameter(QStringLiteral("downstream_depth"), QStringLiteral("integer"),
     QObject::tr("下游追溯深度（缺省 1，0-12）"), false, 0, 12),
    {QStringLiteral("cursor"), QStringLiteral("string"),
     QObject::tr("上一页的 nextCursor；保持主题、筛选及页预算不变"), false},
    {QStringLiteral("page_size"), QStringLiteral("integer"),
     QObject::tr("每页最大条目数（1–256，缺省50）"), false},
    {QStringLiteral("max_bytes"), QStringLiteral("integer"),
     QObject::tr("完整JSON页的UTF-8字节预算（2048–65536，缺省8192）"), false},
  };
  lineage.resultSchemaJson = QStringLiteral(
    R"({"type":"object","properties":{"tool":{"type":"string"},"asset":{"type":"string"},)"
    R"("version_id":{"type":"string"},"available":{"type":"boolean"},)"
    R"("nodes":{"type":"array","items":{"type":"object"}},"edges":{"type":"array","items":{"type":"object"}},)"
    R"("selection":{"type":"object","properties":{"count":{"type":"integer"},)"
    R"("version_ids":{"type":"array","items":{"type":"string"}}}}}})");
  auto lineageSchema=QJsonDocument::fromJson(lineage.resultSchemaJson.toUtf8()).object();
  auto lineageProperties=lineageSchema.value("properties").toObject();
  for(const auto &key:QStringList{"contract","returnedCount","totalCount","hasMore","nextCursor","coverage"})
    lineageProperties.insert(key,queryProperties.value(key));
  lineageSchema.insert("properties",lineageProperties);
  lineage.resultSchemaJson=QString::fromUtf8(QJsonDocument(lineageSchema).toJson(QJsonDocument::Compact));

  auto capabilityTool = [](const QString &name, const QString &title, const QString &description) {
    AiToolSpec spec;
    spec.name = name;
    spec.title = title;
    spec.description = description;
    spec.requiresLocalOrt = false;
    QStringList intents{QStringLiteral("compute-only"), QStringLiteral("publish")};
    if (name == QLatin1String("paleo.constraint_idw"))
      intents.prepend(QStringLiteral("prepare"));
    spec.parameters = {
        {QStringLiteral("contract_version"), QStringLiteral("integer"),
         QObject::tr("能力契约版本；缺省 1"), false},
        {QStringLiteral("client_request_id"), QStringLiteral("string"),
         QObject::tr("调用方请求号"), true},
        {QStringLiteral("binding_mode"), QStringLiteral("string"),
         QObject::tr("pinned-value、follow-object-head 或 follow-selection"), true,
         {QStringLiteral("pinned-value"), QStringLiteral("follow-object-head"),
          QStringLiteral("follow-selection")}},
        {QStringLiteral("binding_id"), QStringLiteral("string"),
         QObject::tr("follow-selection 的选择绑定"), false},
        {QStringLiteral("frozen_head"), QStringLiteral("string"),
         QObject::tr("冻结时的对象头"), false},
        {QStringLiteral("current_head"), QStringLiteral("string"),
         QObject::tr("忽略。提交头只来自宿主，模型填写无效"), false},
        {QStringLiteral("publish_intent"), QStringLiteral("string"), {}, false, intents},
        {QStringLiteral("parameters"), QStringLiteral("object"),
         QObject::tr("算法参数。默认值只来自 AlgorithmSpec，不在工具描述里复制"), true},
        {QStringLiteral("inputs"), QStringLiteral("object"),
         QObject::tr("显式输入引用与冻结值"), true},
    };
    spec.resultSchemaJson = QStringLiteral(
        "{\"type\":\"object\",\"properties\":{\"code\":{\"type\":\"string\"},\"operationId\":{\"type\":\"string\"}}}");
    return spec;
  };
  const AiToolSpec depth = capabilityTool(
      QStringLiteral("paleo.depth_convert_batch"), QObject::tr("时深批转换"),
      QObject::tr("按显式井样、时深语义和模型修订做批转换。不读取当前选中井。"));
  const AiToolSpec seismic = capabilityTool(
      QStringLiteral("paleo.seismic_attribute_group"), QObject::tr("地震属性组"),
      QObject::tr("对调用方给出的道缓冲计算 RMS、包络或相干。不附带无关时深依赖。"));
  const AiToolSpec constraint = capabilityTool(
      QStringLiteral("paleo.constraint_idw"), QObject::tr("约束 IDW"),
      QObject::tr("prepare 只校验。compute-only 调用已有约束 IDW 核并返回暂存栅格引用。"));
  AiToolSpec read;
  read.name = QStringLiteral("paleo.read_result");
  read.title = QObject::tr("读取工具结果");
  read.description = QObject::tr("只读会话结果引用。数组/对象按页，长字符串按码点片段；引用过期或作用域改变时明确报错，不重新执行业务。");
  read.parameters = {
      {"result_ref", "string", QObject::tr("chat-result-v1 不透明引用"), true},
      {"selector", "string", QObject::tr("JSON Pointer；默认根，不携带路径"), false},
      {"cursor", "string", QObject::tr("上一页 nextCursor，须保持相同 selector"), false},
      {"mode", "string", QObject::tr("自动分页或字符串片段"), false, {"auto", "text_parts"}},
      boundedParameter("page_size", "integer", QObject::tr("每页 1–128 个元素"), false, 1, 128),
      boundedParameter("max_bytes", "integer", QObject::tr("请求字节上限（UTF-8 JSON，768–65536）；宿主回包可能更小，以实际页与 nextCursor 为准"), false,
                       paleo::chat::kMinimumEnvelopeBytes, paleo::chat::kResultHardBytes)};
  read.resultSchemaJson = QStringLiteral("{\"type\":\"object\",\"required\":[\"code\"]}");
  QVector<AiToolSpec> specs{tile, horizon, facies, query, lineage, depth, seismic, constraint, read};
  // I1 地统计原子工具（paleo.geostat_kriging / paleo.geostat_sgs）。
  specs.append(paleo::geostat_atom::geostatAtomToolSpecs());
  appendAgentOperationTools(specs);
  // I3：地图显示原子（受管图层目录/可见性/透明度/受限样式，精确五名）。
  appendAgentMapDisplayTools(specs);
  // J2：受管地图观测与空间证据原子（schema / identify / feature_get / sample_raster，精确四名）。
  appendAgentMapObservationTools(specs);
  // I4：语义导航原子（井/地震/地图的业务身份选择、定位与原生预览打开，
  // 精确六名）。
  appendAgentNavigationTools(specs);
  appendAgentUnitOnnxTools(specs);
  // J1：原生测井岩石物理曲线原子（compute）与其成果 typed 读取（Read），精确两名。
  paleo::petrophys_tools::appendAgentPetrophysTools(specs);
  // K2：原生单井曲线视图与显示原子（视图列表/状态/打开/轨道/曲线/测深视窗/清除
  // 覆盖，精确七名）。
  appendAgentWellDisplayTools(specs);
  // L2：原生地震剖面导航与显示原子（视图列表/状态/取片/渲染/增益/视窗/清除覆盖，
  // 精确七名）。
  appendAgentSeismicDisplayTools(specs);
  // M5：已加载主三维地震场景显示与缓存检查原子（精确八名）。
  appendAgentSeismic3DDisplayTools(specs);
  // M2：已加载主连井图件显示与结构化检查原子（精确八名）。
  appendAgentWellSectionDisplayTools(specs);
  // K1：受管单道相对阻抗反演原子（inputs / compute / read），精确三名。
  paleo::trace_inversion_tools::appendAgentTraceInversionTools(specs);
  // L1：受管井曲线合成地震记录原子（inputs / compute / read），精确三名。
  paleo::synthetic_tools::appendAgentSyntheticTools(specs);
  // M4：受管测井曲线受限表达式计算原子（compute / read），精确两名。
  paleo::curve_expr_tools::appendAgentCurveExpressionTools(specs);
  // M1：受管多曲线原生聚类模型原子（compute / read），精确两名。
  paleo::well_cluster_tools::appendAgentWellClusterTools(specs);
  // H5：纯预检提案工具（只 decode+validate，执行入口在原生审阅面板）。
  paleo::chat::appendAgentPlanPreviewTool(specs);
  // I5：能力目录只读检查工具（list/describe/check 纯静态合同与候选预检）。
  paleo::chat::appendCapabilityInspectionTool(specs);
  // M3：有预算的工具声明按需切换（replace/add/remove，只调整下一回合声明集）。
  paleo::chat::appendToolSelectionTool(specs);
  AiToolSpec environment;environment.name="paleo.python_environment";
  environment.title=QObject::tr("Python 环境状态");
  environment.description=QObject::tr("核验宿主配置的 analysis-core 可选 Python 环境，报告缺项与版本。不安装环境，不执行用户或生成代码，不授予发布权限。");
  environment.resultSchemaJson=QStringLiteral(R"({"type":"object","required":["contract","code","ready"],"properties":{"contract":{"const":"paleo.python-environment.v1"},"code":{"type":"string"},"ready":{"type":"boolean"},"profile":{"const":"analysis-core"},"generatedCodeAvailable":{"type":"boolean"},"sandbox":{"type":"object"}}})");
  specs.append(environment);
  appendPythonAnalysisTools(specs);
  for(auto &spec:specs)spec.exposure=spec.legacyAdapter?CapabilityExposure::LegacyAdapter:CapabilityExposure::Callable;
  return specs;
}

AiToolSpec aiToolSpec(const QString &name) {
  for (const AiToolSpec &spec : builtinAiToolSpecs())
    if (spec.name == name)
      return spec;
  return AiToolSpec();
}

bool isAiCapabilityTool(const QString &name) {
  return isPythonAnalysisTool(name) || name == QLatin1String("paleo.depth_convert_batch") ||
         name == QLatin1String("paleo.seismic_attribute_group") ||
         name == QLatin1String("paleo.constraint_idw") || isUnitOnnxTool(name) ||
         paleo::petrophys_tools::isPetrophysCurveTool(name) ||
         paleo::trace_inversion_tools::isTraceInversionComputeTool(name) ||
         paleo::synthetic_tools::isSyntheticComputeTool(name) ||
         paleo::curve_expr_tools::isCurveExpressionComputeTool(name) ||
         paleo::well_cluster_tools::isWellClusterComputeTool(name) ||
         paleo::geostat_atom::isGeostatAtomTool(name);
}

QString aiToolDispatchLabel(AiToolDispatchStatus status) {
  switch (status) {
  case AiToolDispatchStatus::Routed:
    return QObject::tr("已路由");
  case AiToolDispatchStatus::NotFound:
    return QObject::tr("未登记的工具");
  case AiToolDispatchStatus::Disabled:
    return QObject::tr("本构建不可用");
  case AiToolDispatchStatus::NotImplemented:
    return QObject::tr("尚未接线");
  }
  return QString();
}

AiToolDispatch dispatchAiTool(const QString &name,
                              const QJsonObject &arguments) {
  AiToolDispatch out;
  out.spec = aiToolSpec(name);
  if (out.spec.name.isEmpty())
    return out; // NotFound（默认态）
  const QString invalid = out.spec.validateParameters(arguments);
  if (!invalid.isEmpty()) {
    // 参数不合格 = 工具名知道但调用不成：报 Disabled 并把原因写进 note。
    out.status = AiToolDispatchStatus::Disabled;
    out.note = invalid;
    return out;
  }
  // I3：地图显示原子——精确名称集合（isMapDisplayTool），先于任何前缀
  // 分派；I4 的 paleo.map_locate 不被本族吞掉（未登记 = NotFound）。
  if(paleo::agent::mapdisplay::isMapDisplayTool(name)) {
    out.target=QStringLiteral("qgis/agentmapdisplayadapter + workflow/aichattoolrunner_display");
    out.status=AiToolDispatchStatus::Routed;
    out.note=QObject::tr("受管图层的显示快照与受限修改：可见性/透明度/样式经宿主 "
                         "Read|Presentation 门，回执回读原生状态且未保存工程文件");
    return out;
  }
  // I4：语义导航原子——精确名称集合（isNavigationTool），先于任何前缀
  // 分派；I3 的 paleo.map_layer* 显示族与 J2 的四观测工具互不吞掉。
  if(paleo::agent::navigation::isNavigationTool(name)) {
    out.target=QStringLiteral("workflow/agentnavigation + qgis/agentmapnavigation + ui/agentnavigationadapter");
    out.status=AiToolDispatchStatus::Routed;
    out.note=QObject::tr("按业务身份选择井/定位地图/打开固定版本井资料与地震测线："
                         "临时视图导航，效果恒 Read，不写目录不改显示样式");
    return out;
  }
  // J2：受管地图观测原子——精确四名（isMapObservationTool），效果恒 Read，
  // 不吞并 I3 map_layer* 与 I4 map_locate。
  if(paleo::agent::mapobs::isMapObservationTool(name)) {
    out.target=QStringLiteral("workflow/agentmapobservation + qgis/agentmapobservationadapter");
    out.status=AiToolDispatchStatus::Routed;
    out.note=QObject::tr("受管地图只读观测与空间证据读取（schema/空间识别/稳定 UID 图斑/"
                         "显式波段采样）：效果恒 Read，不改显示与选区，冷路径不写索引");
    return out;
  }
  // K2：井曲线视图显示原子——精确七名（isWellDisplayTool），不吞并 I4 的
  // paleo.open_well_view、I3 的 map_layer* 与任何 paleo.well_ 前缀变体。
  if(paleo::agent::welldisplay::isWellDisplayTool(name)) {
    out.target=QStringLiteral("workflow/agentwelldisplay + ui/agentwelldisplayadapter + WellCompositePanel");
    out.status=AiToolDispatchStatus::Routed;
    out.note=QObject::tr("原生单井曲线视图的观察、窄打开与临时显示调整：查询/打开效果恒 Read，"
                         "显示修改经宿主 Read|Presentation 门；临时显示不写入持久配置");
    return out;
  }
  // L2：地震剖面导航与显示原子——精确七名（isSeismicDisplayTool），不吞并
  // paleo.open_seismic_line（I4）与任何 paleo.seismic_ 前缀变体。
  if(paleo::agent::seismicdisplay::isSeismicDisplayTool(name)) {
    out.target=QStringLiteral("workflow/agentseismicdisplay + ui/agentseismicdisplayadapter + SeismicSectionDockWidget");
    out.status=AiToolDispatchStatus::Routed;
    out.note=QObject::tr("原生地震主剖面的观察、线号导航与临时显示调整：查询效果恒 Read，"
                         "导航与显示修改经宿主 Read|Presentation 门；临时显示不写入持久偏好");
    return out;
  }
  // M5：已加载主三维场景显示与缓存检查——精确八名，不吞并任何
  // paleo.seismic_* 前缀工具。
  if(paleo::agent::seismic3ddisplay::isSeismic3DDisplayTool(name)) {
    out.target=QStringLiteral("workflow/agentseismic3ddisplay + ui/agentseismic3ddisplayadapter + Seismic3DViewPanel");
    out.status=AiToolDispatchStatus::Routed;
    out.note=QObject::tr("已加载主三维场景的观察、有限缓存点检查与临时显示调整：查询恒 Read，"
                         "修改经宿主 Read|Presentation 门；不取片、不载入体、不写持久偏好");
    return out;
  }
  // M2：连井图件显示与结构化检查原子——精确八名（isWellSectionDisplayTool），
  // 只作用于已加载主 WellSectionPanel（不登记 fence 子图，不新增选井/取数）。
  if(paleo::agent::wellsectiondisplay::isWellSectionDisplayTool(name)) {
    out.target=QStringLiteral("workflow/agentwellsectiondisplay + ui/agentwellsectiondisplayadapter + WellSectionPanel");
    out.status=AiToolDispatchStatus::Routed;
    out.note=QObject::tr("已加载主连井图件的结构化检查与临时显示调整：查询与检查效果恒 Read，"
                         "显示修改经宿主 Read|Presentation 门；临时覆盖不写入持久配置或工程库");
    return out;
  }
  if(name.startsWith(QLatin1String("paleo.operation_")) || name==QLatin1String("paleo.tile_classification_v2")) {
    out.target=QStringLiteral("workflow/CapabilityRecovery");out.status=AiToolDispatchStatus::Routed;return out;
  }
  if(name==QLatin1String("paleo.python_environment")) {
    out.target="workflow/RuntimeProvider";out.status=AiToolDispatchStatus::Routed;return out;
  }
  if(name==QLatin1String(paleo::chat::kPlanPreviewTool)) {
    // H5：纯预检提案——严格解码+validatePlan 在 runner 专属分支执行；
    // 不挂 isAiCapabilityTool（那族工具经 runChatTool 自动执行能力调用）。
    out.target=QStringLiteral("workflow/aichattoolrunner_plan:runPlanPreview");
    out.status=AiToolDispatchStatus::Routed;
    out.note=QObject::tr("只提出并检查计划，等待用户在原生面板明确计算");
    return out;
  }
  if(name==QLatin1String(paleo::chat::kCapabilityInspectTool)) {
    // I5：能力目录只读检查——list/describe/check 在 runner 专属分支执行；
    // 纯注册表投影+纯验证器，不 prepare/start、不发放执行票据。
    out.target=QStringLiteral("workflow/aichattoolrunner_capabilities:runCapabilityInspection");
    out.status=AiToolDispatchStatus::Routed;
    out.note=QObject::tr("只读能力目录与候选参数预检；执行仍由原工具与宿主门禁决定");
    return out;
  }
  if(name==QLatin1String(paleo::chat::kSelectToolsTool)) {
    // M3：下一回合工具声明集合选择（replace/add/remove，只调整声明预算，不授权执行）。
    out.target=QStringLiteral("workflow/aichattoolrunner_selection:runToolSelection");
    out.status=AiToolDispatchStatus::Routed;
    out.note=QObject::tr("声明预算切换（replace/add/remove），回合边界生效；不授予工具执行权限");
    return out;
  }
  // J1：成果 typed 读取是纯 Read 的 AiToolSpec-only 工具——不挂 isAiCapabilityTool
  //（那族走 runCapability 自动执行），在 runner 专属分支执行；精确名，不用前缀。
  if(name==QLatin1String(paleo::petrophys_tools::kCurveReadTool)) {
    out.target=QStringLiteral("workflow/aichattoolrunner_petrophys:runPetrophysCurveRead");
    out.status=AiToolDispatchStatus::Routed;
    out.note=QObject::tr("只读按行读取已认证的计算曲线成果；不触发计算、发布或显示");
    return out;
  }
  if(name==QLatin1String(paleo::trace_inversion_tools::kInputsTool)) {
    out.target=QStringLiteral("workflow/aichattoolrunner_traceinversion:runTraceInversionInputs");
    out.status=AiToolDispatchStatus::Routed;
    out.note=QObject::tr("只读发现已投影地震体来源、采样轴与真实 traceCount；不读取振幅");
    return out;
  }
  if(name==QLatin1String(paleo::trace_inversion_tools::kReadTool)) {
    out.target=QStringLiteral("workflow/aichattoolrunner_traceinversion:runTraceInversionRead");
    out.status=AiToolDispatchStatus::Routed;
    out.note=QObject::tr("只读认证分页读取单道反演时间—反射系数—相对阻抗数值与 QC；不触发计算或显示");
    return out;
  }
  if(name==QLatin1String(paleo::synthetic_tools::kInputsTool)) {
    out.target=QStringLiteral("workflow/aichattoolrunner_synthetic:runSyntheticInputs");
    out.status=AiToolDispatchStatus::Routed;
    out.note=QObject::tr("只读发现给定井的已确认唯一 TimeDepth 用途引用；不读取曲线或时深样点");
    return out;
  }
  if(name==QLatin1String(paleo::synthetic_tools::kReadTool)) {
    out.target=QStringLiteral("workflow/aichattoolrunner_synthetic:runSyntheticTraceRead");
    out.status=AiToolDispatchStatus::Routed;
    out.note=QObject::tr("只读认证分页读取合成地震记录 TWT—归一化振幅数值与 QC；不触发计算或显示");
    return out;
  }
  if(name==QLatin1String(paleo::curve_expr_tools::kReadTool)) {
    out.target=QStringLiteral("workflow/aichattoolrunner_curveexpression:runCurveExpressionRead");
    out.status=AiToolDispatchStatus::Routed;
    out.note=QObject::tr("只读认证分页读取曲线表达式计算成果与 QC；不触发计算或显示");
    return out;
  }
  if(name==QLatin1String(paleo::well_cluster_tools::kComputeTool)) {
    out.target=QStringLiteral("workflow/aichattoolrunner_wellcluster:runWellCluster");
    out.status=AiToolDispatchStatus::Routed;
    out.note=QObject::tr("受管多曲线原生聚类模型拟合与应用三阶段（prepare / compute-only / publish）；不自动显示或解释岩相");
    return out;
  }
  if(name==QLatin1String(paleo::well_cluster_tools::kReadTool)) {
    out.target=QStringLiteral("workflow/aichattoolrunner_wellcluster:runWellClusterRead");
    out.status=AiToolDispatchStatus::Routed;
    out.note=QObject::tr("只读认证分页读取聚类模型、逐行簇码/置信度与 QC；不触发重算或显示");
    return out;
  }
  if (name == QStringLiteral("paleo.tile_classification")) {
    out.target = QStringLiteral("ai/tileinference.h:runTileInference + "
                                "ai/onnxpredictionservice.h:PaleoOnnxService");
#if PALEO_HAVE_ORT
    // 方向61：执行回路已接线（workflow/aichattoolrunner 经 startClassification
    // 异步执行 + 协作取消）；本函数只答「能否路由」，不执行。
    out.status = AiToolDispatchStatus::Routed;
    out.note = QObject::tr(
      "入口已接线：由聊天工具执行器异步驱动（须绑定工程上下文与模型）");
#else
    out.status = AiToolDispatchStatus::Disabled;
    out.note = QObject::tr("本构建未编译 ONNX Runtime，入口不可达");
#endif
    return out;
  }
  if (name == QStringLiteral("paleo.horizon_tracking_suggestion")) {
    out.target =
      QStringLiteral("ai/horizonsuggest.h:suggestHorizonTracking");
#if PALEO_HAVE_ORT
    out.status = AiToolDispatchStatus::Routed;
    out.note = QObject::tr(
      "入口已接线：由聊天工具执行器异步驱动（须绑定道窗取数上下文）");
#else
    out.status = AiToolDispatchStatus::Disabled;
    out.note = QObject::tr("本构建未编译 ONNX Runtime，入口不可达");
#endif
    return out;
  }
  if (name == QStringLiteral("paleo.well_facies_prediction")) {
    out.target =
      QStringLiteral("workflow/wellfaciesagentrun:typed-v2 external adapter");
    out.status = AiToolDispatchStatus::Routed;
    out.note = QObject::tr(
      "精确模型和 SDK 输入经宿主授权后调用；原任务和结果可恢复，未知提交不重发");
    return out;
  }
  if (name == QStringLiteral("paleo.read_result")) {
    out.target = QStringLiteral("workflow/chatresultstore:read");
    out.status = AiToolDispatchStatus::Routed;
    return out;
  }
  if (name == QStringLiteral("paleo.query_project")) {
    out.target = QStringLiteral(
      "catalog/datacatalog.h:DataCatalog 只读查询 + "
      "workflow/aichattoolrunner:runQuery");
    // 只读工具：无 ORT/远端前置——运行期缺的是工程上下文（catalog 未绑
    // 时执行面如实报错，与 facies 的诚实口径一致）。
    out.status = AiToolDispatchStatus::Routed;
    out.note = QObject::tr("入口已接线：只读查询，须打开工程（未打开时如实报错）");
    return out;
  }
  if (isAiCapabilityTool(name)) {
    out.target = QStringLiteral("workflow/capabilitygateway.h:runChatTool");
    out.status = AiToolDispatchStatus::Routed;
    out.note = QObject::tr("入口已接线：显式引用，不读取当前选择");
    return out;
  }
  if (name == QStringLiteral("paleo.asset_lineage")) {
    out.target = QStringLiteral(
      "services/derivationgraph.h:paleo::derivation::Service::build/"
      "selectionClosure + workflow/aichattoolrunner:runLineage");
    out.status = AiToolDispatchStatus::Routed;
    out.note = QObject::tr("入口已接线：只读血缘查询，须打开工程（未打开时如实报错）");
    return out;
  }
  return out;
}
