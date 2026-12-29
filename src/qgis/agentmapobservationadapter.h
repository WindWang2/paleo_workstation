// 层：QGIS 封装
#pragma once
#include "domain/paleoexport.h"
#include <QObject>
#include <memory>
#include "../domain/mapobservationcontract.h"

class QgisProjectService;
class QgisLayerService;
class QgisCanvasController;
class PaleoTaskService;

// qgis/agentmapobservationadapter.h — J2：受管地图只读观测与空间证据适配器。
//
// 本头保持纯 Qt + domain/mapobservationcontract.h 公共接口（无 qgs*.h、无 Qgs*
// 符号，隔离 qgis_spread/layering 传递污染）；具体 QGIS/OGR/GDAL 实现通过
// PIMPL 收口在 agentmapobservationadapter.cpp / _vector.cpp / _raster.cpp：
//   · 仅观测 LayerManifest 声明且已在宿主物化、非编辑/无未保存修改的本地矢量/栅格；
//   · 严格显式 CRS（拒绝无效 CRS / 变换失败 / 旋转或无仿射变换栅格）；
//   · 矢量冷查询直接走独立只读 OGR 句柄，绝不调用 PreviewIdentifyCore::ensureIndex、
//     EvidenceMapAdapter::rebuildIndex 或 MappingFeatureIdentity::ensure；
//   · 栅格显式波段采用 GDAL 1×1 nearest 读取，保留有效 0 值、区分 scale/offset/NoData；
//   · 异步有界 worker 经 PaleoTaskService 执行，完成后在 owner 线程复核快照新鲜度。

class PALEO_DATA_GIS_GUI_EXPORT AgentMapObservationAdapter : public QObject, public paleo::agent::mapobs::Access {
  Q_OBJECT
public:
  AgentMapObservationAdapter(QgisProjectService *projectSvc,
                             QgisLayerService *layerSvc,
                             QgisCanvasController *canvasCtl,
                             PaleoTaskService *tasks,
                             QObject *parent = nullptr);
  ~AgentMapObservationAdapter() override;

  QString unavailabilityReason(const QString &toolName) const override;
  void execute(const QString &toolName,
               const QJsonObject &arguments,
               const paleo::agent::mapobs::ObservationHostEnv &env,
               Completion done) override;
  void cancelActive() override;
  void clearCache();

private:
  struct Impl;
  std::unique_ptr<Impl> d;
};
