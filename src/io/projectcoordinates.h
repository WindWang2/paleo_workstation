// 层：数据
#pragma once
#include <QString>
namespace paleo::io {
// SEG-Y 文本头 bytes↔text codec 在 paleo_io_parse 的 segytextheader.h；
// 本门面只保留 GDAL/OGR 坐标投影与 CRS 编排接口。
bool isMetricProjectCrs(const QString &crs);
QString coordinateWkt(const QString &crs);
bool projectRasterFile(const QString &path, const QString &target, QString *error, const QString &source = {});
bool projectSegyFile(const QString &source, const QString &output, const QString &from,
                     const QString &target, QString *error);
}
