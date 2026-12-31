// 层：视图
#pragma once
#include "domain/paleoexport.h"
#include "domain/wellsection.h"
#include "ui/wellsection/wellsectionscene.h"
#include "ui/wellsection/wellsectionstyle.h"

#include <QHash>
#include <QImage>
#include <QPair>
#include <QPoint>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>
#include <QtNumeric>

#include <functional>

class QAction;
class QGraphicsItem;
class QGraphicsScene;
class QLabel;
class QMenu;
class QPainterPath;
class QToolButton;

class PALEO_DOMAIN_UI_WELLS_EXPORT StratigraphySectionView final : public QWidget {
  Q_OBJECT
public:
  struct BoundaryMarker {
    QString id;
    QString label;
    double md = qQNaN();
    bool isCandidate = false;
    bool isL4Only = false;
  };
  struct WellInput {
    qlonglong wellId = 0;
    wellsection::Well baseWell;
    QVector<wellsection::Top> referenceTops;
  };
  struct CorrelationLink {
    double leftMd = 0.0;
    double rightMd = 0.0;
    QString name;
    QString status;
    QString source;
    QString level;
    double controlOffset = 0.0;
    bool dangling = false;
    QString linkId;
    double leftBottomMd = qQNaN();
    double rightBottomMd = qQNaN();
    int direction = 0;
    double score = 0.0;
    bool conflict = false;
    QString reviewReason;
  };
  struct CorrelationLinkSet {
    qlonglong leftWellId = 0;
    qlonglong rightWellId = 0;
    QVector<CorrelationLink> links;
  };

  explicit StratigraphySectionView(QWidget *parent = nullptr);
  ~StratigraphySectionView() override;

  QSize sizeHint() const override;

  void clearWells();
  void setBaseWells(const QVector<WellInput> &wells, const QStringList &availableMnemonics);
  void setBoundaries(const QHash<qlonglong, QVector<BoundaryMarker>> &byWell);
  void setCycles(const QHash<qlonglong, QVector<wellsection::CycleSegment>> &byWell);
  void updateDerivedCurves(const QHash<qlonglong, QVector<wellsection::Curve>> &curvesByWell);

  void setEditable(bool editable);
  bool isEditable() const { return m_editable; }

  void setDatumMarker(const QString &markerName);
  QString datumMarker() const { return m_st.datum.flattenTop; }

  void setCorrelationLinkSets(const QVector<CorrelationLinkSet> &sets);
  void clearCorrelationLinkSets() { setCorrelationLinkSets({}); }
  const CorrelationLinkSet *correlationLinkSet(qlonglong leftWellId,
                                               qlonglong rightWellId) const;
  void setLinkEditMode(bool on);
  bool linkEditMode() const { return m_linkEditMode; }

  using DragRangeCallback = std::function<QPair<double, double>(qlonglong, const QString &)>;
  void setDragRangeCallback(DragRangeCallback cb);

  void setSelectionHighlight(qlonglong wellId, const QString &boundaryId,
                             double cycleTop = qQNaN(), double cycleBottom = qQNaN(),
                             const QString &cycleId = QString());
  void clearPickedDepth();

  void setSectionTemplate(const wellsection::SectionTemplate &t);
  wellsection::SectionTemplate sectionTemplate() const { return m_tpl; }
  QStringList templateMnemonics() const { return m_tpl.mnemonics(); }

  void setThemeId(const QString &id);
  QString themeId() const { return m_themeId; }

  void setSpacingMode(wellsection::SpacingMode mode);
  wellsection::SpacingMode spacingMode() const { return m_spacing; }

  void setDisplayDepthRange(double top, double bottom);
  QPair<double, double> displayDepthRange() const;
  double displayOffset(qlonglong wellId) const;
  QPair<double, double> wellDepthRange(qlonglong wellId) const;
  void zoomDepth(double factor, double anchorDisplayDepth = qQNaN(), int viewportY = -1);

  QImage renderImage(double scale = 1.0) const;
  bool exportTo(const QString &path) const;

  int wellCount() const { return m_st.wells.size(); }
  qlonglong wellIdAt(int index) const;
  const wellsection::Well *wellAt(int index) const;
  int linkCount() const;
  double pxPerMeter() const { return m_st.pxPerMeter; }
  qreal boundarySceneY(qlonglong wellId, const QString &label) const;
  QPoint pointForWellMd(qlonglong wellId, double md) const;
  QPoint pointForWellCycle(qlonglong wellId, const QString &cycleId) const;
  QWidget *canvasViewport() const;

signals:
  void depthPicked(qlonglong wellId, double md);
  void boundarySelected(qlonglong wellId, const QString &boundaryId);
  void cycleSelected(qlonglong wellId, const QString &cycleId);
  void boundaryMoved(qlonglong wellId, const QString &boundaryId, double newMd, bool freePlacement);
  void wellSelected(qlonglong wellId);
  void wellOrderChanged(const QList<qlonglong> &order);
  void templateMnemonicsChanged();
  void displayDepthRangeChanged(double top, double bottom);
  void fitRequested();
  void loadWellsRequested();
  void linkEditModeChanged(bool on);
  void manualLinkDragged(qlonglong leftWell, double leftMd,
                         qlonglong rightWell, double rightMd);
  void linkBendDragged(const QString &linkId, double controlOffset);
  void linkMenuRequested(const QString &linkId, double controlOffset, const QPoint &globalPos);

protected:
  bool eventFilter(QObject *watched, QEvent *event) override;
  void showEvent(QShowEvent *event) override;

private:
  class BoundaryOverlayItem;

  QGraphicsItem *createOverlayItem();
  void relayoutOverlayItem();
  void buildToolbar(QWidget *bar);
  void rebuildState(bool keepViewRange);
  void rebuildItems();
  void applyLayout();
  void rebuildGapWidths();
  void syncToolbarState();
  void updateReadout(const QString &text = QString());
  void updateIdleHover(const QPointF &scenePos);
  void openTracksDialog();
  const BoundaryMarker *hitBoundary(int col, double sceneY) const;
  const wellsection::CycleSegment *hitCycle(int col, double sceneX, double sceneY) const;
  void applyLiveDragMd(int col, const QString &label, double md);
  void emitRangeChanged();
  int columnIndexForWell(qlonglong wellId) const;
  void syncCustomLinkGaps();
  QPainterPath persistentLinkPath(int gapIdx, double leftMd, double rightMd,
                                    double controlOffset) const;
  QString hitPersistentLink(const QPointF &scenePos, int *gapOut = nullptr,
                            double *offsetOut = nullptr) const;
  void paintPersistentLinks(QPainter *p) const;
  QString linkHoverSummary(const QString &linkId) const;
  bool handleLinkEditEvent(QObject *watched, QEvent *event);

  enum class LinkDrag { None, NewLink, Bend };

  QVector<WellInput> m_baseWells;
  QHash<qlonglong, QVector<BoundaryMarker>> m_boundariesByWell;
  QHash<qlonglong, QVector<wellsection::CycleSegment>> m_cyclesByWell;
  QVector<CorrelationLinkSet> m_linkSets;
  QStringList m_availableMnemonics;

  wellsection::SectionTemplate m_tpl;
  QString m_themeId = QStringLiteral("colored");
  wellsection::SpacingMode m_spacing = wellsection::SpacingMode::Equal;
  wellsection::DepthWindow m_fullWindow;
  wellsectionui::RenderState m_st;

  bool m_editable = true;
  bool m_autoGap = true;
  bool m_hasLockedRange = false;
  QPair<double, double> m_lockedRange{0.0, 100.0};
  bool m_refitPending = false;
  bool m_syncingScroll = false;

  QGraphicsScene *m_scene = nullptr;
  wellsectionui::View *m_view = nullptr;
  wellsectionui::HeaderWidget *m_header = nullptr;
  QWidget *m_empty = nullptr;
  QGraphicsItem *m_overlayItem = nullptr;
  QVector<wellsectionui::ColumnItem *> m_colItems;
  QVector<wellsectionui::GapItem *> m_gapItems;

  QToolButton *m_tracksBtn = nullptr;
  QToolButton *m_themeBtn = nullptr;
  QToolButton *m_spacingBtn = nullptr;
  QToolButton *m_fitBtn = nullptr;
  QToolButton *m_exportBtn = nullptr;
  QMenu *m_themeMenu = nullptr;
  QMenu *m_spacingMenu = nullptr;
  QLabel *m_readout = nullptr;
  QString m_hoverText;

  DragRangeCallback m_dragRangeCallback;
  qlonglong m_selectedWellId = 0;
  QString m_selectedBoundaryId;
  double m_selectedCycleTop = qQNaN();
  double m_selectedCycleBottom = qQNaN();
  qlonglong m_pickedWellId = 0;
  double m_pickedMd = qQNaN();

  bool m_dragActive = false;
  bool m_dragMoved = false;
  bool m_dragFreePlacement = false;
  int m_dragCol = -1;
  qlonglong m_dragWellId = 0;
  QString m_dragBoundaryId;
  QString m_dragLabel;
  double m_dragOrigMd = qQNaN();
  double m_dragCurrentMd = qQNaN();
  double m_dragGrabOffset = 0.0;
  QPair<double, double> m_dragRange{0.0, 0.0};
  QPoint m_pressPos;

  int m_pickPressCol = -1;
  bool m_panning = false;
  QPoint m_pickPressPos;
  QPoint m_lastPanPos;

  bool m_linkEditMode = false;
  LinkDrag m_linkDrag = LinkDrag::None;
  int m_linkDragCol = -1;
  qlonglong m_linkDragWellId = 0;
  double m_linkDragStartMd = qQNaN();
  QPointF m_linkDragStartScene;
  QPointF m_linkDragCurrentScene;
  QString m_bendLinkId;
  double m_bendGapWidth = 1.0;
  double m_bendMidX = 0.0;
  double m_bendLive = 0.0;
  QString m_hoverLinkId;
};
