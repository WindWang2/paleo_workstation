// 层：功能
// 方向57：从 constraintfactorjobs.cpp 按函数族析出。方法定义逐字搬迁，
// 类契约仍在 workflows.h（公共 API 零改动）；族间共享辅助经
// constraintfactorjobs_internal.h。
#include "capabilitygateway.h"
#include "../algorithms/paleoalgorithms.h" // #1012 与约束 IDW 共用像元预算
#include "../algorithms/ensemblestats.h" // StatsRequest（方向47 集合统计派生）
#include "../algorithms/geostat/kriging.h" // KrigingParams / KrigingResult（方向18）
#include "../algorithms/geostat/sgs.h"       // SgsParams / SgsResult（方向18）
#include "../algorithms/geostat/variogram.h" // 变差函数模型（方向18）
#include "../algorithms/rasterout.h" // PaleoRasterOut / createFloatRaster
#include "../algorithms/singlefactor/cartographicworkfile.h"
#include "../catalog/datacatalog.h"
#include "../domain/arearules.h"
#include "../domain/singlefactorrequest.h" // 制图工作场不进融合/分相
#include "../domain/singlefactorstrategy.h" // 方向67：策略包词表（strategy_id 校验）
#include "../metadata/constraintstore.h"
#include "../metadata/paleoprojectstore.h"
#include "../qgis/factorcontour.h"
#include "../qgis/factorstylewriter.h"
#include "../qgis/qgiseditingservice.h" // 拓扑提交门（geometryCommitError）
#include "../qgis/qgislayerservice.h"
#include "../qgis/qgisprocessingservice.h"
#include "../qgis/qgisstyleservice.h" // applyFaciesBoundaryStyle
#include "../services/futuretask.h"
#include "../services/jobrunner.h"
#include "../services/paleotaskservice.h"
#include "../services/singlefactordef.h"
#include "boundarysemantics.h" // 相界地质语义类型词表
#include "constraintfactorjobs_internal.h"
#include "constraintanalysisidentity.h"
#include "factorevidenceconfirmation.h"
#include "constraintworkflow_internal.h"
#include "derivedassets.h"
#include "algorithmpublish.h"
#include "algorithmadapters.h"
#include "mappingworkflow.h"
#include "realizationworkflow.h"
#include "workflows.h"
#include "constraintjobs.h" // #558：job 族完整定义（原内嵌 workflows.h）
#include "workflows_internal.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QTemporaryDir>
#include <QUuid>
#include <QVariantList>
#include <QtConcurrent>
#include <algorithm>
#include <cmath>
#include <cpl_conv.h>
#include <cstring>
#include <gdal.h>
#include <ogr_spatialref.h>
#include <qgscoordinatereferencesystem.h>
#include <qgsexception.h>
#include <qgsfeature.h>
#include <qgsfeatureiterator.h>
#include <qgsfeaturerequest.h>
#include <qgsfield.h>
#include <qgsgeometry.h>
#include <qgsmaplayer.h>
#include <qgsrasterlayer.h>
#include <qgsvectordataprovider.h>
#include <qgsvectorfilewriter.h> // WS-C：参与井点 samples GPKG 写出
#include <qgsvectorlayer.h>
#include <qgsvectorlayerfeatureiterator.h>
#include <variant>

using namespace paleo::constraint_detail;

// ---- m2(B) 单因素图页：generateFactor / generateContours ---------------------
bool ConstraintWorkflow::generateFactor( const QString &horizon, const QString &factorId,
                                         const QVariantMap &inputParams, QString *error )
{
  if (factorBusy()) {
    paleo::workflow_detail::setError(
        error, tr("已有单因素任务，请等待或在任务中心取消"));
    return false;
  }
  QVariantMap params = inputParams;
  // P3/W4 卫生：剥离调用方可设的 prepared 信任键（引擎自标记只由引擎产生）。
  params.remove(QStringLiteral("factorInputPrepared"));
  params.remove(QStringLiteral("prepared_by_engine"));
  // P3/W1：正式单因素入口先冻结稳定分析单元（Data Service 实体核验；拒绝
  // 伪造 subinterval/错修订/aggregate）。成果键=layerToken、约束/井点键=父单元
  // 上界面，由引擎一次裁决——调用方自带的同名键被冻结结果覆盖，不再回退
  // horizon。工程无任何已提交方案（无可选单元）时维持 legacy 键。
  paleo::constraint_identity::FrozenAnalysisIdentity identity;
  if ( !paleo::constraint_identity::resolveAnalysisIdentity(
           projectDir(), horizon, params,
           identity, error ) )
    return false;
  identity.enrichParams( params );
  // P3/W3：调用方携带的 parentVersionIds 必须是真实存在的 catalog 版本
  //（mappingworkbench 的 ensureInputVersion 快照满足）；伪造 id 在任何数值/
  // 暂存动作之前拒绝，不允许冒充已核实的血缘凭证进入发布父集合。
  if ( !paleo::constraint_identity::callerParentVersionsExist( catalog(),
           params.value( QStringLiteral( "parentVersionIds" ) ).toStringList(), error ) )
    return false;
  if (factorId == QLatin1String("strathick") && params.contains("factorSource") &&
      params.value("factorSource") != QLatin1String("wells") && params.value("factorSource") != QLatin1String("surfaces")) {
    paleo::workflow_detail::setError(error, tr("未知地层厚度来源，请选择井分层厚度或构造面相减"));
    return false;
  }
  QgisProcessingService *proc = m_proc.data();
  QgisLayerService *layers = m_layers.data();
  if ( !proc || !layers )
  {
    paleo::workflow_detail::setError( error, tr( "constraint workflow is not bound to services" ) );
    return false;
  }
  bool known = false;
  const SingleFactorDefinition def = SingleFactorRegistry::byId(factorId, &known, params.value("factorSource").toString());
  if ( !known )
  {
    paleo::workflow_detail::setError( error, tr( "未知单因素 id：%1" ).arg( factorId ) );
    return false;
  }

  if (!prepareFactorInputs(factorConstraintHorizonKey(horizon, params), factorId, params, error))
    return false;
  if (factorId == QLatin1String("strathick") && params.contains("factorSource"))
    params.insert(QStringLiteral("depthDomain"), params.value("factorSource") == QLatin1String("wells") ? QStringLiteral("MD") : QStringLiteral("surface_difference"));
  if (def.processingAlgId == QLatin1String("paleo:paleo_constraint_idw") &&
      params.value("method").toString() != QLatin1String("structural_idw")) {
    const auto pointsId =
        params.value("pointsLayerId", wellsLayerIdFor(layers, factorConstraintHorizonKey(horizon, params))).toString();
    auto *points = layers->instantiate(pointsId, error);
    if (!points)
      return false;
    const double cell =
        params.value("cellSize", def.defaultParams.value("cellSize", 1.0)).toDouble();
    bool overBudget = !std::isfinite(cell) || cell <= 0;
    if (!overBudget) {
      try {
        PaleoAlgoGuards::gridDimsForExtent(
            PaleoAlgoGuards::paddedGridExtent(points->extent(), cell), cell,
            PaleoAlgoGuards::kConstraintIdwMaxCells);
      } catch (const QgsProcessingException &) {
        overBudget = true;
      }
    }
    if (overBudget) {
      paleo::workflow_detail::setError(
          error, tr("单因素网格超过 400 万像元，请增大像元大小或缩小输入范围"));
      return false;
    }
  }
  // 主线6 + C5（wave/deepen-perf）：按引擎分派参数整形。welldist 距离变换
  // 引擎已按冻结契约实现（src/algorithms/distancetransform.cpp）——注册面
  // 缺失时仍显式拒绝（不静默降级成 IDW，那会产出语义错误的栅格）；confidence
  // 的前置在 onnxpredictionservice（只读首个输出张量，无置信度通道），维持
  // 冻结拒绝。契约全文见 docs/progress/mapping.md。
  if ( def.processingAlgId == SingleFactorContracts::welldistEngineId() )
    return generateDistanceFactor( horizon, factorId, def, params, error );
  if ( def.processingAlgId == SingleFactorContracts::confidenceEngineId() )
  {
    paleo::workflow_detail::setError( error, tr( "单因素 %1 的引擎 %2 尚未接入（前置在 ONNX 置信度"
                         "通道，当前会话只读首个输出张量；见 docs/progress/mapping.md）" )
                         .arg( factorId, def.processingAlgId ) );
    return false;
  }
  if ( def.processingAlgId == QStringLiteral( "paleo:paleo_isopach" ) )
    return generateIsopachFactor( horizon, factorId, def, params, error );
  const QString field = params.value( QStringLiteral( "field" ),
                                      def.defaultParams.value( QStringLiteral( "field" ) ) )
                            .toString();
  const double cellSize = params.value( QStringLiteral( "cellSize" ),
                                        def.defaultParams.value( QStringLiteral( "cellSize" ), 1.0 ) )
                              .toDouble();
  if ( field.isEmpty() )
  {
    paleo::workflow_detail::setError( error, tr( "插值字段为空" ) );
    return false;
  }
  const QString method = params.value( QStringLiteral( "method" ) ).toString();
  // 方向67：策略包 id 先于一切分派校验——词表（singlefactorstrategy）里查不到
  // 就拒绝，不回退到某个「差不多」的策略（未知 id 混进血缘比缺字段更糟）。
  const QString strategyId = params.value( QStringLiteral( "strategy_id" ) ).toString();
  if ( !strategyId.isEmpty() && !paleo::singlefactor::surfaceMethodPack( strategyId ) )
  {
    paleo::workflow_detail::setError(
        error, tr( "未知制图策略 id：%1（不在 singlefactorstrategy 词表内）" ).arg( strategyId ) );
    return false;
  }
  // structural_idw 按格网分辨率（gridResolution）成图，没有 cellSize 契约——
  // 分派先于像元大小校验。
  if ( method == QLatin1String( "structural_idw" ) )
    return generateStructuralFactor( horizon, factorId, def, params, error );
  if ( !( cellSize > 0.0 ) )
  {
    paleo::workflow_detail::setError( error, tr( "像元大小必须是正数" ) );
    return false;
  }

  // 方向41：local_direction_kriging 走同一本地方向三段式，只在插值面内切引擎
  //（METHOD=kriging）；克里金不成立时该任务自己如实回落 IDW 并记 method_actual。
  if ( method == QLatin1String( "local_direction_idw" ) || method == QLatin1String( "local_direction_kriging" ) )
    return generateLocalDirectionFactor( horizon, factorId, def, params, error );
  if ( method == QLatin1String( "kriging" ) || method == QLatin1String( "sgs" ) ||
       method == QLatin1String( "cokriging" ) )
    return generateGeostatFactor( horizon, factorId, method, def, params, error );
  if ( method == QLatin1String( "surfer_idw" ) )
    return generateSurferIdwFactor( horizon, factorId, def, params, error );
  if ( !method.isEmpty() && method != QLatin1String( "idw" ) )
  {
    paleo::workflow_detail::setError( error, tr( "未知单因素方法：%1" ).arg( method ) );
    return false;
  }

  const QString overridePoints = params.value( QStringLiteral( "pointsLayerId" ) ).toString();
  const QString pointsId = overridePoints.isEmpty()
                               ? wellsLayerIdFor( layers, factorConstraintHorizonKey( horizon, params ) )
                               : overridePoints;
  if ( pointsId.isEmpty() )
  {
    paleo::workflow_detail::setError( error, tr( "层位 %1 没有井点图层" ).arg( horizon ) );
    return false;
  }

  // INPUT is a QgsProcessingParameterFeatureSource: resolve the declared points
  // layer through the layer service (same contract as runConstraintIDW).
  QgsMapLayer *points = layers->instantiate( pointsId, error );
  if ( !points )
    return false;

  QString regErr;
  DerivedAssetRegistrar registrar = paleo::workflow_detail::derivedRegistrarOf( this, &regErr );
  if ( !registrar.isBound() )
  {
    paleo::workflow_detail::setError( error, regErr );
    return false;
  }
  const DerivedStaging st = registrar.stage(
      QStringLiteral( "single_factor_raster" ), tr( "%1·%2" ).arg( def.title, factorResultHorizonKey( horizon, params ) ),
      QStringLiteral( "FACTOR_%1_%2.tif" ).arg( factorId, factorResultHorizonKey( horizon, params ) ), &regErr );
  if ( !st.isValid() )
  {
    paleo::workflow_detail::setError( error, regErr );
    return false;
  }
  QStringList parentPaths{ points->source().section( QLatin1Char( '|' ), 0, 0 ) };

  QString paramCode;
  const QVariantMap effective = paleo::capability::effectiveScalarParams(
      QStringLiteral( "paleo:paleo_constraint_idw" ), 1,
      { { QStringLiteral( "FIELD" ), field }, { QStringLiteral( "CELL_SIZE" ), cellSize } }, &paramCode );
  if ( paramCode != QLatin1String( "ok" ) )
  {
    paleo::workflow_detail::setError( error, paramCode );
    return false;
  }
  QVariantMap runParams = effective;
  runParams.insert( QStringLiteral( "INPUT" ), QVariant::fromValue( points ) );
  runParams.insert( QStringLiteral( "FIELD" ), field );
  runParams.insert( QStringLiteral( "CELL_SIZE" ), cellSize );
  runParams.insert( QStringLiteral( "LOCAL_GRID_WKT" ), DataCatalog::localGridCrsWkt() );
  runParams.insert( QStringLiteral( "OUTPUT" ), st.absolutePath );

  // 约束线屏障随行（同 runConstraintIDW：清单里有该层位的约束图层就带上）。
  QVector<LayerDeclaration> declared;
  QString manifestErr;
  if ( !layers->tryDeclared( &declared, &manifestErr ) )
  {
    paleo::workflow_detail::setError( error, manifestErr.isEmpty() ? tr( "无法读取图层清单" ) : manifestErr );
    return false;
  }
  const QString constraintLayerId = QStringLiteral( "constraints.%1" ).arg( factorConstraintHorizonKey( horizon, params ) );
  const bool hasConstraints = std::any_of(
      declared.cbegin(), declared.cend(),
      [&constraintLayerId]( const LayerDeclaration &d ) { return d.layerId == constraintLayerId; } );
  std::unique_ptr<QgsVectorLayer> frozenConstraints;
  if ( hasConstraints )
  {
    QString constraintErr;
    QgsMapLayer *constraints = layers->instantiate( constraintLayerId, &constraintErr );
    const auto frozenPath=constraintSnapshotPath(factorConstraintHorizonKey(horizon, params)); // L-01：typed 通道替代动态属性
    if(!frozenPath.isEmpty()) {
      frozenConstraints=std::make_unique<QgsVectorLayer>(frozenPath+"|layername=features","constraints","ogr");
      if(!frozenConstraints->isValid()){paleo::workflow_detail::setError(error,tr("约束快照无法读取"));return false;}
      constraints=frozenConstraints.get();
    }
    if ( !constraints )
    {
      paleo::workflow_detail::setError( error, constraintErr.isEmpty()
                           ? tr( "无法加载约束图层 %1" ).arg( constraintLayerId )
                           : constraintErr );
      return false;
    }
    runParams.insert( QStringLiteral( "CONSTRAINTS" ), QVariant::fromValue( constraints ) );
    parentPaths.append( constraints->source().section( QLatin1Char( '|' ), 0, 0 ) );
  }

  return runFactorAlgorithm(
      horizon, def.processingAlgId, runParams,
      [=, this](const QVariantMap &results, QString *error) mutable {
        const auto fingerprint = results.value("_derived_fingerprint")
                                     .value<DerivedFileFingerprint>();

        if (results.isEmpty()) {
          if (error && error->isEmpty())
            paleo::workflow_detail::setError(
                error, tr("单因素引擎未返回任何成果（计算失败或被取消）"));
          return false;
        }
        const QString outPath = paleo::workflow_detail::outputPathOf(results);
        if (outPath.isEmpty()) {
          paleo::workflow_detail::setError(error,
                                           tr("单因素生成未返回输出路径"));
          return false;
        }

        QVariantMap extra;
        extra.insert("mapping_product", true);
        extra.insert("layer_id", "product." + st.versionId);
        extra.insert(
            "manifest_layer_id",
            QStringLiteral( "factor.%1.%2" ).arg( factorResultHorizonKey( horizon, params ), factorId )); // C4：catalog 侧权威反链（清单 layerId）
        extra.insert("layer_type", "raster");
        extra.insert("title", tr("%1·%2").arg(def.title, factorResultHorizonKey( horizon, params )));
        extra.insert("group", "04_SingleFactor");
        extra.insert(QStringLiteral("factor_id"), factorId);
        extra.insert(QStringLiteral("field"), field);
        extra.insert(QStringLiteral("cell_size"), cellSize);
        extra.insert(QStringLiteral("constrained"), hasConstraints);
        // P1-A：引擎回执（paleo_constraint_idw 的 CONSTRAINT_RECEIPTS）→ 血缘
        // 逐条记实际消费/未用原因；"constrained" 只表示传了约束层，不代表被用。
        paleo::constraint_detail::insertConstraintReceiptExtras(results, extra);
        paleo::constraint_detail::insertSampleReceiptExtras(results, extra);
        extra.insert(QStringLiteral("horizon"), factorResultHorizonKey( horizon, params ));
        extra.insert(QStringLiteral("kind"),
                     QStringLiteral("single_factor_raster"));
        parentPaths.append(
            constraintSnapshotPath(factorConstraintHorizonKey(horizon, params))); // L-01：typed 通道替代动态属性
        QStringList parentIds = registrar.parentVersionIdsFor(parentPaths);
        parentIds.append(params.value("parentVersionIds").toStringList());
        parentIds.removeDuplicates();
        if (auto *catalog = PaleoWorkflowDerivedCatalog(this))
          for (const auto &id : parentIds)
            if (catalog->versionById(id).extra.value("mock").toBool())
              extra.insert("mock", true);
        insertStrategyId(
            params,
            extra); // 方向67：策略包 id 进血缘（旧约束 IDW = 词表 "idw"）
        // algo-atom P1：constraint_idw 经统一 publishArtifacts（等价 commitExternal）
        const AlgorithmRunResult runResult =
            paleo::runResultFromProcessingOutput( results );
        QString commitErr;
        if ( !paleo::publishArtifacts(
                 registrar, st, runResult, parentIds, def.processingAlgId, extra,
                 &commitErr,
                 fingerprint.sha256.isEmpty() ? nullptr : &fingerprint ) )
        {
          paleo::workflow_detail::setError( error, commitErr );
          return false;
        }
        // P3/W6：受管版本已提交——立即核验权威证据绑定并持久化未完成步骤。
        finalizeFactorEvidence( st.versionId, params );

        // 色带样式落盘
        // <projectDir>/styles/factor_<factorId>.qml（best-effort）与
        // 声明/盖章/通知收尾见 declareFactorResult（三引擎共用）。
        return declareFactorResult(layers, factorResultHorizonKey( horizon, params ), factorId, def, outPath,
                                   registrar.projectDir(), st.assetId, error);
      },
      error);
}

bool ConstraintWorkflow::generateIsopachFactor( const QString &horizon, const QString &factorId,
                                                const SingleFactorDefinition &def,
                                                const QVariantMap &params, QString *error )
{
  QgisProcessingService *proc = m_proc.data();
  QgisLayerService *layers = m_layers.data();
  if ( !proc || !layers )
  {
    paleo::workflow_detail::setError( error, tr( "constraint workflow is not bound to services" ) );
    return false;
  }

  // 等厚引擎的输入是两个已声明的构造面栅格（页面 topLayerId/baseLayerId）。
  const QString topId = params.value( QStringLiteral( "topLayerId" ),
                                      def.defaultParams.value( QStringLiteral( "topLayerId" ) ) )
                            .toString();
  const QString baseId = params.value( QStringLiteral( "baseLayerId" ),
                                       def.defaultParams.value( QStringLiteral( "baseLayerId" ) ) )
                             .toString();
  if ( topId.isEmpty() || baseId.isEmpty() )
  {
    paleo::workflow_detail::setError( error, tr( "等厚引擎需要顶/底构造面图层（topLayerId/baseLayerId）" ) );
    return false;
  }

  QgsMapLayer *top = layers->instantiate( topId, error );
  if ( !top )
    return false;
  QgsMapLayer *base = layers->instantiate( baseId, error );
  if ( !base )
    return false;
  const auto isRaster = []( QgsMapLayer *l ) {
    return l->type() == Qgis::LayerType::Raster;
  };
  if ( !isRaster( top ) || !isRaster( base ) )
  {
    paleo::workflow_detail::setError( error, tr( "顶/底输入必须是栅格图层：%1 / %2" ).arg( topId, baseId ) );
    return false;
  }

  QString regErr;
  DerivedAssetRegistrar registrar = paleo::workflow_detail::derivedRegistrarOf( this, &regErr );
  if ( !registrar.isBound() )
  {
    paleo::workflow_detail::setError( error, regErr );
    return false;
  }
  const DerivedStaging st = registrar.stage(
      QStringLiteral( "single_factor_raster" ), tr( "%1·%2" ).arg( def.title, factorResultHorizonKey( horizon, params ) ),
      QStringLiteral( "FACTOR_%1_%2.tif" ).arg( factorId, factorResultHorizonKey( horizon, params ) ), &regErr );
  if ( !st.isValid() )
  {
    paleo::workflow_detail::setError( error, regErr );
    return false;
  }

  QVariantMap runParams;
  runParams.insert( QStringLiteral( "INPUT_TOP" ), QVariant::fromValue( top ) );
  runParams.insert( QStringLiteral( "INPUT_BASE" ), QVariant::fromValue( base ) );
  runParams.insert( QStringLiteral( "LOCAL_GRID_WKT" ), DataCatalog::localGridCrsWkt() );
  // 倒置层序（底高于顶）多为重叠/误拾取——默认折 nodata（注册表默认同值）。
  runParams.insert( QStringLiteral( "NEGATIVE_TO_NODATA" ),
                    params.value( QStringLiteral( "negativeToNodata" ),
                                  def.defaultParams.value( QStringLiteral( "negativeToNodata" ), true ) ) );
  runParams.insert( QStringLiteral( "OUTPUT" ), st.absolutePath );

  const QStringList parentPaths{top->source().section(QLatin1Char('|'), 0, 0),
                                base->source().section(QLatin1Char('|'), 0, 0)};
  return runFactorAlgorithm(
      horizon, def.processingAlgId, runParams,
      [=, this](const QVariantMap &results, QString *error) mutable {
        const auto fingerprint = results.value("_derived_fingerprint")
                                     .value<DerivedFileFingerprint>();

        // #415 同族：空成果必须带原因返回（引擎失败未设 error 时任务面会
        // 看起来像成功）。
        if (results.isEmpty()) {
          if (error && error->isEmpty())
            paleo::workflow_detail::setError(
                error, tr("等厚因子引擎未返回任何成果（计算失败或被取消）"));
          return false;
        }
        const QString outPath = paleo::workflow_detail::outputPathOf(results);
        if (outPath.isEmpty()) {
          paleo::workflow_detail::setError(error, tr("等厚生成未返回输出路径"));
          return false;
        }

        QVariantMap extra;
        extra.insert(QStringLiteral("factor_id"), factorId);
        extra.insert(QStringLiteral("engine"), def.processingAlgId);
        extra.insert(QStringLiteral("top_layer_id"), topId);
        extra.insert(QStringLiteral("base_layer_id"), baseId);
        extra.insert(QStringLiteral("horizon"), factorResultHorizonKey( horizon, params ));
        extra.insert(QStringLiteral("kind"), QStringLiteral("single_factor_raster"));
        extra.insert(QStringLiteral("manifest_layer_id"),
                     QStringLiteral("factor.%1.%2").arg(factorResultHorizonKey(horizon, params), factorId));
        insertStrategyId(params, extra); // #1088：unitSelection 等进版本 extra，证据可重试
        // algo-atom P1-extend：isopach 经 publishArtifacts
        const AlgorithmRunResult runResult =
            paleo::runResultFromProcessingOutput( results );
        QString commitErr;
        if ( !paleo::publishArtifacts(
                 registrar, st, runResult, registrar.parentVersionIdsFor( parentPaths ),
                 def.processingAlgId, extra, &commitErr,
                 fingerprint.sha256.isEmpty() ? nullptr : &fingerprint ) )
        {
          paleo::workflow_detail::setError( error, commitErr );
          return false;
        }
        // P3/W6：受管版本已提交——立即核验权威证据绑定并持久化未完成步骤。
        finalizeFactorEvidence( st.versionId, params );

        return declareFactorResult(layers, factorResultHorizonKey( horizon, params ), factorId, def, outPath,
                                   registrar.projectDir(), st.assetId, error);
      },
      error);
}

bool ConstraintWorkflow::generateDistanceFactor( const QString &horizon, const QString &factorId,
                                                 const SingleFactorDefinition &def,
                                                 const QVariantMap &params, QString *error )
{
  QgisProcessingService *proc = m_proc.data();
  QgisLayerService *layers = m_layers.data();
  if ( !proc || !layers )
  {
    paleo::workflow_detail::setError( error, tr( "constraint workflow is not bound to services" ) );
    return false;
  }

  // 引擎按冻结契约 id 解析；注册面缺失 → 显式拒绝（不静默降级 IDW）。
  if ( !proc->algorithmIds().contains( def.processingAlgId ) )
  {
    paleo::workflow_detail::setError( error, tr( "单因素 %1 的引擎 %2 尚未注册（参数契约已冻结；"
                         "见 docs/progress/mapping.md）" )
                         .arg( factorId, def.processingAlgId ) );
    return false;
  }

  const double cellSize = params.value( QStringLiteral( "cellSize" ),
                                        def.defaultParams.value( QStringLiteral( "cellSize" ), 1.0 ) )
                              .toDouble();
  if ( !( cellSize > 0.0 ) )
  {
    paleo::workflow_detail::setError( error, tr( "像元大小必须是正数" ) );
    return false;
  }

  const QString overridePoints = params.value( QStringLiteral( "pointsLayerId" ) ).toString();
  const QString pointsId = overridePoints.isEmpty()
                               ? wellsLayerIdFor( layers, factorConstraintHorizonKey( horizon, params ) )
                               : overridePoints;
  if ( pointsId.isEmpty() )
  {
    paleo::workflow_detail::setError( error, tr( "层位 %1 没有井点图层" ).arg( horizon ) );
    return false;
  }
  QgsMapLayer *points = layers->instantiate( pointsId, error );
  if ( !points )
    return false;

  QString regErr;
  DerivedAssetRegistrar registrar = paleo::workflow_detail::derivedRegistrarOf( this, &regErr );
  if ( !registrar.isBound() )
  {
    paleo::workflow_detail::setError( error, regErr );
    return false;
  }
  const DerivedStaging st = registrar.stage(
      QStringLiteral( "single_factor_raster" ), tr( "%1·%2" ).arg( def.title, factorResultHorizonKey( horizon, params ) ),
      QStringLiteral( "FACTOR_%1_%2.tif" ).arg( factorId, factorResultHorizonKey( horizon, params ) ), &regErr );
  if ( !st.isValid() )
  {
    paleo::workflow_detail::setError( error, regErr );
    return false;
  }
  QStringList parentPaths{ points->source().section( QLatin1Char( '|' ), 0, 0 ) };

  QVariantMap runParams;
  runParams.insert( QStringLiteral( "INPUT" ), QVariant::fromValue( points ) );
  runParams.insert( QStringLiteral( "CELL_SIZE" ), cellSize );
  runParams.insert( QStringLiteral( "LOCAL_GRID_WKT" ), DataCatalog::localGridCrsWkt() );
  runParams.insert( QStringLiteral( "OUTPUT" ), st.absolutePath );

  // 约束图层随行（绕障语义在算法侧按 type 分拣：仅 break_line 阻断）。
  QVector<LayerDeclaration> declared;
  QString manifestErr;
  if ( !layers->tryDeclared( &declared, &manifestErr ) )
  {
    paleo::workflow_detail::setError( error, manifestErr.isEmpty() ? tr( "无法读取图层清单" ) : manifestErr );
    return false;
  }
  const QString constraintLayerId = QStringLiteral( "constraints.%1" ).arg( factorConstraintHorizonKey( horizon, params ) );
  const bool hasConstraints = std::any_of(
      declared.cbegin(), declared.cend(),
      [&constraintLayerId]( const LayerDeclaration &d ) { return d.layerId == constraintLayerId; } );
  if ( hasConstraints )
  {
    QString constraintErr;
    QgsMapLayer *constraints = layers->instantiate( constraintLayerId, &constraintErr );
    if ( !constraints )
    {
      paleo::workflow_detail::setError( error, constraintErr.isEmpty()
                           ? tr( "无法加载约束图层 %1" ).arg( constraintLayerId )
                           : constraintErr );
      return false;
    }
    runParams.insert( QStringLiteral( "CONSTRAINTS" ), QVariant::fromValue( constraints ) );
    parentPaths.append( constraints->source().section( QLatin1Char( '|' ), 0, 0 ) );
  }

  return runFactorAlgorithm(
      horizon, def.processingAlgId, runParams,
      [=, this](const QVariantMap &results, QString *error) mutable {
        const auto fingerprint = results.value("_derived_fingerprint")
                                     .value<DerivedFileFingerprint>();

        if (results.isEmpty()) {
          if (error && error->isEmpty())
            paleo::workflow_detail::setError(
                error, tr("距离因子引擎未返回任何成果（计算失败或被取消）"));
          return false;
        }
        const QString outPath = paleo::workflow_detail::outputPathOf(results);
        if (outPath.isEmpty()) {
          paleo::workflow_detail::setError(error,
                                           tr("单因素生成未返回输出路径"));
          return false;
        }

        QVariantMap extra;
        extra.insert(QStringLiteral("factor_id"), factorId);
        extra.insert(QStringLiteral("engine"), def.processingAlgId);
        extra.insert(QStringLiteral("cell_size"), cellSize);
        extra.insert(QStringLiteral("constrained"), hasConstraints);
        // P2：距离变换引擎回执 → 血缘（display_only/停用打断线不隔断，逐条留因）。
        paleo::constraint_detail::insertConstraintReceiptExtras(results, extra);
        extra.insert(QStringLiteral("horizon"), factorResultHorizonKey( horizon, params ));
        extra.insert(QStringLiteral("kind"),
                     QStringLiteral("single_factor_raster"));
        extra.insert(
            QStringLiteral("manifest_layer_id"),
            QStringLiteral("factor.%1.%2").arg(factorResultHorizonKey(horizon, params), factorId)); // C4 反链
        extra.insert(QStringLiteral("points_layer_id"), pointsId);
        insertStrategyId(params, extra); // #1088：unitSelection 等进版本 extra，证据可重试
        // algo-atom P1-extend：distance_transform 经 publishArtifacts
        const AlgorithmRunResult runResult =
            paleo::runResultFromProcessingOutput( results );
        QString commitErr;
        if ( !paleo::publishArtifacts(
                 registrar, st, runResult, registrar.parentVersionIdsFor( parentPaths ),
                 def.processingAlgId, extra, &commitErr,
                 fingerprint.sha256.isEmpty() ? nullptr : &fingerprint ) )
        {
          paleo::workflow_detail::setError( error, commitErr );
          return false;
        }
        // P3/W6：受管版本已提交——立即核验权威证据绑定并持久化未完成步骤。
        finalizeFactorEvidence( st.versionId, params );

        // 色带样式落盘（welldist 绿→灰预设已备；best-effort）与收尾同 IDW 路径
        // （declareFactorResult，三引擎共用）。
        return declareFactorResult(layers, factorResultHorizonKey( horizon, params ), factorId, def, outPath,
                                   registrar.projectDir(), st.assetId, error);
      },
      error);
}

// ---- WS-C：structural_idw（上游 Drawing structural_idw 移植）----
// 同步三段式（准备/计算/发布在同一函数内）；旁路约定同 local_direction_idw
//（.qc.json 参数指纹 + sha256 入 extra），另落 .structural.json 与
// samples.<层位>.<因素> 参与井点点图层。

namespace
{
  // 参与井点（非控制点）写成 GPKG 点图层；fields 契约：well_id / factor_value。
  bool writeStructuralSamples( const QString &path, const QVariantList &wells,
                               const QgsCoordinateReferenceSystem &crs, QString *error )
  {
    QgsVectorLayer layer( QStringLiteral( "Point" ), QStringLiteral( "samples" ),
                          QStringLiteral( "memory" ) );
    if ( !layer.isValid() )
    {
      paleo::workflow_detail::setError( error, QObject::tr( "参与井点图层无法创建" ) );
      return false;
    }
    layer.setCrs( crs );
    layer.startEditing();
    if ( !layer.addAttribute( QgsField( QStringLiteral( "well_id" ), QMetaType::Type::QString ) )
         || !layer.addAttribute( QgsField( QStringLiteral( "factor_value" ), QMetaType::Type::Double ) ) )
    {
      paleo::workflow_detail::setError( error, QObject::tr( "参与井点字段创建失败" ) );
      return false;
    }
    layer.updateFields();
    for ( const QVariant &v : wells )
    {
      const QVariantMap well = v.toMap();
      if ( well.value( QStringLiteral( "is_control_point" ) ).toBool() )
        continue;
      QgsFeature feature( layer.fields() );
      feature.setGeometry( QgsGeometry::fromPointXY(
          QgsPointXY( well.value( QStringLiteral( "x" ) ).toDouble(),
                      well.value( QStringLiteral( "y" ) ).toDouble() ) ) );
      feature.setAttribute( QStringLiteral( "well_id" ),
                            well.value( QStringLiteral( "well_id" ) ).toString() );
      feature.setAttribute( QStringLiteral( "factor_value" ),
                            well.value( QStringLiteral( "value" ) ).toDouble() );
      if ( !layer.addFeature( feature ) )
      {
        paleo::workflow_detail::setError( error, QObject::tr( "参与井点写入失败" ) );
        return false;
      }
    }
    if ( !layer.commitChanges() )
    {
      paleo::workflow_detail::setError( error, QObject::tr( "参与井点提交失败" ) );
      return false;
    }
    QgsVectorFileWriter::SaveVectorOptions options;
    options.driverName = QStringLiteral( "GPKG" );
    options.layerName = QStringLiteral( "samples" );
    options.fileEncoding = QStringLiteral( "UTF-8" );
    options.actionOnExistingFile = QgsVectorFileWriter::CreateOrOverwriteFile;
    const bool ok = QgsVectorFileWriter::writeAsVectorFormatV3(
                        &layer, path, QgsCoordinateTransformContext(), options, error )
                    == QgsVectorFileWriter::NoError;
    if ( !ok )
      QFile::remove( path ); // 失败可能留下不完整 GPKG，不得被 exists() 当成成功
    return ok;
  }
} // namespace

bool ConstraintWorkflow::generateStructuralFactor( const QString &horizon, const QString &factorId,
                                                   const SingleFactorDefinition &def,
                                                   const QVariantMap &params, QString *error )
{
  QgisProcessingService *proc = m_proc.data();
  QgisLayerService *layers = m_layers.data();
  if ( !proc || !layers )
  {
    paleo::workflow_detail::setError( error, tr( "constraint workflow is not bound to services" ) );
    return false;
  }
  const QString engineId = QStringLiteral( "paleo:paleo_structural_idw" );
  if ( !proc->algorithmIds().contains( engineId ) )
  {
    paleo::workflow_detail::setError( error, tr( "单因素 %1 的引擎 %2 尚未注册" ).arg( factorId, engineId ) );
    return false;
  }

  const QString overridePoints = params.value( QStringLiteral( "pointsLayerId" ) ).toString();
  const QString pointsId = overridePoints.isEmpty()
                               ? wellsLayerIdFor( layers, factorConstraintHorizonKey( horizon, params ) )
                               : overridePoints;
  if ( pointsId.isEmpty() )
  {
    paleo::workflow_detail::setError( error, tr( "层位 %1 没有井点图层" ).arg( horizon ) );
    return false;
  }
  const QString field = params.value( QStringLiteral( "field" ),
                                      def.defaultParams.value( QStringLiteral( "field" ) ) )
                            .toString();
  if ( field.isEmpty() )
  {
    paleo::workflow_detail::setError( error, tr( "插值字段为空" ) );
    return false;
  }
  // 上游 data_mode=current_layers 的边界是必选项；缺省即拒绝（不静默降级）。
  QString boundaryId = params.value( QStringLiteral( "boundaryLayerId" ) ).toString();
  if(boundaryId==QLatin1String("boundary.project_range")){
    boundaryId=ensureProjectBoundary(error);if(boundaryId.isEmpty())return false;
  }
  if ( boundaryId.isEmpty() )
  {
    paleo::workflow_detail::setError( error, tr( "请先选择成图边界图层" ) );
    return false;
  }
  if ( boundaryId.startsWith( QLatin1String( "constraints." ) ) )
  {
    const QString horizonName = boundaryId.mid( QStringLiteral( "constraints." ).size() );
    paleo::workflow_detail::setError(
        error, tr( "成图边界选中的是「%1 约束线」。约束线是方向线或打断线，不是成图边界面。"
                   "请改选测区范围，或用「导入…」加入面图层。" )
                   .arg( horizonName.isEmpty() ? boundaryId : horizonName ) );
    return false;
  }

  QgsMapLayer *points = layers->instantiate( pointsId, error );
  if ( !points )
    return false;
  QgsMapLayer *boundary = layers->instantiate( boundaryId, error );
  if ( !boundary )
    return false;
  // 面几何快速失败：点/空图层（如井点属性表）被选作边界时，算法深处才报
  // 「边界图层中没有有效 polygon」且不点名图层——入口处点名拒绝，错误可
  // 行动。线/混合几何交给算法按「闭合线可作边界」的原契约校验。
  if ( auto *boundaryVector = qobject_cast<QgsVectorLayer *>( boundary ) )
  {
    const QString label =
        boundaryVector->name().isEmpty() ? boundaryId : boundaryVector->name();
    if ( boundaryVector->geometryType() == Qgis::GeometryType::Point )
    {
      paleo::workflow_detail::setError(
          error, tr( "成图边界图层「%1」是点图层，不能作成图边界；"
                     "请在成图边界下拉中选择面图层（如测区范围）或导入测区边界" )
                     .arg( label ) );
      return false;
    }
    if ( boundaryVector->featureCount() == 0 )
    {
      paleo::workflow_detail::setError(
          error, tr( "成图边界图层「%1」没有要素；请选择或导入含面要素的边界图层" )
                     .arg( label ) );
      return false;
    }
  }
  QgsMapLayer *interpArea = nullptr;
  const QString interpId = params.value( QStringLiteral( "interpolationAreaLayerId" ) ).toString();
  if ( !interpId.isEmpty() )
  {
    interpArea = layers->instantiate( interpId, error );
    if ( !interpArea )
      return false;
  }

  QVector<LayerDeclaration> declared;
  QString manifestErr;
  if ( !layers->tryDeclared( &declared, &manifestErr ) )
  {
    paleo::workflow_detail::setError( error, manifestErr.isEmpty() ? tr( "无法读取图层清单" ) : manifestErr );
    return false;
  }
  const QString constraintLayerId = QStringLiteral( "constraints.%1" ).arg( factorConstraintHorizonKey( horizon, params ) );
  const bool hasConstraints = std::any_of(
      declared.cbegin(), declared.cend(),
      [&constraintLayerId]( const LayerDeclaration &d ) { return d.layerId == constraintLayerId; } );

  QStringList parentPaths{ points->source().section( QLatin1Char( '|' ), 0, 0 ),
                           boundary->source().section( QLatin1Char( '|' ), 0, 0 ) };
  if ( interpArea )
    parentPaths << interpArea->source().section( QLatin1Char( '|' ), 0, 0 );

  std::unique_ptr<QgsVectorLayer> frozenConstraints;
  QgsMapLayer *constraints = nullptr;
  if ( hasConstraints )
  {
    QString constraintErr;
    constraints = layers->instantiate( constraintLayerId, &constraintErr );
    // L-01：typed 通道替代动态属性（ARCH-02/06 家族）。
    const QString frozenPath = constraintSnapshotPath( factorConstraintHorizonKey( horizon, params ) );
    if ( !frozenPath.isEmpty() )
    {
      frozenConstraints = std::make_unique<QgsVectorLayer>(
          frozenPath + QStringLiteral( "|layername=features" ),
          QStringLiteral( "constraints" ), QStringLiteral( "ogr" ) );
      if ( !frozenConstraints->isValid() )
      {
        paleo::workflow_detail::setError( error, tr( "约束快照无法读取" ) );
        return false;
      }
      constraints = frozenConstraints.get();
      parentPaths << frozenPath;
    }
    if ( !constraints )
    {
      paleo::workflow_detail::setError( error, constraintErr.isEmpty()
                           ? tr( "无法加载约束图层 %1" ).arg( constraintLayerId )
                           : constraintErr );
      return false;
    }
    parentPaths << constraints->source().section( QLatin1Char( '|' ), 0, 0 );
  }

  QString regErr;
  DerivedAssetRegistrar registrar = paleo::workflow_detail::derivedRegistrarOf( this, &regErr );
  if ( !registrar.isBound() )
  {
    paleo::workflow_detail::setError( error, regErr );
    return false;
  }
  const DerivedStaging st = registrar.stage(
      QStringLiteral( "single_factor_raster" ), tr( "%1·%2" ).arg( def.title, factorResultHorizonKey( horizon, params ) ),
      QStringLiteral( "FACTOR_%1_%2.tif" ).arg( factorId, factorResultHorizonKey( horizon, params ) ), &regErr );
  if ( !st.isValid() )
  {
    paleo::workflow_detail::setError( error, regErr );
    return false;
  }

  QVariantMap runParams;
  runParams.insert( QStringLiteral( "WELLS" ), QVariant::fromValue( points ) );
  runParams.insert( QStringLiteral( "WELL_ID_FIELD" ),
                    params.value( QStringLiteral( "wellIdField" ), QStringLiteral( "well_id" ) ) );
  runParams.insert( QStringLiteral( "VALUE_FIELD" ), field );
  runParams.insert( QStringLiteral( "FACTOR_NAME" ),
                    params.value( QStringLiteral( "factorName" ), def.factorId ) );
  runParams.insert( QStringLiteral( "FACTOR_MODE" ),
                    params.value( QStringLiteral( "factorMode" ), QStringLiteral( "direct" ) ) );
  if ( params.contains( QStringLiteral( "numeratorField" ) ) )
    runParams.insert( QStringLiteral( "NUMERATOR_FIELD" ), params.value( QStringLiteral( "numeratorField" ) ) );
  if ( params.contains( QStringLiteral( "denominatorField" ) ) )
    runParams.insert( QStringLiteral( "DENOMINATOR_FIELD" ), params.value( QStringLiteral( "denominatorField" ) ) );
  runParams.insert( QStringLiteral( "VALUE_RANGE" ),
                    params.value(QStringLiteral("valueRange"), def.defaultParams.value(QStringLiteral("valueRange"), QStringLiteral("data"))) );
  runParams.insert( QStringLiteral( "BOUNDARY" ), QVariant::fromValue( boundary ) );
  if ( interpArea )
    runParams.insert( QStringLiteral( "INTERPOLATION_AREA" ), QVariant::fromValue( interpArea ) );
  if ( constraints )
    runParams.insert( QStringLiteral( "CONSTRAINTS" ), QVariant::fromValue( constraints ) );
  runParams.insert( QStringLiteral( "GRID_RESOLUTION" ),
                    params.value( QStringLiteral( "gridResolution" ),
                                  def.defaultParams.value( QStringLiteral( "gridResolution" ), 339 ) ) );
  runParams.insert( QStringLiteral( "POWER" ), params.value( QStringLiteral( "power" ), 2.0 ) );
  runParams.insert( QStringLiteral( "MIN_POINTS" ), params.value( QStringLiteral( "minPoints" ), 3 ) );
  runParams.insert( QStringLiteral( "MAX_POINTS" ), params.value( QStringLiteral( "maxPoints" ), 12 ) );
  runParams.insert( QStringLiteral( "SEARCH_RADIUS" ), params.value( QStringLiteral( "searchRadius" ), 0.0 ) );
  runParams.insert( QStringLiteral( "EXTEND_TO_BOUNDARY" ),
                    params.value( QStringLiteral( "extendToBoundary" ), true ) );
  runParams.insert( QStringLiteral( "INCLUDE_BOUNDARY_NODES" ), params.value("boundaryLayerId")=="boundary.project_range" && params.value("coverage")=="domain_extrapolation" );
  runParams.insert( QStringLiteral( "ENABLE_BARRIERS" ),
                    params.value( QStringLiteral( "enableBarriers" ), true ) );
  runParams.insert( QStringLiteral( "ENABLE_DIRECTIONS" ),
                    params.value( QStringLiteral( "enableDirections" ), true ) );
  runParams.insert( QStringLiteral( "INTERPRETIVE_STRENGTH" ),
                    params.value( QStringLiteral( "interpretiveStrength" ), 0.35 ) );
  runParams.insert( QStringLiteral( "BARRIER_BUFFER" ),
                    params.value( QStringLiteral( "barrierBuffer" ), 150.0 ) );
  runParams.insert( QStringLiteral( "BARRIER_BUFFER_AUTO" ),
                    params.value( QStringLiteral( "barrierBufferAuto" ), false ) );
  runParams.insert( QStringLiteral( "BARRIER_SHAPE_RADIUS" ),
                    params.value( QStringLiteral( "barrierShapeRadius" ), 0.0 ) );
  runParams.insert( QStringLiteral( "BARRIER_SHAPE_STRENGTH" ),
                    params.value( QStringLiteral( "barrierShapeStrength" ), 1.0 ) );
  runParams.insert( QStringLiteral( "BARRIER_EXTEND" ),
                    params.value( QStringLiteral( "barrierExtend" ), true ) );
  runParams.insert( QStringLiteral( "BARRIER_EXTENSION_LIMIT" ),
                    params.value( QStringLiteral( "barrierExtensionLimit" ), -1.0 ) );
  runParams.insert( QStringLiteral( "CONTOUR_STOP_BUFFER" ),
                    params.value( QStringLiteral( "contourStopBuffer" ), -1.0 ) );
  runParams.insert( QStringLiteral( "CLUSTER" ),
                    params.value( QStringLiteral( "wellClusterLocality" ), true ) );
  runParams.insert( QStringLiteral( "LOCAL_GRID" ),
                    params.value( QStringLiteral( "localGrid" ), false ) );
  runParams.insert( QStringLiteral( "LOCAL_GRID_WKT" ), DataCatalog::localGridCrsWkt() );
  runParams.insert( QStringLiteral( "OUTPUT" ), st.absolutePath );

  const QString stagedQc = fileStem( st.absolutePath ) + QStringLiteral( ".qc.json" );
  const QString stagedStructural = fileStem( st.absolutePath ) + QStringLiteral( ".structural.json" );
  auto discard = [st, stagedQc, stagedStructural]() {
    removeIfPresent( st.absolutePath );
    removeIfPresent( stagedQc );
    removeIfPresent( stagedStructural );
  };

  const auto boundaryCrs = boundary->crs();
  return runFactorAlgorithm(
      horizon, engineId, runParams,
      [=, this](const QVariantMap &results, QString *error) mutable {
        const auto fingerprint = results.value("_derived_fingerprint")
                                     .value<DerivedFileFingerprint>();

        const QString outPath = paleo::workflow_detail::outputPathOf(results);
        if (results.isEmpty() || outPath.isEmpty() ||
            !QFile::exists(stagedQc) || !QFile::exists(stagedStructural)) {
          discard();
          if (results.isEmpty() || outPath.isEmpty()) {
            // proc->run 通常已填 error；同步分支失败时兜底原因，避免
            // jobCompleted(false) 无错误串（#415 同族）。
            if (error && error->isEmpty())
              paleo::workflow_detail::setError(
                  error, tr("结构化插值引擎未返回任何成果（计算失败或被取消）"));
            return false;
          }
          paleo::workflow_detail::setError(
              error, tr("结构化插值未生成旁路成果（qc/structural json）"));
          return false;
        }

        QString jsonErr;
        const QVariantMap qc = m_factorTasks
                                   ? results.value("_qc").toMap()
                                   : readJsonObject(stagedQc, &jsonErr);
        QVariantMap hashParams = qc.value(QStringLiteral("parameters")).toMap();
        if (hashParams.isEmpty()) {
          discard();
          paleo::workflow_detail::setError(
              error,
              jsonErr.isEmpty() ? tr("结构化成果缺少参数指纹输入") : jsonErr);
          return false;
        }
        QStringList parentIds = registrar.parentVersionIdsFor(parentPaths);
        parentIds.append(
            params.value(QStringLiteral("parentVersionIds")).toStringList());
        parentIds.removeDuplicates();
        parentIds.sort();
        QVariantList parentList;
        for (const QString &id : parentIds)
          parentList << id;
        hashParams.insert(QStringLiteral("horizon"), factorResultHorizonKey( horizon, params ));
        hashParams.insert(QStringLiteral("factor_id"), factorId);
        hashParams.insert(QStringLiteral("parent_version_ids"), parentList);
        const paleo::singlefactor::ParameterHash hash =
            paleo::singlefactor::parameterHash(hashParams);
        if (!hash.ok) {
          discard();
          paleo::workflow_detail::setError(error, hash.error.isEmpty()
                                                      ? tr("参数指纹计算失败")
                                                      : hash.error);
          return false;
        }
        QString shaErr;
        const QString qcSha =
            m_factorTasks ? results.value("_qc_sha").toString()
                          : DataCatalog::sha256FileHex(stagedQc, &shaErr);
        const QString structuralSha =
            m_factorTasks
                ? results.value("_structural_sha").toString()
                : DataCatalog::sha256FileHex(stagedStructural, &shaErr);
        if (qcSha.isEmpty() || structuralSha.isEmpty()) {
          discard();
          paleo::workflow_detail::setError(
              error,
              shaErr.isEmpty() ? tr("旁路文件 sha256 计算失败") : shaErr);
          return false;
        }

        const QDir projectDir(registrar.projectDir());
        const QVariantMap counts = qc.value(QStringLiteral("counts")).toMap();
        const QVariantMap fieldModel =
            qc.value(QStringLiteral("field_model")).toMap();
        QVariantMap extra;
        extra.insert(QStringLiteral("mapping_product"), true);
        extra.insert(QStringLiteral("layer_id"),
                     QStringLiteral("product.") + st.versionId);
        extra.insert(QStringLiteral("manifest_layer_id"),
                     QStringLiteral("factor.%1.%2").arg(factorResultHorizonKey(horizon, params), factorId));
        extra.insert(QStringLiteral("layer_type"), QStringLiteral("raster"));
        extra.insert(QStringLiteral("title"),
                     tr("%1·%2").arg(def.title, factorResultHorizonKey( horizon, params )));
        extra.insert(QStringLiteral("group"),
                     QStringLiteral("04_SingleFactor"));
        extra.insert(QStringLiteral("factor_id"), factorId);
        extra.insert(QStringLiteral("field"), field);
        extra.insert(QStringLiteral("method"),
                     QStringLiteral("structural_idw"));
        extra.insert(QStringLiteral("grid_resolution"),
                     runParams.value(QStringLiteral("GRID_RESOLUTION")));
        extra.insert(QStringLiteral("constrained"), hasConstraints);
        extra.insert(QStringLiteral("horizon"), factorResultHorizonKey( horizon, params ));
        extra.insert(QStringLiteral("kind"),
                     QStringLiteral("single_factor_raster"));
        extra.insert(QStringLiteral("value_source"),
                     QStringLiteral("analysis"));
        extra.insert(QStringLiteral("parameter_hash"), hash.sha256);
        extra.insert(QStringLiteral("provenance_schema_version"), 1);
        extra.insert(QStringLiteral("algorithm_id"), engineId);
        extra.insert(QStringLiteral("extent_source"),
                     qc.value(QStringLiteral("extent_source")));
        extra.insert(QStringLiteral("crs_mode"),
                     qc.value(QStringLiteral("crs_mode")));
        extra.insert(QStringLiteral("qc_path"),
                     projectDir.relativeFilePath(stagedQc));
        extra.insert(QStringLiteral("qc_sha256"), qcSha);
        extra.insert(QStringLiteral("structural_path"),
                     projectDir.relativeFilePath(stagedStructural));
        extra.insert(QStringLiteral("structural_sha256"), structuralSha);
        extra.insert(QStringLiteral("finite_cells"),
                     counts.value(QStringLiteral("finite")));
        extra.insert(QStringLiteral("nodata_cells"),
                     counts.value(QStringLiteral("nodata")));
        extra.insert(
            QStringLiteral("direction_coverage_percent"),
            fieldModel.value(QStringLiteral("direction_coverage_percent")));
        extra.insert(QStringLiteral("barrier_buffer_distance"),
                     qc.value(QStringLiteral("barrier_buffer_distance")));
        extra.insert(QStringLiteral("contour_stop_buffer_distance"),
                     qc.value(QStringLiteral("contour_stop_buffer_distance")));
        // P3 任务G：结构面引擎回执（QC constraint_receipts）进血缘——此前只记
        // constrained（是否传了约束层），看不到哪条约束实际参与。
        paleo::constraint_detail::insertQcConstraintReceiptExtras(qc, extra);
        inheritMockFlag(PaleoWorkflowDerivedCatalog(this), parentIds, extra);
        insertStrategyId(
            params, extra); // 方向67：策略包 id 进血缘（structural_idw 词表项）
        // algo-atom P1-extend：structural_idw 经 publishArtifacts
        const AlgorithmRunResult runResult =
            paleo::runResultFromProcessingOutput( results );
        QString commitErr;
        if ( !paleo::publishArtifacts(
                 registrar, st, runResult, parentIds, engineId, extra, &commitErr,
                 fingerprint.sha256.isEmpty() ? nullptr : &fingerprint ) )
        {
          discard();
          paleo::workflow_detail::setError( error, commitErr );
          return false;
        }
        // P3/W6：受管版本已提交——立即核验权威证据绑定并持久化未完成步骤。
        finalizeFactorEvidence( st.versionId, params );

        // 参与井点（非控制点）→ samples.<层位>.<因素>
        // 点图层（样式在后续工作流）。
        const QVariantList wells = qc.value(QStringLiteral("wells")).toList();
        if (!wells.isEmpty()) {
          const QString samplesPath =
              fileStem(st.absolutePath) + QStringLiteral(".samples.gpkg");
          QString samplesErr;
          bool samplesReady = false;
          if (m_factorTasks) {
            samplesReady = results.value(QStringLiteral("_structural_samples_ok")).toBool();
            if (!samplesReady)
              samplesErr = results.value(QStringLiteral("_structural_samples_error")).toString();
          } else {
            samplesReady = writeStructuralSamples(samplesPath, wells, boundaryCrs, &samplesErr);
          }
          // #1018：sidecar 写失败进入结果错误，不能只警告后继续宣称因素成功。
          if (!samplesReady) {
            paleo::workflow_detail::setError(
                error, samplesErr.isEmpty() ? tr("参与井点写入失败") : samplesErr);
            return false;
          }
          if (QFile::exists(samplesPath)) {
            LayerDeclaration sdecl;
            sdecl.layerId = QStringLiteral("samples.%1.%2")
                                 .arg( factorResultHorizonKey( horizon, params ), factorId );
            sdecl.horizon = factorResultHorizonKey( horizon, params );
            sdecl.type = QStringLiteral("vector");
            sdecl.source = samplesPath + QStringLiteral("|layername=samples");
            sdecl.group = QStringLiteral("04_SingleFactor");
            sdecl.title = tr("参与井点");
            layers->declare(sdecl); // best-effort：井点层失败不打断因素成果
          }
        }

        return declareFactorResult(layers, factorResultHorizonKey( horizon, params ), factorId, def,
                                   st.absolutePath, registrar.projectDir(),
                                   st.assetId, error);
      },
      error);
}

bool ConstraintWorkflow::generateSurferIdwFactor( const QString &horizon, const QString &factorId,
                                                  const SingleFactorDefinition &def,
                                                  const QVariantMap &params, QString *error )
{
  Q_UNUSED( def );
  LocalDirectionJob job;
  if ( !prepareLocalDirectionJob( horizon, factorId, params, &job, error,
                                  QStringLiteral( "paleo:paleo_surfer_idw" ) ) )
    return false;
  if (m_factorTasks) {
    auto shared = std::make_shared<LocalDirectionJob>(job);
    return runFactorWork(
        tr("%1 单因素计算").arg(horizon),
        // review L3（同 PW-031 / 本文件 1329 行口径）：不捕获裸 m_proc.data()。
        // 生命周期保证来自 AppContext::drainTasks（拆除前排空任务池）；QPointer
        // 只是兜底——服务已拆则 computeLocalDirectionJobWithService 入口判空报错，
        // 而不是悬垂调用。注意 QPointer 的读/写并非线程安全：worker 里只读这一次
        // 快照，主线程的拆装仍靠 drainTasks 的先后次序保证，不靠指针本身（#770）。
        [procGuard = QPointer<QgisProcessingService>(m_proc), shared](
            const FactorWorkCancelFn &cancelled, const FactorWorkProgressFn &progress) {
          const bool ok = computeLocalDirectionJobWithService(
              procGuard.data(), shared.get(), cancelled,
              [progress](double p) {
                if (progress)
                  progress(qBound(0, qRound(p), 95), QStringLiteral("build"));
              });
          return ok ? QString() : shared->error;
        },
        [this, shared](QString *error) {
          return publishLocalDirectionJob(*shared, error);
        },
        [shared] {
          // #481 P2-1：目录名前缀判定（discardTempTree），不用
          // contains("paleo-sf-") 子串匹配（会误删用户目录）。
          discardTempTree(shared->outputPath);
          if (shared->catalogPublished)
            return; // 已入库（只读在册）：删除即悬垂版本——临时树已由
                    // publish 内 discardTemp 收尾，这里不再动 staging。
          if (shared->staging.isValid()) {
            const auto path = shared->staging.absolutePath;
            for (const auto &file :
                 QStringList{path, fileStem(path) + ".qc.json",
                             fileStem(path) + ".support.tif"})
              QFile::remove(file);
          }
        },
        error, QStringLiteral( "paleo:paleo_surfer_idw" ) );
  }
  if ( !computeLocalDirectionJob( &job ) )
  {
    paleo::workflow_detail::setError( error, job.error );
    return false;
  }
  return publishLocalDirectionJob( job, error );
}

// 证据未确认不发 factorGenerated。已提交版本与 evidence_pending 保留。
// legacy 无冻结单元不拦。声明失败同样不发成功信号。
void ConstraintWorkflow::finalizeFactorEvidence( const QString &versionId, const QVariantMap &params )
{
  setProperty( "factorEvidenceBlocked", QString() );
  const auto unit = paleo::strat::fromMap( params.value( QStringLiteral( "unitSelection" ) ).toMap() );
  if ( versionId.isEmpty() || !unit.isValid() )
    return;
  const auto result = paleo::factor_evidence::publishMappingEvidence(
      catalog(), projectDir(), versionId, unit, QStringLiteral( "single_factor" ), versionId );
  if ( result.evidenceConfirmed )
    return;
  setProperty( "factorEvidenceBlocked", result.pendingReason );
  emit factorEvidencePending( versionId, result.pendingReason );
}

// P3/W7：按持久化工作清单定向补确认（幂等；不重算、不建新版本）。
int ConstraintWorkflow::retryPendingFactorEvidence( QString *error )
{
  return paleo::factor_evidence::retryPendingEvidence( catalog(), projectDir(), error );
}

bool ConstraintWorkflow::declareFactorResult( QgisLayerService *layers,
                                              const QString &horizon, const QString &factorId,
                                              const SingleFactorDefinition &def,
                                              const QString &outPath, const QString &projectDir,
                                              const QString &assetId, QString *error )
{
  QString versionedStyle;
  if ( !projectDir.isEmpty() )
  {
    QString styleErr; // 降级不打断生成链
    versionedStyle = FactorStyleWriter::writeVersionedStyleQml(
        factorId, outPath, QDir( projectDir ).filePath( QStringLiteral( "styles" ) ), &styleErr );
  }

  LayerDeclaration decl;
  // P3：horizon 实参一律为冻结分析键（factorResultHorizonKey=layerToken；
  // legacy 工程无方案时回落界面名），全部调用方已在发布尾部统一换算。
  decl.layerId = QStringLiteral( "factor.%1.%2" ).arg( horizon, factorId );
  decl.horizon = horizon;
  decl.type = QStringLiteral( "raster" );
  decl.source = outPath;
  decl.group = QStringLiteral( "04_SingleFactor" );
  // P4：本版本色带（写失败时退回共用预设引用）。
  decl.styleRef = versionedStyle.isEmpty() ? def.styleRef : QFileInfo( versionedStyle ).completeBaseName();
  decl.title = tr( "%1·%2" ).arg( def.title, horizon );
  const QString blocked = property( "factorEvidenceBlocked" ).toString();
  setProperty( "factorEvidenceBlocked", QString() );
  if ( !blocked.isEmpty() ) { paleo::workflow_detail::setError( error, blocked ); return false; }
  // 新成果路径即使字节与旧栅格相同，也已经换了图层源。先抬代次，再改声明。
  ++m_publishGeneration;
  if ( !layers->declare( decl, error ) )
    return false;

  paleo::workflow_detail::stampLayerAssetLink( layers, decl.layerId, assetId ); // C4：已实例化层补盖资产关联
  emit factorGenerated( horizon, factorId, decl.layerId );
  return true;
}

bool ConstraintWorkflow::factorBusy() const {
  return m_factorJobTask && m_factorJobTask->running();
}
// #480 P3-2（双栈并存备忘）：这是生产侧异步栈（generateFactor/
// generateContours 等直接走这里）；另有「统一异步面」startConstraintJob
//（constraintfactorjobs.cpp，生产零调用、测试锁定语义）。两栈守卫口径
//（代次/指纹/清理）需同步演进，改本侧先对照彼侧。
bool ConstraintWorkflow::runFactorWork(
    const QString &title, FactorWorkComputeFn compute,
    std::function<bool(QString *)> publish, std::function<void()> cleanup,
    QString *error, const QString &algorithmId ) {
  // 第一阶段仍接旧 beginExternal/proxy 栈：这里只把新 cancel/progress 契约
  // 适配成任务对象调用；后续增量替换底层调度，不改调用点。
  const auto taskCompute = [compute](PaleoTask *task) -> QString {
    const FactorWorkCancelFn cancelled = [task] {
      return task && task->cancelRequested();
    };
    const FactorWorkProgressFn progress = [task](double percent, const QString &stage) {
      if (task)
        task->reportStage(stage, qBound(0, qRound(percent), 100));
    };
    return compute ? compute(cancelled, progress) : QString();
  };
  if (!m_factorTasks) {
    const auto err = taskCompute(nullptr);
    if (!err.isEmpty()) {
      if (cleanup)
        cleanup();
      paleo::workflow_detail::setError(error, err);
      return false;
    }
    // 同步路径没有 Pending 析构兜底——发布失败同样要收 staging（异步路径
    // 由 ~Pending 补，两径口径一致），否则未入库五件套滞留盘上。
    if (!publish(error)) {
      if (cleanup)
        cleanup();
      return false;
    }
    return true;
  }
  if (factorBusy()) {
    paleo::workflow_detail::setError(error, tr("已有单因素任务"));
    return false;
  }
  struct Pending {
    std::function<void()> cleanup;
    bool published = false;
    ~Pending() {
      if (!published && cleanup)
        cleanup();
    }
  };
  auto pending = std::make_shared<Pending>();
  pending->cleanup = std::move(cleanup);
  const auto catalog = m_catalog;
  const auto dir = m_projectDir;
  const auto generation = m_publishGeneration;
  // #480 P3-3：不再捕获 catalog mutationSeq——作业输入在提交时已冻结
  //（约束快照 + 输入版本不可变），排队/计算期间任意无关 catalog 写入
  //（导入、注册井、出版本…）此前都会在收尾闸门误取消长作业。真失效
  // 由代次（generation）/目录/catalog 指针/session 与各作业自己的输入
  // 指纹校验（如等值线 inputFingerprint.matches）把关。
  const auto session = m_factorTasks->session();
  QPointer<PaleoTask> task = m_factorTasks->beginExternal(title);
  m_factorJobTask = task;
  if ( !algorithmId.isEmpty() )
  {
    QVariantMap nav = task->navigationContext();
    nav.insert( QStringLiteral( "algorithm_id" ), algorithmId );
    task->setNavigationContext( nav );
  }
  emit factorJobStateChanged(true);
  connect(task, &PaleoTask::changed, this, [this, task] {
    if (task && task->running())
      emit factorJobProgress(task->percent(), task->stage());
  });
  // PW-009：worker 绝不触碰真实任务（QPointer 判空-再用跨线程不安全，主线程
  // 可能在两步之间删掉它）。worker 只拿一个由 shared_ptr 保活的代理任务；
  // 代理的进度/详情在主线程转发给真实任务，真实任务的取消/销毁转发给代理。
  std::shared_ptr<PaleoTask> proxy(PaleoTask::detachedProxy(title),
                                   [](PaleoTask *t) { t->deleteLater(); });
  PaleoTask *proxyRaw = proxy.get();
  connect(proxyRaw, &PaleoTask::changed, task, [task, proxyRaw] {
    if (!task || !task->running())
      return;
    if (!proxyRaw->stage().isEmpty())
      task->reportStage(proxyRaw->stage(), proxyRaw->stagePercent());
    if (!proxyRaw->detailText().isEmpty() && proxyRaw->detailText() != task->detailText())
      task->reportDetail(proxyRaw->detailText());
  });
  connect(task, &PaleoTask::cancelAsked, proxyRaw, [proxyRaw] { proxyRaw->requestCancel(); });
  connect(task, &QObject::destroyed, proxyRaw, [proxyRaw] { proxyRaw->requestCancel(); });
  auto *watcher = new QFutureWatcher<QString>(this);
  connect(task, &PaleoTask::cancelAsked, watcher,
          [watcher] { watcher->future().cancel(); });
  connect(watcher, &QObject::destroyed, task, [task, pending] {
    if (task && task->running()) {
      task->requestCancel();
      task->finishExternal();
    }
  });
  connect(watcher, &QFutureWatcherBase::finished, this,
          [this, watcher, task, catalog, dir, generation, session,
           publish, pending] {
            QString error;
            if (!task || task->cancelRequested() ||
                watcher->future().isCanceled()) {
              if (task)
                task->requestCancel();
            } else if (catalog != m_catalog || dir != m_projectDir ||
                       generation != m_publishGeneration ||
                       session != m_factorTasks->session()) {
              task->requestCancel();
            } else {
              QString computed;
              QString taken;
              if (!paleo::jobs::takeFutureResult(watcher->future(), &computed, &taken))
                error = taken;
              else
                error = computed;
              if (error.isEmpty()) {
                task->reportStage("publish", 98);
                pending->published = publish(&error);
              }
              if (!pending->published && error.isEmpty())
                error = tr("成果发布失败");
              if (!error.isEmpty())
                emit factorJobFailed(error);
            }
            if (pending->published)
              emit factorJobProgress(100, QStringLiteral("publish"));
            else if (task && task->cancelRequested())
              emit factorJobCancelled();
            if (task)
              task->finishExternal(error);
            emit factorJobStateChanged(false);
            // Disconnect destruction cancellation: terminal status is queued.
            disconnect(watcher, &QObject::destroyed, task, nullptr);
            watcher->deleteLater();
          });
  watcher->setFuture(QtConcurrent::run(paleo::tasks::pool(m_factorTasks),
                                       [proxy, taskCompute, pending] {
                                         if (proxy->cancelRequested())
                                           return QString();
                                         try {
                                           return taskCompute(proxy.get());
                                         } catch (const std::exception &e) {
                                           return QString::fromUtf8(e.what());
                                         } catch (...) {
                                           return QStringLiteral("计算异常");
                                         }
                                       }));
  return true;
}
bool ConstraintWorkflow::runFactorAlgorithm(
    const QString &horizon, const QString &engine, const QVariantMap &params,
    std::function<bool(const QVariantMap &, QString *)> publish,
    QString *error) {
  if (!m_factorTasks) {
    // algo-atom P2：同步路径经 ProcessingAlgorithmAdapter
    paleo::ProcessingAlgorithmAdapter adapter( m_proc.data() );
    const AlgorithmRunResult runResult = adapter.runById( engine, params, error );
    if ( !runResult.ok )
      return false;
    return publish( paleo::processingResultsFromRunResult( runResult ), error );
  }
  struct Source {
    QString key, uri, provider, type, crs;
    std::shared_ptr<QgsVectorLayerFeatureSource> features;
    Qgis::WkbType wkb;
    // PW-032：栅格在 worker 上按 URI 重读——提交时记下文件大小/mtime，
    // 计算前校验，输入在排队期间被改写则失败，不让成果与登记的输入版本错位。
    qint64 rasterSize = -1;
    qint64 rasterMtimeMs = -1;
  };
  std::vector<Source> sources;
  auto options = params;
  for (auto it = params.cbegin(); it != params.cend(); ++it) {
    // PW-032：多图层参数（QVariantList 内嵌 QgsMapLayer*）不能把主线程活图层
    // 直接交给 worker——此路径只快照顶层图层参数，嵌套的一律拒绝（改走同步路径
    // 或由调用方展开为独立参数），不留跨线程活对象。
    if (it.value().typeId() == QMetaType::QVariantList) {
      const QVariantList list = it.value().toList();
      for (const QVariant &v : list)
        if (v.value<QgsMapLayer *>()) {
          paleo::workflow_detail::setError(
              error, tr("参数 %1 含多图层输入，异步单因素路径不支持").arg(it.key()));
          return false;
        }
    }
    auto *layer = it.value().value<QgsMapLayer *>();
    if (!layer)
      continue;
    Source source{it.key(),
                  layer->source(),
                  layer->providerType(),
                  qobject_cast<QgsRasterLayer *>(layer) ? "raster" : "vector",
                  layer->crs().toWkt(),
                  {},
                  Qgis::WkbType::Unknown};
    if (auto *vector = qobject_cast<QgsVectorLayer *>(layer)) {
      source.features = std::make_shared<QgsVectorLayerFeatureSource>(vector);
      source.wkb = vector->wkbType();
    } else {
      const QFileInfo fi(source.uri);
      if (fi.exists()) {
        source.rasterSize = fi.size();
        source.rasterMtimeMs = fi.lastModified().toMSecsSinceEpoch();
      }
    }
    sources.push_back(std::move(source));
    options.remove(it.key());
  }
  auto results = std::make_shared<QVariantMap>();
  const QString path = params.value("OUTPUT").toString();
  // 入库哨兵（行为探测）：publish 半程失败（catalog 已 commit、declare
  // 失败）时以 compute 段捎带的指纹 sha 查册——已入库则外层清理不得回删
  // staging（悬垂版本防线；compute 段保证 publish 运行前指纹必在）。
  auto catalogCommitted = std::make_shared<bool>(false);
  const QPointer<DataCatalog> catalogAtStart = m_catalog;
  // PW-031：不再捕获裸指针。生命周期保证来自 AppContext::drainTasks（拆除前
  // 排空任务池）；此处 QPointer 只是兜底——服务已拆则作业失败而不是悬垂调用。
  QPointer<QgisProcessingService> procGuard = m_proc;
  return runFactorWork(
      tr("%1 单因素计算").arg(horizon),
      [procGuard, sources, options, engine, results, path](
          const FactorWorkCancelFn &cancelled, const FactorWorkProgressFn &progress) mutable {
        const auto cancel = [cancelled] { return cancelled && cancelled(); };
        std::vector<std::unique_ptr<QgsMapLayer>> layers;
        for (const auto &source : sources) {
          if (cancel())
            return QString();
          std::unique_ptr<QgsMapLayer> layer;
          if (source.type == "raster") {
            if (source.rasterSize >= 0) {
              const QFileInfo fi(source.uri);
              if (!fi.exists() || fi.size() != source.rasterSize ||
                  fi.lastModified().toMSecsSinceEpoch() != source.rasterMtimeMs)
                return QStringLiteral("计算输入在排队期间已被修改：") + source.uri;
            }
            layer = std::make_unique<QgsRasterLayer>(source.uri, source.key,
                                                     source.provider);
          }
          else {
            auto vector = std::make_unique<QgsVectorLayer>(
                QgsWkbTypes::displayString(source.wkb), source.key, "memory");
            auto *provider = vector->dataProvider();
            if (!provider ||
                !provider->addAttributes(source.features->fields().toList()))
              return QStringLiteral("无法准备矢量输入");
            vector->updateFields();
            auto iterator = source.features->getFeatures();
            QgsFeature feature;
            QgsFeatureList batch;
            while (iterator.nextFeature(feature)) {
              if (cancel())
                return QString();
              batch << feature;
              if (batch.size() == 1024) {
                if (!provider->addFeatures(batch))
                  return QStringLiteral("矢量输入准备失败");
                batch.clear();
              }
            }
            if (!batch.isEmpty() && !provider->addFeatures(batch))
              return QStringLiteral("矢量输入准备失败");
            vector->updateExtents();
            layer = std::move(vector);
          }
          if (!layer->isValid())
            return QStringLiteral("无法读取计算输入：") + source.uri;
          layer->setCrs(QgsCoordinateReferenceSystem::fromWkt(source.crs));
          options.insert(source.key, QVariant::fromValue(layer.get()));
          layers.push_back(std::move(layer));
        }
        QgisProcessingService::ProcessingHooks hooks;
        hooks.cancelled = cancel;
        hooks.progress = [progress](double p) {
          if (progress)
            progress(qBound(0, qRound(p), 95), QStringLiteral("build"));
        };
        QString error;
        // algo-atom P2：异步路径经 ProcessingAlgorithmAdapter
        QgisProcessingService *proc = procGuard.data();
        if ( !proc )
          return QStringLiteral( "处理服务已关闭" );
        paleo::ProcessingAlgorithmAdapter adapter( proc );
        const AlgorithmRunResult runResult =
            adapter.runById( engine, options, &error, hooks );
        *results = paleo::processingResultsFromRunResult( runResult );
        if ( !runResult.ok && error.isEmpty() && !cancel() )
          error = runResult.error.isEmpty() ? QStringLiteral( "计算没有返回成果" )
                                            : runResult.error;
        if ( results->isEmpty() && error.isEmpty() && !cancel() )
          error = QStringLiteral( "计算没有返回成果" );
        if ( !error.isEmpty() || cancel() || results->isEmpty() )
          return error;
        const auto actual = paleo::workflow_detail::outputPathOf(*results);
        if (QDir::cleanPath(actual) != QDir::cleanPath(path)) {
          if (!QFile::copy(actual, path))
            return QStringLiteral("无法暂存计算成果");
          results->insert("OUTPUT", path);
        }
        if (progress)
          progress(96.0, QStringLiteral("hash"));
        const auto fingerprint =
            DerivedFileFingerprint::read(path, cancel, &error);
        if (fingerprint.sha256.isEmpty())
          return error;
        results->insert("_derived_fingerprint",
                        QVariant::fromValue(fingerprint));

        if (engine == QLatin1String("paleo:paleo_structural_idw")) {
          const auto stem = fileStem(path);
          results->insert("_qc_sha", DataCatalog::sha256FileHex(
                                         stem + ".qc.json", &error, cancel));
          results->insert("_structural_sha",
                          DataCatalog::sha256FileHex(stem + ".structural.json",
                                                     &error, cancel));
          const auto qc = readJsonObject(stem + ".qc.json", &error);
          results->insert("_qc", qc);
          const auto wells = qc.value("wells").toList();
          if (!cancel() && !wells.isEmpty()) {
            const auto *boundary =
                options.value("BOUNDARY").value<QgsMapLayer *>();
            QString sampleError;
            const QString samplesPath = stem + ".samples.gpkg";
            if (!writeStructuralSamples(samplesPath, wells,
                                        boundary ? boundary->crs()
                                                 : QgsCoordinateReferenceSystem(),
                                        &sampleError)) {
              QFile::remove(samplesPath);
              results->insert("_structural_samples_ok", false);
              results->insert("_structural_samples_error", sampleError);
              return sampleError.isEmpty() ? QStringLiteral("参与井点写入失败")
                                           : sampleError;
            }
            results->insert("_structural_samples_ok", true);
          }
        }

        return error;
      },
      [results, publish, catalogCommitted, catalogAtStart](QString *error) {
        const bool ok = publish(*results, error);
        if (!ok && catalogAtStart) {
          const auto fp = results->value("_derived_fingerprint")
                              .value<DerivedFileFingerprint>();
          if (!fp.sha256.isEmpty() &&
              !catalogAtStart->versionBySha256(fp.sha256).id.isEmpty())
            *catalogCommitted = true;
        }
        return ok;
      },
      [path, catalogCommitted] {
        if (path.isEmpty() || *catalogCommitted)
          return; // 已入库（只读在册）：回删即悬垂版本
        const auto stem = fileStem(path);
        for (const QString &file :
             QStringList{path, stem + ".qc.json", stem + ".structural.json",
                         stem + ".support.tif", stem + ".samples.gpkg"})
          QFile::remove(file);
      },
      error, engine );
}

void ConstraintWorkflow::cancelFactorTask() {
  if (m_factorJobTask)
    m_factorJobTask->requestCancel();
}
