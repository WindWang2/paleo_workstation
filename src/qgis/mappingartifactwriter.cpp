// 层：QGIS 封装
#include "mappingartifactwriter.h"
#include "mappingfeatureidentity.h"
#include "../algorithms/projectgeotiff.h"
#include "../catalog/datacatalog.h"
#include "../metadata/atomicfile.h"
#include "../domain/faciescatalog.h"
#include "../services/canonicalfilepath.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QFile>
#include <QVector>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QUuid>
#include <cmath>
#include <limits>
#include <memory>
#include <cpl_string.h>
#include <gdal.h>
#include <ogr_spatialref.h>
#include <qgsattributetableconfig.h>
#include <qgsfeature.h>
#include <qgsvectorlayer.h>
#include <qgswkbtypes.h>
#include <qgscategorizedsymbolrenderer.h>
#include <qgscoordinatetransform.h>
#include <qgsexpression.h>
#include <qgsfillsymbol.h>
#include <qgsfillsymbollayer.h>
#include <qgsgeometry.h>
#include <qgslinesymbol.h>
#include <qgsmarkersymbol.h>
#include <qgsmarkersymbollayer.h>
#include <qgspalettedrasterrenderer.h>
#include <qgspallabeling.h>
#include <qgsproject.h>
#include <qgsproperty.h>
#include <qgsproviderregistry.h>
#include <qgsrasterlayer.h>
#include <qgsspatialindex.h>
#include <qgsvectordataprovider.h>
#include <qgsvectorfilewriter.h>
#include <qgsvectorlayer.h>
#include <qgsvectorlayerlabeling.h>

#include <qgstextbuffersettings.h>
#include <qgstextformat.h>
#include <ogr_api.h>
#include <ogr_srs_api.h>
namespace MappingArtifactWriter {
bool emptyFacies(const QString &path, const QVariantList &facies, QString *error, const QString &crsWkt) {
  QgsVectorLayer layer("MultiPolygon", "empty-facies", "memory");
  layer.setCrs(QgsCoordinateReferenceSystem::fromWkt(crsWkt.isEmpty() ? DataCatalog::localGridCrsWkt() : crsWkt));
  if (!layer.isValid() || !layer.dataProvider()->addAttributes({QgsField("facies_code", QMetaType::Type::Int)})) {
    if (error) *error = QObject::tr("无法建立空白相面");
    return false;
  }
  layer.updateFields();
  return MappingFeatureIdentity::ensure(&layer, error) && syncFaciesAttributes(&layer, facies, error) && vectorSnapshot(&layer, path, error);
}

void restoreRasterCrs(QgsMapLayer *layer) {
  auto *raster = qobject_cast<QgsRasterLayer *>(layer);
  if (!raster) {
    restoreVectorCrs(layer);
    return;
  }
  // 每层对象只探测一次（#483）：previewmapcanvas 的 add/insert/setLayers 三个
  // 入口都会触发本函数，同一层反复上图此前即反复 GDALOpen 磁盘探测。标记
  // 挂在层对象上，层重建（重新 instantiate）时自然重置。
  if (layer->property("paleoRasterCrsProbed").toBool())
    return;
  layer->setProperty("paleoRasterCrsProbed", true);
  // source 可能带 provider 选项串（QGIS 栅格 URI 惯例 "?opt=v"）——
  // GDALOpen 不认识 QGIS URI 选项，带整串就打不开（#483 静默失效）。
  // decodeUri 实测只摘它认识的键、未知选项原样留在 path 里，故再手动
  // 剥一次 '?' 起的选项段。
  QString path = raster->source();
  const QVariantMap decoded = QgsProviderRegistry::instance()->decodeUri(
      QStringLiteral("gdal"), path);
  const QString decodedPath = decoded.value(QStringLiteral("path")).toString();
  if (!decodedPath.isEmpty())
    path = decodedPath;
  if (const int query = path.indexOf(QLatin1Char('?')); query >= 0)
    path.truncate(query);
  GDALDatasetH ds =
      GDALOpen(path.toUtf8().constData(), GA_ReadOnly);
  if (!ds)
    return;
  const char *stored = GDALGetMetadataItem(ds, "PALEO_CRS_WKT", nullptr);
  auto wkt = stored ? QString::fromUtf8(stored) : QString();
  GDALClose(ds);
  // 老层位 TIFF 未保存原始 WKT，GeoTIFF 将 EDATUM 降成 Unknown。
  // Paleo 命名的局部网格仍采用工程约定，恢复后才能匹配显式配准操作。
  if (wkt.isEmpty() && raster->crs().type() == Qgis::CrsType::Engineering &&
      raster->crs().toWkt().contains(QStringLiteral("Paleo local engineering grid")))
    wkt = DataCatalog::localGridCrsWkt();
  const auto crs = QgsCoordinateReferenceSystem::fromWkt(wkt);
  if (!wkt.isEmpty() && crs.isValid())
    raster->setCrs(crs);
}

void restoreVectorCrs(QgsMapLayer *layer) {
  auto *vector = qobject_cast<QgsVectorLayer *>(layer);
  if (!vector)
    return;
  // 老 GeoPackage 的 WKT1 LOCAL_CS 丢失 EDATUM 名称，按规范网格名称恢复。
  // 已是规范 WKT 时跳过 setCrs——
  // QgsMapLayer::setCrs 无条件发 crsChanged，重复调用会多余触发下游重算。
  const auto canonical = QgsCoordinateReferenceSystem::fromWkt(DataCatalog::localGridCrsWkt());
  if (vector->crs().type() == Qgis::CrsType::Engineering &&
      vector->crs() != canonical && canonical.isValid() &&
      vector->crs().toWkt().contains(QStringLiteral("Paleo local engineering grid")))
    vector->setCrs(canonical);
}

bool raster(const QString &path, const QVector<int> &cells, int cols, int rows,
            const QRectF &extent, QString *error) {
  return raster(path, cells, cols, rows, extent, QString(), error);
}

bool raster(const QString &path, const QVector<int> &cells, int cols, int rows,
            const QRectF &extent, const QString &crsWkt, QString *error) {
  if (cells.size() != cols * rows || extent.isEmpty()) {
    if (error)
      *error = QObject::tr("预测网格为空或尺寸不匹配");
    return false;
  }
  GDALAllRegister();
  // L-10（#588 B.13 同族）：GTiff 建库即截断既有产物——先写 .partial 再
  // 原子落名；中途失败（磁盘满/IO 错）保持旧产物原样，不留半截文件。
  const QString partial = path + QStringLiteral(".partial");
  GDALDatasetH ds = ProjectGeoTiff::create(partial, cols, rows, GDT_Int32);
  if (!ds) {
    if (error)
      *error = QObject::tr("无法创建预测栅格");
    return false;
  }
  double transform[] = {
      extent.left(),          extent.width() / cols, 0, extent.bottom(), 0,
      -extent.height() / rows};
  const QString effectiveCrs = !crsWkt.trimmed().isEmpty() ? crsWkt : DataCatalog::localGridCrsWkt();
  bool ok =
      GDALSetGeoTransform(ds, transform) == CE_None &&
      GDALSetProjection(
          ds, effectiveCrs.toUtf8().constData()) == CE_None;
  // GeoTIFF's keys cannot represent a named engineering datum. Preserve the
  // exact CRS in the TIFF metadata as well, so QGIS needs no sidecar file.
  ok = ok &&
       GDALSetMetadataItem(ds, "PALEO_CRS_WKT",
                           effectiveCrs.toUtf8().constData(),
                           nullptr) == CE_None;
  auto band = GDALGetRasterBand(ds, 1);
  ok = ok && GDALSetRasterNoDataValue(band, -9999) == CE_None;
  ok = ok && GDALRasterIO(band, GF_Write, 0, 0, cols, rows,
                          const_cast<int *>(cells.constData()), cols, rows,
                          GDT_Int32, 0, 0) == CE_None;
  ok = GDALClose(ds) == CE_None && ok;
  if (ok && !paleoReplaceFile(partial, path))
    ok = false;
  // 写中途失败（GeoTransform/投影/RasterIO/落名）不留半截 .partial——目录
  // 随后整册登记版本时杂物入库（同族口径：io/horizonbinner 全失败路径删）。
  if (!ok)
    QFile::remove(partial);
  if (!ok && error)
    *error = QObject::tr("写入预测栅格失败");
  return ok;
}
bool points(const QString &path, const QVariantList &points, QString *error) {
  return MappingArtifactWriter::points(path,points,DataCatalog::localGridCrsWkt(),error);
}
bool points(const QString &path,const QVariantList &points,const QString &crs,QString *error) {
  QgsCoordinateReferenceSystem reference;
  if(!crs.isEmpty()&&!reference.createFromUserInput(crs)){
    if(error)*error=QObject::tr("井点成果坐标系无效");return false;
  }
  QJsonArray features;
  for (const auto &v : points) {
    auto props = v.toMap();
    if (props.value(MappingFeatureIdentity::UidField).toString().trimmed().isEmpty())
      props.insert(MappingFeatureIdentity::UidField,
                   QUuid::createUuid().toString(QUuid::WithoutBraces));
    bool xOk = false, yOk = false;
    const double x = props.take("x").toDouble(&xOk), y = props.take("y").toDouble(&yOk);
    QJsonValue geometry(QJsonValue::Null);
    if (xOk && yOk && std::isfinite(x) && std::isfinite(y))
      geometry = QJsonObject{{"type", "Point"}, {"coordinates", QJsonArray{x, y}}};
    features.append(QJsonObject{
        {"type", "Feature"},
        {"geometry", geometry},
        {"properties", QJsonObject::fromVariantMap(props)}});
  }
  QJsonObject root{
      {"type", "FeatureCollection"},
      {"features", features},
      {"crs",
       QJsonObject{{"type", "name"},
                   {"properties",
                    QJsonObject{{"name",crs.isEmpty()?DataCatalog::localGridCrsWkt():crs}}}}}};
  QSaveFile file(path);
  const auto bytes = QJsonDocument(root).toJson();
  if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() ||
      !file.commit()) {
    if (error)
      *error = file.errorString();
    return false;
  }
  return true;
}

namespace {
enum class PointFieldType { Unknown, Boolean, Integer, LongInteger, Real, Text, Json };

PointFieldType pointFieldType(const QVariant &value) {
  if (value.isNull())
    return PointFieldType::Unknown;
  switch (value.typeId()) {
    case QMetaType::Bool: return PointFieldType::Boolean;
    case QMetaType::Int: return PointFieldType::Integer;
    case QMetaType::UInt:
    case QMetaType::LongLong: return PointFieldType::LongInteger;
    case QMetaType::ULongLong:
      return value.toULongLong() <= qulonglong(std::numeric_limits<qlonglong>::max())
                 ? PointFieldType::LongInteger : PointFieldType::Text;
    case QMetaType::Float:
    case QMetaType::Double: return PointFieldType::Real;
    case QMetaType::QVariantMap:
    case QMetaType::QVariantList:
    case QMetaType::QStringList: return PointFieldType::Json;
    default: return PointFieldType::Text;
  }
}

QMap<QString, PointFieldType> pointFields(const QVariantList &points) {
  QMap<QString, PointFieldType> types{{MappingFeatureIdentity::UidField, PointFieldType::Text}};
  for (const auto &value : points) {
    const auto point = value.toMap();
    for (auto it = point.cbegin(); it != point.cend(); ++it) {
      if (it.key() == "x" || it.key() == "y" || it.key() == MappingFeatureIdentity::UidField)
        continue;
      auto &type = types[it.key()];
      const auto next = pointFieldType(it.value());
      if (type == PointFieldType::Unknown)
        type = next;
      else if (next != PointFieldType::Unknown && next != type)
        type = type <= PointFieldType::Real && next <= PointFieldType::Real
                   ? qMax(type, next) : PointFieldType::Text;
    }
  }
  return types;
}

bool createPointFields(OGRLayerH layer, const QMap<QString, PointFieldType> &fields) {
  for (auto it = fields.cbegin(); it != fields.cend(); ++it) {
    const auto type = it.value();
    OGRFieldType ogrType = OFTString;
    if (type == PointFieldType::Boolean || type == PointFieldType::Integer)
      ogrType = OFTInteger;
    else if (type == PointFieldType::LongInteger)
      ogrType = OFTInteger64;
    else if (type == PointFieldType::Real)
      ogrType = OFTReal;
    const auto field = OGR_Fld_Create(it.key().toUtf8().constData(), ogrType);
    if (type == PointFieldType::Boolean)
      OGR_Fld_SetSubType(field, OFSTBoolean);
    else if (type == PointFieldType::Json)
      OGR_Fld_SetSubType(field, OFSTJSON);
    const auto result = OGR_L_CreateField(layer, field, false);
    OGR_Fld_Destroy(field);
    if (result != OGRERR_NONE)
      return false;
  }
  return true;
}

void setPointField(OGRFeatureH feature, int index, PointFieldType type, const QVariant &value) {
  if (value.isNull() || (pointFieldType(value) == PointFieldType::Real && !std::isfinite(value.toDouble())))
    return;
  switch (type) {
    case PointFieldType::Boolean:
    case PointFieldType::Integer:
      OGR_F_SetFieldInteger(feature, index, value.toInt());
      break;
    case PointFieldType::LongInteger:
      OGR_F_SetFieldInteger64(feature, index, value.toLongLong());
      break;
    case PointFieldType::Real:
      OGR_F_SetFieldDouble(feature, index, value.toDouble());
      break;
    default: {
      const auto json = QJsonDocument::fromVariant(value);
      const auto text = json.isNull() ? value.toString().toUtf8() : json.toJson(QJsonDocument::Compact);
      OGR_F_SetFieldString(feature, index, text.constData());
    }
  }
}

bool appendPoint(OGRLayerH layer, QVariantMap point, const QMap<QString, PointFieldType> &fields) {
  std::unique_ptr<void, decltype(&OGR_F_Destroy)> feature(OGR_F_Create(OGR_L_GetLayerDefn(layer)), &OGR_F_Destroy);
  if (!feature)
    return false;
  bool xOk = false, yOk = false;
  const double x = point.value("x").toDouble(&xOk), y = point.value("y").toDouble(&yOk);
  // QgsVectorFileWriter substitutes POINT EMPTY for absent geometry. Keep the
  // SQL NULL so consumers still recognize a prediction for an unlocated well.
  if (xOk && yOk && std::isfinite(x) && std::isfinite(y)) {
    const auto geometry = OGR_G_CreateGeometry(wkbPoint);
    if (!geometry)
      return false;
    OGR_G_SetPoint_2D(geometry, 0, x, y);
    if (OGR_F_SetGeometryDirectly(feature.get(), geometry) != OGRERR_NONE)
      return false;
  }
  auto uid = point.value(MappingFeatureIdentity::UidField).toString();
  if (uid.trimmed().isEmpty())
    uid = QUuid::createUuid().toString(QUuid::WithoutBraces);
  point.insert(MappingFeatureIdentity::UidField, uid);
  int index = 0;
  for (auto it = fields.cbegin(); it != fields.cend(); ++it)
    setPointField(feature.get(), index++, it.value(), point.value(it.key()));
  return OGR_L_CreateFeature(layer, feature.get()) == OGRERR_NONE;
}
} // namespace

bool pointGeoPackage(const QString &path, const QVariantList &points,
                     const QString &crs, QString *error) {
  QgsCoordinateReferenceSystem reference;
  if (!reference.createFromUserInput(crs.isEmpty() ? DataCatalog::localGridCrsWkt() : crs)) {
    if (error) *error = QObject::tr("井点成果坐标系无效");
    return false;
  }
  QTemporaryDir staging(QFileInfo(path).absolutePath() + QStringLiteral("/.points-XXXXXX"));
  if (!staging.isValid()) {
    if (error) *error = staging.errorString();
    return false;
  }
  const auto tempPath = staging.filePath(QStringLiteral("features.gpkg"));
  const auto fields = pointFields(points);
  GDALAllRegister();
  const auto driver = GDALGetDriverByName("GPKG");
  char **creationOptions = CSLSetNameValue(nullptr, "CRS_WKT_EXTENSION", "YES");
  const auto ds = driver ? GDALCreate(driver, tempPath.toUtf8().constData(), 0, 0, 0, GDT_Unknown, creationOptions)
                         : nullptr;
  CSLDestroy(creationOptions);
  if (!ds) {
    if (error) *error = QObject::tr("无法创建井点 GeoPackage：%1").arg(path);
    return false;
  }

  const auto names = fields.keys();
  QString fid = QStringLiteral("fid"), geom = QStringLiteral("geom");
  while (names.contains(fid, Qt::CaseInsensitive)) fid.prepend(QLatin1Char('_'));
  while (names.contains(geom, Qt::CaseInsensitive)) geom.prepend(QLatin1Char('_'));
  char **layerOptions = CSLSetNameValue(nullptr, "FID", fid.toUtf8().constData());
  layerOptions = CSLSetNameValue(layerOptions, "GEOMETRY_NAME", geom.toUtf8().constData());
  const auto srs = OSRNewSpatialReference(nullptr);
  const auto wkt = reference.toWkt(Qgis::CrsWktVariant::Wkt2_2019).toUtf8();
  const auto layer = srs && OSRSetFromUserInputEx(srs, wkt.constData(), OGRSpatialReference::SET_FROM_USER_INPUT_LIMITATIONS_get()) == OGRERR_NONE
                         ? GDALDatasetCreateLayer(ds, "features", srs, wkbPoint, layerOptions) : nullptr;
  if (srs) OSRDestroySpatialReference(srs);
  CSLDestroy(layerOptions);

  bool written = layer && GDALDatasetStartTransaction(ds, false) == OGRERR_NONE && createPointFields(layer, fields);
  for (const auto &point : points) {
    if (!written)
      break;
    written = appendPoint(layer, point.toMap(), fields);
  }
  written = written && GDALDatasetCommitTransaction(ds) == OGRERR_NONE;
  if (GDALClose(ds) != CE_None || !written || !paleoReplaceFile(tempPath, path)) {
    if (error) *error = QObject::tr("无法保存井点 GeoPackage：%1").arg(path);
    return false;
  }
  return true;
}

// Added features reuse provider fids. Copy the edit view and drop fid so the
// snapshot insert does not collide, while still keeping uncommitted edits.
QgsVectorLayer *snapshotEditView(QgsVectorLayer *layer, std::unique_ptr<QgsVectorLayer> *owned, QString *error) {
  if (!layer->isEditable()) return layer;
  const auto uri = QgsWkbTypes::displayString(layer->wkbType());
  owned->reset(new QgsVectorLayer(uri, QStringLiteral("edit-view"), QStringLiteral("memory")));
  auto *copy = owned->get();
  if (!copy || !copy->isValid() || !copy->dataProvider()) {
    if (error) *error = QObject::tr("无法复制正在编辑的图件");
    return nullptr;
  }
  copy->setCrs(layer->crs());
  QgsFields stored;
  for (const auto &field : layer->fields()) {
    const auto name = field.name();
    if (name.compare(QStringLiteral("fid"), Qt::CaseInsensitive) == 0) continue;
    stored.append(field);
  }
  copy->dataProvider()->addAttributes(stored.toList());
  copy->updateFields();
  // #1098：图层对象只能在所属线程使用，无法整表搬到后台。按字段下标映射
  // 并分批 addFeatures，避免按名查找和一次性堆出全表。
  QVector<int> sourceIndex(copy->fields().count(), -1);
  for (int i = 0; i < copy->fields().count(); ++i)
    sourceIndex[i] = layer->fields().indexOf(copy->fields().at(i).name());
  QgsFeatureList rows;
  rows.reserve(512);
  QgsFeature feature;
  auto features = layer->getFeatures();
  while (features.nextFeature(feature)) {
    QgsFeature row(copy->fields());
    for (int i = 0; i < copy->fields().count(); ++i) {
      const int src = sourceIndex.at(i);
      if (src >= 0)
        row.setAttribute(i, feature.attribute(src));
    }
    row.setGeometry(feature.geometry());
    rows << row;
    if (rows.size() >= 512) {
      if (!copy->dataProvider()->addFeatures(rows)) {
        if (error) *error = QObject::tr("无法复制正在编辑的图件");
        return nullptr;
      }
      rows.clear();
    }
  }
  if (!rows.isEmpty() && !copy->dataProvider()->addFeatures(rows)) {
    if (error) *error = QObject::tr("无法复制正在编辑的图件");
    return nullptr;
  }
  return copy;
}

bool vectorSnapshot(QgsVectorLayer *layer, const QString &path,
                    QString *error) {
  if (!layer || !layer->isValid()) {
    if (error)
      *error = QObject::tr("矢量图层无效");
    return false;
  }
  const auto sourcePath = paleo::canonicalLocalFilePath(QFileInfo(layer->source().section(QLatin1Char('|'), 0, 0)));
  const auto destinationPath = paleo::canonicalLocalFilePath(QFileInfo(path));
  if (!sourcePath.isEmpty() && sourcePath == destinationPath) {
    if (error) *error = QObject::tr("图件快照必须使用新文件，不能覆盖来源版本");
    return false;
  }
  std::unique_ptr<QgsVectorLayer> editView;
  auto *source = snapshotEditView(layer, &editView, error);
  if (!source) return false;
  QgsVectorFileWriter::SaveVectorOptions options;
  options.driverName = QStringLiteral("GPKG");
  options.layerName = QStringLiteral("features");
  options.fileEncoding = QStringLiteral("UTF-8");
  const bool saved = QgsVectorFileWriter::writeAsVectorFormatV3(
             source, path, QgsCoordinateTransformContext(), options, error) ==
         QgsVectorFileWriter::NoError;
  if (!saved) return false;
  // Identity normalization applies to the new snapshot only. In particular,
  // exporting a legacy or published layer never modifies its source provider.
  bool identified = false;
  {
    QgsVectorLayer snapshot(path + QStringLiteral("|layername=features"),
                            QStringLiteral("snapshot"), QStringLiteral("ogr"));
    identified = MappingFeatureIdentity::ensure(&snapshot, error);
  }
  if (!identified) QFile::remove(path);
  return identified;
}
QVariantList constraintGeometries(const QString &path, QString *error) {
  QgsVectorLayer layer(path, QStringLiteral("constraints"),
                       QStringLiteral("ogr"));
  if (!layer.isValid()) {
    if (error)
      *error = QObject::tr(
          "请选择有效的线矢量文件（GeoPackage / GeoJSON / Shapefile）");
    return {};
  }
  const auto crs =
      QgsCoordinateReferenceSystem::fromWkt(DataCatalog::localGridCrsWkt());
  if (!layer.crs().isValid() || layer.crs() != crs) {
    if (error)
      *error = QObject::tr("约束线必须采用本工程的局部米制坐标；请先完成配准");
    return {};
  }
  QVariantList records;
  auto iterator = layer.getFeatures();
  QgsFeature f;
  while (iterator.nextFeature(f)) {
    const auto geometry = f.geometry();
    if (geometry.isEmpty() || geometry.type() != Qgis::GeometryType::Line ||
        !geometry.isGeosValid()) {
      if (error)
        *error = QObject::tr("约束文件包含无效几何，未导入");
      return {};
    }
    records.append(geometry.asWkt());
  }
  if (records.isEmpty() && error)
    *error = QObject::tr("约束文件没有线要素");
  return records;
}
bool syncFaciesAttributes(QgsVectorLayer *layer, const QVariantList &facies,
                          QString *error) {
  if (!layer || layer->fields().indexOf("facies_code") < 0)
    return true;
  if (!MappingFeatureIdentity::ensure(layer, error))
    return false;
  const bool own = !layer->isEditable();
  if (own && !layer->startEditing()) {
    if (error)
      *error = QObject::tr("无法编辑相属性");
    return false;
  }
  layer->beginEditCommand(QObject::tr("同步相、亚相、微相属性"));
  bool ok = true;
  for (const auto &name :
       {"facies_name", "subfacies", "microfacies", "facies_label", "texture"})
    if (layer->fields().indexOf(name) < 0)
      ok = layer->addAttribute(QgsField(name, QMetaType::Type::QString)) && ok;
  if (layer->fields().indexOf("facies_intervals") >= 0) {
    if (layer->fields().indexOf("predicted_facies") < 0)
      ok = layer->addAttribute(QgsField("predicted_facies", QMetaType::Type::QString)) && ok;
    for (const auto &name : {"dominant_facies", "predicted_dominant", "dominant_thickness_md", "dominant_ratio", "facies_ratio", "facies_composition", "tie"})
      if (const int index = layer->fields().indexOf(name); index >= 0)
        ok = layer->deleteAttribute(index) && ok;
  }
  auto it = layer->getFeatures();
  QgsFeature feature;
  while (ok && it.nextFeature(feature)) {
    // #419：迭代中嵌套 getFeature 对部分 provider 会重置游标/跳行——
    // 改后的 facies_code 从写入集本身追踪，不再回读图层。
    QVariant code = feature.attribute("facies_code");
    const int assignment = feature.fields().indexOf("assignment_status");
    if (assignment >= 0 && feature.fields().indexOf("well_suggestion") >= 0) {
      const auto previous = feature.attribute(assignment).toString();
      if (!code.isNull() && code.toInt() != feature.attribute("well_suggestion").toInt() && previous != "manual")
        ok = layer->changeAttributeValue(feature.id(), assignment, "manual") && ok;
    }
    if (layer->fields().indexOf("facies_intervals") >= 0) {
      QVariantMap source;
      for (int i = 0; i < feature.fields().size(); ++i)
        source.insert(feature.fields().at(i).name(), feature.attribute(i));
      // 属性表直接改编码时，空值状态也同步到最终预测相。
      source.insert("prediction_status", code.isNull()
          ? QStringLiteral("未预测") : QStringLiteral("已修订"));
      const auto final = FaciesCatalog::formationPrediction(source, facies);
      for (auto a = final.cbegin(); a != final.cend(); ++a) {
        const int index = layer->fields().indexOf(a.key());
        if (index >= 0) ok = layer->changeAttributeValue(feature.id(), index, a.value()) && ok;
        if (a.key() == QLatin1String("facies_code"))
          code = a.value();
      }
    }
    const auto attrs =
        FaciesCatalog::attributes(facies, code);
    for (auto a = attrs.cbegin(); a != attrs.cend(); ++a)
      ok = layer->changeAttributeValue(
               feature.id(), layer->fields().indexOf(a.key()),
               code.isNull() && layer->fields().indexOf("facies_intervals") >= 0
                   ? (a.key() == "facies_label" ? QVariant(QObject::tr("未预测")) : QVariant()) : a.value()) && ok;
  }
  if (!ok) {
    layer->destroyEditCommand();
    if (own)
      layer->rollBack();
    if (error)
      *error = QObject::tr("同步相属性失败");
    return false;
  }
  layer->endEditCommand();
  if (own && !layer->commitChanges()) {
    if (error)
      *error = layer->commitErrors().join("；");
    layer->rollBack();
    return false;
  }
  return true;
}
int defaultFaciesLabelMode(const QgsVectorLayer *layer) {
  return layer && layer->geometryType() == Qgis::GeometryType::Polygon ? 2 : 3;
}
void applyFaciesLabels(QgsVectorLayer *layer, int mode) {
  if (!layer || (layer->geometryType() != Qgis::GeometryType::Polygon &&
                 layer->geometryType() != Qgis::GeometryType::Point))
    return;
  mode = std::clamp(mode, 0, 4);
  layer->setCustomProperty("paleo/faciesLabelMode", mode);
  if (!mode) {
    layer->setLabelsEnabled(false);
    layer->triggerRepaint();
    return;
  }
  auto field = [layer](const QString &name) {
    return layer->fields().indexOf(name) < 0
               ? QStringLiteral("NULL")
               : QStringLiteral("nullif(trim(to_string(%1)), '')")
                     .arg(QgsExpression::quotedColumnRef(name));
  };
  const QString identifier =
      QStringLiteral("coalesce(%1, %2, %3, to_string($id))")
          .arg(field("name"), field("id"), field("fid"));
  const QString defaultFacies =
      QStringLiteral("coalesce(%1, %2, %3, %4, %5)")
          .arg(field("facies_label"), field("microfacies"), field("subfacies"),
               field("facies_name"),
               QgsExpression::quotedString(QObject::tr("其他 / 未分类")));
  QString facies = layer->customProperty("paleo/faciesDisplayExpression", defaultFacies).toString();
  if (layer->fields().indexOf("prediction_status") >= 0)
    facies = QStringLiteral("CASE WHEN \"prediction_status\" = %1 THEN %1 ELSE (%2) END")
        .arg(QgsExpression::quotedString(QObject::tr("未预测")), facies);
  // 分级区间标注（连续单因素来源的相面）：回答“这块是砂地比多少”。
  // 首类无下界（≤ max）、末类无上界（≥ min）；无值域字段的层回退相名。
  const bool hasRange = layer->fields().indexOf("value_min") >= 0 &&
                        layer->fields().indexOf("value_max") >= 0;
  const QString interval = hasRange
      ? QStringLiteral(
            "CASE WHEN %1 IS NOT NULL AND %2 IS NOT NULL THEN "
            "format_number(%1, 2) || ' – ' || format_number(%2, 2) "
            "WHEN %1 IS NOT NULL THEN '≥ ' || format_number(%1, 2) "
            "WHEN %2 IS NOT NULL THEN '≤ ' || format_number(%2, 2) "
            "ELSE (%3) END")
            .arg(QgsExpression::quotedColumnRef("value_min"),
                 QgsExpression::quotedColumnRef("value_max"), facies)
      : QString();
  QgsPalLayerSettings settings;
  if (layer->fields().indexOf("facies_intervals") >= 0)
    settings.priority = 10;
  settings.isExpression = true;
  settings.fieldName =
      mode == 1   ? identifier
      : mode == 2 ? facies
      : mode == 4 ? (hasRange ? interval : facies)
                  : QStringLiteral("CASE WHEN (%1) = (%2) THEN (%2) "
                                   "ELSE (%1) || '\n' || (%2) END")
                        .arg(identifier, facies);
  settings.placement = layer->geometryType() == Qgis::GeometryType::Point
                           ? Qgis::LabelPlacement::OrderedPositionsAroundPoint
                           : Qgis::LabelPlacement::OverPoint;
  QgsTextFormat format;
  format.setFont(QFont(QStringLiteral("IBM Plex Sans SC"), 9));
  format.setSize(9);
  format.setSizeUnit(Qgis::RenderUnit::Points);
  format.setColor(QColor("#24303E"));
  QgsTextBufferSettings buffer;
  buffer.setEnabled(true);
  buffer.setSize(.8);
  buffer.setColor(Qt::white);
  format.setBuffer(buffer);
  settings.setFormat(format);
  // 文字标注不画底衬，直接压在相面上（2026-10-11 用户口径「标注不需要
  // 背景」）。字号随画布比例尺自适应：@map_scale 数据定义（1:2.5万≈15pt、
  // 1:50万≈6pt），与 qgisstyleservice 井位标记同一写法，缩放时标注跟随
  // 图面大小变化而不是固定屏幕点号。
  settings.dataDefinedProperties().setProperty(
      QgsPalLayerSettings::Property::Size,
      QgsProperty::fromExpression(QStringLiteral(
          "clamp(6.0, scale_linear(@map_scale, 25000, 500000, 15.0, 6.0), "
          "15.0)")));
  layer->setLabeling(new QgsVectorLayerSimpleLabeling(settings));
  layer->setLabelsEnabled(true);
  layer->triggerRepaint();
}

void applyFaciesEdge(QgsSymbol *symbol, const QColor &fillColor) {
  if (!symbol || symbol->type() != Qgis::SymbolType::Fill)
    return;
  // 相面边缘：填充色同系加深一档描边（数据符号色，不入 UI token）。
  // MergedFeatureRenderer 先把同相图斑合成一体化再画——描边落在每个相
  // 块的外轮廓上，正是「每个相的边缘」。
  const QColor edge = fillColor.darker(160);
  bool stroked = false;
  for (int i = 0; i < symbol->symbolLayerCount(); ++i) {
    auto *fill =
        dynamic_cast<QgsSimpleFillSymbolLayer *>(symbol->symbolLayer(i));
    if (!fill)
      continue;
    fill->setStrokeStyle(Qt::SolidLine);
    fill->setStrokeColor(edge);
    fill->setStrokeWidth(0.3);
    fill->setStrokeWidthUnit(Qgis::RenderUnit::Millimeters);
    stroked = true;
  }
  if (!stroked) {
    // SVG 纹理填充不含描边层——追加一个只画轮廓的符号层（透明填充）。
    auto *outline = new QgsSimpleFillSymbolLayer();
    outline->setBrushStyle(Qt::NoBrush);
    outline->setStrokeStyle(Qt::SolidLine);
    outline->setStrokeColor(edge);
    outline->setStrokeWidth(0.3);
    outline->setStrokeWidthUnit(Qgis::RenderUnit::Millimeters);
    symbol->appendSymbolLayer(outline);
  }
}

void applyFaciesStyle(QgsMapLayer *layer, const QVariantList &facies) {
  if (auto *vector = qobject_cast<QgsVectorLayer *>(layer)) {
    if (vector->fields().indexOf("facies_code") < 0)
      return;
    // Older immutable products can expose names in their attribute tables
    // without rewriting their source files. Copies materialize these fields.
    const auto fallbackAttributes = FaciesCatalog::attributes({}, QVariant());
    for (auto a = fallbackAttributes.cbegin(); a != fallbackAttributes.cend();
         ++a) {
      if (vector->fields().indexOf(a.key()) >= 0 ||
          vector->customProperty("paleoLayerId")
              .toString()
              .startsWith("draft."))
        continue;
      QString expression = QStringLiteral("CASE ");
      for (const auto &v : facies) {
        auto f = v.toMap();
        expression +=
            QStringLiteral("WHEN \"facies_code\" = %1 THEN %2 ")
                .arg(QgsExpression::quotedValue(f.value("code")),
                     QgsExpression::quotedValue(
                         FaciesCatalog::attributes(facies, f.value("code"))
                             .value(a.key())));
      }
      expression += QStringLiteral("ELSE %1 END")
                        .arg(QgsExpression::quotedValue(a.value()));
      if (facies.isEmpty())
        expression = QgsExpression::quotedValue(a.value());
      vector->addExpressionField(expression,
                                 QgsField(a.key(), QMetaType::Type::QString));
    }
    QgsCategoryList categories;
    for (const auto &value : facies) {
      const auto f = FaciesCatalog::appearance(value.toMap());
      QgsSymbol *symbol = QgsSymbol::defaultSymbol(vector->geometryType());
      if (!symbol)
        continue;
      const bool point = vector->geometryType() == Qgis::GeometryType::Point;
      // 预测点与相面、井道共用分类的纹理底色；圆点保留白色描边。
      const auto faciesColor = QColor(f.value("color").toString());
      symbol->setColor(faciesColor.isValid() ? faciesColor : QColor(QStringLiteral("#9AA7B4")));
      const auto texture =
          FaciesCatalog::fillPath(f.value("texture").toString());
      if (!texture.isEmpty() && !point) {
        if (vector->geometryType() == Qgis::GeometryType::Polygon)
          symbol->changeSymbolLayer(0, new QgsSVGFillSymbolLayer(texture, 10));
      }
      // 相面除填充外还要能看见每个相的边缘（2026-10-11 用户口径）。
      if (vector->geometryType() == Qgis::GeometryType::Polygon)
        applyFaciesEdge(symbol, QColor(f.value("color").toString()));
      if (point) {
        auto *marker = static_cast<QgsMarkerSymbol *>(symbol);
        marker->setSize(3.2);
        if (!texture.isEmpty()) {
          auto *fill = new QgsFillSymbol();
          auto *pattern = new QgsSVGFillSymbolLayer(texture, 2.0);
          pattern->setColor(faciesColor);
          fill->changeSymbolLayer(0, pattern);
          auto *outline = new QgsSimpleFillSymbolLayer();
          outline->setBrushStyle(Qt::NoBrush);
          outline->setStrokeColor(Qt::white);
          outline->setStrokeWidth(0.3);
          outline->setStrokeWidthUnit(Qgis::RenderUnit::Millimeters);
          fill->appendSymbolLayer(outline);
          auto *circle = new QgsFilledMarkerSymbolLayer(Qgis::MarkerShape::Circle, 3.2);
          circle->setSubSymbol(fill);
          marker->changeSymbolLayer(0, circle);
        }
        if (auto *simple =
                dynamic_cast<QgsSimpleMarkerSymbolLayer *>(marker->symbolLayer(0))) {
          simple->setStrokeColor(QColor(QStringLiteral("#FFFFFF")));
          simple->setStrokeWidth(0.6);
        }
      }
      categories.append(QgsRendererCategory(f.value("code"), symbol,
                                            f.value("name").toString()));
    }
    // A default category includes both NULL and codes missing from the schema.
    auto *fallback = QgsSymbol::defaultSymbol(vector->geometryType());
    if (fallback) {
      const bool point = vector->geometryType() == Qgis::GeometryType::Point;
      fallback->setColor(QColor(QStringLiteral("#9AA7B4")));
      if (vector->geometryType() == Qgis::GeometryType::Polygon)
        applyFaciesEdge(fallback, QColor(QStringLiteral("#9AA7B4")));
      if (point) {
        auto *marker = static_cast<QgsMarkerSymbol *>(fallback);
        marker->setSize(3.2);
        if (auto *simple =
                dynamic_cast<QgsSimpleMarkerSymbolLayer *>(marker->symbolLayer(0))) {
          simple->setStrokeColor(QColor(QStringLiteral("#FFFFFF")));
          simple->setStrokeWidth(0.6);
        }
      }
      categories.append(QgsRendererCategory(QVariant(), fallback,
                                            vector->fields().indexOf("prediction_status") >= 0
                                                ? QObject::tr("未预测") : QObject::tr("其他 / 未分类")));
    }
    vector->setRenderer(
        new QgsCategorizedSymbolRenderer("facies_code", categories));
    applyFaciesLabels(vector,
                      vector->customProperty("paleo/faciesLabelMode",
                                             defaultFaciesLabelMode(vector))
                          .toInt());
    const QStringList names{"facies_code", "facies_name",  "subfacies",
                            "microfacies", "facies_label", "texture", "facies_evidence", "prediction_status", "prediction_reason", "predicted_facies"};
    const QStringList labels{QObject::tr("相编码"),   QObject::tr("相"),
                             QObject::tr("亚相"),     QObject::tr("微相"),
                             QObject::tr("类别名称"), QObject::tr("纹理"), QObject::tr("解释证据"), QObject::tr("预测状态"), QObject::tr("未预测原因"), QObject::tr("预测相")};
    for (int i = 0; i < names.size(); ++i)
      if (int index = vector->fields().indexOf(names[i]); index >= 0)
        vector->setFieldAlias(index, labels[i]);
    if (vector->fields().indexOf("facies_intervals") >= 0) {
      // 原版 QGIS 属性表只展示一列最终相；历史图件不改写源文件。
      if (vector->fields().indexOf("predicted_facies") < 0)
        vector->addExpressionField("CASE WHEN \"facies_code\" IS NULL THEN NULL ELSE \"facies_label\" END",
                                  QgsField("predicted_facies", QMetaType::Type::QString));
      vector->setFieldAlias(vector->fields().indexOf("predicted_facies"), QObject::tr("预测相"));
      if (!vector->customProperty("paleo/finalPredictionTableConfigured").toBool()) {
        auto config = vector->attributeTableConfig();
        config.update(vector->fields());
        auto columns = config.columns();
        const QSet<QString> hidden{
            "facies_name", "subfacies", "microfacies", "facies_label", "texture",
            "facies_intervals", "predicted_intervals", "formation_intervals",
            "dominant_facies", "predicted_dominant", "dominant_thickness_md",
            "dominant_ratio", "facies_ratio", "facies_composition", "tie"};
        for (auto &column : columns)
          if (hidden.contains(column.name)) column.hidden = true;
        config.setColumns(columns);
        vector->setAttributeTableConfig(config);
        vector->setCustomProperty("paleo/finalPredictionTableConfigured", true);
      }
    }
  } else if (auto *raster = qobject_cast<QgsRasterLayer *>(layer)) {
    QgsPalettedRasterRenderer::ClassData classes;
    QSet<int> defined;
    for (const auto &value : facies) {
      const auto f = value.toMap();
      defined.insert(f.value("code").toInt());
      classes.append(QgsPalettedRasterRenderer::Class(
          f.value("code").toInt(), QColor(f.value("color").toString()),
          f.value("name").toString()));
    }
    for (const auto &entry : QgsPalettedRasterRenderer::classDataFromRaster(
             raster->dataProvider(), 1))
      if (!defined.contains(int(entry.value)))
        classes.append(QgsPalettedRasterRenderer::Class(
            entry.value, QColor("#9AA7B4"),
            QObject::tr("未归类（%1）").arg(entry.value)));
    raster->setRenderer(
        new QgsPalettedRasterRenderer(raster->dataProvider(), 1, classes));
  }
  if (layer)
    layer->triggerRepaint();
}
} // namespace MappingArtifactWriter

#include <algorithm>
#include <cmath>
#include <limits>
#include <qgsrasterblock.h>
#include <qgsrasterdataprovider.h>

bool MappingArtifactWriter::composeRaster(
    const QString &path, const QList<QgsMapLayer *> &layers,
    const QVariantList &facies, const QList<double> &thresholds,
    const QSet<QString> &continuous, QString *error,
    const std::function<bool()> &cancelled,
    const std::function<void(double)> &progress, ComposeReceipt *receipt) {
  auto reject = [error](const QString &s) {
    if (error)
      *error = s;
    return false;
  };
  if (layers.isEmpty() || facies.isEmpty())
    return reject(QObject::tr("请选择编图输入与相分类"));
  QList<int> codes;
  for (const auto &f : facies)
    codes << f.toMap().value("code").toInt();
  if (!continuous.isEmpty() &&
      (thresholds.size() != codes.size() - 1 ||
       !std::is_sorted(thresholds.begin(), thresholds.end()) ||
       std::adjacent_find(thresholds.begin(), thresholds.end()) !=
           thresholds.end()))
    return reject(
        QObject::tr("连续单因素需要按相类别顺序填写 N−1 个严格递增分相阈值"));
  for (double t : thresholds)
    if (!std::isfinite(t))
      return reject(QObject::tr("分相阈值必须为有限数值"));
  QgsRectangle extent;
  int cols = 64, rows = 64;
  const auto crs =
      QgsCoordinateReferenceSystem::fromWkt(DataCatalog::localGridCrsWkt());
  for (auto *l : layers) {
    if (!l || !l->isValid() || l->crs() != crs)
      return reject(QObject::tr("所有编图输入须使用本工程局部米制坐标"));
    if (auto *r = qobject_cast<QgsRasterLayer *>(l)) {
      extent = r->extent();
      cols = r->width();
      rows = r->height();
      break;
    }
  }
  if (extent.isEmpty()) {
    for (auto *l : layers)
      extent.combineExtentWith(l->extent());
    if (extent.width() < 1 || extent.height() < 1)
      extent.grow(100);
  }
  if (cols <= 0 || rows <= 0 || qint64(cols) * rows > 4 * 1024 * 1024)
    return reject(QObject::tr("编图网格超过 400 万像元，请先裁剪输入范围"));
  QVector<int> output(cols * rows, -9999);
  if (receipt) {
    receipt->winningCells = QList<qint64>(layers.size(), 0);
    receipt->totalCells = qint64(cols) * rows;
    receipt->decidedCells = 0;
    // 网格定案后钉入回执：重放/影响分析必须按同一网格取样（X2）。
    receipt->xMin = extent.xMinimum();
    receipt->yMin = extent.yMinimum();
    receipt->xMax = extent.xMaximum();
    receipt->yMax = extent.yMaximum();
    receipt->cols = cols;
    receipt->rows = rows;
  }
  int layerIndex = 0;
  for (auto *l : layers) {
    if (cancelled && cancelled())
      return reject(QObject::tr("已取消"));
    const double baseProgress = 95.0 * layerIndex++ / layers.size();
    if (progress)
      progress(baseProgress);
    if (l->crs() != crs)
      return reject(QObject::tr("编图输入坐标不一致，请先配准"));
    if (auto *r = qobject_cast<QgsRasterLayer *>(l)) {
      std::unique_ptr<QgsRasterBlock> block(
          r->dataProvider()->block(1, extent, cols, rows));
      if (!block || !block->isValid())
        return reject(QObject::tr("无法读取编图栅格"));
      const bool numeric = continuous.contains(l->id());
      for (int i = 0; i < output.size(); ++i) {
        if (i % 4096 == 0) {
          if (cancelled && cancelled())
            return reject(QObject::tr("已取消"));
          if (progress)
            progress(baseProgress + 95.0 * i / output.size() / layers.size());
        }
        if (block->isNoData(i))
          continue;
        const double v = block->value(i);
        if (!std::isfinite(v))
          continue;
        const int code = numeric ? codes[std::upper_bound(thresholds.begin(),
                                                          thresholds.end(), v) -
                                         thresholds.begin()]
                                 : int(std::round(v));
        if (!numeric && (std::abs(v - code) > 1e-6 || !codes.contains(code)))
          return reject(QObject::tr(
              "相栅格含当前层位未定义的编码；请统一相分类或将其作为参考图"));
        if (output[i] == -9999) {
          output[i] = code;
          if (receipt)
            ++receipt->winningCells[layerIndex - 1];
        }
      }
    } else if (auto *v = qobject_cast<QgsVectorLayer *>(l)) {
      if (v->geometryType() != Qgis::GeometryType::Point ||
          v->fields().indexOf("facies_code") < 0)
        return reject(QObject::tr("自动融合支持相栅格、单因素栅格与预测相点；已"
                                  "有相面请用“复制底图并编辑”"));
      QgsSpatialIndex index;
      QHash<QgsFeatureId, int> pointCodes;
      QgsFeatureId pointId = 0;
      QgsFeature f;
      auto it = v->getFeatures();
      while (it.nextFeature(f)) {
        if (cancelled && cancelled())
          return reject(QObject::tr("已取消"));
        if (f.attribute("facies_code").isNull())
          continue;
        if (f.geometry().isEmpty())
          continue;
        int code = f.attribute("facies_code").toInt();
        if (!codes.contains(code))
          return reject(QObject::tr("相点含当前层位未定义的编码"));
        auto g = f.geometry().centroid();
        QgsFeature indexed(++pointId);
        indexed.setGeometry(g);
        index.addFeature(indexed);
        pointCodes.insert(pointId, code);
      }
      if (pointCodes.isEmpty())
        return reject(QObject::tr("预测相点为空"));
      // Categorical nearest-neighbour: never interpolate numeric facies codes.
      for (int y = 0; y < rows; ++y) {
        if (cancelled && cancelled())
          return reject(QObject::tr("已取消"));
        if (progress)
          progress(baseProgress + 95.0 * y / rows / layers.size());
        for (int x = 0; x < cols; ++x) {
          int i = y * cols + x;
          if (output[i] != -9999)
            continue;
          QgsPointXY p(extent.xMinimum() + (x + .5) * extent.width() / cols,
                       extent.yMaximum() - (y + .5) * extent.height() / rows);
          const auto nearest = index.nearestNeighbor(p, 1);
          const int code =
              nearest.isEmpty()
                      ? -9999
                      : pointCodes.value(
                            *std::min_element(nearest.cbegin(), nearest.cend()),
                            -9999);
          if (code != -9999 && receipt)
            ++receipt->winningCells[layerIndex - 1];
          output[i] = code;
        }
      }
    }
  }
  if (cancelled && cancelled())
    return reject(QObject::tr("已取消"));
  if (progress)
    progress(95);
  if (receipt)
    for (const auto cell : output)
      if (cell != -9999)
        ++receipt->decidedCells;
  return raster(path, output, cols, rows,
                QRectF(extent.xMinimum(), extent.yMinimum(), extent.width(),
                       extent.height()),
                error);
}
