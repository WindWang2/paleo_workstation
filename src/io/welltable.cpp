// 层：数据
#include "welltable.h"
#include "welltabletypes.h"
#include "welltableconvert.h"
#include "welllayerintervals.h" // .dat 分支委托 parse 侧文件级规范化层底界读取
#include "outsourceworkbook.h"
#include "welltabletext.h"
#include "sectiontopscsv.h"
#include "metadata/gdalreg_internal.h" // F1-4：幂等注册（worker 线程裸 GDALAllRegister 非线程安全）
#include <QByteArray>
#include <QFileInfo>
#include <QStringList>
#include <QtGlobal>
#include <gdal_priv.h>
#include <ogrsf_frmts.h>

namespace paleo::io {
namespace {
// FA-001 同口径的格数预算（SpreadsheetML/xlsx 4M 格）：挡「行数 × 列填充宽」
// 的乘积放大，矢量全读与文本/工作簿路径一致。
constexpr qint64 kMaxWellTableCells = 4'000'000;
// 预览与全量路径共用的层数闸（此前只有预览路径有）。
constexpr int kMaxWellTableLayers = 16;
WorkbookReadResult vectorOrText(const QString &path, int rowLimit = 1000001, bool *limited = nullptr,
                                const WellTableCancelCheck &cancel = {})
{
  WorkbookReadResult out;
  int sampledRows = 0;
  // issue-810：累计格数预算（与 SpreadsheetML/xlsx 的 4M 格同口径）——行数
  // 闸挡不住「行数 × 列填充宽」的乘积放大，宽表可把整表 QString 撑到 GB 级。
  qint64 cellBudget = kMaxWellTableCells;
  paleo::io_detail::ensureGdalRegistered();
  // finding-59：CPL 错误栈是进程全局的。上次失败留下的记录不能把这次好表拒掉。
  CPLErrorReset();
  auto *ds = static_cast<GDALDataset *>(GDALOpenEx(path.toUtf8().constData(), GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, nullptr, nullptr));
  if (!ds) { out.error = QStringLiteral("无法读取矢量或文本表：%1").arg(path); return out; }
  // issue-810：全量路径（readWellTable 正式导入）补层数闸——预览路径早就有
  // 16 层口径，正式路径此前完全裸奔（gpkg 几百层会整库读进来）。
  if (!limited && ds->GetLayerCount() > kMaxWellTableLayers)
  {
    out.error = QStringLiteral("矢量图层超过 %1 个，请拆分后导入：%2")
                    .arg(kMaxWellTableLayers)
                    .arg(path);
    GDALClose(ds);
    return out;
  }
  for (int i = 0; i < ds->GetLayerCount(); ++i) {
    if (limited && i >= kMaxWellTableLayers) { *limited = true; break; }
    auto *layer = ds->GetLayer(i);
    if (!layer) continue;
    WorkbookSheet sheet;
    sheet.name = QString::fromUtf8(layer->GetName());
    auto *def = layer->GetLayerDefn();
    for (int c = 0; c < def->GetFieldCount(); ++c)
      sheet.headers << QString::fromUtf8(def->GetFieldDefn(c)->GetNameRef());
    cellBudget -= sheet.headers.size();
    const bool points = wkbFlatten(layer->GetGeomType()) == wkbPoint;
    if (points) sheet.headers << QStringLiteral("__geometry_x") << QStringLiteral("__geometry_y");
    while (auto *f = layer->GetNextFeature()) {
      // P1-W5：行粒度协作取消——释放已取 feature/数据集后退出，不留半开句柄。
      if (cancel && cancel()) {
        OGRFeature::DestroyFeature(f);
        GDALClose(ds);
        out.cancelled = true;
        out.error = QStringLiteral("已取消读取：%1").arg(path);
        out.sheets.clear();
        return out;
      }
      QStringList row;
      for (int c = 0; c < def->GetFieldCount(); ++c) row << QString::fromUtf8(f->GetFieldAsString(c));
      if (points) {
        auto *g = f->GetGeometryRef();
        auto *p = g && wkbFlatten(g->getGeometryType()) == wkbPoint ? g->toPoint() : nullptr;
        row << (p ? QString::number(p->getX(), 'g', 17) : QString())
            << (p ? QString::number(p->getY(), 'g', 17) : QString());
      }
      sheet.rows << row;
      cellBudget -= qint64(row.size());
      ++sampledRows;
      OGRFeature::DestroyFeature(f);
      const bool overRows = (limited && sampledRows >= rowLimit) || sheet.rows.size() >= 1000001;
      if (overRows || cellBudget < 0) {
        if (limited) *limited = true;
        else out.error = cellBudget < 0
            ? QStringLiteral("井表累计单元格超过 %1 上限，请拆分后导入：%2").arg(kMaxWellTableCells).arg(path)
            : QStringLiteral("井表超过一百万行，请拆分后导入");
        break;
      }
    }
    // finding-59：遍历中途出错（坏层/IO 错）不能当正常结束——GDAL 的错误
    // 栈非空即说明这次读取不完整，静默部分导入会把坏文件当好数据收。
    if (!limited && CPLGetLastErrorType() != CE_None)
    {
      out.error = QStringLiteral("矢量层读取中途出错（可能文件损坏）：%1 — %2")
                      .arg(path, QString::fromUtf8(CPLGetLastErrorMsg()));
      out.sheets.clear();
      GDALClose(ds);
      return out;
    }
    out.sheets << sheet;
    if (out.format.isEmpty() && layer->GetSpatialRef()) {
      char *wkt = nullptr;
      layer->GetSpatialRef()->exportToWkt(&wkt);
      out.format = QString::fromUtf8(wkt);
      CPLFree(wkt);
    }
    if (limited && *limited) break;
  }
  GDALClose(ds);
  out.ok = out.error.isEmpty() && !out.sheets.isEmpty();
  return out;
}
}

QVector<WellTopRecord> readWellTableBases(const QString &path, QString *error)
{
  if (error) error->clear();
  const auto extension = QFileInfo(path).suffix().toLower();
  if (extension == "dat") {
    // finding-61/A-02 口径不变：64 MB 有界读与失败原因传播由 parse 侧
    // 文件级规范化层底界读取承载（#1027 批8 起 .dat 分支只是委托）。
    const auto intervals = readWellLayerIntervalsFile(path);
    if (!intervals.ok) {
      if (error) *error = intervals.error;
      return {};
    }
    return intervals.bases;
  }
  const auto workbook = extension == "xlsx" ? readWorkbook(path) : readWellDelimitedTable(path);
  // 底界收进 bases；顶界落进 scratch 后丢弃——单趟行解析同时产出两者，
  // 见 parseWellTableSheet 的 basesOut。
  WellTable scratch;
  QVector<WellTopRecord> bases;
  if (!workbook.ok) {
    // A-02：无表头是读完后的空底界。打不开、超限、容器损坏要报错，不能当成没有底界。
    const bool noHeader = workbook.error == QStringLiteral("井位文本没有可用表头");
    if (error && !noHeader)
      *error = workbook.error.isEmpty()
                   ? QStringLiteral("cannot read well table bases: %1").arg(path)
                   : workbook.error;
    return {};
  }
  for (const auto &sheet : workbook.sheets) {
    parseWellTableSheet(scratch, sheet, {}, &bases);
    if (!scratch.error.isEmpty()) {
      if (error) *error = scratch.error;
      return {};
    }
  }
  return bases;
}
bool isWellTableContainer(const QString &path)
{
  return QStringList{"xlsx", "gpkg", "shp", "geojson", "csv", "tsv", "txt"}.contains(QFileInfo(path).suffix().toLower());
}
static WellTable tableFromWorkbook(const WorkbookReadResult &wb, const QVariantMap &mapping,
                                   QVector<WellTopRecord> *bases = nullptr)
{
  WellTable out;
  if (bases) bases->clear();
  if (wb.format == QLatin1String(sectionTopsProfile)) return sectionTopsTable(wb);
  if (!wb.ok) {
    out.error = wb.error;
    // P1-W6：底层工作簿读取失败（损坏/超预算）与「读成功但不是井表」区分
    //——前者不能静默落入通用文件导入（见 classifyImportFileDetailed）。
    // 但「打不开的容器」是另一回事：GDAL/OGR 无法识别的坏 shp/dbf/gpkg
    // 属于「不是井表」，基线语义是继续走通用分类（族导入/外委参考），
    // 不能因容器拒读就拒收整个文件。容器损坏判定由调用方按扩展名细分。
    out.cancelled = wb.cancelled;
    out.containerBroken = !wb.cancelled;
    return out;
  }
  // 分层表的底界记录（与顶界同一趟行解析产出，见 parseWellTableSheet 的 basesOut）。
  QVector<WellTopRecord> layerBases;
  auto &parsedBases = bases ? *bases : layerBases;
  out.crs = mapping.value("crs").toString();
  if (!QStringList{"xlsx", "headerless", ""}.contains(wb.format) && out.crs.isEmpty()) out.crs = wb.format;
  for (const auto &sheet : wb.sheets) {
    out.sheets << sheet.name;
    if (!mapping.value("sheet").toString().isEmpty() && sheet.name != mapping.value("sheet").toString()) continue;
    // A point preview and its import must describe the same selected sheet.
    // Stratification workbooks still aggregate all compatible well sheets.
    // 井口表不把后续无关页并进来；但后页若是分层，仍要保留层位。
    if (out.type == QLatin1String("well_head")) {
      WellTable probe;
      parseWellTableSheet(probe, sheet, mapping);
      if (probe.type != QLatin1String("well_stratification")) continue;
    }
    if (out.columns.isEmpty()) out.columns = sheet.headers;
    // issue-796：底界与顶界在同一趟行解析里产出——此前分层表在这里解析一遍
    // 取 tops、下面再对全表解析一遍取 bases（两次全表扫描）。
    parseWellTableSheet(out, sheet, mapping, &parsedBases);
    if (!out.error.isEmpty())
      return out;
  }
  out.mapping.insert("crs", out.crs);
  if (wb.format == QLatin1String("headerless")) out.mapping.insert(QStringLiteral("headerless"), true);
  // 分层表的表头坐标列是附带信息（井位以井口表为准，下游只用井名+层位+深度）；
  // 源 CRS 未知时不因投影失败整表拒绝（paleo_comp_data 分层总表被
  // 「井点坐标系未知」拦死的回归）。#664 的空 CRS 硬闸保留给井口表——
  // 那里坐标是主数据。
  const bool stratIncidentalHeads =
      out.type == QLatin1String("well_stratification") && out.crs.isEmpty();
  if (!stratIncidentalHeads &&
      !projectWellCoordinates(&out.heads, out.crs, mapping.value("projectCrs").toString(), &out.error)) return out;
  if (out.type.isEmpty()) out.error = QStringLiteral("未识别到井名与坐标，或层位与深度列，请调整字段对应关系");
  if (out.type == QLatin1String("well_stratification")) {
    out.normalized = writeWellLayerTable(out.tops, parsedBases);
  }
  else {
    out.normalized = writeWellHeadTable(out.heads);
  }
  return out;
}
WellTable readWellTable(const QString &path, const QVariantMap &mapping, const WellTableCancelCheck &cancel)
{
  return readWellTable(path, mapping, nullptr, cancel);
}
WellTable readWellTable(const QString &path, const QVariantMap &mapping, QVector<WellTopRecord> *bases,
                        const WellTableCancelCheck &cancel)
{
  const auto ext = QFileInfo(path).suffix().toLower();
  if (QStringList{"csv", "tsv", "txt", "dat"}.contains(ext)) {
    auto wb = readWellDelimitedTable(path);
    // readWellDelimitedTable 不接收取消谓词：读完后补一道检查，取消时丢弃整表。
    if (cancel && cancel()) {
      wb.ok = false;
      wb.cancelled = true;
      wb.error = QStringLiteral("已取消读取：%1").arg(path);
      wb.sheets.clear();
    }
    return tableFromWorkbook(wb, mapping, bases);
  }
  return tableFromWorkbook(ext == "xlsx" ? readWorkbook(path, cancel)
                                         : vectorOrText(path, 1000001, nullptr, cancel),
                           mapping, bases);
}
WellTable previewWellTable(const QString &path, const QVariantMap &mapping)
{
  const auto ext = QFileInfo(path).suffix().toLower(); bool limited = false;
  const auto deferred = [&] { WellTable out; out.scanLimited = true; out.mapping = mapping; out.crs = mapping.value("crs").toString(); return out; };
  WorkbookReadResult workbook;
  if (QStringList{"csv", "tsv", "txt", "dat"}.contains(ext)) workbook = previewWellDelimitedTable(path, &limited);
  else if (ext == "xlsx") {
    workbook = previewXlsxWorkbook(path, &limited);
    if (limited && !workbook.ok && workbook.error.isEmpty()) return deferred();
  } else {
    if (!QStringList{"shp", "gpkg"}.contains(ext) && QFileInfo(path).size() > 2 * 1024 * 1024) {
      return deferred();
    }
    workbook = vectorOrText(path, 201, &limited);
  }
  for (auto &sheet : workbook.sheets) if (sheet.rows.size() > 200) {
    sheet.rows.resize(200); sheet.rowNumbers.resize(qMin(sheet.rowNumbers.size(), qsizetype(200))); limited = true;
  }
  auto out = tableFromWorkbook(workbook, mapping); out.scanLimited = limited;
  if (limited && out.crs.isEmpty()) out.crs = mapping.value("crs").toString();
  if (limited && out.mapping.isEmpty()) out.mapping = mapping;
  if (limited && out.heads.isEmpty() && out.tops.isEmpty()) out.error.clear();
  return out;
}
}
