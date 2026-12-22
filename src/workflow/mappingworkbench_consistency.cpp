// 层：功能
// facies-ux 4：地震相 × 测井相预测一致性报告（编排：取样在此，统计在
// domain/faciesconsistency）。
#include "../domain/faciesconsistency.h"
#include "../catalog/datacatalog.h"
#include "../qgis/faciesanalysisops.h"
#include "../qgis/qgislayerservice.h"
#include "../qgis/qgisprojectservice.h"
#include "../services/paleotaskservice.h"
#include "mappingworkbench.h"
#include "../io/pathsegment.h"
#include <QDateTime>
#include <QDir>
#include <QJsonDocument>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QUuid>
#include <algorithm>
#include <cmath>

namespace {
void fail(QString *error, const QString &text) {
  if (error)
    *error = text;
}
bool isSeismicKind(const QString &kind) {
  return kind == QLatin1String("seismic_prediction") ||
         kind == QLatin1String("facies_polygons") ||
         kind == QLatin1String("composed_facies") ||
         kind == QLatin1String("edited_facies");
}
} // namespace

QVariantList MappingWorkbench::consistencyCandidates(const QString &h) const {
  QVariantList out;
  if (!m_catalog || !m_catalog->isOpen())
    return out;
  for (const auto &row : products(h)) {
    const auto r = row.toMap();
    const auto id = r.value("id").toString();
    if (r.value("horizon").toString() != h || h.isEmpty())
      continue;
    QString family;
    if (isWellPrediction(id))
      family = QStringLiteral("well");
    else if (isSeismicKind(r.value("kind").toString()))
      family = QStringLiteral("seismic");
    if (family.isEmpty())
      continue;
    out << QVariantMap{{"id", id},
                       {"name", r.value("name")},
                       {"family", family},
                       {"draft", r.value("draft")},
                       {"created_at", r.value("parameters").toMap().value("created_at")}};
  }
  return out;
}

QVariantMap MappingWorkbench::consistencyImpl(const QString &layerId,
                                              QString *error,
                                              const QString &counterpartId,
                                              bool background) {
  const auto d = declaration(layerId);
  if (!readyForAnalysisResult(d.horizon, error))
    return {};
  const auto candidates = consistencyCandidates(d.horizon);
  QString selectedFamily;
  for (const auto &c : candidates)
    if (c.toMap().value("id") == layerId)
      selectedFamily = c.toMap().value("family").toString();
  if (selectedFamily.isEmpty()) {
    fail(error, tr("请选择测井相点或地震相（相栅格 / 相面）结果"));
    return {};
  }
  QString other = counterpartId;
  if (!other.isEmpty()) {
    const bool compatible = std::any_of(candidates.begin(), candidates.end(), [&](const QVariant &candidate) {
      const auto row = candidate.toMap();
      return row.value("id") == other && row.value("family") != selectedFamily;
    });
    if (!compatible) {
      fail(error, tr("请选择同一层段中用于比对的测井相或已赋相地震成果"));
      return {};
    }
  }
  if (other.isEmpty()) {
    // 另一侧：工作副本优先（人工修订最新），否则按登记时间取最新。
    QString bestTime;
    bool bestDraft = false;
    for (const auto &c : candidates) {
      const auto m = c.toMap();
      if (m.value("family").toString() == selectedFamily)
        continue;
      const bool draft = m.value("draft").toBool();
      const auto time = m.value("created_at").toString();
      if (other.isEmpty() || (draft && !bestDraft) ||
          (draft == bestDraft && time >= bestTime)) {
        other = m.value("id").toString();
        bestTime = time;
        bestDraft = draft;
      }
    }
  }
  if (other.isEmpty()) {
    fail(error, selectedFamily == "well"
                    ? tr("本层位尚无地震相结果（相栅格或相面），无法比对")
                    : tr("本层位尚无测井相预测结果，无法比对"));
    return {};
  }
  const QString wellId = selectedFamily == "well" ? layerId : other;
  const QString seismicId = selectedFamily == "well" ? other : layerId;
  auto schema = versionForLayer(wellId).extra.value("facies").toList();
  if (schema.isEmpty())
    schema = facies(d.horizon);
  const QVariantMap metadata{
      {"horizon", d.horizon},
      {"well_layer", wellId},
      {"well_title", declaration(wellId).title},
      {"well_version", versionForLayer(wellId).id},
      {"seismic_layer", seismicId},
      {"seismic_title", declaration(seismicId).title},
      {"seismic_version", versionForLayer(seismicId).id}};
  auto prepared = paleo::qgis::prepareFaciesConsistencyCompute(
      m_layers, m_project, wellId, seismicId, schema, metadata,
      [](const QVector<paleo::facies::ConsistencySample> &samples,
         const QVariantList &s) {
        return paleo::facies::computeConsistency(samples, s).toVariant(s);
      });
  if (!prepared) {
    fail(error, prepared.message());
    return {};
  }
  const auto compute = prepared.value();
  if (background && m_taskSvc) {
    auto report = std::make_shared<QVariantMap>();
    // C-2（full-audit-20261021）：暂存目录建在目标目录内（同文件系统）——
    // 此前用默认 /tmp 再 QFile::rename 进工程目录，/tmp 为独立 tmpfs 的常见
    // Linux 布局下 rename 恒 EXDEV，整个后台一致性功能无法产出报告。同目录
    // 暂存与仓内惯例一致（mappingworkbench_predict 的 staging、
    // horizonbatchexport 的交付目录同款）。
    const QString reportDir = m_dir + "/artifacts/reports";
    if (!QDir().mkpath(reportDir)) {
      fail(error, tr("无法创建报告目录：%1").arg(reportDir));
      return {};
    }
    auto temporary = std::make_shared<QTemporaryDir>(
        reportDir + "/.consistency-XXXXXX");
    if (!temporary->isValid()) {
      fail(error, tr("无法创建报告暂存目录"));
      return {};
    }
    const QString tempPath = temporary->filePath("report.json");
    const auto catalog = m_catalog;
    const QString projectDir = m_dir;
    auto *task = m_taskSvc->start(
        tr("%1 测井相与地震相一致性比较").arg(d.horizon),
        [compute, report, temporary, tempPath](PaleoTask *running) mutable {
          const auto res = compute(
              [running] { return running->cancelRequested(); },
              [running](int p) { running->reportStage("build", p); });
          *report = res.valueOr(QVariantMap{});
          if (!res || running->cancelRequested())
            return res.message();
          if (report->isEmpty())
            return QObject::tr("一致性比较未返回结果");
          QSaveFile file(tempPath);
          const auto bytes = QJsonDocument::fromVariant(*report).toJson(
              QJsonDocument::Indented);
          if (!file.open(QIODevice::WriteOnly) ||
              file.write(bytes) != bytes.size() || !file.commit())
            return file.errorString();
          return QString();
        });
    connect(task, &PaleoTask::finished, this,
            [this, task, catalog, projectDir, report, temporary,
             tempPath] {
              if (task->state() != PaleoTask::State::Succeeded) {
                if (task->state() == PaleoTask::State::Failed)
                  emit errorOccurred(task->errorText());
                return;
              }
              // C-3 同族（full-audit-20261021）：一致性报告的样本在提交时
              // 冻结、发布只是同文件系统 rename——此前 mutationSeq 判据让
              // 窗口期内任何无关 catalog 写静默丢弃整份报告（连错误提示都
              // 没有）。catalog/目录/session 守卫保留。
              if (catalog != m_catalog || m_dir != projectDir || !catalog ||
                  task->session() != m_taskSvc->session()) {
                task->discardPublication();
                return;
              }
              const QString directory = projectDir + "/artifacts/reports";
              const QString path = directory + "/facies-consistency-" +
                                   QUuid::createUuid().toString(QUuid::Id128) +
                                   ".json";
              if (!QDir().mkpath(directory) || !QFile::rename(tempPath, path)) {
                task->failPublication(tr("一致性报告发布失败"));
                emit errorOccurred(task->errorText());
                return;
              }
              report->insert("report_path", path);
              emit consistencyReady(*report);
            });
    return {{"queued", true}};
  }
  const auto computed = compute({}, {});
  if (!computed) {
    fail(error, computed.message());
    return {};
  }
  QVariantMap out = computed.value();
  if (out.isEmpty())
    return {};
  const QString dir = m_dir + "/artifacts/reports";
  if (!QDir().mkpath(dir)) {
    fail(error, tr("无法创建报告目录：%1").arg(dir));
    return {};
  }
  // 层位名来自导入数据：净化成单个安全路径段，防 "T4/../../x" 逃出 reports 目录。
  const QString path = QStringLiteral("%1/facies-consistency-%2-%3.json")
                           .arg(dir, paleo::safeFileNameComponent(d.horizon),
                                QDateTime::currentDateTimeUtc().toString("yyyyMMddTHHmmsszzz"));
  QSaveFile file(path);
  const QByteArray bytes = QJsonDocument::fromVariant(out).toJson(QJsonDocument::Indented);
  if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() ||
      !file.commit()) {
    fail(error, tr("一致性报告写入失败：%1").arg(file.errorString()));
    return {};
  }
  out.insert("report_path", path);
  return out;
}

QVariantMap MappingWorkbench::faciesConsistency(const QString &id,
                                                QString *error,
                                                const QString &other) {
  return consistencyImpl(id, error, other, false);
}
bool MappingWorkbench::startFaciesConsistency(const QString &id, QString *error,
                                              const QString &other) {
  const auto result = consistencyImpl(id, error, other, true);
  m_consistencyQueued = result.value("queued").toBool();
  if (!result.isEmpty() && !m_consistencyQueued)
    emit consistencyReady(result);
  return !result.isEmpty();
}
