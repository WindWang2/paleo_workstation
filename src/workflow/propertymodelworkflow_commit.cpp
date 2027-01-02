// 层：功能
// propertymodelworkflow_commit.cpp — 属性体登记（commitAll / commitComputed）、同步 run、
// 异步 startJob、requestFromCatalog 与相带多边形收集（PR-2.1 自 propertymodelworkflow.cpp 拆出）。
#include "propertymodelworkflow_internal.h"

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

#include "versionedassetsession.h"

bool PropertyModelWorkflow::commitAll(PropertyModelComputedList *list)
{
  if (!list || list->empty())
  {
    emit modelFailed(QStringLiteral("无计算结果"));
    return false;
  }
  int committed = 0;
  for (PropertyModelComputed &computed : *list)
  {
    if (!commitComputed(&computed))
    {
      // 半途失败：已登记的 k 版本留在 catalog（staging 已 commit 不可撤），
      // 未登记尾部与全部条目置败——同步/兜底路径按失败呈现，错误串带
      // 已登记计数（部分集与完整集在用户面上不可分辨地「成功」是谎报）。
      const QString why = QStringLiteral("属性体登记失败：已登记 %1/%2 实现（余者未登记）")
                              .arg(committed)
                              .arg(list->size());
      for (PropertyModelComputed &entry : *list)
      {
        entry.ok = false;
        if (entry.error.isEmpty())
          entry.error = why;
        entry.out.ok = false;
        entry.out.error = why;
      }
      return false;
    }
    ++committed;
  }
  return true;
}

bool PropertyModelWorkflow::commitComputed(PropertyModelComputed *computed)
{
  const auto fail = [this, computed](const QString &why) {
    computed->ok = false;
    computed->error = why;
    computed->out.ok = false;
    computed->out.error = why;
    emit modelFailed(why);
    return false;
  };

  if (!computed || !computed->ok)
    return fail(computed ? computed->error : QStringLiteral("无计算结果"));

  DerivedAssetRegistrar registrar(m_catalog, m_projectDir);
  QString stageErr;
  const DerivedStaging st = registrar.stage(QStringLiteral("property_volume"),
                                            computed->display, computed->fileName, &stageErr);
  if (!st.isValid())
    return fail(stageErr);
  // WF-13：写盘或 commit 失败必须回收 artifacts/derived 暂存，避免 catalog
  // 不引用的大文件残留（realizationworkflow 同口径）。
  // PR-2.1：暂存回收统一走 GpkgWorkingCopyStore::discardDerivedStaging（同一 WF-13 口径）。
  const auto discardStaging = [&st]() { paleo::workflow::GpkgWorkingCopyStore::discardDerivedStaging(st); };
  QFile out(st.absolutePath);
  if (!out.open(QIODevice::WriteOnly)) {
    discardStaging();
    return fail(QStringLiteral("属性体写入失败：%1").arg(st.absolutePath));
  }
  const qint64 wrote = out.write(computed->blob);
  const bool writeOk = wrote == static_cast<qint64>(computed->blob.size());
  // flush 失败先记下：close() 成功时会清掉 error()，截断文件不能 commit。
  const bool flushOk = writeOk && out.flush();
  out.close();
  if (!writeOk || !flushOk || out.error() != QFileDevice::NoError) {
    discardStaging();
    return fail(QStringLiteral("属性体写入失败：%1").arg(st.absolutePath));
  }
  // 写盘后生成文件指纹传给 commit：close() 与 commit() 之间被改/截断时拒绝登记。
  const DerivedFileFingerprint fingerprint = DerivedFileFingerprint::read(st.absolutePath, {}, nullptr);
  if (fingerprint.sha256.isEmpty()) { discardStaging(); return fail(QStringLiteral("属性体校验失败：%1").arg(st.absolutePath)); }
  const QStringList parents =
      computed->parentPaths.isEmpty() ? QStringList()
                                      : registrar.parentVersionIdsFor(computed->parentPaths);
  QString commitErr;
  if (!registrar.commit(st, parents, QStringLiteral("propertymodel/build"), computed->extra,
                        &commitErr, &fingerprint)) {
    discardStaging();
    return fail(commitErr);
  }

  computed->out.path = st.absolutePath;
  computed->out.assetId = st.assetId;
  computed->out.versionId = st.versionId;
  emit modelStored(computed->out.path);
  return true;
}

PropertyModelOutput
PropertyModelWorkflow::run(const PropertyModelRequest &request,
                           const std::function<bool(double, const QString &)> &progress)
{
  PropertyModelComputedList computed = runCompute(request, progress);
  if (computed.empty() || !computed.front().ok)
    return computed.empty() ? PropertyModelOutput{} : computed.front().out;
  if (!commitAll(&computed))
    return computed.front().out;
  if (progress)
    progress(1.0, QStringLiteral("完成"));
  return computed.front().out;
}

PaleoTask *PropertyModelWorkflow::startJob(paleo::jobs::JobRunner<PropertyModelJob> &runner,
                                          const PropertyModelRequest &request,
                                          double overlayAlpha,
                                          std::shared_ptr<PropertyModelJob> *started)
{
  using paleo::jobs::JobRunner;

  auto job = std::make_shared<PropertyModelJob>();
  job->request = request;
  job->overlayAlpha = overlayAlpha;

  JobRunner<PropertyModelJob>::Callbacks cb;

  // prepare：owner 线程抓输入快照。request 已由调用方在 owner 线程经
  // requestFromCatalog 抓好；这里再快照工程目录与 catalog 打开态——#153：
  // worker 不再读 m_projectDir/m_catalog（工程切换时 rebind 在主线程改写
  // 它们，旧实现在 worker 上读 = 数据竞争，且会按新工程目录解析旧路径）。
  cb.prepare = [this](PropertyModelJob &j, QString *) {
    j.projectDir = m_projectDir;
    j.catalogOpen = m_catalog && m_catalog->isOpen();
    return true;
  };

  // compute：worker 线程纯计算（静态，不捕获 this）。#160：进度回调返回
  // !cancel()——任务页取消/工程切换在下一个进度点即生效，不再跑满全程。
  // #163：进度只经框架 ProgressFn → PaleoTask::reportStage（任务对象属
  // 服务，生命周期由服务排空保证）；不再捕获面板裸指针——面板随主窗口
  // 析构后 worker 仍在跑时，旧实现向已析构对象 invokeMethod。UI 侧改接
  // PaleoTask::changed 读 stage()/stagePercent()。
  cb.compute = [](PropertyModelJob &j, const paleo::jobs::CancelFn &cancel,
                  const paleo::jobs::ProgressFn &report) {
    j.computed = computeSnapshot(
        j.request, j.projectDir, j.catalogOpen,
        [&cancel, &report](double fraction, const QString &stage) {
          if (report)
            report(fraction * 100.0, stage);
          return !(cancel && cancel());
        });
    // computeSnapshot 的失败串在首元素 error 上；框架据此走失败通道。
    return !j.computed.empty() && j.computed.front().ok;
  };

  // commit：owner 线程登记。DerivedAssetRegistrar 的 stage+commit 属 #106
  // owner-thread 写守卫面，框架已断言线程亲和——这条断言正把 #80 的纪律变机制。
  cb.commit = [this](PropertyModelJob &j, QString *) {
    const bool ok = commitAll(&j.computed);
    j.registered = ok;
    return ok;
  };

  // 取消/陈旧：不进 commit（现状「发布是临界区」）。没有临时目录要清理——
  // 属性体的 staging 由 registrar 托管，未 commit 的 staging 随请求作用域释放。
  // 取消态的 UI 文案由调用方按 reason 呈现（现状是「已取消」）。
  PaleoTask *task = runner.start(QStringLiteral("属性建模"), job, cb, QString(),
                                 /*quiet=*/true);
  if (started)
    *started = task ? job : nullptr;
  return task;
}

PropertyModelRequest PropertyModelWorkflow::requestFromCatalog(const QString &topHorizon,
                                                              const QString &bottomHorizon,
                                                              const QString &curveMnemonic,
                                                              int nLayers,
                                                              paleo::stratgrid::Aggregator aggregator,
                                                              double idwPower,
                                                              QString *error) const
{
  if (error)
    error->clear();
  if (!m_catalog || !m_catalog->isOpen())
  {
    setError(error, QStringLiteral("属性建模未绑定 catalog"));
    return {};
  }

  const HorizonPick top = findHorizonRaster(m_catalog, m_projectDir, topHorizon);
  const HorizonPick bot = findHorizonRaster(m_catalog, m_projectDir, bottomHorizon);
  if (!top.found || !bot.found)
  {
    QStringList missing;
    if (!top.found)
      missing << topHorizon;
    if (!bot.found)
      missing << bottomHorizon;
    setError(error, QStringLiteral("找不到层位栅格 %1").arg(missing.join(QStringLiteral(" / "))));
    return {};
  }

  PropertyModelRequest req;
  req.topPath = top.path;
  req.botPath = bot.path;
  req.topName = topHorizon;
  req.botName = bottomHorizon;
  req.propertyName = curveMnemonic;
  req.nLayers = nLayers;
  req.aggregator = aggregator;
  req.idwPower = idwPower;
  req.useEmbeddedSurfaces = false;

  // goal/well-trajectory：井有测斜 → 井筒站点走真实三维轨迹（x/y = 井口 +
  // 位移，z = TVD）；无测斜 → 原垂直路径（x/y 恒井口、z = MD）。直井回退
  // 是显式语义（trajectoryFor nullopt），绝不虚构造斜。
  ProjectDataFacade facade;
  facade.setCatalog(m_catalog, m_projectDir);
  int trajectoryWells = 0;

  for (const CatalogEntity &ent : m_catalog->entities(QStringLiteral("well")))
  {
    if (!ent.hasSurface)
      continue;
    const QVector<WellCurveRef> curveIndex =
        WellLogSet::wellCurveIndex(m_catalog, m_projectDir, ent.id);
    int hit = -1;
    for (int i = 0; i < curveIndex.size(); ++i)
    {
      if (curveIndex.at(i).mnemonic.compare(curveMnemonic, Qt::CaseInsensitive) == 0)
      {
        hit = i;
        break;
      }
    }
    if (hit < 0)
      continue;
    const WellCurveRef &ref = curveIndex.at(hit);
    if (ref.column < 1 || ref.path.isEmpty())
      continue;

    LasHeaderInfo header;
    QList<LasCurve> curves;
    QString readError;
    const auto format = ProjectWellLogRead::detect(ref.path);
    const bool explicitAxis = format != WellLogFormat::Las;
    if (!ProjectWellLogRead::parse(ref.path, format, header, curves, &readError) || ref.column >= curves.size())
    {
      if (explicitAxis) { setError(error, tr("%1：测井曲线无法读取：%2").arg(ent.name, readError)); return {}; }
      continue;
    }
    if (explicitAxis && header.indexBasis != QLatin1String("MD"))
    {
      setError(error, tr("%1：属性建模需要 MD 测深，文件 %2 的索引基准为 %3；请先提供明确的 MD 数据或完成深度转换。")
          .arg(ent.name, QFileInfo(ref.path).fileName(), header.indexBasis.isEmpty() ? tr("未声明") : header.indexBasis));
      return {};
    }

    const QVector<double> &depth = curves.at(0).values;
    const QVector<double> &vals = curves.at(ref.column).values;
    const int n = static_cast<int>(std::min(depth.size(), vals.size()));
    // #166：深度道单位 → 米制 MD（轨迹/层位都是米）。FT 族 ×0.3048；
    // 空/未知单位沿用旧口径按米处理。
    const double unitScale = LasParser::depthUnitToMeters(curves.at(0).unit);
    if (explicitAxis && unitScale <= 0.0)
    {
      setError(error, tr("%1：文件 %2 的 MD 单位未知（%3），请声明米或英尺单位后重试。")
          .arg(ent.name, QFileInfo(ref.path).fileName(), curves.at(0).unit));
      return {};
    }
    const double mdScale = unitScale > 0.0 ? unitScale : 1.0;
    struct Sample
    {
      double md = 0;
      double value = 0;
    };
    std::vector<Sample> samples;
    samples.reserve(static_cast<std::size_t>(std::max(n, 0)));
    bool anyFinite = false;
    for (int i = 0; i < n; ++i)
    {
      const double md = depth.at(i) * mdScale;
      if (!std::isfinite(md))
        continue;
      const double value = vals.at(i);
      if (std::isfinite(value))
        anyFinite = true;
      // 保留 NaN 样点，粗化才不会把缺失段线性补上。
      samples.push_back(Sample{md, value});
    }
    if (!anyFinite)
      continue;
    std::stable_sort(samples.begin(), samples.end(),
                     [](const Sample &a, const Sample &b) { return a.md < b.md; });

    paleo::stratgrid::WellCurve well;
    well.wellId = ent.id;
    well.curveName = curveMnemonic;
    const double firstMd = samples.front().md;
    const double lastMd = samples.back().md;
    const auto survey = facade.trajectoryFor(ent.id);
    if (survey)
    {
      ++trajectoryWells;
      // 站集 = 曲线 MD 端点 + 区间内测斜站（严格递增，去重邻接同值）。
      const auto pushStationAt = [&](double md) {
        if (!well.stations.empty() && md - well.stations.back().md <= 1e-9)
          return;
        const paleo::TrajectoryPoint p = survey->pointAt(md);
        paleo::stratgrid::WellStation station;
        station.md = md;
        station.x = ent.surfaceX + p.east;
        station.y = ent.surfaceY + p.north;
        station.z = p.tvd;
        well.stations.push_back(station);
      };
      pushStationAt(firstMd);
      for (const paleo::TrajectoryPoint &sp : survey->points())
        pushStationAt(sp.md);
      pushStationAt(lastMd);
      if (lastMd > firstMd && well.stations.size() < 2)
      {
        // 端点重合护栏：曲线区间退化在单一测斜站邻域时补插值站，保住站距。
        pushStationAt(0.5 * (firstMd + lastMd) + 1e-6);
      }
    }
    else
    {
      const auto stationAt = [&](double md) {
        paleo::stratgrid::WellStation station;
        station.md = md;
        station.x = ent.surfaceX;
        station.y = ent.surfaceY;
        station.z = md;
        return station;
      };
      well.stations.push_back(stationAt(firstMd));
      if (lastMd > firstMd)
        well.stations.push_back(stationAt(lastMd));
    }
    well.curve.reserve(samples.size());
    for (const Sample &sample : samples)
      well.curve.push_back(paleo::stratgrid::CurvePoint{sample.md, sample.value});
    req.wells.push_back(std::move(well));
  }
  req.trajectoryWellCount = trajectoryWells;
  return req;
}

// PR-2.1：polygonsWithHolesFromWkt 并入 propertymodelworkflow_internal.h。

bool PropertyModelWorkflow::collectFaciesPolygons(PropertyModelRequest *request,
                                                  QString *error) const
{
  if (!request)
  {
    setError(error, QStringLiteral("请求为空"));
    return false;
  }
  request->faciesRings.clear();
  request->faciesAssetName.clear();
  if (!m_catalog || !m_catalog->isOpen())
  {
    setError(error, QStringLiteral("属性建模未绑定 catalog"));
    return false;
  }

  // 最新 facies_draft_map 版本（#127 口径：跨资产比较用版本表提交序）。
  QString bestPath;
  QString bestName;
  int bestOrder = -1;
  QHash<QString, int> commitOrder;
  {
    const QVector<CatalogVersion> all = m_catalog->versions();
    commitOrder.reserve(all.size());
    for (int i = 0; i < all.size(); ++i)
      commitOrder.insert(all.at(i).id, i);
  }
  for (const CatalogAsset &asset : m_catalog->assets())
  {
    if (asset.type != QLatin1String("facies_draft_map"))
      continue;
    const QVector<CatalogVersion> versions = m_catalog->versionsForAsset(asset.id);
    CatalogVersion latest;
    bool haveVer = false;
    for (const CatalogVersion &version : versions)
    {
      if (!haveVer || version.versionNumber > latest.versionNumber)
      {
        latest = version;
        haveVer = true;
      }
    }
    if (!haveVer)
      continue;
    const QString path = DataCatalog::resolvedVersionPath(m_projectDir, latest);
    if (path.isEmpty())
      continue;
    const int order = commitOrder.value(latest.id, -1);
    if (order > bestOrder)
    {
      bestOrder = order;
      bestPath = path;
      bestName = asset.displayName;
    }
  }
  if (bestPath.isEmpty())
  {
    setError(error, QStringLiteral("没有可用的相带草稿图资产（facies_draft_map）"));
    return false;
  }

  // OGR 读 GPKG：facies_code 字段 + 多边形外环。CRS 不做重投影——相带图
  // 出自同工程编图链（同工程 CRS），跨 CRS 消费递延（ledger 记档）。
  GDALAllRegister();
  GDALDatasetH ds = OGROpen(bestPath.toUtf8().constData(), FALSE, nullptr);
  if (!ds)
  {
    setError(error, QStringLiteral("相带图打不开：%1").arg(bestPath));
    return false;
  }
  const int nLayers = GDALDatasetGetLayerCount(ds);
  OGRLayerH layer = nLayers > 0 ? GDALDatasetGetLayer(ds, 0) : nullptr;
  if (!layer)
  {
    GDALClose(ds);
    setError(error, QStringLiteral("相带图没有图层：%1").arg(bestPath));
    return false;
  }
  OGR_L_ResetReading(layer);
  int badCode = 0;
  int badGeom = 0;
  while (true)
  {
    OGRFeatureH feature = OGR_L_GetNextFeature(layer);
    if (!feature)
      break;
    // OGR C API 的字段索引按 feature 查（层级 GetFieldIndex 不在 C 面）。
    const int codeField = OGR_F_GetFieldIndex(feature, "facies_code");
    int code = -1;
    bool codeOk = false;
    if (codeField >= 0 && OGR_F_IsFieldSetAndNotNull(feature, codeField))
    {
      code = OGR_F_GetFieldAsInteger(feature, codeField);
      codeOk = true;
    }
    OGRGeometryH geometry = OGR_F_GetGeometryRef(feature);
    char *wkt = nullptr;
    if (!codeOk || code < 0 || !geometry ||
        OGR_G_ExportToWkt(geometry, &wkt) != OGRERR_NONE || !wkt)
    {
      if (!codeOk || code < 0)
        ++badCode;
      else
        ++badGeom;
      OGR_F_Destroy(feature);
      continue;
    }
    const auto polygons = polygonsWithHolesFromWkt(QString::fromLatin1(wkt));
    CPLFree(wkt);
    OGR_F_Destroy(feature);
    if (polygons.empty())
    {
      ++badGeom;
      continue;
    }
    for (const auto &polygon : polygons)
    {
      paleo::stratgrid::ZoneRing ring;
      ring.code = code;
      ring.xs.reserve(polygon.shell.size());
      ring.ys.reserve(polygon.shell.size());
      for (const auto &pt : polygon.shell)
      {
        ring.xs.push_back(pt.first);
        ring.ys.push_back(pt.second);
      }
      for (const auto &holePts : polygon.holes)
      {
        paleo::stratgrid::ZoneHole hole;
        hole.xs.reserve(holePts.size());
        hole.ys.reserve(holePts.size());
        for (const auto &pt : holePts)
        {
          hole.xs.push_back(pt.first);
          hole.ys.push_back(pt.second);
        }
        ring.holes.push_back(std::move(hole));
      }
      request->faciesRings.push_back(std::move(ring));
    }
  }
  GDALClose(ds);
  request->faciesAssetName = bestName;
  request->useFacies = true;
  if (request->faciesRings.empty())
  {
    setError(error,
             QStringLiteral("相带图 %1 没有可用多边形（facies_code<0 %2 个、几何失败 %3 个）")
                 .arg(bestName)
                 .arg(badCode)
                 .arg(badGeom));
    return false;
  }
  return true;
}

PropertyGridSlice PropertyModelWorkflow::gridSlice(const paleo::stratgrid::PropertyVolume &volume,
                                                   int axis, int index, QString *error)
{
  PropertyGridSlice slice;
  int width = 0;
  int height = 0;
  float vmin = 0.f;
  float vmax = 0.f;
  std::vector<float> values;
  if (!paleo::stratgrid::extractSlice(volume, axis, index, &values, &width, &height, &vmin, &vmax,
                                     error))
    return slice;
  slice.width = width;
  slice.height = height;
  slice.valueMin = vmin;
  slice.valueMax = vmax;
  slice.values = std::move(values);
  return slice;
}
