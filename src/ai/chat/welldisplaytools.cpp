// 层：功能
#include "welldisplaytools.h"
#include "domaintools.h"
#include "services/agentwelldisplayaccess.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QStringList>
#include <cmath>
#include <limits>

// ai/chat/welldisplaytools.cpp — K2：七个井曲线视图显示原子的工具描述表、
// 嵌套参数严格校验与入参 schema。
//
// 描述与参数就是真实执行面的轮廓（workflow/agentwelldisplay 的编排 +
// ui/agentwelldisplayadapter 的句柄/回读 + WellCompositePanel 的临时覆盖层）；
// 没有一项是本表新发明的执行能力。list/get/open 恒 Read；set_*/clear 恒
// Read|Presentation（临时显示，仍过宿主 Presentation 写门）。

namespace paleo::agent::welldisplay {
namespace {

const QStringList kLineStyleValues{QStringLiteral("solid"), QStringLiteral("dash"),
                                   QStringLiteral("dot"),   QStringLiteral("dash_dot"),
                                   QStringLiteral("dash_dot_dot")};
const QStringList kDepthUnits{QStringLiteral("m"), QStringLiteral("ft")};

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

bool isId(const QJsonValue &value) {
  return value.isString() && !value.toString().isEmpty() &&
         value.toString().size() <= kMaxIdLength;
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

bool isHexColor(const QString &text) {
  if (text.size() != 7 || text.at(0) != QLatin1Char('#'))
    return false;
  for (const QChar c : text.mid(1)) {
    const bool hex = (c >= QLatin1Char('0') && c <= QLatin1Char('9')) ||
                     (c >= QLatin1Char('a') && c <= QLatin1Char('f')) ||
                     (c >= QLatin1Char('A') && c <= QLatin1Char('F'));
    if (!hex)
      return false;
  }
  return true;
}

QJsonObject typeSchema(const char *type) {
  return QJsonObject{{QStringLiteral("type"), QString::fromLatin1(type)}};
}

QJsonObject arrayOf(const QJsonObject &items) {
  return QJsonObject{{QStringLiteral("type"), QStringLiteral("array")},
                     {QStringLiteral("items"), items}};
}

QJsonObject enumSchema(const QStringList &values) {
  QJsonArray allowed;
  for (const QString &value : values)
    allowed.append(value);
  return QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                     {QStringLiteral("enum"), allowed}};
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

QString trackRefDescription() {
  return QObject::tr("曲线道临时句柄（取自同一视图 well_view_get 的 tracks[].track_ref；关闭重开即失效）");
}

QString stateTokenDescription() {
  return QObject::tr("显示修订条件：原样回传同一视图最近一次 well_view_get 或修改回执的 state_token；与当前显示代次不符即零变更拒绝");
}

} // namespace

bool isWellDisplayTool(const QString &name) {
  return name == QLatin1String(kViewListTool) || name == QLatin1String(kViewGetTool) ||
         name == QLatin1String(kOpenCurveViewTool) || name == QLatin1String(kSetTracksTool) ||
         name == QLatin1String(kSetCurveDisplayTool) || name == QLatin1String(kSetDepthViewTool) ||
         name == QLatin1String(kClearOverridesTool);
}

bool isWellDisplayMutationTool(const QString &name) {
  return name == QLatin1String(kSetTracksTool) || name == QLatin1String(kSetCurveDisplayTool) ||
         name == QLatin1String(kSetDepthViewTool) || name == QLatin1String(kClearOverridesTool);
}

QString validateWellDisplayArguments(const QString &name, const QJsonObject &args,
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
    const QString unknown = onlyKeys(args, {QStringLiteral("view_ref")});
    if (!unknown.isEmpty())
      return unknown;
    if (!isHandle(viewRef, 'w', 'v'))
      return fail(QStringLiteral("invalid_view_ref"), QStringLiteral("view_ref"));
    return {};
  }
  if (name == QLatin1String(kOpenCurveViewTool)) {
    const QString unknown = onlyKeys(args, {QStringLiteral("well_id"), QStringLiteral("asset_id"),
                         QStringLiteral("version_id")});
    if (!unknown.isEmpty())
      return unknown;
    for (const char *key : {"well_id", "asset_id", "version_id"})
      if (!isId(args.value(QLatin1String(key))))
        return fail(QStringLiteral("invalid_target_id"), QLatin1String(key));
    return {};
  }
  // ---- 四个显示修改：视图句柄 + 显示修订条件 ----
  if (!isHandle(viewRef, 'w', 'v'))
    return fail(QStringLiteral("invalid_view_ref"), QStringLiteral("view_ref"));
  if (!isStateToken(stateToken))
    return fail(QStringLiteral("invalid_state_token"), QStringLiteral("state_token"));

  if (name == QLatin1String(kSetTracksTool)) {
    const QString unknown = onlyKeys(args, {QStringLiteral("view_ref"), QStringLiteral("state_token"),
                         QStringLiteral("tracks")});
    if (!unknown.isEmpty())
      return unknown;
    const QJsonValue tracks = args.value(QStringLiteral("tracks"));
    if (!tracks.isArray())
      return fail(QStringLiteral("invalid_tracks"), QStringLiteral("tracks"));
    const QJsonArray patches = tracks.toArray();
    if (patches.isEmpty() || patches.size() > kMaxPatches)
      return fail(QStringLiteral("argument_out_of_range"), QStringLiteral("tracks"));
    const QStringList patchKeys{QStringLiteral("track_ref"), QStringLiteral("width"),
                                QStringLiteral("visible"),  QStringLiteral("show_grid"),
                                QStringLiteral("grid_density"), QStringLiteral("order")};
    QSet<QString> seenRefs;
    QSet<double> seenOrders;
    for (int index = 0; index < patches.size(); ++index) {
      const QString path = QStringLiteral("tracks.%1").arg(index);
      if (!patches.at(index).isObject())
        return fail(QStringLiteral("invalid_track_patch"), path);
      const QJsonObject patch = patches.at(index).toObject();
      for (auto it = patch.constBegin(); it != patch.constEnd(); ++it)
        if (!patchKeys.contains(it.key()))
          return fail(QStringLiteral("unsupported_track_field"), path + QLatin1Char('.') + it.key());
      const QJsonValue trackRef = patch.value(QStringLiteral("track_ref"));
      if (!isHandle(trackRef, 't', 'k'))
        return fail(QStringLiteral("invalid_track_ref"), path + QStringLiteral(".track_ref"));
      if (seenRefs.contains(trackRef.toString()))
        return fail(QStringLiteral("duplicate_track_ref"), path + QStringLiteral(".track_ref"));
      seenRefs.insert(trackRef.toString());
      int fields = 0;
      if (patch.contains(QStringLiteral("width"))) {
        const QJsonValue width = patch.value(QStringLiteral("width"));
        if (!finiteNumber(width))
          return fail(QStringLiteral("invalid_number_representation"), path + QStringLiteral(".width"));
        if (width.toDouble() < kMinTrackWidth || width.toDouble() > kMaxTrackWidth)
          return fail(QStringLiteral("argument_out_of_range"), path + QStringLiteral(".width"));
        ++fields;
      }
      for (const char *key : {"visible", "show_grid"}) {
        if (!patch.contains(QLatin1String(key)))
          continue;
        if (!patch.value(QLatin1String(key)).isBool())
          return fail(QStringLiteral("invalid_boolean_representation"),
                      path + QLatin1Char('.') + QLatin1String(key));
        ++fields;
      }
      if (patch.contains(QStringLiteral("grid_density"))) {
        const QJsonValue density = patch.value(QStringLiteral("grid_density"));
        if (!strictInteger(density))
          return fail(QStringLiteral("invalid_integer_representation"),
                      path + QStringLiteral(".grid_density"));
        if (density.toInt() < kMinGridDensity || density.toInt() > kMaxGridDensity)
          return fail(QStringLiteral("argument_out_of_range"), path + QStringLiteral(".grid_density"));
        ++fields;
      }
      if (patch.contains(QStringLiteral("order"))) {
        const QJsonValue order = patch.value(QStringLiteral("order"));
        if (!strictInteger(order))
          return fail(QStringLiteral("invalid_integer_representation"), path + QStringLiteral(".order"));
        if (std::abs(order.toDouble()) > kMaxOrderValue)
          return fail(QStringLiteral("argument_out_of_range"), path + QStringLiteral(".order"));
        if (seenOrders.contains(order.toDouble()))
          return fail(QStringLiteral("duplicate_order"), path + QStringLiteral(".order"));
        seenOrders.insert(order.toDouble());
        ++fields;
      }
      if (fields == 0)
        return fail(QStringLiteral("no_display_field"), path);
    }
    return {};
  }
  if (name == QLatin1String(kSetCurveDisplayTool)) {
    const QString unknown = onlyKeys(args, {QStringLiteral("view_ref"), QStringLiteral("track_ref"),
                         QStringLiteral("curve_ref"), QStringLiteral("state_token"),
                         QStringLiteral("scale_min"), QStringLiteral("scale_max"),
                         QStringLiteral("logarithmic"), QStringLiteral("color"),
                         QStringLiteral("line_style"), QStringLiteral("line_width")});
    if (!unknown.isEmpty())
      return unknown;
    if (!isHandle(args.value(QStringLiteral("track_ref")), 't', 'k'))
      return fail(QStringLiteral("invalid_track_ref"), QStringLiteral("track_ref"));
    if (!isHandle(args.value(QStringLiteral("curve_ref")), 'c', 'v'))
      return fail(QStringLiteral("invalid_curve_ref"), QStringLiteral("curve_ref"));
    const bool hasMin = args.contains(QStringLiteral("scale_min"));
    const bool hasMax = args.contains(QStringLiteral("scale_max"));
    int fields = 0;
    for (const char *key : {"scale_min", "scale_max"}) {
      if (!args.contains(QLatin1String(key)))
        continue;
      if (!finiteNumber(args.value(QLatin1String(key))))
        return fail(QStringLiteral("invalid_number_representation"), QLatin1String(key));
      // 量程在原生曲线上落成 float：超出 float 可表示范围、或非零值下溢成 0 的输入
      // 在原生界面上无法成立。
      const double scale = args.value(QLatin1String(key)).toDouble();
      if (std::abs(scale) > 3.4028234e38 || (scale != 0.0 && std::abs(scale) < 1.0e-38))
        return fail(QStringLiteral("argument_out_of_range"), QLatin1String(key));
      ++fields;
    }
    if (args.contains(QStringLiteral("logarithmic"))) {
      if (!args.value(QStringLiteral("logarithmic")).isBool())
        return fail(QStringLiteral("invalid_boolean_representation"), QStringLiteral("logarithmic"));
      ++fields;
    }
    if (args.contains(QStringLiteral("color"))) {
      const QJsonValue color = args.value(QStringLiteral("color"));
      if (!color.isString() || !isHexColor(color.toString()))
        return fail(QStringLiteral("invalid_color"), QStringLiteral("color"));
      ++fields;
    }
    if (args.contains(QStringLiteral("line_style"))) {
      const QJsonValue style = args.value(QStringLiteral("line_style"));
      if (!style.isString() || !kLineStyleValues.contains(style.toString()))
        return fail(QStringLiteral("invalid_parameter_enum"), QStringLiteral("line_style"));
      ++fields;
    }
    if (args.contains(QStringLiteral("line_width"))) {
      const QJsonValue width = args.value(QStringLiteral("line_width"));
      if (!finiteNumber(width))
        return fail(QStringLiteral("invalid_number_representation"), QStringLiteral("line_width"));
      if (width.toDouble() < kMinLineWidth || width.toDouble() > kMaxLineWidth)
        return fail(QStringLiteral("argument_out_of_range"), QStringLiteral("line_width"));
      ++fields;
    }
    if (fields == 0)
      return fail(QStringLiteral("no_display_field"), QStringLiteral("curve_display"));
    if (hasMin && hasMax && args.value(QStringLiteral("scale_min")).toDouble() >=
                              args.value(QStringLiteral("scale_max")).toDouble())
      return fail(QStringLiteral("invalid_scale_range"), QStringLiteral("scale_max"));
    // 对数轴的显示下限必须为正；只给一半时另一半取当前值，由执行面按真实量程复核。
    const bool logarithmic = args.value(QStringLiteral("logarithmic")).toBool(false);
    if (logarithmic && hasMin && args.value(QStringLiteral("scale_min")).toDouble() <= 0.0)
      return fail(QStringLiteral("invalid_log_range"), QStringLiteral("scale_min"));
    return {};
  }
  if (name == QLatin1String(kSetDepthViewTool)) {
    const QString unknown = onlyKeys(args, {QStringLiteral("view_ref"), QStringLiteral("state_token"),
                         QStringLiteral("mode"), QStringLiteral("top"), QStringLiteral("bottom"),
                         QStringLiteral("unit"), QStringLiteral("display_unit")});
    if (!unknown.isEmpty())
      return unknown;
    const QJsonValue mode = args.value(QStringLiteral("mode"));
    if (!mode.isString() ||
        (mode.toString() != QLatin1String("window") && mode.toString() != QLatin1String("fit")))
      return fail(QStringLiteral("invalid_depth_mode"), QStringLiteral("mode"));
    if (mode.toString() == QLatin1String("fit")) {
      for (const char *key : {"top", "bottom", "unit"})
        if (args.contains(QLatin1String(key)))
          return fail(QStringLiteral("unexpected_depth_field"), QLatin1String(key));
    } else {
      const bool hasTop = args.contains(QStringLiteral("top"));
      const bool hasBottom = args.contains(QStringLiteral("bottom"));
      if (!hasTop || !hasBottom)
        return fail(QStringLiteral("missing_required_field"),
                    hasTop ? QStringLiteral("bottom") : QStringLiteral("top"));
      for (const char *key : {"top", "bottom"})
        if (!finiteNumber(args.value(QLatin1String(key))))
          return fail(QStringLiteral("invalid_number_representation"), QLatin1String(key));
      if (args.value(QStringLiteral("top")).toDouble() >= args.value(QStringLiteral("bottom")).toDouble())
        return fail(QStringLiteral("depth_window_invalid"), QStringLiteral("bottom"));
      if (args.contains(QStringLiteral("unit")) &&
          !kDepthUnits.contains(args.value(QStringLiteral("unit")).toString()))
        return fail(QStringLiteral("invalid_parameter_enum"), QStringLiteral("unit"));
    }
    if (args.contains(QStringLiteral("display_unit")) &&
        !kDepthUnits.contains(args.value(QStringLiteral("display_unit")).toString()))
      return fail(QStringLiteral("invalid_parameter_enum"), QStringLiteral("display_unit"));
    return {};
  }
  // clear_overrides：只需视图句柄 + 显示修订条件。
  const QString unknown = onlyKeys(args, {QStringLiteral("view_ref"), QStringLiteral("state_token")});
    if (!unknown.isEmpty())
      return unknown;
  return {};
}

QJsonObject wellDisplayToolSchema(const AiToolSpec &spec) {
  QJsonObject properties;
  QJsonArray required;
  for (const AiToolParamSpec &parameter : spec.parameters) {
    properties.insert(parameter.name, parameter.toJsonSchema());
    if (parameter.required)
      required.append(parameter.name);
  }
  if (spec.name == QLatin1String(kSetTracksTool)) {
    const QJsonObject item = objectSchema(
        {{QStringLiteral("track_ref"), typeSchema("string")},
         {QStringLiteral("width"),
          QJsonObject{{QStringLiteral("type"), QStringLiteral("number")},
                      {QStringLiteral("minimum"), kMinTrackWidth},
                      {QStringLiteral("maximum"), kMaxTrackWidth}}},
         {QStringLiteral("visible"), typeSchema("boolean")},
         {QStringLiteral("show_grid"), typeSchema("boolean")},
         {QStringLiteral("grid_density"),
          QJsonObject{{QStringLiteral("type"), QStringLiteral("integer")},
                      {QStringLiteral("minimum"), kMinGridDensity},
                      {QStringLiteral("maximum"), kMaxGridDensity}}},
         {QStringLiteral("order"),
          QJsonObject{{QStringLiteral("type"), QStringLiteral("integer")},
                      {QStringLiteral("minimum"), -kMaxOrderValue},
                      {QStringLiteral("maximum"), kMaxOrderValue}}}},
        QJsonArray{QStringLiteral("track_ref")});
    properties.insert(QStringLiteral("tracks"),
                      QJsonObject{{QStringLiteral("type"), QStringLiteral("array")},
                                  {QStringLiteral("minItems"), 1},
                                  {QStringLiteral("maxItems"), kMaxPatches},
                                  {QStringLiteral("items"), item}});
  }
  return objectSchema(properties, required);
}

} // namespace paleo::agent::welldisplay

void appendAgentWellDisplayTools(QVector<AiToolSpec> &specs) {
  using namespace paleo::agent::welldisplay;

  AiToolSpec list;
  list.name = QLatin1String(kViewListTool);
  list.title = QObject::tr("井曲线视图列表");
  list.description = QObject::tr(
      "只读列出当前宿主已打开的原生单井曲线视图（受管 LAS 测井曲线的井道图）及其"
      "状态：资产、请求版本、井、加载状态与视图代次。不打开、不聚焦任何页面；"
      "未打开的资料不出现在结果里——需要打开时用 paleo.open_curve_view。");
  list.requiresLocalOrt = false;
  list.effects = paleo::host::Read;
  list.parameters = {
      boundedParameter(QStringLiteral("page_size"), QStringLiteral("integer"),
                       QObject::tr("每页视图数（1–%1，缺省 %2）")
                           .arg(kMaxPageSize)
                           .arg(kDefaultPageSize),
                       false, 1, kMaxPageSize),
      {QStringLiteral("cursor"), QStringLiteral("string"),
       QObject::tr("上一页的 next_cursor；视图集合变化后报 stale_cursor"), false},
  };
  {
    const QJsonObject viewItem = objectSchema(
        {{QStringLiteral("view_ref"), typeSchema("string")},
         {QStringLiteral("asset_id"), typeSchema("string")},
         {QStringLiteral("version_id"), typeSchema("string")},
         {QStringLiteral("well_id"), typeSchema("string")},
         {QStringLiteral("well_name"), typeSchema("string")},
         {QStringLiteral("generation"), typeSchema("integer")},
         {QStringLiteral("state"),
          enumSchema({QStringLiteral("ready"), QStringLiteral("loading"),
                      QStringLiteral("no_md_curves"), QStringLiteral("error")})},
         {QStringLiteral("source_kind"),
          enumSchema({QStringLiteral("file_las"), QStringLiteral("model_raw")})},
         {QStringLiteral("page_focused"), typeSchema("boolean")},
         {QStringLiteral("agent_overrides"), typeSchema("integer")}},
        QJsonArray{QStringLiteral("view_ref"), QStringLiteral("asset_id"),
                   QStringLiteral("well_id"), QStringLiteral("generation"),
                   QStringLiteral("state")});
    list.resultSchemaJson = resultSchema(
        {{QStringLiteral("views"), arrayOf(viewItem)},
         {QStringLiteral("has_more"), typeSchema("boolean")},
         {QStringLiteral("next_cursor"),
          QJsonObject{{QStringLiteral("type"), QJsonArray{QStringLiteral("string"), QStringLiteral("null")}}}},
         {QStringLiteral("total_count"), typeSchema("integer")}});
  }

  AiToolSpec get;
  get.name = QLatin1String(kViewGetTool);
  get.title = QObject::tr("井曲线视图状态");
  get.description = QObject::tr(
      "按 view_ref 回读一个井曲线视图的真实显示状态：道与曲线的临时句柄、宽度/"
      "显隐/网格、曲线的声明单位/量程/对数/线符号、真实 MD（米）数据范围与可见"
      "窗口、各曲线来源证据、仍归助手所有的临时覆盖，以及 state_token。不返回"
      "样点数组，不聚焦、不滚动、不保存。set_* 与 clear_overrides 必须原样回传"
      "最新的 state_token；用户在原生界面改动后旧 token 失效，需重新读取。");
  get.requiresLocalOrt = false;
  get.effects = paleo::host::Read;
  get.parameters = {
      {QStringLiteral("view_ref"), QStringLiteral("string"),
       QObject::tr("视图临时句柄（取自 paleo.open_curve_view 或 paleo.well_view_list）"), true},
  };
  get.resultSchemaJson = resultSchema(
      {{QStringLiteral("state_token"), typeSchema("string")},
       {QStringLiteral("view"), typeSchema("object")}},
      {QStringLiteral("state_token"), QStringLiteral("view")});

  AiToolSpec open;
  open.name = QLatin1String(kOpenCurveViewTool);
  open.title = QObject::tr("打开井曲线视图");
  open.description = QObject::tr(
      "用工程目录里的精确引用打开受管 LAS 测井曲线的原生单井视图并聚焦："
      "well_id+asset_id+version_id 须在当前工程内核实（资产类型 well_log、版本属于"
      "该资产、该资产唯一已决关联井即 well_id）。只有本代次视图装入了真实的 MD "
      "曲线才返回 ready 与 view_ref；后台未完成如实返回 pending，页面或加载失败"
      "如实返回事实。已有同目标的视图时复用，不重建、不丢用户状态；需要替换含"
      "未保存解释编辑的页面时返回需要用户处理。不触发导入、预测、主选切换或"
      "地图定位。");
  open.requiresLocalOrt = false;
  open.effects = paleo::host::Read;
  open.parameters = {
      {QStringLiteral("well_id"), QStringLiteral("string"),
       QObject::tr("井业务 ID（须是该资产唯一已决关联的井）"), true},
      {QStringLiteral("asset_id"), QStringLiteral("string"),
       QObject::tr("well_log 资产业务 ID"), true},
      {QStringLiteral("version_id"), QStringLiteral("string"),
       QObject::tr("固定版本 ID（不回落 currentVersion）"), true},
  };
  open.resultSchemaJson = resultSchema(
      {{QStringLiteral("status"),
        enumSchema({QStringLiteral("ready"), QStringLiteral("pending"), QStringLiteral("failed"),
                    QStringLiteral("cancelled"), QStringLiteral("needs_user")})},
       {QStringLiteral("view_ref"), typeSchema("string")},
       {QStringLiteral("generation"), typeSchema("integer")},
       {QStringLiteral("asset_id"), typeSchema("string")},
       {QStringLiteral("version_id"), typeSchema("string")},
       {QStringLiteral("well_id"), typeSchema("string")},
       {QStringLiteral("well_name"), typeSchema("string")},
       {QStringLiteral("source_kind"), typeSchema("string")},
       {QStringLiteral("page_open"), typeSchema("boolean")},
       {QStringLiteral("page_focused"), typeSchema("boolean")},
       {QStringLiteral("data_state"), typeSchema("string")},
       {QStringLiteral("warnings"), arrayOf(typeSchema("string"))},
       {QStringLiteral("detail"), typeSchema("string")}},
      {QStringLiteral("status")});

  AiToolSpec setTracks;
  setTracks.name = QLatin1String(kSetTracksTool);
  setTracks.title = QObject::tr("调整井道显示");
  setTracks.description = QObject::tr(
      "在一个井曲线视图里临时调整已有普通测井曲线道的显示：宽度、显隐、网格开关/"
      "密度与相对顺序。所有 track_ref 必须取自该视图的 well_view_get；不新增、"
      "删除或合并道，不改曲线数值。全部补丁先整体校验（重复引用、跨视图、"
      "受保护道、非法取值一律整体拒绝且零显示变更）再应用，并回读真实道"
      "状态。order 只在带 order 的目标道之间重排（按升序占据它们当前的槽位），"
      "其余道不动。临时显示不写入用户的持久配置；用户随后在原生界面改动某"
      "字段时该字段归用户。");
  setTracks.requiresLocalOrt = false;
  setTracks.effects = paleo::host::Read | paleo::host::Presentation;
  setTracks.parameters = {
      {QStringLiteral("view_ref"), QStringLiteral("string"),
       QObject::tr("视图临时句柄"), true},
      {QStringLiteral("state_token"), QStringLiteral("string"), stateTokenDescription(), true},
      {QStringLiteral("tracks"), QStringLiteral("array"),
       QObject::tr("道补丁数组（1–%1 项），每项 {track_ref, width?, visible?, show_grid?, "
                   "grid_density?, order?}，至少一个显示字段")
           .arg(kMaxPatches),
       true},
  };
  setTracks.resultSchemaJson = resultSchema(
      {{QStringLiteral("status"), typeSchema("string")},
       {QStringLiteral("changed"), arrayOf(typeSchema("string"))},
       {QStringLiteral("readback"), typeSchema("object")},
       {QStringLiteral("state_token"), typeSchema("string")}});

  AiToolSpec setCurve;
  setCurve.name = QLatin1String(kSetCurveDisplayTool);
  setCurve.title = QObject::tr("调整曲线显示");
  setCurve.description = QObject::tr(
      "临时配置一条已有曲线的显示：量程上下限（有限且下限小于上限；对数轴要求"
      "下限为正，非正样值按原生对数绘制语义处理）、线性/对数、颜色（#RRGGBB，"
      "曲线数据符号色，不随界面主题）、线型与线宽。只改显示元数据，不改样值、"
      "单位、来源与采样轴；量程不按数据自动统计，需要合理范围时先读 "
      "well_view_get 的 data_min/data_max。");
  setCurve.requiresLocalOrt = false;
  setCurve.effects = paleo::host::Read | paleo::host::Presentation;
  setCurve.parameters = {
      {QStringLiteral("view_ref"), QStringLiteral("string"),
       QObject::tr("视图临时句柄"), true},
      {QStringLiteral("track_ref"), QStringLiteral("string"), trackRefDescription(), true},
      {QStringLiteral("curve_ref"), QStringLiteral("string"),
       QObject::tr("曲线临时句柄（取自同一视图 well_view_get 的 curves[].curve_ref；"
                   "同名曲线也只指向这一条）"),
       true},
      {QStringLiteral("state_token"), QStringLiteral("string"), stateTokenDescription(), true},
      {QStringLiteral("scale_min"), QStringLiteral("number"),
       QObject::tr("显示量程下限（有限；只给一半时另一半取当前值）"), false},
      {QStringLiteral("scale_max"), QStringLiteral("number"),
       QObject::tr("显示量程上限（有限；须大于下限）"), false},
      {QStringLiteral("logarithmic"), QStringLiteral("boolean"),
       QObject::tr("是否对数显示"), false},
      {QStringLiteral("color"), QStringLiteral("string"),
       QObject::tr("曲线颜色 #RRGGBB"), false},
      {QStringLiteral("line_style"), QStringLiteral("string"),
       QObject::tr("线型"), false, kLineStyleValues},
      boundedParameter(QStringLiteral("line_width"), QStringLiteral("number"),
                       QObject::tr("线宽（%1–%2）").arg(kMinLineWidth).arg(kMaxLineWidth),
                       false, kMinLineWidth, kMaxLineWidth),
  };
  setCurve.resultSchemaJson = resultSchema(
      {{QStringLiteral("status"), typeSchema("string")},
       {QStringLiteral("changed"), arrayOf(typeSchema("string"))},
       {QStringLiteral("readback"), typeSchema("object")},
       {QStringLiteral("state_token"), typeSchema("string")}});

  AiToolSpec setDepth;
  setDepth.name = QLatin1String(kSetDepthViewTool);
  setDepth.title = QObject::tr("调整测深视窗");
  setDepth.description = QObject::tr(
      "设置井曲线视图的测深（MD）显示窗口：window 模式给 top/bottom 与输入单位"
      "（m 或 ft，按真实 MD 轴换算为米）；fit 模式整井适应。可选 display_unit "
      "只切换深度标签单位，不改内部 MD 值。只改变显示窗口，不裁切曲线、不改"
      "采样，不做 TVD/TWT 转换。若窗口被原生缩放限制（最小显示段、数据范围）"
      "缩小，回执 clamped=true 并给出实际窗口。用户随后滚动/缩放后该视窗归用户。");
  setDepth.requiresLocalOrt = false;
  setDepth.effects = paleo::host::Read | paleo::host::Presentation;
  setDepth.parameters = {
      {QStringLiteral("view_ref"), QStringLiteral("string"),
       QObject::tr("视图临时句柄"), true},
      {QStringLiteral("state_token"), QStringLiteral("string"), stateTokenDescription(), true},
      {QStringLiteral("mode"), QStringLiteral("string"),
       QObject::tr("window=显式 MD 窗口；fit=整井适应（不得再给 top/bottom/unit）"), true,
       {QStringLiteral("window"), QStringLiteral("fit")}},
      {QStringLiteral("top"), QStringLiteral("number"),
       QObject::tr("窗口顶 MD（window 模式必填；有限）"), false},
      {QStringLiteral("bottom"), QStringLiteral("number"),
       QObject::tr("窗口底 MD（window 模式必填；须大于 top）"), false},
      {QStringLiteral("unit"), QStringLiteral("string"),
       QObject::tr("top/bottom 的输入单位（缺省 m）"), false, kDepthUnits},
      {QStringLiteral("display_unit"), QStringLiteral("string"),
       QObject::tr("深度标签显示单位（缺省沿用当前；只改标签，不改 MD 值）"), false,
       kDepthUnits},
  };
  setDepth.resultSchemaJson = resultSchema(
      {{QStringLiteral("mode"), typeSchema("string")},
       {QStringLiteral("requested"), typeSchema("object")},
       {QStringLiteral("actual"), typeSchema("object")},
       {QStringLiteral("clamped"), typeSchema("boolean")},
       {QStringLiteral("clamp_reason"), typeSchema("string")},
       {QStringLiteral("viewport_ready"), typeSchema("boolean")},
       {QStringLiteral("state_token"), typeSchema("string")}});

  AiToolSpec clear;
  clear.name = QLatin1String(kClearOverridesTool);
  clear.title = QObject::tr("清除临时显示覆盖");
  clear.description = QObject::tr(
      "清除该视图中仍归助手所有的临时显示覆盖，使这些字段回到被覆盖前的用户"
      "显示；已被用户在原生界面接管的字段保持用户值，不整份写回旧快照。清除后"
      "回读新的 state_token。");
  clear.requiresLocalOrt = false;
  clear.effects = paleo::host::Read | paleo::host::Presentation;
  clear.parameters = {
      {QStringLiteral("view_ref"), QStringLiteral("string"),
       QObject::tr("视图临时句柄"), true},
      {QStringLiteral("state_token"), QStringLiteral("string"), stateTokenDescription(), true},
  };
  clear.resultSchemaJson = resultSchema(
      {{QStringLiteral("status"),
        enumSchema({QStringLiteral("cleared"), QStringLiteral("no_change")})},
       {QStringLiteral("cleared"), typeSchema("object")},
       {QStringLiteral("taken_over"), typeSchema("integer")},
       {QStringLiteral("state_token"), typeSchema("string")}},
      {QStringLiteral("status")});

  specs.append(list);
  specs.append(get);
  specs.append(open);
  specs.append(setTracks);
  specs.append(setCurve);
  specs.append(setDepth);
  specs.append(clear);
}
