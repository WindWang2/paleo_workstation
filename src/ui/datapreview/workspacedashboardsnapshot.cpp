// 层：视图
#include "workspacedashboardsnapshot.h"
#include "../../workflow/projectareasummary.h"

#include <QCoreApplication>
#include <QWidget>
#include <QDir>
#include <QFileInfo>
#include <algorithm>

namespace paleo::dashboard {
namespace {

QString trDash(const char *text) {
  return QCoreApplication::translate("WorkspaceDashboard", text);
}

const std::array<const char *, 5> kStageKeys = {
    "well", "seismic", "factor", "map", "output",
};

QString deriveProjectName(const QString &projectPath, const QString &catalogDir) {
  if (!projectPath.isEmpty()) {
    const QFileInfo fi(projectPath);
    if (!fi.completeBaseName().isEmpty()) return fi.completeBaseName();
    return fi.fileName();
  }
  if (!catalogDir.isEmpty()) {
    const QString dirName = QDir(catalogDir).dirName();
    if (!dirName.isEmpty() && dirName != QLatin1String(".")) return dirName;
  }
  return {};
}

QString stageLabel(const QString &stage) {
  if (stage == QLatin1String("RAW")) return trDash("原始");
  if (stage == QLatin1String("DERIVED")) return trDash("派生");
  if (stage == QLatin1String("INTERMEDIATE")) return trDash("中间");
  if (stage == QLatin1String("OUTPUT")) return trDash("成果");
  return stage;
}

} // namespace

QString workspaceDashboardAssetTypeLabel(const QString &type) {
  if (type == QLatin1String("well_log")) return trDash("测井曲线");
  if (type == QLatin1String("well_head")) return trDash("井位坐标");
  if (type == QLatin1String("well_tops")) return trDash("井分层");
  if (type == QLatin1String("seismic") || type == QLatin1String("seismic_volume"))
    return trDash("地震体");
  if (type == QLatin1String("seismic_line")) return trDash("地震测线");
  if (type == QLatin1String("horizon")) return trDash("层位解释");
  if (type == QLatin1String("fault")) return trDash("断层解释");
  if (type == QLatin1String("paleogeographic_map")) return trDash("古地理图");
  if (type == QLatin1String("facies")) return trDash("沉积相");
  if (type == QLatin1String("time_depth")) return trDash("时深关系");
  if (type == QLatin1String("reference")) return trDash("参考资料");
  if (type == QLatin1String("document")) return trDash("文档报告");
  if (type == QLatin1String("image")) return trDash("图件影像");
  if (type.isEmpty()) return trDash("未分类");
  return type;
}

WorkspaceDashboardSnapshot buildWorkspaceDashboardSnapshot(
    CatalogQuery catalog, const WorkspaceDashboardHostContext &host) {
  WorkspaceDashboardSnapshot snap;
  snap.refreshedAt = QDateTime::currentDateTime();

  if (host.projectInfoProvider) {
    snap.project = host.projectInfoProvider();
  }
  if (host.viewInfoProvider) {
    snap.views = host.viewInfoProvider();
  }

  const bool catalogOpen = catalog && catalog->isOpen();
  if (catalogOpen) {
    if (!snap.project.projectOpen) snap.project.projectOpen = true;
    if (snap.project.projectPath.isEmpty()) snap.project.projectPath = catalog->projectDir();
    if (snap.project.projectName.isEmpty()) {
      snap.project.projectName = deriveProjectName(snap.project.projectPath, catalog->projectDir());
    }
    if (!snap.project.readOnly && catalog->isLockedReadOnly()) {
      snap.project.readOnly = true;
    }
  } else if (snap.project.projectOpen && snap.project.projectName.isEmpty()) {
    snap.project.projectName = deriveProjectName(snap.project.projectPath, {});
  }

  if (snap.project.crsDisplay.isEmpty() && snap.project.projectOpen) {
    snap.project.crsDisplay = trDash("局部测网 (Local Grid)");
  }

  const QVariantMap areaData = ProjectAreaSummary::snapshot(catalog);
  snap.catalogReady = !areaData.isEmpty();
  if (snap.catalogReady) {
    snap.wellCount = areaData.value(QStringLiteral("wells")).toInt();
    snap.positionedWellCount = areaData.value(QStringLiteral("positioned_wells")).toInt();
    snap.seismicSurveyCount = areaData.value(QStringLiteral("seismic_surveys")).toInt();
    snap.surveyAreaKm2 = areaData.value(QStringLiteral("survey_area_km2"), -1.0).toDouble();
    snap.wellEnvelopeKm2 = areaData.value(QStringLiteral("well_envelope_km2"), -1.0).toDouble();
    snap.assetCount = areaData.value(QStringLiteral("assets")).toInt();
    snap.versionCount = areaData.value(QStringLiteral("versions")).toInt();
    snap.paleomapCount = areaData.value(QStringLiteral("paleomaps")).toInt();
    snap.outputCount = areaData.value(QStringLiteral("outputs")).toInt();

    const QVariantMap counts = areaData.value(QStringLiteral("stage_counts")).toMap();
    for (const char *key : kStageKeys) {
      const QString k = QString::fromLatin1(key);
      snap.stageCounts.insert(k, counts.value(k).toInt());
    }

    const QVariantList horizonRows = areaData.value(QStringLiteral("horizons")).toList();
    snap.horizons.reserve(horizonRows.size());
    for (const QVariant &v : horizonRows) {
      const QVariantMap row = v.toMap();
      WorkspaceDashboardHorizonProgress item;
      item.horizon = row.value(QStringLiteral("horizon")).toString();
      item.displayName = row.value(QStringLiteral("label")).toString();
      if (item.displayName.isEmpty()) {
        item.displayName = item.horizon;
        if (item.displayName.startsWith(QLatin1String("agg-"))) {
          item.displayName = item.displayName.mid(4).replace(QLatin1Char('-'), QChar(0x2013));
        }
      }
      item.existingMaps = row.value(QStringLiteral("existing_maps")).toInt();
      for (int i = 0; i < 5; ++i) {
        item.stagePresent[i] = row.value(QString::fromLatin1(kStageKeys[i])).toBool();
      }
      snap.horizons.append(std::move(item));
    }
  } else {
    for (const char *key : kStageKeys) {
      snap.stageCounts.insert(QString::fromLatin1(key), 0);
    }
  }

  if (catalogOpen) {
    const QHash<QString, int> byType = catalog->assetCountsByType();
    for (auto it = byType.cbegin(); it != byType.cend(); ++it) {
      if (it.value() <= 0) continue;
      WorkspaceDashboardAssetTypeStat st;
      st.type = it.key();
      st.label = workspaceDashboardAssetTypeLabel(it.key());
      st.count = it.value();
      snap.assetBreakdown.append(std::move(st));
    }
    std::sort(snap.assetBreakdown.begin(), snap.assetBreakdown.end(),
              [](const WorkspaceDashboardAssetTypeStat &a,
                 const WorkspaceDashboardAssetTypeStat &b) {
                if (a.count != b.count) return a.count > b.count;
                return a.label < b.label;
              });

    const QVector<CatalogAsset> allAssets = catalog->assets();
    const int recentLimit = qMin(6, int(allAssets.size()));
    snap.recentAssets.reserve(recentLimit);
    for (int i = allAssets.size() - 1; i >= 0 && snap.recentAssets.size() < recentLimit; --i) {
      const CatalogAsset &asset = allAssets[i];
      const QVector<CatalogVersion> vers = catalog->versionsForAsset(asset.id);
      WorkspaceDashboardRecentAsset item;
      item.assetId = asset.id;
      item.displayName = asset.displayName.isEmpty() ? asset.id : asset.displayName;
      item.type = asset.type;
      item.typeLabel = workspaceDashboardAssetTypeLabel(asset.type);
      item.versionCount = vers.size();
      const CatalogVersion cur = catalog->currentVersion(asset.id);
      item.latestStage = stageLabel(cur.stage);
      snap.recentAssets.append(std::move(item));
    }

    snap.unresolvedLinkCount = catalog->unresolvedLinks().size();
    snap.invalidRoleLinkCount = catalog->invalidRoleLinks().size();
    snap.recoveredFromBackup = catalog->recoveredFromBackup();
    snap.backupRecoveryReason = catalog->lastBackupRecoveryReason();

    if (snap.unresolvedLinkCount > 0) {
      snap.healthAlerts.append({
          WorkspaceDashboardHealthAlert::Severity::Warning,
          trDash("存在 %1 条未决资料关联").arg(snap.unresolvedLinkCount),
          trDash("部分导入资料尚未绑定到具体井位或实体，建议在数据体检中核对。"),
          QStringLiteral("health"),
      });
    }
    if (snap.invalidRoleLinkCount > 0) {
      snap.healthAlerts.append({
          WorkspaceDashboardHealthAlert::Severity::Warning,
          trDash("存在 %1 条角色异常关联").arg(snap.invalidRoleLinkCount),
          trDash("链接角色与实体类型不匹配或未在角色词表中登记。"),
          QStringLiteral("health"),
      });
    }
    if (snap.recoveredFromBackup) {
      snap.healthAlerts.append({
          WorkspaceDashboardHealthAlert::Severity::Warning,
          trDash("目录已从备份自动恢复"),
          snap.backupRecoveryReason.isEmpty() ? trDash("主目录库曾检测到损坏并已回退至最近备份。")
                                              : snap.backupRecoveryReason,
          QStringLiteral("health"),
      });
    }
  }

  ErrorHub *hub = host.errorHub ? host.errorHub.data() : ErrorHub::global();
  if (hub) {
    const QVector<ErrorHub::Entry> entries = hub->entries();
    for (const ErrorHub::Entry &e : entries) {
      if (e.level == ErrorHub::Level::Error) ++snap.errorCount;
      else if (e.level == ErrorHub::Level::Warning) ++snap.warningCount;
    }
    if (snap.errorCount > 0) {
      snap.healthAlerts.prepend({
          WorkspaceDashboardHealthAlert::Severity::Error,
          trDash("运行期间记录 %1 条错误").arg(snap.errorCount),
          trDash("打开错误历史查看详细堆栈、来源模块与最近发生时间。"),
          QStringLiteral("errors"),
      });
    } else if (snap.warningCount > 0) {
      snap.healthAlerts.append({
          WorkspaceDashboardHealthAlert::Severity::Warning,
          trDash("运行期间记录 %1 条警告").arg(snap.warningCount),
          trDash("可前往错误历史复核潜在数据或操作提示。"),
          QStringLiteral("errors"),
      });
    }
  }

  return snap;
}

QString WorkspaceDashboardHostBridge::bridgeObjectName() {
  return QStringLiteral("workspaceDashboardHostBridge");
}

WorkspaceDashboardHostBridge::WorkspaceDashboardHostBridge(QObject *parent) : QObject(parent) {
  setObjectName(bridgeObjectName());
}

WorkspaceDashboardHostBridge *WorkspaceDashboardHostBridge::ensureFor(QObject *owner) {
  if (!owner) return nullptr;
  const auto children = owner->children();
  for (QObject *child : children) {
    if (child->objectName() == bridgeObjectName()) {
      if (auto *bridge = qobject_cast<WorkspaceDashboardHostBridge *>(child)) return bridge;
    }
  }
  return new WorkspaceDashboardHostBridge(owner);
}

WorkspaceDashboardHostBridge *WorkspaceDashboardHostBridge::findFor(const QWidget *widget) {
  for (const QObject *node = widget; node; node = node->parent()) {
    const auto children = node->children();
    for (QObject *child : children) {
      if (child->objectName() != bridgeObjectName()) continue;
      if (auto *bridge = qobject_cast<WorkspaceDashboardHostBridge *>(child)) return bridge;
    }
  }
  return nullptr;
}

void WorkspaceDashboardHostBridge::setHostContext(WorkspaceDashboardHostContext host) {
  m_host = std::move(host);
  m_hasHostContext = true;
  emit hostContextChanged();
}

void WorkspaceDashboardHostBridge::notifyDataChanged() {
  emit dataChanged();
}

} // namespace paleo::dashboard
