// 层：功能
#pragma once
#include "domain/paleoexport.h"

#include "domain/result.h"
#include "domain/seismic/seismicsectionintersection.h"
#include "domain/seismic/seismicsectionobject.h"
#include "domain/seismic/sectionmarkerstrat.h"
#include "domain/sequenceframework.h"
#include <QObject>
#include <QString>
#include <QVector>
#include <QHash>
#include <QtNumeric>

#include <optional>

namespace metadata {
class SeismicSectionObjectStore;
}

namespace paleo::seismicobj {

// workflow/seismicsectionobjectcontroller — 地震剖面数据对象的领域编排器：
// 管理剖面对象列表（剖面信息、地层属性、平面测线几何、点位/区间标注），负责工程持久化、
// 点位正反坐标补齐、相交闭合查询、快照撤销重做，以及「剖面 ⇄ 平面」双向位置联动意图分发。
// 纯功能层，不碰 QtWidgets / QGIS（不含 QUndoStack）。
class PALEO_DOMAIN_WORKFLOW_EXPORT SeismicSectionObjectController : public QObject {
  Q_OBJECT
public:
  explicit SeismicSectionObjectController(QObject *parent = nullptr);

  void setStore(::metadata::SeismicSectionObjectStore *store);
  ::metadata::SeismicSectionObjectStore *store() const { return m_store; }
  paleo::VoidResult loadFromStore();
  void clear();

  const SeismicSectionCollection &collection() const { return m_collection; }
  QString activeSectionId() const { return m_activeSectionId; }
  QString activeMarkerId() const { return m_activeMarkerId; }
  QString activeZoneId() const { return m_activeZoneId; }
  const SeismicSectionObject *activeSection() const;
  const SeismicSectionObject *sectionById(const QString &sectionId) const;

  // 剖面对象 CRUD
  paleo::Result<QString> createSection(SeismicSectionObject section);
  paleo::VoidResult updateSection(const SeismicSectionObject &section);
  paleo::VoidResult deleteSection(const QString &sectionId);
  paleo::VoidResult setSectionMapVisible(const QString &sectionId, bool visible);
  // reconcileMarkerStrat=true：编辑路径，按移动规则重算/置 stale；撤销/重做恢复原样时传 false。
  paleo::VoidResult applySectionSnapshot(const SeismicSectionObject &snapshot,
                                         const QString &undoLabel = QString(),
                                         bool reconcileMarkerStrat = false);
  void setActiveSection(const QString &sectionId);
  void activateSectionView(const QString &sectionId);

  // 地层属性 CRUD 与层位统计刷新
  paleo::Result<QString> upsertStratum(const QString &sectionId, SectionStratumAttribute stratum);
  paleo::VoidResult removeStratum(const QString &sectionId, const QString &stratumId);
  paleo::VoidResult refreshStrataFromHorizons(const QString &sectionId,
                                             const QVector<HorizonProfileSample> &horizons);

  // 特殊点位标注 CRUD（自动补齐剖面分数位置 ↔ 平面 XY）
  paleo::Result<QString> addMarker(const QString &sectionId, SectionPointMarker marker);
  paleo::VoidResult updateMarker(const QString &sectionId, const SectionPointMarker &marker,
                                 MarkerCoordDomain domain = MarkerCoordDomain::Auto);
  paleo::VoidResult updateMarkerFromSection(const QString &sectionId, const SectionPointMarker &marker);
  paleo::VoidResult updateMarkerFromMap(const QString &sectionId, const SectionPointMarker &marker);
  paleo::VoidResult removeMarker(const QString &sectionId, const QString &markerId);
  void selectMarker(const QString &sectionId, const QString &markerId);
  void locateMarker(const QString &sectionId, const QString &markerId);

  // 点位地层格架绑定：组装根取样后传入；控制器不依赖视图/QGIS。
  paleo::VoidResult rebindMarkerStratigraphy(const QString &sectionId, const QString &markerId,
                                             const QVector<MarkerHorizonColumnSample> &columnHorizons,
                                             const MarkerStratInferInput &ctxBase);
  paleo::VoidResult refreshMarkersStratigraphy(const QString &sectionId,
                                              const QVector<HorizonProfileSample> &horizons,
                                              const MarkerStratInferInput &ctxBase);
  paleo::VoidResult bindMarkerStratigraphyManual(const QString &sectionId, const QString &markerId,
                                                 SectionPointStratPosition strat);
  // 层位曲线不可用（剖面未打开等）时：相关绑定只标 stale，不臆造绑定。
  paleo::VoidResult markMarkersStratigraphyStale(const QString &sectionId);
  // 记录某剖面最近一次可用的层位曲线 + 推断上下文，供点位移动后自动重算 Auto 绑定。
  void setMarkerStratigraphySource(const QString &sectionId,
                                   const QVector<HorizonProfileSample> &horizons,
                                   const MarkerStratInferInput &ctxBase);

  // 区间/异常带标注 CRUD
  paleo::Result<QString> addZone(const QString &sectionId, SectionZoneAnnotation zone);
  paleo::VoidResult updateZone(const QString &sectionId, const SectionZoneAnnotation &zone);
  paleo::VoidResult removeZone(const QString &sectionId, const QString &zoneId);
  void selectZone(const QString &sectionId, const QString &zoneId);

  // 实时相交剖面查询
  QVector<SectionIntersection> intersectionsForSection(const QString &sectionId,
                                                       bool visibleOnMapOnly = true) const;

  // 纯功能层快照撤销/重做（供 UI 层桥接 QUndoGroup）
  bool canUndo() const { return !m_undoStack.isEmpty(); }
  bool canRedo() const { return !m_redoStack.isEmpty(); }
  QString undoText() const;
  QString redoText() const;
  paleo::VoidResult undo();
  paleo::VoidResult redo();
  void clearUndoHistory();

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
  void activeZoneChanged(const QString &sectionId, const QString &zoneId);
  void undoStateChanged();
  void sectionActivationRequested(const paleo::seismicobj::SeismicSectionObject &section);

  void mapCursorPositionChanged(bool visible, double mapX, double mapY, const QString &crs);
  void mapFocusRequested(double mapX, double mapY, const QString &crs);
  void sectionCursorHighlightChanged(bool visible, double traceFrac, double distanceM);
  void sectionPositionFocused(const QString &sectionId, double traceFrac, double distanceM,
                              const QString &markerId);

private:
  struct UndoEntry {
    QString description;
    QString sectionId;
    std::optional<SeismicSectionObject> before;
    std::optional<SeismicSectionObject> after;
  };

  paleo::VoidResult persistSection(const SeismicSectionObject &section);
  paleo::VoidResult applyUndoEntry(const UndoEntry &entry, bool isUndo);
  void recordUndo(const QString &description, const QString &sectionId,
                  std::optional<SeismicSectionObject> before,
                  std::optional<SeismicSectionObject> after);
  QString generateUniqueLineCode() const;
  // 对比编辑前后的点位：位置（traceFrac/twtMs）变化时，Auto 用缓存层位重算，否则标 stale；Manual 只标 stale。
  void reconcileMarkerStratAfterMove(const SeismicSectionObject &before, SeismicSectionObject &after) const;
  void normalizeMarkerCoordinates(const SeismicSectionObject &section, SectionPointMarker &marker,
                                 MarkerCoordDomain domain = MarkerCoordDomain::Auto) const;

  ::metadata::SeismicSectionObjectStore *m_store = nullptr;
  SeismicSectionCollection m_collection;
  QString m_activeSectionId;
  QString m_activeMarkerId;
  QString m_activeZoneId;
  QVector<UndoEntry> m_undoStack;
  QVector<UndoEntry> m_redoStack;
  struct MarkerStratSource {
    QVector<HorizonProfileSample> horizons;
    MarkerStratInferInput ctx;
  };
  QHash<QString, MarkerStratSource> m_markerStratSources;
};

} // namespace paleo::seismicobj
