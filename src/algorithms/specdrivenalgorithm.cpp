// 层：数据
// algorithms/specdrivenalgorithm.cpp — AlgorithmSpec → QgsProcessingParameter/Output。
// 生成面只覆盖静态声明所需的参数类：feature source / raster layer /
// multiple raster layers / extent / number / string / boolean / enum / field /
// raster/vector destination / string diagnostic output。遇到词表外类型如实失败，不静默降级。
#include "paleoalgorithms.h"

#include "processingspecs.h"
#include "../domain/algorithmspeccontract.h"

#include <qgsexception.h>
#include <qgsprocessingalgorithm.h>
#include <qgsprocessingoutputs.h>
#include <qgsprocessingparameters.h>

#include <QSet>

#include <limits>
#include <memory>

namespace
{

QString portLabel( const AlgoPort &port )
{
  return port.label.isEmpty() ? port.id : port.label;
}

QString paramLabel( const AlgorithmParamField &field )
{
  if ( !field.processingLabel.isEmpty() )
    return field.processingLabel;
  return field.label.isEmpty() ? field.key : field.label;
}

QVariant processingDefault( const AlgorithmParamField &field )
{
  return field.hasProcessingDefaultValue ? field.processingDefaultValue : field.defaultValue;
}

Qgis::ProcessingSourceType vectorSourceType( const QString &geometryHint )
{
  if ( geometryHint == QLatin1String( "point" ) )
    return Qgis::ProcessingSourceType::VectorPoint;
  if ( geometryHint == QLatin1String( "line" ) )
    return Qgis::ProcessingSourceType::VectorLine;
  if ( geometryHint == QLatin1String( "polygon" ) )
    return Qgis::ProcessingSourceType::VectorPolygon;
  return Qgis::ProcessingSourceType::VectorAnyGeometry;
}

QgsProcessingParameterDefinition *inputDefinition( const AlgoPort &port, QString *error )
{
  const QString type = port.processingType.isEmpty()
                           ? ( port.kind == QLatin1String( "vector" ) ? QStringLiteral( "feature_source" )
                                                                        : QStringLiteral( "raster_layer" ) )
                           : port.processingType;
  if ( type == QLatin1String( "feature_source" ) )
  {
    return new QgsProcessingParameterFeatureSource(
        port.id, portLabel( port ), QList<int>() << static_cast<int>( vectorSourceType( port.geometryHint ) ),
        QVariant(), !port.required );
  }
  if ( type == QLatin1String( "extent" ) )
  {
    return new QgsProcessingParameterExtent( port.id, portLabel( port ), QVariant(), !port.required );
  }
  if ( type == QLatin1String( "raster_layer" ) )
  {
    return new QgsProcessingParameterRasterLayer( port.id, portLabel( port ), QVariant(), !port.required );
  }
  if ( type == QLatin1String( "multiple_layers" ) )
  {
    auto *definition = new QgsProcessingParameterMultipleLayers(
        port.id, portLabel( port ), Qgis::ProcessingSourceType::Raster, QVariant(), !port.required );
    definition->setMinimumNumberInputs( port.effectiveCardinalityMin() );
    return definition;
  }
  if ( error )
    *error = QStringLiteral( "unsupported Processing input type '%1' for %2" ).arg( type, port.id );
  return nullptr;
}

Qgis::ProcessingFieldParameterDataType fieldDataType( const QString &name )
{
  if ( name == QLatin1String( "numeric" ) )
    return Qgis::ProcessingFieldParameterDataType::Numeric;
  if ( name == QLatin1String( "string" ) )
    return Qgis::ProcessingFieldParameterDataType::String;
  return Qgis::ProcessingFieldParameterDataType::Any;
}

QgsProcessingParameterDefinition *paramDefinition( const AlgorithmParamField &field, QString *error )
{
  QString type = field.processingType;
  if ( type.isEmpty() )
  {
    if ( field.type == AlgorithmParamField::Int || field.type == AlgorithmParamField::Double )
      type = QStringLiteral( "number" );
    else
      type = QStringLiteral( "string" );
  }

  if ( type == QLatin1String( "number" ) )
  {
    const auto numberType = field.type == AlgorithmParamField::Int
                                ? Qgis::ProcessingNumberParameterType::Integer
                                : Qgis::ProcessingNumberParameterType::Double;
    const double minimum = field.processingHasMin ? field.processingMinValue
                                                    : std::numeric_limits<double>::lowest() + 1.0;
    const double maximum = field.processingHasMax ? field.processingMaxValue
                                                    : std::numeric_limits<double>::max();
    return new QgsProcessingParameterNumber( field.key, paramLabel( field ), numberType,
                                             processingDefault( field ), field.processingOptional,
                                             minimum, maximum );
  }
  if ( type == QLatin1String( "string" ) )
  {
    return new QgsProcessingParameterString( field.key, paramLabel( field ), processingDefault( field ),
                                             field.processingMultiLine, field.processingOptional );
  }
  if ( type == QLatin1String( "boolean" ) )
  {
    return new QgsProcessingParameterBoolean( field.key, paramLabel( field ), processingDefault( field ),
                                              field.processingOptional );
  }
  if ( type == QLatin1String( "enum" ) )
  {
    if ( field.options.isEmpty() )
    {
      if ( error )
        *error = QStringLiteral( "Processing enum %1 has no options" ).arg( field.key );
      return nullptr;
    }
    QStringList options;
    options.reserve( field.options.size() );
    for ( const AlgorithmParamOption &option : field.options )
    {
      // QgsProcessingParameterEnum 只有一组 token：它既显示在控件里，也是
      // parameterAsEnumString() 返回给算法的值。因此投影必须取契约中的
      // value（传给算法的值），不能把未来可能本地化/富化的 label 当机器 token。
      options.append( option.value.isValid() ? option.value.toString() : option.label );
    }
    return new QgsProcessingParameterEnum( field.key, paramLabel( field ), options, false,
                                           processingDefault( field ), field.processingOptional );
  }
  if ( type == QLatin1String( "field" ) )
  {
    return new QgsProcessingParameterField( field.key, paramLabel( field ), processingDefault( field ),
                                            field.processingParentParameter,
                                            fieldDataType( field.processingFieldDataType ), false,
                                            field.processingOptional, false );
  }
  if ( error )
    *error = QStringLiteral( "unsupported Processing scalar type '%1' for %2" ).arg( type, field.key );
  return nullptr;
}

QgsProcessingParameterDefinition *destinationDefinition( const AlgoPort &port, QString *error )
{
  const QString type = port.processingType.isEmpty()
                           ? ( port.kind == QLatin1String( "vector" ) ? QStringLiteral( "vector_destination" )
                                                                        : QStringLiteral( "raster_destination" ) )
                           : port.processingType;
  if ( type == QLatin1String( "raster_destination" ) )
    return new QgsProcessingParameterRasterDestination( port.id, portLabel( port ), QVariant(), !port.required, true );
  if ( type == QLatin1String( "vector_destination" ) )
    return new QgsProcessingParameterVectorDestination( port.id, portLabel( port ),
                                                        Qgis::ProcessingSourceType::VectorAnyGeometry,
                                                        QVariant(), !port.required, true );
  if ( error )
    *error = QStringLiteral( "unsupported Processing destination type '%1' for %2" ).arg( type, port.id );
  return nullptr;
}

const AlgoPort *findPort( const QVector<AlgoPort> &ports, const QString &id, bool visibleOnly )
{
  for ( const AlgoPort &port : ports )
  {
    if ( port.id == id && ( !visibleOnly || !port.hidden ) )
      return &port;
  }
  return nullptr;
}

const AlgorithmParamField *findParam( const QVector<AlgorithmParamField> &params, const QString &key )
{
  for ( const AlgorithmParamField &field : params )
  {
    if ( field.key == key )
      return &field;
  }
  return nullptr;
}

bool isDiagnosticStringOutput( const AlgoPort &port )
{
  return port.processingType == QLatin1String( "output_string" ) ||
         ( port.processingType.isEmpty() && port.kind == QLatin1String( "string" ) );
}

bool fail( QString *error, const QString &message )
{
  if ( error )
    *error = message;
  return false;
}

} // namespace

void PaleoSpecDrivenAlgorithm::initAlgorithm( const QVariantMap & )
{
  const QString algorithmId = QStringLiteral( "paleo:" ) + name();
  const AlgorithmSpec *spec = paleo::processing::specFor( algorithmId );
  if ( !spec )
    throw QgsProcessingException( QStringLiteral( "no AlgorithmSpec registered for %1" ).arg( algorithmId ) );
  if ( !spec->processingSpecDriven )
    throw QgsProcessingException( QStringLiteral( "AlgorithmSpec %1 is not marked spec-driven" ).arg( algorithmId ) );
  QString error;
  if ( !initAlgorithmFromSpec( *spec, &error ) )
    throw QgsProcessingException( QStringLiteral( "cannot initialize %1 from AlgorithmSpec: %2" ).arg( algorithmId, error ) );
}

bool PaleoSpecDrivenAlgorithm::initAlgorithmFromSpec( const AlgorithmSpec &spec, QString *error )
{
  QStringList order = spec.processingOrder;
  if ( order.isEmpty() )
    order = spec.processingParameterNames();
  const QStringList expected = spec.processingParameterNames();
  if ( order.size() != expected.size() )
    return fail( error, QStringLiteral( "processingOrder size %1 != parameter set size %2" )
                             .arg( order.size() )
                             .arg( expected.size() ) );
  const QSet<QString> orderSet( order.constBegin(), order.constEnd() );
  if ( orderSet.size() != order.size() )
    return fail( error, QStringLiteral( "processingOrder contains duplicate keys" ) );
  for ( const QString &key : expected )
  {
    if ( !orderSet.contains( key ) )
      return fail( error, QStringLiteral( "processingOrder misses %1" ).arg( key ) );
  }

  for ( const QString &key : order )
  {
    std::unique_ptr<QgsProcessingParameterDefinition> definition;
    if ( const AlgoPort *input = findPort( spec.inputs, key, true ) )
      definition.reset( inputDefinition( *input, error ) );
    else if ( const AlgorithmParamField *param = findParam( spec.params, key ) )
      definition.reset( paramDefinition( *param, error ) );
    else if ( const AlgoPort *output = findPort( spec.outputs, key, true ) )
      definition.reset( destinationDefinition( *output, error ) );
    else
      return fail( error, QStringLiteral( "%1 is not a visible input, scalar param, or destination output" ).arg( key ) );
    if ( !definition )
      return false;
    if ( !addParameter( definition.release() ) )
      return fail( error, QStringLiteral( "duplicate Processing parameter %1" ).arg( key ) );
  }

  for ( const AlgoPort &output : spec.outputs )
  {
    if ( output.hidden || !isDiagnosticStringOutput( output ) )
      continue;
    if ( !addOutput( new QgsProcessingOutputString( output.id, portLabel( output ) ) ) )
      return fail( error, QStringLiteral( "duplicate Processing output %1" ).arg( output.id ) );
  }
  return true;
}
