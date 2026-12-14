// 层：功能
#include "vdbexchangeworkflow.h"

#include "../catalog/datacatalog.h"
#include "../io/lasparser.h"
#include "../io/vdbwellrecords.h"
#include "../services/paleotaskservice.h"
#include "../services/projectdata.h"
#include "../services/vdbgateway.h"
#include "../services/vdbtransferstore.h"
#include "../workflow/folderimport.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QMetaObject>
#include <QSet>
#include <QTemporaryDir>
#include <QVariantMap>

#include <algorithm>

namespace paleo::vdb {
namespace {
using namespace paleo::io::vdbrecords;

// 匿名命名空间里的自由函数拿不到类的 tr()：这里经编排的 tr() 翻译。调用处用 QT_TRANSLATE_NOOP 标出
// 同一个 context（就是 VdbExchangeWorkflow 的类名），lupdate 才看得见这些串；类改名时两处一起改。
QString text(const char *source) { return VdbExchangeWorkflow::tr(source); }

QString importType(const QString &code) {
  if (code == "VDB_1") return "well_head";
  if (code == "VDB_3") return "well_stratification";
  if (code == "VDB_4") return "well_deviation";
  if (code == "VDB_16") return "time_depth";
  if (code == "VDB_5") return "well_log";
  return {};
}

// “沿用来源”时整张井头表的来源坐标系，取法与换算时逐行的取法一致：行自己的声明 → 经纬度行按 EPSG:4326
// → 资源行的坐标系。各行定不到同一个时为空：不替导入器编一个，按它自己的规矩处理。
QString commonSourceCrs(const QVector<WellHeadRow> &rows, const QString &fallback) {
  QString crs;
  bool known = false;
  for (const auto &row : rows) {
    QString source = row.coordinateSystem;
    if (source.isEmpty() && row.geographic) source = QStringLiteral("EPSG:4326");
    if (source.isEmpty()) source = fallback;
    if (!known) {
      crs = source;
      known = true;
    } else if (source != crs) {
      return {};
    }
  }
  return crs;
}

// tableCrs（可以为空）：写出的表里坐标所在的坐标系，给导入器随表带上。
bool convertRecords(const QString &code, const QVector<VdbWireRecord> &records,
                    const QString &source, const QString &destination,
                    QByteArray *table, QString *error, QString *tableCrs = nullptr) {
  QStringList rejected;
  if (code == "VDB_1") {
    QVector<WellHeadRow> rows; wellHeadRows(records, &rows, &rejected);
    // 选了目标坐标系就换算，来源逐行判定在 io 的重载里（行自己的声明 → 经纬度按 EPSG:4326 → 资源行的
    // 坐标系）；只在这一步看 destination：资源行没带坐标系不能成为“不换算”的理由。
    if (destination.isEmpty()) {
      *table = wellHeadTable(rows);
      if (tableCrs) *tableCrs = commonSourceCrs(rows, source);
    } else if (const auto converted = wellHeadTable(rows, source, destination, table); converted.has()) {
      if (error) *error = converted.message;
      return false;
    } else if (tableCrs) {
      *tableCrs = destination; // 换算过了：表里的坐标是目标坐标系的
    }
  } else if (code == "VDB_3") {
    QVector<StratigraphyRow> rows; stratigraphyRows(records, &rows, &rejected); *table = stratigraphyTable(rows);
  } else if (code == "VDB_4") {
    QVector<SurveyStation> rows; surveyRows(records, &rows, &rejected);
    *table = surveyTable(recordText(records.first(), "Well_Name"), rows);
  } else if (code == "VDB_16") {
    QVector<TimeDepthRow> rows; timeDepthRows(records, &rows, &rejected);
    *table = timeDepthTable(recordText(records.first(), "Well_Name"), rows);
  } else return false;
  if (table->isEmpty()) {
    if (error) *error = rejected.isEmpty() ? text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "没有可转换的记录")) : rejected.first();
    return false;
  }
  return true;
}

bool writeFile(const QString &path, const QByteArray &bytes, QString *error) {
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) {
    if (error) *error = file.errorString();
    return false;
  }
  return true;
}

QString safeStem(const QString &name) {
  QString out;
  for (const QChar c : name) {
    if (c.isLetterOrNumber() || c == '_' || c == '-') out += c;
    else if (out.isEmpty() || !out.endsWith('_')) out += '_';
  }
  return out.left(80);
}

struct FetchOps {
  std::function<VdbError(const QString &, const QString &, VdbDownloadReceipt *)> download;
  std::function<VdbError(const QString &, const QString &, QVector<VdbWireRecord> *)> decode;
  std::function<VdbError(const QStringList &, QVector<VdbExchangeStatus> *)> statuses;
  std::function<void(const QString &, VdbTransferStage, const QString &, const QString &)> publish;
};

bool fetchAndStage(const VdbResource &resource, const QString &fileId, const QString &rawPath,
                   const QString &tablePath, const QString &sourceCrs, const QString &targetCrs,
                   const VdbJobContext &context, const FetchOps &ops,
                   VdbStagedFile *staged, QString *errorType, QString *errorText) {
  staged->resource = resource;
  ops.publish(resource.resourceId, VdbTransferStage::Downloading, {}, {});
  staged->receipt = {};
  VdbError error = ops.download(fileId, rawPath, &staged->receipt);
  if (error.has()) { *errorType = vdbErrorTypeName(error.kind); *errorText = error.message; return false; }
  context.progress(text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "下载 %1")).arg(resource.resourceName), staged->receipt.bytes, staged->receipt.bytes);
  if (context.cancelled && context.cancelled()) {
    *errorType = "Cancelled"; *errorText = text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "已取消")); return false;
  }
  if (resource.typeCode == "VDB_5") {
    staged->path = rawPath; staged->importType = "well_log";
    // 井身份取 LAS 头 ~W 的 WELL，与导入器同一条绑定规则（LasParser::readWellInfo）。平台上的资源名是曲线集
    // 的名字（如“SYN-01 standard gamma”），不保证是井名；头里没写才退回资源名。
    QString headerError;
    if (!LasParser::readWellInfo(rawPath, staged->wellName, &headerError)) {
      *errorType = "Conversion"; *errorText = headerError; return false;
    }
    if (staged->wellName.isEmpty()) staged->wellName = resource.resourceName;
    return true;
  }
  QVector<VdbWireRecord> records;
  const auto decodeFailure = ops.decode(resource.typeCode, rawPath, &records);
  if (decodeFailure.has() || records.isEmpty()) {
    *errorType = decodeFailure.has() ? vdbErrorTypeName(decodeFailure.kind) : QStringLiteral("Conversion");
    *errorText = decodeFailure.message.isEmpty()
        ? text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "没有可转换的记录"))
        : decodeFailure.message;
    return false;
  }
  staged->wellName = recordText(records.first(), "Well_Name");
  staged->wellboreName = recordText(records.first(), "Wellbore_Name");
  QByteArray table; QString decodeError;
  if (!convertRecords(resource.typeCode, records, sourceCrs, targetCrs, &table, &decodeError, &staged->crs)) {
    *errorType = "Conversion"; *errorText = decodeError; return false;
  }
  if (!writeFile(tablePath, table, &decodeError)) {
    *errorType = "LocalFile"; *errorText = decodeError; return false;
  }
  staged->path = tablePath; staged->importType = importType(resource.typeCode);
  return true;
}

template <class Job> struct DownloadState {
  std::shared_ptr<Job> job;
  QHash<QString, VdbResource> resources;
  QHash<QString, int> positions;
  QMap<QPair<QString, QString>, QStringList> groups;
  QHash<QString, QString> logs;
  QHash<QString, QString> resourceLogs;
  std::function<void(const QString &, VdbTransferStage, const QString &, const QString &)> publish;
  std::function<void(const QString &, std::function<void(VdbTransferRecord &)>)> update;
};

template <class Job> void failDownload(DownloadState<Job> &state, const VdbResource &resource,
                                       const QString &type, const QString &text) {
  VdbDownloadResult row;
  row.resourceId = resource.resourceId; row.transferId = state.job->transferIds.value(resource.resourceId);
  row.outcome = VdbDownloadOutcome::Failed; row.message = text; row.errorType = type; state.job->results.append(row);
  state.publish(resource.resourceId, VdbTransferStage::Failed, type, text);
}

template <class Job> VdbError cancelRemaining(DownloadState<Job> &state) {
  QSet<QString> done;
  for (const auto &row : state.job->results) done.insert(row.resourceId);
  for (const auto &file : state.job->staged) done.insert(file.resource.resourceId);
  for (const auto &resource : state.job->request.resources) {
    if (done.contains(resource.resourceId)) continue;
    VdbDownloadResult row;
    row.resourceId = resource.resourceId; row.transferId = state.job->transferIds.value(resource.resourceId);
    row.outcome = VdbDownloadOutcome::Cancelled; state.job->results.append(row);
    state.publish(resource.resourceId, VdbTransferStage::Cancelled, {}, {});
  }
  return {VdbErrorKind::Cancelled, text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "已取消"))};
}

template <class Job> void requestConversions(DownloadState<Job> &state,
    const std::function<VdbError(const QString &, const QString &, const QStringList &, QVector<VdbDownloadLog> *)> &request,
    const VdbJobContext &context) {
  for (auto it = state.groups.cbegin(); it != state.groups.cend(); ++it) {
    if (context.cancelled && context.cancelled()) return;
    context.progress(text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "转换")), 0, state.job->request.resources.size());
    QVector<VdbDownloadLog> requested;
    const auto error = request(it.key().second, it.key().first, it.value(), &requested);
    if (error.has()) {
      for (const auto &id : it.value()) failDownload(state, state.resources.value(id), vdbErrorTypeName(error.kind), error.message);
      continue;
    }
    for (const auto &log : requested) {
      state.logs.insert(log.logId, log.resourceId);
      state.resourceLogs.insert(log.resourceId, log.logId);
      state.update(log.resourceId, [log](VdbTransferRecord &record) {
        record.uploadLogId = log.logId; record.conversionLogId = log.logId;
        record.stage = VdbTransferStage::Converting;
      });
    }
  }
}

template <class Job> void pollConversions(DownloadState<Job> &state,
    const VdbJobContext &context, const FetchOps &ops) {
  QStringList pending;
  for (const auto &resource : state.job->request.resources) {
    const QString log = state.resourceLogs.value(resource.resourceId);
    if (!log.isEmpty()) pending.append(log);
  }
  QElapsedTimer clock; clock.start(); int delayMs = 1000; int completed = 0;
  while (!pending.isEmpty()) {
    if (context.cancelled && context.cancelled()) return;
    if (!vdbWaitFor(context.cancelled, delayMs)) return;
    if (clock.elapsed() > 30 * 60 * 1000) {
      for (const auto &log : pending) failDownload(state, state.resources.value(state.logs.value(log)),
                                                   "Limit", text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "转换超时")));
      return;
    }
    QVector<VdbExchangeStatus> statuses;
    const auto error = ops.statuses(pending, &statuses);
    if (error.has()) {
      for (const auto &log : pending) failDownload(state, state.resources.value(state.logs.value(log)),
                                                   vdbErrorTypeName(error.kind), error.message);
      return;
    }
    QHash<QString, VdbExchangeStatus> byLog;
    for (const auto &status : statuses) byLog.insert(status.logId, status);
    QStringList waiting;
    for (const auto &log : pending) {
      if (!byLog.contains(log)) { waiting.append(log); continue; }
      const auto status = byLog.value(log); const auto resource = state.resources.value(status.resourceId);
      if (status.state == VdbExchangeState::Fail) {
        failDownload(state, resource, status.errorType, status.errorMessage); ++completed; continue;
      }
      if (status.state != VdbExchangeState::Success) { waiting.append(log); continue; }
      const QString stem = QString::number(state.positions.value(resource.resourceId)) + "-" + safeStem(resource.resourceName);
      const QString suffix = resource.typeCode == "VDB_5"
          ? (QFileInfo(resource.resourceName).suffix().isEmpty() ? "las" : QFileInfo(resource.resourceName).suffix()) : "json";
      const QString rawPath = state.job->staging->filePath(stem + "." + suffix);
      const QString tablePath = state.job->staging->filePath(stem + ".dat");
      VdbStagedFile staged; QString errorType, errorText;
      if (!fetchAndStage(resource, status.fileId, rawPath, tablePath, resource.crs,
                         state.job->request.crs, context, ops, &staged, &errorType, &errorText)) {
        if (errorType == "Cancelled") return;
        failDownload(state, resource, errorType, errorText); ++completed; continue;
      }
      staged.transferId = state.job->transferIds.value(resource.resourceId); state.job->staged.append(staged);
      state.update(resource.resourceId, [status, staged](VdbTransferRecord &record) {
        record.fileId = status.fileId; record.sha256 = staged.receipt.sha256;
        record.bytes = staged.receipt.bytes; record.stagingPath = staged.path;
      });
      ++completed;
    }
    context.progress(text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "转换")), completed, state.job->request.resources.size());
    pending = waiting; delayMs = qMin(delayMs * 2, 30000);
  }
}

template <class Job> void finishMissing(DownloadState<Job> &state) {
  QSet<QString> handled;
  for (const auto &row : state.job->results) handled.insert(row.resourceId);
  for (const auto &file : state.job->staged) handled.insert(file.resource.resourceId);
  for (const auto &resource : state.job->request.resources)
    if (!handled.contains(resource.resourceId)) failDownload(state, resource, "Conversion", text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "平台未返回转换日志")));
}
} // namespace

VdbError VdbExchangeWorkflow::runDownload(const std::shared_ptr<DownloadJob> &job,
                                          VdbGateway &gateway, const VdbJobContext &context) {
  DownloadState<DownloadJob> state; state.job = job;
  for (int i = 0; i < job->request.resources.size(); ++i) {
    const auto &resource = job->request.resources[i];
    state.resources.insert(resource.resourceId, resource); state.positions.insert(resource.resourceId, i);
    state.groups[{resource.typeId, resource.bot}].append(resource.resourceId);
  }
  const auto alive = QPointer<VdbExchangeWorkflow>(this);
  const quint64 generation = job->generation;
  state.publish = [alive, job, generation](const QString &resourceId, VdbTransferStage stage,
                              const QString &errorType, const QString &errorText) {
    if (!alive) return;
    const QString transferId = job->transferIds.value(resourceId);
    QMetaObject::invokeMethod(alive.data(), [self = alive, generation, transferId, stage, errorType, errorText] {
      if (self && self->m_projectGeneration == generation)
        self->settleTransfer(transferId, stage, errorType, errorText);
    }, Qt::QueuedConnection);
  };
  state.update = [alive, job, generation](const QString &resourceId, std::function<void(VdbTransferRecord &)> change) {
    if (!alive) return;
    const QString transferId = job->transferIds.value(resourceId);
    QMetaObject::invokeMethod(alive.data(), [self = alive, generation, transferId, change] {
      if (self && self->m_projectGeneration == generation && self->m_store && self->m_store->isOpen())
        self->m_store->update(transferId, change);
    }, Qt::QueuedConnection);
  };
  auto request = [alive, &gateway](const QString &bot, const QString &type, const QStringList &ids,
                                  QVector<VdbDownloadLog> *out) {
    if (!alive) return VdbError{VdbErrorKind::Configuration, QStringLiteral("VDB workflow is closed")};
    return alive->requestDownload(gateway, bot, type, ids, out);
  };
  FetchOps ops{[alive, &gateway](const QString &file, const QString &path, VdbDownloadReceipt *receipt) {
                 if (!alive) return VdbError{VdbErrorKind::Configuration, QStringLiteral("VDB workflow is closed")};
                 return alive->download(gateway, file, path, receipt); },
               [alive](const QString &code, const QString &path, QVector<VdbWireRecord> *records) {
                 if (!alive) return VdbError{VdbErrorKind::Configuration, QStringLiteral("VDB workflow is closed")};
                 return alive->decodeRecords(code, path, records); },
               [alive, &gateway](const QStringList &ids, QVector<VdbExchangeStatus> *out) {
                 if (!alive) return VdbError{VdbErrorKind::Configuration, QStringLiteral("VDB workflow is closed")};
                 return alive->statuses(gateway, ids, out); }, state.publish};
  if (context.cancelled && context.cancelled()) return cancelRemaining(state);
  requestConversions(state, request, context);
  if (context.cancelled && context.cancelled()) return cancelRemaining(state);
  pollConversions(state, context, ops);
  if (context.cancelled && context.cancelled()) return cancelRemaining(state);
  finishMissing(state);
  return {};
}



} // namespace paleo::vdb
