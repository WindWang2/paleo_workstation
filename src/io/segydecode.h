// 层：数据
// io 角色：解析
#pragma once

#include <QByteArray>
#include <QVector>
#include <QtGlobal>

#include "../domain/result.h"

namespace paleo::segycodec {

// 道 ns 判定类别（与 SegyReader::TraceNsClass 一一对应；segyreader.h 公共枚举保持不变）。
enum class TraceNsKind
{
  UseBinary,
  Normal,
  Variable,
  Corrupt,
};

struct TraceNsValue
{
  TraceNsKind kind = TraceNsKind::Normal;
  int ns = 0;
};

// 纯样点解码块：非有限样点已替换为 quiet_NaN 并计数；下标只保留前 32 个。
struct DecodedSampleBlock
{
  QVector<float> samples;
  qint64 nonFiniteCount = 0;
  QVector<int> nonFiniteIndices;
};

float ibmToIeeeFloat(quint32 ibm);
QByteArray decodeTextHeaderToAscii(const QByteArray &record);
bool isEndTextHeaderRecord(const QByteArray &record);
TraceNsValue classifyTraceNsValue(quint16 rawTraceNs, int binNs);
paleo::Result<DecodedSampleBlock> decodeSampleBytes(const QByteArray &raw, int ns,
                                                   int formatCode, bool littleEndian);
int cornerSlotIndex(qint32 inlineNo, qint32 xlineNo,
                    qint32 inlineMin, qint32 inlineMax,
                    qint32 xlineMin, qint32 xlineMax);

} // namespace paleo::segycodec
