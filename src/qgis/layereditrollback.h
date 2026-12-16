// 层：QGIS 封装
#pragma once

// 图层编辑回滚窄接口（模块化 P7）：供 qgislayerservice 调用，
// 不拉齐 QgisEditingService 实现，避免 paleo_qgis_map ⇄ paleo_qgis_edit 环。

class QgsVectorLayer;

class LayerEditRollback
{
  public:
    virtual ~LayerEditRollback() = default;
    virtual bool rollbackEdit(QgsVectorLayer *layer) = 0;
};
