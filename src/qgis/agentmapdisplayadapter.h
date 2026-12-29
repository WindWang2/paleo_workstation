// 层：QGIS 封装
#pragma once
#include "domain/paleoexport.h"
#include "agentmapdisplayiface.h"
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

class QgisProjectService;
class QgisLayerService;
class QgisCanvasController;
class QgsMapLayer;

// qgis/agentmapdisplayadapter.h — I3：Agent 地图显示访问的生产适配器。
//
// Access 是宿主注入的显示访问接口（runner 编排在 workflow，组装根装
// 配）：接口面只有纯 Qt 类型，功能层 include 本头不引入 Qgs 符号
//（qgis-spread 闸）。AgentMapDisplayAdapter 解析 manifest 声明与当前
// QgsProject 实例、产出只读显示快照、执行可见性/透明度/受限样式修改并
// 回读原生状态。所有 QGIS 调用都发生在所属线程；对象指针经 QPointer
// 在每次调用时复核（工程 clear/重读、层删除、画布销毁不悬垂）。
// Access 与 kContract 已定义于 workflow/agentmapdisplay.h（PR-1.3b 解耦功能层对 GUI 库的反向依赖）。
class PALEO_DATA_GIS_GUI_EXPORT AgentMapDisplayAdapter : public QObject, public paleo::agent::mapdisplay::Access {
  Q_OBJECT
public:
  // projectSvc/layerSvc 为裸非拥有指针：组装根中三者同为 AppContext 子对
  // 象、同寿命（层服务头注释同款契约）。projectSvc 允许为空（测试裸用层
  // 服务时回落 QgsProject::instance()，与 QgisLayerService 同口径）。
  // canvasCtl 可空：无画布控制器时回执如实报 canvas_present=false，查询
  // 不触发惰性创建。
  AgentMapDisplayAdapter(QgisProjectService *projectSvc, QgisLayerService *layerSvc,
                         QgisCanvasController *canvasCtl, QObject *parent = nullptr);

  QString unavailabilityReason() const override;
  QJsonObject list(const QJsonObject &request) override;
  QJsonObject get(const QString &layerId) override;
  QJsonObject setVisibility(const QString &layerId, bool visible,
                            const QString &stateToken) override;
  QJsonObject setOpacity(const QString &layerId, double opacity,
                         const QString &stateToken) override;
  QJsonObject applyStyle(const QString &layerId, const QString &namedPreset,
                         const QString &semanticFamily, const QString &semanticId,
                         const QString &stateToken) override;

private:
  // 目标解析：声明存在 + 已实例化 + 实例归属自证（paleoLayerId 一致）。
  // 失败时 result 已填好诚实终态，返回空指针。
  QgsMapLayer *resolveManagedLayer(const QString &layerId, QJsonObject *result) const;
  // 全部受管层的显示状态摘要（实例化状态 + 每层 token 材料）：任何显示
  // 事实变化都会得到不同值。list 的游标与修改回执共用本口径。
  QString displayRevision() const;

  QPointer<QgisProjectService> m_projectSvc;
  QPointer<QgisLayerService> m_layerSvc;
  QPointer<QgisCanvasController> m_canvasCtl;
};
