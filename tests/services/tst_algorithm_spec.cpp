// algo-atom P0/P0-fill：AlgorithmSpec 与 initAlgorithm / AlgorithmParamSchema 对齐。
// 故意不引导 QgsApplication——12 个 Processing 算法全部直接实例化 spec 生成的定义；
// 复杂算法的冻结顺序 oracle 作为兼容契约继续直接反射运行时。
#include "../support/paleo_qtest_batch.h"
#include <QtTest/QtTest>

#include "services/algorithmspec.h"
#include "services/algoparamschema.h"
#include "algorithms/paleoalgorithms.h"
#include "algorithms/processingspecs.h"

#include <qgsexception.h>
#include <qgsprocessingcontext.h>
#include <qgsprocessingalgorithm.h>
#include <qgsprocessingoutputs.h>
#include <qgsprocessingparameters.h>

#include <memory>

namespace
{

const QString kConstraintIdw = QStringLiteral( "paleo:paleo_constraint_idw" );

const AlgorithmParamField *findParamField( const AlgorithmSpec &spec, const QString &key )
{
  for ( const AlgorithmParamField &field : spec.params )
  {
    if ( field.key == key )
      return &field;
  }
  return nullptr;
}

// 第二批迁移的四个复杂算法在批1前已有稳定 Processing 参数面。
// 该表只作为测试兼容 oracle，不再是生产注册元数据的第二来源：
// 运行时仍必须由 spec 生成，但生成结果不得改变这些历史名称/顺序。
//（不含 addOutput 诊断串、不含隐藏 LOCAL_GRID_WKT。）
const QHash<QString, QStringList> kFrozenInitParams = {
  { QStringLiteral( "paleo:paleo_local_direction_idw" ),
    { QStringLiteral( "INPUT" ), QStringLiteral( "FIELD" ), QStringLiteral( "CONSTRAINTS" ),
      QStringLiteral( "CELL_SIZE" ), QStringLiteral( "POWER" ), QStringLiteral( "COVERAGE" ),
      QStringLiteral( "CLUSTER" ), QStringLiteral( "LOCAL_GRID" ),
      QStringLiteral( "REQUIRE_FULL_COVERAGE" ), QStringLiteral( "PERCENT_TO_FRACTION" ),
      QStringLiteral( "MIN_POINTS" ), QStringLiteral( "MAX_POINTS" ),
      QStringLiteral( "SEARCH_RADIUS" ), QStringLiteral( "METHOD" ),
      QStringLiteral( "VARIAGRAM_MODEL" ), QStringLiteral( "NUGGET" ), QStringLiteral( "SILL" ),
      QStringLiteral( "RANGE" ), QStringLiteral( "VARIAGRAM_AZIMUTH" ),
      QStringLiteral( "KRIGING_MAX_POINTS" ), QStringLiteral( "VALUE_UNIT" ),
      QStringLiteral( "EXTENT" ), QStringLiteral( "OUTPUT" ) } },
  { QStringLiteral( "paleo:paleo_surfer_idw" ),
    { QStringLiteral( "INPUT" ), QStringLiteral( "FIELD" ), QStringLiteral( "CONSTRAINTS" ),
      QStringLiteral( "CELL_SIZE" ), QStringLiteral( "POWER" ), QStringLiteral( "COVERAGE" ),
      QStringLiteral( "LOCAL_GRID" ), QStringLiteral( "PERCENT_TO_FRACTION" ),
      QStringLiteral( "MIN_POINTS" ), QStringLiteral( "MAX_POINTS" ),
      QStringLiteral( "SEARCH_RADIUS" ), QStringLiteral( "ANISOTROPY_RATIO" ),
      QStringLiteral( "ANISOTROPY_ANGLE" ), QStringLiteral( "VALUE_UNIT" ),
      QStringLiteral( "EXTENT" ), QStringLiteral( "OUTPUT" ) } },
  { QStringLiteral( "paleo:paleo_structural_idw" ),
    { QStringLiteral( "WELLS" ), QStringLiteral( "WELL_ID_FIELD" ),
      QStringLiteral( "VALUE_FIELD" ), QStringLiteral( "FACTOR_NAME" ),
      QStringLiteral( "FACTOR_MODE" ), QStringLiteral( "NUMERATOR_FIELD" ),
      QStringLiteral( "DENOMINATOR_FIELD" ), QStringLiteral( "VALUE_RANGE" ),
      QStringLiteral( "BOUNDARY" ), QStringLiteral( "INTERPOLATION_AREA" ),
      QStringLiteral( "CONSTRAINTS" ), QStringLiteral( "GRID_RESOLUTION" ),
      QStringLiteral( "POWER" ), QStringLiteral( "MIN_POINTS" ), QStringLiteral( "MAX_POINTS" ),
      QStringLiteral( "SEARCH_RADIUS" ), QStringLiteral( "EXTEND_TO_BOUNDARY" ),
      QStringLiteral( "INCLUDE_BOUNDARY_NODES" ), QStringLiteral( "ENABLE_BARRIERS" ),
      QStringLiteral( "ENABLE_DIRECTIONS" ),
      QStringLiteral( "INTERPRETIVE_STRENGTH" ), QStringLiteral( "BARRIER_BUFFER" ),
      QStringLiteral( "BARRIER_BUFFER_AUTO" ), QStringLiteral( "BARRIER_SHAPE_RADIUS" ),
      QStringLiteral( "BARRIER_SHAPE_STRENGTH" ), QStringLiteral( "BARRIER_EXTEND" ),
      QStringLiteral( "BARRIER_EXTENSION_LIMIT" ), QStringLiteral( "CONTOUR_STOP_BUFFER" ),
      QStringLiteral( "CLUSTER" ), QStringLiteral( "LOCAL_GRID" ),
      QStringLiteral( "OUTPUT" ) } },
  { QStringLiteral( "paleo:paleo_cartographic_work" ),
    { QStringLiteral( "INPUT" ), QStringLiteral( "CONSTRAINTS" ), QStringLiteral( "LEVELS" ),
      QStringLiteral( "TRANSITION" ), QStringLiteral( "OUTPUT" ) } },
};

} // namespace

class AlgorithmSpecTests : public QObject
{
  Q_OBJECT
private slots:
  void allTwelveProcessingComplete();
  void bindingTableIsProviderOrderAndHasFactories();
  void nativeCppP4SpecsRegistered();
  void migratedAlgorithmsMatchFrozenInitAlgorithm();
  void specDrivenAlgorithmsGenerateRuntimeDefinitions();
  void schemaFieldsSubsetOfSpecParamsWhenKnown();
  void schemaDerivedFromCompleteProcessingSpecs();
  void schemaUiAllowlistHidesNonUiReadySpecs();
  void constraintIdwPortsAndAnisoInSchema();
  void unknownIdReturnsEmpty();
  void portSummaryTextForConstraintIdw();
};

void AlgorithmSpecTests::allTwelveProcessingComplete()
{
  const QVector<AlgorithmSpec> processingSpecs = paleo::processing::specs();
  QCOMPARE( processingSpecs.size(), 12 );
  const QStringList historicalRegistryOrder = {
    QStringLiteral( "paleo:paleo_constraint_idw" ),
    QStringLiteral( "paleo:paleo_welldist" ),
    QStringLiteral( "paleo:paleo_distance_transform" ),
    QStringLiteral( "paleo:paleo_min_curvature" ),
    QStringLiteral( "paleo:paleo_isopach" ),
    QStringLiteral( "paleo:paleo_local_direction_idw" ),
    QStringLiteral( "paleo:paleo_structural_idw" ),
    QStringLiteral( "paleo:paleo_surfer_idw" ),
    QStringLiteral( "paleo:paleo_cartographic_work" ),
    QStringLiteral( "paleo:paleo_facies_fusion" ),
    QStringLiteral( "paleo:paleo_geological_smoothing" ),
    QStringLiteral( "paleo:paleo_facies_polygonize" ),
  };
  for ( int i = 0; i < historicalRegistryOrder.size(); ++i )
    QCOMPARE( processingSpecs.at( i ).id, historicalRegistryOrder.at( i ) );
  QCOMPARE( AlgorithmSpecRegistry::knownIds().mid( 0, historicalRegistryOrder.size() ),
            historicalRegistryOrder );
  int specDrivenCount = 0;
  for ( const AlgorithmSpec &s : processingSpecs )
  {
    QVERIFY2( AlgorithmSpecRegistry::knows( s.id ), qPrintable( s.id ) );
    const AlgorithmSpec registered = AlgorithmSpecRegistry::spec( s.id );
    QVERIFY2( registered.complete, qPrintable( s.id ) );
    QCOMPARE( registered.engine, QStringLiteral( "processing" ) );
    QCOMPARE( registered.processingOrder, s.processingOrder );
    if ( s.processingSpecDriven )
      ++specDrivenCount;
  }
  QCOMPARE( specDrivenCount, 12 );
}

void AlgorithmSpecTests::bindingTableIsProviderOrderAndHasFactories()
{
  QStringList ids;
  for ( const paleo::processing::AlgorithmBinding &binding : paleo::processing::bindings() )
  {
    ids.append( binding.spec.id );
    QVERIFY2( binding.create, qPrintable( binding.spec.id ) );
  }
  QCOMPARE( ids, QStringList( {
    QStringLiteral( "paleo:paleo_welldist" ),
    QStringLiteral( "paleo:paleo_distance_transform" ),
    QStringLiteral( "paleo:paleo_constraint_idw" ),
    QStringLiteral( "paleo:paleo_local_direction_idw" ),
    QStringLiteral( "paleo:paleo_structural_idw" ),
    QStringLiteral( "paleo:paleo_surfer_idw" ),
    QStringLiteral( "paleo:paleo_cartographic_work" ),
    QStringLiteral( "paleo:paleo_facies_fusion" ),
    QStringLiteral( "paleo:paleo_geological_smoothing" ),
    QStringLiteral( "paleo:paleo_isopach" ),
    QStringLiteral( "paleo:paleo_min_curvature" ),
    QStringLiteral( "paleo:paleo_facies_polygonize" ),
  } ) );
}

void AlgorithmSpecTests::nativeCppP4SpecsRegistered()
{
  const QStringList nativeIds = {
    QStringLiteral( "geostat:ordinary_kriging" ),
    QStringLiteral( "geostat:sgs" ),
    QStringLiteral( "geostat:ordinary_cokriging" ),
    QStringLiteral( "hztrack:track_section" ),
    QStringLiteral( "hztrack:propagate_volume" ),
    QStringLiteral( "inversion:bandlimited" ),
    QStringLiteral( "inversion:sparse_spike" ),
    QStringLiteral( "faciesmapping:synthesize" ),
    QStringLiteral( "wellsiting:diagnose_coverage" ),
  };
  for ( const QString &id : nativeIds )
  {
    QVERIFY2( AlgorithmSpecRegistry::knows( id ), qPrintable( id ) );
    const AlgorithmSpec s = AlgorithmSpecRegistry::spec( id );
    QVERIFY2( s.complete, qPrintable( id ) );
    QCOMPARE( s.engine, QStringLiteral( "native_cpp" ) );
    QVERIFY2( !s.inputs.isEmpty() || !s.outputs.isEmpty(), qPrintable( id ) );
  }
  QVERIFY( AlgorithmSpecRegistry::knownIds().size() >= 21 );
  QVERIFY( AlgorithmSpecRegistry::completeIds().size() >= 21 );
}

void AlgorithmSpecTests::migratedAlgorithmsMatchFrozenInitAlgorithm()
{
  QCOMPARE( kFrozenInitParams.size(), 4 );
  for ( auto it = kFrozenInitParams.constBegin(); it != kFrozenInitParams.constEnd(); ++it )
  {
    const AlgorithmSpec s = AlgorithmSpecRegistry::spec( it.key() );
    QVERIFY2( s.complete, qPrintable( it.key() ) );
    QVERIFY2( s.processingSpecDriven, qPrintable( it.key() ) );
    QCOMPARE( s.processingOrder, it.value() );

    const paleo::processing::AlgorithmBinding *binding = nullptr;
    for ( const paleo::processing::AlgorithmBinding &candidate : paleo::processing::bindings() )
    {
      if ( candidate.spec.id == it.key() )
      {
        binding = &candidate;
        break;
      }
    }
    QVERIFY2( binding && binding->create, qPrintable( it.key() ) );
    std::unique_ptr<QgsProcessingAlgorithm> prototype( binding->create() );
    QVERIFY2( prototype != nullptr, qPrintable( it.key() ) );
    std::unique_ptr<QgsProcessingAlgorithm> algorithm;
    try
    {
      algorithm.reset( prototype->create() );
    }
    catch ( const QgsProcessingException &e )
    {
      QVERIFY2( false, qPrintable( QStringLiteral( "%1 init failed: %2" ).arg( it.key(), e.what() ) ) );
      continue;
    }
    QVERIFY2( algorithm != nullptr, qPrintable( it.key() ) );

    QStringList runtimeNames;
    for ( const QgsProcessingParameterDefinition *definition : algorithm->parameterDefinitions() )
      runtimeNames.append( definition->name() );
    // spec 是唯一生产来源；这里的 oracle 是冻结兼容契约，直接对运行时反射，
    // 防止迁移时悄悄改变旧 Processing 参数名/顺序。
    QCOMPARE( runtimeNames, it.value() );
    QVERIFY2( !runtimeNames.contains( QStringLiteral( "LOCAL_GRID_WKT" ) ), qPrintable( it.key() ) );

    const QStringList names = s.processingParameterNames();
    for ( const QString &n : names )
    {
      QVERIFY2( it.value().contains( n ),
                qPrintable( QStringLiteral( "%1: Spec param '%2' not in frozen initAlgorithm" )
                                .arg( it.key(), n ) ) );
    }
    for ( const QString &n : it.value() )
    {
      QVERIFY2( names.contains( n ),
                qPrintable( QStringLiteral( "%1: initAlgorithm '%2' missing from Spec" )
                                .arg( it.key(), n ) ) );
    }
  }
}

void AlgorithmSpecTests::specDrivenAlgorithmsGenerateRuntimeDefinitions()
{
  int checked = 0;
  for ( const paleo::processing::AlgorithmBinding &binding : paleo::processing::bindings() )
  {
    if ( !binding.spec.processingSpecDriven )
      continue;
    ++checked;
    std::unique_ptr<QgsProcessingAlgorithm> prototype( binding.create() );
    QVERIFY2( prototype != nullptr, qPrintable( binding.spec.id ) );
    std::unique_ptr<QgsProcessingAlgorithm> algorithm;
    try
    {
      algorithm.reset( prototype->create() ); // create() 才运行 initAlgorithm
    }
    catch ( const QgsProcessingException &e )
    {
      QVERIFY2( false, qPrintable( QStringLiteral( "%1 init failed: %2" ).arg( binding.spec.id, e.what() ) ) );
      continue;
    }
    QVERIFY2( algorithm != nullptr, qPrintable( binding.spec.id ) );

    QStringList runtimeNames;
    for ( const QgsProcessingParameterDefinition *definition : algorithm->parameterDefinitions() )
      runtimeNames.append( definition->name() );
    // processingOrder 是 12/12 迁移后的单一顺序事实：input/scalar/destination 的
    // 交错顺序必须与旧 initAlgorithm 可见面一致。
    QCOMPARE( runtimeNames, binding.spec.processingOrder );
    QVERIFY2( !runtimeNames.contains( QStringLiteral( "LOCAL_GRID_WKT" ) ), qPrintable( binding.spec.id ) );

    QStringList expectedOutputs;
    for ( const QString &key : binding.spec.processingOrder )
    {
      for ( const AlgoPort &output : binding.spec.outputs )
      {
        if ( !output.hidden && output.id == key )
          expectedOutputs.append( output.id );
      }
    }
    for ( const AlgoPort &output : binding.spec.outputs )
    {
      if ( !output.hidden && output.processingType == QStringLiteral( "output_string" ) )
        expectedOutputs.append( output.id );
    }
    QStringList runtimeOutputs;
    for ( const QgsProcessingOutputDefinition *output : algorithm->outputDefinitions() )
      runtimeOutputs.append( output->name() );
    QCOMPARE( runtimeOutputs, expectedOutputs );

    if ( binding.spec.id == QStringLiteral( "paleo:paleo_constraint_idw" ) )
    {
      const auto *field = dynamic_cast<const QgsProcessingParameterField *>(
          algorithm->parameterDefinition( QStringLiteral( "FIELD" ) ) );
      QVERIFY( field );
      QCOMPARE( field->parentLayerParameterName(), QStringLiteral( "INPUT" ) );
      QVERIFY( field->dataType() == Qgis::ProcessingFieldParameterDataType::Numeric );
      QVERIFY( !field->defaultValue().isValid() ); // legacy initAlgorithm 无默认字段名
      const auto *facies = dynamic_cast<const QgsProcessingParameterNumber *>(
          algorithm->parameterDefinition( QStringLiteral( "FACIES_CODE" ) ) );
      QVERIFY( facies );
      QVERIFY( facies->flags().testFlag( Qgis::ProcessingParameterFlag::Optional ) );
      QVERIFY( !facies->defaultValue().isValid() );
      const AlgorithmParamField *legacyFacies = findParamField( binding.spec, QStringLiteral( "FACIES_CODE" ) );
      QVERIFY( legacyFacies );
      QCOMPARE( legacyFacies->defaultValue.toInt(), 1 ); // schema/agent 旧契约仍填 1
      QVERIFY( !legacyFacies->applyDefaultWhenAbsent );
    }
    else if ( binding.spec.id == QStringLiteral( "paleo:paleo_facies_fusion" ) )
    {
      const auto *inputs = dynamic_cast<const QgsProcessingParameterMultipleLayers *>(
          algorithm->parameterDefinition( QStringLiteral( "INPUTS" ) ) );
      QVERIFY( inputs );
      QVERIFY( inputs->layerType() == Qgis::ProcessingSourceType::Raster );
      QCOMPARE( inputs->minimumNumberInputs(), 1 );
    }
    else if ( binding.spec.id == QStringLiteral( "paleo:paleo_isopach" ) )
    {
      const auto *negative = dynamic_cast<const QgsProcessingParameterBoolean *>(
          algorithm->parameterDefinition( QStringLiteral( "NEGATIVE_TO_NODATA" ) ) );
      QVERIFY( negative );
      QCOMPARE( negative->defaultValue().toBool(), false );
      const AlgorithmParamField *legacyNegative = findParamField( binding.spec, QStringLiteral( "NEGATIVE_TO_NODATA" ) );
      QVERIFY( legacyNegative );
      QVERIFY( !legacyNegative->defaultValue.isValid() ); // 旧 spec 只占位，不新增 schema 默认值
    }
    else if ( binding.spec.id == QStringLiteral( "paleo:paleo_min_curvature" ) )
    {
      const auto *tension = dynamic_cast<const QgsProcessingParameterNumber *>(
          algorithm->parameterDefinition( QStringLiteral( "TENSION" ) ) );
      const auto *sweeps = dynamic_cast<const QgsProcessingParameterNumber *>(
          algorithm->parameterDefinition( QStringLiteral( "MAX_SWEEPS" ) ) );
      const auto *cell = dynamic_cast<const QgsProcessingParameterNumber *>(
          algorithm->parameterDefinition( QStringLiteral( "CELL_SIZE" ) ) );
      QVERIFY( tension );
      QVERIFY( sweeps );
      QVERIFY( cell );
      QCOMPARE( tension->defaultValue().toDouble(), 0.25 );
      QCOMPARE( tension->minimum(), 0.0 );
      QCOMPARE( tension->maximum(), 0.999 );
      QCOMPARE( sweeps->defaultValue().toInt(), 500 );
      QCOMPARE( sweeps->minimum(), 1.0 );
      QCOMPARE( cell->minimum(), 1e-9 );

      const AlgorithmParamField *legacyTension = findParamField( binding.spec, QStringLiteral( "TENSION" ) );
      const AlgorithmParamField *legacySweeps = findParamField( binding.spec, QStringLiteral( "MAX_SWEEPS" ) );
      const AlgorithmParamField *legacyCell = findParamField( binding.spec, QStringLiteral( "CELL_SIZE" ) );
      QVERIFY( legacyTension );
      QVERIFY( legacySweeps );
      QVERIFY( legacyCell );
      QCOMPARE( legacyTension->defaultValue.toDouble(), 0.0 ); // 旧 schema/agent 契约值保持不动
      QVERIFY( !legacyTension->hasMin );
      QVERIFY( !legacyTension->hasMax );
      QCOMPARE( legacySweeps->defaultValue.toInt(), 0 );
      QVERIFY( !legacySweeps->hasMin );
      QCOMPARE( legacyCell->minValue, 0.0001 );
    }
    else if ( binding.spec.id == QStringLiteral( "paleo:paleo_facies_polygonize" ) )
    {
      const auto *ranges = dynamic_cast<const QgsProcessingParameterString *>(
          algorithm->parameterDefinition( QStringLiteral( "VALUE_RANGES" ) ) );
      QVERIFY( ranges );
      QVERIFY( ranges->multiLine() );
      QVERIFY( ranges->flags().testFlag( Qgis::ProcessingParameterFlag::Optional ) );
    }
    else if ( binding.spec.id == QStringLiteral( "paleo:paleo_cartographic_work" ) )
    {
      const auto *levels = dynamic_cast<const QgsProcessingParameterString *>(
          algorithm->parameterDefinition( QStringLiteral( "LEVELS" ) ) );
      const auto *transition = dynamic_cast<const QgsProcessingParameterNumber *>(
          algorithm->parameterDefinition( QStringLiteral( "TRANSITION" ) ) );
      const auto *constraints = dynamic_cast<const QgsProcessingParameterFeatureSource *>(
          algorithm->parameterDefinition( QStringLiteral( "CONSTRAINTS" ) ) );
      QVERIFY( levels );
      QVERIFY( transition );
      QVERIFY( constraints );
      QVERIFY( !levels->defaultValue().isValid() ); // legacy initAlgorithm 无默认等值级别
      QVERIFY( !levels->flags().testFlag( Qgis::ProcessingParameterFlag::Optional ) );
      QVERIFY( transition->flags().testFlag( Qgis::ProcessingParameterFlag::Optional ) );
      QCOMPARE( transition->defaultValue().toDouble(), 0.0 );
      QCOMPARE( transition->minimum(), 0.0 );
      QVERIFY( constraints->flags().testFlag( Qgis::ProcessingParameterFlag::Optional ) );
      QCOMPARE( constraints->dataTypes(), QList<int>() << static_cast<int>( Qgis::ProcessingSourceType::VectorLine ) );
    }
    else if ( binding.spec.id == QStringLiteral( "paleo:paleo_local_direction_idw" ) )
    {
      const auto *field = dynamic_cast<const QgsProcessingParameterField *>(
          algorithm->parameterDefinition( QStringLiteral( "FIELD" ) ) );
      const auto *coverage = dynamic_cast<const QgsProcessingParameterString *>(
          algorithm->parameterDefinition( QStringLiteral( "COVERAGE" ) ) );
      const auto *cluster = dynamic_cast<const QgsProcessingParameterBoolean *>(
          algorithm->parameterDefinition( QStringLiteral( "CLUSTER" ) ) );
      const auto *requireFull = dynamic_cast<const QgsProcessingParameterBoolean *>(
          algorithm->parameterDefinition( QStringLiteral( "REQUIRE_FULL_COVERAGE" ) ) );
      const auto *krigingMax = dynamic_cast<const QgsProcessingParameterNumber *>(
          algorithm->parameterDefinition( QStringLiteral( "KRIGING_MAX_POINTS" ) ) );
      const auto *valueUnit = dynamic_cast<const QgsProcessingParameterString *>(
          algorithm->parameterDefinition( QStringLiteral( "VALUE_UNIT" ) ) );
      const auto *extent = dynamic_cast<const QgsProcessingParameterExtent *>(
          algorithm->parameterDefinition( QStringLiteral( "EXTENT" ) ) );
      QVERIFY( field );
      QVERIFY( coverage );
      QVERIFY( cluster );
      QVERIFY( requireFull );
      QVERIFY( krigingMax );
      QVERIFY( valueUnit );
      QVERIFY( extent );
      QCOMPARE( field->parentLayerParameterName(), QStringLiteral( "INPUT" ) );
      QVERIFY( field->dataType() == Qgis::ProcessingFieldParameterDataType::Numeric );
      QVERIFY( !field->defaultValue().isValid() );
      QCOMPARE( coverage->defaultValue().toString(), QStringLiteral( "well_supported" ) );
      QCOMPARE( cluster->defaultValue().toBool(), false );
      QCOMPARE( requireFull->defaultValue().toBool(), false );
      QVERIFY( krigingMax->dataType() == Qgis::ProcessingNumberParameterType::Integer );
      QCOMPARE( krigingMax->defaultValue().toInt(), 16 );
      QVERIFY( valueUnit->flags().testFlag( Qgis::ProcessingParameterFlag::Optional ) );
      QVERIFY( extent->flags().testFlag( Qgis::ProcessingParameterFlag::Optional ) );
    }
    else if ( binding.spec.id == QStringLiteral( "paleo:paleo_surfer_idw" ) )
    {
      const auto *minPoints = dynamic_cast<const QgsProcessingParameterNumber *>(
          algorithm->parameterDefinition( QStringLiteral( "MIN_POINTS" ) ) );
      const auto *searchRadius = dynamic_cast<const QgsProcessingParameterNumber *>(
          algorithm->parameterDefinition( QStringLiteral( "SEARCH_RADIUS" ) ) );
      const auto *ratio = dynamic_cast<const QgsProcessingParameterNumber *>(
          algorithm->parameterDefinition( QStringLiteral( "ANISOTROPY_RATIO" ) ) );
      const auto *valueUnit = dynamic_cast<const QgsProcessingParameterString *>(
          algorithm->parameterDefinition( QStringLiteral( "VALUE_UNIT" ) ) );
      const auto *extent = dynamic_cast<const QgsProcessingParameterExtent *>(
          algorithm->parameterDefinition( QStringLiteral( "EXTENT" ) ) );
      QVERIFY( minPoints );
      QVERIFY( searchRadius );
      QVERIFY( ratio );
      QVERIFY( valueUnit );
      QVERIFY( extent );
      QCOMPARE( minPoints->defaultValue().toInt(), 3 );
      QCOMPARE( minPoints->description(), QStringLiteral( "Minimum samples (well_supported only)" ) );
      QCOMPARE( searchRadius->description(), QStringLiteral( "Search radius (0 = step*60 default)" ) );
      QCOMPARE( ratio->defaultValue().toDouble(), 1.0 );
      QVERIFY( valueUnit->flags().testFlag( Qgis::ProcessingParameterFlag::Optional ) );
      QVERIFY( extent->flags().testFlag( Qgis::ProcessingParameterFlag::Optional ) );
    }
    else if ( binding.spec.id == QStringLiteral( "paleo:paleo_structural_idw" ) )
    {
      const auto *wellId = dynamic_cast<const QgsProcessingParameterString *>(
          algorithm->parameterDefinition( QStringLiteral( "WELL_ID_FIELD" ) ) );
      const auto *valueField = dynamic_cast<const QgsProcessingParameterField *>(
          algorithm->parameterDefinition( QStringLiteral( "VALUE_FIELD" ) ) );
      const auto *factorMode = dynamic_cast<const QgsProcessingParameterEnum *>(
          algorithm->parameterDefinition( QStringLiteral( "FACTOR_MODE" ) ) );
      const auto *valueRange = dynamic_cast<const QgsProcessingParameterEnum *>(
          algorithm->parameterDefinition( QStringLiteral( "VALUE_RANGE" ) ) );
      const auto *boundary = dynamic_cast<const QgsProcessingParameterFeatureSource *>(
          algorithm->parameterDefinition( QStringLiteral( "BOUNDARY" ) ) );
      const auto *interpolationArea = dynamic_cast<const QgsProcessingParameterFeatureSource *>(
          algorithm->parameterDefinition( QStringLiteral( "INTERPOLATION_AREA" ) ) );
      const auto *extend = dynamic_cast<const QgsProcessingParameterBoolean *>(
          algorithm->parameterDefinition( QStringLiteral( "EXTEND_TO_BOUNDARY" ) ) );
      const auto *cluster = dynamic_cast<const QgsProcessingParameterBoolean *>(
          algorithm->parameterDefinition( QStringLiteral( "CLUSTER" ) ) );
      QVERIFY( wellId );
      QVERIFY( valueField );
      QVERIFY( factorMode );
      QVERIFY( valueRange );
      QVERIFY( boundary );
      QVERIFY( interpolationArea );
      QVERIFY( extend );
      QVERIFY( cluster );
      QVERIFY( wellId->flags().testFlag( Qgis::ProcessingParameterFlag::Optional ) );
      QCOMPARE( wellId->defaultValue().toString(), QStringLiteral( "well_id" ) );
      QCOMPARE( valueField->parentLayerParameterName(), QStringLiteral( "WELLS" ) );
      QVERIFY( valueField->dataType() == Qgis::ProcessingFieldParameterDataType::Any );
      QVERIFY( !valueField->defaultValue().isValid() );
      QCOMPARE( factorMode->options(), QStringList( { QStringLiteral( "direct" ), QStringLiteral( "ratio" ) } ) );
      QVERIFY( factorMode->defaultValue().isValid() );
      QCOMPARE( factorMode->defaultValue().toInt(), 0 );
      QVERIFY( !factorMode->allowMultiple() );
      QVERIFY( !factorMode->usesStaticStrings() );
      QCOMPARE( valueRange->options(), QStringList( { QStringLiteral( "ratio_0_1" ), QStringLiteral( "data" ) } ) );
      QVERIFY( valueRange->defaultValue().isValid() );
      QCOMPARE( valueRange->defaultValue().toInt(), 0 );
      QVERIFY( !valueRange->allowMultiple() );
      QVERIFY( !valueRange->usesStaticStrings() );
      QCOMPARE( boundary->dataTypes(),
                QList<int>() << static_cast<int>( Qgis::ProcessingSourceType::VectorAnyGeometry ) );
      QVERIFY( interpolationArea->flags().testFlag( Qgis::ProcessingParameterFlag::Optional ) );
      QCOMPARE( interpolationArea->dataTypes(),
                QList<int>() << static_cast<int>( Qgis::ProcessingSourceType::VectorAnyGeometry ) );
      QCOMPARE( extend->defaultValue().toBool(), true );
      QCOMPARE( cluster->defaultValue().toBool(), true );

      const AlgorithmParamField *modeSpec = findParamField( binding.spec, QStringLiteral( "FACTOR_MODE" ) );
      QVERIFY( modeSpec );
      QCOMPARE( modeSpec->defaultValue.toString(), QStringLiteral( "direct" ) );
      QCOMPARE( modeSpec->options.size(), 2 );
      QVERIFY( modeSpec->hasProcessingDefaultValue );
      QCOMPARE( modeSpec->processingDefaultValue.toInt(), 0 );

      // legacy enum 仍是 usesStaticStrings=false：QGIS 校验层按 index 解释，
      // 但 parameterAsEnumString() 对 workflow 传入的显式 token 原样返回。
      // 缺省读取在 QGIS 4.2 回落为 index 字符串 "0"；这是被保留的 legacy
      // 行为（FACTOR_MODE 非 ratio 即 direct，VALUE_RANGE 非 ratio_0_1 即 data），
      // 不在 #986 注册迁移批内偷改运行时语义。
      QgsProcessingContext context;
      QVariantMap explicitTokens;
      explicitTokens.insert( QStringLiteral( "FACTOR_MODE" ), QStringLiteral( "ratio" ) );
      explicitTokens.insert( QStringLiteral( "VALUE_RANGE" ), QStringLiteral( "data" ) );
      QCOMPARE( QgsProcessingParameters::parameterAsEnumString( factorMode, explicitTokens, context ),
                QStringLiteral( "ratio" ) );
      QCOMPARE( QgsProcessingParameters::parameterAsEnumString( valueRange, explicitTokens, context ),
                QStringLiteral( "data" ) );
      const QVariantMap omitted;
      QCOMPARE( QgsProcessingParameters::parameterAsEnumString( factorMode, omitted, context ),
                QStringLiteral( "0" ) );
      QCOMPARE( QgsProcessingParameters::parameterAsEnumString( valueRange, omitted, context ),
                QStringLiteral( "0" ) );
    }
  }
  QCOMPARE( checked, 12 );
}

void AlgorithmSpecTests::schemaFieldsSubsetOfSpecParamsWhenKnown()
{
  for ( const QString &id : AlgorithmParamSchema::registeredAlgorithms() )
  {
    if ( !AlgorithmSpecRegistry::knows( id ) )
      continue;
    const QStringList specKeys = AlgorithmSpecRegistry::spec( id ).paramKeys();
    for ( const AlgorithmParamField &f : AlgorithmParamSchema::fieldsFor( id ) )
    {
      QVERIFY2( specKeys.contains( f.key ),
                qPrintable( QStringLiteral( "%1 schema field '%2' not in Spec.params" )
                                .arg( id, f.key ) ) );
    }
  }
}


void AlgorithmSpecTests::schemaDerivedFromCompleteProcessingSpecs()
{
  // P3：uiReady allowlist 内算法 fieldsFor 派生自 Spec.params（键集相等）。
  const QStringList peers = {
    QStringLiteral( "paleo:paleo_constraint_idw" ),
    QStringLiteral( "paleo:paleo_geological_smoothing" ),
    QStringLiteral( "paleo:paleo_isopach" ),
    QStringLiteral( "paleo:paleo_facies_polygonize" ),
  };
  for ( const QString &id : peers )
  {
    QVERIFY2( AlgorithmParamSchema::knows( id ), qPrintable( id ) );
    const QStringList specKeys = AlgorithmSpecRegistry::spec( id ).paramKeys();
    QStringList schemaKeys;
    for ( const AlgorithmParamField &f : AlgorithmParamSchema::fieldsFor( id ) )
      schemaKeys.append( f.key );
    schemaKeys.sort();
    QStringList expected = specKeys;
    expected.removeAll( QStringLiteral( "VALUE_RANGES" ) ); // UI 隐藏（编排注入）
    expected.sort();
    QCOMPARE( schemaKeys, expected );
  }
  // fusion：零标量
  QVERIFY( AlgorithmParamSchema::knows( QStringLiteral( "paleo:paleo_facies_fusion" ) ) );
  QVERIFY( AlgorithmParamSchema::fieldsFor( QStringLiteral( "paleo:paleo_facies_fusion" ) ).isEmpty() );
  // registeredAlgorithms = UI allowlist（≠全部 12 Processing Spec）
  QCOMPARE( AlgorithmParamSchema::registeredAlgorithms().size(), 5 );
}

void AlgorithmSpecTests::schemaUiAllowlistHidesNonUiReadySpecs()
{
  // P1 回归：未纳入 UI allowlist 的 Spec 不得进入 PredictPage 动态表单。
  // 12/12 Processing Spec 已按 legacy initAlgorithm 分型；是否暴露仍是独立产品面决策。
  const QStringList hiddenFromUi = {
    QStringLiteral( "paleo:paleo_structural_idw" ),
    QStringLiteral( "paleo:paleo_local_direction_idw" ),
    QStringLiteral( "paleo:paleo_surfer_idw" ),
    QStringLiteral( "paleo:paleo_cartographic_work" ),
    QStringLiteral( "paleo:paleo_welldist" ),
    QStringLiteral( "paleo:paleo_distance_transform" ),
  };
  for ( const QString &id : hiddenFromUi )
  {
    QVERIFY2( AlgorithmSpecRegistry::knows( id ), qPrintable( id ) ); // Spec 仍在
    QVERIFY2( !AlgorithmParamSchema::knows( id ), qPrintable( id ) );  // UI 不可见
    QVERIFY( AlgorithmParamSchema::fieldsFor( id ).isEmpty() );
  }
}

void AlgorithmSpecTests::constraintIdwPortsAndAnisoInSchema()
{
  const AlgorithmSpec s = AlgorithmSpecRegistry::spec( kConstraintIdw );
  QVERIFY( s.hiddenParameterNames().contains( QStringLiteral( "LOCAL_GRID_WKT" ) ) );
  QVERIFY( !s.processingParameterNames().contains( QStringLiteral( "LOCAL_GRID_WKT" ) ) );
  QVERIFY( s.paramKeys().contains( QStringLiteral( "ANISO_RATIO" ) ) );
  bool schemaHasAniso = false;
  for ( const AlgorithmParamField &f : AlgorithmParamSchema::fieldsFor( kConstraintIdw ) )
  {
    if ( f.key == QStringLiteral( "ANISO_RATIO" ) )
      schemaHasAniso = true;
  }
  QVERIFY( schemaHasAniso );
}

void AlgorithmSpecTests::unknownIdReturnsEmpty()
{
  QVERIFY( !AlgorithmSpecRegistry::knows( QStringLiteral( "paleo:does_not_exist" ) ) );
  QVERIFY( AlgorithmSpecRegistry::spec( QStringLiteral( "paleo:does_not_exist" ) ).id.isEmpty() );
}

void AlgorithmSpecTests::portSummaryTextForConstraintIdw()
{
  const QString text = AlgorithmSpecRegistry::portSummaryText(
      QStringLiteral( "paleo:paleo_constraint_idw" ) );
  QVERIFY( text.contains( QStringLiteral( "INPUT(vector)" ) ) );
  QVERIFY( text.contains( QStringLiteral( "OUTPUT(raster)" ) ) );
  QVERIFY( !text.contains( QStringLiteral( "LOCAL_GRID_WKT" ) ) ); // hidden
  QVERIFY( AlgorithmSpecRegistry::portSummaryText( QStringLiteral( "nope" ) ).isEmpty() );
}

PALEO_QTEST_MAIN( AlgorithmSpecTests )
#include "tst_algorithm_spec.moc"
