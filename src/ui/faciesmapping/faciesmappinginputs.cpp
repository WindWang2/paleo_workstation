// 层：视图
#include "faciesmappinginputs.h"

#include "../../catalog/datacatalog.h"
#include "../../qgis/qgislayerservice.h"
#include "../../qgis/wellattributestore.h"

#include <qgsfeature.h>
#include <qgsgeometry.h>
#include <qgsvectorlayer.h>

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QVariantMap>

#include <cmath>
#include <limits>
#include <memory>

namespace paleo::ui::faciesmapping
{
namespace
{

int parseFaciesCode(const QVariant &value)
{
  if (!value.isValid() || value.isNull())
    return -1;
  if (value.metaType().id() == QMetaType::QString && value.toString().trimmed().isEmpty())
    return -1;
  bool ok = false;
  const int code = value.toInt(&ok);
  if (!ok || code < 1 || code > 32767)
    return -1;
  return code;
}

double parseConfidence(const QVariant &value)
{
  if (!value.isValid() || value.isNull())
    return 1.0;
  bool ok = false;
  const double confidence = value.toDouble(&ok);
  if (!ok || !std::isfinite(confidence))
    return 1.0;
  if (confidence < 0.0 || confidence > 1.0)
    return 1.0;
  return confidence;
}

bool finitePoint(double x, double y)
{
  return std::isfinite(x) && std::isfinite(y);
}

bool usableWell(const CatalogEntity &entity)
{
  if (entity.entityType != QLatin1String("well") || !entity.hasSurface)
    return false;
  if (entity.coordinateStatus == QLatin1String("invalid") ||
      entity.coordinateStatus == QLatin1String("missing"))
    return false;
  return finitePoint(entity.surfaceX, entity.surfaceY);
}

QString tablePath(const QString &dir, WellAttributeStore::Table table)
{
  return QDir(dir).filePath(table == WellAttributeStore::Table::Formations
                                ? QStringLiteral("artifacts/layers/well-formation-facies.gpkg")
                                : QStringLiteral("artifacts/layers/well-log-attributes.gpkg"));
}

QgsVectorLayer *openAttributeLayer(const QString &dir, QgisLayerService *layers,
                                   WellAttributeStore::Table table,
                                   std::unique_ptr<QgsVectorLayer> *owned)
{
  const QString id = table == WellAttributeStore::Table::Formations
                         ? WellAttributeStore::formationLayerId()
                         : WellAttributeStore::intervalLayerId();
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->layer(id)) : nullptr;
  if (!layer && QFileInfo::exists(tablePath(dir, table)))
  {
    *owned = std::make_unique<QgsVectorLayer>(
        tablePath(dir, table) + QStringLiteral("|layername=attributes"),
        QStringLiteral("attributes"), QStringLiteral("ogr"));
    layer = owned->get();
  }
  if (!layer || !layer->isValid())
    return nullptr;
  return layer;
}

void collectGeometryPoints(QgsVectorLayer *layer, const QString &keyField, const QString &horizon,
                           QHash<QString, QPointF> *points)
{
  if (!layer || !points)
    return;
  auto it = layer->getFeatures();
  QgsFeature feature;
  while (it.nextFeature(feature))
  {
    if (feature.attribute(keyField).toString() != horizon)
      continue;
    const QgsGeometry geom = feature.geometry();
    if (geom.isEmpty() || geom.type() != Qgis::GeometryType::Point)
      continue;
    const QgsPointXY pt = geom.asPoint();
    if (!finitePoint(pt.x(), pt.y()))
      continue;
    const QString wellId = feature.attribute(QStringLiteral("well_id")).toString();
    if (!wellId.isEmpty() && !points->contains(wellId))
      points->insert(wellId, QPointF(pt.x(), pt.y()));
  }
}

struct Accumulator
{
  QString wellId;
  double x = 0;
  double y = 0;
  bool hasCoord = false;
  double top = 0;
  double bottom = 0;
  bool hasRange = false;
  std::vector<::paleo::faciesmapping::FaciesInterval> intervals;
};

void addInterval(Accumulator *acc, double top, double bottom, int faciesCode, double confidence)
{
  if (!acc || !std::isfinite(top) || !std::isfinite(bottom) || !(bottom > top))
    return;
  acc->intervals.push_back({top, bottom, faciesCode, confidence});
  if (!acc->hasRange)
  {
    acc->top = top;
    acc->bottom = bottom;
    acc->hasRange = true;
    return;
  }
  acc->top = std::min(acc->top, top);
  acc->bottom = std::max(acc->bottom, bottom);
}

void setCoord(Accumulator *acc, double x, double y)
{
  if (!acc || acc->hasCoord || !finitePoint(x, y))
    return;
  acc->x = x;
  acc->y = y;
  acc->hasCoord = true;
}

} // namespace

bool assembleWellColumns(const QString &projectDir, QgisLayerService *layers,
                         DataCatalog *catalog, const QString &horizon,
                         std::vector<::paleo::faciesmapping::WellFaciesColumn> *columns,
                         QString *error)
{
  if (!columns)
  {
    if (error)
      *error = QObject::tr("装配井相柱的输出为空");
    return false;
  }
  columns->clear();
  if (horizon.trimmed().isEmpty())
  {
    if (error)
      *error = QObject::tr("需要层位");
    return false;
  }
  if (projectDir.trimmed().isEmpty())
  {
    if (error)
      *error = QObject::tr("未打开工程，无法读取井相柱");
    return false;
  }

  QHash<QString, QPointF> coords;
  if (catalog)
  {
    for (const CatalogEntity &entity : catalog->entities(QStringLiteral("well")))
    {
      if (!usableWell(entity) || entity.id.isEmpty())
        continue;
      coords.insert(entity.id, QPointF(entity.surfaceX, entity.surfaceY));
    }
  }

  std::unique_ptr<QgsVectorLayer> ownedFormations;
  std::unique_ptr<QgsVectorLayer> ownedIntervals;
  if (QgsVectorLayer *layer =
          openAttributeLayer(projectDir, layers, WellAttributeStore::Table::Formations,
                             &ownedFormations))
    collectGeometryPoints(layer, QStringLiteral("formation"), horizon, &coords);
  if (QgsVectorLayer *layer =
          openAttributeLayer(projectDir, layers, WellAttributeStore::Table::Intervals,
                             &ownedIntervals))
    collectGeometryPoints(layer, QStringLiteral("horizon"), horizon, &coords);

  const QVariantList formations = WellAttributeStore::rows(
      projectDir, layers, WellAttributeStore::Table::Formations, QString(), horizon);
  const QVariantList intervals = WellAttributeStore::rows(
      projectDir, layers, WellAttributeStore::Table::Intervals, QString(), horizon);

  QHash<QString, Accumulator> byWell;
  auto accumulator = [&byWell, &coords](const QString &wellId) -> Accumulator & {
    Accumulator &acc = byWell[wellId];
    if (acc.wellId.isEmpty())
      acc.wellId = wellId;
    if (!acc.hasCoord && coords.contains(wellId))
    {
      const QPointF pt = coords.value(wellId);
      setCoord(&acc, pt.x(), pt.y());
    }
    return acc;
  };

  int faciesRowCount = 0;
  for (const QVariant &value : formations)
  {
    const QVariantMap row = value.toMap();
    const QString wellId = row.value(QStringLiteral("well_id")).toString().trimmed();
    if (wellId.isEmpty())
      continue;
    ++faciesRowCount;
    addInterval(&accumulator(wellId), row.value(QStringLiteral("top_md")).toDouble(),
                row.value(QStringLiteral("base_md")).toDouble(),
                parseFaciesCode(row.value(QStringLiteral("facies_code"))),
                parseConfidence(row.value(QStringLiteral("coverage"))));
  }
  for (const QVariant &value : intervals)
  {
    const QVariantMap row = value.toMap();
    const QString wellId = row.value(QStringLiteral("well_id")).toString().trimmed();
    if (wellId.isEmpty())
      continue;
    ++faciesRowCount;
    addInterval(&accumulator(wellId), row.value(QStringLiteral("top_md")).toDouble(),
                row.value(QStringLiteral("base_md")).toDouble(),
                parseFaciesCode(row.value(QStringLiteral("facies_code"))), 1.0);
  }

  int skippedNoCoord = 0;
  for (auto it = byWell.cbegin(); it != byWell.cend(); ++it)
  {
    const Accumulator &acc = it.value();
    if (!acc.hasRange || acc.intervals.empty())
      continue;
    if (!acc.hasCoord)
    {
      ++skippedNoCoord;
      continue;
    }
    ::paleo::faciesmapping::WellFaciesColumn column;
    column.wellId = acc.wellId.toStdString();
    column.x = acc.x;
    column.y = acc.y;
    column.top = acc.top;
    column.bottom = acc.bottom;
    column.intervals = acc.intervals;
    columns->push_back(std::move(column));
  }

  if (!columns->empty())
    return true;
  if (error)
  {
    if (skippedNoCoord > 0 || faciesRowCount > 0)
      *error = QObject::tr("当前层位有井相记录但缺少有效井位坐标");
    else
      *error = QObject::tr("当前层位没有井相柱，请先完成井相解释或导入井段/地层相");
  }
  return false;
}

} // namespace paleo::ui::faciesmapping
