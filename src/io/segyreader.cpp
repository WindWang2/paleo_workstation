// 层：数据
// io 角色：解析
#include "segyreader.h"
#include "segyformat.h"
#include "segydecode.h"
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
#include <vector>

using namespace segydetail;

// ---- #1027 批12：纯头解析/探针/顺序扫描/开卷（磁盘索引缓存见 segyreadercache.cpp） ----

// 头解析段：3200 字节文本头之后的 400 字节二进制头 + 扩展文本头。
bool SegyReader::parseSegyHeaders(QFile &file, const QString &path, qint64 fileSize,
                                  int *binNs, int *binEnsTraces, QString *error)
{
  uchar bin[400];
  if (!file.seek(3200) || file.read(reinterpret_cast<char *>(bin), 400) != 400)
  {
    if (error)
      *error = QStringLiteral("Incomplete binary header: %1").arg(path);
    return false;
  }

  // PW-070：先判字节序，其后所有字按同一字节序读；ns/dt 按 rev1 无符号读。
  m_littleEndian = segyDetectLittleEndian(bin);
  const bool le = m_littleEndian;
  m_binLineNo = rdI32(bin + 4, le);
  m_sawVariableNs = false;
  const quint16 binDt = rdU16(bin + 16, le);
  *binNs = rdU16(bin + 20, le);
  m_formatCode = rdI16(bin + 24, le);
  const qint16 extHeaders = rdI16(bin + 304, le);

  if (*binNs <= 0)
  {
    if (error)
      *error = QStringLiteral("Invalid samples per trace in binary header (ns=%1)").arg(*binNs);
    return false;
  }
  m_sampleBytes = segySampleBytesForFormat(m_formatCode);
  if (m_sampleBytes == 0)
  {
    if (error)
      *error = QStringLiteral("Unsupported SEG-Y format code %1 (supported: 1=IBM, 2=int32, 3=int16, 5=IEEE, 8=int8)").arg(m_formatCode);
    return false;
  }

  m_samplesPerTrace = *binNs;
  m_sampleIntervalUs = static_cast<float>(binDt > 0 ? binDt : 0);

  qint64 offset = 3600;
  if (extHeaders < -1)
  {
    if (error) *error = QStringLiteral("Invalid extended textual header count %1").arg(extHeaders);
    return false;
  }
  if (extHeaders == -1)
  {
    bool foundEnd = false;
    while (offset + 3200 <= fileSize)
    {
      if (!file.seek(offset)) break;
      const QByteArray record = file.read(3200);
      if (record.size() != 3200) break;
      offset += 3200;
      if (paleo::segycodec::isEndTextHeaderRecord(record))
      {
        foundEnd = true;
        break;
      }
    }
    if (!foundEnd)
    {
      if (error) *error = QStringLiteral("Extended textual headers have no SEG EndText record");
      return false;
    }
  }
  else
    offset += static_cast<qint64>(extHeaders) * 3200;
  if (offset > fileSize)
  {
    if (error)
      *error = QStringLiteral("File truncated before trace data (offset %1 exceeds file size %2)").arg(offset).arg(fileSize);
    return false;
  }
  if (offset == fileSize)
  {
    if (error)
      *error = QStringLiteral("File contains 0 traces");
    return false;
  }
  m_firstTraceOffset = offset;
  *binEnsTraces = rdU16(bin + 12, le); // 二进制头字节 13-14：每条 inline 道数
  return true;
}

// 探针段：道头方言判定（#290 快照进 m_dialect 供三条扫描路径共用）。
void SegyReader::probeDialect(QFile &file, qint64 offset, qint64 fileSize, int binNs,
                              bool *ordinalIndex)
{
  // inline/crossline 道头固定为标准位（plan §2）：偏移 188/192（SEG-Y 1-based
  // 字节 189/193）。本工区文件偏移 188 恒为 0——该字在首段不变时按道号索引：
  //   inline = base + 道号/N（N = 一条 inline 的道数），crossline = 该道 CDP
  //   （偏移 20）。不回退去读偏移 8/20；道数、CDP 顺序、角点对不上就停止，
  //   并排报出期望值和读到的值。
  // 道头偏移经 AreaRules（segy 道号索引约定；第二工区方言经 project_area.json
  // 覆盖，见 docs/AREA_PARAMETERS.md）——open() 开始取一份快照，全程一致。
  const AreaRules::SegyIndexing sidx = m_indexingRules;
  // 方言探针（命名空间级共用实现，与 openCached() 并行路径同一判据）。
  const auto fieldVaries = [&](int fieldOff) -> bool {
    return probeFieldVaries(file, m_littleEndian, m_sampleBytes, offset, fileSize, binNs, fieldOff);
  };
  const bool ordinalIdx = !fieldVaries(sidx.inlineWordOffset);

  // P?（demo 工区方言，工区 docx 道头契约「道号位置 21 / X=181 / Y=185」）：
  // ①标准 inline 位有效、crossline 位（字节 193）恒 0 且 CDP（字节 21）在变化
  //   → crossline 取 CDP；
  // ②角点坐标对（偏移 72/76，源点 X/Y）恒 0 而 CDP X/Y（偏移 180/184）非零
  //   → 角点取 181-188。两者都是探针判据（≤4096 道），既有布局（72/76 有值、
  //   193 有值）不触发，行为逐字节不变。
  const auto fieldAllZero = [&](int fieldOff) -> bool {
    return probeFieldAllZero(file, m_littleEndian, m_sampleBytes, offset, fileSize, binNs, fieldOff);
  };
  const auto pairHasNonZero = [&](int offA, int offB) -> bool {
    return probePairHasNonZero(file, m_littleEndian, m_sampleBytes, offset, fileSize, binNs, offA, offB);
  };
  const bool xlineFromCdp = !ordinalIdx &&
                            fieldAllZero(sidx.crosslineWordOffset) &&
                            fieldVaries(sidx.cdpXlineOffset);
  const bool cornerFromCdpXY = fieldAllZero(72) && pairHasNonZero(180, 184);
  // #290：方言口径快照进成员——snapshot() 随 checkpoint/完成索引落盘，
  // restore() 后 resumeScan() 按同一口径续扫。
  m_dialect.xlineFromCdp = xlineFromCdp;
  m_dialect.cornerFromCdpXY = cornerFromCdpXY;
  *ordinalIndex = ordinalIdx;
}

// 扫描段：顺序逐道读 240 字节道头，跳过样本区，建 m_index + 冻结几何。
bool SegyReader::scanTracesSequential(QFile &file, qint64 offset, qint64 fileSize, int binNs,
                                      bool ordinalIndex, double *delayMs, qint32 *firstLineWord,
                                      qint32 *firstFieldRec, QVector<double> *ordX,
                                      QVector<double> *ordY, QString *error,
                                      const SegyOptions *opts)
{
  const AreaRules::SegyIndexing sidx = m_indexingRules;
  const bool xlineFromCdp = m_dialect.xlineFromCdp;
  const bool cornerFromCdpXY = m_dialect.cornerFromCdpXY;
  // 索引道：只读 240 字节道头；样本区用 seek 跳过——打开内存不随体增长。
  uchar trHdr[240];
  bool sawTrace = false;
  QVector<double> &ordXs = *ordX;
  QVector<double> &ordYs = *ordY;
  while (offset + 240 <= fileSize)
  {
    // D1 进度/取消：每 128 道 ≈ 数百 KB–数 MB 一次，任务面板据此画进度条。
    if (opts && (m_index.size() % 128) == 0)
    {
      if (opts->cancel && opts->cancel())
      {
        if (error)
          *error = QStringLiteral("cancelled");
        // D2.8：取消不清索引——m_lastScanPartial + m_scannedOffset 供
        // openCached() checkpoint 续扫（ordinal 模式由调用方识别后放弃）。
        m_lastScanPartial = true;
        m_scannedOffset = offset;
        // 首道延迟已在 sawTrace 时写入 delayMs；取消也要带进 checkpoint。
        if (sawTrace)
          m_geometry.startTimeMs = *delayMs;
        return false;
      }
      if (opts->progress)
        opts->progress(offset, fileSize);
    }
    if (!file.seek(offset) || file.read(reinterpret_cast<char *>(trHdr), 240) != 240)
    {
      if (error)
        *error = QStringLiteral("Truncated trace header at offset %1").arg(offset);
      m_index.clear();
      return false;
    }

    const bool le = m_littleEndian;
    const qint64 sb = m_sampleBytes;
    const TraceNsInfo nsInfo = traceNsOf(trHdr, le, binNs);
    const quint16 traceNs = rdU16(trHdr + 114, le);
    const quint16 traceDt = rdU16(trHdr + 116, le);
    if (nsInfo.cls == TraceNsClass::Corrupt)
    {
      // B6（wave/deepen-perf）坏道跳过放宽：固定步长布局（此前所有道
      // ns==binNs 或 0）下，负 ns 与并行/resume 路径同语义——跳过并记录，
      // 不整体作废；变道长布局下坏道的后续边界不可恢复，保持整索引报错
      //（契约记录 docs/perf/INDEX_FORMAT.md §3）。
      if (m_sawVariableNs)
      {
        if (error)
          *error = QStringLiteral("Corrupt trace ns (%1) at trace index %2 in a "
                                  "variable-trace-length layout (alignment unrecoverable)")
                       .arg(traceNs)
                       .arg(m_index.size());
        m_index.clear();
        return false;
      }
      if (fileSize - (offset + 240) < static_cast<qint64>(binNs) * sb)
      {
        if (error) *error = QCoreApplication::translate("SegyReader",
            "坏道样点区截断（偏移 %1，需要 %2 字节，剩余 %3）")
            .arg(offset + 240).arg(static_cast<qint64>(binNs) * sb).arg(fileSize - offset - 240);
        m_index.clear();
        return false;
      }
      m_badTraceOffsets.append(offset); // 仅完整的固定道长坏道才可跳过
      offset += 240 + static_cast<qint64>(binNs) * sb;
      continue;
    }
    const int ns = nsInfo.ns;
    if (nsInfo.cls == TraceNsClass::Variable)
      m_sawVariableNs = true; // B6：变道长布局观察——checkpoint 契约门用
    if (m_sampleIntervalUs <= 0.0f && traceDt > 0)
      m_sampleIntervalUs = static_cast<float>(traceDt);
    if (ns <= 0)
    {
      if (error)
        *error = QStringLiteral("Corrupt trace ns (%1) at trace index %2").arg(ns).arg(m_index.size());
      m_index.clear();
      return false;
    }
    // 样本区必须完整在文件内（截断的尾道是错误，不静默丢）。
    if (fileSize - (offset + 240) < static_cast<qint64>(ns) * sb)
    {
      if (error)
        *error = QStringLiteral("Truncated trace samples at offset %1 (needs %2 bytes, remaining %3)")
                     .arg(offset + 240)
                     .arg(static_cast<qint64>(ns) * sb)
                     .arg(fileSize - (offset + 240));
      m_index.clear();
      return false;
    }

    IndexEntry e;
    e.offset = offset;
    if (!sawTrace)
    {
      sawTrace = true;
      *delayMs = static_cast<double>(rdI16(trHdr + 108, m_littleEndian)); // 字节 109-110
    }

    // survey 坐标（角点）：偏移 72/76（源点 X/Y，1 基字节 73/77）或——探针判
    // 该对恒 0 且 CDP X/Y（偏移 180/184，1 基字节 181-188）非零时——后者
    //（demo 工区方言，见 probeDialect() 注释）。比例因子（偏移 70）为 0 或 1
    // 都按原值取整数；正值乘、负值除。
    const int coordXOff = cornerFromCdpXY ? 180 : 72;
    const int coordYOff = cornerFromCdpXY ? 184 : 76;
    const qint16 scal = rdI16(trHdr + 70, m_littleEndian);
    const double coordScale =
        (scal == 0 || scal == 1) ? 1.0
                                 : (scal > 0 ? static_cast<double>(scal)
                                             : 1.0 / -static_cast<double>(scal));
    const double cx = static_cast<double>(rdI32(trHdr + coordXOff, m_littleEndian)) * coordScale;
    const double cy = static_cast<double>(rdI32(trHdr + coordYOff, m_littleEndian)) * coordScale;

    if (ordinalIndex)
    {
      // 探测段内 inline 字（约定偏移）不变才进这条路；半路再变说明探测段不
      // 代表全文件，按 plan 报出期望值和读到的值后停止，不改读别的字节。
      const qint32 lineWord = rdI32(trHdr + sidx.inlineWordOffset, m_littleEndian);
      if (m_index.isEmpty())
      {
        *firstLineWord = lineWord;
        *firstFieldRec = rdI32(trHdr + sidx.fieldRecordOffset, m_littleEndian); // 道号索引的 inline 起点（本文件 1315）
      }
      else if (lineWord != *firstLineWord)
      {
        if (error)
          *error = QStringLiteral("inline word at trace-header offset %4 must stay constant for "
                                  "ordinal indexing: expected %1, read %2 at trace %3")
                       .arg(*firstLineWord)
                       .arg(lineWord)
                       .arg(m_index.size())
                       .arg(sidx.inlineWordOffset);
        m_index.clear();
        return false;
      }
      e.inlineNo = 0;                 // 占位：收尾统一按道号赋值
      e.xlineNo = rdI32(trHdr + sidx.cdpXlineOffset, m_littleEndian); // crossline = 该道 CDP（plan §2）
      ordXs.append(cx);
      ordYs.append(cy);
    }
    else
    {
      e.inlineNo = rdI32(trHdr + sidx.inlineWordOffset, m_littleEndian);    // 标准 inline 字节位（1-based 字节 189）
      // 标准 crossline 字节位（1-based 字节 193）；探针判其恒 0 且 CDP 变化时
      // 回退取 CDP（demo 工区「道号位置 21」方言）。
      e.xlineNo = rdI32(trHdr + (xlineFromCdp ? sidx.cdpXlineOffset
                                             : sidx.crosslineWordOffset), m_littleEndian);

      // survey 几何冻结：范围 + 四角 (x,y)。
      if (m_index.isEmpty())
      {
        m_geometry.inlineMin = m_geometry.inlineMax = e.inlineNo;
        m_geometry.xlineMin = m_geometry.xlineMax = e.xlineNo;
        m_geometry.cornerX[0] = m_geometry.cornerX[1] = m_geometry.cornerX[2] = m_geometry.cornerX[3] = cx;
        m_geometry.cornerY[0] = m_geometry.cornerY[1] = m_geometry.cornerY[2] = m_geometry.cornerY[3] = cy;
      }
      else
      {
        if (e.inlineNo < m_geometry.inlineMin)
          m_geometry.inlineMin = e.inlineNo;
        if (e.inlineNo > m_geometry.inlineMax)
          m_geometry.inlineMax = e.inlineNo;
        if (e.xlineNo < m_geometry.xlineMin)
          m_geometry.xlineMin = e.xlineNo;
        if (e.xlineNo > m_geometry.xlineMax)
          m_geometry.xlineMax = e.xlineNo;
      }
      const int slot = cornerSlot(e.inlineNo, e.xlineNo, m_geometry);
      m_geometry.cornerX[slot] = cx;
      m_geometry.cornerY[slot] = cy;
    }

    m_index.append(e);
    m_traceNs.append(static_cast<quint16>(ns)); // P2/#1026：逐道有效 ns（变道长布局的覆盖证明）
    offset += 240 + static_cast<qint64>(ns) * sb;
  }
  if (offset != fileSize)
  {
    if (error) *error = QCoreApplication::translate("SegyReader",
        "道头截断（偏移 %1，剩余 %2 字节，需要 240 字节）").arg(offset).arg(fileSize - offset);
    m_index.clear();
    return false;
  }
  if (m_index.isEmpty())
  {
    if (error)
      *error = QStringLiteral("File contains 0 traces");
    return false;
  }
  return true;
}

// ordinal 收尾段：偏移 188 全程不变 → 按道号索引（plan §2）。
bool SegyReader::finalizeOrdinalIndexing(int binEnsTraces, qint32 firstLineWord,
                                         qint32 firstFieldRec, const QVector<double> &ordX,
                                         const QVector<double> &ordY, QString *error)
{
  // inline = base + 道号/N，crossline = 该道 CDP。道数、CDP 顺序、角点对不
  // 上就报数停止。
  const int n = m_index.size();

  // N = 一条 inline 的道数：CDP 序列首次回落处；全程不回落 → 全文件一条线。
  int perLine = n;
  for (int i = 1; i < n; ++i)
  {
    if (m_index.at(i).xlineNo < m_index.at(i - 1).xlineNo)
    {
      perLine = i;
      break;
    }
  }
  // 二进制头字节 13-14 声明的每条 inline 道数若与 CDP 回落不符 → 对不上。
  if (binEnsTraces > 0 && binEnsTraces != perLine)
  {
    if (error)
      *error = QStringLiteral("traces-per-inline mismatch: binary header declares %1, CDP order gives %2")
                   .arg(binEnsTraces)
                   .arg(perLine);
    m_index.clear();
    return false;
  }
  // 道数：总道数必须是每条 inline 道数的整数倍（残线属截断）。
  if (n % perLine != 0)
  {
    if (error)
      *error = QStringLiteral("trace count mismatch: expected a multiple of %1 traces per inline, read %2 traces")
                   .arg(perLine)
                   .arg(n);
    m_index.clear();
    return false;
  }
  // CDP 顺序：后续每条线必须重复第一条线的 CDP 序列。
  for (int i = perLine; i < n; ++i)
  {
    if (m_index.at(i).xlineNo != m_index.at(i - perLine).xlineNo)
    {
      if (error)
        *error = QStringLiteral("CDP order mismatch at trace %1: expected %2 (first line at same position), read %3")
                     .arg(i)
                     .arg(m_index.at(i - perLine).xlineNo)
                     .arg(m_index.at(i).xlineNo);
      m_index.clear();
      return false;
    }
  }
  // 角点一致性：线内 x 不减、随线号 y 不减（整齐测网的结构校验）。
  for (int i = 1; i < n; ++i)
  {
    if (i % perLine != 0 && ordX.at(i) < ordX.at(i - 1))
    {
      if (error)
        *error = QStringLiteral("corner coordinate mismatch at trace %1: expected x >= %2, read %3")
                     .arg(i)
                     .arg(ordX.at(i - 1))
                     .arg(ordX.at(i));
      m_index.clear();
      return false;
    }
    if (i >= perLine && ordY.at(i) < ordY.at(i - perLine))
    {
      if (error)
        *error = QStringLiteral("corner coordinate mismatch at trace %1: expected y >= %2, read %3")
                     .arg(i)
                     .arg(ordY.at(i - perLine))
                     .arg(ordY.at(i));
      m_index.clear();
      return false;
    }
  }

  // inline = base + 道号/N：base 取首道 field record（本文件 = 1315），
  // field record 为空时退回偏移 188 的恒定值。
  const qint32 base = firstFieldRec != 0 ? firstFieldRec : firstLineWord;
  const int lines = n / perLine;
  // #83：base 来自不可信道头——base + lines - 1 越过 qint32 即有符号溢出（UB）。
  if (qint64(base) + qint64(lines) - 1 > std::numeric_limits<qint32>::max())
  {
    if (error)
      *error = QStringLiteral("inline numbering overflows qint32 (base %1, %2 lines)")
                   .arg(base)
                   .arg(lines);
    m_index.clear();
    return false;
  }
  for (int i = 0; i < n; ++i)
    m_index[i].inlineNo = base + i / perLine;

  m_geometry.inlineMin = base;
  m_geometry.inlineMax = base + lines - 1;
  m_geometry.xlineMin = m_index.first().xlineNo;
  m_geometry.xlineMax = m_index.first().xlineNo;
  for (int i = 0; i < n; ++i)
  {
    if (m_index.at(i).xlineNo < m_geometry.xlineMin)
      m_geometry.xlineMin = m_index.at(i).xlineNo;
    if (m_index.at(i).xlineNo > m_geometry.xlineMax)
      m_geometry.xlineMax = m_index.at(i).xlineNo;
  }
  // 四角 = 四条极端道的坐标（整齐网格上即精确角点）：先在线内找
  // xlMin/xlMax 的位置，再取首末两条线的对应道。
  // slot：(inlMin,xlMin)=0 (inlMin,xlMax)=1 (inlMax,xlMax)=2 (inlMax,xlMin)=3。
  int jMin = 0, jMax = 0;
  for (int j = 1; j < perLine; ++j)
  {
    if (m_index.at(j).xlineNo < m_index.at(jMin).xlineNo)
      jMin = j;
    if (m_index.at(j).xlineNo > m_index.at(jMax).xlineNo)
      jMax = j;
  }
  const int lastLine = n - perLine;
  m_geometry.cornerX[0] = ordX.at(jMin);             m_geometry.cornerY[0] = ordY.at(jMin);
  m_geometry.cornerX[1] = ordX.at(jMax);             m_geometry.cornerY[1] = ordY.at(jMax);
  m_geometry.cornerX[2] = ordX.at(lastLine + jMax);  m_geometry.cornerY[2] = ordY.at(lastLine + jMax);
  m_geometry.cornerX[3] = ordX.at(lastLine + jMin);  m_geometry.cornerY[3] = ordY.at(lastLine + jMin);
  return true;
}

bool SegyReader::open(const QString &path, QString *error,
                      const SegyOptions *opts)
{
  // #83：完整复位（含坏道列表、上次取消留下的 m_lastScanPartial/
  // m_scannedOffset）——同一 reader 重开时不得累加坏道、不得把成功扫描的
  // snapshot 写成 complete=false。
  resetState();
  m_indexingRules = AreaRules::active().segy;

  if (path.isEmpty())
  {
    if (error)
      *error = QStringLiteral("File path is empty");
    return false;
  }

  QFile file(path);
  if (!file.exists())
  {
    if (error)
      *error = QStringLiteral("File does not exist: %1").arg(path);
    return false;
  }

  if (!file.open(QIODevice::ReadOnly))
  {
    if (error)
      *error = QStringLiteral("Cannot open file: %1").arg(file.errorString());
    return false;
  }

  const qint64 fileSize = file.size();
  if (fileSize == 0)
  {
    if (error)
      *error = QStringLiteral("File is empty: %1").arg(path);
    return false;
  }

  if (fileSize < 3600)
  {
    if (error)
      *error = QStringLiteral("File size (%1 bytes) is smaller than required 3600-byte SEG-Y header").arg(fileSize);
    return false;
  }

  // 顺序扫描取消时 openCached() 要靠 snapshot() 落 checkpoint（D2.8），而
  // snapshot() 要求 m_path 非空——必须在扫描前记录路径（IO-02-F02）。
  m_path = path;

  // ---- 头解析：二进制头 + 扩展文本头 → 首道偏移 ----
  int binNs = 0;
  int binEnsTraces = 0;
  if (!parseSegyHeaders(file, path, fileSize, &binNs, &binEnsTraces, error))
    return false;
  const qint64 offset = m_firstTraceOffset;

  // ---- 探针：若默认 188/192 全 0 则从 3200B 文本头解析显式 INLINE/X-LINE 字节位 ----
  resolveTextHeaderLineOffsets(file, m_littleEndian, m_sampleBytes, offset, fileSize, binNs,
                               &m_indexingRules);
  // ---- 探针：道头方言 + ordinal 判定（#290 快照进 m_dialect） ----
  bool ordinalIndex = false;
  probeDialect(file, offset, fileSize, binNs, &ordinalIndex);

  // ---- 扫描：顺序逐道建索引 ----
  double delayMs = 0.0;
  qint32 firstLineWord = 0; // ordinal 模式：偏移 188 的恒定值（inline 起点兜底）
  qint32 firstFieldRec = 0; // ordinal 模式：首道 field record（偏移 8）= inline 起点
  QVector<double> ordX, ordY; // ordinal 模式的坐标序列（一致性校验 + 角点）
  if (!scanTracesSequential(file, offset, fileSize, binNs, ordinalIndex, &delayMs,
                            &firstLineWord, &firstFieldRec, &ordX, &ordY, error, opts))
    return false;

  if (ordinalIndex)
  {
    if (!finalizeOrdinalIndexing(binEnsTraces, firstLineWord, firstFieldRec, ordX, ordY, error))
      return false;
  }
  if (!ordinalIndex && !freezeCornersFromFile(file, m_dialect.cornerFromCdpXY))
  {
    if (error)
      *error = QStringLiteral("无法读取测区四角的道头");
    // 与本函数其余失败路径一致：不留半建状态（m_index 已填、几何半冻结）。
    m_index.clear();
    return false;
  }
  m_geometry.startTimeMs = delayMs;

  // 行/道索引（排序，供测线级读取）。
  rebuildLineHashes();

  return true;
}

// ===========================================================================
// wave/io-perf-cache D2：磁盘索引层（openCached/snapshot/restore）+ 并行扫描
// + 断点续扫 + 空洞统计。open() 的顺序扫描语义保持不变（上方原实现）。
// ===========================================================================
void SegyReader::resetState()
{
  m_indexingRules = AreaRules::SegyIndexing{};
  m_dialect = DialectFlags{};
  m_index.clear();
  m_byInline.clear();
  m_byXline.clear();
  m_badTraceOffsets.clear();
  m_traceNs.clear();
  m_samplesPerTrace = 0;
  m_sampleIntervalUs = 0.0f;
  m_geometry = SegyGeometry();
  m_path.clear();
  m_firstTraceOffset = 0;
  m_formatCode = 0;
  m_littleEndian = false;
  m_sampleBytes = 4;
  m_binLineNo = 0;
  m_lastScanPartial = false;
  m_scannedOffset = 0;
  m_sawVariableNs = false;
}

void SegyReader::rebuildLineHashes()
{
  m_byInline.clear();
  m_byXline.clear();
  for (int i = 0; i < m_index.size(); ++i)
    m_byInline[m_index.at(i).inlineNo].append(i);
  for (int i = 0; i < m_index.size(); ++i)
    m_byXline[m_index.at(i).xlineNo].append(i);
  const QVector<IndexEntry> &idx = m_index;
  for (auto it = m_byInline.begin(); it != m_byInline.end(); ++it)
    std::sort(it.value().begin(), it.value().end(),
              [&idx](int a, int b) { return idx.at(a).xlineNo < idx.at(b).xlineNo; });
  for (auto it = m_byXline.begin(); it != m_byXline.end(); ++it)
    std::sort(it.value().begin(), it.value().end(),
              [&idx](int a, int b) { return idx.at(a).inlineNo < idx.at(b).inlineNo; });
}

// 在最终号域内找四个极值角；道头顺序和扫描线程数不改变测区范围。
QVector<int> SegyReader::cornerTraceIndices() const
{
  QVector<int> indices(4, -1);
  const qint32 targetI[4] = {m_geometry.inlineMin, m_geometry.inlineMin,
                            m_geometry.inlineMax, m_geometry.inlineMax};
  const qint32 targetX[4] = {m_geometry.xlineMin, m_geometry.xlineMax,
                            m_geometry.xlineMax, m_geometry.xlineMin};
  for (int corner = 0; corner < 4; ++corner)
  {
    long double best = std::numeric_limits<long double>::infinity();
    for (int i = 0; i < m_index.size(); ++i)
    {
      const long double di = static_cast<long double>(m_index[i].inlineNo) - targetI[corner];
      const long double dx = static_cast<long double>(m_index[i].xlineNo) - targetX[corner];
      const long double distance = di * di + dx * dx;
      if (distance < best)
      {
        best = distance;
        indices[corner] = i;
      }
    }
  }
  return indices;
}

void SegyReader::freezeCorners(const QVector<double> &xs, const QVector<double> &ys)
{
  if (xs.size() != m_index.size() || ys.size() != m_index.size())
    return;
  const auto indices = cornerTraceIndices();
  for (int corner = 0; corner < indices.size(); ++corner)
    if (indices[corner] >= 0) {
      m_geometry.cornerX[corner] = xs[indices[corner]];
      m_geometry.cornerY[corner] = ys[indices[corner]];
    }
}

bool SegyReader::freezeCornersFromFile(QFile &file, bool fromCdpXY)
{
  // 标准顺序扫描不保留全体坐标数组，只重读四个极值道头（大体不增加线性内存）。
  const auto indices = cornerTraceIndices();
  uchar header[240];
  for (int corner = 0; corner < indices.size(); ++corner) {
    if (indices[corner] < 0 || !file.seek(m_index[indices[corner]].offset) ||
        file.read(reinterpret_cast<char *>(header), sizeof(header)) != sizeof(header))
      return false;
    const qint16 scale = rdI16(header + 70, m_littleEndian);
    const double factor = scale == 0 ? 1.0 : scale > 0 ? double(scale) : 1.0 / -double(scale);
    m_geometry.cornerX[corner] = rdI32(header + (fromCdpXY ? 180 : 72), m_littleEndian) * factor;
    m_geometry.cornerY[corner] = rdI32(header + (fromCdpXY ? 184 : 76), m_littleEndian) * factor;
  }
  return true;
}

// ---- PW-070/071/125：共用道 ns 判定 ----
SegyReader::TraceNsInfo SegyReader::classifyTraceNs(quint16 rawTraceNs, int binNs)
{
  const auto v = paleo::segycodec::classifyTraceNsValue(rawTraceNs, binNs);
  TraceNsClass cls = TraceNsClass::Normal;
  switch (v.kind)
  {
  case paleo::segycodec::TraceNsKind::UseBinary: cls = TraceNsClass::UseBinary; break;
  case paleo::segycodec::TraceNsKind::Normal: cls = TraceNsClass::Normal; break;
  case paleo::segycodec::TraceNsKind::Variable: cls = TraceNsClass::Variable; break;
  case paleo::segycodec::TraceNsKind::Corrupt: cls = TraceNsClass::Corrupt; break;
  }
  return {cls, v.ns};
}
