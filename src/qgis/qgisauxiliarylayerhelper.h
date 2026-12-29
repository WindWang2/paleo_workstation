// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"
#include "domain/result.h"

#include <QString>
#include <QStringList>
#include <QVector>

class DataCatalog;
class QMimeData;
class QgisCanvasController;
class QgisLayerService;
class QgisProjectService;
class QgsMapCanvas;
class QgsProject;

// 图层树控制栏与统一辅助/参考图层引入封装（无 qgs*.h 头文件泄露）。
// 视图层可同时通过 QgsProject*/QgsMapCanvas*（LayerTreePanel / 单测）或
// QgisProjectService*/QgisCanvasController*（对话框 / 主窗，保持零 Qgs* 符号）调用。
class PALEO_DATA_GIS_GUI_EXPORT QgisAuxiliaryLayerHelper
{
  public:
    struct LayerControlState
    {
      bool valid = false;
      bool isVector = false;
      int opacityPercent = 100;
      int blendMode = 0; // QPainter::CompositionMode 整数值
      bool locked = false;
      bool snapEnabled = true;
      bool isCompanion = false;
      bool isAuxiliary = false;
      QString layerName;
    };

    struct AuxiliaryCandidate
    {
      QString id;            // 声明 layerId 或 catalog assetId
      QString title;
      QString category;      // source_sink / paleomap / factor / contour / seismic / vector / raster
      QString groupLabel;    // 界面中文分类标签
      QString horizonOrUnit; // 层位或地层格架单元显示名
      QString sourcePath;
      QString kind;          // "declared" | "asset" | "sourcesink"
      bool alreadyLoaded = false;
      bool recommended = false;
    };

    struct XyzOverlayRequest
    {
      QString title;
      QString urlTemplate;
      int maxZoom = 18;
    };

    struct DropPayload
    {
      QStringList assetIds;
      QStringList declaredLayerIds;
      QStringList localFiles;
      bool isEmpty() const
      {
        return assetIds.isEmpty() && declaredLayerIds.isEmpty() && localFiles.isEmpty();
      }
    };

    // 2D 地图拖放辅助参考解析与执行（兼容资产列表 MIME、工作区 DataItem MIME、本地文件 URL）。
    static bool canAcceptOverlayDrop(const QMimeData *mime);
    static DropPayload parseOverlayDrop(const QMimeData *mime);
    static int applyOverlayDrop(QgisProjectService *projectSvc,
                                QgisCanvasController *canvasCtl,
                                QgisLayerService *layerSvc,
                                DataCatalog *catalog,
                                const QString &projectDir,
                                const QStringList &assetIds,
                                const QStringList &declaredLayerIds,
                                const QStringList &localFiles,
                                bool markLocked = true,
                                QStringList *errorsOut = nullptr);

    // 单层属性状态读取与原地修改（不重建图层）。
    static LayerControlState inspectLayer(QgsProject *project, const QString &layerKey);
    static bool setLayerOpacity(QgsProject *project, QgsMapCanvas *canvas,
                                const QString &layerKey, int percent);
    static bool setLayerBlendMode(QgsProject *project, QgsMapCanvas *canvas,
                                  const QString &layerKey, int compositionModeInt);
    static paleo::VoidResult setLayerLocked(QgsProject *project, const QString &layerKey,
                                            bool locked);
    static bool setLayerSnapParticipation(QgsProject *project, QgsMapCanvas *canvas,
                                          const QString &layerKey, bool enabled);

    // 辅助 / 参考图层叠加（原生 QgsProject / QgsMapCanvas 面）。
    static paleo::VoidResult addDeclaredLayerAsOverlay(QgsProject *project, QgsMapCanvas *canvas,
                                                       QgisLayerService *layerSvc,
                                                       const QString &layerId, bool markLocked);
    static paleo::VoidResult addExternalFileAsOverlay(QgsProject *project, QgsMapCanvas *canvas,
                                                      QgisLayerService *layerSvc,
                                                      const QString &filePath,
                                                      const QString &displayTitle,
                                                      bool markLocked);
    static paleo::VoidResult addXyzBasemapAsOverlay(QgsProject *project, QgsMapCanvas *canvas,
                                                    const QString &title,
                                                    const QString &urlTemplate, int maxZoom);
    static paleo::VoidResult addCatalogAssetAsOverlay(QgsProject *project, QgsMapCanvas *canvas,
                                                      QgisLayerService *layerSvc,
                                                      DataCatalog *catalog,
                                                      const QString &projectDir,
                                                      const QString &assetId, bool markLocked);
    // 将古地理图/相多边形资产以可编辑矢量层方式加载或解锁定位到主画布，返回图层 id。
    static paleo::Result<QString> ensureCatalogAssetEditableOnMap(
        QgisProjectService *projectSvc,
        QgisCanvasController *canvasCtl,
        QgisLayerService *layerSvc,
        DataCatalog *catalog,
        const QString &projectDir,
        const QString &assetId);
    // 按优先级解析当前可编辑古地理图矢量层（当前层 → 匹配层位/层段 → 其他已加载 → 目录资产）。
    // 若工程与目录中均无古地理图矢量资产，返回空字符串 ok("") 由宿主引导新建。
    static paleo::Result<QString> resolveEditablePaleomapLayer(
        QgisProjectService *projectSvc,
        QgisCanvasController *canvasCtl,
        QgisLayerService *layerSvc,
        DataCatalog *catalog,
        const QString &projectDir,
        const QString &activeHorizon,
        const QString &activeUnitId);

    // 候选列表收集（含推荐标记与已加载状态）。
    static QVector<AuxiliaryCandidate> collectCandidates(QgsProject *project,
                                                         QgisLayerService *layerSvc,
                                                         DataCatalog *catalog,
                                                         const QString &activeHorizon,
                                                         const QString &activeUnitId);

    // 供视图层零 Qgs* 符号调用的服务包装重载。
    static QVector<AuxiliaryCandidate> collectCandidates(QgisProjectService *projectSvc,
                                                         QgisLayerService *layerSvc,
                                                         DataCatalog *catalog,
                                                         const QString &activeHorizon,
                                                         const QString &activeUnitId);
    static paleo::VoidResult addCandidateAsOverlay(QgisProjectService *projectSvc,
                                                   QgisCanvasController *canvasCtl,
                                                   QgisLayerService *layerSvc,
                                                   DataCatalog *catalog,
                                                   const QString &projectDir,
                                                   const AuxiliaryCandidate &candidate,
                                                   bool markLocked);
    static paleo::VoidResult addExternalFileAsOverlay(QgisProjectService *projectSvc,
                                                      QgisCanvasController *canvasCtl,
                                                      QgisLayerService *layerSvc,
                                                      const QString &filePath,
                                                      const QString &displayTitle,
                                                      bool markLocked);
    static paleo::VoidResult addXyzBasemapAsOverlay(QgisProjectService *projectSvc,
                                                    QgisCanvasController *canvasCtl,
                                                    const XyzOverlayRequest &request);
    static paleo::VoidResult addCatalogAssetAsOverlay(QgisProjectService *projectSvc,
                                                      QgisCanvasController *canvasCtl,
                                                      QgisLayerService *layerSvc,
                                                      DataCatalog *catalog,
                                                      const QString &projectDir,
                                                      const QString &assetId, bool markLocked);
};
