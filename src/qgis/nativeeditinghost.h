// 层：QGIS 封装
#pragma once
#include "domain/paleoexport.h"
#include <QObject>
#include <QPointer>
#include <QString>
#include <functional>
#include <memory>

class QWidget;
class QgsMapCanvas;
class QgsMessageBar;
class QgsVectorLayer;
class QgsVectorLayerTools;
class QgsAdvancedDigitizingDockWidget;
class QgsStatusBar;
class QgsVertexEditor;
class QgisEditingService;
class QgsClipboard;

// Host for the vendored original QGIS editing tools (vendor/qgis_editing).
// Owns the QgisApp shim instance the tools bind to, the user-input bar and the
// vertex editor dock. Edits started by tools go through QgisEditingService.
class PALEO_DATA_GIS_GUI_EXPORT QgisNativeEditingHost : public QObject
{
  Q_OBJECT
public:
  QgisNativeEditingHost(QgsMapCanvas *canvas, QgsAdvancedDigitizingDockWidget *cadDock, QObject *parent = nullptr);
  ~QgisNativeEditingHost() override;

  void setEditingService(QgisEditingService *service);
  QgisEditingService *editingService() const;

  // Cross-layer gesture participation policy: when the callable returns false,
  // only the canvas current layer may be written by multi-layer gestures.
  // Constraint and facies-partition layers never participate unless they are
  // the current layer. Default (unset) is cross-layer enabled.
  void setCrossLayerEnabled(std::function<bool()> enabled);
  bool participatingLayer(QgsVectorLayer *layer) const;

  // Container for addUserInputWidget plus a QgsStatusBar for tool hints;
  // hidden while both are empty. The caller places it in the layout.
  QWidget *userInputBar() const;
  QgsStatusBar *statusBar() const;

  // Lazily created vertex editor (a QgsDockWidget subclass).
  QgsVertexEditor *vertexEditorDock();

  QgsMapCanvas *mapCanvas() const;
  QgsMessageBar *messageBar() const;
  QgsVectorLayerTools *vectorLayerTools() const;
  QgsClipboard *clipboard() const;

  bool startEditing(QgsVectorLayer *layer);
  bool stopEditing(QgsVectorLayer *layer, bool allowCancel = true);
  bool saveEdits(QgsVectorLayer *layer);

  // Shim plumbing used by the QgisApp implementation in the .cpp; not part of
  // the shell-facing API.
  QgsAdvancedDigitizingDockWidget *cadDockWidgetForShim();
  void addUserInputWidgetForShim(QWidget *widget);
  // Hides the user input bar once input widgets and status hints are both gone.
  void updateUserInputBarVisibility();

  // Emits QgisApp::newProject/projectRead so capture-type tools drop in-progress input.
  void projectChanged();
  void projectRead();

signals:
  // Relays QgsMessageBar items so the shell can surface them in its own chrome.
  void messagePushed(const QString &title, const QString &text, int level);

private:
  struct Impl;
  std::unique_ptr<Impl> m;
};
