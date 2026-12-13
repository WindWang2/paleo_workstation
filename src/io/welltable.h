// 层：数据
#pragma once
#include "../domain/wellrecords.h"
#include <QVariantMap>
#include <functional>

namespace paleo::io {
// WellTable 完整定义在 welltabletypes.h（paleo_io_parse 纯记录头）。本门面只
// 前置声明返回类型，避免纯记录头经容器读取门面传递扇出到 services/workflow。
struct WellTable;
// P1-W5：可选协作取消谓词（返回 true = 停止读取）。缺省空 = 旧行为不变
//（兼容补充）。读取被取消时 WellTable::cancelled 置位、error 以「已取消」
// 开头——取消与格式/内容错误区分，不互相伪装。
using WellTableCancelCheck = std::function<bool()>;
bool isWellTableContainer(const QString &path);
QString wellSourceCrsHint(const QString &text);
bool projectWellCoordinates(QVector<WellHeadRecord> *heads, const QString &source, const QString &destination, QString *error);
WellTable readWellTable(const QString &path, const QVariantMap &mapping = {},
                        const WellTableCancelCheck &cancel = {});
// 同一次读表同时返回显式底界；不追加调用方传入的旧记录。
WellTable readWellTable(const QString &path, const QVariantMap &mapping, QVector<WellTopRecord> *bases,
                        const WellTableCancelCheck &cancel = {});
WellTable previewWellTable(const QString &path, const QVariantMap &mapping = {});
// 同一表的显式层底界；使用独立边界记录，MD/TVD 缺失标记保持一致。
// error 非空且读失败（打不开 / 超底界读取限额）时写入原因并返回空。
// 读成功但确实没有底界行：error 清空，返回空，调用方仍可写顶界。
// bytes↔records 转换核由 paleo_io_parse 的 welltableconvert 实现；本头保留
// 兼容门面声明，容器读取/坐标投影编排仍归 paleo_io。
QVector<WellTopRecord> readWellTableBases(const QString &path, QString *error = nullptr);
QByteArray writeWellLayerTable(const QVector<WellTopRecord> &tops, const QVector<WellTopRecord> &bases);
}
