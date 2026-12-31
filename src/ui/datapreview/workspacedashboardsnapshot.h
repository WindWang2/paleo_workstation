// 层：视图
#pragma once
#include "domain/paleoexport.h"
#include "../../catalog/catalogquery.h"
#include "../../services/errorhub.h"

#include <QDateTime>
#include <QMap>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVector>
#include <array>
#include <functional>

namespace paleo::dashboard {

struct WorkspaceDashboardProjectInfo {
  bool projectOpen = false;
  QString projectName;
  QString projectPath;
  QString crsDisplay;
  QString activeHorizon;
  bool readOnly = false;
  bool hasUnsavedChanges = false;
  int declaredLayerCount = 0;
  int instantiatedLayerCount = 0;
};

struct WorkspaceDashboardViewInfo {
  int openViewCount = 0;
  QString activeViewTitle;
  QStringList openViewTitles;
};

struct WorkspaceDashboardAssetTypeStat {
  QString type;
  QString label;
  int count = 0;
};

struct WorkspaceDashboardRecentAsset {
  QString assetId;
  QString displayName;
  QString type;
  QString typeLabel;
  int versionCount = 0;
  QString latestStage;
};

struct WorkspaceDashboardHealthAlert {
  enum class Severity { Info, Warning, Error };
  Severity severity = Severity::Info;
  QString title;
  QString detail;
  QString actionKey; // "health" | "errors" | ""
};

struct WorkspaceDashboardHorizonProgress {
  QString horizon;
  QString displayName;
  int existingMaps = 0;
  std::array<bool, 5> stagePresent{false, false, false, false, false};
};

struct WorkspaceDashboardSnapshot {
  bool catalogReady = false;
  QDateTime refreshedAt;
  WorkspaceDashboardProjectInfo project;
  WorkspaceDashboardViewInfo views;

  int wellCount = 0;
  int positionedWellCount = 0;
  int seismicSurveyCount = 0;
  double surveyAreaKm2 = -1.0;
  double wellEnvelopeKm2 = -1.0;
  int assetCount = 0;
  int versionCount = 0;
  int paleomapCount = 0;
  int outputCount = 0;

  QVector<WorkspaceDashboardAssetTypeStat> assetBreakdown;
  QVector<WorkspaceDashboardRecentAsset> recentAssets;

  int errorCount = 0;
  int warningCount = 0;
  int unresolvedLinkCount = 0;
  int invalidRoleLinkCount = 0;
  bool recoveredFromBackup = false;
  QString backupRecoveryReason;
  QVector<WorkspaceDashboardHealthAlert> healthAlerts;

  QMap<QString, int> stageCounts;
  QVector<WorkspaceDashboardHorizonProgress> horizons;
};

struct WorkspaceDashboardHostContext {
  std::function<WorkspaceDashboardProjectInfo()> projectInfoProvider;
  std::function<WorkspaceDashboardViewInfo()> viewInfoProvider;
  QPointer<ErrorHub> errorHub;

  std::function<void()> onOpenProject;
  std::function<void()> onNewProject;
  std::function<void()> onImportData;
  std::function<void()> onOpenMainMap;
  std::function<void()> onOpenDataGraph;
  std::function<void()> onOpenHealthCheck;
  std::function<void()> onOpenErrorHistory;
  std::function<void(const QString &assetId)> onOpenAsset;
  std::function<void(const QString &presetId)> onApplyLayoutPreset;
  std::function<void()> onResetLayout;
  QList<QPair<QString, QString>> layoutPresets;
};

PALEO_DOMAIN_UI_WORKSPACE_EXPORT QString workspaceDashboardAssetTypeLabel(const QString &type);

PALEO_DOMAIN_UI_WORKSPACE_EXPORT WorkspaceDashboardSnapshot buildWorkspaceDashboardSnapshot(
    CatalogQuery catalog, const WorkspaceDashboardHostContext &host = {});

} // namespace paleo::dashboard
