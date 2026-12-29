// 层：QGIS 封装
#pragma once
#include "domain/paleoexport.h"
#include "domain/result.h"

#include <QString>
#include <QVariantMap>

class QWidget;
class QgisProcessingService;

namespace paleo::processing_gui
{
// Creates the native QGIS 4.2 algorithm-configuration dialog widget for a
// registered algorithm id (owned by caller; tracked via lastAlgorithmDialog).
PALEO_DATA_GIS_GUI_EXPORT paleo::Result<QWidget *> createAlgorithmDialog(
    QgisProcessingService *service,
    const QString &algId,
    const QVariantMap &presetParams,
    QWidget *parent);

// Creates and shows the algorithm widget non-blockingly (offscreen-safe).
PALEO_DATA_GIS_GUI_EXPORT paleo::VoidResult showAlgorithmDialog(
    QgisProcessingService *service,
    const QString &algId,
    const QVariantMap &presetParams,
    QWidget *parent);

// Last widget created for \a service (auto-nulls when destroyed).
PALEO_DATA_GIS_GUI_EXPORT QWidget *lastAlgorithmDialog(const QgisProcessingService *service);
} // namespace paleo::processing_gui
