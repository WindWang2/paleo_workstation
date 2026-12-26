// 层：数据
// algorithms/processingspecs.cpp — #986：Processing 算法的单一绑定表。
// 这里的 AlgorithmSpec 同时是：
//   1. services/AlgorithmSpecRegistry 的 processing 条目来源；
//   2. PaleoProvider::loadAlgorithms 的注册顺序/工厂来源；
//   3. processingSpecDriven=true 算法的 initAlgorithm 生成输入。
#include "processingspecs.h"

#include "paleoalgorithms.h"
#include "singlefactor/localdirectionalgorithm.h"
#include "singlefactor/structuralalgorithm.h"

#include <QCoreApplication>

#include <initializer_list>
#include <limits>

namespace
{

AlgoPort port( const QString &id, const QString &kind, bool required = true,
               bool hidden = false, const QString &geometryHint = QString(),
               const QString &role = QString() )
{
  AlgoPort p;
  p.id = id;
  p.kind = kind;
  p.required = required;
  p.hidden = hidden;
  p.geometryHint = geometryHint;
  p.role = role;
  return p;
}

AlgoPort featureInput( const QString &id, const QString &label, const QString &geometryHint,
                       bool required = true )
{
  AlgoPort p = port( id, QStringLiteral( "vector" ), required, false, geometryHint );
  p.label = label;
  p.processingType = QStringLiteral( "feature_source" );
  return p;
}

AlgoPort rasterInput( const QString &id, const QString &label, bool required = true )
{
  AlgoPort p = port( id, QStringLiteral( "raster" ), required );
  p.label = label;
  p.processingType = QStringLiteral( "raster_layer" );
  return p;
}

AlgoPort extentInput( const QString &id, const QString &label, bool required = false )
{
  AlgoPort p = port( id, QStringLiteral( "scalar" ), required );
  p.label = label;
  p.processingType = QStringLiteral( "extent" );
  return p;
}

AlgoPort rasterOutput( const QString &id, const QString &label )
{
  AlgoPort p = port( id, QStringLiteral( "raster" ) );
  p.label = label;
  p.processingType = QStringLiteral( "raster_destination" );
  return p;
}

AlgoPort vectorOutput( const QString &id, const QString &label )
{
  AlgoPort p = port( id, QStringLiteral( "vector" ) );
  p.label = label;
  p.processingType = QStringLiteral( "vector_destination" );
  return p;
}

AlgoPort stringOutput( const QString &id, const QString &label )
{
  AlgoPort p = port( id, QStringLiteral( "string" ), false );
  p.label = label;
  p.processingType = QStringLiteral( "output_string" );
  return p;
}

AlgorithmParamField paramString( const QString &key, const QString &label = QString(),
                                 const QString &def = QString(), bool required = false )
{
  AlgorithmParamField f;
  f.key = key;
  f.label = label.isEmpty() ? key : label;
  f.type = AlgorithmParamField::String;
  f.defaultValue = def;
  f.required = required;
  return f;
}

AlgorithmParamField paramInt( const QString &key, const QString &label, int def,
                              bool hasMin = false, double minV = 0, bool hasMax = false,
                              double maxV = 0 )
{
  AlgorithmParamField f;
  f.key = key;
  f.label = label.isEmpty() ? key : label;
  f.type = AlgorithmParamField::Int;
  f.defaultValue = def;
  f.hasMin = hasMin;
  f.minValue = minV;
  f.hasMax = hasMax;
  f.maxValue = maxV;
  return f;
}

AlgorithmParamField paramDouble( const QString &key, const QString &label, double def,
                                 bool hasMin = false, double minV = 0, bool hasMax = false,
                                 double maxV = 0, int decimals = 2 )
{
  AlgorithmParamField f;
  f.key = key;
  f.label = label.isEmpty() ? key : label;
  f.type = AlgorithmParamField::Double;
  f.defaultValue = def;
  f.hasMin = hasMin;
  f.minValue = minV;
  f.hasMax = hasMax;
  f.maxValue = maxV;
  f.decimals = decimals;
  return f;
}

AlgorithmParamField paramKey( const QString &key, AlgorithmParamField::Type type =
                                                     AlgorithmParamField::Double )
{
  AlgorithmParamField f;
  f.key = key;
  f.label = key;
  f.type = type;
  return f;
}

void processingHint( AlgorithmParamField &field, const QString &label, bool optional = false,
                     bool multiLine = false )
{
  field.processingLabel = label;
  field.processingOptional = optional;
  field.processingMultiLine = multiLine;
}

void explicitProcessingDefault( AlgorithmParamField &field, const QVariant &value )
{
  field.hasProcessingDefaultValue = true;
  field.processingDefaultValue = value;
}

void processingMin( AlgorithmParamField &field, double minimum )
{
  field.processingHasMin = true;
  field.processingMinValue = minimum;
}

void processingRange( AlgorithmParamField &field, double minimum, double maximum )
{
  processingMin( field, minimum );
  field.processingHasMax = true;
  field.processingMaxValue = maximum;
}

AlgorithmParamField processingString( const QString &key, const QString &label,
                                      const QString &def, bool optional = false )
{
  AlgorithmParamField f = paramString( key, QString(), def );
  processingHint( f, label, optional );
  return f;
}

AlgorithmParamField processingField( const QString &key, const QString &label,
                                     const QString &parentParameter,
                                     const QString &dataType = QStringLiteral( "any" ) )
{
  AlgorithmParamField f = paramKey( key, AlgorithmParamField::String );
  f.required = true;
  f.processingType = QStringLiteral( "field" );
  f.processingParentParameter = parentParameter;
  f.processingFieldDataType = dataType;
  processingHint( f, label );
  explicitProcessingDefault( f, QVariant() );
  return f;
}

AlgorithmParamField processingInt( const QString &key, const QString &label, int def )
{
  AlgorithmParamField f = paramInt( key, QString(), def );
  processingHint( f, label );
  return f;
}

AlgorithmParamField processingDouble( const QString &key, const QString &label, double def )
{
  AlgorithmParamField f = paramDouble( key, QString(), def );
  processingHint( f, label );
  return f;
}

AlgorithmParamField processingBool( const QString &key, const QString &label, bool def )
{
  // 通用 AlgorithmParamField 没有 Bool 类型；沿用批1 InList + processingType=boolean
  // 的折中。Processing 构造事实由 processingType/defaultValue 完整表达。
  AlgorithmParamField f = paramKey( key, AlgorithmParamField::InList );
  f.defaultValue = def;
  f.processingType = QStringLiteral( "boolean" );
  processingHint( f, label );
  return f;
}

void appendStringOptions( AlgorithmParamField &field, std::initializer_list<const char *> values )
{
  for ( const char *value : values )
  {
    AlgorithmParamOption option;
    const QString text = QString::fromLatin1( value );
    option.label = text;
    option.value = text;
    field.options.append( option );
  }
}

AlgorithmParamField controlledString( const QString &key, const QString &label, const QString &def,
                                      std::initializer_list<const char *> values )
{
  // Processing 仍按历史构造投影成自由 string；通用契约同时钉住合法词表，
  // 供 schema/agent 校验使用。processAlgorithm 既有入口校验不在本批重写。
  AlgorithmParamField f = paramKey( key, AlgorithmParamField::InList );
  f.defaultValue = def;
  appendStringOptions( f, values );
  f.processingType = QStringLiteral( "string" );
  processingHint( f, label );
  return f;
}

AlgorithmParamField processingEnum( const QString &key, const QString &label,
                                    std::initializer_list<const char *> values, int defaultIndex )
{
  AlgorithmParamField f = paramKey( key, AlgorithmParamField::InList );
  appendStringOptions( f, values );
  if ( defaultIndex >= 0 && defaultIndex < f.options.size() )
    f.defaultValue = f.options.at( defaultIndex ).value;
  f.processingType = QStringLiteral( "enum" );
  processingHint( f, label );
  explicitProcessingDefault( f, defaultIndex );
  return f;
}

void processingOrder( AlgorithmSpec &spec, std::initializer_list<const char *> keys )
{
  spec.processingOrder.clear();
  for ( const char *key : keys )
    spec.processingOrder.append( QString::fromLatin1( key ) );
}

AlgorithmSpec base( const QString &id, const QString &displayName )
{
  AlgorithmSpec s;
  s.id = id;
  s.displayName = displayName;
  s.engine = QStringLiteral( "processing" );
  s.complete = true;
  return s;
}

AlgorithmSpec welldistSpec()
{
  AlgorithmSpec s = base( QStringLiteral( "paleo:paleo_welldist" ),
                          QStringLiteral( "Paleo: Well Distance" ) );
  s.inputs = { featureInput( QStringLiteral( "INPUT" ), QStringLiteral( "Wells (point layer)" ),
                             QStringLiteral( "point" ) ) };
  s.outputs = { rasterOutput( QStringLiteral( "OUTPUT" ), QStringLiteral( "Distance raster" ) ) };
  AlgorithmParamField cell = paramDouble( QStringLiteral( "CELL_SIZE" ), QString(), 1.0, true, 0.0001 );
  processingHint( cell, QStringLiteral( "Cell size (map units)" ) );
  s.params = { cell };
  s.processingSpecDriven = true;
  processingOrder( s, { "INPUT", "CELL_SIZE", "OUTPUT" } );
  return s;
}

AlgorithmSpec distanceTransformSpec()
{
  AlgorithmSpec s = base( QStringLiteral( "paleo:paleo_distance_transform" ),
                          QStringLiteral( "Paleo: Distance Transform" ) );
  s.inputs = {
    featureInput( QStringLiteral( "INPUT" ), QStringLiteral( "Wells (point layer)" ),
                  QStringLiteral( "point" ) ),
    featureInput( QStringLiteral( "CONSTRAINTS" ), QStringLiteral( "Barrier lines (break_line, optional)" ),
                  QStringLiteral( "line" ), false ),
    port( QStringLiteral( "LOCAL_GRID_WKT" ), QStringLiteral( "string" ), false, true ),
  };
  s.outputs = {
    rasterOutput( QStringLiteral( "OUTPUT" ), QStringLiteral( "Distance raster" ) ),
    stringOutput( QStringLiteral( "CONSTRAINT_RECEIPTS" ),
                  QStringLiteral( "Per-constraint consumption receipts (JSON array)" ) ),
  };
  AlgorithmParamField cell = paramDouble( QStringLiteral( "CELL_SIZE" ), QString(), 1.0, true, 0.0001 );
  processingHint( cell, QStringLiteral( "Cell size (map units)" ) );
  s.params = { cell };
  s.processingSpecDriven = true;
  processingOrder( s, { "INPUT", "CONSTRAINTS", "CELL_SIZE", "OUTPUT" } );
  return s;
}

AlgorithmSpec constraintIdwSpec()
{
  AlgorithmSpec s = base( QStringLiteral( "paleo:paleo_constraint_idw" ),
                          QStringLiteral( "Paleo: Constraint IDW" ) );
  s.inputs = {
    featureInput( QStringLiteral( "INPUT" ), QStringLiteral( "Input point layer" ),
                  QStringLiteral( "point" ) ),
    featureInput( QStringLiteral( "CONSTRAINTS" ), QStringLiteral( "Constraint lines (optional)" ),
                  QStringLiteral( "line" ), false ),
    port( QStringLiteral( "LOCAL_GRID_WKT" ), QStringLiteral( "string" ), false, true ),
  };
  s.outputs = {
    rasterOutput( QStringLiteral( "OUTPUT" ), QStringLiteral( "Interpolated raster" ) ),
    stringOutput( QStringLiteral( "CONSTRAINT_RECEIPTS" ),
                  QStringLiteral( "Per-constraint consumption receipts (JSON array)" ) ),
    stringOutput( QStringLiteral( "SAMPLE_RECEIPTS" ),
                  QStringLiteral( "Per-input-point sample receipts: participating or skip reason (JSON array)" ) ),
  };

  AlgorithmParamField field = paramString(
      QStringLiteral( "FIELD" ), QCoreApplication::translate( "AlgorithmSpec", "Z 值字段名" ),
      QStringLiteral( "z" ), true );
  field.processingType = QStringLiteral( "field" );
  field.processingParentParameter = QStringLiteral( "INPUT" );
  field.processingFieldDataType = QStringLiteral( "numeric" );
  processingHint( field, QStringLiteral( "Z value field" ) );
  explicitProcessingDefault( field, QVariant() );

  AlgorithmParamField facies = paramInt(
      QStringLiteral( "FACIES_CODE" ), QCoreApplication::translate( "AlgorithmSpec", "相代码（元数据）" ),
      1, true, 0.0, true, 99.0 );
  // schema/UI 沿用既有默认值 1；缺席语义是“不写元数据”，由
  // applyDefaultWhenAbsent=false 表达。Processing 的历史构造默认仍是空，
  // 因此显式登记投影默认覆盖。
  facies.applyDefaultWhenAbsent = false;
  processingHint( facies, QStringLiteral( "Facies code (metadata)" ), true );
  explicitProcessingDefault( facies, QVariant() );

  AlgorithmParamField cell = paramDouble(
      QStringLiteral( "CELL_SIZE" ), QCoreApplication::translate( "AlgorithmSpec", "网格单元大小" ),
      1.0, true, 0.0001, false, 0.0, 4 );
  processingHint( cell, QStringLiteral( "Cell size (map units)" ) );

  AlgorithmParamField aniso = paramDouble(
      QStringLiteral( "ANISO_RATIO" ), QCoreApplication::translate( "AlgorithmSpec", "各向异性比（沿方向线）" ),
      2.0, true, 0.0, true, 1000.0, 2 );
  processingHint( aniso, QStringLiteral( "Anisotropy ratio along direction lines (>= 1, only used when direction_line constraints exist)" ), true );
  processingMin( aniso, 0.0 );

  s.params = { field, facies, cell, aniso };
  s.processingSpecDriven = true;
  processingOrder( s, { "INPUT", "FIELD", "CONSTRAINTS", "FACIES_CODE", "CELL_SIZE", "ANISO_RATIO", "OUTPUT" } );

  // 1:1 agent capability 也从同一份 spec 派生（原 capabilityspec.cpp 首表手抄行）。
  s.executionShape = AlgorithmExecutionShape::GlobalNode;
  s.reproducibility = AlgorithmReproducibility::Deterministic;
  s.cancelSupported = true;
  s.capability.capabilityId = QStringLiteral( "constraint.idw" );
  s.capability.kind = CapabilityKind::Compute;
  s.capability.exposure = CapabilityExposure::Callable;
  s.capability.exposureReason = QStringLiteral( "parameter contract is shared; the numeric kernel remains ConstraintIDWAlgorithm" );
  s.capability.aliases = { QStringLiteral( "paleo.constraint_idw" ) };
  return s;
}

AlgorithmSpec localDirectionIdwSpec()
{
  AlgorithmSpec s = base( QStringLiteral( "paleo:paleo_local_direction_idw" ),
                          QStringLiteral( "Paleo: Local Direction IDW" ) );
  s.inputs = {
    featureInput( QStringLiteral( "INPUT" ), QStringLiteral( "Wells (point layer)" ),
                  QStringLiteral( "point" ) ),
    featureInput( QStringLiteral( "CONSTRAINTS" ), QStringLiteral( "Constraint lines (optional)" ),
                  QStringLiteral( "line" ), false ),
    extentInput( QStringLiteral( "EXTENT" ), QStringLiteral( "Output extent (optional)" ) ),
    port( QStringLiteral( "LOCAL_GRID_WKT" ), QStringLiteral( "string" ), false, true ),
  };
  s.outputs = { rasterOutput( QStringLiteral( "OUTPUT" ), QStringLiteral( "Analysis raster" ) ) };
  s.params = {
    processingField( QStringLiteral( "FIELD" ), QStringLiteral( "Numeric field" ),
                     QStringLiteral( "INPUT" ), QStringLiteral( "numeric" ) ),
    processingDouble( QStringLiteral( "CELL_SIZE" ), QStringLiteral( "Cell size (map units)" ), 1.0 ),
    processingDouble( QStringLiteral( "POWER" ), QStringLiteral( "IDW power (finite and > 0)" ), 2.0 ),
    controlledString( QStringLiteral( "COVERAGE" ), QStringLiteral( "well_supported or domain_extrapolation" ),
                      QStringLiteral( "well_supported" ), { "well_supported", "domain_extrapolation" } ),
    processingBool( QStringLiteral( "CLUSTER" ), QStringLiteral( "Well-cluster locality" ), false ),
    processingBool( QStringLiteral( "LOCAL_GRID" ),
                    QStringLiteral( "Allow an empty CRS as a local engineering grid" ), false ),
    processingBool( QStringLiteral( "REQUIRE_FULL_COVERAGE" ),
                    QStringLiteral( "Fail when a hard compartment has no well" ), false ),
    processingBool( QStringLiteral( "PERCENT_TO_FRACTION" ),
                    QStringLiteral( "Convert percent values to fractions" ), false ),
    processingInt( QStringLiteral( "MIN_POINTS" ), QStringLiteral( "Minimum samples" ), 3 ),
    processingInt( QStringLiteral( "MAX_POINTS" ), QStringLiteral( "Smooth truncation count (0 = no cap)" ), 12 ),
    processingDouble( QStringLiteral( "SEARCH_RADIUS" ), QStringLiteral( "Search radius (0 = automatic)" ), 0.0 ),
    controlledString( QStringLiteral( "METHOD" ), QStringLiteral( "local_direction_idw or kriging" ),
                      QStringLiteral( "local_direction_idw" ), { "local_direction_idw", "kriging" } ),
    controlledString( QStringLiteral( "VARIAGRAM_MODEL" ), QStringLiteral( "spherical | exponential | gaussian" ),
                      QStringLiteral( "spherical" ), { "spherical", "exponential", "gaussian" } ),
    processingDouble( QStringLiteral( "NUGGET" ), QStringLiteral( "Nugget (0 = automatic fit)" ), 0.0 ),
    processingDouble( QStringLiteral( "SILL" ), QStringLiteral( "Partial sill (0 = automatic fit)" ), 0.0 ),
    processingDouble( QStringLiteral( "RANGE" ), QStringLiteral( "Variogram range (0 = automatic fit)" ), 0.0 ),
    processingDouble( QStringLiteral( "VARIAGRAM_AZIMUTH" ),
                      QStringLiteral( "Range azimuth in degrees (-1 = omnidirectional)" ), -1.0 ),
    processingInt( QStringLiteral( "KRIGING_MAX_POINTS" ),
                   QStringLiteral( "Kriging neighbourhood K (0 = all samples)" ), 16 ),
    processingString( QStringLiteral( "VALUE_UNIT" ), QStringLiteral( "Value unit (optional)" ),
                      QString(), true ),
  };
  s.processingSpecDriven = true;
  processingOrder( s, { "INPUT", "FIELD", "CONSTRAINTS", "CELL_SIZE", "POWER", "COVERAGE",
                        "CLUSTER", "LOCAL_GRID", "REQUIRE_FULL_COVERAGE", "PERCENT_TO_FRACTION",
                        "MIN_POINTS", "MAX_POINTS", "SEARCH_RADIUS", "METHOD", "VARIAGRAM_MODEL",
                        "NUGGET", "SILL", "RANGE", "VARIAGRAM_AZIMUTH", "KRIGING_MAX_POINTS",
                        "VALUE_UNIT", "EXTENT", "OUTPUT" } );
  return s;
}

AlgorithmSpec structuralIdwSpec()
{
  AlgorithmSpec s = base( QStringLiteral( "paleo:paleo_structural_idw" ),
                          QStringLiteral( "Paleo: Structural IDW" ) );
  s.inputs = {
    featureInput( QStringLiteral( "WELLS" ), QStringLiteral( "Wells (point layer)" ),
                  QStringLiteral( "point" ) ),
    featureInput( QStringLiteral( "BOUNDARY" ), QStringLiteral( "Mapping boundary (polygon/closed line)" ),
                  QStringLiteral( "any" ) ),
    featureInput( QStringLiteral( "INTERPOLATION_AREA" ), QStringLiteral( "Interpolation area (optional)" ),
                  QStringLiteral( "any" ), false ),
    featureInput( QStringLiteral( "CONSTRAINTS" ), QStringLiteral( "Constraint lines (optional)" ),
                  QStringLiteral( "line" ), false ),
    port( QStringLiteral( "LOCAL_GRID_WKT" ), QStringLiteral( "string" ), false, true ),
  };
  s.outputs = { rasterOutput( QStringLiteral( "OUTPUT" ), QStringLiteral( "Analysis raster" ) ) };
  s.params = {
    processingString( QStringLiteral( "WELL_ID_FIELD" ), QStringLiteral( "Well id field name" ),
                      QStringLiteral( "well_id" ), true ),
    processingField( QStringLiteral( "VALUE_FIELD" ), QStringLiteral( "Value field" ),
                     QStringLiteral( "WELLS" ), QStringLiteral( "any" ) ),
    processingString( QStringLiteral( "FACTOR_NAME" ), QStringLiteral( "Factor name alias (optional)" ),
                      QString(), true ),
    processingEnum( QStringLiteral( "FACTOR_MODE" ), QStringLiteral( "Factor mode" ),
                    { "direct", "ratio" }, 0 ),
    processingString( QStringLiteral( "NUMERATOR_FIELD" ), QStringLiteral( "Ratio numerator field" ),
                      QString(), true ),
    processingString( QStringLiteral( "DENOMINATOR_FIELD" ), QStringLiteral( "Ratio denominator field" ),
                      QString(), true ),
    processingEnum( QStringLiteral( "VALUE_RANGE" ), QStringLiteral( "Value range" ),
                    { "ratio_0_1", "data" }, 0 ),
    processingInt( QStringLiteral( "GRID_RESOLUTION" ), QStringLiteral( "Grid resolution" ), 339 ),
    processingDouble( QStringLiteral( "POWER" ), QStringLiteral( "IDW power" ), 2.0 ),
    processingInt( QStringLiteral( "MIN_POINTS" ), QStringLiteral( "Minimum samples (non-extend)" ), 3 ),
    processingInt( QStringLiteral( "MAX_POINTS" ), QStringLiteral( "Max samples (non-extend, 0 = all)" ), 12 ),
    processingDouble( QStringLiteral( "SEARCH_RADIUS" ),
                      QStringLiteral( "Search radius (non-extend, 0 = auto)" ), 0.0 ),
    processingBool( QStringLiteral( "EXTEND_TO_BOUNDARY" ), QStringLiteral( "Extend trend to boundary" ), true ),
    processingBool( QStringLiteral( "INCLUDE_BOUNDARY_NODES" ), QStringLiteral( "Include domain boundary nodes" ), false ),
    processingBool( QStringLiteral( "ENABLE_BARRIERS" ), QStringLiteral( "Enable barriers" ), true ),
    processingBool( QStringLiteral( "ENABLE_DIRECTIONS" ), QStringLiteral( "Enable direction lines" ), true ),
    processingDouble( QStringLiteral( "INTERPRETIVE_STRENGTH" ),
                      QStringLiteral( "Interpretive boundary strength" ), 0.35 ),
    processingDouble( QStringLiteral( "BARRIER_BUFFER" ), QStringLiteral( "Barrier buffer distance" ), 150.0 ),
    processingBool( QStringLiteral( "BARRIER_BUFFER_AUTO" ), QStringLiteral( "Auto barrier buffer" ), false ),
    processingDouble( QStringLiteral( "BARRIER_SHAPE_RADIUS" ), QStringLiteral( "Barrier shape radius" ), 0.0 ),
    processingDouble( QStringLiteral( "BARRIER_SHAPE_STRENGTH" ), QStringLiteral( "Barrier shape strength" ), 1.0 ),
    processingBool( QStringLiteral( "BARRIER_EXTEND" ), QStringLiteral( "Extend barrier tips" ), true ),
    processingDouble( QStringLiteral( "BARRIER_EXTENSION_LIMIT" ),
                      QStringLiteral( "Barrier extension limit (-1 = to boundary)" ), -1.0 ),
    processingDouble( QStringLiteral( "CONTOUR_STOP_BUFFER" ),
                      QStringLiteral( "Contour stop buffer (-1 = auto)" ), -1.0 ),
    processingBool( QStringLiteral( "CLUSTER" ), QStringLiteral( "Well-cluster locality" ), true ),
    processingBool( QStringLiteral( "LOCAL_GRID" ), QStringLiteral( "Allow an empty CRS as a local grid" ), false ),
  };
  s.processingSpecDriven = true;
  processingOrder( s, { "WELLS", "WELL_ID_FIELD", "VALUE_FIELD", "FACTOR_NAME", "FACTOR_MODE",
                        "NUMERATOR_FIELD", "DENOMINATOR_FIELD", "VALUE_RANGE", "BOUNDARY",
                        "INTERPOLATION_AREA", "CONSTRAINTS", "GRID_RESOLUTION", "POWER",
                        "MIN_POINTS", "MAX_POINTS", "SEARCH_RADIUS", "EXTEND_TO_BOUNDARY",
                        "INCLUDE_BOUNDARY_NODES", "ENABLE_BARRIERS", "ENABLE_DIRECTIONS",
                        "INTERPRETIVE_STRENGTH", "BARRIER_BUFFER", "BARRIER_BUFFER_AUTO",
                        "BARRIER_SHAPE_RADIUS",
                        "BARRIER_SHAPE_STRENGTH", "BARRIER_EXTEND", "BARRIER_EXTENSION_LIMIT",
                        "CONTOUR_STOP_BUFFER", "CLUSTER", "LOCAL_GRID", "OUTPUT" } );
  return s;
}

AlgorithmSpec surferIdwSpec()
{
  AlgorithmSpec s = base( QStringLiteral( "paleo:paleo_surfer_idw" ),
                          QStringLiteral( "Paleo: Surfer IDW" ) );
  s.inputs = {
    featureInput( QStringLiteral( "INPUT" ), QStringLiteral( "Wells (point layer)" ),
                  QStringLiteral( "point" ) ),
    featureInput( QStringLiteral( "CONSTRAINTS" ), QStringLiteral( "Constraint lines (optional)" ),
                  QStringLiteral( "line" ), false ),
    extentInput( QStringLiteral( "EXTENT" ), QStringLiteral( "Output extent (optional)" ) ),
    port( QStringLiteral( "LOCAL_GRID_WKT" ), QStringLiteral( "string" ), false, true ),
  };
  s.outputs = { rasterOutput( QStringLiteral( "OUTPUT" ), QStringLiteral( "Analysis raster" ) ) };
  s.params = {
    processingField( QStringLiteral( "FIELD" ), QStringLiteral( "Numeric field" ),
                     QStringLiteral( "INPUT" ), QStringLiteral( "numeric" ) ),
    processingDouble( QStringLiteral( "CELL_SIZE" ), QStringLiteral( "Cell size (map units)" ), 1.0 ),
    processingDouble( QStringLiteral( "POWER" ), QStringLiteral( "IDW power (finite and > 0)" ), 2.0 ),
    controlledString( QStringLiteral( "COVERAGE" ), QStringLiteral( "well_supported or domain_extrapolation" ),
                      QStringLiteral( "well_supported" ), { "well_supported", "domain_extrapolation" } ),
    processingBool( QStringLiteral( "LOCAL_GRID" ),
                    QStringLiteral( "Allow an empty CRS as a local engineering grid" ), false ),
    processingBool( QStringLiteral( "PERCENT_TO_FRACTION" ),
                    QStringLiteral( "Convert percent values to fractions" ), false ),
    processingInt( QStringLiteral( "MIN_POINTS" ), QStringLiteral( "Minimum samples (well_supported only)" ), 3 ),
    processingInt( QStringLiteral( "MAX_POINTS" ), QStringLiteral( "Smooth truncation count (0 = no cap)" ), 12 ),
    processingDouble( QStringLiteral( "SEARCH_RADIUS" ),
                      QStringLiteral( "Search radius (0 = step*60 default)" ), 0.0 ),
    processingDouble( QStringLiteral( "ANISOTROPY_RATIO" ), QStringLiteral( "Anisotropy ratio (>=1, 1 = off)" ), 1.0 ),
    processingDouble( QStringLiteral( "ANISOTROPY_ANGLE" ), QStringLiteral( "Anisotropy angle in degrees" ), 0.0 ),
    processingString( QStringLiteral( "VALUE_UNIT" ), QStringLiteral( "Value unit (optional)" ),
                      QString(), true ),
  };
  s.processingSpecDriven = true;
  processingOrder( s, { "INPUT", "FIELD", "CONSTRAINTS", "CELL_SIZE", "POWER", "COVERAGE",
                        "LOCAL_GRID", "PERCENT_TO_FRACTION", "MIN_POINTS", "MAX_POINTS",
                        "SEARCH_RADIUS", "ANISOTROPY_RATIO", "ANISOTROPY_ANGLE", "VALUE_UNIT",
                        "EXTENT", "OUTPUT" } );
  return s;
}

AlgorithmSpec cartographicWorkSpec()
{
  AlgorithmSpec s = base( QStringLiteral( "paleo:paleo_cartographic_work" ),
                          QStringLiteral( "Paleo: Cartographic Work" ) );
  s.inputs = {
    rasterInput( QStringLiteral( "INPUT" ), QStringLiteral( "Analysis raster" ) ),
    featureInput( QStringLiteral( "CONSTRAINTS" ), QStringLiteral( "Cartographic lines (optional)" ),
                  QStringLiteral( "line" ), false ),
  };
  s.outputs = { rasterOutput( QStringLiteral( "OUTPUT" ), QStringLiteral( "Cartographic work raster" ) ) };

  AlgorithmParamField levels = paramKey( QStringLiteral( "LEVELS" ), AlgorithmParamField::String );
  levels.required = true;
  processingHint( levels, QStringLiteral( "Comma-separated finite contour levels" ) );
  AlgorithmParamField transition = paramDouble( QStringLiteral( "TRANSITION" ), QString(), 0.0, true, 0.0 );
  processingHint( transition, QStringLiteral( "Transition distance (0 = kernel default)" ), true );
  processingMin( transition, 0.0 );
  s.params = { levels, transition };
  s.processingSpecDriven = true;
  processingOrder( s, { "INPUT", "CONSTRAINTS", "LEVELS", "TRANSITION", "OUTPUT" } );
  return s;
}

AlgorithmSpec faciesFusionSpec()
{
  AlgorithmSpec s = base( QStringLiteral( "paleo:paleo_facies_fusion" ),
                          QStringLiteral( "Paleo: Facies Fusion" ) );
  AlgoPort inputs = rasterInput( QStringLiteral( "INPUTS" ),
                                 QStringLiteral( "Input facies rasters (priority order)" ) );
  inputs.processingType = QStringLiteral( "multiple_layers" );
  inputs.cardinalityMin = 1;
  inputs.cardinalityMax = std::numeric_limits<int>::max();
  s.inputs = { inputs };
  s.outputs = { rasterOutput( QStringLiteral( "OUTPUT" ), QStringLiteral( "Fused facies raster" ) ) };
  s.params = {};
  s.processingSpecDriven = true;
  processingOrder( s, { "INPUTS", "OUTPUT" } );
  return s;
}

AlgorithmSpec geologicalSmoothingSpec()
{
  AlgorithmSpec s = base( QStringLiteral( "paleo:paleo_geological_smoothing" ),
                          QStringLiteral( "Paleo: Geological Smoothing" ) );
  s.inputs = { rasterInput( QStringLiteral( "INPUT" ), QStringLiteral( "Input coded raster" ) ) };
  s.outputs = { rasterOutput( QStringLiteral( "OUTPUT" ), QStringLiteral( "Smoothed raster" ) ) };
  AlgorithmParamField passes = paramInt(
      QStringLiteral( "PASSES" ), QCoreApplication::translate( "AlgorithmSpec", "滤波次数" ),
      1, true, 0.0, true, 99.0 );
  processingHint( passes, QStringLiteral( "Filter passes" ) );
  processingMin( passes, 0.0 );
  s.params = { passes };
  s.processingSpecDriven = true;
  processingOrder( s, { "INPUT", "PASSES", "OUTPUT" } );
  return s;
}

AlgorithmSpec isopachSpec()
{
  AlgorithmSpec s = base( QStringLiteral( "paleo:paleo_isopach" ), QStringLiteral( "Paleo: Isopach" ) );
  s.inputs = {
    rasterInput( QStringLiteral( "INPUT_TOP" ), QStringLiteral( "Top structural surface (elevation-positive-upward; swap for depth-downward)" ) ),
    rasterInput( QStringLiteral( "INPUT_BASE" ), QStringLiteral( "Base structural surface (elevation-positive-upward; swap for depth-downward)" ) ),
    port( QStringLiteral( "LOCAL_GRID_WKT" ), QStringLiteral( "string" ), false, true ),
  };
  s.outputs = { rasterOutput( QStringLiteral( "OUTPUT" ), QStringLiteral( "Thickness (isopach) raster" ) ) };
  AlgorithmParamField negative = paramKey( QStringLiteral( "NEGATIVE_TO_NODATA" ), AlgorithmParamField::InList );
  negative.processingType = QStringLiteral( "boolean" );
  processingHint( negative, QStringLiteral( "Mask inverted thickness (base above top) to nodata" ) );
  explicitProcessingDefault( negative, false );
  s.params = { negative };
  s.processingSpecDriven = true;
  processingOrder( s, { "INPUT_TOP", "INPUT_BASE", "NEGATIVE_TO_NODATA", "OUTPUT" } );
  return s;
}

AlgorithmSpec minCurvatureSpec()
{
  AlgorithmSpec s = base( QStringLiteral( "paleo:paleo_min_curvature" ),
                          QStringLiteral( "Paleo: Min Curvature" ) );
  s.inputs = {
    featureInput( QStringLiteral( "INPUT" ), QStringLiteral( "Input point layer" ),
                  QStringLiteral( "point" ) ),
    featureInput( QStringLiteral( "CONSTRAINTS" ), QStringLiteral( "Constraint lines (optional)" ),
                  QStringLiteral( "line" ), false ),
    port( QStringLiteral( "LOCAL_GRID_WKT" ), QStringLiteral( "string" ), false, true ),
  };
  s.outputs = {
    rasterOutput( QStringLiteral( "OUTPUT" ), QStringLiteral( "Gridded surface raster" ) ),
    stringOutput( QStringLiteral( "CONSTRAINT_RECEIPTS" ),
                  QStringLiteral( "Per-constraint consumption receipts (JSON array)" ) ),
  };

  AlgorithmParamField field = paramString( QStringLiteral( "FIELD" ), QString(), QStringLiteral( "z" ), true );
  field.processingType = QStringLiteral( "field" );
  field.processingParentParameter = QStringLiteral( "INPUT" );
  field.processingFieldDataType = QStringLiteral( "numeric" );
  processingHint( field, QStringLiteral( "Z value field" ) );
  explicitProcessingDefault( field, QVariant() );

  AlgorithmParamField tension = paramDouble( QStringLiteral( "TENSION" ), QString(), 0.0 );
  processingHint( tension, QStringLiteral( "Tension T in [0,1): 0 = minimum curvature, larger suppresses overshoot" ), true );
  explicitProcessingDefault( tension, 0.25 );
  processingRange( tension, 0.0, 0.999 );
  AlgorithmParamField sweeps = paramInt( QStringLiteral( "MAX_SWEEPS" ), QString(), 0 );
  processingHint( sweeps, QStringLiteral( "Iteration sweep limit" ), true );
  explicitProcessingDefault( sweeps, 500 );
  processingMin( sweeps, 1.0 );
  AlgorithmParamField cell = paramDouble( QStringLiteral( "CELL_SIZE" ), QString(), 1.0, true, 0.0001 );
  processingHint( cell, QStringLiteral( "Cell size (map units)" ) );
  processingMin( cell, 1e-9 );
  s.params = { field, tension, sweeps, cell };
  s.processingSpecDriven = true;
  processingOrder( s, { "INPUT", "FIELD", "CONSTRAINTS", "TENSION", "MAX_SWEEPS", "CELL_SIZE", "OUTPUT" } );
  return s;
}

AlgorithmSpec faciesPolygonizeSpec()
{
  AlgorithmSpec s = base( QStringLiteral( "paleo:paleo_facies_polygonize" ),
                          QStringLiteral( "Paleo: Facies Polygonize" ) );
  s.inputs = {
    rasterInput( QStringLiteral( "INPUT" ), QStringLiteral( "Classified facies raster" ) ),
    featureInput( QStringLiteral( "CONSTRAINTS" ), QStringLiteral( "Constraint lines, polygons, or points" ),
                  QStringLiteral( "any" ), false ),
  };
  s.outputs = { vectorOutput( QStringLiteral( "OUTPUT" ), QStringLiteral( "Facies polygons" ) ) };

  AlgorithmParamField smooth = paramInt( QStringLiteral( "SMOOTH" ), QString(), 1, true, 0, true, 10 );
  processingHint( smooth, QStringLiteral( "Majority smoothing passes (3×3)" ), true );
  processingRange( smooth, 0.0, 10.0 );
  AlgorithmParamField minCells = paramInt( QStringLiteral( "MIN_CELLS" ), QString(), 4, true, 0 );
  processingHint( minCells, QStringLiteral( "Minimum part size (cells)" ), true );
  processingMin( minCells, 0.0 );
  AlgorithmParamField minFraction = paramDouble( QStringLiteral( "MIN_FRACTION" ), QString(), 0.0025, true, 0, true, 1, 4 );
  processingHint( minFraction, QStringLiteral( "Minimum part size (fraction of same-class median component)" ), true );
  processingRange( minFraction, 0.0, 1.0 );
  AlgorithmParamField minArea = paramDouble( QStringLiteral( "MIN_AREA" ), QString(), 0.0, true, 0 );
  processingHint( minArea, QStringLiteral( "Minimum part area (map units²)" ), true );
  processingMin( minArea, 0.0 );
  AlgorithmParamField simplify = paramDouble( QStringLiteral( "SIMPLIFY" ), QString(), 0.0, true, 0 );
  processingHint( simplify, QStringLiteral( "Coverage simplify tolerance" ), true );
  processingMin( simplify, 0.0 );
  AlgorithmParamField boundarySmooth = paramInt( QStringLiteral( "BOUNDARY_SMOOTH" ), QString(), 2, true, 0, true, 5 );
  processingHint( boundarySmooth, QStringLiteral( "Boundary smoothing passes (Chaikin)" ), true );
  processingRange( boundarySmooth, 0.0, 5.0 );
  AlgorithmParamField snap = paramDouble( QStringLiteral( "SNAP_TOLERANCE" ), QString(), 0.0, true, 0 );
  processingHint( snap, QStringLiteral( "Constraint snap distance" ), true );
  processingMin( snap, 0.0 );
  AlgorithmParamField angle = paramDouble( QStringLiteral( "ANGLE_TOLERANCE" ), QString(), 15.0, true, 0, true, 90 );
  processingHint( angle, QStringLiteral( "Constraint angle tolerance (degrees)" ), true );
  processingRange( angle, 0.0, 90.0 );
  AlgorithmParamField ranges = paramKey( QStringLiteral( "VALUE_RANGES" ), AlgorithmParamField::String );
  processingHint( ranges, QStringLiteral( "Class value ranges JSON ({code: [min, max]})" ), true, true );

  s.params = { smooth, minCells, minFraction, minArea, simplify, boundarySmooth, snap, angle, ranges };
  s.processingSpecDriven = true;
  processingOrder( s, { "INPUT", "SMOOTH", "MIN_CELLS", "MIN_FRACTION", "MIN_AREA", "SIMPLIFY",
                        "BOUNDARY_SMOOTH", "SNAP_TOLERANCE", "ANGLE_TOLERANCE", "VALUE_RANGES",
                        "CONSTRAINTS", "OUTPUT" } );
  return s;
}

template <typename Algorithm>
Algorithm *createAlgorithm()
{
  return new Algorithm();
}

} // namespace

namespace paleo::processing
{

const QVector<AlgorithmBinding> &bindings()
{
  static const QVector<AlgorithmBinding> kBindings = {
    { welldistSpec(), &createAlgorithm<PaleoWellDistanceAlgorithm> },
    { distanceTransformSpec(), &createAlgorithm<PaleoDistanceTransformAlgorithm> },
    { constraintIdwSpec(), &createAlgorithm<ConstraintIDWAlgorithm> },
    { localDirectionIdwSpec(), &createAlgorithm<LocalDirectionIdwAlgorithm> },
    { structuralIdwSpec(), &createAlgorithm<StructuralIdwAlgorithm> },
    { surferIdwSpec(), &createAlgorithm<SurferIdwAlgorithm> },
    { cartographicWorkSpec(), &createAlgorithm<CartographicWorkAlgorithm> },
    { faciesFusionSpec(), &createAlgorithm<FaciesFusionAlgorithm> },
    { geologicalSmoothingSpec(), &createAlgorithm<GeologicalSmoothingAlgorithm> },
    { isopachSpec(), &createAlgorithm<IsopachAlgorithm> },
    { minCurvatureSpec(), &createAlgorithm<MinimumCurvatureAlgorithm> },
    { faciesPolygonizeSpec(), &createAlgorithm<FaciesPolygonizeAlgorithm> },
  };
  return kBindings;
}

QVector<AlgorithmSpec> specs()
{
  // 绑定表顺序是 provider 注册顺序；services/AlgorithmSpecRegistry 的
  // processing 前缀顺序则是另一个既有 agent/UI 可见面。保留旧注册表顺序，
  // 未来新增条目按绑定顺序排在后，避免把目录顺序意外变成 provider 顺序。
  QVector<AlgorithmSpec> unordered;
  unordered.reserve( bindings().size() );
  for ( const AlgorithmBinding &binding : bindings() )
    unordered.append( binding.spec );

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
  QVector<AlgorithmSpec> out;
  out.reserve( unordered.size() );
  for ( const QString &id : historicalRegistryOrder )
  {
    for ( int i = 0; i < unordered.size(); ++i )
    {
      if ( unordered.at( i ).id == id )
      {
        out.append( unordered.at( i ) );
        unordered.removeAt( i );
        break;
      }
    }
  }
  for ( const AlgorithmSpec &spec : unordered )
    out.append( spec );
  return out;
}

const AlgorithmSpec *specFor( const QString &algorithmId )
{
  for ( const AlgorithmBinding &binding : bindings() )
  {
    if ( binding.spec.id == algorithmId )
      return &binding.spec;
  }
  return nullptr;
}

} // namespace paleo::processing
