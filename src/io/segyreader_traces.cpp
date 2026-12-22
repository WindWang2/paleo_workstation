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

// ---- #1027 批12：纯道/线读取与样点解码委托（入 paleo_io_parse） ----

bool SegyReader::readInlineCoordinates(qint32 inlineNo, QHash<qint32, TraceCoordinate> *out,
                                        QString *error, const SegyOptions *opts) const
{
  out->clear();
  QFile file(m_path);
  if (!file.open(QIODevice::ReadOnly)) {
    if (error) *error = file.errorString();
    return false;
  }
  const int xOffset = m_dialect.cornerFromCdpXY ? 180 : 72;
  const int yOffset = m_dialect.cornerFromCdpXY ? 184 : 76;
  uchar header[240];
  for (const int index : m_byInline.value(inlineNo)) {
    if (opts && opts->cancel && opts->cancel()) {
      if (error) *error = QStringLiteral("已取消");
      out->clear(); return false;
    }
    const auto &entry = m_index[index];
    if (!file.seek(entry.offset) || file.read(reinterpret_cast<char *>(header), 240) != 240) {
      if (error) *error = QStringLiteral("无法读取地震道坐标（inline %1，crossline %2）")
          .arg(inlineNo).arg(entry.xlineNo);
      out->clear(); return false;
    }
    const qint16 scalar = rdI16(header + 70, m_littleEndian);
    const double resolution = scalar == 0 ? 1.0 : scalar > 0 ? double(scalar) : 1.0 / -double(scalar);
    out->insert(entry.xlineNo, {rdI32(header + xOffset, m_littleEndian) * resolution,
                               rdI32(header + yOffset, m_littleEndian) * resolution, resolution});
  }
  return true;
}

bool SegyReader::decodeTrace(QFile &file, const IndexEntry &e, SegyTrace *out,
                              SegySampleIssue *issue) const
{
  uchar trHdr[240];
  if (!file.seek(e.offset) || file.read(reinterpret_cast<char *>(trHdr), 240) != 240)
    return false;

  const bool le = m_littleEndian;
  const TraceNsInfo nsInfo = traceNsOf(trHdr, le, m_samplesPerTrace);
  // 打开后损坏的道头不得伪装成正常 fallback（PW-071：与扫描同一判据）。
  if (nsInfo.cls == TraceNsClass::Corrupt) return false;
  const int ns = nsInfo.ns;
  const int sb = m_sampleBytes > 0 ? m_sampleBytes : 4;

  QByteArray raw(static_cast<int>(ns) * sb, Qt::Uninitialized);
  if (file.read(raw.data(), raw.size()) != raw.size())
    return false;

  SegyTrace t;
  t.tracl = rdI32(trHdr + 0, m_littleEndian);
  t.cdp = rdI32(trHdr + 20, m_littleEndian);
  t.lineNo = e.inlineNo; // #233：索引建立后 inlineNo 即真值（ordinal 占位只在
  t.xlineNo = e.xlineNo;
  const quint16 traceDt = rdU16(trHdr + 116, le);
  t.sampleIntervalUs = traceDt > 0 ? traceDt : m_sampleIntervalUs;
  t.startTimeMs = rdI16(trHdr + 108, m_littleEndian);
  const auto decoded = paleo::segycodec::decodeSampleBytes(raw, ns, m_formatCode, le);
  if (!decoded.hasValue())
    return false;
  t.samples = decoded.value().samples;
  *issue = SegySampleIssue{};
  issue->traceOffset = e.offset;
  issue->sampleCount = decoded.value().nonFiniteCount;
  issue->sampleIndices = decoded.value().nonFiniteIndices;
  *out = t;
  return true;
}

QVector<SegyTrace> SegyReader::readByIndexList(const QVector<int> &idxs,
                                             const SegyOptions *opts,
                                             SegyReadReport *report) const
{
  QVector<SegyTrace> out;
  SegyReadReport quality;
  quality.requestedTraceCount = idxs.size();
  QFile file(m_path);
  if (!idxs.isEmpty() && !file.open(QIODevice::ReadOnly))
  {
    for (int i : idxs) quality.failedTraceOffsets.append(m_index.at(i).offset);
    quality.message = QCoreApplication::translate("SegyReader", "无法读取 SEG-Y %1：%2")
                          .arg(m_path, file.errorString());
  }
  else
  {
    out.reserve(idxs.size());
    int n = 0;
    for (int i : idxs)
    {
      if (opts && (n % 64) == 0)
      {
        if (opts->cancel && opts->cancel())
        {
          quality.cancelled = true;
          break;
        }
        if (opts->progress) opts->progress(n, idxs.size());
      }
      SegyTrace trace;
      SegySampleIssue issue;
      if (decodeTrace(file, m_index.at(i), &trace, &issue))
      {
        out.append(trace);
        if (issue.sampleCount > 0)
        {
          quality.sanitizedSampleCount += issue.sampleCount;
          quality.sanitizedTraces.append(issue);
        }
      }
      else quality.failedTraceOffsets.append(m_index.at(i).offset);
      ++n;
    }
  }
  quality.decodedTraceCount = out.size();
  QStringList messages;
  if (!quality.message.isEmpty()) messages.append(quality.message);
  if (quality.cancelled)
    messages.append(QCoreApplication::translate("SegyReader", "读取已取消（已解码 %1/%2 道）")
                        .arg(quality.decodedTraceCount).arg(quality.requestedTraceCount));
  if (quality.sanitizedSampleCount > 0)
    messages.append(QCoreApplication::translate("SegyReader",
        "已清洗 %1 个非有限样点为缺失值（%2 道；首道偏移 %3）")
        .arg(quality.sanitizedSampleCount).arg(quality.sanitizedTraces.size())
        .arg(quality.sanitizedTraces.first().traceOffset));
  if (!quality.failedTraceOffsets.isEmpty())
    messages.append(QCoreApplication::translate("SegyReader",
        "解码失败 %1/%2 道（首道偏移 %3），返回部分结果")
        .arg(quality.failedTraceOffsets.size()).arg(idxs.size())
        .arg(quality.failedTraceOffsets.first()));
  quality.message = messages.join(QStringLiteral("；"));
  if (report) *report = quality;
  // 保留既有解码丢道日志契约；新增 DTO 提供偏移与本地化详情。
  if (!quality.failedTraceOffsets.isEmpty())
    qWarning("SegyReader::readByIndexList(%s): dropped %d of %d traces (decode/read failure)",
             qPrintable(m_path), int(quality.failedTraceOffsets.size()), int(idxs.size()));
  if (quality.sanitizedSampleCount > 0 || quality.cancelled || !file.isOpen())
    if (!quality.message.isEmpty()) qWarning().noquote() << quality.message;
  return out;
}

QVector<SegyTrace> SegyReader::traces(const SegyOptions *opts, SegyReadReport *report) const
{
  QVector<int> all;
  all.reserve(m_index.size());
  for (int i = 0; i < m_index.size(); ++i) all.append(i);
  return readByIndexList(all, opts, report);
}

QVector<qint32> SegyReader::inlineNumbers() const
{
  QVector<qint32> out = m_byInline.keys();
  std::sort(out.begin(), out.end());
  return out;
}

QVector<qint32> SegyReader::crosslineNumbers() const
{
  QVector<qint32> out = m_byXline.keys();
  std::sort(out.begin(), out.end());
  return out;
}

bool SegyReader::readInline(qint32 inlineNo, QVector<SegyTrace> *out,
                            QString *error, const SegyOptions *opts, SegyReadReport *report) const
{
  if (report) *report = SegyReadReport{};
  if (error) error->clear();
  if (!out)
  {
    if (error) *error = QCoreApplication::translate("SegyReader", "解码输出缓冲为空");
    return false;
  }
  out->clear();
  if (!m_byInline.contains(inlineNo))
  {
    if (error)
      *error = QStringLiteral("inline %1 not present in %2").arg(inlineNo).arg(m_path);
    return false;
  }
  const QVector<int> &idxs = m_byInline.value(inlineNo);
  SegyReadReport quality;
  *out = readByIndexList(idxs, opts, &quality);
  if (report) *report = quality;
  if (quality.cancelled)
  {
    if (error) *error = QCoreApplication::translate("SegyReader", "读取已取消");
    return false;
  }
  if (out->size() != idxs.size())
  {
    if (error)
      *error = QStringLiteral("failed to decode %1 of %2 traces for inline %3 in %4")
                   .arg(idxs.size() - out->size())
                   .arg(idxs.size())
                   .arg(inlineNo)
                   .arg(m_path);
    return false;
  }
  return true;
}

bool SegyReader::readCrossline(qint32 xlineNo, QVector<SegyTrace> *out,
                               QString *error, const SegyOptions *opts, SegyReadReport *report) const
{
  if (report) *report = SegyReadReport{};
  if (error) error->clear();
  if (!out)
  {
    if (error) *error = QCoreApplication::translate("SegyReader", "解码输出缓冲为空");
    return false;
  }
  out->clear();
  if (!m_byXline.contains(xlineNo))
  {
    if (error)
      *error = QStringLiteral("crossline %1 not present in %2").arg(xlineNo).arg(m_path);
    return false;
  }
  const QVector<int> &idxs = m_byXline.value(xlineNo);
  SegyReadReport quality;
  *out = readByIndexList(idxs, opts, &quality);
  if (report) *report = quality;
  if (quality.cancelled)
  {
    if (error) *error = QCoreApplication::translate("SegyReader", "读取已取消");
    return false;
  }
  if (out->size() != idxs.size())
  {
    if (error)
      *error = QStringLiteral("failed to decode %1 of %2 traces for crossline %3 in %4")
                   .arg(idxs.size() - out->size())
                   .arg(idxs.size())
                   .arg(xlineNo)
                   .arg(m_path);
    return false;
  }
  return true;
}
