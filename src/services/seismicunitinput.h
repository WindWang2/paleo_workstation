// 层：数据
#pragma once
#include "domain/seismicclustercontracts.h"
namespace paleo::data {struct SeismicHorizonWindowResult;}
#include <QRectF>
#include <QVector>
#include <functional>

namespace paleo::strat {
struct SeismicAnalysisSource {
  UnitSelection unit;
  QString crs,sourcePath;
  qlonglong volumeId=0;
};
bool readSeismicAnalysisWindow(const QString &project,const UnitSelection &unit,const QString &source,
    paleo::data::SeismicHorizonWindowResult &out,QString *error=nullptr,
    const std::function<bool()> &cancelled={},SeismicAnalysisSource *sourceInfo=nullptr);
SeismicUnitInput prepareSeismicUnitInput(const QString &project,const UnitSelection &unit,const QString &source,
    const std::function<bool()> &cancelled={});
}
