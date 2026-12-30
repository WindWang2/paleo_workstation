// 层：数据
#include "areamodel.h"
#include "originalpackage.h"
#include "areamodel_conventions.h"
#include <paleo_data/service.h>
#include <QDir>
#include <QFileInfo>
#include <QDebug>
#include <QElapsedTimer>
#include <algorithm>
#include <exception>

namespace paleo::area_model {
QString directory(const QString &project) { return QDir(project).filePath("artifacts/metadata/area-model"); }
bool ensureProject(const QString &project, QString *error) {
  paleo::data::DataService service; std::string detail;
  const auto root = directory(project).toUtf8().toStdString();
  const bool exists = QFileInfo::exists(directory(project) + "/data.sqlite");
  const bool ok = exists ? service.openProject(root, detail)
      : service.createProject(root, QFileInfo(project).fileName().toUtf8().toStdString(), detail);
  if (error) *error = QString::fromUtf8(detail);
  return ok && inheritSurveyHorizonConventions(service,error);
}
bool inheritProjectHorizonConventions(const QString &project,QString *error,const QString &verifiedStamp) {
  const auto root=directory(project);
  if(!verifiedStamp.isEmpty() && verifiedStamp==databaseStamp(root))return true;
  return !QFileInfo::exists(root+QStringLiteral("/data.sqlite"))||ensureProject(project,error);
}
bool importDirectory(const QString &project, const QString &source,
                     paleo::data::ImportReport &report, QString *error,
                     const std::function<bool()> &cancelled, const QStringList &excluded,
                     const std::function<void(int, int, const QString &)> &progress) {
  return importDirectoryWithCrs(project, source, report, error, cancelled, excluded, progress, {}, {});
}
// 导入收尾与时深口径确认共用：发布方案新修订，并把井上此前物化、物化后未被修改的生成道
// 原地刷新到新修订（道 id 不变）——此前每批导入收尾都会给每口井再添一条同名
// '地震层位' 道。报告里的层位矛盾与时深归一化剔除点逐条进日志，不静默。
static bool buildSeismicFramework(paleo::data::DataService &service, paleo::data::SeismicStratigraphyBuildReport *out,
                                  QString *error, const std::function<bool()> &cancelled,
                                  const std::function<void(int, int, const QString &)> *progress) {
  std::vector<paleo::data::DataEntry> horizons; std::string detail;
  if (!service.listData("horizons", 0, horizons, detail)) {
    if (error) *error = QString::fromUtf8(detail);
    return false;
  }
  if (horizons.size() < 2) {
    if (error) *error = QStringLiteral("工区有效地震层位少于 2 个，没有可重建的地震层位道");
    return false;
  }
  if (progress && *progress) (*progress)(0, 0, QStringLiteral("分析地震层位与时深关系，建立相邻层位之间的井震层段"));
  paleo::data::SeismicStratigraphyBuildOptions options;
  options.refreshMaterializedTracks = true;
  paleo::data::SeismicStratigraphyBuildReport report;
  try {
    if (!service.buildSeismicStratigraphicFramework(options, report, detail, cancelled)) {
      if (error) *error = QString::fromUtf8(detail);
      return false;
    }
  } catch (const std::exception &exception) {
    if (error) *error = QStringLiteral("地震层位框架构建异常：%1").arg(QString::fromUtf8(exception.what()));
    qWarning() << "area-seismic-stratigraphy exception:" << exception.what();
    return false;
  }
  qInfo() << "area-seismic-stratigraphy: scheme=" << QString::fromUtf8(report.schemeId)
          << "horizons=" << report.horizonCount << "intervals=" << report.intervalCount
          << "matched_wells=" << report.matchedWellCount << "skipped_wells=" << report.skippedWellCount
          << "td_points_dropped=" << report.tdPointsDropped << "wells_with_dropped_td=" << report.wellsWithDroppedTdPoints
          << "refreshed_tracks=" << report.refreshedTrackCount << "warnings=" << report.warnings.size();
  constexpr std::size_t kMaxLoggedWarnings = 50;
  for (std::size_t i = 0; i < report.warnings.size() && i < kMaxLoggedWarnings; ++i)
    qWarning() << "area-seismic-stratigraphy:" << QString::fromStdString(report.warnings[i]);
  if (out) *out = report;
  return true;
}
static bool finishImport(paleo::data::DataService &service, QString *error,
                        const std::function<bool()> &cancelled,
                        const std::function<void(int, int, const QString &)> &progress) {
  const auto stopped = [&] {
    if (!cancelled || !cancelled()) return false;
    if (error) *error = QStringLiteral("工区模型导入已取消");
    return true;
  };
  if (stopped()) return false;
  QElapsedTimer elapsed; elapsed.start();
  try {
    if (!inheritSurveyHorizonConventions(service, error)) return false;
  } catch (const std::exception &exception) {
    if (error) *error = QStringLiteral("地震层位约定继承异常：%1").arg(QString::fromUtf8(exception.what()));
    qWarning() << "area-seismic-stratigraphy convention exception:" << exception.what();
    return false;
  }
  if (stopped()) return false;
  std::vector<paleo::data::DataEntry> horizons; std::string detail;
  if (service.listData("horizons", 0, horizons, detail) && horizons.size() >= 2) {
    QString buildError;
    if (!buildSeismicFramework(service, nullptr, &buildError, cancelled, &progress))
      qWarning() << "area-seismic-stratigraphy skipped:" << buildError;
  }
  qInfo() << "area-import-finalization: elapsed_ms=" << elapsed.elapsed();
  return !stopped();
}
bool refreshSeismicStratigraphy(const QString &project, paleo::data::SeismicStratigraphyBuildReport *report,
                                QString *error, const std::function<bool()> &cancelled) {
  paleo::data::DataService service; std::string detail;
  if (!service.openProject(directory(project).toUtf8().toStdString(), detail)) {
    if (error) *error = QString::fromUtf8(detail);
    return false;
  }
  if (service.isReadOnly()) {
    if (error) *error = QStringLiteral("工区数据模型以只读方式打开，不能重建地震层位道");
    return false;
  }
  if (!inheritSurveyHorizonConventions(service, error)) return false;
  return buildSeismicFramework(service, report, error, cancelled, nullptr);
}
bool finalizeImport(const QString &project, QString *error,
                    const std::function<bool()> &cancelled,
                    const std::function<void(int, int, const QString &)> &progress) {
  paleo::data::DataService service; std::string detail;
  try {
    if (!service.openProject(directory(project).toUtf8().toStdString(), detail)) {
      if (error) *error = QString::fromUtf8(detail);
      return false;
    }
    return finishImport(service, error, cancelled, progress);
  } catch (const std::exception &exception) {
    if (error) *error = QStringLiteral("工区导入收尾异常：%1").arg(QString::fromUtf8(exception.what()));
    qWarning() << "area-import-finalization exception:" << exception.what();
    return false;
  }
}
static bool importWithCrs(const QString &project, const QString &source, bool singleFile,
                     paleo::data::ImportReport &report, QString *error,
                     const std::function<bool()> &cancelled, const QStringList &excluded,
                     const std::function<void(int, int, const QString &)> &progress,
                     const QString &crs, const QString &crsUnit, ImportFinalization finalization) {
  if (progress) progress(0, 0, QStringLiteral("初始化工区数据模型"));
  paleo::data::DataService service;
  std::string detail;
  const auto root = directory(project).toUtf8().toStdString();
  const bool exists = QFileInfo::exists(directory(project) + "/data.sqlite");
  if (!(exists ? service.openProject(root, detail)
               : service.createProject(root, QFileInfo(project).fileName().toUtf8().toStdString(), detail))) {
    if (error) *error = QString::fromUtf8(detail);
    return false;
  }
  paleo::data::ImportOptions options;
  options.copySources = false;
  options.bulkStagingMode = (finalization == ImportFinalization::Deferred);
  bool threadsConfigured = false;
  const int threads = qEnvironmentVariableIntValue("PALEO_IMPORT_PARSER_THREADS", &threadsConfigured);
  options.parserThreads = std::clamp(threadsConfigured ? threads : 4, 1, 4);
  bool pendingConfigured = false;
  const int pendingMb = qEnvironmentVariableIntValue("PALEO_IMPORT_PENDING_MB", &pendingConfigured);
  options.maxPendingBytes = qint64(std::clamp(pendingConfigured ? pendingMb : 512, 8, 1024)) * 1024 * 1024;
  options.parsing.comprehensiveWellMetreDepth = true;
  // A computation target is not a declaration of every input's source CRS.
  // Data_service collects explicit source declarations during parsing.
  if (!crs.isEmpty() && !service.setProjectCrs(crs.toUtf8().toStdString(), crsUnit.toUtf8().toStdString(), detail)) {
    if (error) *error = QString::fromUtf8(detail);
    return false;
  }
  for (const auto &path : excluded) options.excludedDirectories.push_back(path.toUtf8().toStdString());
  bool ok;
  if (singleFile) {
    if (progress) progress(0, 1, source);
    ok = service.importFile(source.toUtf8().toStdString(), options, report, detail, cancelled);
    if (progress && !report.cancelled) progress(1, 1, source);
  } else {
    ok = service.importDirectory(source.toUtf8().toStdString(), options, report, detail, [&progress](const paleo::data::ImportProgress &p) {
      if (!progress) return;
      const QString st = QString::fromUtf8(p.status);
      const QString file = p.file.empty() ? QString() : QFileInfo(QString::fromUtf8(p.file)).fileName();
      progress(p.completed, p.total, file.isEmpty() ? st : (st + QStringLiteral(": ") + file));
    }, cancelled);
  }
  if (finalization == ImportFinalization::Immediate && !report.cancelled &&
      (ok || report.imported > 0 || report.registered > 0 || report.cached > 0) &&
      !finishImport(service, error, cancelled, progress)) return false;
  qInfo() << "area-import: files=" << report.seen << "elapsed_ms=" << report.elapsedMs
          << "hash_ms=" << report.hashMs << "parse_ms=" << report.parseMs
          << "copy_ms=" << report.copyMs << "store_ms=" << report.storeMs
          << "hashed_bytes=" << report.hashedBytes << "workers=" << report.workerCount
          << "pending_bytes=" << options.maxPendingBytes << "copy_sources=false";
  if (error) *error = QString::fromUtf8(detail);
  return !report.cancelled && (ok || report.failed > 0);
}
bool importDirectoryWithCrs(const QString &project, const QString &source,
                            paleo::data::ImportReport &report, QString *error,
                            const std::function<bool()> &cancelled, const QStringList &excluded,
                            const std::function<void(int, int, const QString &)> &progress,
                            const QString &crs, const QString &crsUnit, ImportFinalization finalization) {
  return importWithCrs(project, source, false, report, error, cancelled, excluded, progress, crs, crsUnit, finalization);
}
bool importFileWithCrs(const QString &project, const QString &source,
                       paleo::data::ImportReport &report, QString *error,
                       const std::function<bool()> &cancelled,
                       const std::function<void(int, int, const QString &)> &progress,
                       const QString &crs, const QString &crsUnit, ImportFinalization finalization) {
  const auto receiptError = paleo::exchange::verifyReceivedOriginal(project, source, {}, cancelled);
  if (!receiptError.isEmpty()) {
    if (error) *error = receiptError;
    return false;
  }
  return importWithCrs(project, source, true, report, error, cancelled, {}, progress, crs, crsUnit, finalization);
}
}
