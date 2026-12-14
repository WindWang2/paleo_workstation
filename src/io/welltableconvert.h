// 层：数据
// io 角色：解析
#pragma once

#include "../domain/wellrecords.h"

#include <QByteArray>
#include <QString>
#include <QVariantMap>
#include <QVector>

namespace paleo::io {
// 井表记录转换核：WorkbookSheet/规范化文本字节 ↔ WellTable/WellTopRecord。
// 本头不读文件、不分派容器、不做 GDAL/OGR 坐标投影；路径/扩展名分派、
// 预算/取消与投影编排仍在 welltable.h 的 paleo_io 门面侧。
// WellTable/WorkbookSheet 只前置声明（引用参数足够）：实现侧与调用
// parseWellTableSheet 的 TU 按 include-what-you-use 直包 welltabletypes.h /
// outsourceworkbook.h，避免纯记录/工作簿头经本转换核传递扇出到
// services/workflow（--transitive 重头出闸口径，与 welltable.h 同一手法）。
struct WellTable;
struct WorkbookSheet;

// 单页井表记录转换。可按工作簿页序重复调用聚合到同一 out；out.type 的
// 井口/分层定型、映射登记、歧义列拒绝与行级接收/拒绝计数语义保持
// welltable.cpp 原 parseSheet 口径。basesOut 非空时同趟产出显式底界。
void parseWellTableSheet(WellTable &out, const WorkbookSheet &sheet, const QVariantMap &mapping,
                         QVector<WellTopRecord> *basesOut = nullptr);

// 规范化 .dat 字节里的显式层底界：顶界仍由井分层文本解析，底界只接受
// `# PaleoLayerInterval:` JSON 注释且井名+层名+顶界深度与已收顶界匹配。
// 纯 bytes→records 转换；文件有界读取与错误报告由调用方负责。
QVector<WellTopRecord> parseWellLayerIntervalsText(const QByteArray &bytes);

// 井口记录规范化文本写出：井名/X/Y/KB/TD，缺失 KB/TD 写 -99999。
QByteArray writeWellHeadTable(const QVector<WellHeadRecord> &heads);

// 分层记录规范化 .dat 写出：顶界走井分层文本格式，显式底界以
// `# PaleoLayerInterval:` JSON 注释追加。#1027 批7 起本头是唯一声明处，
// welltable.h 的兼容门面声明已随消费方迁移完整移除。
QByteArray writeWellLayerTable(const QVector<WellTopRecord> &tops, const QVector<WellTopRecord> &bases);

// 井表文本/表头里的 CRS 提示（EPSG/UTM）；无坐标转换副作用。
QString wellSourceCrsHint(const QString &text);
}
