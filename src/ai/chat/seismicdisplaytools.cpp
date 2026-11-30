// 层：功能
#include "seismicdisplaytools.h"
#include "domaintools.h"
#include "services/agentseismicdisplayaccess.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QStringList>
#include <cmath>
#include <limits>

// ai/chat/seismicdisplaytools.cpp — L2：七个地震剖面导航与显示原子的工具描述表、
// 嵌套参数严格校验与入参 schema。
//
// 描述与参数就是真实执行面的轮廓（workflow/agentseismicdisplay 的编排 +
// ui/agentseismicdisplayadapter 的句柄/回读 + SeismicSectionDockWidget 的 typed
// 应用层）；没有一项是本表新发明的执行能力。list/get 恒 Read；select_slice/
// set_*/clear 恒 Read|Presentation。色标按当前八个原生预设映射稳定字符串，
// 三种显示模式保留真实含义；不公开 C++ 枚举整数、内部对象名或任意属性字典。
// 外部范围与原生真实范围一致（gain/contrast/threshold/AGC/曲线节点/纵向拉伸），
// 越界在外部拒绝——不依赖原生 setter 的静默 clamp。

namespace paleo::agent::seismicdisplay {
namespace {

const QStringList kAxisValues{QStringLiteral("inline"), QStringLiteral("crossline")};
const QStringList kColorMapValues{
    QStringLiteral("red_white_blue"),  QStringLiteral("grayscale"),
    QStringLiteral("rainbow"),        QStringLiteral("blue_white_red"),
    QStringLiteral("black_white_blue"), QStringLiteral("red_white_black"),
    QStringLiteral("green_white_magenta"), QStringLiteral("cyan_white_orange")};
const QStringList kDisplayModeValues{QStringLiteral("density"), QStringLiteral("wiggle_va"),
                                      QStringLiteral("mixed")};
const QStringList kViewportModes{QStringLiteral("fit"), QStringLiteral("window")};

// 带数值域的参数规格（与 domaintools.cpp 的 boundedParameter 同构；该助手在
// 其匿名命名空间内不可达，此处按同一具名构造口径重建）。
AiToolParamSpec boundedParameter(const QString &name, const QString &type,
                                 const QString &description, bool required,
                                 double minimum, double maximum) {
  AiToolParamSpec spec{name, type, description, required, {}};
  spec.minimum = minimum;
  spec.maximum = maximum;
  return spec;
}

bool isLowerHex(const QString &text, int digits) {
  if (text.size() != digits)
    return false;
  for (const QChar c : text) {
    const bool hex = (c >= QLatin1Char('0') && c <= QLatin1Char('9')) ||
                     (c >= QLatin1Char('a') && c <= QLatin1Char('f'));
    if (!hex)
      return false;
  }
  return true;
}

// 宿主签发的临时句柄形状：两字母前缀 + '-' + 24 位小写 hex（随机，不可猜）。
bool isHandle(const QJsonValue &value, char prefix0, char prefix1) {
  if (!value.isString())
    return false;
  const QString text = value.toString();
  return text.size() == 3 + kHandleHexLength && text.at(0) == QLatin1Char(prefix0) &&
         text.at(1) == QLatin1Char(prefix1) && text.at(2) == QLatin1Char('-') &&
         isLowerHex(text.mid(3), kHandleHexLength);
}

bool isStateToken(const QJsonValue &value) {
  return value.isString() && isLowerHex(value.toString(), kStateTokenHexLength);
}

bool strictInteger(const QJsonValue &value) {
  if (!value.isDouble())
    return false;
  const double d = value.toDouble();
  return std::isfinite(d) && d == std::floor(d) &&
         d >= double(std::numeric_limits<int>::min()) && d <= double(std::numeric_limits<int>::max());
}

bool finiteNumber(const QJsonValue &value) {
  return value.isDouble() && std::isfinite(value.toDouble());
}

QJsonObject typeSchema(const char *type) {
  return QJsonObject{{QStringLiteral("type"), QString::fromLatin1(type)}};
}

QJsonArray stringArray(const QStringList &values) {
  QJsonArray out;
  for (const QString &value : values)
    out.append(value);
  return out;
}

QJsonObject enumSchema(const QStringList &values) {
  return QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                     {QStringLiteral("enum"), stringArray(values)}};
}

QJsonObject arrayOf(const QJsonObject &items) {
  return QJsonObject{{QStringLiteral("type"), QStringLiteral("array")},
                     {QStringLiteral("items"), items}};
}

QJsonObject objectSchema(const QJsonObject &properties, const QJsonArray &required) {
  QJsonObject schema{{QStringLiteral("type"), QStringLiteral("object")},
                     {QStringLiteral("properties"), QJsonObject(properties)},
                     {QStringLiteral("additionalProperties"), false}};
  if (!required.isEmpty())
    schema.insert(QStringLiteral("required"), required);
  return schema;
}

// 回执 schema：ok/contract 必带，code 可带，其余按工具追加。
QString resultSchema(const QJsonObject &extra, const QJsonArray &required = {}) {
  QJsonObject properties{{QStringLiteral("ok"), typeSchema("boolean")},
                         {QStringLiteral("contract"),
                          QJsonObject{{QStringLiteral("const"), QLatin1String(kContract)}}},
                         {QStringLiteral("code"), typeSchema("string")},
                         // 失败/未就绪回执可带的事实字段（与成功回执共用一份 schema）。
                         {QStringLiteral("status"), typeSchema("string")},
                         {QStringLiteral("detail"), typeSchema("string")},
                         {QStringLiteral("reason"), typeSchema("string")},
                         {QStringLiteral("field"), typeSchema("string")}};
  for (auto it = extra.constBegin(); it != extra.constEnd(); ++it)
    properties.insert(it.key(), it.value());
  QJsonArray requiredKeys{QStringLiteral("ok"), QStringLiteral("contract")};
  for (const QJsonValue &value : required)
    requiredKeys.append(value);
  return QString::fromUtf8(QJsonDocument(objectSchema(properties, requiredKeys))
                               .toJson(QJsonDocument::Compact));
}

QString viewRefDescription() {
  return QObject::tr("主剖面视图临时句柄（取自 paleo.seismic_view_list；关闭重开即失效）");
}

QString contentRefDescription() {
  return QObject::tr("当前显示内容句柄（取自同一视图最近一次 seismic_view_get / select_slice / "
                     "修改回执的 content_ref；换线、换体、清空即失效）");
}

QString stateTokenDescription() {
  return QObject::tr("显示修订条件：原样回传同一视图最近一次 seismic_view_get 或修改回执的 "
                     "state_token；与当前显示修订不符即零变更拒绝");
}

} // namespace

bool isSeismicDisplayTool(const QString &name) {
  return name == QLatin1String(kViewListTool) || name == QLatin1String(kViewGetTool) ||
         name == QLatin1String(kSelectSliceTool) || name == QLatin1String(kSetRenderTool) ||
         name == QLatin1String(kSetGainTool) || name == QLatin1String(kSetViewportTool) ||
         name == QLatin1String(kClearOverridesTool);
}

bool isSeismicDisplayMutationTool(const QString &name) {
  return name == QLatin1String(kSelectSliceTool) || name == QLatin1String(kSetRenderTool) ||
         name == QLatin1String(kSetGainTool) || name == QLatin1String(kSetViewportTool) ||
         name == QLatin1String(kClearOverridesTool);
}

QString validateSeismicDisplayArguments(const QString &name, const QJsonObject &args,
                                         QString *field) {
  if (field)
    field->clear();
  const auto fail = [field](const QString &code, const QString &where) {
    if (field)
      *field = where;
    return code;
  };
  // 拒绝未知顶层键（含自授权限键 approved/actor/scope 等）：机器码 + 首个违规字段。
  const auto onlyKeys = [&fail](const QJsonObject &object, const QStringList &allowed) {
    for (auto it = object.constBegin(); it != object.constEnd(); ++it)
      if (!allowed.contains(it.key()))
        return fail(QStringLiteral("unsupported_argument"), it.key());
    return QString();
  };
  const QJsonValue viewRef = args.value(QStringLiteral("view_ref"));
  const QJsonValue contentRef = args.value(QStringLiteral("content_ref"));
  const QJsonValue stateToken = args.value(QStringLiteral("state_token"));

  if (name == QLatin1String(kViewListTool)) {
    const QString unknown = onlyKeys(args, {QStringLiteral("page_size"), QStringLiteral("cursor")});
    if (!unknown.isEmpty())
      return unknown;
    if (args.contains(QStringLiteral("page_size"))) {
      const QJsonValue size = args.value(QStringLiteral("page_size"));
      if (!strictInteger(size))
        return fail(QStringLiteral("invalid_integer_representation"), QStringLiteral("page_size"));
      if (size.toInt() < 1 || size.toInt() > kMaxPageSize)
        return fail(QStringLiteral("argument_out_of_range"), QStringLiteral("page_size"));
    }
    if (args.contains(QStringLiteral("cursor"))) {
      const QJsonValue cursor = args.value(QStringLiteral("cursor"));
      if (!cursor.isString() || cursor.toString().size() > kMaxCursorLength)
        return fail(QStringLiteral("invalid_cursor"), QStringLiteral("cursor"));
    }
    return {};
  }
  if (name == QLatin1String(kViewGetTool)) {
    const QString unknown = onlyKeys(args, {QStringLiteral("view_ref"), QStringLiteral("axis"),
                         QStringLiteral("axis_cursor"), QStringLiteral("axis_page_size")});
    if (!unknown.isEmpty())
      return unknown;
    if (!isHandle(viewRef, 's', 'v'))
      return fail(QStringLiteral("invalid_view_ref"), QStringLiteral("view_ref"));
    // 有界的真实 IL/XL 候选分页：axis 必须显式给出；游标/页大小不得脱离 axis。
    if (!args.contains(QStringLiteral("axis"))) {
      for (const char *key : {"axis_cursor", "axis_page_size"})
        if (args.contains(QLatin1String(key)))
          return fail(QStringLiteral("unexpected_field"), QLatin1String(key));
      return {};
    }
    const QJsonValue axis = args.value(QStringLiteral("axis"));
    if (!axis.isString() || !kAxisValues.contains(axis.toString()))
      return fail(QStringLiteral("invalid_parameter_enum"), QStringLiteral("axis"));
    if (args.contains(QStringLiteral("axis_cursor"))) {
      const QJsonValue cursor = args.value(QStringLiteral("axis_cursor"));
      if (!cursor.isString() || cursor.toString().size() > kMaxCursorLength)
        return fail(QStringLiteral("invalid_cursor"), QStringLiteral("axis_cursor"));
    }
    if (args.contains(QStringLiteral("axis_page_size"))) {
      const QJsonValue size = args.value(QStringLiteral("axis_page_size"));
      if (!strictInteger(size))
        return fail(QStringLiteral("invalid_integer_representation"), QStringLiteral("axis_page_size"));
      if (size.toInt() < 1 || size.toInt() > kMaxAxisPageSize)
        return fail(QStringLiteral("argument_out_of_range"), QStringLiteral("axis_page_size"));
    }
    return {};
  }
  if (name == QLatin1String(kSelectSliceTool)) {
    const QString unknown = onlyKeys(args, QStringList{QStringLiteral("view_ref"), QStringLiteral("state_token"),
                                   QStringLiteral("axis"), QStringLiteral("line_number")});
    if (!unknown.isEmpty())
      return unknown;
    if (!isHandle(viewRef, 's', 'v'))
      return fail(QStringLiteral("invalid_view_ref"), QStringLiteral("view_ref"));
    if (!isStateToken(stateToken))
      return fail(QStringLiteral("invalid_state_token"), QStringLiteral("state_token"));
    const QJsonValue axis = args.value(QStringLiteral("axis"));
    if (!axis.isString() || !kAxisValues.contains(axis.toString()))
      return fail(QStringLiteral("invalid_parameter_enum"), QStringLiteral("axis"));
    const QJsonValue line = args.value(QStringLiteral("line_number"));
    if (!strictInteger(line))
      return fail(QStringLiteral("invalid_integer_representation"), QStringLiteral("line_number"));
    if (std::abs(line.toDouble()) > kMaxLineNumber)
      return fail(QStringLiteral("argument_out_of_range"), QStringLiteral("line_number"));
    return {};
  }
  if (!isHandle(viewRef, 's', 'v'))
    return fail(QStringLiteral("invalid_view_ref"), QStringLiteral("view_ref"));
  if (!isHandle(contentRef, 's', 'c'))
    return fail(QStringLiteral("invalid_content_ref"), QStringLiteral("content_ref"));
  if (!isStateToken(stateToken))
    return fail(QStringLiteral("invalid_state_token"), QStringLiteral("state_token"));

  if (name == QLatin1String(kSetRenderTool)) {
    const QStringList fields{QStringLiteral("color_map"), QStringLiteral("color_map_inverted"),
                             QStringLiteral("display_mode"), QStringLiteral("contrast"),
                             QStringLiteral("threshold")};
    const QString unknown = onlyKeys(args, QStringList{QStringLiteral("view_ref"), QStringLiteral("content_ref"),
                                QStringLiteral("state_token")} + fields);
    if (!unknown.isEmpty())
      return unknown;
    int given = 0;
    if (args.contains(QStringLiteral("color_map"))) {
      const QJsonValue value = args.value(QStringLiteral("color_map"));
      if (!value.isString() || !kColorMapValues.contains(value.toString()))
        return fail(QStringLiteral("invalid_parameter_enum"), QStringLiteral("color_map"));
      ++given;
    }
    if (args.contains(QStringLiteral("color_map_inverted"))) {
      if (!args.value(QStringLiteral("color_map_inverted")).isBool())
        return fail(QStringLiteral("invalid_boolean_representation"),
                    QStringLiteral("color_map_inverted"));
      ++given;
    }
    if (args.contains(QStringLiteral("display_mode"))) {
      const QJsonValue value = args.value(QStringLiteral("display_mode"));
      if (!value.isString() || !kDisplayModeValues.contains(value.toString()))
        return fail(QStringLiteral("invalid_parameter_enum"), QStringLiteral("display_mode"));
      ++given;
    }
    if (args.contains(QStringLiteral("contrast"))) {
      const QJsonValue value = args.value(QStringLiteral("contrast"));
      if (!finiteNumber(value))
        return fail(QStringLiteral("invalid_number_representation"), QStringLiteral("contrast"));
      if (value.toDouble() < kMinContrast || value.toDouble() > kMaxContrast)
        return fail(QStringLiteral("argument_out_of_range"), QStringLiteral("contrast"));
      ++given;
    }
    if (args.contains(QStringLiteral("threshold"))) {
      const QJsonValue value = args.value(QStringLiteral("threshold"));
      if (!finiteNumber(value))
        return fail(QStringLiteral("invalid_number_representation"), QStringLiteral("threshold"));
      if (value.toDouble() < kMinThreshold || value.toDouble() > kMaxThreshold)
        return fail(QStringLiteral("argument_out_of_range"), QStringLiteral("threshold"));
      ++given;
    }
    if (given == 0)
      return fail(QStringLiteral("no_display_field"), QStringLiteral("render"));
    return {};
  }
  if (name == QLatin1String(kSetGainTool)) {
    const QStringList fields{QStringLiteral("gain"), QStringLiteral("polarity"),
                             QStringLiteral("agc_enabled"), QStringLiteral("agc_window_ms"),
                             QStringLiteral("gain_curve")};
    const QString unknown = onlyKeys(args, QStringList{QStringLiteral("view_ref"), QStringLiteral("content_ref"),
                                QStringLiteral("state_token")} + fields);
    if (!unknown.isEmpty())
      return unknown;
    int given = 0;
    if (args.contains(QStringLiteral("gain"))) {
      const QJsonValue value = args.value(QStringLiteral("gain"));
      if (!finiteNumber(value))
        return fail(QStringLiteral("invalid_number_representation"), QStringLiteral("gain"));
      if (value.toDouble() < kMinGain || value.toDouble() > kMaxGain)
        return fail(QStringLiteral("argument_out_of_range"), QStringLiteral("gain"));
      ++given;
    }
    if (args.contains(QStringLiteral("polarity"))) {
      if (!args.value(QStringLiteral("polarity")).isBool())
        return fail(QStringLiteral("invalid_boolean_representation"), QStringLiteral("polarity"));
      ++given;
    }
    if (args.contains(QStringLiteral("agc_enabled"))) {
      if (!args.value(QStringLiteral("agc_enabled")).isBool())
        return fail(QStringLiteral("invalid_boolean_representation"), QStringLiteral("agc_enabled"));
      ++given;
    }
    if (args.contains(QStringLiteral("agc_window_ms"))) {
      const QJsonValue value = args.value(QStringLiteral("agc_window_ms"));
      if (!strictInteger(value))
        return fail(QStringLiteral("invalid_integer_representation"), QStringLiteral("agc_window_ms"));
      if (value.toInt() < kMinAgcWindowMs || value.toInt() > kMaxAgcWindowMs)
        return fail(QStringLiteral("argument_out_of_range"), QStringLiteral("agc_window_ms"));
      ++given;
    }
    if (args.contains(QStringLiteral("gain_curve"))) {
      const QJsonValue value = args.value(QStringLiteral("gain_curve"));
      if (!value.isArray())
        return fail(QStringLiteral("invalid_gain_curve"), QStringLiteral("gain_curve"));
      const QJsonArray nodes = value.toArray();
      // 空数组 = 明确清空手动曲线；非空至多 32 个节点，TWT 严格递增（不排序、不吞节点）。
      if (nodes.size() > kMaxGainCurveNodes)
        return fail(QStringLiteral("argument_out_of_range"), QStringLiteral("gain_curve"));
      double previousTwt = -std::numeric_limits<double>::infinity();
      for (int index = 0; index < nodes.size(); ++index) {
        const QString path = QStringLiteral("gain_curve.%1").arg(index);
        if (!nodes.at(index).isObject())
          return fail(QStringLiteral("invalid_gain_curve"), path);
        const QJsonObject node = nodes.at(index).toObject();
        // onlyKeys 返回的是机器码并已写 field（顶层键名）；节点键要带路径前缀，单独判。
        for (auto it = node.constBegin(); it != node.constEnd(); ++it)
          if (it.key() != QLatin1String("twt_ms") && it.key() != QLatin1String("gain"))
            return fail(QStringLiteral("unsupported_argument"), path + QLatin1Char('.') + it.key());
        const QJsonValue twt = node.value(QStringLiteral("twt_ms"));
        const QJsonValue gain = node.value(QStringLiteral("gain"));
        if (!finiteNumber(twt))
          return fail(QStringLiteral("invalid_number_representation"), path + QStringLiteral(".twt_ms"));
        if (!finiteNumber(gain))
          return fail(QStringLiteral("invalid_number_representation"), path + QStringLiteral(".gain"));
        if (std::abs(twt.toDouble()) > kMaxCurveTwtMs)
          return fail(QStringLiteral("argument_out_of_range"), path + QStringLiteral(".twt_ms"));
        if (gain.toDouble() < kMinCurveGain || gain.toDouble() > kMaxCurveGain)
          return fail(QStringLiteral("argument_out_of_range"), path + QStringLiteral(".gain"));
        if (index > 0 && twt.toDouble() <= previousTwt)
          return fail(index > 0 && twt.toDouble() == previousTwt
                          ? QStringLiteral("duplicate_gain_node")
                          : QStringLiteral("invalid_gain_curve"),
                      path + QStringLiteral(".twt_ms"));
        previousTwt = twt.toDouble();
      }
      ++given;
    }
    if (given == 0)
      return fail(QStringLiteral("no_display_field"), QStringLiteral("gain"));
    return {};
  }
  if (name == QLatin1String(kSetViewportTool)) {
    const QStringList fields{QStringLiteral("mode"), QStringLiteral("trace_start"),
                             QStringLiteral("trace_end"), QStringLiteral("twt_top_ms"),
                             QStringLiteral("twt_bottom_ms"), QStringLiteral("vertical_exaggeration")};
    const QString unknown = onlyKeys(args, QStringList{QStringLiteral("view_ref"), QStringLiteral("content_ref"),
                                QStringLiteral("state_token")} + fields);
    if (!unknown.isEmpty())
      return unknown;
    const QJsonValue mode = args.value(QStringLiteral("mode"));
    if (!mode.isString() || !kViewportModes.contains(mode.toString()))
      return fail(QStringLiteral("invalid_viewport_mode"), QStringLiteral("mode"));
    if (mode.toString() == QLatin1String("fit")) {
      for (const char *key : {"trace_start", "trace_end", "twt_top_ms", "twt_bottom_ms"})
        if (args.contains(QLatin1String(key)))
          return fail(QStringLiteral("unexpected_field"), QLatin1String(key));
    } else {
      for (const char *key : {"trace_start", "trace_end", "twt_top_ms", "twt_bottom_ms"})
        if (!args.contains(QLatin1String(key)))
          return fail(QStringLiteral("missing_required_field"), QLatin1String(key));
      if (args.contains(QStringLiteral("vertical_exaggeration")))
        return fail(QStringLiteral("unexpected_field"), QStringLiteral("vertical_exaggeration"));
      for (const char *key : {"trace_start", "trace_end"}) {
        const QJsonValue value = args.value(QLatin1String(key));
        if (!strictInteger(value))
          return fail(QStringLiteral("invalid_integer_representation"), QLatin1String(key));
      }
      if (args.value(QStringLiteral("trace_start")).toInt() < 0 ||
          args.value(QStringLiteral("trace_end")).toInt() <= args.value(QStringLiteral("trace_start")).toInt())
        return fail(QStringLiteral("invalid_trace_window"), QStringLiteral("trace_end"));
      for (const char *key : {"twt_top_ms", "twt_bottom_ms"}) {
        const QJsonValue value = args.value(QLatin1String(key));
        if (!finiteNumber(value))
          return fail(QStringLiteral("invalid_number_representation"), QLatin1String(key));
      }
      if (args.value(QStringLiteral("twt_top_ms")).toDouble() >=
          args.value(QStringLiteral("twt_bottom_ms")).toDouble())
        return fail(QStringLiteral("invalid_twt_window"), QStringLiteral("twt_bottom_ms"));
    }
    if (args.contains(QStringLiteral("vertical_exaggeration"))) {
      const QJsonValue value = args.value(QStringLiteral("vertical_exaggeration"));
      if (!finiteNumber(value))
        return fail(QStringLiteral("invalid_number_representation"),
                    QStringLiteral("vertical_exaggeration"));
      if (value.toDouble() < kMinVerticalExaggeration ||
          value.toDouble() > kMaxVerticalExaggeration)
        return fail(QStringLiteral("argument_out_of_range"), QStringLiteral("vertical_exaggeration"));
    }
    return {};
  }
  // clear_overrides：只需视图句柄 + 内容句柄 + 显示修订条件。
  return onlyKeys(args, {QStringLiteral("view_ref"), QStringLiteral("content_ref"),
                         QStringLiteral("state_token")});
}

QJsonObject seismicDisplayToolSchema(const AiToolSpec &spec) {
  QJsonObject properties;
  QJsonArray required;
  for (const AiToolParamSpec &parameter : spec.parameters) {
    properties.insert(parameter.name, parameter.toJsonSchema());
    if (parameter.required)
      required.append(parameter.name);
  }
  if (spec.name == QLatin1String(kSetGainTool)) {
    const QJsonObject node = objectSchema(
        {{QStringLiteral("twt_ms"),
          QJsonObject{{QStringLiteral("type"), QStringLiteral("number")},
                       {QStringLiteral("minimum"), -kMaxCurveTwtMs},
                       {QStringLiteral("maximum"), kMaxCurveTwtMs}}},
         {QStringLiteral("gain"),
          QJsonObject{{QStringLiteral("type"), QStringLiteral("number")},
                      {QStringLiteral("minimum"), kMinCurveGain},
                      {QStringLiteral("maximum"), kMaxCurveGain}}}},
        {QStringLiteral("twt_ms"), QStringLiteral("gain")});
    properties.insert(QStringLiteral("gain_curve"),
                      QJsonObject{{QStringLiteral("type"), QStringLiteral("array")},
                                  {QStringLiteral("maxItems"), kMaxGainCurveNodes},
                                  {QStringLiteral("items"), node}});
  }
  return objectSchema(properties, required);
}

} // namespace paleo::agent::seismicdisplay

void appendAgentSeismicDisplayTools(QVector<AiToolSpec> &specs) {
  using namespace paleo::agent::seismicdisplay;

  AiToolSpec list;
  list.name = QLatin1String(kViewListTool);
  list.title = QObject::tr("地震主剖面视图列表");
  list.description = QObject::tr(
      "只读列出当前宿主已装配的原生地震主剖面实例（SeismicSectionDockWidget）及其"
      "状态：可见/隐藏、empty/loading/ready/failed 与临时 view_ref。不创建、不打开"
      "、不聚焦窗口，不加载体——用户已通过生产界面加载体/剖面是前置条件。");
  list.requiresLocalOrt = false;
  list.effects = paleo::host::Read;
  list.parameters = {
      boundedParameter(QStringLiteral("page_size"), QStringLiteral("integer"),
                       QObject::tr("每页视图数（1–%1）").arg(kMaxPageSize), false, 1, kMaxPageSize),
      {QStringLiteral("cursor"), QStringLiteral("string"),
       QObject::tr("上一页的 next_cursor；视图集合变化后报 stale_cursor"), false},
  };
  {
    const QJsonObject viewItem = objectSchema(
        {{QStringLiteral("view_ref"), typeSchema("string")},
         {QStringLiteral("visible"), typeSchema("boolean")},
         {QStringLiteral("state"),
          enumSchema({QStringLiteral("empty"), QStringLiteral("loading"), QStringLiteral("ready"),
                      QStringLiteral("failed")})},
         {QStringLiteral("content_ref"),
          QJsonObject{{QStringLiteral("type"), QJsonArray{QStringLiteral("string"), QStringLiteral("null")}}}},
         {QStringLiteral("generation"), typeSchema("integer")},
         {QStringLiteral("agent_overrides"), typeSchema("integer")}},
        {QStringLiteral("view_ref"), QStringLiteral("visible"), QStringLiteral("state"), QStringLiteral("generation")});
    list.resultSchemaJson = resultSchema(
        {{QStringLiteral("views"), arrayOf(viewItem)},
         {QStringLiteral("has_more"), typeSchema("boolean")},
         {QStringLiteral("next_cursor"),
          QJsonObject{{QStringLiteral("type"), QJsonArray{QStringLiteral("string"), QStringLiteral("null")}}}},
         {QStringLiteral("total_count"), typeSchema("integer")}});
  }

  AiToolSpec get;
  get.name = QLatin1String(kViewGetTool);
  get.title = QObject::tr("地震主剖面状态");
  get.description = QObject::tr(
      "按 view_ref 回读主剖面的真实状态：实际显示内容的 content_ref、来源可信度"
      "（宿主绑定/Catalog 匹配/内容校验）、当前 displayed buffer（方向、线号、行列数、"
      "采样间隔、TWT 范围）与独立 pending 请求分栏、当前渲染/增益/视窗显示值、"
      "可执行项与阻塞原因、仍归助手所有的临时覆盖，以及 state_token。可选 axis"
      "（inline/crossline）按页返回当前已加载体的真实线号候选（每页至多 64 项）。"
      "不返回振幅数组，不改变任何显示。select_slice/set_*/clear_overrides 必须原样"
      "回传最新的 state_token；任何显示变化后旧 token 失效，需重新读取。");
  get.requiresLocalOrt = false;
  get.effects = paleo::host::Read;
  get.parameters = {
      {QStringLiteral("view_ref"), QStringLiteral("string"), viewRefDescription(), true},
      {QStringLiteral("axis"), QStringLiteral("string"),
       QObject::tr("按页取真实线号候选的轴（inline=纵测线号，crossline=横测线号）"), false,
       kAxisValues},
      {QStringLiteral("axis_cursor"), QStringLiteral("string"),
       QObject::tr("上一页轴候选的 next_cursor"), false},
      boundedParameter(QStringLiteral("axis_page_size"), QStringLiteral("integer"),
                       QObject::tr("每页线号数（1–%1，缺省 %2）").arg(kMaxAxisPageSize).arg(kDefaultAxisPageSize),
                       false, 1, kMaxAxisPageSize),
  };
  get.resultSchemaJson = resultSchema(
      {{QStringLiteral("state_token"), typeSchema("string")},
       {QStringLiteral("view"), typeSchema("object")}},
      {QStringLiteral("state_token"), QStringLiteral("view")});

  AiToolSpec select;
  select.name = QLatin1String(kSelectSliceTool);
  select.title = QObject::tr("选择地震测线");
  select.description = QObject::tr(
      "在主剖面当前已成功加载且宿主绑定有效的地震体内，选择一条真实存在的纵测线"
      "（inline）或横测线（crossline）显示。只从当前体取片，不加载任何资产/路径。"
      "真实线号用 seismic_view_get 的 axis 候选页取得（步长可 >1，非法线号零副作用"
      "拒绝、不静默吸附）。任意线/井叠加/复合叠加/在途书签回放/未保存解释/活动解释"
      "或计算任务时在修改前拒绝并给具体原因。成功仅在真实数据接管且身份一致后返回"
      "新的 content_ref；后台未完成如实返回 pending。");
  select.requiresLocalOrt = false;
  select.effects = paleo::host::Read | paleo::host::Presentation;
  select.parameters = {
      {QStringLiteral("view_ref"), QStringLiteral("string"), viewRefDescription(), true},
      {QStringLiteral("state_token"), QStringLiteral("string"), stateTokenDescription(), true},
      {QStringLiteral("axis"), QStringLiteral("string"),
       QObject::tr("inline=纵测线，crossline=横测线"), true, kAxisValues},
      boundedParameter(QStringLiteral("line_number"), QStringLiteral("integer"),
                       QObject::tr("真实存在的线号（当前体该轴候选表的成员）"), true,
                       -kMaxLineNumber, kMaxLineNumber),
  };
  select.resultSchemaJson = resultSchema(
      {{QStringLiteral("status"),
        enumSchema({QStringLiteral("ready"), QStringLiteral("unchanged"), QStringLiteral("pending"),
                    QStringLiteral("failed"), QStringLiteral("cancelled")})},
       {QStringLiteral("view_ref"), typeSchema("string")},
       {QStringLiteral("content_ref"), typeSchema("string")},
       {QStringLiteral("state_token"), typeSchema("string")},
       {QStringLiteral("displayed"), typeSchema("object")},
       {QStringLiteral("pending"), typeSchema("object")}},
      {QStringLiteral("status")});

  AiToolSpec render;
  render.name = QLatin1String(kSetRenderTool);
  render.title = QObject::tr("调整地震剖面渲染");
  render.description = QObject::tr(
      "临时调整主剖面的渲染：八档原生色标预设之一、色标反转、密度/波形变面积/混合"
      "三种显示模式、对比度（0.2–5）、密度阈值（0–0.95）。所有字段先整体校验再一次"
      "应用并读回真实 getter，回执给出原值/实际值/changed 字段与新 state_token。"
      "不暴露任意 QWidget/QAction。临时显示不写入持久偏好；用户随后在原生界面改动"
      "某字段时该字段归用户。");
  render.requiresLocalOrt = false;
  render.effects = paleo::host::Read | paleo::host::Presentation;
  render.parameters = {
      {QStringLiteral("view_ref"), QStringLiteral("string"), viewRefDescription(), true},
      {QStringLiteral("content_ref"), QStringLiteral("string"), contentRefDescription(), true},
      {QStringLiteral("state_token"), QStringLiteral("string"), stateTokenDescription(), true},
      {QStringLiteral("color_map"), QStringLiteral("string"),
       QObject::tr("八档原生色标预设"), false, kColorMapValues},
      {QStringLiteral("color_map_inverted"), QStringLiteral("boolean"),
       QObject::tr("是否反转色标"), false},
      {QStringLiteral("display_mode"), QStringLiteral("string"),
       QObject::tr("显示模式：density=变面积密度，wiggle_va=波形变面积，mixed=密度淡显+波形"),
       false, kDisplayModeValues},
      boundedParameter(QStringLiteral("contrast"), QStringLiteral("number"),
                       QObject::tr("对比度（%1–%2）").arg(kMinContrast).arg(kMaxContrast),
                       false, kMinContrast, kMaxContrast),
      boundedParameter(QStringLiteral("threshold"), QStringLiteral("number"),
                       QObject::tr("密度阈值（%1–%2；0=不裁）").arg(kMinThreshold).arg(kMaxThreshold),
                       false, kMinThreshold, kMaxThreshold),
  };
  render.resultSchemaJson = resultSchema(
      {{QStringLiteral("status"), typeSchema("string")},
       {QStringLiteral("changed"), arrayOf(typeSchema("string"))},
       {QStringLiteral("previous"), typeSchema("object")},
       {QStringLiteral("readback"), typeSchema("object")},
       {QStringLiteral("presentation"), enumSchema({QStringLiteral("pending"), QStringLiteral("hidden")})},
       {QStringLiteral("warnings"), arrayOf(typeSchema("string"))},
       {QStringLiteral("state_token"), typeSchema("string")}},
      {QStringLiteral("status"), QStringLiteral("state_token")});

  AiToolSpec gain;
  gain.name = QLatin1String(kSetGainTool);
  gain.title = QObject::tr("调整地震剖面显示增益");
  gain.description = QObject::tr(
      "临时调整主剖面的显示增益：增益倍数（0.05–20）、极性反转、AGC 开关与时窗"
      "（20–5000 ms，道内滑动窗 RMS 归一并截幅，消费真实垂直 TWT 采样）、手动增益"
      "曲线（至多 32 个 TWT 严格递增的节点，节点增益 0.01–100；空数组=清空曲线）。"
      "显示值的计算顺序保持原生口径：极性 → 逐 TWT 增益曲线 → 垂直 AGC；原始"
      "样点不变。这些是显示变换，不是地震成果/反演/合成。一次补丁只触发一次显示"
      "缓冲重建。");
  gain.requiresLocalOrt = false;
  gain.effects = paleo::host::Read | paleo::host::Presentation;
  gain.parameters = {
      {QStringLiteral("view_ref"), QStringLiteral("string"), viewRefDescription(), true},
      {QStringLiteral("content_ref"), QStringLiteral("string"), contentRefDescription(), true},
      {QStringLiteral("state_token"), QStringLiteral("string"), stateTokenDescription(), true},
      boundedParameter(QStringLiteral("gain"), QStringLiteral("number"),
                       QObject::tr("显示增益倍数（%1–%2）").arg(kMinGain).arg(kMaxGain),
                       false, kMinGain, kMaxGain),
      {QStringLiteral("polarity"), QStringLiteral("boolean"),
       QObject::tr("是否反转极性（波峰/波谷互换）"), false},
      {QStringLiteral("agc_enabled"), QStringLiteral("boolean"),
       QObject::tr("是否启用 AGC（仅垂直 TWT 剖面有效）"), false},
      boundedParameter(QStringLiteral("agc_window_ms"), QStringLiteral("integer"),
                       QObject::tr("AGC 时窗（%1–%2 ms）").arg(kMinAgcWindowMs).arg(kMaxAgcWindowMs),
                       false, kMinAgcWindowMs, kMaxAgcWindowMs),
      {QStringLiteral("gain_curve"), QStringLiteral("array"),
       QObject::tr("手动增益曲线节点 [{twt_ms, gain}]（0–%1 个；空数组=清空）")
           .arg(kMaxGainCurveNodes),
       false},
  };
  gain.resultSchemaJson = resultSchema(
      {{QStringLiteral("status"), typeSchema("string")},
       {QStringLiteral("changed"), arrayOf(typeSchema("string"))},
       {QStringLiteral("previous"), typeSchema("object")},
       {QStringLiteral("readback"), typeSchema("object")},
       {QStringLiteral("presentation"), enumSchema({QStringLiteral("pending"), QStringLiteral("hidden")})},
       {QStringLiteral("warnings"), arrayOf(typeSchema("string"))},
       {QStringLiteral("state_token"), typeSchema("string")}},
      {QStringLiteral("status"), QStringLiteral("state_token")});

  AiToolSpec viewport;
  viewport.name = QLatin1String(kSetViewportTool);
  viewport.title = QObject::tr("调整地震剖面视窗");
  viewport.description = QObject::tr(
      "用 trace 列与 TWT 语义设置主剖面的视窗：fit=原生适应窗口（可带受限的纵向"
      "拉伸 0.1–20）；window=零基 trace 列区间 [trace_start, trace_end) 与 TWT ms 区间"
      "（twt_top_ms < twt_bottom_ms），宿主按当前真实采样与逻辑视口换算。模型无需"
      "知道 widget 尺寸/DPR；不接收屏幕坐标、任意 pan 像素或深度。非法/完全不相交"
      "窗口拒绝；受原生缩放限制时回执 clamped=true 并给实际覆盖范围。零尺寸/隐藏"
      "未布局画布返回 viewport_ready=false。用户随后滚轮/拖动/fit/书签后该视窗组"
      "归用户。");
  viewport.requiresLocalOrt = false;
  viewport.effects = paleo::host::Read | paleo::host::Presentation;
  viewport.parameters = {
      {QStringLiteral("view_ref"), QStringLiteral("string"), viewRefDescription(), true},
      {QStringLiteral("content_ref"), QStringLiteral("string"), contentRefDescription(), true},
      {QStringLiteral("state_token"), QStringLiteral("string"), stateTokenDescription(), true},
      {QStringLiteral("mode"), QStringLiteral("string"),
       QObject::tr("fit=适应窗口；window=显式 trace/TWT 窗口"), true, kViewportModes},
      boundedParameter(QStringLiteral("trace_start"), QStringLiteral("integer"),
                       QObject::tr("窗口起始 trace 列（零基，window 模式必填）"), false, 0,
                       kMaxLineNumber),
      boundedParameter(QStringLiteral("trace_end"), QStringLiteral("integer"),
                       QObject::tr("窗口结束 trace 列（不含；须大于 trace_start）"), false, 1,
                       kMaxLineNumber),
      {QStringLiteral("twt_top_ms"), QStringLiteral("number"),
       QObject::tr("窗口顶 TWT（ms，有限；window 模式必填）"), false},
      {QStringLiteral("twt_bottom_ms"), QStringLiteral("number"),
       QObject::tr("窗口底 TWT（ms，须大于 twt_top_ms）"), false},
      boundedParameter(QStringLiteral("vertical_exaggeration"), QStringLiteral("number"),
                       QObject::tr("纵向拉伸（%1–%2；仅 fit 模式）")
                           .arg(kMinVerticalExaggeration).arg(kMaxVerticalExaggeration),
                       false, kMinVerticalExaggeration, kMaxVerticalExaggeration),
  };
  viewport.resultSchemaJson = resultSchema(
      {{QStringLiteral("status"), typeSchema("string")},
       {QStringLiteral("mode"), typeSchema("string")},
       {QStringLiteral("requested"), typeSchema("object")},
       {QStringLiteral("actual"), typeSchema("object")},
       {QStringLiteral("clamped"), typeSchema("boolean")},
       {QStringLiteral("clamp_reason"), typeSchema("string")},
       {QStringLiteral("viewport_ready"), typeSchema("boolean")},
       {QStringLiteral("presentation"), enumSchema({QStringLiteral("pending"), QStringLiteral("hidden")})},
       {QStringLiteral("warnings"), arrayOf(typeSchema("string"))},
       {QStringLiteral("state_token"), typeSchema("string")}},
      {QStringLiteral("status"), QStringLiteral("state_token")});

  AiToolSpec clear;
  clear.name = QLatin1String(kClearOverridesTool);
  clear.title = QObject::tr("清除地震剖面临时显示覆盖");
  clear.description = QObject::tr(
      "清除该主剖面当前内容中仍归助手所有的临时渲染/增益/视窗覆盖，使这些字段回到"
      "被覆盖前的用户显示；已被用户在原生界面接管的字段保持用户值，不整份写回旧"
      "快照，不新增/改写书签，不保存解释。清除后回读新的 state_token。");
  clear.requiresLocalOrt = false;
  clear.effects = paleo::host::Read | paleo::host::Presentation;
  clear.parameters = {
      {QStringLiteral("view_ref"), QStringLiteral("string"), viewRefDescription(), true},
      {QStringLiteral("content_ref"), QStringLiteral("string"), contentRefDescription(), true},
      {QStringLiteral("state_token"), QStringLiteral("string"), stateTokenDescription(), true},
  };
  clear.resultSchemaJson = resultSchema(
      {{QStringLiteral("status"), enumSchema({QStringLiteral("cleared"), QStringLiteral("no_change")})},
       {QStringLiteral("restored"), arrayOf(typeSchema("string"))},
       {QStringLiteral("taken_over"), arrayOf(typeSchema("string"))},
       {QStringLiteral("readback"), typeSchema("object")},
       {QStringLiteral("state_token"), typeSchema("string")}},
      {QStringLiteral("status"), QStringLiteral("state_token")});

  specs.append(list);
  specs.append(get);
  specs.append(select);
  specs.append(render);
  specs.append(gain);
  specs.append(viewport);
  specs.append(clear);
}
