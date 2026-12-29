// 层：QGIS 封装
#pragma once

#include "../domain/paleoexport.h"
#include "../domain/result.h"
#include "../domain/sourcesink/sourcesinksystem.h"

#include <QString>
#include <QVector>

class DataCatalog;
class QgisCanvasController;

namespace SourceSink
{

struct PALEO_DATA_GIS_GUI_EXPORT SelectedFaciesSinkSeed
{
  QVector<SinkPolygonPart> parts;
  QString name;
  SinkOriginProvenance origin;
  QString sourceHorizon;
  paleo::strat::UnitSelection sourceUnit;
};

// 从当前相面图层的选中要素提取汇，保留多部件与内环，坐标转到工程局部网格，
// 名称取相名，并记录来源图件、版本、要素标识与相码。
PALEO_DATA_GIS_GUI_EXPORT paleo::Result<QVector<SelectedFaciesSinkSeed>>
extractSinksFromSelectedFacies( QgisCanvasController *canvasCtl,
                                const DataCatalog *catalog,
                                const QString &projectDir,
                                const QString &localGridCrsWkt );

} // namespace SourceSink
