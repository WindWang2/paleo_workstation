// 层：视图
#pragma once
#include "domain/paleoexport.h"

#include "domain/seismic/seismicsectionobject.h"
#include "ui/host/ipaleoview.h"

#include <QPointer>
#include <QString>
#include <QWidget>

#include <functional>
#include <memory>

class QComboBox;
class QDoubleSpinBox;
class QToolButton;
class QUndoStack;

namespace paleo::seismicobj {
class SeismicSectionObjectController;
}
namespace paleo::workspace {
class ViewLinkageHub;
}

namespace seismic {

class SeismicSectionCanvas;

// 多实例地震剖面视图（实现 IPaleoView，可同时打开多条并嵌入 CompositeViewTab）。
// 精简单行工具栏 + 就地落点/拖拽/区间框选/相交线 + 每视图独立 QUndoStack（零重复底部坐标条）。
class PALEO_DOMAIN_UI_SEISMIC_EXPORT SeismicSectionView final
    : public QWidget,
      public paleo::workspace::IPaleoView {
  Q_OBJECT
public:
  explicit SeismicSectionView(const QString &instanceId,
                              paleo::seismicobj::SeismicSectionObjectController *controller,
                              QWidget *parent = nullptr);
  ~SeismicSectionView() override;

  SeismicSectionCanvas *canvas() const { return m_canvas; }
  QUndoStack *undoStack() const { return m_undoStack; }
  QString sectionId() const { return m_sectionId; }
  void bindSectionId(const QString &sectionId);
  void setSectionLoader(std::function<void(SeismicSectionView *, const paleo::seismicobj::SeismicSectionObject &)> loader);
  void syncFromController();
  void setLinkageHub(paleo::workspace::ViewLinkageHub *hub);
  void publishCompanionFootprints();
  void setEmbeddedToolbarVisible(bool visible);
  bool isEmbeddedToolbarVisible() const;
  void applyOverlayPreferences();
  void enableStrataPresentation();

  // IPaleoView contract
  QString viewInstanceId() const override { return m_instanceId; }
  QString viewTypeId() const override;
  QWidget *widget() const override { return const_cast<SeismicSectionView *>(this); }
  QWidget *createContextToolWidget(QWidget *parent) override;
  paleo::workspace::DataItemRef primaryItem() const override;
  QList<paleo::workspace::DataItemRef> boundItems() const override;
  paleo::VoidResult bindPrimary(const paleo::workspace::DataItemRef &item) override;
  paleo::VoidResult addOverlayItem(const paleo::workspace::DataItemRef &item) override;
  bool removeOverlayItem(const paleo::workspace::DataItemRef &item) override;
  QString title() const override;
  bool isDirty() const override;
  bool isReadOnly() const { return m_readOnly; }
  void setReadOnly(bool readOnly);
  paleo::workspace::IViewEditSession *editSession() const override { return m_editSession.get(); }
  paleo::workspace::ViewStatusReadout statusReadout() const override { return m_statusReadout; }
  paleo::workspace::LinkageChannel linkageChannel() const override { return m_channel; }
  void setLinkageChannel(paleo::workspace::LinkageChannel channel) override;
  void onLinkageEvent(const paleo::workspace::ViewLinkageEvent &event) override;
  QVariantMap saveViewState() const override;
  paleo::VoidResult restoreViewState(const QVariantMap &state) override;

signals:
  void statusReadoutChanged(const paleo::workspace::ViewStatusReadout &readout);
  void titleChanged(const QString &title);
  void dirtyStateChanged(bool dirty);
  void readOnlyChanged(bool readOnly);
  void intersectionJumpRequested(const QString &otherSectionId, double otherFrac);
  void markerLocateRequested(const QString &sectionId, const QString &markerId);
  void projectTo3DRequested(const QString &sectionId);
  void exportPresentationRequested(const QString &sectionId);
  void markAsEvidenceRequested(const QString &sectionId, const QString &markerId);
  void addMarkerAsSourceRequested(const QString &sectionId, const QString &markerId);

private:
  void buildToolbar();
  void wireCanvasAndController();
  void wireExtendedLinkage();
  QWidget *buildOverlayContextButton(QWidget *parent);
  void syncOverlayStateToCanvas();
  void saveOverlayPreferences() const;
  bool applySectionSnapshotEdit(const QString &label,
                                const paleo::seismicobj::SeismicSectionObject &before,
                                const paleo::seismicobj::SeismicSectionObject &after);
  void handlePointMarkerPlaced(int traceCol, double traceFrac, double twtMs,
                               double depthM, double mapX, double mapY);
  void handlePointMarkerMoved(const QString &markerId, double traceFrac, double twtMs,
                              double depthM, double mapX, double mapY);
  void handlePointMarkerContextMenu(const QString &markerId, const QPoint &globalPos);
  void handleZonePlaced(double startFrac, double endFrac, double topTwtMs, double bottomTwtMs);

  QString m_instanceId;
  QString m_sectionId;
  QList<paleo::workspace::DataItemRef> m_overlayItems;
  std::function<void(SeismicSectionView *, const paleo::seismicobj::SeismicSectionObject &)> m_sectionLoader;
  QPointer<paleo::seismicobj::SeismicSectionObjectController> m_controller;
  QPointer<paleo::workspace::ViewLinkageHub> m_linkageHub;
  SeismicSectionCanvas *m_canvas = nullptr;
  QUndoStack *m_undoStack = nullptr;
  std::unique_ptr<paleo::workspace::IViewEditSession> m_editSession;
  paleo::workspace::LinkageChannel m_channel = paleo::workspace::LinkageChannel::A;
  paleo::workspace::ViewStatusReadout m_statusReadout;
  bool m_readOnly = false;

  QWidget *m_toolbar = nullptr;
  QToolButton *m_btnZoomIn = nullptr;
  QToolButton *m_btnZoomOut = nullptr;
  QToolButton *m_btnFit = nullptr;
  QComboBox *m_cboColorMap = nullptr;
  QComboBox *m_cboDisplayMode = nullptr;
  QToolButton *m_btnPointMode = nullptr;
  QToolButton *m_btnZoneMode = nullptr;
  QToolButton *m_btnUndo = nullptr;
  QToolButton *m_btnRedo = nullptr;
  QToolButton *m_btnMore = nullptr;
  QDoubleSpinBox *m_spinGain = nullptr;
  bool m_ovHorizons = true;
  bool m_ovSecondary = false;
  bool m_ovStrataBands = false;
  double m_ovStrataAlpha = 0.22;
  bool m_ovWells = true;
  bool m_ovTops = true;
  bool m_ovFaults = true;
  bool m_ovMarkers = true;
  bool m_ovZones = true;
  bool m_ovIntersections = true;
  double m_ovWellBufferM = 500.0;
};

struct SeismicSectionViewFactoryHooks {
  std::function<void(SeismicSectionView *, const paleo::seismicobj::SeismicSectionObject &)>
      loadSectionData;
  std::function<void(const QString &otherSectionId, double otherFrac)> jumpToIntersection;
  std::function<void(const QString &sectionId)> projectTo3D;
  std::function<void(const QString &sectionId)> exportPresentation;
  std::function<void(const QString &sectionId, const QString &markerId)> markAsEvidence;
  std::function<void(const QString &sectionId, const QString &markerId)> addMarkerAsSource;
  paleo::workspace::ViewLinkageHub *linkageHub = nullptr;
  std::function<bool()> isReadOnly;
  std::function<void(SeismicSectionView *)> onViewCreated;
};

PALEO_DOMAIN_UI_SEISMIC_EXPORT std::shared_ptr<paleo::workspace::IPaleoViewFactory>
createSeismicSectionViewFactory(
    paleo::seismicobj::SeismicSectionObjectController *controller,
    SeismicSectionViewFactoryHooks hooks = {});

} // namespace seismic
