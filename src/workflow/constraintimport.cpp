// 层：功能
#include "constraintimport.h"

#include "../algorithms/singlefactor/wellacquisition.h"
#include "../catalog/datacatalog.h"
#include "../qgis/constraintdataops.h"
#include "workflows_internal.h"

#include <QFileInfo>
#include <QJsonDocument>
#include <QObject>

#include <memory>

namespace paleo
{
namespace
{
namespace sf = singlefactor;

bool hasField( const QStringList &fields, const QString &name )
{
  for ( const QString &field : fields )
  {
    if ( field.compare( name, Qt::CaseInsensitive ) == 0 )
      return true;
  }
  return false;
}

// auto 角色：字段特征优先（RATIO/INF_RADIUS/CORE_R → 方向；
// BLK_MODE/BLOCK_MODE → 打断），否则文件名提示，仍歧义报错。
QString detectRole( const QStringList &fields, const QString &path, QString *error )
{
  // Paleo 快照/存储格式（type + params_json 列）回导保持原状。
  if ( hasField( fields, QStringLiteral( "params_json" ) ) )
    return QStringLiteral( "generic" );
  const bool directionFields = hasField( fields, QStringLiteral( "RATIO" ) ) ||
                               hasField( fields, QStringLiteral( "INF_RADIUS" ) ) ||
                               hasField( fields, QStringLiteral( "CORE_R" ) );
  const bool barrierFields = hasField( fields, QStringLiteral( "BLK_MODE" ) ) ||
                             hasField( fields, QStringLiteral( "BLOCK_MODE" ) );
  if ( directionFields && !barrierFields )
    return QStringLiteral( "direction" );
  if ( barrierFields && !directionFields )
    return QStringLiteral( "barrier" );

  const QString name = QFileInfo( path ).fileName();
  const QString lowered = name.toLower();
  const bool directionHint = name.contains( QStringLiteral( "方向" ) ) ||
                             lowered.contains( QStringLiteral( "direction" ) );
  const bool barrierHint = name.contains( QStringLiteral( "打断" ) ) ||
                           name.contains( QStringLiteral( "断" ) ) ||
                           lowered.contains( QStringLiteral( "barrier" ) ) ||
                           lowered.contains( QStringLiteral( "break" ) );
  if ( directionHint && !barrierHint )
    return QStringLiteral( "direction" );
  if ( barrierHint && !directionHint )
    return QStringLiteral( "barrier" );
  if ( error )
    *error = QObject::tr( "无法判断约束线类型，请指定「方向线」或「打断线」" );
  return QString();
}

QVariantMap directionParams( const sf::FeatureAttributes &attrs )
{
  QVariantMap params;
  params.insert( QStringLiteral( "semantic" ), QStringLiteral( "direction_guide" ) );
  params.insert( QStringLiteral( "enabled" ),
                 sf::toBool( sf::attrValue( attrs, { QStringLiteral( "ACTIVE" ),
                                                     QStringLiteral( "active" ) } ),
                             true ) );
  // 上游 request.direction_ratio_default=8（冻结 UI 默认）。
  params.insert( QStringLiteral( "ratio" ),
                 sf::toFloat( sf::attrValue( attrs, { QStringLiteral( "RATIO" ) } ), 8.0 ) );
  params.insert( QStringLiteral( "influenceRadius" ),
                 sf::toFloat( sf::attrValue( attrs, { QStringLiteral( "INF_RADIUS" ),
                                                      QStringLiteral( "influence_radius" ) } ),
                              0.0 ) );
  params.insert( QStringLiteral( "coreRadius" ),
                 sf::toFloat( sf::attrValue( attrs, { QStringLiteral( "CORE_R" ),
                                                      QStringLiteral( "core_radius" ) } ),
                              0.0 ) );
  params.insert( QStringLiteral( "priority" ),
                 sf::toInt( sf::attrValue( attrs, { QStringLiteral( "priority" ) } ), 1 ) );
  const QVariant sourceId =
      sf::attrValue( attrs, { QStringLiteral( "ID" ), QStringLiteral( "name" ) } );
  if ( !sourceId.isNull() && sourceId.toString() != QLatin1String( "" ) )
    params.insert( QStringLiteral( "sourceId" ), sourceId.toString() );
  const QVariant zone = sf::attrValue( attrs, { QStringLiteral( "zone_id" ),
                                                QStringLiteral( "zone" ) } );
  if ( !zone.isNull() && !zone.toString().isEmpty() )
    params.insert( QStringLiteral( "zoneId" ), zone.toString() );
  const QVariant extend =
      sf::attrValue( attrs, { QStringLiteral( "extend_mode" ), QStringLiteral( "extend" ) } );
  if ( !extend.isNull() && !extend.toString().isEmpty() )
    params.insert( QStringLiteral( "extendMode" ), extend.toString() );
  const std::optional<double> transition =
      sf::parseNumeric( sf::attrValue( attrs, { QStringLiteral( "transition" ) } ) );
  if ( transition )
    params.insert( QStringLiteral( "transition" ), *transition );
  return params;
}

QVariantMap barrierParams( const sf::FeatureAttributes &attrs )
{
  QVariantMap params;
  params.insert( QStringLiteral( "semantic" ), QStringLiteral( "hard_barrier" ) );
  params.insert( QStringLiteral( "enabled" ),
                 sf::toBool( sf::attrValue( attrs, { QStringLiteral( "ACTIVE" ),
                                                     QStringLiteral( "active" ) } ),
                             true ) );
  // 上游 str(_attr_value(block_mode, blk_mode) or "full_block")——保留原文。
  QVariant mode = sf::attrValue( attrs, { QStringLiteral( "BLOCK_MODE" ),
                                          QStringLiteral( "BLK_MODE" ),
                                          QStringLiteral( "block_mode" ) } );
  QString modeText = mode.toString();
  if ( modeText.isEmpty() )
    modeText = QStringLiteral( "full_block" );
  params.insert( QStringLiteral( "blockMode" ), modeText );
  params.insert( QStringLiteral( "priority" ),
                 sf::toInt( sf::attrValue( attrs, { QStringLiteral( "priority" ) } ), 3 ) );
  const QVariant sourceId =
      sf::attrValue( attrs, { QStringLiteral( "ID" ), QStringLiteral( "name" ) } );
  if ( !sourceId.isNull() && sourceId.toString() != QLatin1String( "" ) )
    params.insert( QStringLiteral( "sourceId" ), sourceId.toString() );
  return params;
}

bool toLegacyBool( const paleo::VoidResult &r, QString *out )
{
  if ( !r && out ) *out = r.message();
  return static_cast<bool>( r );
}

} // namespace

ConstraintImportFileProbe probeConstraintImportFile(const QString &path) {
  const qgis::ConstraintVectorProbeResult raw =
      qgis::probeConstraintVectorFile(path, DataCatalog::localGridCrsWkt());
  ConstraintImportFileProbe probe;
  probe.valid = raw.valid;
  probe.acceptsLocalGrid = raw.acceptsLocalGrid;
  probe.crsMeta = raw.crsMeta;
  return probe;
}

bool copyConstraintImportFeatures(const QString &sourcePath, const QString &destPath,
                                  QString *error) {
  return toLegacyBool(qgis::copyConstraintVectorToGpkg(sourcePath, destPath), error);
}

bool snapshotConstraintImportFile(const QString &sourcePath, const QString &destPath,
                                  QString *error) {
  return toLegacyBool(qgis::snapshotConstraintVectorFile(sourcePath, destPath), error);
}

QVector<ImportedConstraintRecord>
readConstraintImportFeatures(const QString &path, const QString &role, QString *resolvedRole,
                             QString *error, const std::function<bool()> &cancelled,
                             ConstraintImportFailure *failure) {
  QString effective = role;
  bool roleUndetermined = false;
  bool unknownRole = false;
  const qgis::ConstraintVectorReadStatus raw = qgis::readConstraintVectorFeatures(
      path,
      [&](const QStringList &fieldNames) -> bool {
        if (effective.isEmpty() || effective == QLatin1String("auto")) {
          effective = detectRole(fieldNames, path, error);
          if (effective.isEmpty()) {
            roleUndetermined = true;
            return false;
          }
        }
        if (effective != QLatin1String("direction") && effective != QLatin1String("barrier") &&
            effective != QLatin1String("generic")) {
          unknownRole = true;
          return false;
        }
        return true;
      },
      cancelled);
  if (!raw.valid) {
    if (error)
      *error = QObject::tr("请选择有效的线矢量文件（GeoPackage / GeoJSON / Shapefile）");
    return {};
  }
  if (raw.roleRejected) {
    if (roleUndetermined && failure)
      *failure = ConstraintImportFailure::RoleUndetermined;
    if (unknownRole && error)
      *error = QObject::tr("未知约束线角色：%1").arg(role);
    return {};
  }
  if (raw.cancelled) {
    if (error)
      *error = QObject::tr("约束导入已取消");
    return {};
  }
  if (raw.invalidGeometry) {
    if (error)
      *error = QObject::tr("约束文件包含无效几何，未导入");
    return {};
  }
  if (resolvedRole)
    *resolvedRole = effective;

  QVector<ImportedConstraintRecord> records;
  for (const qgis::RawConstraintVectorFeature &feature : raw.features) {
    sf::FeatureAttributes attrs;
    attrs.reserve(feature.attributes.size());
    for (const auto &pair : feature.attributes)
      attrs.append(pair);
    QVariantMap params;
    QString type;
    if (effective == QLatin1String("direction")) {
      params = directionParams(attrs);
      type = QStringLiteral("direction_line");
    } else if (effective == QLatin1String("barrier")) {
      params = barrierParams(attrs);
      type = QStringLiteral("break_line");
    } else {
      type = sf::attrValue(attrs, {QStringLiteral("type")}).toString();
      const QString paramsJson = sf::attrValue(attrs, {QStringLiteral("params_json")}).toString();
      if (!paramsJson.isEmpty()) {
        const QJsonDocument doc = QJsonDocument::fromJson(paramsJson.toUtf8());
        if (!doc.isObject()) {
          if (error)
            *error = QObject::tr("约束文件 params_json 列不是合法 JSON");
          return {};
        }
        params = doc.object().toVariantMap();
      }
    }
    for (const QString &partWkt : feature.partWkts) {
      ImportedConstraintRecord record;
      record.wkt = partWkt;
      record.type = type;
      record.params = params;
      records.push_back(std::move(record));
    }
  }
  if (records.isEmpty() && error)
    *error = QObject::tr("约束文件没有线要素");
  return records;
}

} // namespace paleo
