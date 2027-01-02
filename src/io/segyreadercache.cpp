// 层：数据
// io 角色：持久化
#include "segyreader.h"
#include "segyformat.h"
#include "segydecode.h"
#include "segyindexstore.h"
#include "segyindexvalidate.h"
#include "segyreader_internal.h"

#include "../domain/arearules.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QThread>
#include <QThreadPool>
#include <QtEndian>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>
#include <mutex>
#include <optional>
#include <vector>

using namespace segydetail;

namespace
{
// 缓存命中前按 open()/并行扫描同一口径解析文本头声明的 INLINE/X-LINE 字节位：
// snapshot() 落盘的是 resolve 之后的偏移，命中判定必须与之一致（IO-02-F01）。
std::optional<std::array<int, 4>> resolveCachedHeaderWords(const QString &path,
                                                           const AreaRules::SegyIndexing &baseRules)
{
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly))
    return std::nullopt;
  const qint64 fileSize = file.size();
  uchar bin[400];
  if (fileSize < 3600 || !file.seek(3200) ||
      file.read(reinterpret_cast<char *>(bin), 400) != 400)
    return std::nullopt;
  const bool le = segyDetectLittleEndian(bin);
  const int binNs = rdU16(bin + 20, le);
  const qint16 formatCode = rdI16(bin + 24, le);
  const qint16 extHeaders = rdI16(bin + 304, le);
  const int sampleBytes = segySampleBytesForFormat(formatCode);
  if (binNs <= 0 || sampleBytes <= 0 || extHeaders < -1)
    return std::nullopt;
  qint64 offset = 3600;
  if (extHeaders == -1)
  {
    bool foundEnd = false;
    while (offset + 3200 <= fileSize)
    {
      if (!file.seek(offset))
        return std::nullopt;
      const QByteArray record = file.read(3200);
      if (record.size() != 3200)
        return std::nullopt;
      offset += 3200;
      if (paleo::segycodec::isEndTextHeaderRecord(record))
      {
        foundEnd = true;
        break;
      }
    }
    if (!foundEnd)
      return std::nullopt;
  }
  else
    offset += static_cast<qint64>(extHeaders) * 3200;
  if (offset <= 0 || offset >= fileSize)
    return std::nullopt;
  AreaRules::SegyIndexing rules = baseRules;
  resolveTextHeaderLineOffsets(file, le, sampleBytes, offset, fileSize, binNs, &rules);
  return std::array<int, 4>{rules.inlineWordOffset, rules.crosslineWordOffset,
                            rules.fieldRecordOffset, rules.cdpXlineOffset};
}
} // namespace

// ===========================================================================
// wave/io-perf-cache D2：磁盘索引层（openCached/snapshot/restore）+ 并行扫描
// + 断点续扫 + 空洞统计（#1027 批12 留 paleo_io，io 角色：持久化）。
// ===========================================================================

void SegyReader::adoptIndexLineRange()
{
  if (m_index.isEmpty())
    return;
  qint32 ilMin = m_index.first().inlineNo;
  qint32 ilMax = ilMin;
  qint32 xlMin = m_index.first().xlineNo;
  qint32 xlMax = xlMin;
  for (const IndexEntry &e : m_index)
  {
    ilMin = qMin(ilMin, e.inlineNo);
    ilMax = qMax(ilMax, e.inlineNo);
    xlMin = qMin(xlMin, e.xlineNo);
    xlMax = qMax(xlMax, e.xlineNo);
  }
  m_geometry.inlineMin = ilMin;
  m_geometry.inlineMax = ilMax;
  m_geometry.xlineMin = xlMin;
  m_geometry.xlineMax = xlMax;
}

void SegyReader::adoptStartTimeFromOffset(qint64 headerOffset)
{
  QFile local(m_path);
  if (!local.open(QIODevice::ReadOnly) || !local.seek(headerOffset))
    return;
  uchar h[240];
  if (local.read(reinterpret_cast<char *>(h), 240) == 240)
    m_geometry.startTimeMs = static_cast<double>(rdI16(h + 108, m_littleEndian));
}

bool SegyReader::snapshot(SegyIndexStore::StoredIndex *out) const
{
  if (m_index.isEmpty() || m_path.isEmpty())
    return false;
  const QFileInfo fi(m_path);
  out->ident = SegyIndexStore::identityOf(fi);
  out->samplesPerTrace = m_samplesPerTrace;
  out->sampleIntervalUs = qRound(m_sampleIntervalUs);
  out->formatCode = m_formatCode;
  out->binLineNo = m_binLineNo;
  out->firstTraceOffset = m_firstTraceOffset;
  out->geometry = m_geometry;
  out->headerWordOffsets = {m_indexingRules.inlineWordOffset, m_indexingRules.crosslineWordOffset,
                            m_indexingRules.fieldRecordOffset, m_indexingRules.cdpXlineOffset};
  out->dialectFlags = static_cast<quint8>(
      (m_dialect.xlineFromCdp ? 0x1 : 0x0) |
      (m_dialect.cornerFromCdpXY ? 0x2 : 0x0) |
      (m_littleEndian ? 0x4 : 0x0)); // PW-070：bit2 小端
  // P2/#1026（v6）：布局标记随快照落盘；变道长带逐道 ns 供审计/恢复证明
  // 覆盖范围，固定布局按全局道长同余验证（不落 ns 表）。
  out->layoutKind = m_sawVariableNs ? 'V' : 'F';
  out->traceNs = m_sawVariableNs ? m_traceNs : QVector<quint16>();
  out->inlineNos.resize(m_index.size());
  out->xlineNos.resize(m_index.size());
  out->offsets.resize(m_index.size());
  for (int i = 0; i < m_index.size(); ++i)
  {
    out->inlineNos[i] = m_index.at(i).inlineNo;
    out->xlineNos[i] = m_index.at(i).xlineNo;
    out->offsets[i] = m_index.at(i).offset;
  }
  out->badTraceOffsets = m_badTraceOffsets;
  out->complete = !m_lastScanPartial;
  out->scannedOffset = m_lastScanPartial ? m_scannedOffset : fi.size();
  out->prefixFingerprint =
      SegyIndexStore::prefixFingerprintOf(m_path, qMin<qint64>(64 * 1024, fi.size()));
  return true;
}

bool SegyReader::restore(const SegyIndexStore::StoredIndex &in, const QString &path)
{
  if (in.inlineNos.size() != in.xlineNos.size() ||
      in.inlineNos.size() != in.offsets.size() || in.inlineNos.isEmpty())
    return false;
  // review-fix-dataio：缓存索引是磁盘上的外部数据（可能损坏/被篡改），
  // 全部校验通过后才改写成员。P2/#1026 起与 load()/loadForResume() 同走
  // SegyIndexAudit：除数组一致性/头块范围外，还证明每道完整采样载荷
  //（240 + ns·sampleBytes）在文件内、道序平铺无重叠、checkpoint 上界无
  // +4096 宽容——旧口径只查道头 240 字节在界内。
  const qint64 fileSize = QFileInfo(path).size();
  if (!SegyIndexAudit::validate(in, fileSize).isEmpty())
    return false;
  m_indexingRules = {in.headerWordOffsets[0], in.headerWordOffsets[1],
                     in.headerWordOffsets[2], in.headerWordOffsets[3]};
  // #290：方言口径随索引恢复——resumeScan() 按同一口径取字。
  m_dialect.xlineFromCdp = (in.dialectFlags & 0x1) != 0;
  m_dialect.cornerFromCdpXY = (in.dialectFlags & 0x2) != 0;
  m_samplesPerTrace = in.samplesPerTrace;
  m_sampleIntervalUs = static_cast<float>(in.sampleIntervalUs);
  m_formatCode = in.formatCode;
  m_littleEndian = (in.dialectFlags & 0x4) != 0; // PW-070
  m_sampleBytes = segySampleBytesForFormat(m_formatCode);
  if (m_sampleBytes == 0)
    return false;
  // P2/#1026（v6）：布局口径随索引恢复——变道长快照带逐道 ns；变道长
  // 一律 complete（审计已拒 checkpoint），续扫契约不适用。
  m_sawVariableNs = (in.layoutKind == 'V');
  m_traceNs = m_sawVariableNs ? in.traceNs : QVector<quint16>();
  m_binLineNo = in.binLineNo;
  m_firstTraceOffset = in.firstTraceOffset;
  m_geometry = in.geometry;
  m_badTraceOffsets = in.badTraceOffsets;
  m_index.resize(in.inlineNos.size());
  for (int i = 0; i < in.inlineNos.size(); ++i)
    m_index[i] = IndexEntry{in.inlineNos.at(i), in.xlineNos.at(i), in.offsets.at(i)};
  m_path = path;
  m_lastScanPartial = !in.complete;
  m_scannedOffset = in.scannedOffset;
  rebuildLineHashes();
  return true;
}

SegyIndexStore::IndexStats SegyReader::indexStats() const
{
  SegyIndexStore::StoredIndex snap;
  if (!snapshot(&snap))
    return SegyIndexStore::IndexStats();
  return SegyIndexStore::computeStats(snap);
}

bool SegyReader::scanParallel(QFile &file, qint64 firstTraceOffset, qint64 traceSize,
                              qint64 traceCount, QString *error, const SegyOptions *opts,
                              bool xlineFromCdp, bool cornerFromCdpXY)
{
  const QString path = m_path;
  const AreaRules::SegyIndexing sidx = m_indexingRules;
  const int ns = m_samplesPerTrace;
  const bool le = m_littleEndian; // PW-070
  // 方言字节位（与顺序 open() 同判据，调用方探针后传入）：crossline 恒 0 且
  // CDP 变化 → crossline 取 CDP；源点坐标恒 0 且 CDP X/Y 非零 → 角点取 181-188。
  const int xlineOff = xlineFromCdp ? sidx.cdpXlineOffset : sidx.crosslineWordOffset;
  const int coordXOff = cornerFromCdpXY ? 180 : 72;
  const int coordYOff = cornerFromCdpXY ? 184 : 76;

  struct Shard
  {
      qint64 from = 0, to = 0;
      bool ok = false;
      bool cancelled = false;
      QString err;
      QVector<qint32> inlines, xlines;
      QVector<qint64> offsets, bad;
      QVector<double> xs, ys;
  };
  // A compact survey can be scanned from one bounded read on the already-open
  // file. Large or widely spaced traces keep the sparse, per-shard I/O path.
  QByteArray compact;
  const qint64 bytes = traceCount * traceSize; // derived from the verified fixed-stride file size
  if (traceSize <= 4096 && bytes <= 8 * 1024 * 1024) {
    if (!file.seek(firstTraceOffset) || (compact = file.read(bytes)).size() != bytes) {
      if (error) *error = QStringLiteral("Truncated fixed-stride SEG-Y data");
      return false;
    }
  }
  const auto *data = compact.isEmpty() ? nullptr : reinterpret_cast<const uchar *>(compact.constData());
  const int maxThreads = data ? 1 : qBound(1, QThread::idealThreadCount(), 4);
  const int shardCount = static_cast<int>(qMin<qint64>(traceCount, maxThreads));
  std::vector<Shard> shards(static_cast<size_t>(shardCount));
  const qint64 per = traceCount / shardCount;
  const qint64 rem = traceCount % shardCount;
  qint64 start = 0;
  for (int s = 0; s < shardCount; ++s)
  {
    const qint64 count = per + (s < static_cast<int>(rem) ? 1 : 0);
    shards[static_cast<size_t>(s)].from = start;
    shards[static_cast<size_t>(s)].to = start + count;
    start += count;
  }

  std::atomic_bool cancelled{false};
  std::mutex progressMutex;
  std::mutex cancelMutex; // SegyOptions::cancel 未承诺线程安全：所有调用串行化
  QThreadPool pool;
  pool.setMaxThreadCount(maxThreads);
  for (int s = 0; s < shardCount; ++s)
  {
    Shard &sh = shards[static_cast<size_t>(s)];
    auto scan = [&sh, &cancelled, &progressMutex, &cancelMutex, data, path, firstTraceOffset, traceSize, traceCount, &sidx, ns, le,
                xlineOff, coordXOff, coordYOff, opts]() {
      QFile local(path);
      const auto mode = traceSize > 4096 ? QIODevice::ReadOnly | QIODevice::Unbuffered : QIODevice::ReadOnly;
      if (!data && !local.open(mode))
      {
        sh.err = QStringLiteral("cannot reopen %1").arg(path);
        return;
      }
      uchar header[240];
      for (qint64 i = sh.from; i < sh.to; ++i)
      {
        if ((i & 127) == 0)
        {
          bool stop = cancelled.load();
          if (!stop && opts && opts->cancel)
          {
            std::lock_guard<std::mutex> cLock(cancelMutex);
            stop = opts->cancel();
          }
          if (stop)
          {
            cancelled.store(true);
            sh.cancelled = true;
            sh.err = QStringLiteral("cancelled");
            return;
          }
        }
        const qint64 offset = firstTraceOffset + i * traceSize;
        const uchar *h = data ? data + i * traceSize : header;
        if (!data && (!local.seek(offset) ||
            local.read(reinterpret_cast<char *>(header), sizeof(header)) != sizeof(header)))
        {
          sh.err = QStringLiteral("Truncated trace header at offset %1").arg(offset);
          return;
        }
        // PW-071：与顺序扫描同一判据——仅显式 Corrupt 记坏道；ns 偏大/偏小
        // 一律视作变道长（此前 >ns 记坏道、<ns 才作废，两路分叉）。
        const SegyReader::TraceNsInfo nsInfo = traceNsOf(h, le, ns);
        if (nsInfo.cls == SegyReader::TraceNsClass::Corrupt)
        {
          sh.bad.append(offset); // D2.7：固定道长布局——跳过并记录，不整体作废
          continue;
        }
        if (nsInfo.cls == SegyReader::TraceNsClass::Variable)
        {
          // A-11（full-audit-20261020）：固定步长读位下道头 ns 与二进制头
          // 不符——变道长布局误入并行路径的错位特征（eligibility 只抽查
          // 前 8 道，尾部切换道长的文件可穿透）。错位后的 inline/xline 全是
          // 垃圾且会被 checkpoint 固化长期复用：整体作废（FA-003 同路）转
          // 顺序扫描按实际文件界重建。
          sh.err = QStringLiteral(
              "Variable trace length at offset %1 (fixed-step parallel scan aborted)")
                       .arg(offset);
          return;
        }
        const qint16 scal = rdI16(h + 70, le);
        const double coordScale =
            (scal == 0 || scal == 1) ? 1.0
                                      : (scal > 0 ? static_cast<double>(scal)
                                                  : 1.0 / -static_cast<double>(scal));
        sh.inlines.append(rdI32(h + sidx.inlineWordOffset, le));
        sh.xlines.append(rdI32(h + xlineOff, le));
        sh.offsets.append(offset);
        sh.xs.append(static_cast<double>(rdI32(h + coordXOff, le)) * coordScale);
        sh.ys.append(static_cast<double>(rdI32(h + coordYOff, le)) * coordScale);
        if (opts && opts->progress && ((i - sh.from) % 128) == 0)
        {
          std::lock_guard<std::mutex> pLock(progressMutex);
          opts->progress(offset, firstTraceOffset + traceCount * traceSize);
        }
      }
      sh.ok = true;
    };
    if (data)
      scan();
    else
      pool.start(scan);
  }
  while (!pool.waitForDone(50))
  {
    std::lock_guard<std::mutex> cLock(cancelMutex);
    if (opts && opts->cancel && opts->cancel()) cancelled.store(true);
  }

  // 合并（分片连续有序 → 文件道序保持）。
  for (const Shard &sh : shards)
  {
    for (int i = 0; i < sh.inlines.size(); ++i)
      m_index.append(IndexEntry{sh.inlines.at(i), sh.xlines.at(i), sh.offsets.at(i)});
    m_badTraceOffsets += sh.bad;
    if (!sh.ok)
    {
      if (sh.cancelled)
      {
        // 用户取消：保留「连续前缀」为部分索引（checkpoint 续扫口径不变）。
        m_lastScanPartial = true;
        m_scannedOffset = firstTraceOffset + static_cast<qint64>(m_index.size() + m_badTraceOffsets.size()) * traceSize;
        // 几何冻结在本函数后部。取消若直接返回，checkpoint 会带上默认 0，
        // resumeScan 的 qMin 会把线号范围钉死。
        adoptIndexLineRange();
        if (!m_index.isEmpty())
          adoptStartTimeFromOffset(m_index.first().offset);
        if (error)
          *error = sh.err;
        return false;
      }
      // FA-003：读错误（截断/坏扇区/网络盘瞬时失败）不是可续扫状态——
      // 不置 m_lastScanPartial、不落 checkpoint，让 openCached 落到既有的
      // 顺序路径重试（openCached 注释明言的设计意图；顺序扫描按实际文件
      // 界收尾，对截断尾更宽容）。
      if (error)
        *error = sh.err;
      return false;
    }
  }

  // 几何冻结（与顺序路径同一算法：运行 min/max + 中点二分四角槽位）。
  QVector<double> xs, ys;
  for (const Shard &sh : shards)
  {
    xs += sh.xs;
    ys += sh.ys;
  }
  if (!m_index.isEmpty())
  {
    adoptIndexLineRange();
    m_geometry.cornerX[0] = m_geometry.cornerX[1] = m_geometry.cornerX[2] = m_geometry.cornerX[3] = xs.first();
    m_geometry.cornerY[0] = m_geometry.cornerY[1] = m_geometry.cornerY[2] = m_geometry.cornerY[3] = ys.first();
    for (int i = 0; i < m_index.size(); ++i)
    {
      const int slot = cornerSlot(m_index.at(i).inlineNo, m_index.at(i).xlineNo, m_geometry);
      m_geometry.cornerX[slot] = xs.at(i);
      m_geometry.cornerY[slot] = ys.at(i);
    }
  }
  freezeCorners(xs, ys);
  // 与顺序扫描和 checkpoint 续扫一致：跳过坏道，从首个有效道读取延迟。
  if (!m_index.isEmpty())
    adoptStartTimeFromOffset(m_index.first().offset);
  m_lastScanPartial = false;
  m_scannedOffset = firstTraceOffset + traceCount * traceSize;
  rebuildLineHashes();
  return true;
}

bool SegyReader::resumeScan(QFile &file, const SegyIndexStore::StoredIndex &partial,
                            QString *error, const SegyOptions *opts)
{
  // 续扫前提：固定道长（ns 恒定）——增长量必须是整道。
  const qint64 traceSize = 240 + qint64(partial.samplesPerTrace) * m_sampleBytes;
  const bool le = m_littleEndian; // restore() 已从 dialectFlags 读回
  const qint64 fileSize = file.size();
  if ((fileSize - partial.scannedOffset) % traceSize != 0)
  {
    if (error)
      *error = QStringLiteral("appended bytes are not whole traces (%1 + %2 bytes)")
                   .arg(partial.scannedOffset)
                   .arg(fileSize - partial.scannedOffset);
    return false;
  }
  const AreaRules::SegyIndexing sidx = m_indexingRules;
  // #290：方言口径 = 首扫快照（restore() 从 checkpoint 读回），与首扫取字
  // 位一致——否则续扫段的 crossline/角点按标准字解码，索引自相矛盾。
  const int xlineOff = m_dialect.xlineFromCdp ? sidx.cdpXlineOffset
                                            : sidx.crosslineWordOffset;
  const int coordXOff = m_dialect.cornerFromCdpXY ? 180 : 72;
  const int coordYOff = m_dialect.cornerFromCdpXY ? 184 : 76;
  // 恢复出来的几何可能仍是默认 0（旧 checkpoint，或并行取消落在冻结之前）。
  // 先按已有索引重算线号和起始时间，再折入新道。
  adoptIndexLineRange();
  if (!m_index.isEmpty())
    adoptStartTimeFromOffset(m_index.first().offset);
  uchar trHdr[240];
  qint64 offset = partial.scannedOffset;
  while (offset + 240 <= fileSize)
  {
    if (opts && (m_index.size() % 128) == 0)
    {
      if (opts->cancel && opts->cancel())
      {
        if (error)
          *error = QStringLiteral("cancelled");
        m_lastScanPartial = true;
        m_scannedOffset = offset;
        return false;
      }
      if (opts->progress)
        opts->progress(offset, fileSize);
    }
    if (!file.seek(offset) || file.read(reinterpret_cast<char *>(trHdr), 240) != 240)
    {
      if (error)
        *error = QStringLiteral("Truncated trace header at offset %1").arg(offset);
      return false;
    }
    const TraceNsInfo nsInfo = traceNsOf(trHdr, le, partial.samplesPerTrace);
    if (nsInfo.cls == TraceNsClass::Corrupt)
    {
      m_badTraceOffsets.append(offset); // D2.7
      offset += traceSize;
      continue;
    }
    if (nsInfo.cls == TraceNsClass::Variable)
    {
      // PW-071：续扫按固定步长取字，变道长会错位——放弃续扫（调用方转全新扫描）。
      if (error)
        *error = QStringLiteral("Variable trace length at offset %1 (resume aborted)").arg(offset);
      return false;
    }
    if (m_sampleIntervalUs <= 0.0f)
    {
      const quint16 traceDt = rdU16(trHdr + 116, le);
      if (traceDt > 0)
        m_sampleIntervalUs = static_cast<float>(traceDt);
    }
    IndexEntry e;
    e.offset = offset;
    e.inlineNo = rdI32(trHdr + sidx.inlineWordOffset, m_littleEndian);
    e.xlineNo = rdI32(trHdr + xlineOff, m_littleEndian);
    // 几何延续（同一运行 min/max + 槽位规则）。
    const qint16 scal = rdI16(trHdr + 70, m_littleEndian);
    const double coordScale =
        (scal == 0 || scal == 1) ? 1.0
                                 : (scal > 0 ? static_cast<double>(scal)
                                             : 1.0 / -static_cast<double>(scal));
    const double cx = static_cast<double>(rdI32(trHdr + coordXOff, m_littleEndian)) * coordScale;
    const double cy = static_cast<double>(rdI32(trHdr + coordYOff, m_littleEndian)) * coordScale;
    if (m_index.isEmpty())
    {
      m_geometry.inlineMin = m_geometry.inlineMax = e.inlineNo;
      m_geometry.xlineMin = m_geometry.xlineMax = e.xlineNo;
      for (int k = 0; k < 4; ++k)
      {
        m_geometry.cornerX[k] = cx;
        m_geometry.cornerY[k] = cy;
      }
    }
    else
    {
      m_geometry.inlineMin = qMin<qint32>(m_geometry.inlineMin, e.inlineNo);
      m_geometry.inlineMax = qMax<qint32>(m_geometry.inlineMax, e.inlineNo);
      m_geometry.xlineMin = qMin<qint32>(m_geometry.xlineMin, e.xlineNo);
      m_geometry.xlineMax = qMax<qint32>(m_geometry.xlineMax, e.xlineNo);
      const int slot = cornerSlot(e.inlineNo, e.xlineNo, m_geometry);
      m_geometry.cornerX[slot] = cx;
      m_geometry.cornerY[slot] = cy;
    }
    m_index.append(e);
    offset += traceSize;
  }
  if (!freezeCornersFromFile(file, m_dialect.cornerFromCdpXY))
  {
    if (error)
      *error = QStringLiteral("无法读取测区四角的道头");
    return false;
  }
  m_lastScanPartial = false;
  m_scannedOffset = fileSize;
  rebuildLineHashes();
  return true;
}

bool SegyReader::openCached(const QString &path, const QString &indexCacheDir,
                            QString *error, const SegyOptions *opts)
{
  resetState();
  m_indexingRules = AreaRules::active().segy;
  const std::array<int, 4> requestedWords = {m_indexingRules.inlineWordOffset,
      m_indexingRules.crosslineWordOffset, m_indexingRules.fieldRecordOffset, m_indexingRules.cdpXlineOffset};
  const AreaRules::SegyIndexing baseRules = m_indexingRules;
  std::optional<std::array<int, 4>> resolvedWords;
  const auto offsetsMatch = [&](const std::array<int, 4> &storedOffsets) {
    if (storedOffsets == requestedWords)
      return true;
    if (!resolvedWords.has_value())
      resolvedWords = resolveCachedHeaderWords(path, baseRules);
    return resolvedWords.has_value() && storedOffsets == *resolvedWords;
  };
  SegyIndexStore::ensureLegacyGlobalCacheDir(); // D2.1：vendor 全局缓存目录预建
  const QFileInfo fi(path);
  if (!fi.exists())
  {
    if (error) *error = QStringLiteral("File does not exist: %1").arg(path);
    return false;
  }
  SegyIndexStore store(indexCacheDir);

  // 1) 精确身份命中（完整索引）→ 免扫直读。
  QString reason;
  if (auto stored = store.load(fi, /*partialOk=*/false, &reason))
  {
    if (offsetsMatch(stored->headerWordOffsets) && restore(*stored, path))
    {
      if (opts && opts->progress)
        opts->progress(fi.size(), fi.size()); // 命中即收敛 100%
      return true;
    }
  }

  QFile file(path);
  if (!file.open(QIODevice::ReadOnly))
  {
    if (error) *error = QStringLiteral("Cannot open file: %1").arg(path);
    return false;
  }

  // 2) checkpoint / 追加增长 → 断点续扫（D2.5/D2.8）。
  if (auto partial = store.loadForResume(fi, &reason))
  {
    if (offsetsMatch(partial->headerWordOffsets) && restore(*partial, path))
    {
      if (resumeScan(file, *partial, error, opts))
      {
        SegyIndexStore::StoredIndex done;
        if (snapshot(&done))
          store.save(done); // 完成态按新身份重存（失败降级无缓存）
        return true;
      }
      if (m_lastScanPartial)
      {
        // 续扫又被取消——checkpoint 再落一截。
        SegyIndexStore::StoredIndex cp;
        if (snapshot(&cp))
          store.save(cp);
        return false;
      }
      // PW-071：非取消的续扫失败（变道长/截断）→ 丢弃半恢复状态，落到全新扫描
      //（保留本次请求的取字口径 m_indexingRules）。
      const AreaRules::SegyIndexing keepRules = m_indexingRules;
      resetState();
      m_indexingRules = keepRules;
    }
  }

  // 3) 全新扫描：固定道长 + 标准 inline 索引 → 并行（D2.9）；否则顺序 open()。
  {
    // 轻量头部解析（extHeaders >= 0 的常规布局；-1 EBCDIC 扩展头走顺序路径）。
    uchar bin[400];
    if (file.seek(3200) && file.read(reinterpret_cast<char *>(bin), 400) == 400)
    {
      const bool le = segyDetectLittleEndian(bin); // PW-070
      const quint16 binDt = rdU16(bin + 16, le);
      const int binNs = rdU16(bin + 20, le);
      const qint16 formatCode = rdI16(bin + 24, le);
      const qint16 extHeaders = rdI16(bin + 304, le);
      const int sampleBytes = segySampleBytesForFormat(formatCode);
      const qint64 firstTraceOffset = 3600 + static_cast<qint64>(extHeaders) * 3200;
      const qint64 traceSize = 240 + static_cast<qint64>(binNs) * qMax(sampleBytes, 1);
      const qint64 tail = fi.size() - firstTraceOffset;
      bool eligible = extHeaders >= 0 && binNs > 0 && sampleBytes > 0 &&
                      tail > 0 && tail % traceSize == 0 && fi.size() > 1024 * 1024;
      if (eligible)
        resolveTextHeaderLineOffsets(file, le, sampleBytes, firstTraceOffset, fi.size(), binNs, &m_indexingRules);
      const AreaRules::SegyIndexing sidx = m_indexingRules;
      // inline 字须全文件变化（ordinal 方言走顺序路径）；抽查首/中/尾 + 前缀 8 道 ns。
      if (eligible)
      {
        const qint64 traceCountTotal = tail / traceSize;
        const qint64 probes[] = {0, traceCountTotal / 3, traceCountTotal * 2 / 3, traceCountTotal - 1};
        qint32 firstInline = 0; bool haveFirst = false, anyDifferent = false;
        for (qint64 t : probes)
        {
          uchar h[240];
          if (!file.seek(firstTraceOffset + t * traceSize) || file.read(reinterpret_cast<char *>(h), 240) != 240)
          { eligible = false; break; }
          const qint32 v = rdI32(h + sidx.inlineWordOffset, le);
          if (!haveFirst) { firstInline = v; haveFirst = true; }
          else if (v != firstInline) anyDifferent = true;
        }
        if (eligible && haveFirst && !anyDifferent) eligible = false;
        for (qint64 t = 0; eligible && t < 8 && t < traceCountTotal; ++t)
        {
          uchar h[240];
          if (!file.seek(firstTraceOffset + t * traceSize) || file.read(reinterpret_cast<char *>(h), 240) != 240)
          { eligible = false; break; }
          if (traceNsOf(h, le, binNs).cls == TraceNsClass::Variable) eligible = false;
        }
      }
      if (eligible)
      {
        m_path = path;
        m_samplesPerTrace = binNs;
        m_sampleIntervalUs = static_cast<float>(binDt > 0 ? binDt : 0);
        m_formatCode = formatCode;
        m_littleEndian = le;
        m_sampleBytes = sampleBytes;
        m_firstTraceOffset = firstTraceOffset;
        const qint64 traceCount = tail / traceSize;
        // 方言探针（与顺序 open() 同判据）：并行分片按此选 crossline/坐标
        // 字节位。inline 恒定（ordinal 方言）已在 eligibility 中排除。
        const bool xlineFromCdp =
            probeFieldAllZero(file, le, sampleBytes, firstTraceOffset, fi.size(), binNs,
                              sidx.crosslineWordOffset) &&
            probeFieldVaries(file, le, sampleBytes, firstTraceOffset, fi.size(), binNs,
                             sidx.cdpXlineOffset);
        const bool cornerFromCdpXY =
            probeFieldAllZero(file, le, sampleBytes, firstTraceOffset, fi.size(), binNs, 72) &&
            probePairHasNonZero(file, le, sampleBytes, firstTraceOffset, fi.size(), binNs, 180, 184);
        // #290：方言口径快照进成员（checkpoint/完成索引落盘带同一口径）。
        m_dialect.xlineFromCdp = xlineFromCdp;
        m_dialect.cornerFromCdpXY = cornerFromCdpXY;
        if (scanParallel(file, firstTraceOffset, traceSize, traceCount, error, opts,
                         xlineFromCdp, cornerFromCdpXY))
        {
          SegyIndexStore::StoredIndex done;
          if (snapshot(&done))
            store.save(done);
          return true;
        }
        if (m_lastScanPartial)
        {
          SegyIndexStore::StoredIndex cp;
          if (snapshot(&cp))
            store.save(cp); // 取消 checkpoint（失败降级）
          return false;
        }
        // 非取消失败（坏道头读失败等）→ 落到顺序路径重试。
        resetState();
        file.seek(0);
      }
    }
  }

  // 4) 顺序 open()（既有语义），成功后发布索引。
  const bool ok = open(path, error, opts);
  if (ok)
  {
    SegyIndexStore::StoredIndex done;
    if (snapshot(&done))
      store.save(done);
    return true;
  }
  if (m_lastScanPartial)
  {
    // ordinal 方言（inlineNo 全 0 占位）没有可续扫的最终语义——不 checkpoint。
    bool ordinal = true;
    for (const IndexEntry &e : m_index)
      if (e.inlineNo != 0)
      {
        ordinal = false;
        break;
      }
    // B6：变道长布局不落 checkpoint——resumeScan 按固定步长推进，变道长的
    // 断点续扫会把错位的道头当好道收进索引（宁可重扫，不装作可续）。
    if (!ordinal && !m_index.isEmpty() && !m_sawVariableNs)
    {
      SegyIndexStore::StoredIndex cp;
      if (snapshot(&cp))
        store.save(cp);
    }
  }
  return false;
}
