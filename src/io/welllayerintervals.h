// 层：数据
// io 角色：解析
#pragma once

#include "../domain/wellrecords.h"

#include <QString>
#include <QVector>

namespace paleo::io {
// 规范化 .dat 层底界的文件级读取：io 自写格式（writeWellLayerTable 写出，
// storeNormalizedWellTable 落位 well_data.dat）的逆操作。bytes↔records 转换
// 在 welltableconvert.h（parseWellLayerIntervalsText）；本头只做有界整读 +
// 转换的组合，不分派容器、不知 catalog/导入编排——容器分派与任意格式底界
// 提取仍在 welltable.h 的 paleo_io 门面侧。
// 错误承载与 WorkbookReadResult 同族（值返回 struct，无 QString* 出参）：
// ok=false 时 error 为原因（打不开/超预算/读短）；ok=true 且 bases 为空
// 表示读成功但文件确无底界行，二者语义区分不倒错。
struct WellLayerIntervalsReadResult
{
  bool ok = false;
  QString error;
  QVector<WellTopRecord> bases;
};

// 64 MB 有界读预算与 readWellTableBases 的 .dat 分支同口径（finding-61/
// A-02），作为规范化格式的正典预算内嵌——门面从未变过该口径。
WellLayerIntervalsReadResult readWellLayerIntervalsFile(const QString &path);
}
