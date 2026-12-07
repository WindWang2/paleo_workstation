// 层：数据
#pragma once

#include <QString>

namespace paleo::metadata
{

// 局部测网 CRS（§3 / PROJECT_AREA_PLAN autoplan-eng）：工作坐标=局部直角米。
// WKT2 ENGCRS：EDATUM 是工程基准，不带大地基准——因此 authid 为空、
// isGeographic 为假、mapUnits 为米，且不存在到 EPSG:4326 的
// QgsCoordinateTransform（PROJ 对无基准 CRS 造不出坐标操作，transform
// isValid()==false）。禁用任何 +proj=eqc：eqc 必须带椭球，椭球意味着
// 大地基准，会把局部米反投成经纬度。4326 只留在源标签上。
inline QString localGridCrsWkt()
{
  return QStringLiteral(
      "ENGCRS[\"Paleo local engineering grid\","
      "EDATUM[\"Local engineering datum\"],"
      "CS[Cartesian,2],"
      "AXIS[\"easting\",east,ORDER[1],LENGTHUNIT[\"metre\",1,ID[\"EPSG\",9001]]],"
      "AXIS[\"northing\",north,ORDER[2],LENGTHUNIT[\"metre\",1,ID[\"EPSG\",9001]]]]");
}

} // namespace paleo::metadata
