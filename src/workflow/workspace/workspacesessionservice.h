// 层：功能
#pragma once

#include "domain/paleoexport.h"
#include "domain/result.h"
#include "domain/workspace/viewlayoutnode.h"

#include <QList>
#include <QString>
#include <QVariantMap>

#include <optional>

namespace paleo::workspace {

namespace CompositePresetIds {
inline constexpr const char *kWellSeismicJoint = "preset.well_seismic_joint";
inline constexpr const char *kSeismic3DTriple = "preset.seismic_3d_triple";
inline constexpr const char *kMapSeismicSplit = "preset.map_seismic_split";
inline constexpr const char *kPaleoMultiEvidence = "preset.paleo_multi_evidence";
inline constexpr const char *kCrosswellStratigraphy = "preset.crosswell_stratigraphy";
} // namespace CompositePresetIds

struct CompositePreset {
  QString id;
  QString name;
  QString description;
  bool builtin = false;
  ViewLayoutNode rootLayout;
};

struct WorkspaceTabSnapshot {
  QString tabId;
  QString title;
  bool isComposite = false;
  ViewLayoutNode layout;
  bool active = false;
  QString focusedPaneId;
};

struct WorkspaceSessionSnapshot {
  int version = 1;
  QString projectPath;
  QList<WorkspaceTabSnapshot> tabs;
};

// Manages built-in & custom composite view presets and atomic JSON workspace session persistence.
class PALEO_DOMAIN_WORKFLOW_EXPORT WorkspaceSessionService {
public:
  static QList<CompositePreset> builtinPresets();
  static std::optional<CompositePreset> builtinPreset(const QString &presetId);

  static paleo::Result<QList<CompositePreset>> loadCustomPresets(const QString &jsonFilePath);
  static paleo::VoidResult saveCustomPreset(const QString &jsonFilePath,
                                            const CompositePreset &preset);
  static paleo::VoidResult removeCustomPreset(const QString &jsonFilePath,
                                              const QString &presetId);

  static QVariantMap toVariantMap(const WorkspaceSessionSnapshot &snapshot);
  static paleo::Result<WorkspaceSessionSnapshot> fromVariantMap(const QVariantMap &map);

  static paleo::VoidResult saveSessionFile(const QString &jsonFilePath,
                                           const WorkspaceSessionSnapshot &snapshot);
  static paleo::Result<WorkspaceSessionSnapshot> loadSessionFile(const QString &jsonFilePath);
};

} // namespace paleo::workspace
