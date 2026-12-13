// 层：数据
// io 角色：解析
#pragma once

#include <QByteArray>
#include <QString>

namespace paleo::io {
// SEG-Y 3200 字节文本头 codec：ASCII/Latin-1 与 EBCDIC cp037 的
// bytes↔text 纯转换。本头不读文件、不知 GDAL/OGR 坐标投影，也不知
// catalog/metadata/导入编排；投影编排仍在 projectcoordinates.cpp。

// 自动识别文本头编码并解码为 Latin-1 可表示文本。
QString segyTextHeaderToString(const QByteArray &text);

// 与 segyTextHeaderToString 同一启发式：样本里 EBCDIC 空格/字母/数字
// 多于 ASCII 空格/数字时按 EBCDIC 处理。
bool segyTextHeaderIsEbcdic(const QByteArray &text);

// Latin-1 文本写回 EBCDIC cp037；输入截断/填充生命周期由调用方负责。
QByteArray segyTextHeaderEncodeEbcdic(const QByteArray &latin1);
}
