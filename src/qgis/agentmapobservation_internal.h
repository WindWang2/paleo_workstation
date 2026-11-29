// 层：QGIS 封装
#pragma once
#include "../services/mapobservationcontract.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>
#include <atomic>
#include <functional>
#include <memory>

#include <qgscoordinatereferencesystem.h>
#include <qgscoordinatetransformcontext.h>
#include <qgsfields.h>
#include <qgsgeometry.h>
#include <qgsrasterrange.h>
#include <qgsrectangle.h>

#include <gdal.h>
#include <ogr_api.h>

namespace paleo::agent::mapobs::detail {

struct GdalDatasetDeleter {
  void operator()(GDALDatasetH ds) const noexcept {
    if (ds)
      GDALClose(ds);
  }
};
using UniqueGdalDataset = std::unique_ptr<void, GdalDatasetDeleter>;

struct OgrFeatureDeleter {
  void operator()(OGRFeatureH feat) const noexcept {
    if (feat)
      OGR_F_Destroy(feat);
  }
};
using UniqueOgrFeature = std::unique_ptr<void, OgrFeatureDeleter>;

struct ObservationSnapshot {
  QString toolName;
  QJsonObject arguments;
  QString documentId;
  int catalogRevision = -1;

  QString layerId;
  QString layerKind; // "vector" | "raster"
  QString title;
  QString horizon;
  QString provider;
  QString sourceFormat;
  QString filePath;
  QString sublayerName;
  QString observationToken;

  QJsonObject versionBinding;
  QJsonObject cleanState;

  QgsCoordinateReferenceSystem layerCrs;
  QgsCoordinateTransformContext transformContext;
  QString crsProvenance;
  QgsRectangle layerExtent;

  // 矢量冻结快照
  QgsFields vectorFields;
  QString geometryTypeName;
  bool hasZ = false;
  bool hasM = false;
  qint64 vectorFeatureCountHint = -1;

  // current_viewport 冻结值（在 owner 线程读取 canvasIfCreated() 后固化，绝不在 worker 碰 canvas）
  bool hasFrozenViewport = false;
  QgsRectangle frozenViewportExtent;
  QgsCoordinateReferenceSystem frozenViewportCrs;

  // 栅格冻结快照
  int rasterWidth = 0;
  int rasterHeight = 0;
  int rasterBandCount = 0;
  QVector<QList<QgsRasterRange>> userNoDataPerBand; // indexed 1..bandCount
  QString customStyleFamily;
};

struct WorkerOutcome {
  bool ok = false;
  QString errorCode;
  QString errorField;
  QString errorMessage;
  QJsonObject payload;
};

// 敏感字段名屏蔽表（不向 Agent 泄漏凭据/私钥等敏感列值）
bool isSensitiveFieldName(const QString &name);

// 构造规范错误结果
WorkerOutcome failOutcome(const QString &code,
                          const QString &field = {},
                          const QString &message = {});

// 严格 CRS 解析与序列化（不猜默认 CRS）
QgsCoordinateReferenceSystem parseExplicitCrs(const QString &text, QString *errorCode = nullptr);
QJsonObject serializeCrsInfo(const QgsCoordinateReferenceSystem &crs,
                             const QString &provenance = {});
QJsonObject serializeExtent(const QgsRectangle &rect, const QString &crsAuthId);

// 有界响应头装配
QJsonObject basePayload(const ObservationSnapshot &snap);

// CRS 坐标点与矩形严格变换（fail-closed）
bool transformPointStrict(const QgsPointXY &inPt,
                          const QgsCoordinateReferenceSystem &src,
                          const QgsCoordinateReferenceSystem &dst,
                          const QgsCoordinateTransformContext &ctx,
                          QgsPointXY *outPt);

// 矢量与栅格只读 worker 入口（由 agentmapobservation_vector.cpp / _raster.cpp 实现）
WorkerOutcome executeVectorObservation(const ObservationSnapshot &snap,
                                       const std::function<bool()> &isCancelled);
WorkerOutcome executeRasterObservation(const ObservationSnapshot &snap,
                                       const std::function<bool()> &isCancelled);

} // namespace paleo::agent::mapobs::detail
