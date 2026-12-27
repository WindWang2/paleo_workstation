# QGIS native editing tools

Source: QGIS **final-4_2_3** (commit `b041a18904`),
https://github.com/qgis/QGIS/tree/final-4_2_3.
License: GPL-2.0-or-later (upstream copyright headers retained; see COPYING).

The original QGIS vector editing tools are compiled here because they belong
to QGIS's application library and bind to the `QgisApp` singleton. The
embedded workstation supplies that singleton through a minimal shim
(`qgisapp.h` / `qgis_app.h` here, implemented in
`src/qgis/nativeeditinghost.cpp`) owned by `QgisNativeEditingHost`, which
routes edits through the project's edit service.

Included upstream files (from `src/app` unless noted):

- `vertextool/qgsvertextool.{h,cpp}`, `vertextool/qgslockedfeature.{h,cpp}`,
  `vertextool/qgsvertexeditor.{h,cpp}`
- `qgsmaptooladdring`, `qgsmaptoolfillring`, `qgsmaptooldeletering`,
  `qgsmaptooladdpart`, `qgsmaptooldeletepart` (`.h/.cpp` each)
- `qgsmaptoolmovefeature`, `qgsmaptoolrotatefeature`, `qgsmaptoolscalefeature`,
  `qgsmaptoolsimplify`, `qgsmaptoolreshape`, `qgsmaptooloffsetcurve`,
  `qgsmaptoolreverseline`, `qgsmaptooltrimextendfeature` (`.h/.cpp` each)
- `qgsmaptoolsplitfeatures`, `qgsmaptoolsplitparts` (`.h/.cpp` each)
- `qgsmergeattributesdialog.{h,cpp}`
- `maptools/qgsmaptoolshape*.{h,cpp}` (circle, circular string, ellipse,
  rectangle, regular polygon shape digitizing tools and their abstract bases)
- `maptools/qgsavoidintersectionsoperation.{h,cpp}`
- `src/ui/qgsmergeattributesdialogbase.ui`, `src/ui/qgsoffsetuserinputwidget.ui`,
  `src/ui/qgssimplifytolerancedialog.ui` (compiled through AUTOUIC when the
  selected QGIS installation does not ship the generated header)

Deliberately not vendored: point-symbol rotation/offset tools, chamfer/fillet,
feature array, annotation tools, `qgsappmaptools`,
`qgsmaptoolsdigitizingtechniquemanager`, `qgsmaptooladdfeature`.

Embedding changes (upstream files are otherwise byte-identical):

1. Upstream explicit `#include "moc_*.cpp"` lines removed; CMake AUTOMOC is
   used instead.
2. `QgsVertexTool` passes the writable-layer lists it collects for multi-layer
   gestures through `QgisApp::instance()->participatingLayers(...)` (two
   sites: `editableVectorLayers` result near line 1897 and the topological
   `canvas()->layers(true)` list near line 2499). This is a paleo addition to
   the shim, not an upstream API; it implements the cross-layer editing switch
   and keeps constraint/facies-partition layers out of cross-layer gestures.
   Behaviour inside `moveVertex` etc. is untouched.
3. `qgsvertextool.cpp`: direct `#include "qgsgeometryengine.h"` added (was a
   transitive include only present in the libqgis_app build).
4. `qgsmaptoolfillring.cpp`: direct `#include <QApplication>` added (same
   transitive-include reason).
5. `qgsmaptoolsimplify.cpp`: direct `#include "qgsunittypes.h"` added (same
   transitive-include reason).

`qgisapp.h` / `qgis_app.h` are paleo shim headers, not upstream files;
`APP_EXPORT` is empty. The merge-features / merge-attributes operations are
ported from `QgisApp::mergeSelectedFeatures`,
`QgisApp::mergeAttributesOfSelectedFeatures` and `QgisApp::unionGeometries`
into `src/qgis/nativeedittools.cpp` with credit comments; the vendored
`QgsMergeAttributesDialog` and `QgsVectorLayerEditUtils::mergeFeatures` do the
heavy lifting unchanged.
