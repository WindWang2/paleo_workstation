// 层：视图
#pragma once
#include "domain/paleoexport.h"
#include <functional>
#include <memory>
#include <qgsmaptooldigitizefeature.h>
#include <qgsmaptooledit.h>
#include <QPointer>
#include <QString>

class QgsMapCanvas;
class QgsAdvancedDigitizingDockWidget;
class QgsVectorLayer;
class QgsFeature;
class QgsMapMouseEvent;
class QgsMapToolShapeMetadata;
class QKeyEvent;

// ui/edittools/ — vector editing toolset (digitizing & click-delete).
// Edit behavior rides QGIS-native machinery only: QgsMapToolDigitizeFeature
// for capture (rubber bands, CAD dock, snapping, curves/streaming/shapes),
// QgsMapToolEdit helpers for edit-tool chrome, and every geometry mutation
// goes through QgsVectorLayer's edit buffer (beginEditCommand/endEditCommand).
//
// Shared signal contract:
//   featureEdited(QString layerId) — one edit command group landed in the
//                                    target layer's edit buffer;
//   editAborted()                  — user cancelled the in-flight gesture;
//   commitRefused(QString reason)  — commit gate refused the feature.
//
// Target-layer rule: constructed with a layer → bound strictly to that layer
// (destroyed → nullptr, never retargets). Constructed with nullptr → follows
// the canvas current vector layer.
class PALEO_DOMAIN_UI_WELLS_EXPORT PaleoAddFeatureTool : public QgsMapToolDigitizeFeature
{
    Q_OBJECT
  public:
    using AttributeFormHandler = std::function<bool( QgsVectorLayer *, QgsFeature & )>;
    using CommitGuard = std::function<bool( QString *reason )>;

    // cadDock is injected by the embedder (shared dock) or, when nullptr, a
    // canvas-owned dock is fabricated — QgsMapToolAdvancedDigitizing requires
    // a non-null dock.
    explicit PaleoAddFeatureTool( QgsMapCanvas *canvas,
                                  QgsAdvancedDigitizingDockWidget *cadDock = nullptr,
                                  QgsMapToolCapture::CaptureMode mode = QgsMapToolCapture::CaptureNone,
                                  QgsVectorLayer *layer = nullptr );
    ~PaleoAddFeatureTool() override;

    void activate() override;
    void deactivate() override;

    QgsVectorLayer *targetLayer() const;
    int committedCount() const { return mCommittedCount; }

    // Configure capture technique (straight/circular/streaming/bezier/NURBS/shape).
    // Applied immediately and re-applied on activate() so shape sub-tools arm reliably.
    void applyCaptureTechnique( Qgis::CaptureTechnique technique,
                                const QgsMapToolShapeMetadata *shapeMeta = nullptr );
    Qgis::CaptureTechnique configuredTechnique() const { return mTechnique; }
    const QgsMapToolShapeMetadata *configuredShape() const { return mShapeMeta; }

    // Optional post-digitize attribute form ("绘制后填写属性", default off).
    void setOpenFormAfterDigitizing( bool enabled );
    bool openFormAfterDigitizing() const { return mOpenFormAfterDigitizing; }
    void setAttributeFormHandler( AttributeFormHandler handler );
    void setCommitGuard( CommitGuard guard );

  signals:
    void featureEdited( const QString &layerId );
    void commitRefused( const QString &reason );
    void editAborted();

  protected:
    void keyPressEvent( QKeyEvent *e ) override;
    void cadCanvasReleaseEvent( QgsMapMouseEvent *e ) override;

  private:
    void onDigitizingCompleted( const QgsFeature &digitizedFeature );

    QPointer<QgsVectorLayer> mLayer; // not owned
    bool mBoundToLayer = false;      // constructed with a layer: never fall back
    int mCommittedCount = 0;
    Qgis::CaptureTechnique mTechnique = Qgis::CaptureTechnique::StraightSegments;
    const QgsMapToolShapeMetadata *mShapeMeta = nullptr; // registry-owned metadata
    bool mOpenFormAfterDigitizing = false;
    AttributeFormHandler mAttributeFormHandler;
    CommitGuard mCommitGuard;
};

// Delete: click chooses one feature UNDER the cursor on the target layer —
// hit-tested with the native vertex-search tolerance (QGIS map-tool convention:
// the gesture acts on what it points at, never on the whole selection).
// Nothing hit → messageEmitted warning, no editAborted. Esc emits editAborted.
class PALEO_DOMAIN_UI_WELLS_EXPORT PaleoDeleteFeatureTool : public QgsMapToolEdit
{
    Q_OBJECT
  public:
    explicit PaleoDeleteFeatureTool( QgsMapCanvas *canvas, QgsVectorLayer *layer = nullptr );
    ~PaleoDeleteFeatureTool() override;

    void activate() override;
    void deactivate() override;

    QgsVectorLayer *targetLayer() const;
    int deletedCount() const { return mDeletedCount; }

  signals:
    void featureEdited( const QString &layerId );
    void editAborted();

  protected:
    void canvasMoveEvent( QgsMapMouseEvent *event ) override;
    void canvasReleaseEvent( QgsMapMouseEvent *e ) override; // choose one hit
    void keyPressEvent( QKeyEvent *e ) override;             // Esc → editAborted

  private:
    QPointer<QgsVectorLayer> mLayer; // not owned
    bool mBoundToLayer = false;
    std::unique_ptr<class MapFeaturePicker> mPicker;
    int mDeletedCount = 0;
};
