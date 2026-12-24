// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"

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
class PALEO_DATA_GIS_EXPORT QgisAuxiliaryLayerHelper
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
    static bool setLayerLocked(QgsProject *project, const QString &layerKey,
                               bool locked, QString *error = nullptr);
    static bool setLayerSnapParticipation(QgsProject *project, QgsMapCanvas *canvas,
                                          const QString &layerKey, bool enabled);

    // 辅助 / 参考图层叠加（原生 QgsProject / QgsMapCanvas 面）。
    static bool addDeclaredLayerAsOverlay(QgsProject *project, QgsMapCanvas *canvas,
                                          QgisLayerService *layerSvc,
                                          const QString &layerId, bool markLocked,
                                          QString *error = nullptr);
    static bool addExternalFileAsOverlay(QgsProject *project, QgsMapCanvas *canvas,
                                         QgisLayerService *layerSvc,
                                         const QString &filePath,
                                         const QString &displayTitle,
                                         bool markLocked,
                                         QString *error = nullptr);
    static bool addXyzBasemapAsOverlay(QgsProject *project, QgsMapCanvas *canvas,
                                       const QString &title,
                                       const QString &urlTemplate, int maxZoom,
                                       QString *error = nullptr);
    static bool addCatalogAssetAsOverlay(QgsProject *project, QgsMapCanvas *canvas,
                                         QgisLayerService *layerSvc,
                                         DataCatalog *catalog,
                                         const QString &projectDir,
                                         const QString &assetId, bool markLocked,
                                         QString *error = nullptr);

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
    static bool addCandidateAsOverlay(QgisProjectService *projectSvc,
                                      QgisCanvasController *canvasCtl,
                                      QgisLayerService *layerSvc,
                                      DataCatalog *catalog,
                                      const QString &projectDir,
                                      const AuxiliaryCandidate &candidate,
                                      bool markLocked,
                                      QString *error = nullptr);
    static bool addExternalFileAsOverlay(QgisProjectService *projectSvc,
                                         QgisCanvasController *canvasCtl,
                                         QgisLayerService *layerSvc,
                                         const QString &filePath,
                                         const QString &displayTitle,
                                         bool markLocked,
                                         QString *error = nullptr);
    static bool addXyzBasemapAsOverlay(QgisProjectService *projectSvc,
                                       QgisCanvasController *canvasCtl,
                                       const XyzOverlayRequest &request,
                                       QString *error = nullptr);
    static bool addCatalogAssetAsOverlay(QgisProjectService *projectSvc,
                                         QgisCanvasController *canvasCtl,
                                         QgisLayerService *layerSvc,
                                         DataCatalog *catalog,
                                         const QString &projectDir,
                                         const QString &assetId, bool markLocked,
                                         QString *error = nullptr);
};
