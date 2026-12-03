// 层：功能
#include "wellsectiondisplaytools.h"
#include "domaintools.h"
#include "services/agentwellsectiondisplayaccess.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QStringList>
#include <cmath>
#include <limits>

// ai/chat/wellsectiondisplaytools.cpp — M2：已加载连井图件显示与结构化检查
// 八个原子的工具描述表、严格参数校验与入参 schema。

namespace paleo::agent::wellsectiondisplay {
namespace {

const QStringList kGetSectionPages{QStringLiteral("wells"), QStringLiteral("tracks"),
                                   QStringLiteral("datum_candidates"), QStringLiteral("gaps")};
const QStringList kInspectKinds{QStringLiteral("effective_tops"), QStringLiteral("gap_links"),
                                QStringLiteral("curve_availability")};
const QStringList kThemeIds{QStringLiteral("classic"), QStringLiteral("colored"),
                            QStringLiteral("print")};
const QStringList kSpacingModes{QStringLiteral("equal"), QStringLiteral("proportional")};
const QStringList kDatumModes{QStringLiteral("depth"), QStringLiteral("elevation"),
                              QStringLiteral("flatten")};
const QStringList kWindowModes{QStringLiteral("fit"), QStringLiteral("window")};
const QStringList kClearGroups{QStringLiteral("theme"), QStringLiteral("spacing"),
                               QStringLiteral("gap"), QStringLiteral("tracks"),
                               QStringLiteral("datum"), QStringLiteral("window")};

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

bool isHexDigit(QChar c) {
  return (c >= QLatin1Char('0') && c <= QLatin1Char('9')) ||
         (c >= QLatin1Char('a') && c <= QLatin1Char('f')) ||
         (c >= QLatin1Char('A') && c <= QLatin1Char('F'));
}

// 宿主签发临时句柄：两字母前缀 + '-' + 24 位小写 hex。
bool isHandle(const QJsonValue &value, char p0, char p1) {
  if (!value.isString())
    return false;
  const QString s = value.toString();
  return s.size() == 3 + kHandleHexLength && s.at(0) == QLatin1Char(p0) &&
         s.at(1) == QLatin1Char(p1) && s.at(2) == QLatin1Char('-') &&
         isLowerHex(s.mid(3), kHandleHexLength);
}

bool isStateToken(const QJsonValue &value) {
  return value.isString() && isLowerHex(value.toString(), kStateTokenHexLength);
}

bool strictInteger(const QJsonValue &value) {
  if (!value.isDouble())
    return false;
  const double d = value.toDouble();
  return std::isfinite(d) && d == std::floor(d) &&
         d >= double(std::numeric_limits<int>::min()) &&
         d <= double(std::numeric_limits<int>::max());
}

bool finiteNumber(const QJsonValue &value) {
  return value.isDouble() && std::isfinite(value.toDouble());
}

bool isStrictHexColor(const QJsonValue &value) {
  if (!value.isString())
    return false;
  const QString s = value.toString();
  if ((s.size() != 7 && s.size() != 9) || s.at(0) != QLatin1Char('#'))
    return false;
  for (int i = 1; i < s.size(); ++i)
    if (!isHexDigit(s.at(i)))
      return false;
  return true;
}

QJsonObject typeSchema(const char *type) {
  return QJsonObject{{QStringLiteral("type"), QString::fromLatin1(type)}};
}

QJsonArray stringArray(const QStringList &values) {
  QJsonArray out;
  for (const QString &v : values)
    out.append(v);
  return out;
}

QJsonObject enumSchema(const QStringList &values) {
  return QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                     {QStringLiteral("enum"), stringArray(values)}};
}

QJsonObject arrayOf(const QJsonObject &items, int minItems = -1, int maxItems = -1) {
  QJsonObject out{{QStringLiteral("type"), QStringLiteral("array")},
                  {QStringLiteral("items"), items}};
  if (minItems >= 0)
    out.insert(QStringLiteral("minItems"), minItems);
  if (maxItems >= 0)
    out.insert(QStringLiteral("maxItems"), maxItems);
  return out;
}

QJsonObject objectSchema(const QJsonObject &properties, const QJsonArray &required) {
  QJsonObject schema{{QStringLiteral("type"), QStringLiteral("object")},
                     {QStringLiteral("properties"), properties},
                     {QStringLiteral("additionalProperties"), false}};
  if (!required.isEmpty())
    schema.insert(QStringLiteral("required"), required);
  return schema;
}

QString resultSchema(const QJsonObject &extra, const QJsonArray &required = {}) {
  QJsonObject properties{{QStringLiteral("ok"), typeSchema("boolean")},
                         {QStringLiteral("contract"),
                          QJsonObject{{QStringLiteral("const"), QLatin1String(kContract)}}},
                         {QStringLiteral("code"), typeSchema("string")},
                         {QStringLiteral("status"), typeSchema("string")},
                         {QStringLiteral("detail"), typeSchema("string")},
                         {QStringLiteral("reason"), typeSchema("string")},
                         {QStringLiteral("field"), typeSchema("string")}};
  for (auto it = extra.constBegin(); it != extra.constEnd(); ++it)
    properties.insert(it.key(), it.value());
  QJsonArray req{QStringLiteral("ok"), QStringLiteral("contract")};
  for (const QJsonValue &v : required)
    req.append(v);
  return QString::fromUtf8(
      QJsonDocument(objectSchema(properties, req)).toJson(QJsonDocument::Compact));
}

QString viewRefDesc() {
  return QObject::tr("主连井图件临时句柄（来自 paleo.section_view_list；关闭重开即失效）");
}
QString contentRefDesc() {
  return QObject::tr("图件内容句柄（来自最近一次 section_view_get/inspect/修改回执；换井或地震刷新即失效）");
}
QString stateTokenDesc() {
  return QObject::tr("显示修订令牌（来自同一图件最近一次 section_view_get/inspect/修改回执）");
}

QString validateTrackCurves(const QJsonArray &curves, int trackIndex, QSet<QString> &seenCurves,
                            QString *field) {
  const auto fail = [field](const QString &code, const QString &where) {
    if (field)
      *field = where;
    return code;
  };
  if (curves.isEmpty() || curves.size() > kMaxCurvesPerTrack)
    return fail(QStringLiteral("argument_out_of_range"),
                QStringLiteral("tracks.%1.curves").arg(trackIndex));
  for (int ci = 0; ci < curves.size(); ++ci) {
    const QString prefix = QStringLiteral("tracks.%1.curves.%2").arg(trackIndex).arg(ci);
    const QJsonValue cv = curves.at(ci);
    if (!cv.isObject())
      return fail(QStringLiteral("invalid_curve_patch_shape"), prefix);
    const QJsonObject co = cv.toObject();
    static const QStringList kCurveKeys{QStringLiteral("curve_ref"), QStringLiteral("min"),
                                        QStringLiteral("max"), QStringLiteral("log_scale"),
                                        QStringLiteral("color")};
    for (auto it = co.constBegin(); it != co.constEnd(); ++it)
      if (!kCurveKeys.contains(it.key()))
        return fail(QStringLiteral("unsupported_argument"), prefix + QLatin1Char('.') + it.key());
    const QJsonValue cref = co.value(QStringLiteral("curve_ref"));
    if (!isHandle(cref, 'x', 'u'))
      return fail(QStringLiteral("invalid_curve_ref"), prefix + QStringLiteral(".curve_ref"));
    if (seenCurves.contains(cref.toString()))
      return fail(QStringLiteral("duplicate_curve_ref"), prefix + QStringLiteral(".curve_ref"));
    seenCurves.insert(cref.toString());

    int given = 0;
    const bool hasMin = co.contains(QStringLiteral("min"));
    const bool hasMax = co.contains(QStringLiteral("max"));
    const bool hasLog = co.contains(QStringLiteral("log_scale"));
    if (hasMin) {
      if (!finiteNumber(co.value(QStringLiteral("min"))))
        return fail(QStringLiteral("invalid_number_representation"), prefix + QStringLiteral(".min"));
      ++given;
    }
    if (hasMax) {
      if (!finiteNumber(co.value(QStringLiteral("max"))))
        return fail(QStringLiteral("invalid_number_representation"), prefix + QStringLiteral(".max"));
      ++given;
    }
    if (hasMin && hasMax &&
        !(co.value(QStringLiteral("min")).toDouble() < co.value(QStringLiteral("max")).toDouble()))
      return fail(QStringLiteral("invalid_scale_range"), prefix + QStringLiteral(".min"));
    if (hasLog) {
      if (!co.value(QStringLiteral("log_scale")).isBool())
        return fail(QStringLiteral("invalid_boolean_representation"),
                    prefix + QStringLiteral(".log_scale"));
      if (co.value(QStringLiteral("log_scale")).toBool() && hasMin &&
          !(co.value(QStringLiteral("min")).toDouble() > 0.0))
        return fail(QStringLiteral("invalid_log_scale_range"), prefix + QStringLiteral(".min"));
      ++given;
    }
    if (co.contains(QStringLiteral("color"))) {
      if (!isStrictHexColor(co.value(QStringLiteral("color"))))
        return fail(QStringLiteral("invalid_color_hex"), prefix + QStringLiteral(".color"));
      ++given;
    }
    if (given == 0)
      return fail(QStringLiteral("empty_patch"), prefix);
  }
  return {};
}

QString validateSetTracks(const QJsonObject &args, QString *field) {
  const auto fail = [field](const QString &code, const QString &where) {
    if (field)
      *field = where;
    return code;
  };
  const QJsonValue tv = args.value(QStringLiteral("tracks"));
  if (!tv.isArray())
    return fail(QStringLiteral("invalid_argument_type"), QStringLiteral("tracks"));
  const QJsonArray tracks = tv.toArray();
  if (tracks.isEmpty() || tracks.size() > kMaxTrackPatches)
    return fail(QStringLiteral("argument_out_of_range"), QStringLiteral("tracks"));
  QSet<QString> seenTracks;
  QSet<QString> seenCurves;
  QSet<int> seenOrders;
  for (int ti = 0; ti < tracks.size(); ++ti) {
    const QString prefix = QStringLiteral("tracks.%1").arg(ti);
    const QJsonValue item = tracks.at(ti);
    if (!item.isObject())
      return fail(QStringLiteral("invalid_track_patch_shape"), prefix);
    const QJsonObject to = item.toObject();
    static const QStringList kTrackKeys{QStringLiteral("track_ref"), QStringLiteral("width_px"),
                                        QStringLiteral("visible"), QStringLiteral("order"),
                                        QStringLiteral("curves")};
    for (auto it = to.constBegin(); it != to.constEnd(); ++it)
      if (!kTrackKeys.contains(it.key()))
        return fail(QStringLiteral("unsupported_argument"), prefix + QLatin1Char('.') + it.key());
    const QJsonValue tref = to.value(QStringLiteral("track_ref"));
    if (!isHandle(tref, 'x', 't'))
      return fail(QStringLiteral("invalid_track_ref"), prefix + QStringLiteral(".track_ref"));
    if (seenTracks.contains(tref.toString()))
      return fail(QStringLiteral("duplicate_track_ref"), prefix + QStringLiteral(".track_ref"));
    seenTracks.insert(tref.toString());

    int given = 0;
    if (to.contains(QStringLiteral("width_px"))) {
      const QJsonValue w = to.value(QStringLiteral("width_px"));
      if (!strictInteger(w))
        return fail(QStringLiteral("invalid_integer_representation"),
                    prefix + QStringLiteral(".width_px"));
      if (w.toInt() < kMinTrackWidth || w.toInt() > kMaxTrackWidth)
        return fail(QStringLiteral("argument_out_of_range"), prefix + QStringLiteral(".width_px"));
      ++given;
    }
    if (to.contains(QStringLiteral("visible"))) {
      if (!to.value(QStringLiteral("visible")).isBool())
        return fail(QStringLiteral("invalid_boolean_representation"),
                    prefix + QStringLiteral(".visible"));
      ++given;
    }
    if (to.contains(QStringLiteral("order"))) {
      const QJsonValue ord = to.value(QStringLiteral("order"));
      if (!strictInteger(ord))
        return fail(QStringLiteral("invalid_integer_representation"),
                    prefix + QStringLiteral(".order"));
      if (ord.toInt() < 0 || ord.toInt() >= kMaxTracks)
        return fail(QStringLiteral("argument_out_of_range"), prefix + QStringLiteral(".order"));
      if (seenOrders.contains(ord.toInt()))
        return fail(QStringLiteral("duplicate_track_order"), prefix + QStringLiteral(".order"));
      seenOrders.insert(ord.toInt());
      ++given;
    }
    if (to.contains(QStringLiteral("curves"))) {
      const QJsonValue cv = to.value(QStringLiteral("curves"));
      if (!cv.isArray())
        return fail(QStringLiteral("invalid_argument_type"), prefix + QStringLiteral(".curves"));
      const QString cErr = validateTrackCurves(cv.toArray(), ti, seenCurves, field);
      if (!cErr.isEmpty())
        return cErr;
      ++given;
    }
    if (given == 0)
      return fail(QStringLiteral("empty_patch"), prefix);
  }
  return {};
}

QString validateWindowAndDatum(const QString &name, const QJsonObject &args, QString *field) {
  const auto fail = [field](const QString &code, const QString &where) {
    if (field)
      *field = where;
    return code;
  };
  if (name == QLatin1String(kSetDatumTool)) {
    const QJsonValue mode = args.value(QStringLiteral("mode"));
    if (!mode.isString() || !kDatumModes.contains(mode.toString()))
      return fail(QStringLiteral("invalid_parameter_enum"), QStringLiteral("mode"));
    const bool flatten = mode.toString() == QLatin1String("flatten");
    const bool hasRef = args.contains(QStringLiteral("datum_ref"));
    if (flatten && !hasRef)
      return fail(QStringLiteral("missing_required_field"), QStringLiteral("datum_ref"));
    if (!flatten && hasRef)
      return fail(QStringLiteral("unexpected_field"), QStringLiteral("datum_ref"));
    if (hasRef && !isHandle(args.value(QStringLiteral("datum_ref")), 'x', 'd'))
      return fail(QStringLiteral("invalid_datum_ref"), QStringLiteral("datum_ref"));
    return {};
  }
  // kSetWindowTool
  const QJsonValue mode = args.value(QStringLiteral("mode"));
  if (!mode.isString() || !kWindowModes.contains(mode.toString()))
    return fail(QStringLiteral("invalid_parameter_enum"), QStringLiteral("mode"));
  const bool windowMode = mode.toString() == QLatin1String("window");
  const bool hasFrame = args.contains(QStringLiteral("frame_ref"));
  if (windowMode && !hasFrame)
    return fail(QStringLiteral("missing_required_field"), QStringLiteral("frame_ref"));
  if (hasFrame && !isHandle(args.value(QStringLiteral("frame_ref")), 'x', 'f'))
    return fail(QStringLiteral("invalid_frame_ref"), QStringLiteral("frame_ref"));
  const bool hasTop = args.contains(QStringLiteral("display_top"));
  const bool hasBot = args.contains(QStringLiteral("display_bottom"));
  if (windowMode) {
    if (!hasTop)
      return fail(QStringLiteral("missing_required_field"), QStringLiteral("display_top"));
    if (!hasBot)
      return fail(QStringLiteral("missing_required_field"), QStringLiteral("display_bottom"));
    const QJsonValue topV = args.value(QStringLiteral("display_top"));
    const QJsonValue botV = args.value(QStringLiteral("display_bottom"));
    if (!finiteNumber(topV))
      return fail(QStringLiteral("invalid_number_representation"), QStringLiteral("display_top"));
    if (!finiteNumber(botV))
      return fail(QStringLiteral("invalid_number_representation"), QStringLiteral("display_bottom"));
    const double top = topV.toDouble();
    const double bot = botV.toDouble();
    if (std::abs(top) > kMaxDisplayDepthAbs)
      return fail(QStringLiteral("argument_out_of_range"), QStringLiteral("display_top"));
    if (std::abs(bot) > kMaxDisplayDepthAbs)
      return fail(QStringLiteral("argument_out_of_range"), QStringLiteral("display_bottom"));
    if (bot - top < kMinWindowSpanM)
      return fail(QStringLiteral("invalid_window_range"), QStringLiteral("display_bottom"));
  } else {
    if (hasTop)
      return fail(QStringLiteral("unexpected_field"), QStringLiteral("display_top"));
    if (hasBot)
      return fail(QStringLiteral("unexpected_field"), QStringLiteral("display_bottom"));
  }
  const bool hasStart = args.contains(QStringLiteral("start_well_ref"));
  const bool hasEnd = args.contains(QStringLiteral("end_well_ref"));
  if (hasStart != hasEnd)
    return fail(QStringLiteral("missing_required_field"),
                hasStart ? QStringLiteral("end_well_ref") : QStringLiteral("start_well_ref"));
  if (hasStart) {
    if (!isHandle(args.value(QStringLiteral("start_well_ref")), 'x', 'w'))
      return fail(QStringLiteral("invalid_well_ref"), QStringLiteral("start_well_ref"));
    if (!isHandle(args.value(QStringLiteral("end_well_ref")), 'x', 'w'))
      return fail(QStringLiteral("invalid_well_ref"), QStringLiteral("end_well_ref"));
  }
  return {};
}

QString validateReadTools(const QString &name, const QJsonObject &args, QString *field) {
  const auto fail = [field](const QString &code, const QString &where) {
    if (field)
      *field = where;
    return code;
  };
  if (name == QLatin1String(kViewListTool)) {
    if (args.contains(QStringLiteral("page_size"))) {
      const QJsonValue sz = args.value(QStringLiteral("page_size"));
      if (!strictInteger(sz))
        return fail(QStringLiteral("invalid_integer_representation"), QStringLiteral("page_size"));
      if (sz.toInt() < 1 || sz.toInt() > kMaxPageSize)
        return fail(QStringLiteral("argument_out_of_range"), QStringLiteral("page_size"));
    }
    if (args.contains(QStringLiteral("cursor"))) {
      const QJsonValue cur = args.value(QStringLiteral("cursor"));
      if (!cur.isString() || cur.toString().size() > kMaxCursorLength)
        return fail(QStringLiteral("invalid_cursor"), QStringLiteral("cursor"));
    }
    return {};
  }
  if (!isHandle(args.value(QStringLiteral("view_ref")), 'x', 'v'))
    return fail(QStringLiteral("invalid_view_ref"), QStringLiteral("view_ref"));
  if (name == QLatin1String(kViewGetTool)) {
    if (!args.contains(QStringLiteral("section_page"))) {
      for (const char *k : {"page_cursor", "page_size"})
        if (args.contains(QLatin1String(k)))
          return fail(QStringLiteral("unexpected_field"), QLatin1String(k));
      return {};
    }
    const QJsonValue sp = args.value(QStringLiteral("section_page"));
    if (!sp.isString() || !kGetSectionPages.contains(sp.toString()))
      return fail(QStringLiteral("invalid_parameter_enum"), QStringLiteral("section_page"));
    if (args.contains(QStringLiteral("page_cursor"))) {
      const QJsonValue cur = args.value(QStringLiteral("page_cursor"));
      if (!cur.isString() || cur.toString().size() > kMaxCursorLength)
        return fail(QStringLiteral("invalid_cursor"), QStringLiteral("page_cursor"));
    }
    if (args.contains(QStringLiteral("page_size"))) {
      const QJsonValue sz = args.value(QStringLiteral("page_size"));
      if (!strictInteger(sz))
        return fail(QStringLiteral("invalid_integer_representation"), QStringLiteral("page_size"));
      if (sz.toInt() < 1 || sz.toInt() > kMaxGetCandidatesPageSize)
        return fail(QStringLiteral("argument_out_of_range"), QStringLiteral("page_size"));
    }
    return {};
  }
  // kViewInspectTool
  if (!isHandle(args.value(QStringLiteral("content_ref")), 'x', 'c'))
    return fail(QStringLiteral("invalid_content_ref"), QStringLiteral("content_ref"));
  if (!isStateToken(args.value(QStringLiteral("state_token"))))
    return fail(QStringLiteral("invalid_state_token"), QStringLiteral("state_token"));
  const QJsonValue kindV = args.value(QStringLiteral("kind"));
  if (!kindV.isString() || !kInspectKinds.contains(kindV.toString()))
    return fail(QStringLiteral("invalid_parameter_enum"), QStringLiteral("kind"));
  const QString kind = kindV.toString();
  if (args.contains(QStringLiteral("well_ref"))) {
    if (kind == QLatin1String("gap_links"))
      return fail(QStringLiteral("unexpected_field"), QStringLiteral("well_ref"));
    if (!isHandle(args.value(QStringLiteral("well_ref")), 'x', 'w'))
      return fail(QStringLiteral("invalid_well_ref"), QStringLiteral("well_ref"));
  }
  if (args.contains(QStringLiteral("gap_ref"))) {
    if (kind != QLatin1String("gap_links"))
      return fail(QStringLiteral("unexpected_field"), QStringLiteral("gap_ref"));
    if (!isHandle(args.value(QStringLiteral("gap_ref")), 'x', 'g'))
      return fail(QStringLiteral("invalid_gap_ref"), QStringLiteral("gap_ref"));
  }
  if (args.contains(QStringLiteral("track_ref"))) {
    if (kind != QLatin1String("curve_availability"))
      return fail(QStringLiteral("unexpected_field"), QStringLiteral("track_ref"));
    if (!isHandle(args.value(QStringLiteral("track_ref")), 'x', 't'))
      return fail(QStringLiteral("invalid_track_ref"), QStringLiteral("track_ref"));
  }
  if (args.contains(QStringLiteral("include_loaded_tops"))) {
    if (kind != QLatin1String("effective_tops"))
      return fail(QStringLiteral("unexpected_field"), QStringLiteral("include_loaded_tops"));
    if (!args.value(QStringLiteral("include_loaded_tops")).isBool())
      return fail(QStringLiteral("invalid_boolean_representation"),
                  QStringLiteral("include_loaded_tops"));
  }
  if (args.contains(QStringLiteral("page_size"))) {
    const QJsonValue sz = args.value(QStringLiteral("page_size"));
    if (!strictInteger(sz))
      return fail(QStringLiteral("invalid_integer_representation"), QStringLiteral("page_size"));
    if (sz.toInt() < 1 || sz.toInt() > kMaxInspectPageSize)
      return fail(QStringLiteral("argument_out_of_range"), QStringLiteral("page_size"));
  }
  if (args.contains(QStringLiteral("cursor"))) {
    const QJsonValue cur = args.value(QStringLiteral("cursor"));
    if (!cur.isString() || cur.toString().size() > kMaxCursorLength)
      return fail(QStringLiteral("invalid_cursor"), QStringLiteral("cursor"));
  }
  return {};
}

} // namespace

bool isWellSectionDisplayTool(const QString &name) {
  return name == QLatin1String(kViewListTool) || name == QLatin1String(kViewGetTool) ||
         name == QLatin1String(kViewInspectTool) || name == QLatin1String(kSetLayoutTool) ||
         name == QLatin1String(kSetTracksTool) || name == QLatin1String(kSetDatumTool) ||
         name == QLatin1String(kSetWindowTool) || name == QLatin1String(kClearOverridesTool);
}

bool isWellSectionDisplayMutationTool(const QString &name) {
  return name == QLatin1String(kSetLayoutTool) || name == QLatin1String(kSetTracksTool) ||
         name == QLatin1String(kSetDatumTool) || name == QLatin1String(kSetWindowTool) ||
         name == QLatin1String(kClearOverridesTool);
}

QString validateWellSectionDisplayArguments(const QString &name, const QJsonObject &args,
                                            QString *field) {
  if (field)
    field->clear();
  const auto fail = [field](const QString &code, const QString &where) {
    if (field)
      *field = where;
    return code;
  };
  const auto onlyKeys = [&fail](const QJsonObject &object, const QStringList &allowed) {
    for (auto it = object.constBegin(); it != object.constEnd(); ++it)
      if (!allowed.contains(it.key()))
        return fail(QStringLiteral("unsupported_argument"), it.key());
    return QString();
  };

  if (name == QLatin1String(kViewListTool)) {
    const QString u = onlyKeys(args, {QStringLiteral("page_size"), QStringLiteral("cursor")});
    return u.isEmpty() ? validateReadTools(name, args, field) : u;
  }
  if (name == QLatin1String(kViewGetTool)) {
    const QString u = onlyKeys(args, {QStringLiteral("view_ref"), QStringLiteral("section_page"),
                                      QStringLiteral("page_cursor"), QStringLiteral("page_size")});
    return u.isEmpty() ? validateReadTools(name, args, field) : u;
  }
  if (name == QLatin1String(kViewInspectTool)) {
    const QString u = onlyKeys(
        args, {QStringLiteral("view_ref"), QStringLiteral("content_ref"),
               QStringLiteral("state_token"), QStringLiteral("kind"), QStringLiteral("well_ref"),
               QStringLiteral("gap_ref"), QStringLiteral("track_ref"),
               QStringLiteral("include_loaded_tops"), QStringLiteral("page_size"),
               QStringLiteral("cursor")});
    return u.isEmpty() ? validateReadTools(name, args, field) : u;
  }

  static const QStringList kRefKeys{QStringLiteral("view_ref"), QStringLiteral("content_ref"),
                                    QStringLiteral("state_token")};
  if (name == QLatin1String(kSetLayoutTool)) {
    const QString u = onlyKeys(args, kRefKeys + QStringList{QStringLiteral("theme_id"),
                                                            QStringLiteral("spacing_mode"),
                                                            QStringLiteral("gap_px")});
    if (!u.isEmpty())
      return u;
  } else if (name == QLatin1String(kSetTracksTool)) {
    const QString u = onlyKeys(args, kRefKeys + QStringList{QStringLiteral("tracks")});
    if (!u.isEmpty())
      return u;
  } else if (name == QLatin1String(kSetDatumTool)) {
    const QString u =
        onlyKeys(args, kRefKeys + QStringList{QStringLiteral("mode"), QStringLiteral("datum_ref")});
    if (!u.isEmpty())
      return u;
  } else if (name == QLatin1String(kSetWindowTool)) {
    const QString u = onlyKeys(
        args, kRefKeys + QStringList{QStringLiteral("mode"), QStringLiteral("frame_ref"),
                                     QStringLiteral("display_top"), QStringLiteral("display_bottom"),
                                     QStringLiteral("start_well_ref"), QStringLiteral("end_well_ref")});
    if (!u.isEmpty())
      return u;
  } else if (name == QLatin1String(kClearOverridesTool)) {
    const QString u = onlyKeys(args, kRefKeys + QStringList{QStringLiteral("groups")});
    if (!u.isEmpty())
      return u;
  } else {
    return QStringLiteral("tool_not_found");
  }

  if (!isHandle(args.value(QStringLiteral("view_ref")), 'x', 'v'))
    return fail(QStringLiteral("invalid_view_ref"), QStringLiteral("view_ref"));
  if (!isHandle(args.value(QStringLiteral("content_ref")), 'x', 'c'))
    return fail(QStringLiteral("invalid_content_ref"), QStringLiteral("content_ref"));
  if (!isStateToken(args.value(QStringLiteral("state_token"))))
    return fail(QStringLiteral("invalid_state_token"), QStringLiteral("state_token"));

  if (name == QLatin1String(kSetLayoutTool)) {
    int given = 0;
    if (args.contains(QStringLiteral("theme_id"))) {
      const QJsonValue v = args.value(QStringLiteral("theme_id"));
      if (!v.isString() || !kThemeIds.contains(v.toString()))
        return fail(QStringLiteral("invalid_parameter_enum"), QStringLiteral("theme_id"));
      ++given;
    }
    if (args.contains(QStringLiteral("spacing_mode"))) {
      const QJsonValue v = args.value(QStringLiteral("spacing_mode"));
      if (!v.isString() || !kSpacingModes.contains(v.toString()))
        return fail(QStringLiteral("invalid_parameter_enum"), QStringLiteral("spacing_mode"));
      ++given;
    }
    if (args.contains(QStringLiteral("gap_px"))) {
      const QJsonValue v = args.value(QStringLiteral("gap_px"));
      if (!finiteNumber(v))
        return fail(QStringLiteral("invalid_number_representation"), QStringLiteral("gap_px"));
      if (v.toDouble() < kMinGapPx || v.toDouble() > kMaxGapPx)
        return fail(QStringLiteral("argument_out_of_range"), QStringLiteral("gap_px"));
      ++given;
    }
    return given == 0 ? fail(QStringLiteral("empty_patch"), QStringLiteral("theme_id"))
                      : QString();
  }
  if (name == QLatin1String(kSetTracksTool))
    return validateSetTracks(args, field);
  if (name == QLatin1String(kSetDatumTool) || name == QLatin1String(kSetWindowTool))
    return validateWindowAndDatum(name, args, field);

  // kClearOverridesTool
  if (!args.contains(QStringLiteral("groups")))
    return {};
  const QJsonValue gv = args.value(QStringLiteral("groups"));
  if (!gv.isArray())
    return fail(QStringLiteral("invalid_argument_type"), QStringLiteral("groups"));
  const QJsonArray arr = gv.toArray();
  if (arr.isEmpty() || arr.size() > kMaxClearGroups)
    return fail(QStringLiteral("argument_out_of_range"), QStringLiteral("groups"));
  QSet<QString> seen;
  for (int i = 0; i < arr.size(); ++i) {
    const QJsonValue item = arr.at(i);
    const QString path = QStringLiteral("groups.%1").arg(i);
    if (!item.isString() || !kClearGroups.contains(item.toString()))
      return fail(QStringLiteral("invalid_parameter_enum"), path);
    if (seen.contains(item.toString()))
      return fail(QStringLiteral("duplicate_clear_group"), path);
    seen.insert(item.toString());
  }
  return {};
}

QJsonObject wellSectionDisplayToolSchema(const AiToolSpec &spec) {
  QJsonObject props;
  QJsonArray req;
  for (const AiToolParamSpec &p : spec.parameters) {
    props.insert(p.name, p.toJsonSchema());
    if (p.required)
      req.append(p.name);
  }
  if (spec.name == QLatin1String(kSetTracksTool)) {
    const QJsonObject curveItem = objectSchema(
        {{QStringLiteral("curve_ref"), typeSchema("string")},
         {QStringLiteral("min"), typeSchema("number")},
         {QStringLiteral("max"), typeSchema("number")},
         {QStringLiteral("log_scale"), typeSchema("boolean")},
         {QStringLiteral("color"), typeSchema("string")}},
        {QStringLiteral("curve_ref")});
    const QJsonObject trackItem = objectSchema(
        {{QStringLiteral("track_ref"), typeSchema("string")},
         {QStringLiteral("width_px"),
          QJsonObject{{QStringLiteral("type"), QStringLiteral("integer")},
                      {QStringLiteral("minimum"), kMinTrackWidth},
                      {QStringLiteral("maximum"), kMaxTrackWidth}}},
         {QStringLiteral("visible"), typeSchema("boolean")},
         {QStringLiteral("order"),
          QJsonObject{{QStringLiteral("type"), QStringLiteral("integer")},
                      {QStringLiteral("minimum"), 0},
                      {QStringLiteral("maximum"), kMaxTracks - 1}}},
         {QStringLiteral("curves"), arrayOf(curveItem, 1, kMaxCurvesPerTrack)}},
        {QStringLiteral("track_ref")});
    props.insert(QStringLiteral("tracks"), arrayOf(trackItem, 1, kMaxTrackPatches));
  } else if (spec.name == QLatin1String(kClearOverridesTool)) {
    props.insert(QStringLiteral("groups"), arrayOf(enumSchema(kClearGroups), 1, kMaxClearGroups));
  }
  return objectSchema(props, req);
}

} // namespace paleo::agent::wellsectiondisplay

void appendAgentWellSectionDisplayTools(QVector<AiToolSpec> &specs) {
  using namespace paleo::agent::wellsectiondisplay;

  AiToolSpec list;
  list.name = QLatin1String(kViewListTool);
  list.title = QObject::tr("列出已加载连井图件");
  list.description = QObject::tr(
      "只读列举主连井面板及状态（ready/busy/empty/hidden），签发临时 view_ref。"
      "不打开窗口、不选井、不读取文件、不登记栅状子图。");
  list.effects = paleo::host::Read;
  list.parameters = {
      boundedParameter(QStringLiteral("page_size"), QStringLiteral("integer"),
                       QObject::tr("每页视图数（1–%1）").arg(kMaxPageSize), false, 1,
                       kMaxPageSize),
      {QStringLiteral("cursor"), QStringLiteral("string"), QObject::tr("下一页游标"), false},
  };
  list.resultSchemaJson = resultSchema(
      {{QStringLiteral("views"), arrayOf(typeSchema("object"))},
       {QStringLiteral("next_cursor"), typeSchema("string")},
       {QStringLiteral("has_more"), typeSchema("boolean")}},
      {QStringLiteral("views")});

  AiToolSpec get;
  get.name = QLatin1String(kViewGetTool);
  get.title = QObject::tr("读取连井图件状态");
  get.description = QObject::tr(
      "只读获取当前已接管主连井图件的 content_ref、state_token、frame_ref、井序、"
      "轨道与曲线句柄、基准面、布局、实际视窗及可分页候选。不触发取数或图片解码。");
  get.effects = paleo::host::Read;
  get.parameters = {
      {QStringLiteral("view_ref"), QStringLiteral("string"), viewRefDesc(), true},
      {QStringLiteral("section_page"), QStringLiteral("string"),
       QObject::tr("分页候选种类：wells/tracks/datum_candidates/gaps"), false,
       kGetSectionPages},
      {QStringLiteral("page_cursor"), QStringLiteral("string"), QObject::tr("分页游标"), false},
      boundedParameter(QStringLiteral("page_size"), QStringLiteral("integer"),
                       QObject::tr("每页条数（1–%1）").arg(kMaxGetCandidatesPageSize), false, 1,
                       kMaxGetCandidatesPageSize),
  };
  get.resultSchemaJson = resultSchema(
      {{QStringLiteral("state_token"), typeSchema("string")},
       {QStringLiteral("view"), typeSchema("object")}},
      {QStringLiteral("state_token"), QStringLiteral("view")});

  AiToolSpec inspect;
  inspect.name = QLatin1String(kViewInspectTool);
  inspect.title = QObject::tr("检查连井图件结构化事实");
  inspect.description = QObject::tr(
      "有界只读检查当前绘制状态：effective_tops=有效层顶及场景坐标与来源种类，"
      "gap_links=井间有效连线与改接状态，curve_availability=已载曲线元数据摘要。"
      "严格区分原始分层与地震对比替换层顶，无测斜不伪造 TVD。");
  inspect.effects = paleo::host::Read;
  inspect.parameters = {
      {QStringLiteral("view_ref"), QStringLiteral("string"), viewRefDesc(), true},
      {QStringLiteral("content_ref"), QStringLiteral("string"), contentRefDesc(), true},
      {QStringLiteral("state_token"), QStringLiteral("string"), stateTokenDesc(), true},
      {QStringLiteral("kind"), QStringLiteral("string"),
       QObject::tr("检查类别：effective_tops/gap_links/curve_availability"), true, kInspectKinds},
      {QStringLiteral("well_ref"), QStringLiteral("string"),
       QObject::tr("限定单井句柄（effective_tops/curve_availability 可选）"), false},
      {QStringLiteral("gap_ref"), QStringLiteral("string"),
       QObject::tr("限定井间缝句柄（gap_links 可选）"), false},
      {QStringLiteral("track_ref"), QStringLiteral("string"),
       QObject::tr("限定轨道句柄（curve_availability 可选）"), false},
      {QStringLiteral("include_loaded_tops"), QStringLiteral("boolean"),
       QObject::tr("effective_tops 是否附带原始加载分层计数与摘要"), false},
      boundedParameter(QStringLiteral("page_size"), QStringLiteral("integer"),
                       QObject::tr("每页条目（1–%1）").arg(kMaxInspectPageSize), false, 1,
                       kMaxInspectPageSize),
      {QStringLiteral("cursor"), QStringLiteral("string"), QObject::tr("下一页游标"), false},
  };
  inspect.resultSchemaJson = resultSchema(
      {{QStringLiteral("kind"), enumSchema(kInspectKinds)},
       {QStringLiteral("items"), arrayOf(typeSchema("object"))},
       {QStringLiteral("has_more"), typeSchema("boolean")},
       {QStringLiteral("next_cursor"), typeSchema("string")},
       {QStringLiteral("state_token"), typeSchema("string")}},
      {QStringLiteral("kind"), QStringLiteral("items"), QStringLiteral("state_token")});

  AiToolSpec layout;
  layout.name = QLatin1String(kSetLayoutTool);
  layout.title = QObject::tr("调整连井图件布局与主题");
  layout.description = QObject::tr(
      "临时调整纸面主题（classic/colored/print）、井距模式（equal/proportional）"
      "与平均缝宽（48–600 px；开地震 ≥140）。不重排井序，不重新取数，不写入持久偏好。");
  layout.effects = paleo::host::Read | paleo::host::Presentation;
  layout.parameters = {
      {QStringLiteral("view_ref"), QStringLiteral("string"), viewRefDesc(), true},
      {QStringLiteral("content_ref"), QStringLiteral("string"), contentRefDesc(), true},
      {QStringLiteral("state_token"), QStringLiteral("string"), stateTokenDesc(), true},
      {QStringLiteral("theme_id"), QStringLiteral("string"),
       QObject::tr("纸面主题预设"), false, kThemeIds},
      {QStringLiteral("spacing_mode"), QStringLiteral("string"),
       QObject::tr("井距模式：equal=等距，proportional=坐标比例（仅显示比例）"), false,
       kSpacingModes},
      boundedParameter(QStringLiteral("gap_px"), QStringLiteral("number"),
                       QObject::tr("平均缝宽（px，%1–%2）").arg(kMinGapPx).arg(kMaxGapPx), false,
                       kMinGapPx, kMaxGapPx),
  };
  layout.resultSchemaJson = resultSchema(
      {{QStringLiteral("status"), typeSchema("string")},
       {QStringLiteral("changed"), arrayOf(typeSchema("string"))},
       {QStringLiteral("readback"), typeSchema("object")},
       {QStringLiteral("warnings"), arrayOf(typeSchema("string"))},
       {QStringLiteral("state_token"), typeSchema("string")}},
      {QStringLiteral("status"), QStringLiteral("state_token")});

  AiToolSpec tracks;
  tracks.name = QLatin1String(kSetTracksTool);
  tracks.title = QObject::tr("调整连井既有轨道显示");
  tracks.description = QObject::tr(
      "对已登记轨道/曲线句柄做临时显示投影：道宽（24–200 px）、临时显隐、道序、"
      "曲线量程（min<max）、对数刻度（min>0）与颜色（#RRGGBB）。保持原数据依赖，"
      "不增删轨道或触发取数；活动图片道期间拒绝变更。");
  tracks.effects = paleo::host::Read | paleo::host::Presentation;
  tracks.parameters = {
      {QStringLiteral("view_ref"), QStringLiteral("string"), viewRefDesc(), true},
      {QStringLiteral("content_ref"), QStringLiteral("string"), contentRefDesc(), true},
      {QStringLiteral("state_token"), QStringLiteral("string"), stateTokenDesc(), true},
      {QStringLiteral("tracks"), QStringLiteral("array"),
       QObject::tr("轨道显示补丁列表（1–%1 条）").arg(kMaxTrackPatches), true},
  };
  tracks.resultSchemaJson = resultSchema(
      {{QStringLiteral("status"), typeSchema("string")},
       {QStringLiteral("changed"), arrayOf(typeSchema("string"))},
       {QStringLiteral("readback"), typeSchema("object")},
       {QStringLiteral("warnings"), arrayOf(typeSchema("string"))},
       {QStringLiteral("state_token"), typeSchema("string")}},
      {QStringLiteral("status"), QStringLiteral("state_token")});

  AiToolSpec datum;
  datum.name = QLatin1String(kSetDatumTool);
  datum.title = QObject::tr("调整连井图件基准面");
  datum.description = QObject::tr(
      "在当前 MD/TVD 深度域内临时切换 depth/elevation/flatten，不切换深度域或改写"
      "源深度。elevation 检查各井有限 KB（0 合法）；flatten 仅接受有效 datum_ref，"
      "缺顶或同名多顶在提交前拒绝。");
  datum.effects = paleo::host::Read | paleo::host::Presentation;
  datum.parameters = {
      {QStringLiteral("view_ref"), QStringLiteral("string"), viewRefDesc(), true},
      {QStringLiteral("content_ref"), QStringLiteral("string"), contentRefDesc(), true},
      {QStringLiteral("state_token"), QStringLiteral("string"), stateTokenDesc(), true},
      {QStringLiteral("mode"), QStringLiteral("string"),
       QObject::tr("基准面模式：depth/elevation/flatten"), true, kDatumModes},
      {QStringLiteral("datum_ref"), QStringLiteral("string"),
       QObject::tr("拉平候选句柄（mode=flatten 时必填，取自 datum_candidates）"), false},
  };
  datum.resultSchemaJson = resultSchema(
      {{QStringLiteral("status"), typeSchema("string")},
       {QStringLiteral("readback"), typeSchema("object")},
       {QStringLiteral("frame_ref"), typeSchema("string")},
       {QStringLiteral("warnings"), arrayOf(typeSchema("string"))},
       {QStringLiteral("state_token"), typeSchema("string")}},
      {QStringLiteral("status"), QStringLiteral("state_token")});

  AiToolSpec window;
  window.name = QLatin1String(kSetWindowTool);
  window.title = QObject::tr("调整连井图件显示视窗");
  window.description = QObject::tr(
      "调整连井视窗：fit=原生适应窗口，window=带当前 frame_ref 的显示深度区间 [m]；"
      "可选 start_well_ref/end_well_ref 限定当前井序中的连续井范围并水平滚动。"
      "改基准面后旧 frame_ref 失效。");
  window.effects = paleo::host::Read | paleo::host::Presentation;
  window.parameters = {
      {QStringLiteral("view_ref"), QStringLiteral("string"), viewRefDesc(), true},
      {QStringLiteral("content_ref"), QStringLiteral("string"), contentRefDesc(), true},
      {QStringLiteral("state_token"), QStringLiteral("string"), stateTokenDesc(), true},
      {QStringLiteral("mode"), QStringLiteral("string"),
       QObject::tr("fit=适应窗口；window=显式显示深度区间"), true, kWindowModes},
      {QStringLiteral("frame_ref"), QStringLiteral("string"),
       QObject::tr("显示坐标框架句柄（window 模式必填）"), false},
      {QStringLiteral("display_top"), QStringLiteral("number"),
       QObject::tr("显示深度顶界（m，window 模式必填）"), false},
      {QStringLiteral("display_bottom"), QStringLiteral("number"),
       QObject::tr("显示深度底界（m，须大于 display_top）"), false},
      {QStringLiteral("start_well_ref"), QStringLiteral("string"),
       QObject::tr("连续井区间起始井句柄（须与 end_well_ref 成对提供）"), false},
      {QStringLiteral("end_well_ref"), QStringLiteral("string"),
       QObject::tr("连续井区间结束井句柄（须与 start_well_ref 成对提供）"), false},
  };
  window.resultSchemaJson = resultSchema(
      {{QStringLiteral("status"), typeSchema("string")},
       {QStringLiteral("requested"), typeSchema("object")},
       {QStringLiteral("actual"), typeSchema("object")},
       {QStringLiteral("clamped"), typeSchema("boolean")},
       {QStringLiteral("clamp_reason"), typeSchema("string")},
       {QStringLiteral("viewport_ready"), typeSchema("boolean")},
       {QStringLiteral("warnings"), arrayOf(typeSchema("string"))},
       {QStringLiteral("state_token"), typeSchema("string")}},
      {QStringLiteral("status"), QStringLiteral("state_token")});

  AiToolSpec clear;
  clear.name = QLatin1String(kClearOverridesTool);
  clear.title = QObject::tr("清除连井图件临时显示覆盖");
  clear.description = QObject::tr(
      "按组清除当前连井图件中仍归助手所有的临时显示覆盖，归还用户基底；"
      "已被用户在原生界面接管的组保持用户值。幂等返回 restored/taken_over 与新 state_token。");
  clear.effects = paleo::host::Read | paleo::host::Presentation;
  clear.parameters = {
      {QStringLiteral("view_ref"), QStringLiteral("string"), viewRefDesc(), true},
      {QStringLiteral("content_ref"), QStringLiteral("string"), contentRefDesc(), true},
      {QStringLiteral("state_token"), QStringLiteral("string"), stateTokenDesc(), true},
      {QStringLiteral("groups"), QStringLiteral("array"),
       QObject::tr("可选清除组列表：theme/spacing/gap/tracks/datum/window（省略=全部）"), false},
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
  specs.append(inspect);
  specs.append(layout);
  specs.append(tracks);
  specs.append(datum);
  specs.append(window);
  specs.append(clear);
}
