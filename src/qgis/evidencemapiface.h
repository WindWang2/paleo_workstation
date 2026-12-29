// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"
#include "../domain/result.h"

#include <QObject>
#include <QString>
#include <QVariantMap>

namespace paleo::qgis {

// Headless presenter interface implemented by EvidenceMapAdapter (paleo_data_gis_gui)
// so EvidenceInteraction, faciesanalysisops, and mappingevidenceops stay in paleo_data_gis.
class PALEO_DATA_GIS_EXPORT EvidenceMapPresenter : public QObject {
  Q_OBJECT
public:
  explicit EvidenceMapPresenter(QObject *parent = nullptr) : QObject(parent) {}
  ~EvidenceMapPresenter() override = default;

  virtual void clear() = 0;
  virtual void bindLayerObject(QObject *layer) = 0;
  virtual paleo::Result<qint64> findFeatureId(const QString &featureUid) = 0;
  virtual paleo::VoidResult presentFeature(const QString &featureUid, bool locate) = 0;
  virtual paleo::VoidResult presentLayerObject(QObject *layer, bool locate) = 0;
  virtual paleo::VoidResult presentPoint(double x, double y, const QString &sourceCrsWkt,
                                         bool locate) = 0;
  virtual QVariantMap spatialCandidatesForLayer(QObject *sourceLayer,
                                                const QVariantMap &target,
                                                const QString &pinnedUid = {},
                                                int limit = 200) = 0;
};

using EvidenceMapFactory = EvidenceMapPresenter *(*)(QObject *canvasOwner, QObject *parent);

PALEO_DATA_GIS_EXPORT void installEvidenceMapFactory(EvidenceMapFactory factory);
PALEO_DATA_GIS_EXPORT EvidenceMapPresenter *createEvidenceMapPresenter(QObject *canvasOwner,
                                                                       QObject *parent = nullptr);

} // namespace paleo::qgis
