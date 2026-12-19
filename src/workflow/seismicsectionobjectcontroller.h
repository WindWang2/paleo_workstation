// 层：功能
#pragma once
#include "domain/paleoexport.h"

#include "domain/seismic/seismicsectionobject.h"
#include <QObject>
#include <QString>
#include <QtNumeric>

namespace metadata {
class SeismicSectionObjectStore;
}

namespace paleo::seismicobj {

// workflow/seismicsectionobjectcontroller — 地震剖面数据对象的领域编排器：
// 管理剖面对象列表（剖面信息、地层属性、平面测线几何、特殊点位标注），负责工程持久化、
// 点位正反坐标补齐，以及「剖面 ⇄ 平面」双向位置联动意图分发。纯功能层，不碰 QtWidgets / QGIS。
class PALEO_DOMAIN_WORKFLOW_EXPORT SeismicSectionObjectController : public QObject {
  Q_OBJECT
public:
  explicit SeismicSectionObjectController(QObject *parent = nullptr);

  void setStore(::metadata::SeismicSectionObjectStore *store);
  ::metadata::SeismicSectionObjectStore *store() const { return m_store; }
  bool loadFromStore(QString *error = nullptr);
  void clear();

  const SeismicSectionCollection &collection() const { return m_collection; }
  QString activeSectionId() const { return m_activeSectionId; }
  QString activeMarkerId() const { return m_activeMarkerId; }
  const SeismicSectionObject *activeSection() const;
  const SeismicSectionObject *sectionById(const QString &sectionId) const;

  // 剖面对象 CRUD
  QString createSection(SeismicSectionObject section, QString *error = nullptr);
  bool updateSection(const SeismicSectionObject &section, QString *error = nullptr);
  bool deleteSection(const QString &sectionId, QString *error = nullptr);
  void setActiveSection(const QString &sectionId);
  void activateSectionView(const QString &sectionId);

  // 地层属性 CRUD
  QString upsertStratum(const QString &sectionId, SectionStratumAttribute stratum, QString *error = nullptr);
  bool removeStratum(const QString &sectionId, const QString &stratumId, QString *error = nullptr);

  // 特殊点位标注 CRUD（自动补齐剖面分数位置 ↔ 平面 XY）
  QString addMarker(const QString &sectionId, SectionPointMarker marker, QString *error = nullptr);
  bool updateMarker(const QString &sectionId, const SectionPointMarker &marker, QString *error = nullptr);
  bool removeMarker(const QString &sectionId, const QString &markerId, QString *error = nullptr);
  void selectMarker(const QString &sectionId, const QString &markerId);
  void locateMarker(const QString &sectionId, const QString &markerId);

  // 剖面 ⇄ 平面 双向联动入口
  void onSectionCursorMoved(double traceFrac, double twtMs, double mapX = qQNaN(), double mapY = qQNaN());
  void onSectionCursorLeft();
  void onSectionPositionClicked(double traceFrac, double twtMs, double mapX = qQNaN(), double mapY = qQNaN());
  void onMapPointHovered(double mapX, double mapY, double toleranceM);
  void onMapPointClicked(double mapX, double mapY, double toleranceM);

signals:
  void collectionChanged();
  void activeSectionChanged(const QString &sectionId);
  void sectionUpdated(const QString &sectionId);
  void activeMarkerChanged(const QString &sectionId, const QString &markerId);
  void sectionActivationRequested(const paleo::seismicobj::SeismicSectionObject &section);

  void mapCursorPositionChanged(bool visible, double mapX, double mapY, const QString &crs);
  void mapFocusRequested(double mapX, double mapY, const QString &crs);
  void sectionCursorHighlightChanged(bool visible, double traceFrac, double distanceM);
  void sectionPositionFocused(const QString &sectionId, double traceFrac, double distanceM,
                              const QString &markerId);

private:
  bool persistSection(const SeismicSectionObject &section, QString *error);
  void normalizeMarkerCoordinates(const SeismicSectionObject &section, SectionPointMarker &marker) const;

  ::metadata::SeismicSectionObjectStore *m_store = nullptr;
  SeismicSectionCollection m_collection;
  QString m_activeSectionId;
  QString m_activeMarkerId;
};

} // namespace paleo::seismicobj
