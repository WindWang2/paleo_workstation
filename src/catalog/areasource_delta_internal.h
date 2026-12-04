// 层：数据
#pragma once
#include "areasourceprojection.h"
#include <QHash>
#include <QPointer>
#include <paleo_data/model_changes.h>
#include <memory>

namespace paleo::area_projection {
struct Cache {
  QPointer<DataCatalog> owner;
  QString generation, path;
  quint64 mutationSequence=~quint64(0);
  QHash<qint64,QString> sources,wells,surveys;
};
std::shared_ptr<Cache> cacheFor(DataCatalog &catalog,const QString &generation,AreaSourceProjectionStats *stats);
void inheritRelocatedSourceBindings(const CatalogVersion &previous,CatalogVersion &replacement);
bool applyItem(DataCatalog &catalog,Cache &cache,const paleo::data::ModelChangeItem &item,qint64 sequence,QString *error);
bool prepareItem(DataCatalog &catalog,Cache &cache,const paleo::data::ModelChangeItem &item,QString *error);

// sampleInterval and firstTime share timeUnit. ms/us/s become microseconds and
// milliseconds. An empty unit stays undeclared (both outputs 0). Any other
// unit fails instead of storing a zero interval.
inline bool assignSurveyTimeAxis(const QString &timeUnit, double sampleInterval, double firstTime,
                                 double *sampleIntervalUs, double *startTimeMs, QString *error) {
  const QString unit = timeUnit.trimmed().toLower();
  if (unit.isEmpty()) {
    *sampleIntervalUs = 0;
    *startTimeMs = 0;
    return true;
  }
  double factor = 0;
  if (unit == QLatin1String("ms"))
    factor = 1000.0;
  else if (unit == QLatin1String("us"))
    factor = 1.0;
  else if (unit == QLatin1String("s"))
    factor = 1000000.0;
  else {
    if (error)
      *error = QStringLiteral("测网时间单位无法换算：%1").arg(timeUnit.trimmed());
    return false;
  }
  *sampleIntervalUs = sampleInterval * factor;
  *startTimeMs = firstTime * factor / 1000.0;
  return true;
}
}
bool bootstrapAreaSources(DataCatalog &catalog,const QString &generation,bool allowLegacy,QString *error);
