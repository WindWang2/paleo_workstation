// qgisapp.h — paleo shim for the QgisApp singleton surface used by the vendored
// original QGIS editing tools. Only the entry points referenced by the vendored
// files are declared; the implementation lives in src/qgis/nativeeditinghost.cpp.
// This is NOT the upstream qgisapp.h (which is thousands of lines of libqgis_app
// internals); keep it minimal and in sync with nativeeditinghost.cpp.
#ifndef QGISAPP_H
#define QGISAPP_H

#include "qgis_app.h"

#include <QObject>
#include <QList>

class QgsMessageBar;
class QgsAdvancedDigitizingDockWidget;
class QgsStatusBar;
class QgsVectorLayerTools;
class QgsVertexEditor;
class QgsMapCanvas;
class QgsVectorLayer;
class QgsMapLayer;
class QgsFeature;
typedef QList<QgsFeature> QgsFeatureList;

class APP_EXPORT QgisApp : public QObject
{
    Q_OBJECT
  public:
    // Null when no QgisNativeEditingHost exists (e.g. tests that never created one).
    static QgisApp *instance();

    QgsMessageBar *messageBar();
    QgsAdvancedDigitizingDockWidget *cadDockWidget();
    QgsStatusBar *statusBarIface();
    QgsVectorLayerTools *vectorLayerTools();
    QgsVertexEditor *vertexEditor();
    QgsMapCanvas *mapCanvas();
    void addUserInputWidget( QWidget *widget );

    // Ported from QgisApp::pasteFeatures (GPL-2.0-or-later, QGIS final-4_2_3):
    // adds the feature list inside the caller's already-open edit command,
    // closes the command, selects the new features and reports to the message bar.
    void pasteFeatures( QgsVectorLayer *pasteVectorLayer, int invalidGeometriesCount, int nTotalFeatures, QgsFeatureList &features, bool duplicateFeature = false );

    // paleo addition, not upstream: filters the writable layers a multi-layer
    // gesture may touch. With cross-layer editing disabled only the canvas
    // current layer participates; constraint and facies-partition layers never
    // participate unless they are the current layer.
    QList<QgsVectorLayer *> participatingLayers( const QList<QgsVectorLayer *> &layers );
    QList<QgsMapLayer *> participatingLayers( const QList<QgsMapLayer *> &layers );

  signals:
    void newProject();
    void projectRead();

  private:
    void notifyNewProject() { emit newProject(); }
    void notifyProjectRead() { emit projectRead(); }
    explicit QgisApp( QObject *parent = nullptr );
    ~QgisApp() override;
    friend class QgisNativeEditingHost;
    struct Impl;
    Impl *m = nullptr;
};

#endif // QGISAPP_H
