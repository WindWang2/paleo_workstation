// 层：数据
// io 角色：解析
#include "welllayerintervals.h"

#include "boundedread.h"
#include "welltableconvert.h"

namespace paleo::io {
WellLayerIntervalsReadResult readWellLayerIntervalsFile(const QString &path)
{
  WellLayerIntervalsReadResult out;
  QByteArray bytes;
  if (!readBoundedFile(path, 64ll * 1024 * 1024, &bytes, &out.error)) return out;
  out.bases = parseWellLayerIntervalsText(bytes);
  out.ok = true;
  return out;
}
}
