// 层：功能
#pragma once

// PR-2.4：constraintfactorjobs_geostat.cpp（1741 行）按段拆 TU 时的跨 TU 共享声明。
// 原文件匿名 namespace 内的地统计各段辅助（采样 / 降级 IDW / 网格 / 变差函数 /
// QC / kriging / cokriging / sgs / 暂存）改为 paleo::geostat_job_detail 具名
// namespace，声明在此，定义分置 constraintfactorjobs_geostat_stages.cpp 与
// constraintfactorjobs_geostat_methods.cpp。函数体逐字搬迁，行为不变。

// 方向57：从原 constraintfactorjobs.cpp 按函数族析出。方法定义逐字搬迁，
// 类契约仍在 workflows.h（公共 API 零改动）；族间共享辅助经
// constraintfactorjobs_internal.h。
#include "../algorithms/ensemblestats.h" // StatsRequest（方向47 集合统计派生）
#include "../algorithms/geostat/cokriging.h"
#include "../algorithms/geostat/crossvalidation.h" // P2 LOO（P4 抽出） // CoKrigingModel / ordinaryCoKriging
#include "../algorithms/geostat/kriging.h" // KrigingParams / KrigingResult（方向18）
#include "../algorithms/geostat/sgs.h"       // SgsParams / SgsResult（方向18）
#include "../algorithms/geostat/variogram.h" // 变差函数模型（方向18）
#include "../algorithms/rasterout.h" // PaleoRasterOut / createFloatRaster
#include "../algorithms/singlefactor/cartographicworkfile.h"
#include "../algorithms/singlefactor/sgsbarrier.h" // P3：BarrierGrid → SgsBarrierInput
#include "../algorithms/singlefactor/support.h"    // P3：labelHardBarriers（grid_connectivity_v1）
#include "../catalog/datacatalog.h"
#include "../domain/arearules.h"
#include "../domain/singlefactorrequest.h" // 制图工作场不进融合/分相
#include "../metadata/constraintstore.h"
#include "../metadata/paleoprojectstore.h"
#include "../qgis/factorcontour.h"
#include "../qgis/factorstylewriter.h"
#include "../qgis/geostatjobops.h"
#include "../qgis/qgiseditingservice.h" // 拓扑提交门（geometryCommitError）
#include "../qgis/qgislayerservice.h"
#include "../qgis/qgisprocessingservice.h"
#include "../services/jobrunner_types.h"
#include "../services/paleotaskservice.h"
#include "../domain/singlefactordef.h"
#include "boundarysemantics.h" // 相界地质语义类型词表
#include "constraintfactorjobs_internal.h"
#include "constraintanalysisidentity.h"
#include "factorevidenceconfirmation.h"
#include "constraintworkflow_internal.h"
#include "constraintuseplan.h"
#include "derivedassets.h"
#include "algorithmpublish.h"
#include "algorithmadapters.h"
#include "nativecppadapter.h"
#include "nativeinputs_geostat.h"
#include "mappingworkflow.h"
#include "realizationworkflow.h"
#include "workflows.h"
#include "constraintjobs.h" // #558：job 族完整定义（原内嵌 workflows.h）
#include "workflows_internal.h"
#include "../io/atomicwrite.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSet>
#include <QUuid>
#include <QVariantList>
#include <algorithm>
#include <array>
#include <cmath>
#include <cpl_conv.h>
#include <cstring>
#include <gdal.h>
#include <ogr_spatialref.h>


using namespace paleo::constraint_detail;

namespace paleo::geostat_job_detail
{
// 克里金/SGS 的降级阈值：有效样本少于 8 口时变差函数欠定，自动降级
// 约束 IDW 并如实记 method_actual="idw"。降级是能力事实，不是性能裁剪
//（局部邻域克里金对大样本量无悬崖，见 docs/progress/geostat-methods.md）。
constexpr int kGeostatMinSamples = 8;
// 工作流层栅格预算：交互式成图上限 4M 格（核层另有 1e8 硬闸）。
constexpr qint64 kGeostatMaxWorkflowCells = 4'000'000;

struct GeostatRunContext
{
  ConstraintWorkflow::GeostatJob *job = nullptr;
  QString tempDir;
  paleo::geostat::GridSpec grid;
  paleo::geostat::VariogramModel model;
  std::array<double, 6> geoTransform{};
  QString crsWkt;
  paleo::geostat::Control control;
  int maxPoints = 16;
  double searchRadius = 0.0;
  int minPoints = 4;
  paleo::geostat::SgsBarrierInput barrier; // method==sgs 且实际有落格屏障时有效
  bool barrierActive = false;
};

// 建模段产物——QC 落盘的原料（字段与原局部变量同名，初值同原声明）。
struct GeostatQcParts
{
  bool autoFit = true;
  double fitR2 = 0;
  double fitRmse = 0;
  QVariantMap modelProvenance; // P2：变差函数来源与被派生/钳制的量（不进参数指纹）
  QVariantList ignoredInputs;
  QVariantMap searchNode;
  QVariantMap counts;
  QVariantMap cvNode;
  QVariantMap cokrigingNode;
  QVariantMap sgsNode;
};

// 网格段产物：样本包围盒 + 2 像元边距的网格规格（spanX/spanY 供变差函数
// 自动拟合取面积）。
struct GeostatSampleGrid
{
  paleo::geostat::GridSpec spec;
  double spanX = 0.0;
  double spanY = 0.0;
};

paleo::geostat::VariogramModelType variogramTypeFor( const QString &name );
QString variogramTypeName( paleo::geostat::VariogramModelType type );
QVariantMap variogramExtra( const paleo::geostat::VariogramModel &model, double fitR2, double fitRmse );
bool writeJsonFile( const QString &path, const QVariantMap &payload );
bool sampleGeostatWells( ConstraintWorkflow::GeostatJob *job,
                         const std::function<bool()> &cancelled,
                         std::vector<paleo::geostat::Sample> &samples, QVariantList &supportingWells,
                         QVariantList &skippedWells, QString &crsWkt );
bool runDegradedGeostatIdw( QgisProcessingService *proc, ConstraintWorkflow::GeostatJob *job,
                            const std::vector<paleo::geostat::Sample> &samples,
                            const QString &crsWkt, const QVariantList &supportingWells,
                            const QVariantList &skippedWells, const QVariantMap &qcParameters,
                            const std::function<bool()> &cancelled,
                            const std::function<void( double )> &progress );
GeostatSampleGrid buildGeostatGrid( const std::vector<paleo::geostat::Sample> &samples, double cellSize,
                                    const QString &crsWkt );
bool fitGeostatVariogram( ConstraintWorkflow::GeostatJob *job,
                          const std::vector<paleo::geostat::Sample> &samples, double spanX, double spanY,
                          paleo::geostat::VariogramModel *model, GeostatQcParts *parts );
void collectGeostatQcInputs( const ConstraintWorkflow::GeostatJob *job,
                             const paleo::geostat::VariogramModel &model, const GeostatRunContext &ctx,
                             GeostatQcParts *parts );
bool runGeostatKriging( const GeostatRunContext &ctx, const std::vector<paleo::geostat::Sample> &samples,
                        GeostatQcParts *parts );
bool runGeostatCokriging( const GeostatRunContext &ctx, const std::vector<paleo::geostat::Sample> &samples,
                          GeostatQcParts *parts, QVariantMap &qcParameters );
bool materializeSgsBarrier( ConstraintWorkflow::GeostatJob *job,
                            const std::vector<paleo::geostat::Sample> &samples,
                            const paleo::geostat::GridSpec &grid,
                            const QString &sampleCrsWkt,
                            const std::function<bool()> &cancelled,
                            paleo::geostat::SgsBarrierInput *barrierInput, bool *active );
bool runGeostatSgs( const GeostatRunContext &ctx, const std::vector<paleo::geostat::Sample> &samples,
                    GeostatQcParts *parts );
bool writeGeostatQc( const GeostatRunContext &ctx, const std::vector<paleo::geostat::Sample> &samples,
                     const QVariantList &supportingWells, const QVariantList &skippedWells,
                     const QVariantMap &qcParameters, const GeostatQcParts &parts );
bool stageGeostatOutputs( ConstraintWorkflow::GeostatJob *job,
                          const std::function<bool()> &cancelled );

} // namespace paleo::geostat_job_detail
