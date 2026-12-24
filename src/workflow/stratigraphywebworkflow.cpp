// 层：功能
#include "stratigraphywebworkflow.h"
#include "stratigraphywebadapter.h"
#include "stratigraphyworkflow_state.h"
#include "metadata/stratigraphywebstore.h"

#include "io/areamodel.h"
#include "services/paleotaskservice.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QStringList>
#include <QUuid>

#include <algorithm>
#include <stdexcept>

namespace {

QString text(const std::string &value) { return QString::fromStdString(value); }

bool payloadHasWellErrors(const QJsonObject &payload) {
  for (const auto &value : payload.value("wells").toArray())
    if (value.toObject().contains("error"))
      return true;
  return false;
}

QString payloadFailureSummary(const QJsonObject &payload) {
  QStringList parts;
  for (const auto &value : payload.value("wells").toArray()) {
    const auto row = value.toObject();
    if (!row.contains("error"))
      continue;
    const QJsonValue idValue = row.value("wellId");
    const QString id = idValue.isString()
        ? idValue.toString()
        : QString::number(static_cast<qlonglong>(idValue.toDouble()));
    const QString reason = row.value("error").toString();
    parts.append(reason.isEmpty() ? id : id + QLatin1Char(':') + reason.left(60));
  }
  return parts.join(QStringLiteral("；")).left(200);
}

bool loadLatest(const QString &project, paleo::data::InterpretationDocument &document,
                QString *error) {
  const auto path = paleo::area_model::directory(project).toStdString();
  paleo::data::DataService service;
  std::string detail;
  if (!service.openProjectReadOnly(path, detail)) {
    *error = text(detail);
    return false;
  }
  std::vector<paleo::data::InterpretationSummary> versions;
  if (!service.listInterpretations(versions, detail)) {
    *error = text(detail);
    return false;
  }
  if (versions.empty()) {
    *error = QStringLiteral("当前工程没有可复现的解释方案，请先保存地层对比版本");
    return false;
  }
  std::sort(versions.begin(), versions.end(), [](const auto &left, const auto &right) {
    if (left.created != right.created)
      return left.created < right.created;
    return left.revision < right.revision;
  });
  if (!service.readInterpretationRevision(versions.back().id, {}, document, detail)) {
    *error = text(detail);
    return false;
  }
  return true;
}

bool commitLatest(const QString &project, paleo::data::InterpretationDocument &document,
                  QString *error) {
  const auto path = paleo::area_model::directory(project).toStdString();
  paleo::data::DataService service;
  std::string detail;
  if (!service.openProject(path, detail)) {
    *error = text(detail);
    return false;
  }
  paleo::data::InterpretationCommitOptions options;
  options.expectedHeadRevision = document.revision;
  options.idempotencyKey = QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
  paleo::data::InterpretationCommitResult result;
  if (!service.commitInterpretation(document, options, result, detail)) {
    *error = text(detail);
    return false;
  }
  document.id = result.interpretationId;
  document.revision = result.revision;
  return true;
}

void addRun(paleo::data::InterpretationDocument &document, const QString &kind,
            const QJsonObject &payload) {
  paleo::data::InterpretationRun run;
  run.id = "web-" + kind.toStdString() + "-" +
           QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
  run.kind = "stratigraphy_web_" + kind.toStdString();
  run.status = payloadHasWellErrors(payload) ? "partial" : "complete";
  run.created = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toStdString();
  run.completed = run.created;
  run.inputFingerprint = document.snapshot.fingerprint;
  run.snapshotId = document.snapshot.id;
  run.parametersJson = QJsonDocument(QJsonObject{{"schema", "stratigraphy-web/v1"},
                                                {"kind", kind}})
                           .toJson(QJsonDocument::Compact).toStdString();
  run.diagnosticsJson = QJsonDocument(payload).toJson(QJsonDocument::Compact).toStdString();
  document.runs.push_back(std::move(run));
}

} // namespace

struct StratigraphyWebWorkflow::State {
  PaleoTaskService *tasks = nullptr;
  QPointer<PaleoTask> task;
  QString project;
  QString metaSqlitePath;
  PaleoProjectStore *projectStore = nullptr;
  bool readOnly = false;
  quint64 generation = 0;
};

StratigraphyWebWorkflow::StratigraphyWebWorkflow(PaleoTaskService *tasks, QObject *parent)
    : QObject(parent), d(std::make_unique<State>()) {
  d->tasks = tasks;
}

StratigraphyWebWorkflow::~StratigraphyWebWorkflow() {
  if (d->task)
    d->task->requestCancel();
}

void StratigraphyWebWorkflow::setProject(const QString &project,
                                         const QString &metaSqlitePath,
                                         bool readOnly,
                                         PaleoProjectStore *projectStore) {
  ++d->generation;
  if (d->task)
    d->task->requestCancel();
  d->task = nullptr;
  d->project = project;
  d->metaSqlitePath = metaSqlitePath;
  d->projectStore = projectStore;
  d->readOnly = readOnly;
  emit busyChanged(false);
}

bool StratigraphyWebWorkflow::isRunning() const {
  return d->task != nullptr;
}

void StratigraphyWebWorkflow::cancel() {
  if (d->task)
    d->task->requestCancel();
}

metadata::StratigraphyWebRecord StratigraphyWebWorkflow::loadResult(
    const QString &interpretationId, const QString &revision, QString *error) const {
  metadata::StratigraphyWebStore store(d->metaSqlitePath, d->projectStore);
  store.setReadOnly(true);
  return store.load(interpretationId, revision, error);
}

void StratigraphyWebWorkflow::start(const QString &title,
                                    const std::function<QJsonObject(PaleoTask *, const QString &)> &work) {
  if (!d->tasks || d->project.isEmpty() || d->readOnly || d->task) {
    emit statusChanged(d->readOnly ? tr("工程只读，不能运行地层对比复现")
                                   : tr("请打开可写工程并等待当前任务完成"));
    return;
  }
  const quint64 generation = d->generation;
  const QString project = d->project;
  const QString metaPath = d->metaSqlitePath;
  PaleoProjectStore *projectStore = d->projectStore;
  auto payload = std::make_shared<QJsonObject>();
  auto *task = d->tasks->start(title, [work, project, metaPath, projectStore, payload](PaleoTask *task) -> QString {
    try {
      *payload = work(task, project);
      const bool committed = !payload->value("interpretationId").toString().isEmpty();
      if (task->cancelRequested() && !committed)
        return tr("任务已取消");
      if (!metaPath.isEmpty()) {
        metadata::StratigraphyWebStore store(metaPath, projectStore);
        QString detail;
        if (!store.open(&detail)) {
          (*payload)["extensionWarning"] = detail;
          return tr("解释版本已提交但扩展结果保存失败：%1").arg(detail);
        }
        metadata::StratigraphyWebRecord record;
        if (!store.save(payload->value("interpretationId").toString(),
                        payload->value("revision").toString(), *payload, 0, record, &detail)) {
          (*payload)["extensionWarning"] = detail;
          return tr("解释版本已提交但扩展结果保存失败：%1").arg(detail);
        }
      }
      if (committed && task->cancelRequested())
        (*payload)["cancelAfterCommit"] = true;
      return {};
    } catch (const std::exception &error) {
      return QString::fromUtf8(error.what());
    }
  });
  if (!task) {
    emit statusChanged(tr("无法启动地层对比复现任务"));
    return;
  }
  d->task = task;
  emit busyChanged(true);
  connect(task, &PaleoTask::finished, this,
          [this, task, generation, payload]() mutable {
            if (generation != d->generation)
              return;
            d->task = nullptr;
            emit busyChanged(false);
            if (task->state() != PaleoTask::State::Succeeded) {
              emit statusChanged(task->errorText());
              return;
            }
            const QString failures = payloadFailureSummary(*payload);
            if (!failures.isEmpty())
              emit statusChanged(tr("地层对比复现计算部分完成，失败井：%1").arg(failures));
            else if (payload->value("cancelAfterCommit").toBool())
              emit statusChanged(tr("取消请求到达前版本已提交，请复核结果"));
            else
              emit statusChanged(tr("地层对比复现计算完成，请复核结果"));
            emit resultReady(*payload);
            emit documentChanged();
          });
}

void StratigraphyWebWorkflow::runClustering(const QList<qlonglong> &wellIds,
                                             paleo::stratigraphy_web::ClusterMethod method,
                                             int count, double sensitivity) {
  const std::vector<long long> ids(wellIds.begin(), wellIds.end());
  start(tr("地层对比 · Web 聚类"), [ids, method, count, sensitivity](PaleoTask *task, const QString &project) {
    paleo::data::InterpretationDocument document;
    QString error;
    if (!loadLatest(project, document, &error))
      throw std::runtime_error(error.toStdString());
    if (task->cancelRequested())
      return QJsonObject{};
    const QString runId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QJsonObject payload = paleo::stratigraphy_web::computeClustering(
        document, ids, method, count, sensitivity, runId);
    if (task->cancelRequested())
      return QJsonObject{};
    addRun(document, QStringLiteral("clustering"), payload);
    if (!commitLatest(project, document, &error))
      throw std::runtime_error(error.toStdString());
    payload["kind"] = "clustering";
    payload["interpretationId"] = QString::fromStdString(document.id);
    payload["revision"] = QString::fromStdString(document.revision);
    return payload;
  });
}

void StratigraphyWebWorkflow::runSequence(const QList<qlonglong> &wellIds,
                                           qlonglong referenceWellId) {
  const std::vector<long long> ids(wellIds.begin(), wellIds.end());
  start(tr("地层对比 · Web 层序"), [ids, referenceWellId](PaleoTask *task, const QString &project) {
    paleo::data::InterpretationDocument document;
    QString error;
    if (!loadLatest(project, document, &error))
      throw std::runtime_error(error.toStdString());
    if (task->cancelRequested())
      return QJsonObject{};
    const QString runId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QJsonObject payload = paleo::stratigraphy_web::computeSequence(
        document, ids, referenceWellId, runId);
    if (task->cancelRequested())
      return QJsonObject{};
    addRun(document, QStringLiteral("sequence"), payload);
    if (!commitLatest(project, document, &error))
      throw std::runtime_error(error.toStdString());
    payload["kind"] = "sequence";
    payload["interpretationId"] = QString::fromStdString(document.id);
    payload["revision"] = QString::fromStdString(document.revision);
    return payload;
  });
}

void StratigraphyWebWorkflow::runCrosswell(const QList<qlonglong> &wellIds) {
  const std::vector<long long> ids(wellIds.begin(), wellIds.end());
  start(tr("地层对比 · Web 连井"), [ids](PaleoTask *task, const QString &project) {
    paleo::data::InterpretationDocument document;
    QString error;
    if (!loadLatest(project, document, &error))
      throw std::runtime_error(error.toStdString());
    if (task->cancelRequested())
      return QJsonObject{};
    const QString runId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QJsonObject payload = paleo::stratigraphy_web::computeCrosswell(document, ids, runId);
    if (task->cancelRequested())
      return QJsonObject{};
    addRun(document, QStringLiteral("crosswell"), payload);
    if (!commitLatest(project, document, &error))
      throw std::runtime_error(error.toStdString());
    payload["kind"] = "crosswell";
    payload["interpretationId"] = QString::fromStdString(document.id);
    payload["revision"] = QString::fromStdString(document.revision);
    return payload;
  });
}
