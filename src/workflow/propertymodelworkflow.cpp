// 层：功能
#include "propertymodelworkflow.h"
#include "workflowerrors_internal.h"

#include "../catalog/datacatalog.h"
#include "../io/lasparser.h"
#include "../io/projectwelllogread.h"
#include "../services/jobrunner.h"
#include "../services/projectdata.h"
#include "../services/welllogset.h"
#include "derivedassets.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>
#include <QVariantMap>

#include <gdal.h>
#include <cpl_conv.h>
#include <ogr_api.h>

#include <algorithm>
#include <cmath>
#include <limits>

// PR-2.1：匿名命名空间辅助并入 propertymodelworkflow_internal.h，供拆分 TU 共用。
#include "propertymodelworkflow_internal.h"

PropertyModelWorkflow::PropertyModelWorkflow(DataCatalog *catalog, const QString &projectDir,
                                             QObject *parent)
  : QObject(parent)
  , m_catalog(catalog)
  , m_projectDir(projectDir)
{
}

void PropertyModelWorkflow::rebind(DataCatalog *catalog, const QString &projectDir)
{
  m_catalog = catalog;
  m_projectDir = projectDir;
}

bool PropertyModelWorkflow::loadSurface(const QString &path, paleo::stratgrid::SurfaceGrid *out,
                                        QString *error)
{
  if (!out)
  {
    setError(error, QStringLiteral("层位输出为空"));
    return false;
  }
  *out = paleo::stratgrid::SurfaceGrid{};
  GDALAllRegister();
  GDALDatasetH ds = GDALOpen(path.toUtf8().constData(), GA_ReadOnly);
  if (!ds)
  {
    setError(error, QStringLiteral("读不了层位栅格 %1").arg(path));
    return false;
  }
  const int cols = GDALGetRasterXSize(ds);
  const int rows = GDALGetRasterYSize(ds);
  double gt[6] = {0, 1, 0, 0, 0, 1};
  if (GDALGetGeoTransform(ds, gt) != CE_None)
  {
    GDALClose(ds);
    setError(error, QStringLiteral("层位栅格没有地理参考（no georeference）：%1").arg(path));
    return false;
  }
  if (GDALGetRasterCount(ds) < 1 || cols < 1 || rows < 1)
  {
    GDALClose(ds);
    setError(error, QStringLiteral("层位栅格 %1 没有波段").arg(path));
    return false;
  }
  // #415 同族：cols*rows int 乘法溢出——回绕后 resize 按小数组分配、
  // GDALRasterIO 按真实维度写即越界。预算同 mapping/depthconversion 的 4M 闸。
  const qint64 cells = static_cast<qint64>(cols) * rows;
  if (cells > 4000000LL)
  {
    GDALClose(ds);
    setError(error, QStringLiteral("层位栅格 %1 超出像元预算（%2 格 > 4M）").arg(path).arg(cells));
    return false;
  }
  const double skew = std::max(std::fabs(gt[2]), std::fabs(gt[4]));
  const double scale = 1.0 + std::fabs(gt[1]) + std::fabs(gt[5]);
  if (skew > 1e-6 * scale)
  {
    GDALClose(ds);
    setError(error, QStringLiteral("旋转或错切栅格本轮不支持：%1").arg(path));
    return false;
  }
  if (!(gt[1] > 0.0) || gt[5] == 0.0)
  {
    GDALClose(ds);
    setError(error, QStringLiteral("层位像元尺寸非法：%1").arg(path));
    return false;
  }
  GDALRasterBandH band = GDALGetRasterBand(ds, 1);
  int flag = 0;
  const double nodata = GDALGetRasterNoDataValue(band, &flag);
  std::vector<float> z(static_cast<std::size_t>(cells));
  const CPLErr rc = GDALRasterIO(band, GF_Read, 0, 0, cols, rows, z.data(), cols, rows,
                                  GDT_Float32, 0, 0);
  GDALClose(ds);
  if (rc != CE_None)
  {
    setError(error, QStringLiteral("层位栅格读取失败：%1").arg(path));
    return false;
  }
  if (flag)
  {
    const float nd = static_cast<float>(nodata);
    for (float &v : z)
      if (!std::isfinite(v) || v == nd)
        v = std::numeric_limits<float>::quiet_NaN();
  }
  else
  {
    for (float &v : z)
      if (!std::isfinite(v))
        v = std::numeric_limits<float>::quiet_NaN();
  }
  out->cols = cols;
  out->rows = rows;
  out->originX = gt[0];
  out->originY = gt[3];
  out->dx = gt[1];
  out->dy = gt[5];
  out->z = std::move(z);
  return true;
}

std::vector<paleo::stratgrid::FaultSegment>
PropertyModelWorkflow::segmentsFromWkt(const QString &wkt)
{
  std::vector<paleo::stratgrid::FaultSegment> out;
  const QString trimmed = wkt.trimmed();
  if (trimmed.isEmpty())
    return out;

  const int paren = trimmed.indexOf(QLatin1Char('('));
  QString geomType = (paren < 0 ? trimmed : trimmed.left(paren)).trimmed().toUpper();
  const int semi = geomType.lastIndexOf(QLatin1Char(';'));
  if (semi >= 0)
    geomType = geomType.mid(semi + 1).trimmed();
  const QStringList parts =
      geomType.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
  geomType = parts.isEmpty() ? QString() : parts.front();
  QString dim = parts.size() >= 2 ? parts.at(1) : QString();
  if (dim.isEmpty())
  {
    if (geomType.endsWith(QLatin1String("ZM")))
    {
      dim = QStringLiteral("ZM");
      geomType.chop(2);
    }
    else if (geomType.endsWith(QLatin1String("MZ")))
    {
      dim = QStringLiteral("MZ");
      geomType.chop(2);
    }
    else if (geomType.endsWith(QLatin1Char('Z')))
    {
      dim = QStringLiteral("Z");
      geomType.chop(1);
    }
    else if (geomType.endsWith(QLatin1Char('M')))
    {
      dim = QStringLiteral("M");
      geomType.chop(1);
    }
  }
  int stride = 2;
  if (dim == QLatin1String("ZM") || dim == QLatin1String("MZ"))
    stride = 4;
  else if (dim == QLatin1String("Z") || dim == QLatin1String("M"))
    stride = 3;
  // POLYGON / MULTIPOLYGON 只取第一个至少两点的环（外环），孔洞不另作断帘。
  const bool polygon =
      geomType == QLatin1String("POLYGON") || geomType == QLatin1String("MULTIPOLYGON");

  static const QRegularExpression numRe(
      QStringLiteral("[-+]?(?:\\d+\\.?\\d*|\\.\\d+)(?:[eE][-+]?\\d+)?"));
  const QStringList chunks = trimmed.split(QLatin1Char('('));
  const std::size_t step = static_cast<std::size_t>(stride);
  for (const QString &chunk : chunks)
  {
    QRegularExpressionMatchIterator it = numRe.globalMatch(chunk);
    std::vector<double> nums;
    while (it.hasNext())
      nums.push_back(it.next().captured().toDouble());
    std::vector<std::pair<double, double>> pts;
    for (std::size_t i = 0; i + step <= nums.size(); i += step)
      pts.emplace_back(nums[i], nums[i + 1]);
    if (pts.size() < 2)
      continue;
    if (polygon)
    {
      // #415：值拷贝而非引用——push_back(指向容器自身的引用) 在 realloc 后
      // 拷贝的是已释放内存（引用自 pts，扩容即悬垂）。
      const auto a = pts.front();
      const auto b = pts.back();
      if (std::fabs(a.first - b.first) > 1e-9 || std::fabs(a.second - b.second) > 1e-9)
        pts.push_back(a);
    }
    for (std::size_t i = 0; i + 1 < pts.size(); ++i)
    {
      paleo::stratgrid::FaultSegment seg;
      seg.x0 = pts[i].first;
      seg.y0 = pts[i].second;
      seg.x1 = pts[i + 1].first;
      seg.y1 = pts[i + 1].second;
      if (seg.x0 != seg.x1 || seg.y0 != seg.y1)
        out.push_back(seg);
    }
    if (polygon)
      break;
  }
  return out;
}

std::vector<paleo::stratgrid::FaultSegment>
PropertyModelWorkflow::segmentsFromFaultSet(const paleo::fault::FaultSet &faults)
{
  std::vector<paleo::stratgrid::FaultSegment> out;
  for (const paleo::fault::Fault &fault : faults.faults())
  {
    for (const paleo::fault::FaultHorizonCut &cut : fault.cuts)
    {
      const auto segs = segmentsFromWkt(cut.wkt);
      out.insert(out.end(), segs.begin(), segs.end());
    }
  }
  return out;
}

PropertyModelWorkflow::FaultThrowExtraction
PropertyModelWorkflow::throwSegmentsFromFaultSet(const paleo::fault::FaultSet &faults)
{
  FaultThrowExtraction out;
  for (const paleo::fault::Fault &fault : faults.faults())
  {
    for (const paleo::fault::FaultHorizonCut &cut : fault.cuts)
    {
      const auto segs = segmentsFromWkt(cut.wkt);
      out.curtainSegments += static_cast<int>(segs.size());
      bool throwOk = false;
      double throwZ = 0;
      const QVariant raw = cut.extra.value(QStringLiteral("throw_z"));
      if (!raw.isNull())
      {
        bool converted = false;
        throwZ = raw.toDouble(&converted);
        throwOk = converted && std::isfinite(throwZ) && throwZ != 0.0;
      }
      const bool sideKnown = cut.hangingSide == paleo::fault::FaultHangingSide::Left ||
                             cut.hangingSide == paleo::fault::FaultHangingSide::Right;
      if (throwOk && !sideKnown)
      {
        ++out.unknownSideCuts; // 有断距但盘侧未知：保持竖帘，如实计数
        continue;
      }
      for (const paleo::stratgrid::FaultSegment &seg : segs)
      {
        if (!throwOk)
          continue;
        paleo::stratgrid::FaultThrow throwSeg;
        throwSeg.x0 = seg.x0;
        throwSeg.y0 = seg.y0;
        throwSeg.x1 = seg.x1;
        throwSeg.y1 = seg.y1;
        throwSeg.throwStart = throwZ;
        throwSeg.throwEnd = throwZ;
        throwSeg.dropLeftSide = cut.hangingSide == paleo::fault::FaultHangingSide::Left;
        out.throws.push_back(throwSeg);
        ++out.throwSegments;
      }
    }
  }
  return out;
}

QString PropertyModelWorkflow::paramHash(const PropertyModelRequest &request,
                                         const paleo::stratgrid::SurfaceGrid &top,
                                         const paleo::stratgrid::SurfaceGrid &bot)
{
  QCryptographicHash hash(QCryptographicHash::Sha256);
  hash.addData("paleo-propmodel-v2\n");
  hash.addData(request.propertyName.toUtf8());
  hash.addData("\n");
  hash.addData(request.topName.toUtf8());
  hash.addData("\n");
  hash.addData(request.botName.toUtf8());
  hash.addData("\n");
  hash.addData(QByteArray::number(request.nLayers));
  hash.addData("\n");
  hash.addData(paleo::stratgrid::aggregatorId(request.aggregator).toUtf8());
  hash.addData("\n");
  hash.addData(num(request.idwPower).toUtf8());
  hash.addData("\n");
  const auto addGrid = [&](const paleo::stratgrid::SurfaceGrid &g) {
    hash.addData(QByteArray::number(g.cols));
    hash.addData(",");
    hash.addData(QByteArray::number(g.rows));
    hash.addData(",");
    hash.addData(num(g.originX).toUtf8());
    hash.addData(",");
    hash.addData(num(g.originY).toUtf8());
    hash.addData(",");
    hash.addData(num(g.dx).toUtf8());
    hash.addData(",");
    hash.addData(num(g.dy).toUtf8());
    hash.addData("\n");
    appendFloatHash(&hash, g.z);
  };
  addGrid(top);
  addGrid(bot);

  const std::vector<paleo::stratgrid::WellCurve> wells = sortedWells(request.wells);
  for (const paleo::stratgrid::WellCurve &well : wells)
  {
    hash.addData(well.wellId.toUtf8());
    hash.addData("|");
    hash.addData(well.curveName.toUtf8());
    hash.addData("|");
    for (const paleo::stratgrid::WellStation &s : well.stations)
    {
      hash.addData(num(s.md).toUtf8());
      hash.addData(",");
      hash.addData(num(s.x).toUtf8());
      hash.addData(",");
      hash.addData(num(s.y).toUtf8());
      hash.addData(",");
      hash.addData(num(s.z).toUtf8());
      hash.addData(";");
    }
    hash.addData("|");
    for (const paleo::stratgrid::CurvePoint &p : well.curve)
    {
      hash.addData(num(p.md).toUtf8());
      hash.addData(",");
      hash.addData(num(p.value).toUtf8());
      hash.addData(";");
    }
    hash.addData("\n");
  }
  std::vector<paleo::stratgrid::FaultSegment> faults = request.faults;
  std::sort(faults.begin(), faults.end(),
            [](const paleo::stratgrid::FaultSegment &a, const paleo::stratgrid::FaultSegment &b) {
              if (a.x0 != b.x0)
                return a.x0 < b.x0;
              if (a.y0 != b.y0)
                return a.y0 < b.y0;
              if (a.x1 != b.x1)
                return a.x1 < b.x1;
              return a.y1 < b.y1;
            });
  for (const paleo::stratgrid::FaultSegment &f : faults)
  {
    hash.addData(num(f.x0).toUtf8());
    hash.addData(",");
    hash.addData(num(f.y0).toUtf8());
    hash.addData(",");
    hash.addData(num(f.x1).toUtf8());
    hash.addData(",");
    hash.addData(num(f.y1).toUtf8());
    hash.addData(";");
  }
  // V2 输入面：方法 / 断距 / SGS / 对象 / 相带（同输入同哈希，无时间戳）。
  hash.addData(request.method == PropertyMethod::Sgs ? "sgs\n" : "idw\n");
  for (const paleo::stratgrid::FaultThrow &t : request.faultThrows)
  {
    hash.addData(num(t.x0).toUtf8());
    hash.addData(",");
    hash.addData(num(t.y0).toUtf8());
    hash.addData(",");
    hash.addData(num(t.x1).toUtf8());
    hash.addData(",");
    hash.addData(num(t.y1).toUtf8());
    hash.addData(",");
    hash.addData(num(t.throwStart).toUtf8());
    hash.addData(",");
    hash.addData(num(t.throwEnd).toUtf8());
    hash.addData(",");
    hash.addData(t.dropLeftSide ? "L" : "R");
    hash.addData(";");
  }
  if (request.method == PropertyMethod::Sgs)
  {
    hash.addData(QByteArray::number(request.sgsRealizations));
    hash.addData(",");
    hash.addData(QByteArray::number(request.sgsSeed));
    hash.addData(",");
    hash.addData(QByteArray::number(request.sgsMaxPoints));
    hash.addData(",");
    hash.addData(QByteArray::number(static_cast<int>(request.variogram.type)));
    hash.addData(",");
    hash.addData(num(request.variogram.nugget).toUtf8());
    hash.addData(",");
    hash.addData(num(request.variogram.sill).toUtf8());
    hash.addData(",");
    hash.addData(num(request.variogram.range).toUtf8());
    hash.addData(",");
    hash.addData(num(request.variogram.anisotropyRatio).toUtf8());
    hash.addData(",");
    hash.addData(num(request.variogram.azimuthDeg).toUtf8());
    hash.addData(",");
    hash.addData(num(request.variogram.verticalRangeRatio).toUtf8());
    hash.addData("\n");
  }
  for (const paleo::stratgrid::ObjectSpec &spec : request.objectSpecs)
  {
    hash.addData(QByteArray::number(request.objectSeed));
    hash.addData("|");
    hash.addData(QByteArray::number(static_cast<int>(spec.type)));
    hash.addData(",");
    hash.addData(num(spec.azimuthDeg).toUtf8());
    hash.addData(",");
    hash.addData(num(spec.length).toUtf8());
    hash.addData(",");
    hash.addData(num(spec.width).toUtf8());
    hash.addData(",");
    hash.addData(num(spec.thickness).toUtf8());
    hash.addData(",");
    hash.addData(num(spec.curvature).toUtf8());
    hash.addData(",");
    hash.addData(num(spec.verticalFrac).toUtf8());
    hash.addData(",");
    hash.addData(num(spec.value).toUtf8());
    hash.addData(",");
    hash.addData(QByteArray::number(spec.count));
    hash.addData(",");
    hash.addData(QByteArray::number(spec.zoneCode));
    hash.addData(";");
  }
  if (request.useFacies)
  {
    for (const paleo::stratgrid::ZoneRing &ring : request.faciesRings)
    {
      hash.addData(QByteArray::number(ring.code));
      hash.addData(":");
      for (std::size_t i = 0; i < ring.xs.size() && i < ring.ys.size(); ++i)
      {
        hash.addData(num(ring.xs[i]).toUtf8());
        hash.addData(",");
        hash.addData(num(ring.ys[i]).toUtf8());
        hash.addData(";");
      }
      for (const paleo::stratgrid::ZoneHole &hole : ring.holes)
      {
        hash.addData("|");
        for (std::size_t i = 0; i < hole.xs.size() && i < hole.ys.size(); ++i)
        {
          hash.addData(num(hole.xs[i]).toUtf8());
          hash.addData(",");
          hash.addData(num(hole.ys[i]).toUtf8());
          hash.addData(";");
        }
      }
    }
  }
  return QString::fromLatin1(hash.result().toHex());
}

PropertyModelWorkflow::PropertyModelComputedList
PropertyModelWorkflow::runCompute(const PropertyModelRequest &request,
                                  const std::function<bool(double, const QString &)> &progress)
{
  PropertyModelComputedList computed =
      computeSnapshot(request, m_projectDir, m_catalog && m_catalog->isOpen(), progress);
  if (computed.empty() || !computed.front().ok)
    emit modelFailed(computed.empty() ? QStringLiteral("属性建模失败") : computed.front().error);
  return computed;
}

PropertyModelWorkflow::PropertyModelComputedList
PropertyModelWorkflow::computeSnapshot(const PropertyModelRequest &request,
                                       const QString &projectDir, bool catalogOpen,
                                       const std::function<bool(double, const QString &)> &progress)
{
  PropertyModelComputedList results;
  const auto fail = [&](const QString &why) {
    PropertyModelComputed bad;
    bad.ok = false;
    bad.error = why;
    bad.out.ok = false;
    bad.out.error = why;
    results.clear();
    results.push_back(bad);
    return results;
  };
  const auto report = [&](double fraction, const QString &stage) {
    if (progress && !progress(fraction, stage))
      return false;
    return true;
  };

  if (!catalogOpen)
    return fail(QStringLiteral("属性建模未绑定 catalog"));
  if (request.nLayers < 1)
    return fail(QStringLiteral("层数须 ≥ 1"));
  if (request.method == PropertyMethod::Idw && !(request.idwPower > 0.0))
    return fail(QStringLiteral("IDW 幂次须为正"));
  if (request.method == PropertyMethod::Sgs)
  {
    const auto &model = request.variogram;
    if (!(model.range > 0.0) || model.nugget < 0.0 || model.sill < 0.0 ||
        !(model.nugget + model.sill > 0.0))
      return fail(QStringLiteral("变差模型非法：变程须为正，块金/基台非负且总基台为正"));
    if (request.sgsRealizations < 1 || request.sgsRealizations > 64)
      return fail(QStringLiteral("实现数须在 [1, 64]"));
  }

  if (!report(0.02, QStringLiteral("读层位")))
    return fail(QStringLiteral("已取消"));

  paleo::stratgrid::SurfaceGrid top = request.top;
  paleo::stratgrid::SurfaceGrid bot = request.bot;
  QString topPath = request.topPath;
  QString botPath = request.botPath;
  if (!request.useEmbeddedSurfaces)
  {
    topPath = resolveSurfacePath(projectDir, request.topPath);
    botPath = resolveSurfacePath(projectDir, request.botPath);
    QString err;
    if (!loadSurface(topPath, &top, &err))
      return fail(err);
    if (!loadSurface(botPath, &bot, &err))
      return fail(err);
  }
  else if (top.z.empty() || bot.z.empty())
  {
    return fail(QStringLiteral("嵌入层位面为空"));
  }

  if (!report(0.10, QStringLiteral("建格架")))
    return fail(QStringLiteral("已取消"));

  paleo::stratgrid::ZoneGrid grid;
  QString err;
  if (!paleo::stratgrid::buildZoneGrid(top, bot, request.nLayers, &grid, &err))
    return fail(err);

  // 断块错位：断距矢量驱动下掉侧柱平移（无断距 = 纯竖帘，V1 行为不变）。
  paleo::stratgrid::FaultOffsetMeta offsetMeta;
  QString offsetCaliber;
  if (!request.faultThrows.empty())
  {
    if (!report(0.13, QStringLiteral("断块错位")))
      return fail(QStringLiteral("已取消"));
    std::vector<float> dz;
    if (!paleo::stratgrid::applyFaultOffset(grid, request.faultThrows, &grid, &dz, &offsetMeta,
                                            &err))
      return fail(err);
    offsetCaliber = QStringLiteral("断块错位：%1 段断距（最大 |throw| = %2 m）、错动 %3 柱")
                        .arg(request.faultThrows.size())
                        .arg(offsetMeta.maxAbsThrow, 0, 'g', 6)
                        .arg(offsetMeta.offsetColumns);
  }
  else
  {
    offsetCaliber = QStringLiteral("无断距输入：断层保持竖帘（无几何错位）");
  }

  if (!report(0.20, QStringLiteral("粗化")))
    return fail(QStringLiteral("已取消"));

  paleo::stratgrid::UpscaleTable table;
  if (!paleo::stratgrid::upscaleWells(grid, request.wells, request.aggregator, &table, &err))
    return fail(err);
  const std::vector<paleo::stratgrid::Seed> seeds = paleo::stratgrid::seedsFromUpscale(table);

  // 相带栅格化（owner 线程已收集好多边形环；worker 只做纯几何）。
  std::vector<int> zones;
  const std::vector<int> *zonePtr = nullptr;
  QString faciesCaliber;
  if (request.useFacies && !request.faciesRings.empty())
  {
    if (!report(0.24, QStringLiteral("相带栅格")))
      return fail(QStringLiteral("已取消"));
    zones = paleo::stratgrid::rasterizeZoneRings(grid, request.faciesRings);
    zonePtr = &zones;
    int matched = 0;
    for (int code : zones)
      if (code >= 0)
        ++matched;
    faciesCaliber = QStringLiteral("相带面 %1：%2 环、命中柱 %3、背景域柱 %4（无覆盖区自成参数域）")
                        .arg(request.faciesAssetName.isEmpty() ? QStringLiteral("(未命名)")
                                                               : request.faciesAssetName)
                        .arg(request.faciesRings.size())
                        .arg(matched)
                        .arg(static_cast<int>(zones.size()) - matched);
  }
  else
  {
    faciesCaliber = QStringLiteral("无相带输入：全域单一参数域");
  }

  // 背景场：IDW（单实现）或 SGS（多实现）。
  std::vector<paleo::stratgrid::PropertyVolume> volumes;
  QString fillCaliber;
  int sgsMergedDuplicates = 0;
  int sgsSnappedCells = 0;
  int sgsSolverFailures = 0;
  int sgsInsufficientZones = 0;
  if (request.method == PropertyMethod::Sgs)
  {
    paleo::geostat::Sgs3Params params;
    params.nRealizations = request.sgsRealizations;
    params.seed = request.sgsSeed;
    params.maxPoints = request.sgsMaxPoints;
    paleo::stratgrid::SgsFillMeta meta;
    if (!paleo::stratgrid::fillSgs(grid, seeds, request.faults, zonePtr, request.variogram,
                                   params, &volumes, &meta,
                                   [&](double fraction) {
                                     return report(0.30 + 0.60 * fraction, QStringLiteral("序贯高斯"));
                                   },
                                   &err))
      return fail(err.isEmpty() ? QStringLiteral("已取消") : err);
    fillCaliber = meta.caliber;
    sgsMergedDuplicates = meta.mergedSeedDuplicates;
    sgsSnappedCells = meta.snappedSeedCells;
    sgsSolverFailures = meta.solverFailures;
    sgsInsufficientZones = meta.insufficientZones;
  }
  else
  {
    paleo::stratgrid::PropertyVolume volume;
    const bool filled = paleo::stratgrid::fillIdw(
        grid, seeds, request.faults, request.idwPower, &volume,
        [&](double fraction) { return report(0.30 + 0.60 * fraction, QStringLiteral("充填")); }, &err);
    if (!filled)
      return fail(err.isEmpty() ? QStringLiteral("已取消") : err);
    volumes.push_back(std::move(volume));
    fillCaliber = QStringLiteral("IDW：幂次 %1，分块竖帘阻断").arg(request.idwPower);
  }

  // 对象建模：硬覆盖背景场（口径钉死：对象优先）。
  paleo::stratgrid::ObjectModelMeta objectMeta;
  if (!request.objectSpecs.empty())
  {
    if (!report(0.92, QStringLiteral("对象建模")))
      return fail(QStringLiteral("已取消"));
    paleo::stratgrid::PropertyVolume objects;
    if (!paleo::stratgrid::placeObjects(grid, zonePtr, request.objectSeed, request.objectSpecs,
                                        &objects, &objectMeta, &err))
      return fail(err);
    for (paleo::stratgrid::PropertyVolume &volume : volumes)
    {
      if (!paleo::stratgrid::applyObjectOverride(objects, &volume, &err))
        return fail(err);
    }
  }

  if (!report(0.94, QStringLiteral("落盘")))
    return fail(QStringLiteral("已取消"));

  const QString hash = paramHash(request, top, bot);
  const QString curves = curveProvenance(request.wells);
  const int verticalWells =
      request.trajectoryWellCount >= 0
          ? std::max(0, static_cast<int>(request.wells.size()) - request.trajectoryWellCount)
          : 0;
  const QString trajectoryCaliber =
      QStringLiteral("%1/%2 井真实轨迹（余为竖直近似）")
          .arg(request.trajectoryWellCount)
          .arg(static_cast<int>(request.wells.size()));

  QString fileStem = request.propertyName.trimmed();
  if (fileStem.isEmpty())
    fileStem = QStringLiteral("PROP");
  fileStem.replace(QLatin1Char('/'), QLatin1Char('_'));
  fileStem.replace(QLatin1Char('\\'), QLatin1Char('_'));
  const bool multi = volumes.size() > 1;
  const QString display = QStringLiteral("%1 %2-%3")
                              .arg(request.propertyName.isEmpty() ? QStringLiteral("PROP")
                                                                  : request.propertyName,
                                   request.topName, request.botName);

  results.reserve(volumes.size());
  for (std::size_t r = 0; r < volumes.size(); ++r)
  {
    const paleo::stratgrid::PropertyVolume &volume = volumes[r];
    QJsonObject prov;
    prov.insert(QStringLiteral("param_hash"), hash);
    prov.insert(QStringLiteral("property"), request.propertyName);
    prov.insert(QStringLiteral("top"), request.topName);
    prov.insert(QStringLiteral("bot"), request.botName);
    prov.insert(QStringLiteral("curve"), curves);
    prov.insert(QStringLiteral("aggregator"), paleo::stratgrid::aggregatorId(request.aggregator));
    prov.insert(QStringLiteral("n_layers"), request.nLayers);
    prov.insert(QStringLiteral("idw_power"), request.idwPower);
    prov.insert(QStringLiteral("n_wells"), static_cast<int>(request.wells.size()));
    prov.insert(QStringLiteral("n_trajectory_wells"), request.trajectoryWellCount);
    prov.insert(QStringLiteral("n_vertical_approx_wells"), verticalWells);
    prov.insert(QStringLiteral("trajectory_caliber"), trajectoryCaliber);
    prov.insert(QStringLiteral("n_fault_segments"), static_cast<int>(request.faults.size()));
    prov.insert(QStringLiteral("method"),
                request.method == PropertyMethod::Sgs ? QStringLiteral("sgs")
                                                      : QStringLiteral("idw"));
    // caliber 如实带上「填了断距但盘侧未定」的切割数——否则用户声明的 throw_z
    // 被静默丢弃，界面无任何提示（#207）。
    QStringList caliberParts{offsetCaliber, faciesCaliber, fillCaliber,
                             objectMeta.placements.empty()
                                 ? QStringLiteral("无对象建模")
                                 : objectMeta.caliber,
                             trajectoryCaliber};
    if (request.faultThrowUnknownSideCuts > 0)
      caliberParts << QStringLiteral("%1 条切割填了断距但未定盘侧，本次未参与断块错位")
                          .arg(request.faultThrowUnknownSideCuts);
    prov.insert(QStringLiteral("caliber"), caliberParts.join(QStringLiteral(" ｜ ")));
    if (request.method == PropertyMethod::Sgs)
    {
      prov.insert(QStringLiteral("realization_index"), static_cast<int>(r));
      prov.insert(QStringLiteral("realization_count"), static_cast<int>(volumes.size()));
      prov.insert(QStringLiteral("seed"), QString::number(request.sgsSeed));
      prov.insert(QStringLiteral("variogram_type"), static_cast<int>(request.variogram.type));
      prov.insert(QStringLiteral("nugget"), request.variogram.nugget);
      prov.insert(QStringLiteral("sill"), request.variogram.sill);
      prov.insert(QStringLiteral("range"), request.variogram.range);
      prov.insert(QStringLiteral("anisotropy_ratio"), request.variogram.anisotropyRatio);
      prov.insert(QStringLiteral("azimuth_deg"), request.variogram.azimuthDeg);
      prov.insert(QStringLiteral("vertical_range_ratio"), request.variogram.verticalRangeRatio);
      prov.insert(QStringLiteral("sgs_merged_duplicates"), sgsMergedDuplicates);
      prov.insert(QStringLiteral("sgs_snapped_seed_cells"), sgsSnappedCells);
      prov.insert(QStringLiteral("sgs_solver_failures"), sgsSolverFailures);
      prov.insert(QStringLiteral("sgs_insufficient_zones"), sgsInsufficientZones);
      prov.insert(QStringLiteral("sgs_max_points"), request.sgsMaxPoints);
    }
    if (!request.faultThrows.empty())
    {
      prov.insert(QStringLiteral("fault_offset_columns"), offsetMeta.offsetColumns);
      prov.insert(QStringLiteral("fault_offset_boundary_columns"), offsetMeta.boundaryColumns);
      prov.insert(QStringLiteral("fault_offset_max_abs_throw"), offsetMeta.maxAbsThrow);
    }
    if (!objectMeta.placements.empty())
    {
      QJsonArray placements;
      for (const paleo::stratgrid::ObjectPlacementRecord &record : objectMeta.placements)
      {
        QJsonObject entry;
        entry.insert(QStringLiteral("type"), record.type == paleo::stratgrid::ObjectType::Channel
                                                  ? QStringLiteral("channel")
                                                  : QStringLiteral("point_bar"));
        entry.insert(QStringLiteral("center_x"), record.centerX);
        entry.insert(QStringLiteral("center_y"), record.centerY);
        entry.insert(QStringLiteral("azimuth_deg"), record.azimuthDeg);
        entry.insert(QStringLiteral("length"), record.length);
        entry.insert(QStringLiteral("width"), record.width);
        entry.insert(QStringLiteral("thickness"), record.thickness);
        entry.insert(QStringLiteral("curvature"), record.curvature);
        entry.insert(QStringLiteral("vertical_frac"), record.verticalFrac);
        entry.insert(QStringLiteral("value"), record.value);
        entry.insert(QStringLiteral("cells"), record.cells);
        entry.insert(QStringLiteral("zone_code"), record.zoneCode);
        placements.append(entry);
      }
      prov.insert(QStringLiteral("object_placements"), placements);
      prov.insert(QStringLiteral("object_cells"), objectMeta.objectCells);
      prov.insert(QStringLiteral("object_seed"), QString::number(request.objectSeed));
    }
    const QByteArray blob = paleo::stratgrid::writePropertyBlob(volume, prov);
    if (blob.isEmpty())
      return fail(QStringLiteral("属性体序列化失败"));

    PropertyModelComputed computed;
    computed.blob = blob;
    computed.fileName =
        multi ? QStringLiteral("PROP_%1_R%2.pprop").arg(fileStem).arg(r + 1, 4, 10, QLatin1Char('0'))
              : QStringLiteral("PROP_%1.pprop").arg(fileStem);
    computed.display = display;
    if (!request.useEmbeddedSurfaces)
      computed.parentPaths = QStringList{topPath, botPath};

    QVariantMap extra;
    extra.insert(QStringLiteral("param_hash"), hash);
    extra.insert(QStringLiteral("property"), request.propertyName);
    extra.insert(QStringLiteral("top_name"), request.topName);
    extra.insert(QStringLiteral("bot_name"), request.botName);
    extra.insert(QStringLiteral("aggregator"), paleo::stratgrid::aggregatorId(request.aggregator));
    extra.insert(QStringLiteral("n_layers"), request.nLayers);
    extra.insert(QStringLiteral("idw_power"), request.idwPower);
    extra.insert(QStringLiteral("method"),
                 request.method == PropertyMethod::Sgs ? QStringLiteral("sgs")
                                                       : QStringLiteral("idw"));
    extra.insert(QStringLiteral("ni"), volume.grid.ni);
    extra.insert(QStringLiteral("nj"), volume.grid.nj);
    extra.insert(QStringLiteral("nk"), volume.grid.nk);
    extra.insert(QStringLiteral("live_columns"), volume.grid.liveColumns);
    extra.insert(QStringLiteral("filled_cells"), volume.filledCells);
    extra.insert(QStringLiteral("unfilled_live_cells"), volume.unfilledLiveCells);
    extra.insert(QStringLiteral("curves"), curves);
    extra.insert(QStringLiteral("n_trajectory_wells"), request.trajectoryWellCount);
    extra.insert(QStringLiteral("n_vertical_approx_wells"), verticalWells);
    extra.insert(QStringLiteral("caliber"), prov.value(QStringLiteral("caliber")).toString());
    if (request.method == PropertyMethod::Sgs)
    {
      extra.insert(QStringLiteral("realization_index"), static_cast<int>(r));
      extra.insert(QStringLiteral("realization_count"), static_cast<int>(volumes.size()));
      extra.insert(QStringLiteral("seed"), QString::number(request.sgsSeed));
    }
    if (!request.faultThrows.empty())
      extra.insert(QStringLiteral("fault_offset_columns"), offsetMeta.offsetColumns);
    if (!objectMeta.placements.empty())
      extra.insert(QStringLiteral("object_cells"), objectMeta.objectCells);
    computed.extra = extra;

    PropertyModelOutput &result = computed.out;
    result.paramHash = hash;
    result.realizationCount = static_cast<int>(volumes.size());
    result.liveColumns = volume.grid.liveColumns;
    result.filledCells = volume.filledCells;
    result.unfilledLiveCells = volume.unfilledLiveCells;
    // 体数据只在首实现携带（UI/编排消费首实现；全量数据在 blob 里，
    // 逐实现深拷贝 PropertyVolume 是 GB 级浪费）。
    if (r == 0)
      result.volume = volume;
    computed.ok = result.ok = true;
    results.push_back(std::move(computed));
  }
  return results;
}
