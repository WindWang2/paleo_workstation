// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"

#include <QMetaObject>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QVector>

#include <functional>
#include <memory>

class DataCatalog;
class QObject;
class QgisEditingService;
class QgisLayerService;
struct LayerDeclaration;

namespace paleo::qgis {

// ---- 短期原生提交证明（MapVersionEvidenceCommitProof）----
PALEO_DATA_GIS_EXPORT QObject *createEvidenceCommitProof(QObject *layerObj,
                                                         const QString &horizon,
                                                         DataCatalog *catalog);
PALEO_DATA_GIS_EXPORT bool isEvidenceCommitProofValid(const QObject *layerObj,
                                                      const QString &horizon,
                                                      const DataCatalog *catalog);
PALEO_DATA_GIS_EXPORT void releaseEvidenceCommitProofGuard(QObject *proofObj);

// ---- 证据要素纯值快照与增量游标（零 qgs*.h 暴露）----
struct EvidenceFeatureRow {
  QString uid;
  QString geometryHash;
  bool hasParents = false;
  QString parentsRaw;
  bool hasRoots = false;
  QString rootsRaw;
  bool hasEvidence = false;
  QString evidenceRaw;
  bool hasInterpretation = false;
  QString interpretationRaw;
};

class PALEO_DATA_GIS_EXPORT EvidenceFeatureCursor {
public:
  EvidenceFeatureCursor();
  ~EvidenceFeatureCursor();
  EvidenceFeatureCursor(EvidenceFeatureCursor &&) noexcept;
  EvidenceFeatureCursor &operator=(EvidenceFeatureCursor &&) noexcept;
  EvidenceFeatureCursor(const EvidenceFeatureCursor &) = delete;
  EvidenceFeatureCursor &operator=(const EvidenceFeatureCursor &) = delete;

  bool open(QObject *layerObj,
            bool requireIdentityWhenUidPresent,
            bool *hasEvidenceFieldsOut,
            qint64 *featureCountOut,
            bool *requireStableIdentityOut);
  bool next(EvidenceFeatureRow *out);
  void close();

private:
  struct Impl;
  std::unique_ptr<Impl> m_impl;
};

// 同步读取图层全部证据要素（若无证据字段仅返回 featureCount）。
PALEO_DATA_GIS_EXPORT bool readLayerEvidenceFeatures(QObject *layerObj,
                                                     bool checkStableIdentityField,
                                                     bool *hasEvidenceFieldsOut,
                                                     qint64 *featureCountOut,
                                                     bool *requireStableIdentityOut,
                                                     QVector<EvidenceFeatureRow> *rowsOut);

// ---- 矢量图层只读摘要与提交辅助 ----
struct VectorLayerSummary {
  QObject *layer = nullptr;
  QString nativeId;
  QString source;
  bool valid = false;
  bool editable = false;
  int undoCount = 0;
  qint64 featureCount = 0;
  QString customVersionId;
};

PALEO_DATA_GIS_EXPORT VectorLayerSummary inspectVectorLayer(QgisLayerService *layers,
                                                            const QString &layerId,
                                                            bool instantiate = false,
                                                            QString *error = nullptr);
PALEO_DATA_GIS_EXPORT VectorLayerSummary inspectVectorLayerObj(const QObject *layerObj);
PALEO_DATA_GIS_EXPORT QString layerCustomVersionId(QgisLayerService *layers,
                                                   const QString &layerId);
PALEO_DATA_GIS_EXPORT QString layerNativeId(QgisLayerService *layers,
                                            const QString &layerId);

PALEO_DATA_GIS_EXPORT bool commitVectorLayerViaEditService(QgisEditingService *editSvc,
                                                           QObject *layerObj,
                                                           QString *error);
PALEO_DATA_GIS_EXPORT bool commitVectorLayerChanges(QObject *layerObj,
                                                    QString *nativeIdOut,
                                                    QStringList *commitErrorsOut);
PALEO_DATA_GIS_EXPORT void clearVectorLayerUndoStack(QObject *layerObj);
PALEO_DATA_GIS_EXPORT bool snapshotVectorLayerById(QgisLayerService *layers,
                                                   const QString &layerId,
                                                   const QString &destPath,
                                                   QString *error);

// ---- 图层变更监听（统一 10 信号 + destroyed）----
PALEO_DATA_GIS_EXPORT QVector<QMetaObject::Connection> watchLayerMutations(
    QgisLayerService *layers,
    const QString &layerId,
    QObject *receiver,
    const std::function<void()> &onChanged);
PALEO_DATA_GIS_EXPORT QVector<QMetaObject::Connection> watchLayerObjMutations(
    QObject *layerObj,
    QObject *receiver,
    const std::function<void()> &onChanged);

// ---- 后台矢量快照捕获与写出 ----
struct CapturedVectorSnapshot {
  QString layerId;
  QString identity;
  qint64 count = 0;
  bool dropFid = false;
  std::shared_ptr<void> impl;
};

PALEO_DATA_GIS_EXPORT bool captureVectorSnapshot(
    QgisLayerService *layers,
    const LayerDeclaration &decl,
    const std::function<QString(const QVariantMap &)> &fingerprintFn,
    CapturedVectorSnapshot *out);

PALEO_DATA_GIS_EXPORT bool exportCapturedVectorSnapshot(
    const CapturedVectorSnapshot &vector,
    const QString &path,
    const std::function<bool()> &cancelled,
    const std::function<void(qint64 done, qint64 total)> &onProgress,
    bool *cancelledOut,
    QString *error);

} // namespace paleo::qgis
