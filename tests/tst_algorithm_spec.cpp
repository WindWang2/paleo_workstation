// algo-atom P0/P0-fill：AlgorithmSpec 与 initAlgorithm / AlgorithmParamSchema 对齐。
// 故意不引导 QgsApplication——手工 oracle 只覆盖 3 个未迁移算法；已迁移 9 个直接实例化 spec 生成的定义。
#include <QtTest/QtTest>

#include "services/algorithmspec.h"
#include "services/algoparamschema.h"
#include "algorithms/paleoalgorithms.h"
#include "algorithms/processingspecs.h"

#include <qgsexception.h>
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

// 仍未 spec-driven 的 3 个复杂算法保留冻结 addParameter 名 oracle
//（不含 addOutput 诊断串、不含隐藏 LOCAL_GRID_WKT）。已迁移算法
// 不再手抄平行表——运行时定义由同一份 spec 生成并在下方直接反射检查。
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
};

} // namespace

class AlgorithmSpecTests : public QObject
{
  Q_OBJECT
private slots:
  void allTwelveProcessingComplete();
  void bindingTableIsProviderOrderAndHasFactories();
  void nativeCppP4SpecsRegistered();
  void manualAlgorithmsMatchFrozenInitAlgorithm();
  void specDrivenAlgorithmsGenerateRuntimeDefinitions();
  void schemaFieldsSubsetOfSpecParamsWhenKnown();
  void schemaDerivedFromCompleteProcessingSpecs();
  void schemaUiAllowlistHidesStubTypedSpecs();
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
  QCOMPARE( kFrozenInitParams.size(), 3 );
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
  QCOMPARE( specDrivenCount, 9 );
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

void AlgorithmSpecTests::manualAlgorithmsMatchFrozenInitAlgorithm()
{
  for ( auto it = kFrozenInitParams.constBegin(); it != kFrozenInitParams.constEnd(); ++it )
  {
    const AlgorithmSpec s = AlgorithmSpecRegistry::spec( it.key() );
    QVERIFY2( s.complete, qPrintable( it.key() ) );
    QVERIFY2( !s.processingSpecDriven, qPrintable( it.key() ) );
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
    // 尚未由 spec 生成的复杂算法冻结 oracle 直接对运行时反射，
    // 防止 spec 表与手写 initAlgorithm 再次平行漂移。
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
    // processingOrder 是首批迁移的单一顺序事实：input/scalar/destination 的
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
  }
  QCOMPARE( checked, 9 );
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

void AlgorithmSpecTests::schemaUiAllowlistHidesStubTypedSpecs()
{
  // P1 回归：未正确分型/未纳入 UI allowlist 的 Spec 不得进入 PredictPage 动态表单。
  // welldist/distance_transform 已在 #986 第一批正确分型，但仍按既有产品面隐藏。
  const QStringList stubs = {
    QStringLiteral( "paleo:paleo_structural_idw" ),
    QStringLiteral( "paleo:paleo_local_direction_idw" ),
    QStringLiteral( "paleo:paleo_surfer_idw" ),
    QStringLiteral( "paleo:paleo_cartographic_work" ),
    QStringLiteral( "paleo:paleo_welldist" ),
    QStringLiteral( "paleo:paleo_distance_transform" ),
  };
  for ( const QString &id : stubs )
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

QTEST_MAIN( AlgorithmSpecTests )
#include "tst_algorithm_spec.moc"
