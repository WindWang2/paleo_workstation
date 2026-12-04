// 层：数据
#include "workerexceptionsink.h"
#include "services/seismictaskservice.h"
#include "services/seismictaskservice_internal.h"
#include "services/fspathutils.h"
#include "services/paleotaskservice.h"

#include "algorithms/seismicattr.h"
#include "algorithms/seisattrgroup.h"
#include "domain/seismic/sgycoordinatemapper.h"
#include "io/attrgridout.h"
#include "io/sattrio.h"
#include "metadata/atomicfile.h"
// readSgyStartTimeMs 首道偏移与 readTraceHeader/vendor 读取通道同源
// （segyio metadata.trace0）
#include <segyio/segy.h>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QScopeGuard>
#include <QtEndian>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <thread>
#include <vector>

namespace seismic {

namespace
{

// 源 SEG-Y 首样延迟（t0，ms）：首道道头字节 109-110（big-endian i16）。
// 单次 3600B 预读——比开整个 SegyReader 索引轻三个量级。
// D-04：0 ms 是合法延迟。打开失败或短读返回 NaN，调用方不得当成时间原点。
double readSgyStartTimeMs(const QString &sgyPath)
{
  const double unreadable = std::numeric_limits<double>::quiet_NaN();
  QFile f(sgyPath);
  if (!f.open(QIODevice::ReadOnly))
    return unreadable;
  const QByteArray binHdr = f.read(3600);
  if (binHdr.size() < 3600)
    return unreadable;
  // finding-93：首道偏移不在固定 3600——rev2 字段 3521-3528 / rev0-1 扩展
  // 文本头数 3505→3200+400+N·3200。硬编码 3600 会把扩展文本头字节当道头
  // 延迟读出垃圾值（时间轴元数据静默错值）。与 readTraceHeader 同源走
  // segy_trace0（vendor 读取通道亦用 segyio metadata.trace0）。
  unsigned long long trace0 = 3600;
  segy_trace0(binHdr.constData() + 3200, &trace0, /*ext_textheader_count=*/-1);
  if (trace0 < 3600)
    trace0 = 3600; // 异常字段不放大成负/零偏移：回落常轨布局
  if (!f.seek(qint64(trace0) + 108))
    return unreadable;
  uchar b[2] = {0, 0};
  if (f.read(reinterpret_cast<char *>(b), 2) != 2)
    return unreadable;
  return double(qFromBigEndian<qint16>(b));
}

// 轴均值步长（稀疏轴 georeference 近似；正步长由升序轴保证）。
double attrAxisMeanStep(const std::vector<int> &axis)
{
  if (axis.size() < 2)
    return 0.0;
  return double(axis.back() - axis.front()) / double(axis.size() - 1);
}

} // namespace

// 去重缓存产物名：<attrId>_<scope>_<hash12>.<ext>（参数包摘要前缀命名；
// 命中仍复验 sidecar/容器头内全量 hash——前缀只做寻址不做身份）。
QString attrCacheFilePath(const QString &outputDir, const QString &attrId,
                          const QString &scope, const QString &paramHash,
                          const QString &ext)
{
  return outputDir + QLatin1Char('/') + attrId + QLatin1Char('_') + scope +
         QLatin1Char('_') + paramHash.left(12) + QLatin1Char('.') + ext;
}

namespace
{

// GeoTIFF 缓存的身份 sidecar：<file>.prov.json——参数包摘要（栅格元数据
// PALEO_PARAM_HASH 双保险）。
// P2/W6：暂存名带 pid+随机数（本次发布尝试独占）——固定 .partial 名在
// 同 key 并发请求下互相覆盖对方的半成品；失败只清自己那份。后缀沿用
// metadata/atomicfile.h recover() 的 `.{name}.tmp.*` 孤儿 glob，硬崩溃
// 残留可被既有恢复机制清扫。
bool writeProvSidecar(const QString &provPath, const QString &paramHash,
                      const QString &attrId, const QString &scope)
{
  QJsonObject o;
  o.insert(QStringLiteral("paramHash"), paramHash);
  o.insert(QStringLiteral("attrId"), attrId);
  o.insert(QStringLiteral("scope"), scope);
  const QString partial =
      QStringLiteral("%1/.%2.tmp.%3-%4")
          .arg(QFileInfo(provPath).absolutePath(), QFileInfo(provPath).fileName())
          .arg(QCoreApplication::applicationPid())
          .arg(QRandomGenerator::global()->generate64(), 16, 16, QChar('0'));
  QFile f(partial);
  if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
    return false;
  // #322：短写必须拦。磁盘满时旧的 remove+rename 会删掉好 sidecar，再把半份
  // 文件改上去。改用 paleoReplaceFile——它直接用替换语义，不预删目标。
  // review-fix-dataio：短写（0 < n < size）同样是失败——只查 <0 会放行半截 sidecar。
  const QByteArray provBytes = QJsonDocument(o).toJson(QJsonDocument::Compact);
  if (f.write(provBytes) != provBytes.size() || !f.flush())
  {
    f.close();
    f.remove();
    return false;
  }
  f.close();
  if (!paleoReplaceFile(partial, provPath))
  {
    f.remove();
    return false;
  }
  return true;
}

QString readProvSidecarHash(const QString &provPath)
{
  QFile f(provPath);
  if (!f.open(QIODevice::ReadOnly))
    return QString();
  const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
  return o.value(QStringLiteral("paramHash")).toString();
}

// 时间切片逐道属性计算（瞬时族整道谱 / 时窗族垂向窗）——与剖面路径同一
// 核心序列（列 → 时间序 → 核 → 取样位），仅输出采样位而非整列。
paleo::seisattr::TraceAttribute traceAttributeKind(seismic::SeismicTaskService::SeismicAttrKind kind)
{
  using K = seismic::SeismicTaskService::SeismicAttrKind;
  using A = paleo::seisattr::TraceAttribute;
  switch (kind)
  {
  case K::Envelope: return A::Envelope;
  case K::InstPhase: return A::Phase;
  case K::InstFreq: return A::Frequency;
  case K::InstQ: return A::Quality;
  case K::Sweetness: return A::Sweetness;
  case K::Rms: return A::Rms;
  case K::MaxAbs: return A::MaxAbs;
  case K::MeanEnergy: return A::MeanEnergy;
  case K::Coherence: break;
  }
  return A::Envelope;
}

float attrSampleOfTrace(seismic::SeismicTaskService::SeismicAttrKind kind,
                        const float *trace, int n,
                        const seismic::SeismicTaskService::SeismicAttrParams &params,
                        double dtMs, int sampleIndex)
{
  using K = seismic::SeismicTaskService::SeismicAttrKind;
  if (kind == K::Coherence || n <= 0 || sampleIndex < 0 || sampleIndex >= n)
    return std::numeric_limits<float>::quiet_NaN();
  std::vector<float> out(static_cast<std::size_t>(n), std::numeric_limits<float>::quiet_NaN());
  paleo::seisattr::computeTraceAttribute(traceAttributeKind(kind), trace, n, params.windowHalfSamples, dtMs,
                                        out.data());
  return out[static_cast<std::size_t>(sampleIndex)];
}

// 整道属性计算（体扫描逐道全样）：结果写满 attr（长度 n，时间序）。
void attrTraceOfTrace(seismic::SeismicTaskService::SeismicAttrKind kind,
                      const float *trace, int n,
                      const seismic::SeismicTaskService::SeismicAttrParams &params,
                      double dtMs, float *attr)
{
  using K = seismic::SeismicTaskService::SeismicAttrKind;
  if (!attr || n <= 0)
    return;
  if (kind == K::Coherence)
  {
    std::fill(attr, attr + n, std::numeric_limits<float>::quiet_NaN());
    return;
  }
  paleo::seisattr::computeTraceAttribute(traceAttributeKind(kind), trace, n, params.windowHalfSamples, dtMs, attr);
}

// NaN 感知统计累积。
struct AttrScanStats
{
  float vMin = std::numeric_limits<float>::max();
  float vMax = std::numeric_limits<float>::lowest();
  qint64 valid = 0;
  void add(float v)
  {
    if (!std::isfinite(v))
      return;
    ++valid;
    if (v < vMin)
      vMin = v;
    if (v > vMax)
      vMax = v;
  }
  bool any() const { return valid > 0; }
};

} // namespace

QString SeismicTaskService::attrScanParamHash(const QString &scope,
                                              SeismicAttrKind kind,
                                              const SeismicAttrParams &params,
                                              const QString &sgyPath, int sampleIndex)
{
  QCryptographicHash h(QCryptographicHash::Sha256);
  h.addData("paleo-attrscan-v1\n");
  h.addData(scope.toUtf8());
  h.addData("\n");
  h.addData(seismicAttrId(kind).toUtf8());
  h.addData("\n");
  std::string p;
  p += std::to_string(params.windowHalfSamples) + ",";
  p += std::to_string(params.coherenceIlHalf) + ",";
  p += std::to_string(params.coherenceXlHalf) + ",";
  p += std::to_string(params.coherenceTimeHalf) + ",";
  p += std::to_string(params.coherenceWeighting) + "\n";
  h.addData(QByteArray(p.data(), qsizetype(p.size())));
  if (scope == QLatin1String("ts"))
    h.addData(QByteArray::number(sampleIndex) + "\n");
  const QFileInfo fi(sgyPath);
  h.addData(fi.absoluteFilePath().toUtf8());
  h.addData("\n");
  h.addData(QByteArray::number(fi.size()) + "," +
            QByteArray::number(fi.lastModified().toSecsSinceEpoch()) + "\n");
  return QString::fromLatin1(h.result().toHex());
}

PaleoTask *SeismicTaskService::startTimeSliceAttribute(
    std::shared_ptr<const SgyVolume> volume, SeismicAttrKind kind,
    const SeismicAttrParams &params, int sampleIndex, const QString &outputDir,
    std::function<void(bool success, const SeismicAttrTimeSliceResult &result)> onFinished)
{
  if (!taskService_)
  {
    if (onFinished)
    {
      SeismicAttrTimeSliceResult r;
      r.error = QStringLiteral("PaleoTaskService not set");
      onFinished(false, r);
    }
    return nullptr;
  }
  if (!volume || !volume->IsLoaded())
  {
    if (onFinished)
    {
      SeismicAttrTimeSliceResult r;
      r.error = QStringLiteral("地震体未加载（先完成体加载）");
      onFinished(false, r);
    }
    return nullptr;
  }
  if (sampleIndex < 0 || sampleIndex >= volume->SampleCount())
  {
    if (onFinished)
    {
      SeismicAttrTimeSliceResult r;
      r.error = QStringLiteral("采样号 %1 越界（0..%2）")
                    .arg(sampleIndex)
                    .arg(volume->SampleCount() - 1);
      onFinished(false, r);
    }
    return nullptr;
  }
  if (kind == SeismicAttrKind::Coherence &&
      (volume->InlineCount() <= 2 * params.coherenceIlHalf ||
       volume->XlineCount() <= 2 * params.coherenceXlHalf))
  {
    if (onFinished)
    {
      SeismicAttrTimeSliceResult r;
      r.error = QStringLiteral(
                    "测网过小（%1×%2 道），相干窗 ±%3×±%4 道后无完整窗——"
                    "拒绝产出全 NaN 图")
                    .arg(volume->InlineCount())
                    .arg(volume->XlineCount())
                    .arg(params.coherenceIlHalf)
                    .arg(params.coherenceXlHalf);
      onFinished(false, r);
    }
    return nullptr;
  }

  auto result = std::make_shared<SeismicAttrTimeSliceResult>();
  result->attrId = seismicAttrId(kind);
  result->sampleIndex = sampleIndex;

  const QString title = tr("地震属性时间切片 %1（样 %2）")
                            .arg(seismicAttrDisplayName(kind))
                            .arg(sampleIndex);
  const QString volumePath = paleo::fromFsPath(volume->Path());
  const double dtMs = double(volume->SampleIntervalUs()) / 1000.0;
  const double t0Ms = readSgyStartTimeMs(volumePath);

  auto work = [volume, kind, params, sampleIndex, outputDir, result, volumePath,
               dtMs, t0Ms](PaleoTask *task) -> QString {
    if (task->cancelRequested())
      return QString();
    // D-04：读不到延迟就失败，禁止把 NaN 当成 0 ms 写进时间切片。
    if (!std::isfinite(t0Ms))
    {
      result->error = QStringLiteral(
                          "无法读取 SEG-Y 首样延迟（%1）——拒绝把读取失败记成 0 ms")
                          .arg(volumePath);
      return result->error;
    }
    result->timeMs = t0Ms + double(sampleIndex) * dtMs;

    const QString paramHash =
        attrScanParamHash(QStringLiteral("ts"), kind, params, volumePath,
                          sampleIndex);
    result->paramHash = paramHash;

    // 同参数去重缓存：sidecar 全量 hash 复验 + 产物存在 + PALEO_* 身份
    // 元数据/地理参考可读回 → 命中不重算（统计从产物摘要回填——面板
    // 「有效 N/M」不撒谎）；摘要不全视同未命中重算。
    // P2/W5：命中还需 TIFF 内嵌身份（paramHash/attrId/sampleIndex）与本次
    // 请求逐项一致——文件名 hash12 只做寻址不充身份；不一致 = 陈旧/混合
    // 缓存对（如 TIFF 与 sidecar 发布错位），判 miss 重算，绝不把别的采样
    // 位/别的参数的统计回填给下游。
    QString cachePath;
    if (!outputDir.isEmpty())
    {
      cachePath = attrCacheFilePath(outputDir, result->attrId,
                                    QStringLiteral("ts"), paramHash,
                                    QStringLiteral("tif"));
      if (QFileInfo::exists(cachePath) &&
          readProvSidecarHash(cachePath + QStringLiteral(".prov.json")) ==
              paramHash)
      {
        paleo::sattr::AttrTimeSliceGrid summary;
        QString summaryErr;
        if (paleo::sattr::readTimeSliceGeoTiffSummary(cachePath, &summary,
                                                      &summaryErr) &&
            summary.paramHash == paramHash &&
            summary.attrId == result->attrId &&
            summary.sampleIndex == sampleIndex)
        {
          result->ok = true;
          result->cacheHit = true;
          result->cachePath = cachePath;
          result->nIl = summary.nIl;
          result->nXl = summary.nXl;
          result->valueMin = summary.valueMin;
          result->valueMax = summary.valueMax;
          result->validCells = summary.validCells;
          result->sampleIndex = sampleIndex;
          task->reportBytes(1, 1);
          return QString();
        }
      }
    }

    // 地理参考前置校验（诚实面）：无坐标/拟合失败 → 如实失败，不产
    // 非地理参考的「栅格」去冒充层树条目。
    auto mapper = seismic::SgyCoordinateMapper::Fit(*volume->Index());
    if (!mapper.valid())
    {
      result->error = QStringLiteral("源测网无法地理参考（%1）——时间切片"
                                     "属性需地理参考栅格产物，拒绝产出")
                          .arg(QString::fromStdString(
                              mapper.fit().rejectionReason));
      return result->error;
    }

    const std::vector<int> ilVals = volume->InlineValues();
    const std::vector<int> xlVals = volume->XlineValues();
    const int nIl = volume->InlineCount();
    const int nXl = volume->XlineCount();
    const int nS = volume->SampleCount();
    result->ilValues = ilVals;
    result->xlValues = xlVals;
    result->nIl = nIl;
    result->nXl = nXl;
    result->values.assign(std::size_t(nIl) * nXl,
                          std::numeric_limits<float>::quiet_NaN());

    QElapsedTimer clock;
    clock.start();
    // 进度单位 = 列（读 nIl·nXl + 算 nIl·nXl），单调；相干算阶段按整段补足。
    const qint64 totalUnits = 2 * qint64(nIl) * nXl;
    qint64 done = 0;

    if (kind == SeismicAttrKind::Coherence)
    {
      // 采样 slab：[s-tH, s+tH] ∩ [0, nS)——恰为目标采样的完整垂直窗
      // （边缘缩窗与整体系数一致）。IL×XL 全覆盖 → slab 相干中心面。
      const int s0 = std::max(0, sampleIndex - params.coherenceTimeHalf);
      const int s1 = std::min(nS - 1, sampleIndex + params.coherenceTimeHalf);
      const int slabN = s1 - s0 + 1;
      if (qint64(nIl) * nXl * slabN > std::numeric_limits<int>::max())
      {
        result->error = QStringLiteral("相干 slab 过大（%1×%2×%3 采样）——"
                                       "拒绝分配越界缓冲")
                            .arg(nIl)
                            .arg(nXl)
                            .arg(slabN);
        return result->error;
      }
      std::vector<float> slab(std::size_t(nIl) * nXl * slabN,
                              std::numeric_limits<float>::quiet_NaN());
      for (int il = 0; il < nIl; ++il)
      {
        if (task->cancelRequested())
          return QString();
        auto sliceProgress = [&task, &done, totalUnits](int processed, int total) {
          if (total > 0)
            task->reportBytes(done + processed, totalUnits);
          return !task->cancelRequested();
        };
        SgySliceImage slice;
        std::string extractErr;
        // B-3（full-audit-20261021，登记不修）：vendored SgyVolume 仅有整剖面
        // ExtractSlice（无采样窗读口），相干时间切片只需 ±tH 小窗却逐线解码
        // nS 全样——IO 放大 ≈ nS/(2tH+1)（典型 ~300×）。根治需 vendor 增窗
        // 读 API（集成边界外）；此注释把口径写进代码，防后来者误判读法已最优。
        if (!volume->ExtractSlice(SgySliceType::Inline, ilVals[std::size_t(il)],
                                  slice, extractErr, sliceProgress))
        {
          if (task->cancelRequested())
            return QString();
          result->error = QString::fromStdString(extractErr);
          return QStringLiteral("切片读取失败：%1").arg(result->error);
        }
        // #416：返回几何须与测网一致——错位/截断切片按下标读会越界。
        if (slice.width != nXl || slice.height != nS)
        {
          result->error = QStringLiteral("切片几何异常（%1×%2，预期 %3×%4）")
                              .arg(slice.width)
                              .arg(slice.height)
                              .arg(nXl)
                              .arg(nS);
          return result->error;
        }
        // 切片 [row][x]（row 0 = 最深）→ slab 道连续 [xl*slabN + w]。
        for (int xl = 0; xl < nXl; ++xl)
          for (int w = s0; w <= s1; ++w)
            slab[std::size_t((il * nXl + xl) * slabN + (w - s0))] =
                slice.values[std::size_t((nS - 1 - w) * nXl + xl)];
        done += nXl;
        task->reportStage(QStringLiteral("read"), int(done * 100 / totalUnits));
        task->reportBytes(done, totalUnits);
      }

      std::vector<float> coh(slab.size(),
                             std::numeric_limits<float>::quiet_NaN());
      const double ilSp = std::hypot(mapper.fit().a, mapper.fit().d) *
                          attrAxisMeanStep(ilVals);
      const double xlSp = std::hypot(mapper.fit().b, mapper.fit().e) *
                          attrAxisMeanStep(xlVals);
      // B-4（full-audit-20261021）：算阶段逐 inline 入账——此前读段结束即
      // 停在 50%，整个 semblance 计算期间进度恒半程、结束跳满（账本与实际
      // 工作量脱节）。
      paleo::seisattr::semblanceCoherenceWeighted(
          slab.data(), nIl, nXl, slabN, params.coherenceIlHalf,
          params.coherenceXlHalf, params.coherenceTimeHalf, ilSp, xlSp,
          params.coherenceWeighting == 1
              ? paleo::seisattr::CoherenceWeightMode::InverseDistance
              : paleo::seisattr::CoherenceWeightMode::Equal,
          coh.data(),
          [&task, done, totalUnits, nIl, nXl](int doneIl) {
            task->reportStage(
                QStringLiteral("compute"),
                int((done + qint64(doneIl) * nXl) * 100 / totalUnits));
            task->reportBytes(done + qint64(doneIl) * nXl, totalUnits);
          });
      AttrScanStats stats;
      for (int il = 0; il < nIl; ++il)
        for (int xl = 0; xl < nXl; ++xl)
        {
          const float v = coh[std::size_t((il * nXl + xl) * slabN +
                                          (sampleIndex - s0))];
          result->values[std::size_t(il * nXl + xl)] = v;
          stats.add(v);
        }
      if (stats.any())
      {
        result->valueMin = stats.vMin;
        result->valueMax = stats.vMax;
      }
      result->validCells = stats.valid;
      // 算段只覆盖内域（[ilHalf, nIl-ilHalf)），完成标记在此入账。
      task->reportBytes(totalUnits, totalUnits);
    }
    else
    {
      // 逐道族：逐 inline 读剖面 → 逐道整道谱/垂向窗 → 取采样位。
      // 列间独立——std::thread 分片并行（剖面路径同先例，≤min(4,hw) 片）。
      const unsigned int hw = std::thread::hardware_concurrency();
      const int nThreads = std::max(1, std::min<int>(4, int(hw)));
      AttrScanStats stats; // 主线程聚合（分片只写各自列段）
      for (int il = 0; il < nIl; ++il)
      {
        if (task->cancelRequested())
          return QString();
        auto sliceProgress = [&task, &done, totalUnits](int processed, int total) {
          if (total > 0)
            task->reportBytes(done + processed, totalUnits);
          return !task->cancelRequested();
        };
        SgySliceImage slice;
        std::string extractErr;
        if (!volume->ExtractSlice(SgySliceType::Inline, ilVals[std::size_t(il)],
                                  slice, extractErr, sliceProgress))
        {
          if (task->cancelRequested())
            return QString();
          result->error = QString::fromStdString(extractErr);
          return QStringLiteral("切片读取失败：%1").arg(result->error);
        }
        if (slice.width != nXl || slice.height != nS)
        {
          result->error = QStringLiteral("切片几何异常（%1×%2，预期 %3×%4）")
                              .arg(slice.width)
                              .arg(slice.height)
                              .arg(nXl)
                              .arg(nS);
          return result->error;
        }
        const int chunk = (nXl + nThreads - 1) / nThreads;
        auto runRange = [&](int x0, int xEnd) {
          std::vector<float> traceBuf(static_cast<std::size_t>(nS));
          for (int x = x0; x < xEnd; ++x)
          {
            for (int row = 0; row < nS; ++row)
              traceBuf[std::size_t(nS - 1 - row)] =
                  slice.values[std::size_t(row * nXl + x)];
            result->values[std::size_t(il * nXl + x)] =
                attrSampleOfTrace(kind, traceBuf.data(), nS, params, dtMs,
                                  sampleIndex);
          }
        };
        std::vector<std::thread> workers;
        auto joinGuard = qScopeGuard([&workers] {
          for (auto &w : workers) {
            if (w.joinable())
              w.join();
          }
        });
        WorkerExceptionSink workerErrors; // PW-014：工作分片异常转运，不 terminate
        for (int t = 1; t < nThreads; ++t)
        {
          const int x0 = std::min(nXl, t * chunk);
          const int x1 = std::min(nXl, x0 + chunk);
          if (x0 >= x1)
            break;
          workers.emplace_back(workerErrors.wrap(runRange), x0, x1);
        }
        runRange(0, std::min(nXl, chunk));
        for (auto &w : workers)
        {
          if (w.joinable())
            w.join();
        }
        workerErrors.rethrowIfAny();
        if (task->cancelRequested())
          return QString();
        for (int x = 0; x < nXl; ++x)
          stats.add(result->values[std::size_t(il * nXl + x)]);
        done += 2 * qint64(nXl); // 读 + 算各一列段
        task->reportStage(QStringLiteral("scan"), int(done * 100 / totalUnits));
        task->reportBytes(done, totalUnits);
      }
      if (stats.any())
      {
        result->valueMin = stats.vMin;
        result->valueMax = stats.vMax;
      }
      result->validCells = stats.valid;
    }
    result->readMs = double(clock.elapsed()); // 读算一体计时（分块交错）

    // 地理参考栅格落盘——缓存对提交协议（P2/W6）：
    //  · 取消闸：昂贵计算完成后、任何正式发布前复核取消状态；已取消则
    //    本请求不产正式缓存、不产 sidecar、不留暂存（cancelLeavesNo-
    //    PartialArtifact 口径）。
    //  · TIFF 先行、sidecar 后：两次 rename 不构成跨文件原子事务（如实
    //    注明）；sidecar 失败/崩溃遗留的混合对由命中侧「sidecar 全量 hash
    //    + TIFF 内嵌身份」双验判 miss，下次重算-发布治愈，不会误命中。
    //  · writer 自带独占暂存 + 重开校验 + 原子替换（#1024）——服务层不再
    //    叠固定 .partial（避免嵌套暂存与并发互踩）。
    //  · 提交点之后才观察到的取消：既成一致缓存是耐久事实——不删共享
    //    产物伪回滚，终态回执附缓存路径（见 finished 处理）。
    if (!outputDir.isEmpty())
    {
      if (task->cancelRequested())
        return QString(); // 正式提交点之前取消：无正式缓存/无 sidecar
      paleo::sattr::AttrTimeSliceGrid grid;
      grid.attrId = result->attrId;
      grid.nIl = result->nIl;
      grid.nXl = result->nXl;
      grid.ilValues = result->ilValues;
      grid.xlValues = result->xlValues;
      grid.values = result->values;
      grid.valueMin = result->valueMin;
      grid.valueMax = result->valueMax;
      grid.validCells = result->validCells;
      grid.sampleIndex = sampleIndex;
      grid.timeMs = result->timeMs;
      grid.sampleIntervalMs = dtMs;
      grid.startTimeMs = t0Ms;
      grid.sourceSgyPath = volumePath;
      grid.paramHash = paramHash;
      const double affine[6] = {mapper.fit().a, mapper.fit().b, mapper.fit().c,
                                mapper.fit().d, mapper.fit().e, mapper.fit().f};
      QDir().mkpath(outputDir);
      QString writeErr;
      if (!paleo::sattr::writeTimeSliceGeoTiff(cachePath, grid, affine, &writeErr))
      {
        result->error = writeErr;
        return QStringLiteral("时间切片栅格写入失败：%1").arg(writeErr);
      }
      if (!writeProvSidecar(cachePath + QStringLiteral(".prov.json"), paramHash,
                            result->attrId, QStringLiteral("ts")))
      {
        // TIFF 已是新内容、sidecar 还是旧/缺——混合对，下次读取判 miss；
        // 如实失败，不删已发布 TIFF（无跨文件回滚）。
        result->error = QStringLiteral("缓存 sidecar 写入失败：%1").arg(cachePath);
        return result->error;
      }
      result->cachePath = cachePath;
    }
    result->ok = true;
    return QString();
  };

  // 同体顶替：新扫描取消旧在途扫描，旧回调静默丢弃。
  if (!volumePath.isEmpty())
  {
    const auto it = inFlightAttrScans_.constFind(volumePath);
    if (it != inFlightAttrScans_.constEnd() && it.value())
    {
      it.value()->requestCancel();
      if (attrScanSuperseded_.contains(volumePath))
        attrScanSuperseded_[volumePath]->store(true);
    }
  }
  const auto superseded = std::make_shared<std::atomic_bool>(false);
  if (!volumePath.isEmpty())
  {
    attrScanSuperseded_[volumePath] = superseded;
  }
  PaleoTask *task = startBounded(title, work, QString(), /*quiet=*/false);
  if (!volumePath.isEmpty())
  {
    inFlightAttrScans_[volumePath] = task;
  }
  connect(task, &PaleoTask::finished, this,
          [this, task, volumePath, superseded, result, onFinished]() {
            if (inFlightAttrScans_.value(volumePath) == task)
            {
              inFlightAttrScans_.remove(volumePath);
              attrScanSuperseded_.remove(volumePath);
            }
            if (superseded->load())
              return; // 被顶替：静默丢弃（cancelled≠failed）
            if (!onFinished)
              return;
            // #976：发起时钉上的任务会话与当前会话不一致 → 旧工程结果不提交。
            if (taskService_ && task->session() != taskService_->session())
            {
              SeismicAttrTimeSliceResult stale;
              stale.attrId = result->attrId;
              stale.error = QStringLiteral("工程会话已切换，属性结果已丢弃");
              onFinished(false, stale);
              return;
            }
            if (task->state() == PaleoTask::State::Succeeded)
              onFinished(true, *result);
            else if (task->state() == PaleoTask::State::Cancelled)
            {
              SeismicAttrTimeSliceResult r;
              r.attrId = result->attrId;
              r.sampleIndex = result->sampleIndex;
              r.error = QStringLiteral("时间切片属性扫描已取消");
              if (!result->cachePath.isEmpty())
              {
                // P2/W6：提交点之后才观察到的取消——一致缓存已耐久发布，
                // 如实报告既成缓存事实（不删共享产物伪回滚）。
                r.cachePath = result->cachePath;
                r.paramHash = result->paramHash;
                r.error = QStringLiteral("时间切片属性扫描已取消（缓存已发布：%1）")
                              .arg(result->cachePath);
              }
              onFinished(false, r);
            }
            else
              onFinished(false, *result);
          });
  return task;
}

PaleoTask *SeismicTaskService::startAttributeVolume(
    std::shared_ptr<const SgyVolume> volume, SeismicAttrKind kind,
    const SeismicAttrParams &params, const QString &outputDir,
    std::function<void(bool success, const SeismicAttrVolumeResult &result)> onFinished)
{
  if (!taskService_)
  {
    if (onFinished)
    {
      SeismicAttrVolumeResult r;
      r.error = QStringLiteral("PaleoTaskService not set");
      onFinished(false, r);
    }
    return nullptr;
  }
  if (!volume || !volume->IsLoaded())
  {
    if (onFinished)
    {
      SeismicAttrVolumeResult r;
      r.error = QStringLiteral("地震体未加载（先完成体加载）");
      onFinished(false, r);
    }
    return nullptr;
  }
  if (kind == SeismicAttrKind::Coherence &&
      (volume->InlineCount() <= 2 * params.coherenceIlHalf ||
       volume->XlineCount() <= 2 * params.coherenceXlHalf))
  {
    if (onFinished)
    {
      SeismicAttrVolumeResult r;
      r.error = QStringLiteral(
                    "测网过小（%1×%2 道），相干窗 ±%3×±%4 道后无完整窗——"
                    "拒绝产出全 NaN 体")
                    .arg(volume->InlineCount())
                    .arg(volume->XlineCount())
                    .arg(params.coherenceIlHalf)
                    .arg(params.coherenceXlHalf);
      onFinished(false, r);
    }
    return nullptr;
  }
  // H1：属性体扫描必写 SATV 产物——无产物目录即如实拒绝（空目录会落根
  // 路径/跨体互相覆盖）。时间切片可无目录（纯扫描不落盘），体不行。
  if (outputDir.isEmpty())
  {
    if (onFinished)
    {
      SeismicAttrVolumeResult r;
      r.error = QStringLiteral("属性体扫描需产物目录（应用层未注入解释目录）");
      onFinished(false, r);
    }
    return nullptr;
  }
  // H2：道距加权需要物理道距（源自测网坐标仿射）——拟合失败时如实拒绝，
  // 不静默产出全 NaN 体并落缓存（与时间切片入口的地理参考校验同口径）。
  if (kind == SeismicAttrKind::Coherence && params.coherenceWeighting == 1)
  {
    auto mapper = SgyCoordinateMapper::Fit(*volume->Index());
    if (!mapper.valid())
    {
      if (onFinished)
      {
        SeismicAttrVolumeResult r;
        r.error = QStringLiteral(
                      "相干道距加权需测网地理参考拟合（%1）——等权档不受限，"
                      "或修复道头坐标后重试")
                      .arg(QString::fromStdString(
                          mapper.fit().rejectionReason));
        onFinished(false, r);
      }
      return nullptr;
    }
  }

  auto result = std::make_shared<SeismicAttrVolumeResult>();
  result->attrId = seismicAttrId(kind);

  const QString title =
      tr("地震属性体扫描 %1").arg(seismicAttrDisplayName(kind));
  const QString volumePath = paleo::fromFsPath(volume->Path());
  const double dtMs = double(volume->SampleIntervalUs()) / 1000.0;
  const double t0Ms = readSgyStartTimeMs(volumePath);

  auto work = [volume, kind, params, outputDir, result, volumePath, dtMs,
               t0Ms](PaleoTask *task) -> QString {
    if (task->cancelRequested())
      return QString();
    // D-04：读不到延迟就失败，禁止把 NaN 当成 0 ms 写进 SATV 头。
    if (!std::isfinite(t0Ms))
    {
      result->error = QStringLiteral(
                          "无法读取 SEG-Y 首样延迟（%1）——拒绝把读取失败记成 0 ms")
                          .arg(volumePath);
      return result->error;
    }
    const QString paramHash = attrScanParamHash(
        QStringLiteral("vol"), kind, params, volumePath, 0);
    result->paramHash = paramHash;

    // 去重缓存：SATV 头全量 hash 复验（容器身份自带，无需 sidecar）。
    QString cachePath;
    if (!outputDir.isEmpty())
    {
      cachePath = attrCacheFilePath(outputDir, result->attrId,
                                    QStringLiteral("vol"), paramHash,
                                    QStringLiteral("sattr"));
      paleo::sattr::SattrVolumeReader probe;
      if (QFileInfo::exists(cachePath) && probe.open(cachePath) &&
          probe.info().paramHash == paramHash)
      {
        const auto &info = probe.info();
        result->ok = true;
        result->cacheHit = true;
        result->path = cachePath;
        result->nIl = info.nIl;
        result->nXl = info.nXl;
        result->nS = info.nS;
        result->ilValues.assign(info.ilValues.begin(), info.ilValues.end());
        result->xlValues.assign(info.xlValues.begin(), info.xlValues.end());
        result->sampleIntervalMs = info.sampleIntervalMs;
        result->startTimeMs = info.startTimeMs;
        result->valueMin = info.valueMin;
        result->valueMax = info.valueMax;
        result->validCells = info.validCells;
        task->reportBytes(1, 1);
        return QString();
      }
    }

    const std::vector<int> ilVals = volume->InlineValues();
    const std::vector<int> xlVals = volume->XlineValues();
    const int nIl = volume->InlineCount();
    const int nXl = volume->XlineCount();
    const int nS = volume->SampleCount();

    auto mapper = seismic::SgyCoordinateMapper::Fit(*volume->Index());
    double ilSp = 0.0, xlSp = 0.0;
    if (mapper.valid())
    {
      ilSp = std::hypot(mapper.fit().a, mapper.fit().d) *
             attrAxisMeanStep(ilVals);
      xlSp = std::hypot(mapper.fit().b, mapper.fit().e) *
             attrAxisMeanStep(xlVals);
    }
    const auto weightMode =
        params.coherenceWeighting == 1
            ? paleo::seisattr::CoherenceWeightMode::InverseDistance
            : paleo::seisattr::CoherenceWeightMode::Equal;

    // 块尺寸：目标 ≤32MiB/块（滑窗+写块共用；相干 mini 体 = 块 + 双侧窗）。
    // 相干档块上限收到 8MiB——块内核计算一口算完，取消响应延迟以一块
    // 计算时长为上界（读/写路径的协作取消点不受影响）。
    const qint64 sliceFloats = qint64(nXl) * nS;
    const qint64 blockBudget =
        (kind == SeismicAttrKind::Coherence ? qint64(8) : qint64(32)) * 1024 *
        1024;
    const int blockIl = int(std::max<qint64>(
        1, std::min<qint64>(nIl, blockBudget / (sliceFloats * 4))));

    paleo::sattr::SattrVolumeInfo info;
    info.attrId = result->attrId;
    info.nIl = nIl;
    info.nXl = nXl;
    info.nS = nS;
    info.ilValues = QVector<int>(ilVals.begin(), ilVals.end());
    info.xlValues = QVector<int>(xlVals.begin(), xlVals.end());
    info.sampleIntervalMs = dtMs;
    info.startTimeMs = t0Ms;
    info.blockIl = blockIl;
    info.sourceSgyPath = volumePath;
    info.createdAt = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    info.paramHash = paramHash;
    info.windowHalfSamples = params.windowHalfSamples;
    info.coherenceIlHalf = params.coherenceIlHalf;
    info.coherenceXlHalf = params.coherenceXlHalf;
    info.coherenceTimeHalf = params.coherenceTimeHalf;
    info.coherenceWeighting = params.coherenceWeighting;
    info.ilTraceSpacing = ilSp;
    info.xlTraceSpacing = xlSp;

    if (!outputDir.isEmpty())
      QDir().mkpath(outputDir);
    const bool useCache = !outputDir.isEmpty();
    const QString finalPath =
        useCache ? cachePath
                 : outputDir + QLatin1Char('/') + result->attrId +
                       QStringLiteral("_vol.sattr");
    // begin 以 Truncate 打开。两条路径都写 finalPath+".partial"，成功后再
    // 替换；失败/取消只删 partial，不删已有最终文件。
    const QString writePath = finalPath + QStringLiteral(".partial");
    paleo::sattr::SattrVolumeWriter writer;
    QString err;
    if (!writer.begin(writePath, info, &err))
    {
      result->error = err;
      QFile::remove(writePath); // begin 失败不留截断残件
      return err;
    }
    // 取消/失败路径：弃半成品（关文件 + 删 .partial——取消不留下可误命中
    // 的残件；复跑从头写）。
    const auto abandonPartial = [&writer, &writePath]() {
      writer.abort();
      QFile::remove(writePath);
    };

    QElapsedTimer clock;
    clock.start();
    AttrScanStats stats;
    const bool coherence = kind == SeismicAttrKind::Coherence;
    const int ilHalf = coherence ? params.coherenceIlHalf : 0;
    // 进度单位 = 列：读（相干含滑窗重叠重读）+ 算 + 写。
    const int nChunks = (nIl + blockIl - 1) / blockIl;
    const qint64 readLines =
        coherence ? qint64(nIl) + qint64(2) * ilHalf * nChunks : qint64(nIl);
    const qint64 totalUnits = (readLines + qint64(nIl)) * nXl;
    qint64 done = 0;

    // 逐块扫描：读窗 [c0-ilHalf, c1+ilHalf)（非相干窗 = 块本身）。
    std::vector<float> mini; // 相干 mini 体（块 + 双侧邻线）
    if (coherence)
      mini.resize(std::size_t(blockIl + 2 * ilHalf) * nXl * nS);
    std::vector<float> coh;
    if (coherence)
      coh.resize(mini.size());

    for (int c0 = 0; c0 < nIl; c0 += blockIl)
    {
      const int c1 = std::min(nIl, c0 + blockIl);
      if (coherence)
      {
        const int w0 = c0 - ilHalf;
        const int w1 = c1 + ilHalf;
        const int miniRows = w1 - w0;
        const std::size_t traceLen = std::size_t(nXl) * nS;
        for (int L = w0; L < w1; ++L)
        {
          if (task->cancelRequested())
          {
            abandonPartial();
            return QString();
          }
          float *dst = mini.data() + std::size_t(L - w0) * traceLen;
          if (L < 0 || L >= nIl)
          {
            std::fill(dst, dst + traceLen,
                      std::numeric_limits<float>::quiet_NaN());
            continue;
          }
          auto sliceProgress = [&task, &done, totalUnits](int processed, int total) {
            if (total > 0)
              task->reportBytes(done + processed, totalUnits);
            return !task->cancelRequested();
          };
          SgySliceImage slice;
          std::string extractErr;
          if (!volume->ExtractSlice(SgySliceType::Inline, ilVals[std::size_t(L)],
                                    slice, extractErr, sliceProgress))
          {
            if (task->cancelRequested())
            {
              abandonPartial();
              return QString();
            }
            result->error = QString::fromStdString(extractErr);
            abandonPartial();
            return QStringLiteral("切片读取失败：%1").arg(result->error);
          }
          // #416：返回几何须与测网一致——相干窗按 nXl×nS 索引 values，
          // 错位/截断切片会越界读。
          if (slice.width != nXl || slice.height != nS)
          {
            result->error = QStringLiteral("切片几何异常（%1×%2，预期 %3×%4）")
                                .arg(slice.width)
                                .arg(slice.height)
                                .arg(nXl)
                                .arg(nS);
            abandonPartial();
            return result->error;
          }
          // [row][x] → 道连续 [xl*nS+s]（转置教训同剖面路径）
          for (int xl = 0; xl < nXl; ++xl)
            for (int s = 0; s < nS; ++s)
              dst[std::size_t(xl) * nS + std::size_t(s)] =
                  slice.values[std::size_t((nS - 1 - s) * nXl + xl)];
          done += nXl;
          task->reportStage(QStringLiteral("read"), int(done * 100 / totalUnits));
          task->reportBytes(done, totalUnits);
        }
        paleo::seisattr::semblanceCoherenceWeighted(
            mini.data(), miniRows, nXl, nS, ilHalf, params.coherenceXlHalf,
            params.coherenceTimeHalf, ilSp, xlSp, weightMode, coh.data());
        for (int r = 0; r < c1 - c0; ++r)
        {
          const float *line =
              coh.data() + std::size_t(ilHalf + r) * std::size_t(nXl) * nS;
          for (std::size_t i = 0; i < std::size_t(nXl) * nS; ++i)
            stats.add(line[i]);
          if (!writer.writeInline(line, &err))
          {
            result->error = err;
            abandonPartial();
            return err;
          }
          done += nXl;
        }
        task->reportStage(QStringLiteral("compute"), int(done * 100 / totalUnits));
        task->reportBytes(done, totalUnits);
      }
      else
      {
        const unsigned int hw = std::thread::hardware_concurrency();
        const int nThreads = std::max(1, std::min<int>(4, int(hw)));
        const int chunk = (nXl + nThreads - 1) / nThreads;
        std::vector<float> outTrace(std::size_t(nXl) * nS,
                                    std::numeric_limits<float>::quiet_NaN());
        for (int L = c0; L < c1; ++L)
        {
          if (task->cancelRequested())
          {
            abandonPartial();
            return QString();
          }
          auto sliceProgress = [&task, &done, totalUnits](int processed, int total) {
            if (total > 0)
              task->reportBytes(done + processed, totalUnits);
            return !task->cancelRequested();
          };
          SgySliceImage slice;
          std::string extractErr;
          if (!volume->ExtractSlice(SgySliceType::Inline, ilVals[std::size_t(L)],
                                    slice, extractErr, sliceProgress))
          {
            if (task->cancelRequested())
            {
              abandonPartial();
              return QString();
            }
            result->error = QString::fromStdString(extractErr);
            abandonPartial();
            return QStringLiteral("切片读取失败：%1").arg(result->error);
          }
          // #416：返回几何须与测网一致——并行分片按下标读 values，
          // 错位/截断切片会越界读。
          if (slice.width != nXl || slice.height != nS)
          {
            result->error = QStringLiteral("切片几何异常（%1×%2，预期 %3×%4）")
                                .arg(slice.width)
                                .arg(slice.height)
                                .arg(nXl)
                                .arg(nS);
            abandonPartial();
            return result->error;
          }
          // 列分片并行：列 → 时间序 → 整道属性 → 道连续写出位。
          auto runRange = [&](int x0, int xEnd) {
            std::vector<float> traceBuf(static_cast<std::size_t>(nS));
            for (int x = x0; x < xEnd; ++x)
            {
              for (int row = 0; row < nS; ++row)
                traceBuf[std::size_t(nS - 1 - row)] =
                    slice.values[std::size_t(row * nXl + x)];
              attrTraceOfTrace(kind, traceBuf.data(), nS, params, dtMs,
                               outTrace.data() + std::size_t(x) * nS);
            }
          };
          std::vector<std::thread> workers;
          auto joinGuard = qScopeGuard([&workers] {
            for (auto &w : workers) {
              if (w.joinable())
                w.join();
            }
          });
          WorkerExceptionSink workerErrors; // PW-014：工作分片异常转运，不 terminate
          for (int t = 1; t < nThreads; ++t)
          {
            const int x0 = std::min(nXl, t * chunk);
            const int x1 = std::min(nXl, x0 + chunk);
            if (x0 >= x1)
              break;
            workers.emplace_back(workerErrors.wrap(runRange), x0, x1);
          }
          runRange(0, std::min(nXl, chunk));
          for (auto &w : workers)
          {
            if (w.joinable())
              w.join();
          }
          workerErrors.rethrowIfAny();
          if (task->cancelRequested())
          {
            abandonPartial();
            return QString();
          }
          for (int x = 0; x < nXl; ++x)
            for (int s = 0; s < nS; ++s)
              stats.add(outTrace[std::size_t(x) * nS + std::size_t(s)]);
          if (!writer.writeInline(outTrace.data(), &err))
          {
            result->error = err;
            abandonPartial();
            return err;
          }
          done += 2 * qint64(nXl); // 读 + 算写各一列段
          task->reportStage(QStringLiteral("scan"), int(done * 100 / totalUnits));
          task->reportBytes(done, totalUnits);
        }
      }
    }
    if (!writer.finish(stats.any() ? double(stats.vMin) : 0.0,
                       stats.any() ? double(stats.vMax) : 0.0, stats.valid, &err))
    {
      result->error = err;
      abandonPartial(); // 失败只删 .partial
      return err;
    }
    // 落名走替换语义（#322/atomicfile 口径，同时间切片路径）：
    // QFile::rename 在目标已存在时直接失败。失败只删 .partial，不删已有最终文件。
    if (!paleoReplaceFile(writePath, finalPath))
    {
      result->error = QStringLiteral("缓存产物落名失败：%1").arg(finalPath);
      QFile::remove(writePath);
      return result->error;
    }

    result->ok = true;
    result->path = finalPath;
    result->nIl = nIl;
    result->nXl = nXl;
    result->nS = nS;
    result->ilValues = ilVals;
    result->xlValues = xlVals;
    result->sampleIntervalMs = dtMs;
    result->startTimeMs = t0Ms;
    if (stats.any())
    {
      result->valueMin = stats.vMin;
      result->valueMax = stats.vMax;
    }
    result->validCells = stats.valid;
    result->readMs = double(clock.elapsed());
    return QString();
  };

  // 同体顶替（时间切片扫描同口径）。
  if (!volumePath.isEmpty())
  {
    const auto it = inFlightAttrScans_.constFind(volumePath);
    if (it != inFlightAttrScans_.constEnd() && it.value())
    {
      it.value()->requestCancel();
      if (attrScanSuperseded_.contains(volumePath))
        attrScanSuperseded_[volumePath]->store(true);
    }
  }
  const auto superseded = std::make_shared<std::atomic_bool>(false);
  if (!volumePath.isEmpty())
  {
    attrScanSuperseded_[volumePath] = superseded;
  }
  PaleoTask *task = startBounded(title, work, QString(), /*quiet=*/false);
  if (!volumePath.isEmpty())
  {
    inFlightAttrScans_[volumePath] = task;
  }
  connect(task, &PaleoTask::finished, this,
          [this, task, volumePath, superseded, result, onFinished]() {
            if (inFlightAttrScans_.value(volumePath) == task)
            {
              inFlightAttrScans_.remove(volumePath);
              attrScanSuperseded_.remove(volumePath);
            }
            if (superseded->load())
              return; // 被顶替：静默丢弃（cancelled≠failed）
            if (!onFinished)
              return;
            // #976：发起时钉上的任务会话与当前会话不一致 → 旧工程结果不提交。
            if (taskService_ && task->session() != taskService_->session())
            {
              SeismicAttrVolumeResult stale;
              stale.attrId = result->attrId;
              stale.error = QStringLiteral("工程会话已切换，属性结果已丢弃");
              onFinished(false, stale);
              return;
            }
            if (task->state() == PaleoTask::State::Succeeded)
              onFinished(true, *result);
            else if (task->state() == PaleoTask::State::Cancelled)
            {
              SeismicAttrVolumeResult r;
              r.attrId = result->attrId;
              r.error = QStringLiteral("属性体扫描已取消");
              onFinished(false, r);
            }
            else
              onFinished(false, *result);
          });
  return task;
}

} // namespace seismic
