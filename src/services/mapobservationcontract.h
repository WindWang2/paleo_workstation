// 层：数据
#pragma once
#include <QJsonObject>
#include <QString>
#include <functional>

class DataCatalog;

// services/mapobservationcontract.h — J2：受管地图观测与空间证据原子的共享纯数据契约。
//
// 本文件位于数据层，只使用纯 Qt 类型与 DataCatalog 前向声明：
//   · 功能层（ai/chat/mapobservationtools、workflow/agentmapobservation、
//     workflow/aichattoolrunner_observation）通过本头共享工具精确名、硬预算边界与
//     Access 抽象接口，绝不反向依赖 src/qgis 或出现任何 Qgs 符号；
//   · QGIS 封装层（qgis/agentmapobservationadapter）实现 Access 并接管真宿主/GDAL/OGR
//     只读查询，由 src/app/agentmapobservationwiring 在组装根注入 runner。

namespace paleo::agent::mapobs {

inline constexpr auto kContract = "paleo.map-observation.v1";
inline constexpr int kContractVersion = 1;

// J2 精确四工具名（严禁用 "paleo.map_" 前缀拦截 I3 paleo.map_layer* 或 I4 paleo.map_locate）。
inline constexpr auto kSchemaTool = "paleo.map_observation_schema";
inline constexpr auto kIdentifyTool = "paleo.map_identify_features";
inline constexpr auto kFeatureGetTool = "paleo.map_feature_get";
inline constexpr auto kSampleRasterTool = "paleo.map_sample_raster";

// 入参/输出硬预算边界（schema 声明、严格外部校验与只读 worker 共用同一权威值）。
inline constexpr int kMaxLayerIdLength = 128;
inline constexpr int kMaxTokenLength = 256;
inline constexpr int kMaxCrsLength = 128;
inline constexpr int kMaxFieldNameLength = 128;
inline constexpr int kMaxFeatureUidLength = 256;
inline constexpr int kMaxPointIdLength = 64;

inline constexpr int kMaxSchemaPage = 10000;
inline constexpr int kDefaultSchemaPageSize = 32;
inline constexpr int kMaxSchemaPageSize = 64;

inline constexpr int kDefaultIdentifyLimit = 16;
inline constexpr int kMaxIdentifyLimit = 32;
inline constexpr int kMaxIdentifyOffset = 100000;
inline constexpr int kMaxSelectedFields = 32;
inline constexpr int kMaxPolygonVertices = 128;
inline constexpr double kMaxPointToleranceMeters = 100000.0;

inline constexpr int kMaxIdentifyGeometryVertices = 64;
inline constexpr int kMaxFeatureGetGeometryVertices = 2048;
inline constexpr int kMaxWkbBytes = 65536;
inline constexpr int kMaxStringAttributeChars = 512;

inline constexpr int kMaxSampleBands = 16;
inline constexpr int kMaxBandNumber = 1024;
inline constexpr int kMaxSamplePoints = 64;

// 有界只读响应与扫描限制（防止冷大图斑/百万级矢量表拖死事件循环或撑爆 64 KiB 信封）。
inline constexpr int kMaxResponseBytes = 49152;
inline constexpr int kMaxVectorScanFeatures = 50000;
inline constexpr int kMaxIdentityProofScan = 50000;
inline constexpr int kWorkerDeadlineMs = 15000;

inline bool isMapObservationTool(const QString &name) {
  return name == QLatin1String(kSchemaTool) ||
         name == QLatin1String(kIdentifyTool) ||
         name == QLatin1String(kFeatureGetTool) ||
         name == QLatin1String(kSampleRasterTool);
}

struct ObservationHostEnv {
  DataCatalog *catalog = nullptr;
  QString documentId;
  QString projectDir;
  QString defaultCrs;
};

class Access {
public:
  using Completion = std::function<void(bool ok, const QJsonObject &payload)>;
  virtual ~Access() = default;

  // 宿主侧纯只读就绪检查（不触发懒实例化、不写磁盘）；空串表示可就绪，非空为机器错误码。
  virtual QString unavailabilityReason(const QString &toolName) const = 0;

  // 异步执行只读观测。完成回调至多在 owner 线程触发一次；调用 cancelActive() 可取消在途任务。
  virtual void execute(const QString &toolName,
                       const QJsonObject &arguments,
                       const ObservationHostEnv &env,
                       Completion done) = 0;
  virtual void cancelActive() = 0;
};

} // namespace paleo::agent::mapobs
