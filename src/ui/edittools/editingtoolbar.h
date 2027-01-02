// 层：视图
#pragma once
#include "domain/paleoexport.h"
#include <QPointer>
#include <QSet>
#include <QWidget>
#include <QString>
#include <QList>
#include <functional>
#include <memory>

#include "editingundostack.h"
#include "undogrouprouter.h"

class QgsMapCanvas;
class QgsProject;
class QgsVectorLayer;
class QgsMapToolShapeMetadata;
class QgsAdvancedDigitizingDockWidget;
class QgsVertexEditor;
class QgsRubberBand;
class QgsMapTool;
class QToolBar;
class QComboBox;
class QLabel;
class QAction;
class QActionGroup;
class QMenu;
class QSpinBox;
class QToolButton;
class QStatusBar;
class QgisEditingService;
class QgisSnappingService;
class QgisTopologyGuard;
class QgisNativeEditingHost;
class QgisEditGestureJournal;

namespace paleo::nativeedit {
enum class Tool;
enum class Operation;
} // namespace paleo::nativeedit

// ui/edittools/ — PaleoEditingToolbar: the 「编辑」 toolbar host.
//
// Owns QgisNativeEditingHost (QgisApp shim for vendored QGIS 4.2.3 editing
// tools), QgisEditGestureJournal (multi-command/multi-layer undo grouping and
// post-gesture guards), multi-layer edit session tracking, and the full action
// surface exposed to WorkbenchContextToolbar and tests.
class PALEO_DOMAIN_UI_WELLS_EXPORT PaleoEditingToolbar : public QWidget
{
    Q_OBJECT
  public:
    explicit PaleoEditingToolbar( QgsMapCanvas *canvas, QWidget *parent = nullptr );
    ~PaleoEditingToolbar() override;

    void setLayers( const QList<QgsVectorLayer *> &layers );
    void setProject( QgsProject *project );
    void refreshFromProject();

    using LayerFilter = std::function<bool( const QgsVectorLayer * )>;
    void setLayerFilter( LayerFilter filter );
    void setCustomAddPointHandler( std::function<bool( const QString &paleoLayerId )> handler );
    bool selectLayerByPaleoKey( const QString &paleoLayerId );
    bool startEditingLayerById( const QString &layerId );
    LayerFilter layerFilter() const { return mLayerFilter; }

    void setMutationGuard( LayerFilter guard ) { mMutationGuard = std::move( guard ); }

    void setEditingService( QgisEditingService *service );
    void setSnappingService( QgisSnappingService *service );
    void setTopologyGuard( QgisTopologyGuard *guard );
    QgisSnappingService *snappingService() const;
    QgisTopologyGuard *topologyGuard() const;
    void bindStatusMessages( QStatusBar *status );

    QgsVectorLayer *currentLayer() const;
    QObject *currentLayerObj() const;
    QString currentLayerPaleoId() const;
    QString currentLayerName() const;
    void setCurrentLayer( QgsVectorLayer *layer );

    bool isEditing() const;
    bool isManagedSession( const QgsVectorLayer *layer ) const;
    QList<QgsVectorLayer *> activeManagedLayers() const;
    PaleoUndoStack *undoStack() const { return mUndoStack.get(); }

    // Native editing host & docks (placed by the shell in right tool panels / snapping strip).
    QgisNativeEditingHost *nativeEditingHost() const { return mNativeHost.get(); }
    QgisEditGestureJournal *gestureJournal() const { return mJournal.get(); }
    QgsAdvancedDigitizingDockWidget *cadDock() const;
    QgsVertexEditor *vertexEditorDock() const;
    QWidget *cadDockWidget() const;
    QWidget *vertexEditorWidget() const;
    QWidget *userInputBar() const;
    QMenu *shapeMenu() const { return mShapeMenu; }

    // Action surface (for host wiring, WorkbenchContextToolbar, and tests).
    QAction *actionEditMode() const { return mActionEditMode; }
    QAction *actionSelect() const { return mActionSelect; }
    QAction *actionAddFeature() const { return mActionAddFeature; }
    QAction *actionAddPoint() const { return mActionAddPoint; }
    QAction *actionAddLine() const { return mActionAddLine; }
    QAction *actionAddPolygon() const { return mActionAddPolygon; }
    QAction *actionCaptureStraight() const { return mActionTechStraight; }
    QAction *actionCaptureCircular() const { return mActionTechCircular; }
    QAction *actionCaptureStreaming() const { return mActionTechStreaming; }
    QAction *actionCaptureBezier() const { return mActionTechBezier; }
    QAction *actionCaptureNurbs() const { return mActionTechNurbs; }
    QAction *actionCaptureShape() const { return mActionTechShape; }
    QAction *actionOpenFormAfterAdd() const { return mActionOpenFormAfterAdd; }

    QAction *actionVertexEdit() const { return mActionVertexEdit; }
    QAction *actionVertexAllLayers() const { return mActionVertexAllLayers; }
    QAction *actionVertexEditorPanel() const { return mActionVertexEditorPanel; }

    QAction *actionMove() const { return mActionMove; }
    QAction *actionCopyMove() const { return mActionCopyMove; }

    QAction *actionDeleteFeatures() const { return mActionDeleteFeatures; }
    QAction *actionDeleteSelection() const { return mDeleteSelection; }

    QAction *actionSplitFeature() const { return mActionSplitFeature; }
    QAction *actionSplitParts() const { return mActionSplitParts; }

    QAction *actionMergeFeatures() const { return mActionMergeFeatures; }
    QAction *actionMergeAttributes() const { return mActionMergeAttributes; }

    QAction *actionRotate() const { return mActionRotate; }
    QAction *actionScale() const { return mActionScale; }
    QAction *actionSimplify() const { return mActionSimplify; }
    QAction *actionReshape() const { return mActionReshape; }
    QAction *actionOffsetCurve() const { return mActionOffsetCurve; }
    QAction *actionReverseLine() const { return mActionReverseLine; }
    QAction *actionTrimExtend() const { return mActionTrimExtend; }
    QAction *actionAddRing() const { return mActionAddRing; }
    QAction *actionRing() const { return mActionAddRing; }
    QAction *actionFillRing() const { return mActionFillRing; }
    QAction *actionDeleteRing() const { return mActionDeleteRing; }
    QAction *actionAddPart() const { return mActionAddPart; }
    QAction *actionDeletePart() const { return mActionDeletePart; }

    QAction *actionCutFeatures() const { return mActionCutFeatures; }
    QAction *actionCopyFeatures() const { return mActionCopyFeatures; }
    QAction *actionPasteFeatures() const { return mActionPasteFeatures; }
    QAction *actionCad() const { return mActionCad; }

    QAction *actionSplitFacies() const { return mActionSplitFacies; }
    QAction *actionPaintFacies() const { return mActionPaintFacies; }
    QAction *actionMergeFacies() const { return mActionMergeFacies; }
    QAction *actionFaciesOperations() const { return mActionFaciesOperations; }
    QComboBox *partitionCodeCombo() const { return mPartitionCode; }

    QAction *actionTopological() const { return mActionTopological; }
    QAction *actionCrossLayerTopo() const { return mActionCrossLayerTopo; }
    QAction *actionSave() const { return mActionSave; }
    QAction *actionCancel() const { return mActionCancel; }
    QAction *actionUndo() const { return mActionUndo; }
    QAction *actionRedo() const { return mActionRedo; }

    void setSecondaryUndo( PaleoUndoTarget target );
    void setUndoRouter( PaleoUndoGroupRouter *router );
    void refreshUndoActions();
    PaleoUndoTarget canvasUndoTarget();
    bool triggerShapeById( const QString &shapeId );

    QSpinBox *snapToleranceSpin() const { return mSnapTolerance; }
    QSpinBox *undoDepthSpin() const { return mUndoDepth; }
    QToolBar *toolBar() const { return mToolBar; }
    QComboBox *layerCombo() const { return mLayerCombo; }
    QLabel *stateLabel() const { return mStateLabel; }

  public slots:
    bool startEditing();
    bool saveEditing();
    bool cancelEditing();

  signals:
    void editingStarted( const QString &layerId );
    void editingStopped( const QString &layerId, bool saved );
    void featureEdited( const QString &layerId );
    void editRefused( const QString &reason );
    void stateChanged();

  private:
    void buildUi();
    void initNativeHost();
    void buildCaptureTechniqueMenu( QMenu *addMenu );
    void populateShapeMenu();
    void buildNativeEditingMenus();
    void wireNativeActions();
    void syncDockToggles();
    void updateCaptureTechniqueStates( const QString &noEdit );
    void updateNativeActionStates( const QString &noEdit );
    void applyTechniqueToActiveTool();
    bool runNativeOperation( paleo::nativeedit::Operation op );
    bool activateNativeTool( QAction *action, paleo::nativeedit::Tool tool );
    QList<QAction *> allCheckableToolActions() const;
    QAction *findNativeToolForAction( QAction *action, paleo::nativeedit::Tool *outTool ) const;
    void pruneManagedSessions();
    void trackManagedSession( QgsVectorLayer *layer );
    int otherManagedSessionCount( const QgsVectorLayer *exclude ) const;
    void finalizeAllSessions( const QString &reason );

    void buildPartitionControls();
    void buildAdvancedGeometryActions();
    void updateAdvancedGeometryActions( const QString &noEdit );
    int currentLayerGeometryKind() const;
    void applyFallbackSnapTolerance( int px );
    void onSnapToleranceSpinChanged( int px );
    void buildAddFeatureControl();
    void buildDeleteSelectionAction();
    void updateDeleteSelectionAction();
    void wireToolActions();
    void installCanvasUndoShortcuts( QWidget *canvas );
    void uncheckTools();
    void updatePartitionControls( const QString &noEdit );
    int choosePaintCode();
    void mergePartition();
    bool allowMutation();
    void installTool( QgsMapTool *tool, QgsVectorLayer *targetLayer = nullptr );
    void refreshCombo( bool allowFallback = true );
    void updateActionStates();
    void updateStateLabel();
    void updateEditHighlight();
    void onEditToolTriggered();
    QgsVectorLayer *editableTarget() const;

    void finalizeSession( QgsVectorLayer *layer, const QString &reason );
    void finalizeSession( const QString &reason );
    void finishSession( const QString &id, bool saved );
    void watchProject( QgsProject *project );

    QPointer<QgsMapCanvas> mCanvas;
    QList<QPointer<QgsVectorLayer>> mLayers;
    LayerFilter mLayerFilter;
    std::function<bool( const QString &paleoLayerId )> mCustomAddPointHandler;
    LayerFilter mMutationGuard;
    QgisEditingService *mEditingService = nullptr;
    QPointer<QgisSnappingService> mSnappingService;
    QPointer<QgisTopologyGuard> mTopologyGuard;
    QPointer<QgsVectorLayer> mEditLayer;
    QSet<QgsVectorLayer *> mManagedSessions;
    QSet<QgsVectorLayer *> mWatchedSessionLayers;

    std::unique_ptr<QgisNativeEditingHost> mNativeHost;
    std::unique_ptr<QgisEditGestureJournal> mJournal;
    QPointer<QgsAdvancedDigitizingDockWidget> mCadDock;
    bool mDockSignalsWired = false;
    bool mVertexDockSignalsWired = false;

    QToolBar *mToolBar = nullptr;
    QComboBox *mLayerCombo = nullptr;
    QLabel *mStateLabel = nullptr;
    QAction *mActionSelect = nullptr;
    QAction *mActionEditMode = nullptr;
    QSpinBox *mSnapTolerance = nullptr;
    QSpinBox *mUndoDepth = nullptr;
    bool mSyncingSnapFromService = false;
    std::unique_ptr<QgsRubberBand> mEditHighlight;
    QList<QMetaObject::Connection> mHighlightConnections;

    QAction *mActionAddFeature = nullptr;
    QAction *mActionAddPoint = nullptr;
    QAction *mActionAddLine = nullptr;
    QAction *mActionAddPolygon = nullptr;
    QActionGroup *mTechniqueGroup = nullptr;
    QAction *mActionTechStraight = nullptr;
    QAction *mActionTechCircular = nullptr;
    QAction *mActionTechStreaming = nullptr;
    QAction *mActionTechBezier = nullptr;
    QAction *mActionTechNurbs = nullptr;
    QAction *mActionTechShape = nullptr;
    QAction *mActionOpenFormAfterAdd = nullptr;
    QMenu *mCaptureTechniqueMenu = nullptr;
    QMenu *mShapeMenu = nullptr;
    int mConfiguredTechnique = 0; // Qgis::CaptureTechnique::StraightSegments
    const QgsMapToolShapeMetadata *mConfiguredShape = nullptr;

    QAction *mActionVertexEdit = nullptr;
    QAction *mActionVertexAllLayers = nullptr;
    QAction *mActionVertexEditorPanel = nullptr;

    QAction *mActionMove = nullptr;
    QAction *mActionCopyMove = nullptr;

    QAction *mActionDeleteFeatures = nullptr;
    QAction *mDeleteSelection = nullptr;

    QAction *mActionSplitFeature = nullptr;
    QAction *mActionSplitParts = nullptr;

    QAction *mActionMergeFeatures = nullptr;
    QAction *mActionMergeAttributes = nullptr;

    QAction *mActionRotate = nullptr;
    QAction *mActionScale = nullptr;
    QAction *mActionSimplify = nullptr;
    QAction *mActionReshape = nullptr;
    QAction *mActionOffsetCurve = nullptr;
    QAction *mActionReverseLine = nullptr;
    QAction *mActionTrimExtend = nullptr;
    QAction *mActionAddRing = nullptr;
    QAction *mActionFillRing = nullptr;
    QAction *mActionDeleteRing = nullptr;
    QAction *mActionAddPart = nullptr;
    QAction *mActionDeletePart = nullptr;

    QAction *mActionCutFeatures = nullptr;
    QAction *mActionCopyFeatures = nullptr;
    QAction *mActionPasteFeatures = nullptr;
    QAction *mActionCad = nullptr;

    QAction *mActionSplitFacies = nullptr;
    QAction *mActionPaintFacies = nullptr;
    QAction *mActionMergeFacies = nullptr;
    QAction *mActionFaciesOperations = nullptr;
    QComboBox *mPartitionCode = nullptr;
    QToolButton *mPartitionButton = nullptr;
    QAction *mActionTopological = nullptr;
    QAction *mActionCrossLayerTopo = nullptr;
    QAction *mActionSave = nullptr;
    QAction *mActionCancel = nullptr;
    QAction *mActionUndo = nullptr;
    QAction *mActionRedo = nullptr;

    PaleoUndoTarget mSecondaryUndo;
    QPointer<PaleoUndoGroupRouter> mUndoRouter;
    QPointer<QStatusBar> mUndoStatus;
    QString m_saveSummary;
    void routeUndo( bool undo );
    PaleoUndoStep describeCanvasUndo( bool undo ) const;
    bool stepCanvasUndo( bool undo );
    QPointer<QgsMapTool> mActiveEditTool;
    QString mActiveToolTargetLayerId;
    QList<QPointer<QgsMapTool>> mRetiredTools;
    std::unique_ptr<PaleoUndoStack> mUndoStack;
    QPointer<QgsProject> mProject;
    QPointer<QgsProject> mWatchedProject;
};
