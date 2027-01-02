// 层：QGIS 封装
#include "agentmapobservation_internal.h"

#include <QJsonArray>
#include <QJsonObject>

#include <qgscoordinatetransform.h>
#include <qgsexception.h>

#include <algorithm>
#include <cmath>

namespace paleo::agent::mapobs::detail {
namespace {

bool openAxisAlignedRaster(const ObservationSnapshot &snap,
                           UniqueGdalDataset *outDs,
                           double outGt[6],
                           QString *outErr) {
  UniqueGdalDataset ds;
  if (!snap.sublayerName.isEmpty()) {
    if (snap.sourceFormat.compare(QLatin1String("gpkg"), Qt::CaseInsensitive) == 0) {
      const QByteArray tableOpt = QByteArray("TABLE=") + snap.sublayerName.toUtf8();
      const char *const openOpts[] = {tableOpt.constData(), nullptr};
      ds.reset(GDALOpenEx(snap.filePath.toUtf8().constData(),
                          GDAL_OF_RASTER | GDAL_OF_READONLY, nullptr, openOpts, nullptr));
    } else {
      // 非 GPKG 多子数据集栅格暂不支持按 sublayerName 选择：fail-closed，
      // 避免静默打开默认表/首个子数据集读错数据（QG-01-F05）。
      *outErr = QStringLiteral("unsupported_raster_sublayer");
      return false;
    }
  } else {
    ds.reset(GDALOpenEx(snap.filePath.toUtf8().constData(),
                        GDAL_OF_RASTER | GDAL_OF_READONLY, nullptr, nullptr, nullptr));
  }
  if (!ds) {
    *outErr = QStringLiteral("layer_source_open_failed");
    return false;
  }
  double gt[6]{};
  if (GDALGetGeoTransform(ds.get(), gt) != CE_None) {
    *outErr = QStringLiteral("unsupported_raster_geotransform");
    return false;
  }
  for (int i = 0; i < 6; ++i) {
    if (!std::isfinite(gt[i])) {
      *outErr = QStringLiteral("unsupported_raster_geotransform");
      return false;
    }
  }
  if (gt[1] == 0.0 || gt[5] == 0.0 || std::abs(gt[2]) > 0.0 || std::abs(gt[4]) > 0.0) {
    *outErr = QStringLiteral("unsupported_raster_geotransform");
    return false;
  }
  std::copy(gt, gt + 6, outGt);
  *outDs = std::move(ds);
  return true;
}

bool valueMatchesNoData(double rawVal,
                        bool hasGdalNoData,
                        double gdalNoData,
                        bool float32Band,
                        const QList<QgsRasterRange> &userRanges) {
  if (!std::isfinite(rawVal))
    return true;
  if (hasGdalNoData) {
    if (std::isnan(gdalNoData) && std::isnan(rawVal))
      return true;
    // #165：Float32 波段经 GDT_Float64 读出的像元是 (double)(float) 值，元数据
    // double nodata 先钳到 float 再比。
    const double noDataCmp =
        float32Band ? static_cast<double>(static_cast<float>(gdalNoData)) : gdalNoData;
    if (rawVal == noDataCmp)
      return true;
  }
  for (const QgsRasterRange &range : userRanges) {
    if (range.contains(rawVal))
      return true;
  }
  return false;
}

QJsonObject inspectBandMeta(const ObservationSnapshot &snap, GDALDatasetH ds, int bandIndex) {
  GDALRasterBandH bandH = GDALGetRasterBand(ds, bandIndex);
  if (!bandH) {
    return QJsonObject{{QStringLiteral("band"), bandIndex},
                       {QStringLiteral("error"), QStringLiteral("invalid_band")}};
  }
  int hasNoData = 0;
  const double nodata = GDALGetRasterNoDataValue(bandH, &hasNoData);
  int hasScale = 0;
  double scale = GDALGetRasterScale(bandH, &hasScale);
  if (!hasScale) scale = 1.0;
  int hasOffset = 0;
  double offset = GDALGetRasterOffset(bandH, &hasOffset);
  if (!hasOffset) offset = 0.0;
  const char *unitRaw = GDALGetRasterUnitType(bandH);
  const QString unit = unitRaw ? QString::fromUtf8(unitRaw) : QString();
  const GDALDataType dtype = GDALGetRasterDataType(bandH);
  const QString dtypeName = QString::fromUtf8(GDALGetDataTypeName(dtype));
  const char *descRaw = GDALGetDescription(bandH);
  const QString desc = descRaw ? QString::fromUtf8(descRaw) : QString();
  const QString colorInterp =
      QString::fromUtf8(GDALGetColorInterpretationName(GDALGetRasterColorInterpretation(bandH)));

  GDALColorTableH ct = GDALGetRasterColorTable(bandH);
  const int paletteCount = ct ? GDALGetColorEntryCount(ct) : 0;
  char **catNames = GDALGetRasterCategoryNames(bandH);

  const bool isClusterHint = snap.customStyleFamily == QLatin1String("cluster") ||
                             snap.customStyleFamily == QLatin1String("facies");
  const bool categorical = paletteCount > 0 || catNames != nullptr || isClusterHint;

  QJsonArray catSummary;
  if (catNames) {
    for (int i = 0; catNames[i] != nullptr && i < 64; ++i)
      catSummary.append(QJsonObject{{QStringLiteral("value"), i},
                                    {QStringLiteral("label"), QString::fromUtf8(catNames[i])}});
  } else if (ct && paletteCount > 0) {
    const int limit = std::min(paletteCount, 64);
    for (int i = 0; i < limit; ++i) {
      const GDALColorEntry *ce = GDALGetColorEntry(ct, i);
      if (ce) {
        catSummary.append(QJsonObject{
            {QStringLiteral("value"), i},
            {QStringLiteral("rgba"), QJsonArray{ce->c1, ce->c2, ce->c3, ce->c4}}});
      }
    }
  }

  QJsonArray userRangesJson;
  if (bandIndex < snap.userNoDataPerBand.size()) {
    for (const QgsRasterRange &r : snap.userNoDataPerBand[bandIndex]) {
      userRangesJson.append(QJsonObject{{QStringLiteral("min"), r.min()},
                                        {QStringLiteral("max"), r.max()}});
    }
  }

  QJsonObject ndObj{{QStringLiteral("present"), hasNoData != 0},
                    {QStringLiteral("is_nan"), hasNoData != 0 && std::isnan(nodata)}};
  ndObj.insert(QStringLiteral("value"),
               (hasNoData != 0 && std::isfinite(nodata)) ? QJsonValue(nodata) : QJsonValue(QJsonValue::Null));

  return QJsonObject{
      {QStringLiteral("band"), bandIndex},
      {QStringLiteral("data_type"), dtypeName},
      {QStringLiteral("description"), desc},
      {QStringLiteral("color_interpretation"), colorInterp},
      {QStringLiteral("nodata"), ndObj},
      {QStringLiteral("user_nodata_ranges"), userRangesJson},
      {QStringLiteral("scale"), scale},
      {QStringLiteral("offset"), offset},
      {QStringLiteral("unit"), unit},
      {QStringLiteral("semantics"),
       QJsonObject{{QStringLiteral("kind"), categorical ? QStringLiteral("categorical")
                                                        : QStringLiteral("continuous")},
                   {QStringLiteral("has_color_table"), paletteCount > 0},
                   {QStringLiteral("palette_count"), paletteCount},
                   {QStringLiteral("categories_summary"), catSummary}}},
  };
}

WorkerOutcome executeRasterSchema(const ObservationSnapshot &snap) {
  UniqueGdalDataset ds;
  double gt[6]{};
  QString openErr;
  if (!openAxisAlignedRaster(snap, &ds, gt, &openErr))
    return failOutcome(openErr);

  const int page = snap.arguments.contains(QStringLiteral("page"))
                       ? snap.arguments.value(QStringLiteral("page")).toInt()
                       : 1;
  const int pageSize = snap.arguments.contains(QStringLiteral("page_size"))
                           ? snap.arguments.value(QStringLiteral("page_size")).toInt()
                           : std::min(kDefaultSchemaPageSize, 32);

  const int totalBands = GDALGetRasterCount(ds.get());
  const int startBand = (page - 1) * pageSize + 1;
  const int endBand = std::min(totalBands, startBand + pageSize - 1);

  QJsonArray bandsJson;
  for (int b = startBand; b <= endBand; ++b)
    bandsJson.append(inspectBandMeta(snap, ds.get(), b));

  QJsonObject payload = basePayload(snap);
  payload.insert(QStringLiteral("layer_kind"), QStringLiteral("raster"));
  payload.insert(QStringLiteral("title"), snap.title);
  payload.insert(QStringLiteral("horizon"), snap.horizon);
  payload.insert(QStringLiteral("provider"), snap.provider);
  payload.insert(QStringLiteral("source_format"), snap.sourceFormat);
  payload.insert(QStringLiteral("version_binding"), snap.versionBinding);
  payload.insert(QStringLiteral("clean_state"), snap.cleanState);
  payload.insert(QStringLiteral("crs"), serializeCrsInfo(snap.layerCrs, snap.crsProvenance));
  payload.insert(QStringLiteral("extent"), serializeExtent(snap.layerExtent, snap.layerCrs.authid()));
  payload.insert(QStringLiteral("width"), snap.rasterWidth);
  payload.insert(QStringLiteral("height"), snap.rasterHeight);
  payload.insert(QStringLiteral("band_count"), totalBands);
  payload.insert(QStringLiteral("has_geotransform"), true);
  payload.insert(QStringLiteral("geotransform_type"), QStringLiteral("axis_aligned"));
  payload.insert(QStringLiteral("pixel_size"),
                 QJsonObject{{QStringLiteral("x"), gt[1]}, {QStringLiteral("y"), gt[5]}});
  payload.insert(QStringLiteral("supported_methods"), QJsonArray{QStringLiteral("nearest")});
  payload.insert(QStringLiteral("max_points_per_call"), kMaxSamplePoints);
  payload.insert(QStringLiteral("bands_total"), totalBands);
  payload.insert(QStringLiteral("page"), page);
  payload.insert(QStringLiteral("page_size"), pageSize);
  payload.insert(QStringLiteral("has_more"), endBand < totalBands);
  payload.insert(QStringLiteral("bands"), bandsJson);
  return WorkerOutcome{true, {}, {}, {}, payload};
}

struct BandState {
  int band = 1;
  GDALRasterBandH handle = nullptr;
  bool hasNoData = false;
  double noData = 0.0;
  double scale = 1.0;
  double offset = 0.0;
  QString unit;
  QList<QgsRasterRange> userNoData;
};

WorkerOutcome executeSampleRaster(const ObservationSnapshot &snap,
                                  const std::function<bool()> &isCancelled) {
  QString crsErr;
  const QString crsLabel = snap.arguments.value(QStringLiteral("crs")).toString().trimmed();
  const QgsCoordinateReferenceSystem queryCrs = parseExplicitCrs(crsLabel, &crsErr);
  if (!queryCrs.isValid())
    return failOutcome(crsErr, QStringLiteral("crs"));

  QgsCoordinateTransform xform(queryCrs, snap.layerCrs, snap.transformContext);
  if (queryCrs != snap.layerCrs && !xform.isValid())
    return failOutcome(QStringLiteral("crs_transform_failed"), QStringLiteral("crs"));

  UniqueGdalDataset ds;
  double gt[6]{};
  QString openErr;
  if (!openAxisAlignedRaster(snap, &ds, gt, &openErr))
    return failOutcome(openErr);

  const int totalBands = GDALGetRasterCount(ds.get());
  const int width = GDALGetRasterXSize(ds.get());
  const int height = GDALGetRasterYSize(ds.get());

  QVector<BandState> bands;
  QSet<int> seenBands;
  const QJsonArray reqBands = snap.arguments.value(QStringLiteral("bands")).toArray();
  for (const QJsonValue &bv : reqBands) {
    const int b = bv.toInt();
    if (b < 1 || b > totalBands)
      return failOutcome(QStringLiteral("invalid_band"), QStringLiteral("bands"));
    if (seenBands.contains(b))
      continue;
    seenBands.insert(b);
    GDALRasterBandH bh = GDALGetRasterBand(ds.get(), b);
    if (!bh)
      return failOutcome(QStringLiteral("invalid_band"), QStringLiteral("bands"));
    int hasNd = 0, hasScale = 0, hasOff = 0;
    const double nd = GDALGetRasterNoDataValue(bh, &hasNd);
    double sc = GDALGetRasterScale(bh, &hasScale);
    if (!hasScale) sc = 1.0;
    double off = GDALGetRasterOffset(bh, &hasOff);
    if (!hasOff) off = 0.0;
    const char *u = GDALGetRasterUnitType(bh);
    const QList<QgsRasterRange> ur =
        b < snap.userNoDataPerBand.size() ? snap.userNoDataPerBand[b] : QList<QgsRasterRange>{};
    bands.append({b, bh, hasNd != 0, nd, sc, off, u ? QString::fromUtf8(u) : QString(), ur});
  }

  QJsonArray bandsMeta;
  for (const BandState &bs : bands) {
    bandsMeta.append(QJsonObject{
        {QStringLiteral("band"), bs.band},
        {QStringLiteral("unit"), bs.unit},
        {QStringLiteral("scale"), bs.scale},
        {QStringLiteral("offset"), bs.offset},
        {QStringLiteral("has_nodata"), bs.hasNoData},
        {QStringLiteral("nodata"),
         (bs.hasNoData && std::isfinite(bs.noData)) ? QJsonValue(bs.noData)
                                                    : QJsonValue(QJsonValue::Null)},
    });
  }

  const QJsonArray pts = snap.arguments.value(QStringLiteral("points")).toArray();
  QJsonArray samplesJson;
  for (int idx = 0; idx < pts.size(); ++idx) {
    if (isCancelled())
      return failOutcome(QStringLiteral("observation_cancelled"));
    const QJsonObject p = pts[idx].toObject();
    const QgsPointXY inPt(p.value(QStringLiteral("x")).toDouble(),
                          p.value(QStringLiteral("y")).toDouble());

    QJsonObject sampleEntry{
        {QStringLiteral("index"), idx},
        {QStringLiteral("input"),
         QJsonObject{{QStringLiteral("x"), inPt.x()}, {QStringLiteral("y"), inPt.y()}}},
    };
    if (p.contains(QStringLiteral("id")))
      sampleEntry.insert(QStringLiteral("id"), p.value(QStringLiteral("id")).toString());

    QgsPointXY rasterPt;
    if (!transformPointStrict(inPt, queryCrs, snap.layerCrs, snap.transformContext, &rasterPt)) {
      sampleEntry.insert(QStringLiteral("status"), QStringLiteral("crs_transform_failed"));
      sampleEntry.insert(QStringLiteral("in_bounds"), false);
      sampleEntry.insert(QStringLiteral("values"), QJsonArray{});
      samplesJson.append(sampleEntry);
      continue;
    }

    sampleEntry.insert(
        QStringLiteral("raster_coords"),
        QJsonObject{{QStringLiteral("x"), rasterPt.x()}, {QStringLiteral("y"), rasterPt.y()}});

    const double px = (rasterPt.x() - gt[0]) / gt[1];
    const double py = (rasterPt.y() - gt[3]) / gt[5];
    const bool finitePx = std::isfinite(px) && std::isfinite(py);
    const double fx = finitePx ? std::floor(px) : -1.0;
    const double fy = finitePx ? std::floor(py) : -1.0;
    const bool inBounds = finitePx && fx >= 0.0 && fy >= 0.0 &&
                          fx < static_cast<double>(width) &&
                          fy < static_cast<double>(height);
    const int col = inBounds ? static_cast<int>(fx) : -1;
    const int row = inBounds ? static_cast<int>(fy) : -1;
    sampleEntry.insert(QStringLiteral("in_bounds"), inBounds);

    QJsonArray valuesJson;
    if (!inBounds) {
      sampleEntry.insert(QStringLiteral("status"), QStringLiteral("out_of_bounds"));
      for (const BandState &bs : bands) {
        valuesJson.append(QJsonObject{
            {QStringLiteral("band"), bs.band},
            {QStringLiteral("status"), QStringLiteral("out_of_bounds")},
            {QStringLiteral("is_nodata"), false},
            {QStringLiteral("raw_value"), QJsonValue::Null},
            {QStringLiteral("value"), QJsonValue::Null},
            {QStringLiteral("unit"), bs.unit},
        });
      }
      sampleEntry.insert(QStringLiteral("values"), valuesJson);
      samplesJson.append(sampleEntry);
      continue;
    }

    sampleEntry.insert(QStringLiteral("status"), QStringLiteral("ok"));
    sampleEntry.insert(QStringLiteral("pixel"),
                       QJsonObject{{QStringLiteral("col"), col}, {QStringLiteral("row"), row}});
    for (const BandState &bs : bands) {
      double rawVal = 0.0;
      const CPLErr ioErr =
          GDALRasterIO(bs.handle, GF_Read, col, row, 1, 1, &rawVal, 1, 1, GDT_Float64, 0, 0);
      if (ioErr != CE_None) {
        valuesJson.append(QJsonObject{
            {QStringLiteral("band"), bs.band},
            {QStringLiteral("status"), QStringLiteral("read_error")},
            {QStringLiteral("is_nodata"), false},
            {QStringLiteral("raw_value"), QJsonValue::Null},
            {QStringLiteral("value"), QJsonValue::Null},
            {QStringLiteral("unit"), bs.unit},
        });
        continue;
      }
      if (valueMatchesNoData(rawVal, bs.hasNoData, bs.noData,
                             GDALGetRasterDataType(bs.handle) == GDT_Float32,
                             bs.userNoData)) {
        valuesJson.append(QJsonObject{
            {QStringLiteral("band"), bs.band},
            {QStringLiteral("status"), QStringLiteral("nodata")},
            {QStringLiteral("is_nodata"), true},
            {QStringLiteral("raw_value"), QJsonValue::Null},
            {QStringLiteral("value"), QJsonValue::Null},
            {QStringLiteral("unit"), bs.unit},
        });
      } else {
        const double scaledVal = rawVal * bs.scale + bs.offset;
        valuesJson.append(QJsonObject{
            {QStringLiteral("band"), bs.band},
            {QStringLiteral("status"), QStringLiteral("ok")},
            {QStringLiteral("is_nodata"), false},
            {QStringLiteral("raw_value"), rawVal},
            {QStringLiteral("value"), std::isfinite(scaledVal) ? QJsonValue(scaledVal)
                                                               : QJsonValue(QJsonValue::Null)},
            {QStringLiteral("unit"), bs.unit},
        });
      }
    }
    sampleEntry.insert(QStringLiteral("values"), valuesJson);
    samplesJson.append(sampleEntry);
  }

  QJsonObject payload = basePayload(snap);
  payload.insert(QStringLiteral("method"), QStringLiteral("nearest"));
  payload.insert(QStringLiteral("query_crs"), crsLabel);
  payload.insert(QStringLiteral("raster_crs"), snap.layerCrs.authid());
  payload.insert(QStringLiteral("bands"), bandsMeta);
  payload.insert(QStringLiteral("point_count"), pts.size());
  payload.insert(QStringLiteral("samples"), samplesJson);
  return WorkerOutcome{true, {}, {}, {}, payload};
}

} // namespace

WorkerOutcome executeRasterObservation(const ObservationSnapshot &snap,
                                       const std::function<bool()> &isCancelled) {
  if (snap.toolName == QLatin1String(kSchemaTool))
    return executeRasterSchema(snap);
  if (snap.toolName == QLatin1String(kSampleRasterTool))
    return executeSampleRaster(snap, isCancelled);
  return failOutcome(QStringLiteral("unknown_tool"));
}

} // namespace paleo::agent::mapobs::detail
