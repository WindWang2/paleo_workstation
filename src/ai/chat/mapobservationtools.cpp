// 层：功能
#include "mapobservationtools.h"
#include "domaintools.h"
#include "services/mapobservationcontract.h"

#include <QJsonArray>
#include <QSet>
#include <cmath>

namespace paleo::agent::mapobs {
namespace {

QJsonObject propString(const QString &desc, int minLen, int maxLen,
                       const QStringList &enumVals = {}) {
  QJsonObject o{{"type", QStringLiteral("string")},
                {"description", desc},
                {"minLength", minLen},
                {"maxLength", maxLen}};
  if (!enumVals.isEmpty()) {
    QJsonArray arr;
    for (const QString &v : enumVals) arr.append(v);
    o.insert(QStringLiteral("enum"), arr);
  }
  return o;
}

QJsonObject propInt(const QString &desc, int minVal, int maxVal) {
  return QJsonObject{{"type", QStringLiteral("integer")},
                     {"description", desc},
                     {"minimum", minVal},
                     {"maximum", maxVal}};
}

QJsonObject schemaForObservationSchema() {
  QJsonObject props;
  props.insert(QStringLiteral("layer_id"),
               propString(QObject::tr("受管图层 ID（LayerManifest 声明的 layer_id）"),
                          1, kMaxLayerIdLength));
  props.insert(QStringLiteral("kind"),
               propString(QObject::tr("可选图层种类断言：auto / vector / raster"),
                          1, 16, {QStringLiteral("auto"), QStringLiteral("vector"), QStringLiteral("raster")}));
  props.insert(QStringLiteral("page"), propInt(QObject::tr("字段或波段页码（从 1 开始）"), 1, kMaxSchemaPage));
  props.insert(QStringLiteral("page_size"), propInt(QObject::tr("每页字段或波段数量上限"), 1, kMaxSchemaPageSize));
  props.insert(QStringLiteral("observation_token"),
               propString(QObject::tr("可选观测状态令牌，用于校验未发生变更"), 1, kMaxTokenLength));
  return QJsonObject{{"type", QStringLiteral("object")},
                     {"additionalProperties", false},
                     {"required", QJsonArray{QStringLiteral("layer_id")}},
                     {"properties", props}};
}

QJsonObject identifyPointSchema() {
  return QJsonObject{{"type", QStringLiteral("object")},
                     {"additionalProperties", false},
                     {"required", QJsonArray{QStringLiteral("x"), QStringLiteral("y")}},
                     {"properties", QJsonObject{{"x", QJsonObject{{"type", QStringLiteral("number")}}},
                                                {"y", QJsonObject{{"type", QStringLiteral("number")}}}}}};
}

QJsonObject identifyBboxSchema() {
  return QJsonObject{{"type", QStringLiteral("object")},
                     {"additionalProperties", false},
                     {"required", QJsonArray{QStringLiteral("xmin"), QStringLiteral("ymin"),
                                             QStringLiteral("xmax"), QStringLiteral("ymax")}},
                     {"properties", QJsonObject{{"xmin", QJsonObject{{"type", QStringLiteral("number")}}},
                                                {"ymin", QJsonObject{{"type", QStringLiteral("number")}}},
                                                {"xmax", QJsonObject{{"type", QStringLiteral("number")}}},
                                                {"ymax", QJsonObject{{"type", QStringLiteral("number")}}}}}};
}

QJsonObject identifyPolygonSchema() {
  QJsonObject vertex{{"type", QStringLiteral("array")},
                     {"minItems", 2},
                     {"maxItems", 2},
                     {"items", QJsonObject{{"type", QStringLiteral("number")}}}};
  return QJsonObject{{"type", QStringLiteral("array")},
                     {"minItems", 3},
                     {"maxItems", kMaxPolygonVertices},
                     {"items", vertex}};
}

QJsonObject schemaForIdentifyFeatures() {
  QJsonObject props;
  props.insert(QStringLiteral("layer_id"), propString(QObject::tr("受管矢量图层 ID"), 1, kMaxLayerIdLength));
  props.insert(QStringLiteral("mode"),
               propString(QObject::tr("空间查询模式：point / bbox / polygon / current_viewport"),
                          1, 32,
                          {QStringLiteral("point"), QStringLiteral("bbox"),
                           QStringLiteral("polygon"), QStringLiteral("current_viewport")}));
  props.insert(QStringLiteral("point"), identifyPointSchema());
  props.insert(QStringLiteral("tolerance_meters"),
               QJsonObject{{"type", QStringLiteral("number")},
                           {"minimum", 0.0},
                           {"maximum", kMaxPointToleranceMeters}});
  props.insert(QStringLiteral("bbox"), identifyBboxSchema());
  props.insert(QStringLiteral("polygon"), identifyPolygonSchema());
  props.insert(QStringLiteral("crs"), propString(QObject::tr("显式查询坐标参考系（如 EPSG:32650；current_viewport 禁传）"), 1, kMaxCrsLength));
  props.insert(QStringLiteral("fields"),
               QJsonObject{{"type", QStringLiteral("array")},
                           {"maxItems", kMaxSelectedFields},
                           {"items", QJsonObject{{"type", QStringLiteral("string")},
                                                 {"minLength", 1},
                                                 {"maxLength", kMaxFieldNameLength}}}});
  props.insert(QStringLiteral("include_geometry"), QJsonObject{{"type", QStringLiteral("boolean")}});
  props.insert(QStringLiteral("limit"), propInt(QObject::tr("返回图斑数量上限"), 1, kMaxIdentifyLimit));
  props.insert(QStringLiteral("offset"), propInt(QObject::tr("分页偏移"), 0, kMaxIdentifyOffset));
  props.insert(QStringLiteral("observation_token"), propString(QObject::tr("可选观测状态令牌"), 1, kMaxTokenLength));
  return QJsonObject{{"type", QStringLiteral("object")},
                     {"additionalProperties", false},
                     {"required", QJsonArray{QStringLiteral("layer_id"), QStringLiteral("mode")}},
                     {"properties", props}};
}

QJsonObject schemaForFeatureGet() {
  QJsonObject props;
  props.insert(QStringLiteral("layer_id"), propString(QObject::tr("受管矢量图层 ID"), 1, kMaxLayerIdLength));
  props.insert(QStringLiteral("feature_uid"), propString(QObject::tr("稳定业务图斑 ID（paleo_feature_uid，不收 FID）"), 1, kMaxFeatureUidLength));
  props.insert(QStringLiteral("fields"),
               QJsonObject{{"type", QStringLiteral("array")},
                           {"maxItems", kMaxSelectedFields},
                           {"items", QJsonObject{{"type", QStringLiteral("string")},
                                                 {"minLength", 1},
                                                 {"maxLength", kMaxFieldNameLength}}}});
  props.insert(QStringLiteral("include_geometry"), QJsonObject{{"type", QStringLiteral("boolean")}});
  props.insert(QStringLiteral("max_geometry_vertices"),
               propInt(QObject::tr("返回几何顶点数上限"), 1, kMaxFeatureGetGeometryVertices));
  props.insert(QStringLiteral("output_crs"), propString(QObject::tr("可选输出 CRS（缺省使用图层自身 CRS）"), 1, kMaxCrsLength));
  props.insert(QStringLiteral("observation_token"), propString(QObject::tr("可选观测状态令牌"), 1, kMaxTokenLength));
  return QJsonObject{{"type", QStringLiteral("object")},
                     {"additionalProperties", false},
                     {"required", QJsonArray{QStringLiteral("layer_id"), QStringLiteral("feature_uid")}},
                     {"properties", props}};
}

QJsonObject schemaForSampleRaster() {
  QJsonObject ptSchema{{"type", QStringLiteral("object")},
                       {"additionalProperties", false},
                       {"required", QJsonArray{QStringLiteral("x"), QStringLiteral("y")}},
                       {"properties", QJsonObject{{"x", QJsonObject{{"type", QStringLiteral("number")}}},
                                                  {"y", QJsonObject{{"type", QStringLiteral("number")}}},
                                                  {"id", propString(QObject::tr("可选采样点标识"), 1, kMaxPointIdLength)}}}};
  QJsonObject props;
  props.insert(QStringLiteral("layer_id"), propString(QObject::tr("受管栅格图层 ID"), 1, kMaxLayerIdLength));
  props.insert(QStringLiteral("bands"),
               QJsonObject{{"type", QStringLiteral("array")},
                           {"minItems", 1},
                           {"maxItems", kMaxSampleBands},
                           {"items", propInt(QObject::tr("1-based 波段编号"), 1, kMaxBandNumber)}});
  props.insert(QStringLiteral("points"),
               QJsonObject{{"type", QStringLiteral("array")},
                           {"minItems", 1},
                           {"maxItems", kMaxSamplePoints},
                           {"items", ptSchema}});
  props.insert(QStringLiteral("crs"), propString(QObject::tr("采样点显式 CRS（如 EPSG:32650）"), 1, kMaxCrsLength));
  props.insert(QStringLiteral("method"),
               propString(QObject::tr("采样方法（首版仅支持 nearest）"), 1, 32, {QStringLiteral("nearest")}));
  props.insert(QStringLiteral("observation_token"), propString(QObject::tr("可选观测状态令牌"), 1, kMaxTokenLength));
  return QJsonObject{{"type", QStringLiteral("object")},
                     {"additionalProperties", false},
                     {"required", QJsonArray{QStringLiteral("layer_id"), QStringLiteral("bands"),
                                             QStringLiteral("points"), QStringLiteral("crs")}},
                     {"properties", props}};
}

QString failField(QString *field, const QString &name, const QString &code) {
  if (field) *field = name;
  return code;
}

bool validBoundedString(const QJsonValue &v, int maxLen) {
  if (!v.isString()) return false;
  const QString s = v.toString();
  if (s.trimmed().isEmpty() || s.size() > maxLen) return false;
  return !s.contains(QChar(u'\0'));
}

bool validStrictInt(const QJsonValue &v, int minVal, int maxVal, int *out = nullptr) {
  if (!v.isDouble()) return false;
  const double d = v.toDouble();
  if (!std::isfinite(d) || std::trunc(d) != d) return false;
  if (d < static_cast<double>(minVal) || d > static_cast<double>(maxVal)) return false;
  if (out) *out = static_cast<int>(d);
  return true;
}

bool validFiniteNum(const QJsonValue &v, double *out = nullptr) {
  if (!v.isDouble()) return false;
  const double d = v.toDouble();
  if (!std::isfinite(d)) return false;
  if (out) *out = d;
  return true;
}

QString checkAllowedKeys(const QJsonObject &obj, const QSet<QString> &allowed, QString *field) {
  for (auto it = obj.constBegin(); it != obj.constEnd(); ++it) {
    if (!allowed.contains(it.key()))
      return failField(field, it.key(), QStringLiteral("unknown_parameter"));
  }
  return QString();
}

QString checkFieldsArray(const QJsonValue &val, QString *field) {
  if (!val.isArray()) return failField(field, QStringLiteral("fields"), QStringLiteral("invalid_parameter_type"));
  const QJsonArray arr = val.toArray();
  if (arr.size() > kMaxSelectedFields)
    return failField(field, QStringLiteral("fields"), QStringLiteral("parameter_out_of_range"));
  for (const QJsonValue &elem : arr) {
    if (!validBoundedString(elem, kMaxFieldNameLength))
      return failField(field, QStringLiteral("fields"), QStringLiteral("invalid_parameter_value"));
  }
  return QString();
}

QString validateIdentifyGeometry(const QJsonObject &args, QString *field) {
  const QString mode = args.value(QStringLiteral("mode")).toString();
  if (mode != QLatin1String("point") && mode != QLatin1String("bbox") &&
      mode != QLatin1String("polygon") && mode != QLatin1String("current_viewport"))
    return failField(field, QStringLiteral("mode"), QStringLiteral("invalid_parameter_enum"));

  const bool hasPoint = args.contains(QStringLiteral("point"));
  const bool hasTol = args.contains(QStringLiteral("tolerance_meters"));
  const bool hasBbox = args.contains(QStringLiteral("bbox"));
  const bool hasPoly = args.contains(QStringLiteral("polygon"));
  const bool hasCrs = args.contains(QStringLiteral("crs"));

  if (mode == QLatin1String("current_viewport")) {
    if (hasPoint || hasTol || hasBbox || hasPoly || hasCrs)
      return failField(field, hasCrs ? QStringLiteral("crs") : QStringLiteral("mode"),
                       QStringLiteral("conflicting_geometry_arguments"));
    return QString();
  }
  if (!hasCrs || !validBoundedString(args.value(QStringLiteral("crs")), kMaxCrsLength))
    return failField(field, QStringLiteral("crs"),
                     hasCrs ? QStringLiteral("invalid_parameter_value") : QStringLiteral("missing_required_parameter"));

  if (mode == QLatin1String("point")) {
    if (hasBbox || hasPoly || !hasPoint)
      return failField(field, QStringLiteral("point"),
                       hasPoint ? QStringLiteral("conflicting_geometry_arguments")
                                : QStringLiteral("missing_required_parameter"));
    const QJsonValue pv = args.value(QStringLiteral("point"));
    if (!pv.isObject()) return failField(field, QStringLiteral("point"), QStringLiteral("invalid_parameter_type"));
    const QJsonObject p = pv.toObject();
    if (const QString err = checkAllowedKeys(p, {QStringLiteral("x"), QStringLiteral("y")}, field); !err.isEmpty())
      return err;
    if (!validFiniteNum(p.value(QStringLiteral("x"))) || !validFiniteNum(p.value(QStringLiteral("y"))))
      return failField(field, QStringLiteral("point"), QStringLiteral("invalid_parameter_value"));
    if (hasTol) {
      double tol = 0.0;
      if (!validFiniteNum(args.value(QStringLiteral("tolerance_meters")), &tol) ||
          tol < 0.0 || tol > kMaxPointToleranceMeters)
        return failField(field, QStringLiteral("tolerance_meters"), QStringLiteral("parameter_out_of_range"));
    }
    return QString();
  }

  if (mode == QLatin1String("bbox")) {
    if (hasPoint || hasTol || hasPoly || !hasBbox)
      return failField(field, QStringLiteral("bbox"),
                       hasBbox ? QStringLiteral("conflicting_geometry_arguments")
                               : QStringLiteral("missing_required_parameter"));
    const QJsonValue bv = args.value(QStringLiteral("bbox"));
    if (!bv.isObject()) return failField(field, QStringLiteral("bbox"), QStringLiteral("invalid_parameter_type"));
    const QJsonObject b = bv.toObject();
    if (const QString err = checkAllowedKeys(
            b, {QStringLiteral("xmin"), QStringLiteral("ymin"), QStringLiteral("xmax"), QStringLiteral("ymax")}, field);
        !err.isEmpty())
      return err;
    double xmin = 0, ymin = 0, xmax = 0, ymax = 0;
    if (!validFiniteNum(b.value(QStringLiteral("xmin")), &xmin) ||
        !validFiniteNum(b.value(QStringLiteral("ymin")), &ymin) ||
        !validFiniteNum(b.value(QStringLiteral("xmax")), &xmax) ||
        !validFiniteNum(b.value(QStringLiteral("ymax")), &ymax) ||
        xmin > xmax || ymin > ymax)
      return failField(field, QStringLiteral("bbox"), QStringLiteral("invalid_bbox"));
    return QString();
  }

  // polygon
  if (hasPoint || hasTol || hasBbox || !hasPoly)
    return failField(field, QStringLiteral("polygon"),
                     hasPoly ? QStringLiteral("conflicting_geometry_arguments")
                             : QStringLiteral("missing_required_parameter"));
  const QJsonValue polyVal = args.value(QStringLiteral("polygon"));
  if (!polyVal.isArray()) return failField(field, QStringLiteral("polygon"), QStringLiteral("invalid_parameter_type"));
  const QJsonArray ring = polyVal.toArray();
  if (ring.size() < 3 || ring.size() > kMaxPolygonVertices)
    return failField(field, QStringLiteral("polygon"), QStringLiteral("parameter_out_of_range"));
  for (const QJsonValue &ptv : ring) {
    if (!ptv.isArray()) return failField(field, QStringLiteral("polygon"), QStringLiteral("invalid_parameter_type"));
    const QJsonArray pt = ptv.toArray();
    if (pt.size() != 2 || !validFiniteNum(pt[0]) || !validFiniteNum(pt[1]))
      return failField(field, QStringLiteral("polygon"), QStringLiteral("invalid_parameter_value"));
  }
  return QString();
}

QString validateSchemaArgs(const QJsonObject &args, QString *field) {
  static const QSet<QString> kKeys{
      QStringLiteral("layer_id"), QStringLiteral("kind"), QStringLiteral("page"),
      QStringLiteral("page_size"), QStringLiteral("observation_token")};
  if (const QString err = checkAllowedKeys(args, kKeys, field); !err.isEmpty()) return err;
  if (!validBoundedString(args.value(QStringLiteral("layer_id")), kMaxLayerIdLength))
    return failField(field, QStringLiteral("layer_id"), QStringLiteral("invalid_parameter_value"));
  if (args.contains(QStringLiteral("kind"))) {
    const QString k = args.value(QStringLiteral("kind")).toString();
    if (k != QLatin1String("auto") && k != QLatin1String("vector") && k != QLatin1String("raster"))
      return failField(field, QStringLiteral("kind"), QStringLiteral("invalid_parameter_enum"));
  }
  if (args.contains(QStringLiteral("page")) &&
      !validStrictInt(args.value(QStringLiteral("page")), 1, kMaxSchemaPage))
    return failField(field, QStringLiteral("page"), QStringLiteral("parameter_out_of_range"));
  if (args.contains(QStringLiteral("page_size")) &&
      !validStrictInt(args.value(QStringLiteral("page_size")), 1, kMaxSchemaPageSize))
    return failField(field, QStringLiteral("page_size"), QStringLiteral("parameter_out_of_range"));
  if (args.contains(QStringLiteral("observation_token")) &&
      !validBoundedString(args.value(QStringLiteral("observation_token")), kMaxTokenLength))
    return failField(field, QStringLiteral("observation_token"), QStringLiteral("invalid_parameter_value"));
  return QString();
}

QString validateIdentifyArgs(const QJsonObject &args, QString *field) {
  static const QSet<QString> kKeys{
      QStringLiteral("layer_id"), QStringLiteral("mode"), QStringLiteral("point"),
      QStringLiteral("tolerance_meters"), QStringLiteral("bbox"), QStringLiteral("polygon"),
      QStringLiteral("crs"), QStringLiteral("fields"), QStringLiteral("include_geometry"),
      QStringLiteral("limit"), QStringLiteral("offset"), QStringLiteral("observation_token")};
  if (const QString err = checkAllowedKeys(args, kKeys, field); !err.isEmpty()) return err;
  if (!validBoundedString(args.value(QStringLiteral("layer_id")), kMaxLayerIdLength))
    return failField(field, QStringLiteral("layer_id"), QStringLiteral("invalid_parameter_value"));
  if (const QString err = validateIdentifyGeometry(args, field); !err.isEmpty()) return err;
  if (args.contains(QStringLiteral("fields"))) {
    if (const QString err = checkFieldsArray(args.value(QStringLiteral("fields")), field); !err.isEmpty())
      return err;
  }
  if (args.contains(QStringLiteral("include_geometry")) && !args.value(QStringLiteral("include_geometry")).isBool())
    return failField(field, QStringLiteral("include_geometry"), QStringLiteral("invalid_parameter_type"));
  if (args.contains(QStringLiteral("limit")) &&
      !validStrictInt(args.value(QStringLiteral("limit")), 1, kMaxIdentifyLimit))
    return failField(field, QStringLiteral("limit"), QStringLiteral("parameter_out_of_range"));
  if (args.contains(QStringLiteral("offset")) &&
      !validStrictInt(args.value(QStringLiteral("offset")), 0, kMaxIdentifyOffset))
    return failField(field, QStringLiteral("offset"), QStringLiteral("parameter_out_of_range"));
  if (args.contains(QStringLiteral("observation_token")) &&
      !validBoundedString(args.value(QStringLiteral("observation_token")), kMaxTokenLength))
    return failField(field, QStringLiteral("observation_token"), QStringLiteral("invalid_parameter_value"));
  return QString();
}

QString validateFeatureGetArgs(const QJsonObject &args, QString *field) {
  static const QSet<QString> kKeys{
      QStringLiteral("layer_id"), QStringLiteral("feature_uid"), QStringLiteral("fields"),
      QStringLiteral("include_geometry"), QStringLiteral("max_geometry_vertices"),
      QStringLiteral("output_crs"), QStringLiteral("observation_token")};
  if (const QString err = checkAllowedKeys(args, kKeys, field); !err.isEmpty()) return err;
  if (!validBoundedString(args.value(QStringLiteral("layer_id")), kMaxLayerIdLength))
    return failField(field, QStringLiteral("layer_id"), QStringLiteral("invalid_parameter_value"));
  if (!validBoundedString(args.value(QStringLiteral("feature_uid")), kMaxFeatureUidLength))
    return failField(field, QStringLiteral("feature_uid"), QStringLiteral("invalid_parameter_value"));
  if (args.contains(QStringLiteral("fields"))) {
    if (const QString err = checkFieldsArray(args.value(QStringLiteral("fields")), field); !err.isEmpty())
      return err;
  }
  if (args.contains(QStringLiteral("include_geometry")) && !args.value(QStringLiteral("include_geometry")).isBool())
    return failField(field, QStringLiteral("include_geometry"), QStringLiteral("invalid_parameter_type"));
  if (args.contains(QStringLiteral("max_geometry_vertices")) &&
      !validStrictInt(args.value(QStringLiteral("max_geometry_vertices")), 1, kMaxFeatureGetGeometryVertices))
    return failField(field, QStringLiteral("max_geometry_vertices"), QStringLiteral("parameter_out_of_range"));
  if (args.contains(QStringLiteral("output_crs")) &&
      !validBoundedString(args.value(QStringLiteral("output_crs")), kMaxCrsLength))
    return failField(field, QStringLiteral("output_crs"), QStringLiteral("invalid_parameter_value"));
  if (args.contains(QStringLiteral("observation_token")) &&
      !validBoundedString(args.value(QStringLiteral("observation_token")), kMaxTokenLength))
    return failField(field, QStringLiteral("observation_token"), QStringLiteral("invalid_parameter_value"));
  return QString();
}

QString validateSampleRasterArgs(const QJsonObject &args, QString *field) {
  static const QSet<QString> kKeys{
      QStringLiteral("layer_id"), QStringLiteral("bands"), QStringLiteral("points"),
      QStringLiteral("crs"), QStringLiteral("method"), QStringLiteral("observation_token")};
  if (const QString err = checkAllowedKeys(args, kKeys, field); !err.isEmpty()) return err;
  if (!validBoundedString(args.value(QStringLiteral("layer_id")), kMaxLayerIdLength))
    return failField(field, QStringLiteral("layer_id"), QStringLiteral("invalid_parameter_value"));
  if (!validBoundedString(args.value(QStringLiteral("crs")), kMaxCrsLength))
    return failField(field, QStringLiteral("crs"), QStringLiteral("invalid_parameter_value"));
  if (args.contains(QStringLiteral("method"))) {
    const QJsonValue mv = args.value(QStringLiteral("method"));
    if (!mv.isString())
      return failField(field, QStringLiteral("method"), QStringLiteral("invalid_parameter_type"));
    if (mv.toString() != QLatin1String("nearest"))
      return failField(field, QStringLiteral("method"), QStringLiteral("unsupported_sampling_method"));
  }
  const QJsonValue bv = args.value(QStringLiteral("bands"));
  if (!bv.isArray()) return failField(field, QStringLiteral("bands"), QStringLiteral("invalid_parameter_type"));
  const QJsonArray bands = bv.toArray();
  if (bands.isEmpty() || bands.size() > kMaxSampleBands)
    return failField(field, QStringLiteral("bands"), QStringLiteral("parameter_out_of_range"));
  for (const QJsonValue &b : bands) {
    if (!validStrictInt(b, 1, kMaxBandNumber))
      return failField(field, QStringLiteral("bands"), QStringLiteral("invalid_band"));
  }
  const QJsonValue pv = args.value(QStringLiteral("points"));
  if (!pv.isArray()) return failField(field, QStringLiteral("points"), QStringLiteral("invalid_parameter_type"));
  const QJsonArray pts = pv.toArray();
  if (pts.isEmpty() || pts.size() > kMaxSamplePoints)
    return failField(field, QStringLiteral("points"), QStringLiteral("parameter_out_of_range"));
  for (const QJsonValue &elem : pts) {
    if (!elem.isObject()) return failField(field, QStringLiteral("points"), QStringLiteral("invalid_parameter_type"));
    const QJsonObject p = elem.toObject();
    if (const QString err = checkAllowedKeys(
            p, {QStringLiteral("x"), QStringLiteral("y"), QStringLiteral("id")}, field);
        !err.isEmpty())
      return err;
    if (!validFiniteNum(p.value(QStringLiteral("x"))) || !validFiniteNum(p.value(QStringLiteral("y"))))
      return failField(field, QStringLiteral("points"), QStringLiteral("invalid_parameter_value"));
    if (p.contains(QStringLiteral("id")) && !validBoundedString(p.value(QStringLiteral("id")), kMaxPointIdLength))
      return failField(field, QStringLiteral("points"), QStringLiteral("invalid_parameter_value"));
  }
  if (args.contains(QStringLiteral("observation_token")) &&
      !validBoundedString(args.value(QStringLiteral("observation_token")), kMaxTokenLength))
    return failField(field, QStringLiteral("observation_token"), QStringLiteral("invalid_parameter_value"));
  return QString();
}

} // namespace

QJsonObject mapObservationToolSchema(const QString &name) {
  if (name == QLatin1String(kSchemaTool)) return schemaForObservationSchema();
  if (name == QLatin1String(kIdentifyTool)) return schemaForIdentifyFeatures();
  if (name == QLatin1String(kFeatureGetTool)) return schemaForFeatureGet();
  if (name == QLatin1String(kSampleRasterTool)) return schemaForSampleRaster();
  return {};
}

QString validateMapObservationArguments(const QString &name,
                                        const QJsonObject &arguments,
                                        QString *field) {
  if (field) field->clear();
  if (name == QLatin1String(kSchemaTool)) return validateSchemaArgs(arguments, field);
  if (name == QLatin1String(kIdentifyTool)) return validateIdentifyArgs(arguments, field);
  if (name == QLatin1String(kFeatureGetTool)) return validateFeatureGetArgs(arguments, field);
  if (name == QLatin1String(kSampleRasterTool)) return validateSampleRasterArgs(arguments, field);
  return QStringLiteral("unknown_tool");
}

} // namespace paleo::agent::mapobs

void appendAgentMapObservationTools(QVector<AiToolSpec> &specs) {
  using namespace paleo::agent::mapobs;

  AiToolSpec schema;
  schema.name = QLatin1String(kSchemaTool);
  schema.title = QObject::tr("受管图层观测结构");
  schema.description = QObject::tr(
      "只读读取已物化且干净的受管图层结构与版本绑定事实：CRS 来源、矢量字段"
      "（分页 + paleo_feature_uid 存在性）或栅格波段（数据类别/scale/offset/"
      "NoData/调色板与支持的采样方法 nearest），返回 observation_token。不写目录、"
      "不懒加载、不触发编辑修复或全表扫描。");
  schema.requiresLocalOrt = false;
  schema.effects = paleo::host::Read;
  schema.parameters = {
      {QStringLiteral("layer_id"), QStringLiteral("string"),
       QObject::tr("受管图层 ID"), true},
      {QStringLiteral("kind"), QStringLiteral("string"),
       QObject::tr("可选类型断言：auto / vector / raster"), false,
       {QStringLiteral("auto"), QStringLiteral("vector"), QStringLiteral("raster")}},
      {QStringLiteral("page"), QStringLiteral("integer"),
       QObject::tr("分页页码（1–%1）").arg(kMaxSchemaPage), false, {}, 1.0, kMaxSchemaPage},
      {QStringLiteral("page_size"), QStringLiteral("integer"),
       QObject::tr("每页条数（1–%1）").arg(kMaxSchemaPageSize), false, {}, 1.0, kMaxSchemaPageSize},
      {QStringLiteral("observation_token"), QStringLiteral("string"),
       QObject::tr("可选状态令牌"), false},
  };
  schema.resultSchemaJson = QStringLiteral(
      R"({"type":"object","required":["ok","contract","contract_version"],"properties":{"ok":{"type":"boolean"},"contract":{"const":"paleo.map-observation.v1"},"contract_version":{"type":"integer"},"code":{"type":"string"},"layer_id":{"type":"string"},"layer_kind":{"type":"string"},"observation_token":{"type":"string"},"crs":{"type":"object"},"version_binding":{"type":"object"}}})");

  AiToolSpec identify;
  identify.name = QLatin1String(kIdentifyTool);
  identify.title = QObject::tr("受管矢量空间查询");
  identify.description = QObject::tr(
      "只读执行有界空间查询（point+tolerance_meters / bbox / polygon / 冻结的 "
      "current_viewport），按显式 CRS 严格变换并返回确定排序的图斑摘要与稳定 "
      "paleo_feature_uid。冷路径不构建/修改磁盘索引、不改选择集或视域。");
  identify.requiresLocalOrt = false;
  identify.effects = paleo::host::Read;
  identify.parameters = {
      {QStringLiteral("layer_id"), QStringLiteral("string"), QObject::tr("受管矢量图层 ID"), true},
      {QStringLiteral("mode"), QStringLiteral("string"), QObject::tr("查询模式"), true,
       {QStringLiteral("point"), QStringLiteral("bbox"), QStringLiteral("polygon"), QStringLiteral("current_viewport")}},
      {QStringLiteral("point"), QStringLiteral("object"), QObject::tr("point 模式中心点 {x, y}"), false},
      {QStringLiteral("tolerance_meters"), QStringLiteral("number"), QObject::tr("point 容差（米）"), false, {}, 0.0, kMaxPointToleranceMeters},
      {QStringLiteral("bbox"), QStringLiteral("object"), QObject::tr("bbox 范围 {xmin, ymin, xmax, ymax}"), false},
      {QStringLiteral("polygon"), QStringLiteral("array"), QObject::tr("polygon 顶点数组 [[x, y], ...]"), false},
      {QStringLiteral("crs"), QStringLiteral("string"), QObject::tr("显式查询 CRS（current_viewport 模式禁传）"), false},
      {QStringLiteral("fields"), QStringLiteral("array"), QObject::tr("返回属性字段白名单"), false},
      {QStringLiteral("include_geometry"), QStringLiteral("boolean"), QObject::tr("是否返回有界几何摘要"), false},
      {QStringLiteral("limit"), QStringLiteral("integer"), QObject::tr("返回条数上限"), false, {}, 1.0, kMaxIdentifyLimit},
      {QStringLiteral("offset"), QStringLiteral("integer"), QObject::tr("分页偏移"), false, {}, 0.0, kMaxIdentifyOffset},
      {QStringLiteral("observation_token"), QStringLiteral("string"), QObject::tr("可选状态令牌"), false},
  };
  identify.resultSchemaJson = QStringLiteral(
      R"({"type":"object","required":["ok","contract","contract_version"],"properties":{"ok":{"type":"boolean"},"contract":{"const":"paleo.map-observation.v1"},"contract_version":{"type":"integer"},"code":{"type":"string"},"observation_token":{"type":"string"},"features":{"type":"array","items":{"type":"object"}},"truncated":{"type":"boolean"}}})");

  AiToolSpec featureGet;
  featureGet.name = QLatin1String(kFeatureGetTool);
  featureGet.title = QObject::tr("受管图斑按身份读取");
  featureGet.description = QObject::tr(
      "按稳定业务身份 feature_uid（paleo_feature_uid）只读读取单个图斑的属性与"
      "有界几何；不收 QGIS FID，不自动补全缺失身份，检测并拒绝重复 UID。");
  featureGet.requiresLocalOrt = false;
  featureGet.effects = paleo::host::Read;
  featureGet.parameters = {
      {QStringLiteral("layer_id"), QStringLiteral("string"), QObject::tr("受管矢量图层 ID"), true},
      {QStringLiteral("feature_uid"), QStringLiteral("string"), QObject::tr("稳定 paleo_feature_uid"), true},
      {QStringLiteral("fields"), QStringLiteral("array"), QObject::tr("返回属性字段白名单"), false},
      {QStringLiteral("include_geometry"), QStringLiteral("boolean"), QObject::tr("是否返回有界几何"), false},
      {QStringLiteral("max_geometry_vertices"), QStringLiteral("integer"), QObject::tr("几何顶点上限"), false, {}, 1.0, kMaxFeatureGetGeometryVertices},
      {QStringLiteral("output_crs"), QStringLiteral("string"), QObject::tr("可选输出 CRS"), false},
      {QStringLiteral("observation_token"), QStringLiteral("string"), QObject::tr("可选状态令牌"), false},
  };
  featureGet.resultSchemaJson = QStringLiteral(
      R"({"type":"object","required":["ok","contract","contract_version"],"properties":{"ok":{"type":"boolean"},"contract":{"const":"paleo.map-observation.v1"},"contract_version":{"type":"integer"},"code":{"type":"string"},"observation_token":{"type":"string"},"feature_uid":{"type":"string"},"attributes":{"type":"object"}}})");

  AiToolSpec sampleRaster;
  sampleRaster.name = QLatin1String(kSampleRasterTool);
  sampleRaster.title = QObject::tr("受管栅格显式波段采样");
  sampleRaster.description = QObject::tr(
      "对干净的轴对齐本地 GDAL 栅格图层执行批量点采样（仅支持 nearest）：严格转换显式"
      "点 CRS，按输入序号返回显式波段的 raw_value/scale+offset/NoData 状态与边界事实；"
      "不插值越界、不把有效 0 值当作 NoData、拒绝旋转/无仿射栅格或未实现插值方法。");
  sampleRaster.requiresLocalOrt = false;
  sampleRaster.effects = paleo::host::Read;
  sampleRaster.parameters = {
      {QStringLiteral("layer_id"), QStringLiteral("string"), QObject::tr("受管栅格图层 ID"), true},
      {QStringLiteral("bands"), QStringLiteral("array"), QObject::tr("1-based 波段数组"), true},
      {QStringLiteral("points"), QStringLiteral("array"), QObject::tr("采样点数组 [{x, y, id?}]"), true},
      {QStringLiteral("crs"), QStringLiteral("string"), QObject::tr("采样点显式 CRS"), true},
      // 首版 method 留空 enumValues：toJsonSchema() 仍暴露 enum:["nearest"]，而实参传
      // bilinear 时 validateMapObservationArguments 能精确返回 unsupported_sampling_method。
      {QStringLiteral("method"), QStringLiteral("string"), QObject::tr("采样方法（nearest）"), false},
      {QStringLiteral("observation_token"), QStringLiteral("string"), QObject::tr("可选状态令牌"), false},
  };
  sampleRaster.resultSchemaJson = QStringLiteral(
      R"({"type":"object","required":["ok","contract","contract_version"],"properties":{"ok":{"type":"boolean"},"contract":{"const":"paleo.map-observation.v1"},"contract_version":{"type":"integer"},"code":{"type":"string"},"observation_token":{"type":"string"},"samples":{"type":"array","items":{"type":"object"}}}})");

  specs.append(schema);
  specs.append(identify);
  specs.append(featureGet);
  specs.append(sampleRaster);
}
