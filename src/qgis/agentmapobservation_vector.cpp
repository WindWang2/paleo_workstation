// 层：QGIS 封装
#include "agentmapobservation_internal.h"

#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtMath>

#include <qgscoordinatetransform.h>
#include <qgsdistancearea.h>
#include <qgsexception.h>
#include <qgsgeometry.h>
#include <qgsunittypes.h>
#include <qgsvector.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace paleo::agent::mapobs::detail {
namespace {

constexpr qint64 kJsSafeIntMax = 9007199254740991LL;
// 命中要素聚合硬上限：响应只交付分页切片，聚合阶段也必须有字节界，
// 不能把 5 万条全字段命中先堆进堆内存再检查响应预算。
constexpr qint64 kMaxIdentifyAggregateBytes = 4 * 1024 * 1024;

bool openReadOnlyOgrLayer(const ObservationSnapshot &snap,
                          UniqueGdalDataset *outDs,
                          OGRLayerH *outLayer,
                          QString *outError) {
  const char *drivers[] = {"GPKG", "GeoJSON", "ESRI Shapefile", nullptr};
  Q_UNUSED(drivers);
  UniqueGdalDataset ds(
      GDALOpenEx(snap.filePath.toUtf8().constData(),
                 GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, nullptr, nullptr));
  if (!ds) {
    *outError = QStringLiteral("layer_source_open_failed");
    return false;
  }
  OGRLayerH layer = nullptr;
  if (!snap.sublayerName.isEmpty()) {
    layer = GDALDatasetGetLayerByName(ds.get(), snap.sublayerName.toUtf8().constData());
  } else {
    layer = GDALDatasetGetLayer(ds.get(), 0);
  }
  if (!layer) {
    *outError = QStringLiteral("layer_source_open_failed");
    return false;
  }
  *outDs = std::move(ds);
  *outLayer = layer;
  return true;
}

bool validateRequestedFields(const ObservationSnapshot &snap,
                             const QJsonArray &reqFields,
                             QSet<QString> *outAllowed,
                             bool *outHasFilter,
                             QString *outErrCode,
                             QString *outErrField) {
  outAllowed->clear();
  *outHasFilter = !reqFields.isEmpty();
  if (!*outHasFilter)
    return true;
  for (const QJsonValue &v : reqFields) {
    const QString name = v.toString();
    if (isSensitiveFieldName(name)) {
      *outErrCode = QStringLiteral("restricted_field");
      *outErrField = QStringLiteral("fields");
      return false;
    }
    if (snap.vectorFields.indexOf(name) < 0) {
      *outErrCode = QStringLiteral("unknown_field");
      *outErrField = QStringLiteral("fields");
      return false;
    }
    outAllowed->insert(name);
  }
  return true;
}

void extractFeatureAttributes(OGRFeatureH feat,
                              OGRFeatureDefnH defn,
                              bool useFilter,
                              const QSet<QString> &allowed,
                              QJsonObject *outAttrs,
                              QJsonObject *outEncodings,
                              QJsonObject *outTruncations,
                              QStringList *outRedacted,
                              QString *outUid,
                              bool *outUidPresent) {
  outUid->clear();
  *outUidPresent = false;
  const int count = OGR_FD_GetFieldCount(defn);
  for (int i = 0; i < count; ++i) {
    OGRFieldDefnH fdef = OGR_FD_GetFieldDefn(defn, i);
    const QString fname = QString::fromUtf8(OGR_Fld_GetNameRef(fdef));
    const bool isSet = OGR_F_IsFieldSetAndNotNull(feat, i) != 0;
    if (fname == QLatin1String("paleo_feature_uid") && isSet) {
      const QString trimmed = QString::fromUtf8(OGR_F_GetFieldAsString(feat, i)).trimmed();
      if (!trimmed.isEmpty()) {
        *outUid = trimmed;
        *outUidPresent = true;
      }
    }
    if (isSensitiveFieldName(fname)) {
      if (!outRedacted->contains(fname))
        outRedacted->append(fname);
      continue;
    }
    if (useFilter && !allowed.contains(fname))
      continue;
    if (!isSet) {
      outAttrs->insert(fname, QJsonValue::Null);
      continue;
    }
    const OGRFieldType ftype = OGR_Fld_GetType(fdef);
    if (ftype == OFTInteger || ftype == OFTInteger64) {
      const qint64 iv = static_cast<qint64>(OGR_F_GetFieldAsInteger64(feat, i));
      if (iv >= -kJsSafeIntMax && iv <= kJsSafeIntMax) {
        outAttrs->insert(fname, iv);
      } else {
        outAttrs->insert(fname, QString::number(iv));
        outEncodings->insert(fname, QStringLiteral("int64_string"));
      }
    } else if (ftype == OFTReal) {
      const double dv = OGR_F_GetFieldAsDouble(feat, i);
      if (std::isfinite(dv)) {
        outAttrs->insert(fname, dv);
      } else {
        outAttrs->insert(fname, QJsonValue::Null);
        outEncodings->insert(
            fname, std::isnan(dv) ? QStringLiteral("nan")
                                  : (dv > 0 ? QStringLiteral("+inf") : QStringLiteral("-inf")));
      }
    } else {
      const QString sv = QString::fromUtf8(OGR_F_GetFieldAsString(feat, i));
      if (sv.size() > kMaxStringAttributeChars) {
        outAttrs->insert(fname, sv.left(kMaxStringAttributeChars));
        outTruncations->insert(fname,
                               QJsonObject{{QStringLiteral("truncated"), true},
                                           {QStringLiteral("original_chars"), sv.size()},
                                           {QStringLiteral("returned_chars"), kMaxStringAttributeChars}});
      } else {
        outAttrs->insert(fname, sv);
      }
    }
  }
}

QgsGeometry geometryFromOgr(OGRFeatureH feat) {
  OGRGeometryH gh = OGR_F_GetGeometryRef(feat);
  if (!gh)
    return {};
  const int wkbLen = OGR_G_WkbSize(gh);
  if (wkbLen <= 0 || wkbLen > 4 * 1024 * 1024)
    return {};
  QByteArray buf(wkbLen, Qt::Uninitialized);
  if (OGR_G_ExportToWkb(gh, wkbNDR, reinterpret_cast<unsigned char *>(buf.data())) != OGRERR_NONE)
    return {};
  QgsGeometry geom;
  geom.fromWkb(buf);
  return geom;
}

void appendGeometrySummary(const QgsGeometry &geom,
                           bool includeGeometry,
                           int maxVertices,
                           QJsonObject *target) {
  if (geom.isEmpty() || !geom.constGet()) {
    target->insert(QStringLiteral("geometry_type"), QStringLiteral("None"));
    target->insert(QStringLiteral("geometry_vertex_count"), 0);
    target->insert(QStringLiteral("returned_vertex_count"), 0);
    target->insert(QStringLiteral("geometry_truncated"), false);
    target->insert(QStringLiteral("bbox"), QJsonValue::Null);
    return;
  }
  const QgsRectangle bb = geom.boundingBox();
  target->insert(QStringLiteral("geometry_type"), QgsWkbTypes::displayString(geom.wkbType()));
  target->insert(QStringLiteral("bbox"),
                 QJsonArray{bb.xMinimum(), bb.yMinimum(), bb.xMaximum(), bb.yMaximum()});
  const int totalVerts = geom.constGet()->nCoordinates();
  const int wkbBytes = geom.asWkb().size();
  const bool overBudget = (totalVerts > maxVertices) || (wkbBytes > kMaxWkbBytes);
  target->insert(QStringLiteral("geometry_vertex_count"), totalVerts);
  target->insert(QStringLiteral("geometry_truncated"), overBudget);
  if (!includeGeometry || overBudget) {
    target->insert(QStringLiteral("returned_vertex_count"), 0);
    return;
  }
  const QJsonDocument geoDoc = QJsonDocument::fromJson(geom.asJson(9).toUtf8());
  if (geoDoc.isObject()) {
    target->insert(QStringLiteral("geometry"), geoDoc.object());
    target->insert(QStringLiteral("returned_vertex_count"), totalVerts);
  } else {
    target->insert(QStringLiteral("returned_vertex_count"), 0);
  }
}

WorkerOutcome executeVectorSchema(const ObservationSnapshot &snap) {
  const int page = snap.arguments.contains(QStringLiteral("page"))
                       ? snap.arguments.value(QStringLiteral("page")).toInt()
                       : 1;
  const int pageSize = snap.arguments.contains(QStringLiteral("page_size"))
                           ? snap.arguments.value(QStringLiteral("page_size")).toInt()
                           : kDefaultSchemaPageSize;

  QJsonArray fieldsJson;
  QStringList omittedSensitive;
  const int totalFields = snap.vectorFields.size();
  const int startIdx = (page - 1) * pageSize;
  const int endIdx = std::min(totalFields, startIdx + pageSize);

  int uidIndex = -1;
  QString uidType;
  for (int i = 0; i < totalFields; ++i) {
    const QgsField &f = snap.vectorFields.at(i);
    if (f.name() == QLatin1String("paleo_feature_uid")) {
      uidIndex = i;
      uidType = QString::fromLatin1(QMetaType(static_cast<int>(f.type())).name());
    }
    if (isSensitiveFieldName(f.name()))
      omittedSensitive.append(f.name());
  }

  for (int i = startIdx; i < endIdx; ++i) {
    const QgsField &f = snap.vectorFields.at(i);
    const bool sensitive = isSensitiveFieldName(f.name());
    QJsonObject entry{
        {QStringLiteral("name"), f.name()},
        {QStringLiteral("type"), QString::fromLatin1(QMetaType(static_cast<int>(f.type())).name())},
        {QStringLiteral("raw_type"), f.typeName()},
        {QStringLiteral("length"), f.length()},
        {QStringLiteral("precision"), f.precision()},
        {QStringLiteral("is_primary_uid"), f.name() == QLatin1String("paleo_feature_uid")},
        {QStringLiteral("exposed"), !sensitive},
    };
    if (sensitive)
      entry.insert(QStringLiteral("sensitive_redacted"), true);
    fieldsJson.append(entry);
  }

  QJsonArray redactedJson;
  for (const QString &s : omittedSensitive)
    redactedJson.append(s);

  QJsonObject payload = basePayload(snap);
  payload.insert(QStringLiteral("layer_kind"), QStringLiteral("vector"));
  payload.insert(QStringLiteral("title"), snap.title);
  payload.insert(QStringLiteral("horizon"), snap.horizon);
  payload.insert(QStringLiteral("provider"), snap.provider);
  payload.insert(QStringLiteral("source_format"), snap.sourceFormat);
  payload.insert(QStringLiteral("version_binding"), snap.versionBinding);
  payload.insert(QStringLiteral("clean_state"), snap.cleanState);
  payload.insert(QStringLiteral("crs"), serializeCrsInfo(snap.layerCrs, snap.crsProvenance));
  payload.insert(QStringLiteral("extent"), serializeExtent(snap.layerExtent, snap.layerCrs.authid()));
  payload.insert(QStringLiteral("geometry_type"), snap.geometryTypeName);
  payload.insert(QStringLiteral("has_z"), snap.hasZ);
  payload.insert(QStringLiteral("has_m"), snap.hasM);
  payload.insert(QStringLiteral("feature_count"),
                 snap.vectorFeatureCountHint >= 0
                     ? QJsonValue(static_cast<qint64>(snap.vectorFeatureCountHint))
                     : QJsonValue(QJsonValue::Null));
  payload.insert(QStringLiteral("feature_count_exact"), snap.vectorFeatureCountHint >= 0);
  payload.insert(QStringLiteral("primary_identity"),
                 QJsonObject{{QStringLiteral("field"), QStringLiteral("paleo_feature_uid")},
                             {QStringLiteral("present"), uidIndex >= 0},
                             {QStringLiteral("type"), uidType},
                             {QStringLiteral("uniqueness_verified"), false}});
  payload.insert(QStringLiteral("fields_total"), totalFields);
  payload.insert(QStringLiteral("page"), page);
  payload.insert(QStringLiteral("page_size"), pageSize);
  payload.insert(QStringLiteral("has_more"), endIdx < totalFields);
  payload.insert(QStringLiteral("fields"), fieldsJson);
  payload.insert(QStringLiteral("omitted_sensitive_fields"), redactedJson);
  return WorkerOutcome{true, {}, {}, {}, payload};
}

struct MatchedFeature {
  QString sortUid;
  bool uidPresent = false;
  qint64 fid = -1;
  QJsonObject json;
};

struct IdentifyQueryPrepared {
  QString mode;
  QString queryCrsLabel;
  QgsCoordinateReferenceSystem queryCrs;
  QgsRectangle filterRectLayer;
  QgsPointXY queryPointLayer;
  double toleranceMeters = 0.0;
  QgsGeometry filterGeomLayer;
  bool hasViewportFrozen = false;
  QJsonObject viewportFrozenJson;
};

bool prepareIdentifyQuery(const ObservationSnapshot &snap,
                          IdentifyQueryPrepared *out,
                          WorkerOutcome *errOut) {
  out->mode = snap.arguments.value(QStringLiteral("mode")).toString();
  QgsCoordinateReferenceSystem qCrs;
  if (out->mode == QLatin1String("current_viewport")) {
    if (!snap.hasFrozenViewport) {
      *errOut = failOutcome(QStringLiteral("viewport_unavailable"));
      return false;
    }
    qCrs = snap.frozenViewportCrs;
    out->queryCrsLabel = qCrs.authid().isEmpty() ? QStringLiteral("viewport_crs") : qCrs.authid();
    out->hasViewportFrozen = true;
    out->viewportFrozenJson = serializeExtent(snap.frozenViewportExtent, out->queryCrsLabel);
  } else {
    QString crsErr;
    qCrs = parseExplicitCrs(snap.arguments.value(QStringLiteral("crs")).toString(), &crsErr);
    if (!qCrs.isValid()) {
      *errOut = failOutcome(crsErr, QStringLiteral("crs"));
      return false;
    }
    out->queryCrsLabel = snap.arguments.value(QStringLiteral("crs")).toString().trimmed();
  }
  out->queryCrs = qCrs;

  QgsCoordinateTransform xform(qCrs, snap.layerCrs, snap.transformContext);
  if (!xform.isValid()) {
    *errOut = failOutcome(QStringLiteral("crs_transform_failed"), QStringLiteral("crs"));
    return false;
  }

  try {
    if (out->mode == QLatin1String("point")) {
      const QJsonObject pt = snap.arguments.value(QStringLiteral("point")).toObject();
      const QgsPointXY rawPt(pt.value(QStringLiteral("x")).toDouble(),
                             pt.value(QStringLiteral("y")).toDouble());
      if (!transformPointStrict(rawPt, qCrs, snap.layerCrs, snap.transformContext,
                                &out->queryPointLayer)) {
        *errOut = failOutcome(QStringLiteral("crs_transform_failed"), QStringLiteral("point"));
        return false;
      }
      out->toleranceMeters = snap.arguments.contains(QStringLiteral("tolerance_meters"))
                                 ? snap.arguments.value(QStringLiteral("tolerance_meters")).toDouble()
                                 : 0.0;
      if (snap.layerCrs.isGeographic()) {
        const double latRad = qDegreesToRadians(std::clamp(out->queryPointLayer.y(), -89.0, 89.0));
        const double dLat = out->toleranceMeters / 110574.0 + 1e-6;
        const double dLon = out->toleranceMeters / (111320.0 * std::max(0.05, std::cos(latRad))) + 1e-6;
        out->filterRectLayer = QgsRectangle(
            out->queryPointLayer.x() - dLon, out->queryPointLayer.y() - dLat,
            out->queryPointLayer.x() + dLon, out->queryPointLayer.y() + dLat);
      } else {
        const double toLayerUnits =
            QgsUnitTypes::fromUnitToUnitFactor(Qgis::DistanceUnit::Meters, snap.layerCrs.mapUnits());
        if (out->toleranceMeters > 0.0 && toLayerUnits <= 0.0) {
          *errOut = failOutcome(QStringLiteral("crs_transform_failed"), QStringLiteral("crs"));
          return false;
        }
        const double tolLayer = (out->toleranceMeters > 0.0 ? out->toleranceMeters * toLayerUnits : 0.0) + 1e-6;
        out->filterRectLayer = QgsRectangle(
            out->queryPointLayer.x() - tolLayer, out->queryPointLayer.y() - tolLayer,
            out->queryPointLayer.x() + tolLayer, out->queryPointLayer.y() + tolLayer);
      }
      out->filterGeomLayer = QgsGeometry::fromPointXY(out->queryPointLayer);
      return true;
    }

    if (out->mode == QLatin1String("bbox") || out->mode == QLatin1String("current_viewport")) {
      QgsRectangle rawRect;
      if (out->mode == QLatin1String("current_viewport")) {
        rawRect = snap.frozenViewportExtent;
      } else {
        const QJsonObject b = snap.arguments.value(QStringLiteral("bbox")).toObject();
        rawRect = QgsRectangle(b.value(QStringLiteral("xmin")).toDouble(),
                               b.value(QStringLiteral("ymin")).toDouble(),
                               b.value(QStringLiteral("xmax")).toDouble(),
                               b.value(QStringLiteral("ymax")).toDouble());
      }
      out->filterRectLayer = xform.transformBoundingBox(rawRect);
      if (!out->filterRectLayer.isFinite()) {
        *errOut = failOutcome(QStringLiteral("crs_transform_failed"), QStringLiteral("bbox"));
        return false;
      }
      out->filterGeomLayer = QgsGeometry::fromRect(out->filterRectLayer);
      return true;
    }

    // polygon
    const QJsonArray arr = snap.arguments.value(QStringLiteral("polygon")).toArray();
    QgsPolylineXY ring;
    ring.reserve(arr.size() + 1);
    for (const QJsonValue &v : arr) {
      const QJsonArray pair = v.toArray();
      ring.append(QgsPointXY(pair[0].toDouble(), pair[1].toDouble()));
    }
    if (ring.first() != ring.last())
      ring.append(ring.first());
    QgsGeometry poly = QgsGeometry::fromPolygonXY({ring});
    if (poly.isEmpty() || !poly.isGeosValid() || poly.area() <= 0.0) {
      *errOut = failOutcome(QStringLiteral("invalid_polygon"), QStringLiteral("polygon"));
      return false;
    }
    if (qCrs != snap.layerCrs && poly.transform(xform) != Qgis::GeometryOperationResult::Success) {
      *errOut = failOutcome(QStringLiteral("crs_transform_failed"), QStringLiteral("polygon"));
      return false;
    }
    if (poly.isEmpty() || !poly.boundingBox().isFinite()) {
      *errOut = failOutcome(QStringLiteral("crs_transform_failed"), QStringLiteral("polygon"));
      return false;
    }
    out->filterGeomLayer = poly;
    out->filterRectLayer = poly.boundingBox();
    return true;
  } catch (const QgsCsException &) {
    *errOut = failOutcome(QStringLiteral("crs_transform_failed"), QStringLiteral("crs"));
    return false;
  }
}

bool featureMatchesIdentify(const QgsGeometry &featGeom,
                            const IdentifyQueryPrepared &query,
                            const ObservationSnapshot &snap,
                            const QgsDistanceArea &da) {
  if (featGeom.isEmpty())
    return false;
  if (query.mode == QLatin1String("point")) {
    if (featGeom.contains(query.filterGeomLayer))
      return true;
    const QgsGeometry nearestGeom = featGeom.nearestPoint(query.filterGeomLayer);
    if (nearestGeom.isEmpty())
      return false;
    const QgsPointXY nearestPt = nearestGeom.asPoint();
    double distMeters = 0.0;
    if (snap.layerCrs.isGeographic()) {
      distMeters = da.measureLine(query.queryPointLayer, nearestPt);
    } else {
      const double rawDist = std::hypot(query.queryPointLayer.x() - nearestPt.x(),
                                        query.queryPointLayer.y() - nearestPt.y());
      const double factor =
          QgsUnitTypes::fromUnitToUnitFactor(snap.layerCrs.mapUnits(), Qgis::DistanceUnit::Meters);
      distMeters = factor > 0.0 ? rawDist * factor : rawDist;
    }
    return std::isfinite(distMeters) && distMeters <= (query.toleranceMeters + 1e-6);
  }
  return featGeom.intersects(query.filterGeomLayer);
}

WorkerOutcome executeIdentify(const ObservationSnapshot &snap,
                              const std::function<bool()> &isCancelled) {
  QSet<QString> allowedFields;
  bool useFieldFilter = false;
  QString ferrCode, ferrField;
  if (!validateRequestedFields(snap, snap.arguments.value(QStringLiteral("fields")).toArray(),
                               &allowedFields, &useFieldFilter, &ferrCode, &ferrField))
    return failOutcome(ferrCode, ferrField);

  IdentifyQueryPrepared query;
  WorkerOutcome qErr;
  if (!prepareIdentifyQuery(snap, &query, &qErr))
    return qErr;

  UniqueGdalDataset ds;
  OGRLayerH layer = nullptr;
  QString openErr;
  if (!openReadOnlyOgrLayer(snap, &ds, &layer, &openErr))
    return failOutcome(openErr);

  QgsDistanceArea da;
  da.setSourceCrs(snap.layerCrs, snap.transformContext);
  da.setEllipsoid(snap.layerCrs.ellipsoidAcronym().isEmpty() ? QStringLiteral("WGS84")
                                                             : snap.layerCrs.ellipsoidAcronym());

  OGR_L_ResetReading(layer);
  OGR_L_SetSpatialFilterRect(layer, query.filterRectLayer.xMinimum(),
                             query.filterRectLayer.yMinimum(),
                             query.filterRectLayer.xMaximum(),
                             query.filterRectLayer.yMaximum());

  const bool includeGeom = snap.arguments.value(QStringLiteral("include_geometry")).toBool(false);
  OGRFeatureDefnH defn = OGR_L_GetLayerDefn(layer);
  QVector<MatchedFeature> matches;
  int scanned = 0;
  bool scanTruncated = false;
  qint64 aggregateBytes = 0;

  while (true) {
    if ((scanned & 255) == 0 && isCancelled())
      return failOutcome(QStringLiteral("observation_cancelled"));
    if (scanned >= kMaxVectorScanFeatures) {
      scanTruncated = true;
      break;
    }
    UniqueOgrFeature feat(OGR_L_GetNextFeature(layer));
    if (!feat)
      break;
    ++scanned;
    const QgsGeometry geom = geometryFromOgr(feat.get());
    if (!featureMatchesIdentify(geom, query, snap, da))
      continue;

    QJsonObject attrs, encodings, truncs;
    QStringList redacted;
    QString uid;
    bool uidPresent = false;
    extractFeatureAttributes(feat.get(), defn, useFieldFilter, allowedFields,
                             &attrs, &encodings, &truncs, &redacted, &uid, &uidPresent);

    const qint64 fid = static_cast<qint64>(OGR_F_GetFID(feat.get()));
    QJsonObject entry{
        {QStringLiteral("fid"), fid},
        {QStringLiteral("feature_uid"), uidPresent ? QJsonValue(uid) : QJsonValue(QJsonValue::Null)},
        {QStringLiteral("uid_present"), uidPresent},
        {QStringLiteral("attributes"), attrs},
    };
    if (!encodings.isEmpty())
      entry.insert(QStringLiteral("attribute_encodings"), encodings);
    if (!truncs.isEmpty())
      entry.insert(QStringLiteral("attribute_truncations"), truncs);
    if (!redacted.isEmpty()) {
      QJsonArray rArr;
      for (const QString &r : redacted) rArr.append(r);
      entry.insert(QStringLiteral("redacted_fields"), rArr);
    }
    appendGeometrySummary(geom, includeGeom, kMaxIdentifyGeometryVertices, &entry);
    const qint64 entryBytes = QJsonDocument(entry).toJson(QJsonDocument::Compact).size();
    if (aggregateBytes + entryBytes > kMaxIdentifyAggregateBytes) {
      scanTruncated = true;
      break;
    }
    aggregateBytes += entryBytes;
    matches.append({uid, uidPresent, fid, std::move(entry)});
  }

  std::sort(matches.begin(), matches.end(), [](const MatchedFeature &a, const MatchedFeature &b) {
    if (a.uidPresent != b.uidPresent) return a.uidPresent > b.uidPresent;
    if (a.sortUid != b.sortUid) return a.sortUid < b.sortUid;
    return a.fid < b.fid;
  });

  const int offset = snap.arguments.contains(QStringLiteral("offset"))
                         ? snap.arguments.value(QStringLiteral("offset")).toInt()
                         : 0;
  const int limit = snap.arguments.contains(QStringLiteral("limit"))
                        ? snap.arguments.value(QStringLiteral("limit")).toInt()
                        : kDefaultIdentifyLimit;

  QJsonObject payload = basePayload(snap);
  payload.insert(QStringLiteral("mode"), query.mode);
  payload.insert(QStringLiteral("query_crs"), query.queryCrsLabel);
  payload.insert(QStringLiteral("layer_crs"), snap.layerCrs.authid());
  payload.insert(QStringLiteral("query_bbox_in_layer_crs"),
                 serializeExtent(query.filterRectLayer, snap.layerCrs.authid()));
  if (query.hasViewportFrozen)
    payload.insert(QStringLiteral("viewport_frozen"), query.viewportFrozenJson);
  payload.insert(QStringLiteral("scanned_features"), scanned);
  payload.insert(QStringLiteral("scan_budget"), kMaxVectorScanFeatures);
  payload.insert(QStringLiteral("scan_truncated"), scanTruncated);
  payload.insert(QStringLiteral("matched_count"), matches.size());
  payload.insert(QStringLiteral("offset"), offset);
  payload.insert(QStringLiteral("limit"), limit);

  QJsonArray outFeatures;
  bool budgetTruncated = false;
  int nextIdx = offset;
  for (; nextIdx < matches.size() && outFeatures.size() < limit; ++nextIdx) {
    outFeatures.append(matches[nextIdx].json);
    if (QJsonDocument(QJsonObject{{QStringLiteral("features"), outFeatures}})
            .toJson(QJsonDocument::Compact)
            .size() > (kMaxResponseBytes - 2048)) {
      if (outFeatures.size() > 1) {
        outFeatures.removeLast();
        budgetTruncated = true;
      } else {
        return failOutcome(
            QStringLiteral("response_budget_exceeded"), QString(),
            QStringLiteral("Single matched feature exceeds observation response byte budget; narrow fields or set include_geometry=false"));
      }
      break;
    }
  }
  const bool hasMore = (offset + outFeatures.size()) < matches.size();
  payload.insert(QStringLiteral("returned_count"), outFeatures.size());
  payload.insert(QStringLiteral("has_more"), hasMore);
  payload.insert(QStringLiteral("truncated"), hasMore || budgetTruncated || scanTruncated);
  payload.insert(QStringLiteral("budget_truncated"), budgetTruncated);
  payload.insert(QStringLiteral("features"), outFeatures);
  return WorkerOutcome{true, {}, {}, {}, payload};
}

WorkerOutcome executeFeatureGet(const ObservationSnapshot &snap,
                                const std::function<bool()> &isCancelled) {
  QSet<QString> allowedFields;
  bool useFieldFilter = false;
  QString ferrCode, ferrField;
  if (!validateRequestedFields(snap, snap.arguments.value(QStringLiteral("fields")).toArray(),
                               &allowedFields, &useFieldFilter, &ferrCode, &ferrField))
    return failOutcome(ferrCode, ferrField);

  QgsCoordinateReferenceSystem outputCrs = snap.layerCrs;
  if (snap.arguments.contains(QStringLiteral("output_crs"))) {
    QString crsErr;
    outputCrs = parseExplicitCrs(snap.arguments.value(QStringLiteral("output_crs")).toString(), &crsErr);
    if (!outputCrs.isValid())
      return failOutcome(crsErr, QStringLiteral("output_crs"));
  }
  QgsCoordinateTransform outXform(snap.layerCrs, outputCrs, snap.transformContext);
  if (outputCrs != snap.layerCrs && !outXform.isValid())
    return failOutcome(QStringLiteral("crs_transform_failed"), QStringLiteral("output_crs"));

  UniqueGdalDataset ds;
  OGRLayerH layer = nullptr;
  QString openErr;
  if (!openReadOnlyOgrLayer(snap, &ds, &layer, &openErr))
    return failOutcome(openErr);

  OGRFeatureDefnH defn = OGR_L_GetLayerDefn(layer);
  const int uidIdx = OGR_FD_GetFieldIndex(defn, "paleo_feature_uid");
  if (uidIdx < 0)
    return failOutcome(QStringLiteral("missing_feature_uid_field"));

  const QString targetUid = snap.arguments.value(QStringLiteral("feature_uid")).toString().trimmed();
  const char *ignoredGeom[] = {"OGR_GEOMETRY", nullptr};
  (void)OGR_L_SetIgnoredFields(layer, ignoredGeom);
  OGR_L_SetSpatialFilter(layer, nullptr);
  OGR_L_ResetReading(layer);

  qint64 matchedFid = -1;
  int matchCount = 0;
  int scanned = 0;
  bool scanTruncated = false;

  while (true) {
    if ((scanned & 255) == 0 && isCancelled()) {
      (void)OGR_L_SetIgnoredFields(layer, nullptr);
      return failOutcome(QStringLiteral("observation_cancelled"));
    }
    if (scanned >= kMaxIdentityProofScan) {
      scanTruncated = true;
      break;
    }
    UniqueOgrFeature feat(OGR_L_GetNextFeature(layer));
    if (!feat)
      break;
    ++scanned;
    if (!OGR_F_IsFieldSetAndNotNull(feat.get(), uidIdx))
      continue;
    const QString uid = QString::fromUtf8(OGR_F_GetFieldAsString(feat.get(), uidIdx)).trimmed();
    if (uid == targetUid) {
      ++matchCount;
      matchedFid = static_cast<qint64>(OGR_F_GetFID(feat.get()));
      if (matchCount > 1) {
        (void)OGR_L_SetIgnoredFields(layer, nullptr);
        return failOutcome(QStringLiteral("ambiguous_feature_uid"), QStringLiteral("feature_uid"));
      }
    }
  }

  (void)OGR_L_SetIgnoredFields(layer, nullptr);
  if (scanTruncated)
    return failOutcome(QStringLiteral("scan_budget_exceeded"));
  if (matchCount == 0)
    return failOutcome(QStringLiteral("feature_not_found"), QStringLiteral("feature_uid"));

  UniqueOgrFeature fullFeat(OGR_L_GetFeature(layer, matchedFid));
  if (!fullFeat)
    return failOutcome(QStringLiteral("feature_not_found"), QStringLiteral("feature_uid"));

  QJsonObject attrs, encodings, truncs;
  QStringList redacted;
  QString resolvedUid;
  bool uidPresent = false;
  extractFeatureAttributes(fullFeat.get(), defn, useFieldFilter, allowedFields,
                           &attrs, &encodings, &truncs, &redacted, &resolvedUid, &uidPresent);

  QgsGeometry geom = geometryFromOgr(fullFeat.get());
  if (!geom.isEmpty() && outputCrs != snap.layerCrs) {
    try {
      if (geom.transform(outXform) != Qgis::GeometryOperationResult::Success)
        return failOutcome(QStringLiteral("crs_transform_failed"), QStringLiteral("output_crs"));
    } catch (const QgsCsException &) {
      return failOutcome(QStringLiteral("crs_transform_failed"), QStringLiteral("output_crs"));
    }
  }

  const bool includeGeom = snap.arguments.contains(QStringLiteral("include_geometry"))
                               ? snap.arguments.value(QStringLiteral("include_geometry")).toBool()
                               : true;
  const int maxVerts = snap.arguments.contains(QStringLiteral("max_geometry_vertices"))
                           ? snap.arguments.value(QStringLiteral("max_geometry_vertices")).toInt()
                           : kMaxFeatureGetGeometryVertices;

  QJsonObject payload = basePayload(snap);
  payload.insert(QStringLiteral("feature_uid"), resolvedUid);
  payload.insert(QStringLiteral("fid"), matchedFid);
  payload.insert(QStringLiteral("crs"), serializeCrsInfo(outputCrs));
  payload.insert(QStringLiteral("uniqueness_verified"), true);
  payload.insert(QStringLiteral("scanned_features"), scanned);
  payload.insert(QStringLiteral("has_z"), snap.hasZ);
  payload.insert(QStringLiteral("has_m"), snap.hasM);
  payload.insert(QStringLiteral("attributes"), attrs);
  if (!encodings.isEmpty())
    payload.insert(QStringLiteral("attribute_encodings"), encodings);
  if (!truncs.isEmpty())
    payload.insert(QStringLiteral("attribute_truncations"), truncs);
  QJsonArray rArr;
  for (const QString &r : redacted) rArr.append(r);
  payload.insert(QStringLiteral("redacted_fields"), rArr);
  appendGeometrySummary(geom, includeGeom, maxVerts, &payload);
  return WorkerOutcome{true, {}, {}, {}, payload};
}

} // namespace

WorkerOutcome executeVectorObservation(const ObservationSnapshot &snap,
                                       const std::function<bool()> &isCancelled) {
  if (snap.toolName == QLatin1String(kSchemaTool))
    return executeVectorSchema(snap);
  if (snap.toolName == QLatin1String(kIdentifyTool))
    return executeIdentify(snap, isCancelled);
  if (snap.toolName == QLatin1String(kFeatureGetTool))
    return executeFeatureGet(snap, isCancelled);
  return failOutcome(QStringLiteral("unknown_tool"));
}

} // namespace paleo::agent::mapobs::detail
