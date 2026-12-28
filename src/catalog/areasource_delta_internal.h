// 层：数据
#pragma once
#include "areasourceprojection.h"
#include "datacatalog.h"
#include <QHash>
#include <QPointer>
#include <paleo_data/model_changes.h>
#include <cmath>
#include <memory>
#include <utility>

namespace paleo::area_projection {
struct Cache {
  QPointer<DataCatalog> owner;
  QString generation, path;
  quint64 mutationSequence=~quint64(0);
  QHash<qint64,QString> sources,wells,surveys;
};
std::shared_ptr<Cache> cacheFor(DataCatalog &catalog,const QString &generation,AreaSourceProjectionStats *stats);
void inheritRelocatedSourceBindings(const CatalogVersion &previous,CatalogVersion &replacement);

inline paleo::VoidResult ok()
{
  return paleo::VoidResult::ok(paleo::Unit{});
}

inline paleo::VoidResult projectionError(const QString &code,const QString &message,
                                         const QString &operation,QVariantMap context={})
{
  context.insert(QStringLiteral("operation"),operation);
  context.insert(QStringLiteral("projection"),QStringLiteral("area-sources"));
  return paleo::VoidResult::error(code,message,std::move(context));
}

paleo::VoidResult applyItem(DataCatalog &catalog,Cache &cache,const paleo::data::ModelChangeItem &item,qint64 sequence);
paleo::VoidResult prepareItem(DataCatalog &catalog,Cache &cache,const paleo::data::ModelChangeItem &item);

// sampleInterval and firstTime share timeUnit. ms/us/s become microseconds and
// milliseconds. An empty unit stays undeclared (both outputs 0). Missing
// (non-finite) sampling is undeclared too: bootstrap reads DB null as NaN and
// delta reads JSON null/missing as NaN, so both paths store 0 instead of
// failing a NOT NULL column or silently treating null as zero. Any other unit
// fails instead of storing a zero interval.
inline paleo::VoidResult assignSurveyTimeAxis(const QString &timeUnit, double sampleInterval, double firstTime,
                                              double *sampleIntervalUs, double *startTimeMs) {
  const QString unit = timeUnit.trimmed().toLower();
  if (unit.isEmpty() || !std::isfinite(sampleInterval) || !std::isfinite(firstTime)) {
    *sampleIntervalUs = 0;
    *startTimeMs = 0;
    return ok();
  }
  double factor = 0;
  if (unit == QLatin1String("ms"))
    factor = 1000.0;
  else if (unit == QLatin1String("us"))
    factor = 1.0;
  else if (unit == QLatin1String("s"))
    factor = 1000000.0;
  else {
    return projectionError(QStringLiteral("area_projection_invalid_argument"),
                           QStringLiteral("测网时间单位无法换算：%1").arg(timeUnit.trimmed()),
                           QStringLiteral("assignSurveyTimeAxis"),
                           {{QStringLiteral("timeUnit"),timeUnit}});
  }
  *sampleIntervalUs = sampleInterval * factor;
  *startTimeMs = firstTime * factor / 1000.0;
  return ok();
}
}
bool bootstrapAreaSources(DataCatalog &catalog,const QString &generation,bool allowLegacy,QString *error);
