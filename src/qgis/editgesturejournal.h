// 层：QGIS 封装
#pragma once
#include "domain/paleoexport.h"
#include "domain/result.h"
#include <QObject>
#include <QString>
#include <QStringList>
#include <functional>
#include <memory>
#include <optional>

class QgsProject;
class QgsVectorLayer;

// Gesture journal for the vendored original QGIS editing tools (plan §2.2).
// Original tools write several undo commands — across several layers — inside
// one mouse gesture, and also commit from input widgets and the vertex table,
// so grouping is observed on the undo stack instead of wrapping writes:
// commands ending inside the same event-loop turn form one gesture.
// Replaces topologygesture (which stays untouched until callers migrate).
class PALEO_DATA_GIS_GUI_EXPORT QgisEditGestureJournal : public QObject
{
  Q_OBJECT
public:
  explicit QgisEditGestureJournal(QObject *parent = nullptr);
  ~QgisEditGestureJournal() override;

  // Follows layersAdded plus per-layer editingStarted/editingStopped.
  void watchProject(QgsProject *project);

  // Non-empty return = reject the whole gesture with this reason.
  using Guard = std::function<QString(QgsVectorLayer *)>;
  void setGuard(Guard guard);

  // Closes the open gesture now (guard evaluation included). Also called
  // implicitly by describe()/step().
  void flush();

  struct Step
  {
    bool available;
    QString text;
  };

  // Set only when the adjacent command belongs to a multi-command gesture.
  std::optional<Step> describe(QgsVectorLayer *layer, bool undo);

  // Non-flushing query for UI refresh slots that may fire while a macro is active.
  // Returns empty if an open gesture has not been closed yet.
  std::optional<Step> peek(QgsVectorLayer *layer, bool undo) const;

  // Moves the whole gesture one step; when one layer's block cannot move,
  // the blocks already moved are restored. Error means the step failed;
  // a successful false value means no adjacent gesture step is available.
  paleo::Result<bool> step(QgsVectorLayer *layer, bool undo);

signals:
  void gestureCommitted(const QStringList &layerIds, const QString &title);
  void gestureRejected(const QString &reason);

private:
  void notifyGestureCommitted(const QStringList &layerIds, const QString &title);
  void notifyGestureRejected(const QString &reason);
  struct Impl;
  std::unique_ptr<Impl> m;
};
