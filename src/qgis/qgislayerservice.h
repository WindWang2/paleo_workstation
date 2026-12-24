// 层：QGIS 封装
#pragma once
#include "domain/paleoexport.h"
#include <QObject>
#include <QString>
#include <QHash>
#include <QPointer>
#include "../metadata/layermanifest.h"

class QgsMapLayer;
class QgsVectorLayer;
class QgisProjectService;
class LayerEditRollback;

// P0 spine service — instantiates QgsMapLayer objects on demand per horizon (§37).
// Manifest declares the full set; only the ACTIVE horizon's layers are materialized.
// Cross-horizon consumers (validation) call instantiate(horizon)/release(horizon)
// explicitly; layers instantiated on demand are released after use.
class PALEO_DATA_GIS_EXPORT QgisLayerService : public QObject
{
    Q_OBJECT
  public:
    QgisLayerService(QgisProjectService *projectSvc, LayerManifest *manifest, QObject *parent = nullptr);
    QgisProjectService *projectService() const { return m_projectSvc; }

    // releaseHorizon 遇到仍在编辑的图层时，经编辑服务回滚（busy 标记随会话
    // 释放）。未注入时维持旧行为（直接 rollBack，无 busy 释放）——测试裸用
    // 层服务的路径不受影响。
    // 裸指针非拥有：调用方须保证编辑服务活得比本服务久（组装根中两者同为
    // AppContext 子对象，构造序先 layer 后 edit，析构反序，成立）。
    void setEditingService(LayerEditRollback *editSvc) { m_editRollback = editSvc; }

    bool declare(const LayerDeclaration &decl, QString *error = nullptr);
    bool declareForPresentation(const LayerDeclaration &decl, QString *error = nullptr);
    QString nativePresentationToken(const QString &layerId) const;
    bool nativePresentationMatches(const QString &layerId,const QString &expectedToken,const QString &ownSource) const;
    bool nativePresentationSourceMatches(const QString &layerId,const QString &source) const;
    bool removeDeclaration(const QString &layerId, QString *error = nullptr);
    bool removeDeclarations(const QStringList &layerIds, QString *error = nullptr);
    LayerDeclaration declaration(const QString &layerId) const;
    void refreshBasemaps();
    QVector<LayerDeclaration> declared() const { return m_manifest->all(); }
    // False when the manifest cannot be read. Callers must not treat that as
    // an empty declaration set.
    bool tryDeclared(QVector<LayerDeclaration> *out, QString *error = nullptr) const;

    // Returns instantiated layer, creating it from its declaration if needed. nullptr + error on failure.
    QgsMapLayer *instantiate(const QString &layerId, QString *error = nullptr);
    // Type-erased runtime metadata for workflow orchestration boundaries:
    // instantiates exactly like instantiate(), but answers provider/source/CRS
    // as strings so callers do not need to name QgsMapLayer or CRS types.
    // Any output pointer may be nullptr when the caller only needs a subset.
    bool instantiateRuntimeInfo(const QString &layerId, QString *provider,
                                QString *crsWkt, QString *sourceUri,
                                QString *error = nullptr);
    int instantiateHorizon(const QString &horizon);              // count materialized
    void releaseHorizon(const QString &horizon);                 // drop instances (manifest keeps decl)
    QgsMapLayer *layer(const QString &layerId) const;            // instantiated only, nullptr otherwise
    bool isInstantiated(const QString &layerId) const;
    bool isEditingAnyLayer(QString *layerName = nullptr) const;
    // 该层位（manifest 精确匹配）下是否有处于编辑态的实例。releaseHorizon 会回滚
    // 这些图层；调用方据此先拒绝，而不是静默丢掉未保存编辑（用户决定 b 保持回滚语义）。
    bool isEditingInHorizon(const QString &horizon, QString *layerName = nullptr) const;

    void setActiveHorizon(const QString &horizon);               // materialize active, release others
    QString activeHorizon() const { return m_activeHorizon; }
    // 批量声明期间延迟 layerDeclared 到 endBatchUpdate；所有监听者仍收到完整更新。
    void beginBatchUpdate();
    void endBatchUpdate(bool flush = true);

  signals:
    void layerInstantiated(const QString &layerId);
    void horizonReleased(const QString &horizon);
    // Emitted after a declaration lands in the manifest; consumers listing
    // declared layers (e.g. ComposePage) refresh off this. Empty id denotes a bulk removal.
    void layerDeclared(const QString &layerId);
    // Emitted when instantiateHorizon could not materialize one or more
    // declared layers (missing source, provider rejection…). failures carries
    // one human-readable reason per layer; the layers never entered the
    // project, so tree/canvas have no trace of them — the UI is expected to
    // surface this instead of letting the layer vanish silently.
    void horizonInstantiationFailed(const QString &horizon, const QStringList &failures);

  private:
    bool declareWithPresentationMarker(const LayerDeclaration &,QString *,bool);
    bool rememberPresentationState(const QString &layerId,const QString &source);
    bool beginPresentationState(const QString &layerId,const QString &source,bool needsInstance);
    bool presentationNeedsInstance(const QString &layerId,const QString &source) const;
    void initializePresentationState(const QString &layerId);
    // The project owns every instantiated layer; project teardown (clear/read)
    // and direct layer removal delete them out from under the cache. These
    // hooks keep m_instances pointer-true so instantiate() never returns a
    // dangling layer (§37 spine discipline — raw pointers, project-owned).
    void purgeDanglingInstances();
    void trackInstance(const QString &layerId, QgsMapLayer *layer);
    // Re-register .qgz-restored layers (paleoLayerId custom property) into
    // m_instances before the application binds its project stores (#287).
    void adoptProjectLayers();
    // Repair old range instances whose QML erased the stable identity. Only
    // the declared source (or explicitly tagged range copies) is eligible.
    QgsMapLayer *reconcileProjectBoundary(const LayerDeclaration &decl);

    QgisProjectService *m_projectSvc;
    LayerManifest *m_manifest;
    LayerEditRollback *m_editRollback = nullptr;
    QHash<QString, QPointer<QgsMapLayer>> m_instances; // layerId -> safe guarded layer
    QString m_activeHorizon;
    int m_batchDepth = 0;
    QStringList m_pendingLayerDeclared;
    void notifyLayerDeclared(const QString &layerId);
};
