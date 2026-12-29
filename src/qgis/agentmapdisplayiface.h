// 层：QGIS 封装
#pragma once

#include <QJsonObject>
#include <QString>

namespace paleo::agent::mapdisplay {

// 结果契约版本（回执的 contract 字段；语义变更时新增版本）。单一权威在本头。
inline constexpr auto kContract = "paleo.map-display.v1";

// 宿主注入的地图显示访问接口（生产实现在 qgis/agentmapdisplayadapter.h，
// 本头归无头 paleo_data_gis，零 Qgs* 头与 GUI 依赖）。
class Access {
public:
  virtual ~Access() = default;
  virtual QString unavailabilityReason() const = 0;
  virtual QJsonObject list(const QJsonObject &request) = 0;
  virtual QJsonObject get(const QString &layerId) = 0;
  virtual QJsonObject setVisibility(const QString &layerId, bool visible,
                                    const QString &stateToken) = 0;
  virtual QJsonObject setOpacity(const QString &layerId, double opacity,
                                 const QString &stateToken) = 0;
  virtual QJsonObject applyStyle(const QString &layerId, const QString &namedPreset,
                                 const QString &semanticFamily, const QString &semanticId,
                                 const QString &stateToken) = 0;
};

} // namespace paleo::agent::mapdisplay
