// 层：QGIS 封装
#pragma once
#include "domain/paleoexport.h"
#include "domain/result.h"
#include <QString>

class QgsMapCanvas;
class QgsMapTool;
class QgsVectorLayer;
class QWidget;

// Factory and enablement rules for the vendored original QGIS editing tools.
// Everything lives behind this namespace so the vendored classes never leave
// the DLL surface.
namespace paleo::nativeedit {

enum class Tool
{
  VertexActiveLayer,
  VertexAllLayers,
  Move,
  CopyMove,
  Rotate,
  Scale,
  Simplify,
  Reshape,
  OffsetCurve,
  ReverseLine,
  TrimExtend,
  SplitFeatures,
  SplitParts,
  AddRing,
  FillRing,
  DeleteRing,
  AddPart,
  DeletePart
};

// Caller owns the returned tool.
PALEO_DATA_GIS_GUI_EXPORT QgsMapTool *createTool(Tool tool, QgsMapCanvas *canvas);

// QGIS's own enable rules (ported from QgisApp::updateLayerActions /
// activateDeactivateLayerRelatedActions) plus the plan §2.4 policy table.
// Empty string = usable. Reasons are Chinese strings saying what to do.
// Not-yet-editing is NOT a reason: the toolbar starts the session.
PALEO_DATA_GIS_GUI_EXPORT QString unavailableReason(Tool tool, const QgsVectorLayer *layer);

enum class Operation
{
  MergeFeatures,
  MergeAttributes,
  Cut,
  Copy,
  Paste,
  DeleteSelected
};

PALEO_DATA_GIS_GUI_EXPORT QString unavailableReason(Operation op, const QgsVectorLayer *layer);

// Runs the operation. Error means the operation failed; a successful false value
// means the user cancelled or the operation intentionally made no change.
PALEO_DATA_GIS_GUI_EXPORT paleo::Result<bool> run(Operation op, QgsVectorLayer *layer, QWidget *dialogParent);

// Test seam: preset the merge-attributes choice so tests do not need the dialog.
// sourceFeatureId < 0 clears the preset (dialog shows again).
PALEO_DATA_GIS_GUI_EXPORT void presetMergeAttributesChoice(qint64 sourceFeatureId);

// Registers all vendored shape map-tool classes with QgsGui::mapToolShapeRegistry(). Idempotent.
PALEO_DATA_GIS_GUI_EXPORT void registerShapeTools();

} // namespace paleo::nativeedit
