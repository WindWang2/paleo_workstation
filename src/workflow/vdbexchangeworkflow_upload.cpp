// 层：功能
#include "vdbexchangeworkflow.h"

#include "../catalog/datacatalog.h"
#include "../io/laswriter.h"
#include "../io/vdbgeologyrecords.h"
#include "../io/vdbwellrecords.h"
#include "../io/welllogread.h"
#include "../metadata/managedpath.h"
#include "../services/paleotaskservice.h"
#include "../services/projectdata.h"
#include "../services/vdbgateway.h"
#include "../services/vdbtransferstore.h"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QMetaObject>
#include <QMutex>
#include <QMutexLocker>
#include <QSet>
#include <QTemporaryDir>
#include <QUuid>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>

namespace paleo::vdb {
namespace {
using paleo::io::vdbrecords::StratigraphyRow;
using paleo::io::vdbrecords::SurveyStation;
using paleo::io::vdbrecords::TimeDepthRow;
using paleo::io::vdbrecords::WellHeadRow;

// 平台一次提交最多 128 条（协议与模拟器同此上限）。
constexpr int kSubmitBatch = 128;
// 还没拿到引擎作业号的上传作业先记在这个键下（同下载作业的做法）。
constexpr qint64 kUnfiled = std::numeric_limits<qint64>::min();

// 匿名命名空间里的自由函数拿不到类的 tr()：这里经编排的 tr() 翻译（做法与理由同下载编排）。
QString text(const char *source) { return VdbExchangeWorkflow::tr(source); }
QString cancelledText() {
  return text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "已取消"));
}
QVariantMap vdbContext(const QString &operation, const QString &path = QString()) {
  QVariantMap context{{QStringLiteral("operation"), operation}};
  if (!path.isEmpty()) context.insert(QStringLiteral("path"), path);
  return context;
}
paleo::VoidResult vdbVoidError(const QString &code, const QString &message, const QString &operation,
                               const QString &path = QString()) {
  return paleo::VoidResult::error(code, message, vdbContext(operation, path));
}
template <typename T>
paleo::Result<T> vdbError(const QString &code, const QString &message, const QString &operation,
                          const QString &path = QString()) {
  return paleo::Result<T>::error(code, message, vdbContext(operation, path));
}
bool has(double value) { return std::isfinite(value); }
bool settled(VdbTransferStage stage) {
  return stage == VdbTransferStage::UploadSucceeded || stage == VdbTransferStage::Failed ||
         stage == VdbTransferStage::Cancelled || stage == VdbTransferStage::NeedsReview;
}
bool isWellbore(const QString &bot) {
  return bot.contains(QStringLiteral("wellbore"), Qt::CaseInsensitive) || bot.contains(QStringLiteral("井筒"));
}
QString safeStem(const QString &name) {
  QString out;
  for (const QChar c : name) {
    if (c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('-')) out += c;
    else if (out.isEmpty() || !out.endsWith(QLatin1Char('_'))) out += QLatin1Char('_');
  }
  return out.left(80);
}

// 出站暂存目录：工程数据卷上的固定目录（与下载暂存同一处）。不随作业销毁：失败和待核对的记录
// 要留着文件重试，成功才逐个清掉。
QString outboundDirectory(const QString &projectDir) {
  QString relative = QStringLiteral("artifacts/staging");
  const QString root = paleo::managedpath::workLocationRoot(projectDir, relative);
  if (root.isEmpty()) return {};
  const QString parent = paleo::managedpath::resolveManagedPath(root, relative);
  if (parent.isEmpty()) return {};
  const QString out = QDir(parent).filePath(QStringLiteral("vdb-out"));
  if (!QDir().mkpath(parent) || !QDir().mkpath(out)) return {}; // 编解码器不替调用方建目录
  return out;
}

// 记录里的暂存路径按工程相对存（工程搬了地方也对得上）；落在别的盘上时只能存绝对路径。
QString storedStaging(const QString &path, const QString &projectDir) {
  return projectDir.isEmpty() ? path : QDir(projectDir).relativeFilePath(path);
}
QString absoluteStaging(const QString &stored, const QString &projectDir) {
  return QDir::isAbsolutePath(stored) ? stored : QDir(projectDir).absoluteFilePath(stored);
}
QString dedupeKey(const QString &wellId, const QString &dataset, const QString &versionId) {
  return wellId + QLatin1Char('|') + dataset + QLatin1Char('|') + versionId;
}
} // namespace

// 传输线程算出的每一条的进展与结局。传输线程不碰传输记录（只能在工程线程用）：统一带回来落笔，
// 同一轮里的先后也就有了确定的次序。
struct VdbExchangeWorkflow::UploadOutcome {
  QString fileId, typeId, multipartFileId;
  qint64 bytes = 0;
  QString sha256;
  VdbTransferStage stage = VdbTransferStage::PendingUpload;
  QString errorType, errorText;
  QStringList logIds;      // 提交返回的本批日志号；还没对上条目
  QString conversionLogId; // 对上的那一个
  bool clearStaging = false;
};
struct VdbExchangeWorkflow::UploadItem {
  QString transferId;
  VdbTransferStage stage = VdbTransferStage::PendingUpload; // 发起时记录所在的阶段
  QString wellId, wellName;
  QString resourceId, resourceName, typeCode, typeId, objectName, objectType, wellbore, workArea, crs;
  QString description;
  QString versionId;     // 测井：哪一个文件
  QString stagingPath;   // 暂存文件；它的名字就是它在平台上的文件名
  QString fileId, multipartFileId; // fileId = 已传完的文件号；multipartFileId = 未合并的分片会话
  qint64 multipartBytes = 0; QString multipartSha; // 失败时暂存文件字节数/摘要：重试内容变了就不能续传旧会话
  QStringList logIds;    // 已受理的条目手里有的日志号
  QString setupError;    // 发起时就定下的失败原因（非空 = 这一条直接失败，不进传输）
  std::optional<OutboundSource> source; // 非空 = 从工程重建了内容：上传前按它重新生成暂存文件
};
struct VdbExchangeWorkflow::UploadJob {
  quint64 generation = 0;
  VdbConnectionSettings settings;
  int concurrency = kDefaultTransferConcurrency;
  QPointer<PaleoTask> task;
  QString receiverSoftware; // 直发目标软件的编号；空 = 常规回传
  QStringList receivers;
  QVector<UploadItem> items;
  QStringList transferIds, dedupeKeys;
  QMutex outcomeMutex; // 并发上传线程保护 outcomes 读写
  QHash<QString, UploadOutcome> outcomes; // transferId → 传输线程进展与结局
  qint64 key = kUnfiled, engineJob = 0;
  bool polling = false;
  VdbBatchProgressTracker batch;
};

// 把一条的进展或结局写进记录（工程线程）。文件号、字节数、摘要只在上传成功之后才有，所以非空才写；
// 日志号对上了条目写 conversionLogId，还没对上的整批先记在 submitLogIds 里。
void VdbExchangeWorkflow::applyOutcome(const QString &transferId, const UploadOutcome &o) {
  if (!m_store || !m_store->isOpen()) return;
  m_store->update(transferId, [this, &o](VdbTransferRecord &record) {
    if (!o.fileId.isEmpty()) {
      record.fileId = o.fileId; record.multipartFileId.clear();
      record.bytes = o.bytes;
      record.sha256 = o.sha256;
    } else if (!o.multipartFileId.isEmpty()) {
      record.multipartFileId = o.multipartFileId; if (o.bytes > 0) record.bytes = o.bytes;
      if (!o.sha256.isEmpty()) record.sha256 = o.sha256; }
    if (!o.typeId.isEmpty()) record.typeId = o.typeId;
    record.stage = o.stage;
    record.errorType = o.errorType;
    record.errorText = o.errorText;
    if (!o.conversionLogId.isEmpty()) {
      record.conversionLogId = o.conversionLogId;
      record.submitLogIds.clear();
    } else if (!o.logIds.isEmpty()) {
      record.submitLogIds = o.logIds;
    }
    if (o.clearStaging && !record.stagingPath.isEmpty()) {
      QFile::remove(absoluteStaging(record.stagingPath, m_catalog ? m_catalog->projectDir() : QString()));
      record.stagingPath.clear();
    }
  });
}
VdbError VdbExchangeWorkflow::uploadFile(VdbGateway &gateway, const QString &path, const QString &fileName,
                                         QString *fileId) {
  return gateway.upload(path, fileName, fileId);
}
VdbError VdbExchangeWorkflow::validateSubmission(VdbGateway &gateway, const QVector<VdbUploadItem> &items,
                                                 const QStringList &receivers,
                                                 const QString &relatedSoftwareId) {
  return gateway.validateSubmission(items, receivers, relatedSoftwareId);
}
VdbError VdbExchangeWorkflow::submitUpload(VdbGateway &gateway, const QVector<VdbUploadItem> &items,
                                           const QStringList &receivers, const QString &relatedSoftwareId,
                                           QStringList *logIds) {
  return gateway.submit(items, receivers, relatedSoftwareId, logIds);
}
paleo::VoidResult VdbExchangeWorkflow::writeOutbound(const OutboundSource &source, const QString &path) const {
  QFile::remove(path); // 编解码器不覆盖已有文件；重新生成时先清掉旧的
  if (!source.assetPath.isEmpty()) return writeOutboundAsset(source, path);
  if (!source.logPath.isEmpty()) {
    // 测井：原件是 LAS 就原样上传；否则读出曲线写成 LAS 2.0（原件不动，交换期间暂存件不变）。
    if (source.logIsLas) {
      if (!QFile::copy(source.logPath, path))
        return vdbVoidError(QStringLiteral("vdb_io_failed"),
                            text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "无法复制测井文件 %1"))
                                .arg(source.logName),
                            QStringLiteral("writeOutbound"), path);
      QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadUser |
                                      QFileDevice::WriteUser);
      return paleo::VoidResult::ok(paleo::Unit{});
    }
    QStringList names;
    QList<LasCurve> curves;
    QString failure;
    LasWriteOptions options;
    options.wellName = source.well;
    if (!WellLogRead::parseCurves(source.logPath, names, curves, &failure) ||
        !LasWriter::writeLasFile(path, curves, options, &failure)) {
      QFile::remove(path);
      return vdbVoidError(QStringLiteral("vdb_io_failed"), failure, QStringLiteral("writeOutbound"), path);
    }
    return paleo::VoidResult::ok(paleo::Unit{});
  }
  QVector<VdbWireRecord> records;
  QStringList missing;
  const QPair<double, double> position{source.longitude, source.latitude};
  if (source.typeCode == QLatin1String("VDB_1")) {
    WellHeadRow row;
    row.name = source.well;
    row.geographic = source.geographic;
    row.x = source.x;
    row.y = source.y;
    row.hasKb = has(source.kb);
    row.kb = row.hasKb ? source.kb : 0;
    row.hasTd = has(source.td);
    row.td = row.hasTd ? source.td : 0;
    row.hasWellType = !source.wellType.trimmed().isEmpty();
    row.wellType = source.wellType.trimmed();
    records = paleo::io::vdbrecords::wellHeadRecords({row}, source.crs, {position}, &missing);
  } else if (source.typeCode == QLatin1String("VDB_3")) {
    QVector<StratigraphyRow> rows;
    for (const OutboundLayer &layer : source.layers) {
      StratigraphyRow row;
      row.well = source.well;
      row.wellbore = source.wellbore;
      row.horizon = layer.name;
      row.topMd = layer.topMd;
      row.bottomMd = layer.bottomMd;
      row.level = source.strataLevel;
      row.hasTvd = layer.hasTvd;
      row.tvd = layer.tvd;
      rows.append(row);
    }
    records = paleo::io::vdbrecords::stratigraphyRecords(rows, {{source.well, position}}, &missing);
  } else if (source.typeCode == QLatin1String("VDB_4")) {
    QVector<SurveyStation> stations;
    for (const OutboundStation &station : source.stations) stations.append({station.md, station.incl, station.azim});
    records = paleo::io::vdbrecords::surveyRecords(source.well, source.wellbore, stations, &missing);
  } else if (source.typeCode == QLatin1String("VDB_16")) {
    QVector<TimeDepthRow> rows;
    for (const OutboundSample &sample : source.samples) {
      TimeDepthRow row;
      row.twtMs = sample.twtMs;
      row.tvdss = sample.tvdss;
      row.hasTvd = sample.hasTvd;
      row.tvd = sample.tvd;
      row.hasMd = sample.hasMd;
      row.md = sample.md;
      rows.append(row);
    }
    records = paleo::io::vdbrecords::timeDepthRecords(source.well, source.wellbore, rows, &missing);
  } else {
    return vdbVoidError(QStringLiteral("vdb_invalid_argument"),
                        text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "不支持上传的数据集 %1"))
                            .arg(source.typeCode),
                        QStringLiteral("writeOutbound"), path);
  }
  if (records.isEmpty()) {
    // 适配器拒掉的原因（“第 2 层：缺层底 MD”）直接给用户看。
    return vdbVoidError(QStringLiteral("vdb_unavailable"),
                        missing.isEmpty() ? text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "没有可上传的记录"))
                                          : missing.join(QStringLiteral("；")),
                        QStringLiteral("writeOutbound"), path);
  }
  return VdbGateway::encode(source.typeCode, records, path);
}

bool VdbExchangeWorkflow::uploadBusy() const { return !m_uploadJobs.isEmpty(); }

// 主文件里的几处（进度、取消、停作业）经下面三个入口看在途的上传作业，不碰作业内部。
bool VdbExchangeWorkflow::uploadProgress(qint64 engineJobId, const QString &text, qint64 done, qint64 total) {
  for (const auto &job : m_uploadJobs) {
    if (!job || job->engineJob != engineJobId) continue;
    // 上传作业按它当前阶段的引擎作业号对上（提交阶段、轮询阶段各一个号）。
    if (job->task) {
      job->task->reportBytes(done, total);
      if (!text.isEmpty()) job->task->reportDetail(text);
    }
    return true;
  }
  return false;
}

QVector<qint64> VdbExchangeWorkflow::uploadEngineJobs() const {
  QVector<qint64> out;
  for (const auto &job : m_uploadJobs)
    if (job && job->engineJob > 0) out.append(job->engineJob);
  return out;
}

QVector<QPointer<PaleoTask>> VdbExchangeWorkflow::uploadTasks() const {
  QVector<QPointer<PaleoTask>> out;
  for (const auto &job : m_uploadJobs)
    if (job && job->task) out.append(job->task);
  return out;
}

// 取消一个在途的上传作业（按作业号）。对外只用作业号，对引擎要取消它当前阶段的那个号；提交之后
// 取消只是停轮询，记录不动。
bool VdbExchangeWorkflow::cancelUploadJob(qint64 jobId) {
  const auto found = m_uploadJobs.find(jobId);
  if (found == m_uploadJobs.end()) return false;
  if (found.value()->task) found.value()->task->requestCancel();
  if (m_engine && found.value()->engineJob > 0) m_engine->cancel(found.value()->engineJob);
  return true;
}

qint64 VdbExchangeWorkflow::uploadJobOfTransfer(const QString &transferId) const {
  // 只读发出之后不再改的那份清单（见 UploadJob::transferIds），不碰传输线程正在改的条目。
  for (auto it = m_uploadJobs.cbegin(); it != m_uploadJobs.cend(); ++it)
    if (it.key() > 0 && it.value() && it.value()->transferIds.contains(transferId)) return it.key();
  return 0;
}

// 预览要取回的字节数上限：够看清结构和头几行，不把大测井文件整个读进界面。
constexpr qint64 kPreviewBytes = 64 * 1024;

// 预览：把这一条将要上传的文件生成到临时目录，取回开头的文本。工程线程上调用；临时目录随调用销毁，
// 所以不上传、不登记记录，也不在出站目录里留文件。
paleo::Result<QString> VdbExchangeWorkflow::previewUpload(const UploadItemInput &item) const {
  if (!hasProject())
    return vdbError<QString>(QStringLiteral("vdb_project_not_open"),
                             text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "没有打开的工程")),
                             QStringLiteral("previewUpload"));
  QString reason;
  const auto source = outboundSource(item, &reason);
  if (!source)
    return vdbError<QString>(QStringLiteral("vdb_unavailable"), reason, QStringLiteral("previewUpload"));
  QTemporaryDir directory;
  if (!directory.isValid())
    return vdbError<QString>(QStringLiteral("vdb_io_failed"),
                             text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "无法创建临时目录")),
                             QStringLiteral("previewUpload"));
  if (source->logPath.isEmpty() && !source->assetPath.isEmpty() &&
      paleo::io::vdbgeo::isVdbSeismicCode(source->typeCode))
    return previewSeismicAsset(source->assetPath);
  const QString suffix = outboundFileSuffix(*source);
  const QString path = directory.filePath(QStringLiteral("preview") + suffix);
  const paleo::VoidResult written = writeOutbound(*source, path);
  if (!written || !QFileInfo::exists(path)) {
    if (!written)
      return paleo::Result<QString>::error(written.code(), written.message(), written.context());
    return vdbError<QString>(QStringLiteral("vdb_io_failed"),
                             text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "没有可预览的内容")),
                             QStringLiteral("previewUpload"), path);
  }
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly))
    return vdbError<QString>(QStringLiteral("vdb_io_failed"), file.errorString(),
                             QStringLiteral("previewUpload"), path);
  QByteArray bytes = file.read(kPreviewBytes + 1);
  if (bytes.size() > kPreviewBytes) { // 截在最后一行行尾，不把一行切一半
    const int cut = bytes.lastIndexOf('\n', int(kPreviewBytes));
    bytes.truncate(cut > 0 ? cut : int(kPreviewBytes));
    return paleo::Result<QString>::ok(QString::fromUtf8(bytes));
  }
  if (suffix == QLatin1String(".json")) {
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &parseError);
    if (parseError.error == QJsonParseError::NoError && !doc.isNull())
      return paleo::Result<QString>::ok(QString::fromUtf8(doc.toJson(QJsonDocument::Indented)));
  }
  return paleo::Result<QString>::ok(QString::fromUtf8(bytes));
}

qint64 VdbExchangeWorkflow::upload(const QVector<UploadItemInput> &items, const QString &receiverSoftware,
                                   const QStringList &receivers, bool confirmed) {
  const auto alive = QPointer<VdbExchangeWorkflow>(this);
  const auto decline = [&alive] {
    // 不做任何上传。排一发空结果：接了信号的一侧不会一直等。
    QMetaObject::invokeMethod(alive.data(), [self = alive] {
      if (self && !self->m_destroying) emit self->uploadFinished(0, {});
    }, Qt::QueuedConnection);
    return qint64(0);
  };
  // 提交前必须经过确认（设计 §14 U6）：没有确认就什么都不做。
  if (!confirmed || items.isEmpty() || !hasProject() || !m_engine || !m_tasks || !m_store || !m_store->isOpen())
    return decline();
  // 同一批数据还在传：不重复发起，返回在途的作业号。
  QStringList wanted;
  for (const UploadItemInput &item : items) wanted << dedupeKey(item.wellId, item.dataset, item.versionId);
  wanted.sort();
  for (auto it = m_uploadJobs.cbegin(); it != m_uploadJobs.cend(); ++it)
    if (it.value()->generation == m_projectGeneration && it.value()->dedupeKeys == wanted) return it.key();
  auto job = std::make_shared<UploadJob>();
  job->generation = m_projectGeneration;
  job->dedupeKeys = wanted;
  job->receiverSoftware = receivers.isEmpty() ? QString() : receiverSoftware;
  job->receivers = receivers;
  job->task = m_tasks->beginExternal(tr("VDB 上传"));
  QString setupFailure;
  QString directory;
  if (!job->task) setupFailure = text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "无法创建 VDB 任务"));
  else if ((directory = outboundDirectory(m_catalog->projectDir())).isEmpty())
    setupFailure = text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "无法创建 VDB 出站目录"));
  for (int index = 0; setupFailure.isEmpty() && index < items.size(); ++index) {
    const UploadItemInput &input = items.at(index);
    UploadItem item;
    item.wellId = input.wellId;
    item.wellName = input.wellName;
    item.typeCode = input.dataset;
    item.objectName = input.objectName.trimmed().isEmpty() ? input.wellName : input.objectName.trimmed();
    item.objectType = input.objectType.trimmed();
    item.wellbore = input.wellboreName.trimmed().isEmpty() ? input.wellName : input.wellboreName.trimmed();
    item.workArea = input.workArea;
    item.description = input.description.trimmed();
    item.versionId = input.versionId;
    // 资源号首次生成后固定，重试沿用（设计 §5.4-10）：平台上不会因为重试多出一份。
    item.resourceId = QStringLiteral("paleo-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    QString reason;
    item.source = outboundSource(input, &reason);
    if (!item.source) item.setupError = reason.trimmed().isEmpty()
        ? text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "上传条目未通过预检")) : reason;
    const bool log = item.source && !item.source->logPath.isEmpty();
    // 文件名带上资源号的尾段：暂存目录是固定的，同名井再次上传时不覆盖上一次的文件。
    item.stagingPath = QDir(directory).filePath(safeStem(input.wellName) + QLatin1Char('-') + input.dataset +
                                                QLatin1Char('-') + item.resourceId.right(8) +
                                                (item.source ? outboundFileSuffix(*item.source)
                                                             : QStringLiteral(".json")));
    VdbTransferRecord record;
    record.direction = VdbDirection::Upload;
    record.typeCode = item.typeCode;
    record.resourceName = !input.displayName.trimmed().isEmpty()
                              ? input.displayName.trimmed()
                              : (log ? item.source->logName : input.wellName + QLatin1Char(' ') + input.dataset);
    item.resourceName = record.resourceName; // 提交的条目、结果行都带它（引擎查条目形状，缺了整批拒）
    record.objectType = VdbObjectType::Well;
    record.objectName = item.objectName;
    record.wellbore = item.wellbore;
    record.workArea = item.workArea;
    if (item.typeCode == QLatin1String("VDB_1")) {
      const QString crs = normalizeVdbCrs(input.crs);
      record.crs = !crs.isEmpty() ? crs : (item.source ? normalizeVdbCrs(item.source->crs) : QString());
    }
    item.crs = record.crs;
    record.resourceId = item.resourceId;
    record.versionId = input.versionId;
    record.wellId = item.wellId;
    record.description = item.description; record.uploadObjectType = item.objectType;
    record.strataLevel = input.strataLevel; record.hasBottomMd = input.hasBottomMd; record.bottomMd = input.bottomMd;
    record.stage = VdbTransferStage::PendingUpload;
    record.unitAssumed = true; // 深度按米、时间按毫秒、角度按度（设计 §6.1）
    record.stagingPath = storedStaging(item.stagingPath, m_catalog->projectDir());
    const QString id = m_store->add(record);
    if (id.isEmpty()) {
      setupFailure = text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "无法登记 VDB 传输记录"));
      break;
    }
    item.transferId = id;
    job->transferIds.append(id);
    if (!item.setupError.isEmpty()) {
      UploadOutcome outcome;
      outcome.stage = VdbTransferStage::Failed;
      outcome.errorType = QStringLiteral("Conversion");
      outcome.errorText = item.setupError;
      job->outcomes.insert(id, outcome);
    }
    job->items.append(item);
  }
  if (!setupFailure.isEmpty()) {
    failUploadSetup(job, setupFailure); // 一个都不上传：已经登记的记为失败
    return 0;
  }
  return startUpload(job);
}

// 发起就失败了（任务、出站目录、登记、引擎没接）：传输线程算出的结局照落，其余的记为失败后收尾。
void VdbExchangeWorkflow::failUploadSetup(const std::shared_ptr<UploadJob> &job, const QString &message) {
  if (m_store && m_store->isOpen() && job->generation == m_projectGeneration)
    for (const UploadItem &item : job->items) {
      const auto outcome = job->outcomes.constFind(item.transferId);
      if (outcome != job->outcomes.cend() && m_store->find(item.transferId))
        applyOutcome(item.transferId, outcome.value());
    }
  const auto results = uploadResults(job, message);
  if (job->task && job->task->running()) job->task->finishExternal(message);
  if (!m_destroying) emit uploadFinished(0, results);
}

qint64 VdbExchangeWorkflow::startUpload(const std::shared_ptr<UploadJob> &job) {
  QVector<VdbBatchItemProgress> batchItems;
  batchItems.reserve(job->items.size());
  bool live = false, submit = false;
  for (const UploadItem &item : job->items) {
    VdbBatchItemProgress row{item.transferId, item.resourceName.isEmpty() ? item.wellName : item.resourceName, item.typeCode};
    if (!item.setupError.isEmpty()) { row.phase = VdbBatchPhase::Failed; row.detail = item.setupError; }
    batchItems.append(row);
    if (!item.setupError.isEmpty()) continue;
    if (!item.source && item.fileId.isEmpty() && item.logIds.isEmpty() && !QFileInfo::exists(item.stagingPath)) continue;
    live = true;
    if (item.logIds.isEmpty()) submit = true;
  }
  job->batch.init(VdbDirection::Upload, batchItems);
  const auto key = std::make_shared<qint64>(kUnfiled);
  const auto alive = QPointer<VdbExchangeWorkflow>(this);
  if (job->task) connect(job->task, &PaleoTask::cancelAsked, this, [this, alive, key] { if (alive) cancel(*key); });
  qint64 id = 0;
  if (live) {
    m_uploadJobs.insert(kUnfiled, job);
    id = postUploadPhase(job, !submit, key);
    m_uploadJobs.remove(kUnfiled);
    if (id > 0) {
      job->key = id; *key = id;
      job->batch.setJobId(id);
      m_uploadJobs.insert(id, job);
      if (!m_destroying) emit uploadBatchProgress(job->batch.snapshot());
      if (m_closing || (job->task && job->task->cancelRequested())) cancel(id);
      return id;
    }
  }
  failUploadSetup(job, live ? text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "VDB 引擎未接受作业"))
                            : text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "所有上传条目均未通过预检")));
  return 0;
}

// 发提交阶段或轮询阶段的引擎作业。key 是作业在 m_uploadJobs 里的键（作业号）；第一个阶段发出去
// 之后才知道自己的号，所以经共享的格子带回来。
qint64 VdbExchangeWorkflow::postUploadPhase(const std::shared_ptr<UploadJob> &job, bool poll,
                                            const std::shared_ptr<qint64> &key) {
  job->polling = poll;
  job->settings = m_settings;
  job->concurrency = qMax(1, transferConcurrency());
  job->batch.setConcurrency(job->concurrency);
  const auto alive = QPointer<VdbExchangeWorkflow>(this);
  const auto settings = m_settings;
  const qint64 id = postTrackedJob(VdbLane::Transfer,
      [alive, settings, job, poll](VdbGateway &gateway, const VdbJobContext &context) {
        if (!alive) return VdbError{VdbErrorKind::Cancelled, QStringLiteral("VDB workflow is closed")};
        gateway.applySettings(settings);
        return poll ? alive->pollUpload(job, gateway, context) : alive->runUpload(job, gateway, context);
      },
      [this, alive, key](const VdbError &error) {
        if (!alive) return;
        // 传输线程排在前面的阶段更新先落地（同一个队列，先进先出），这里再接着走。
        QMetaObject::invokeMethod(this, [self = alive.data(), key, error] {
          if (self) self->continueUpload(*key, error);
        }, Qt::QueuedConnection);
      });
  job->engineJob = id;
  return id;
}

// 把作业里各条的记录翻成结果行。作业停在提交之前的条目（既没到终局，也不是平台已受理的）按这一趟
// 的结局处理：setupFailure 非空是发起不成、记为失败；否则是取消了、记为已取消（文件号留在记录里，
// 重试不重传）。
QVector<VdbUploadResult> VdbExchangeWorkflow::uploadResults(const std::shared_ptr<UploadJob> &job,
                                                            const QString &setupFailure) {
  QVector<VdbUploadResult> results;
  const bool current = job->generation == m_projectGeneration && m_store && m_store->isOpen();
  for (const UploadItem &item : job->items) {
    VdbUploadResult row;
    row.transferId = item.transferId;
    row.resourceId = item.resourceId;
    row.resourceName = item.resourceName;
    row.wellName = item.wellName;
    row.outcome = VdbUploadOutcome::Cancelled;
    const VdbTransferRecord *record = current ? m_store->find(item.transferId) : nullptr;
    if (record && !settled(record->stage) && record->stage != VdbTransferStage::Submitting &&
        record->stage != VdbTransferStage::ConvertingUpload) {
      if (setupFailure.isEmpty())
        settleTransfer(item.transferId, VdbTransferStage::Cancelled, {}, {});
      else
        settleTransfer(item.transferId, VdbTransferStage::Failed, QStringLiteral("Setup"), setupFailure);
      record = m_store->find(item.transferId);
    }
    if (!record) {
      results.append(row); // 换了工程：记录不属于当前工程，这一趟按取消回报
      continue;
    }
    row.errorType = record->errorType;
    row.message = record->errorText;
    switch (record->stage) {
      case VdbTransferStage::UploadSucceeded: row.outcome = VdbUploadOutcome::Succeeded; break;
      case VdbTransferStage::Failed: row.outcome = VdbUploadOutcome::Failed; break;
      case VdbTransferStage::NeedsReview: row.outcome = VdbUploadOutcome::NeedsReview; break;
      case VdbTransferStage::Submitting:
      case VdbTransferStage::ConvertingUpload: row.outcome = VdbUploadOutcome::AwaitingResult; break;
      default: break;
    }
    results.append(row);
  }
  return results;
}

void VdbExchangeWorkflow::finishUploadJob(qint64 key, const QString &taskError) {
  const auto found = m_uploadJobs.find(key);
  if (found == m_uploadJobs.end()) return;
  const auto job = found.value();
  const auto results = uploadResults(job, QString());
  m_uploadJobs.erase(found);
  const bool anyCancelled = std::any_of(results.cbegin(), results.cend(), [](const VdbUploadResult &r) {
    return r.outcome == VdbUploadOutcome::Cancelled;
  });
  for (const auto &r : results) {
    if (r.outcome == VdbUploadOutcome::Succeeded) job->batch.setPhase(r.transferId, VdbBatchPhase::Succeeded, {});
    else if (r.outcome == VdbUploadOutcome::Failed) job->batch.setPhase(r.transferId, VdbBatchPhase::Failed, r.message);
    else if (r.outcome == VdbUploadOutcome::NeedsReview) job->batch.setPhase(r.transferId, VdbBatchPhase::NeedsReview, r.message);
    else if (r.outcome == VdbUploadOutcome::AwaitingResult) job->batch.setPhase(r.transferId, VdbBatchPhase::Converting, tr("已受理，待查询"));
    else job->batch.setPhase(r.transferId, VdbBatchPhase::Cancelled, {});
  }
  if (job->task && job->task->running()) job->task->finishExternal(taskError);
  if (!m_destroying) {
    emit uploadBatchProgress(job->batch.snapshot(true, anyCancelled));
    emit uploadFinished(key, results);
  }
}

VdbError VdbExchangeWorkflow::runUpload(const std::shared_ptr<UploadJob> &job, VdbGateway &gateway,
                                        const VdbJobContext &context) {
  const auto fail = [this, job](const QString &transferId, const QString &type, const QString &message,
                                VdbTransferStage stage = VdbTransferStage::Failed) {
    { QMutexLocker lock(&job->outcomeMutex); UploadOutcome &o = job->outcomes[transferId];
      o.stage = stage; o.errorType = type; o.errorText = message; }
    job->batch.setPhase(transferId, stage == VdbTransferStage::NeedsReview ? VdbBatchPhase::NeedsReview : VdbBatchPhase::Failed, message);
    publishOutcome(job, transferId);
  };
  const auto interrupted = [&context] { return context.cancelled && context.cancelled(); };
  const VdbError cancelled{VdbErrorKind::Cancelled, cancelledText()};
  QVector<VdbDataset> datasets;
  bool submitting = false;
  const auto canProceed = [](const UploadItem &item) { return item.source || !item.fileId.isEmpty() || QFileInfo::exists(item.stagingPath); };
  for (const UploadItem &item : job->items)
    if (item.setupError.isEmpty() && item.logIds.isEmpty() && canProceed(item)) submitting = true;
  VdbError error;
  if (submitting) {
    error = catalogDatasets(gateway, true, {}, &datasets);
    if (error.has()) {
      for (const UploadItem &item : job->items)
        if (item.setupError.isEmpty() && item.logIds.isEmpty() && canProceed(item))
          fail(item.transferId, vdbErrorTypeName(error.kind), error.message);
      return error;
    }
  }
  QHash<QString, int> positions;
  QHash<QString, QString> crsCache;
  QVector<int> uploadQueue;
  QVector<bool> uploaded(job->items.size(), false);
  for (int index = 0; index < job->items.size(); ++index) {
    UploadItem &item = job->items[index];
    positions.insert(item.transferId, index);
    if (!item.setupError.isEmpty() || !item.logIds.isEmpty()) continue;
    if (!item.fileId.isEmpty()) { uploaded[index] = true; continue; }
    if (!item.source && !QFileInfo::exists(item.stagingPath)) {
      fail(item.transferId, QStringLiteral("Conversion"), text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "出站文件已不在，请从上传页重新添加")));
      continue;
    }
    uploadQueue.append(index);
  }
  if (!uploadQueue.isEmpty()) {
    std::atomic_bool wasCancelled{false};
    const auto uploadOne = [&](int index, VdbGateway &workerGateway) {
      if (interrupted()) { wasCancelled.store(true); return; }
      UploadItem &item = job->items[index];
      const QString fileName = QFileInfo(item.stagingPath).fileName();
      context.progress(text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "上传 %1")).arg(fileName), index + 1, job->items.size());
      const bool directSeismic = item.source && item.source->logPath.isEmpty() &&
                                 !item.source->assetPath.isEmpty() &&
                                 paleo::io::vdbgeo::isVdbSeismicCode(item.source->typeCode) &&
                                 QFileInfo::exists(item.source->assetPath);
      const QString localFile = directSeismic ? item.source->assetPath : item.stagingPath;
      if (!directSeismic && (!QFileInfo::exists(item.stagingPath) || item.source)) {
        if (!item.source) {
          fail(item.transferId, QStringLiteral("Conversion"), text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "出站文件已不在，请从上传页重新添加")));
          return;
        }
        const paleo::VoidResult written = writeOutbound(*item.source, item.stagingPath);
        if (!written) { QFile::remove(item.stagingPath); fail(item.transferId, QStringLiteral("Conversion"), written.message()); return; }
      }
      const qint64 bytes = QFileInfo(localFile).size();
      const QString sha = paleo::managedpath::sha256FileHex(localFile);
      if (!item.multipartFileId.isEmpty() && ((item.multipartBytes > 0 && bytes != item.multipartBytes) ||
          (!item.multipartSha.isEmpty() && sha != item.multipartSha))) {
        // 重新生成内容与失败分片会话不同：丢弃旧会话从第 1 片重传，避免服务端复用旧分片拼出混合文件。
        item.multipartFileId.clear(); item.multipartBytes = 0; item.multipartSha.clear(); }
      { QMutexLocker lock(&job->outcomeMutex); UploadOutcome &p = job->outcomes[item.transferId];
        p.bytes = bytes; p.sha256 = sha; p.stage = VdbTransferStage::Uploading; p.multipartFileId = item.multipartFileId; }
      job->batch.setTransferBytes(item.transferId, 0, bytes);
      job->batch.setPhase(item.transferId, VdbBatchPhase::Transferring, {});
      publishOutcome(job, item.transferId);
      const bool multipart = bytes >= ordinaryUploadLimit();
      const VdbError upErr = multipart
          ? uploadLargeFileWithGateway(workerGateway, localFile, fileName,
                                       multipartChunkBytes(), item.multipartFileId, context, &item.multipartFileId)
          : uploadFile(workerGateway, localFile, fileName, &item.fileId);
      if (upErr.has() && multipart) { QMutexLocker lock(&job->outcomeMutex); job->outcomes[item.transferId].multipartFileId = item.multipartFileId; }
      if (upErr.kind == VdbErrorKind::Cancelled) { wasCancelled.store(true); return; }
      if (upErr.has()) { fail(item.transferId, vdbErrorTypeName(upErr.kind), upErr.message); return; }
      if (multipart) item.fileId = item.multipartFileId;
      { QMutexLocker lock(&job->outcomeMutex); UploadOutcome &p = job->outcomes[item.transferId];
        p.fileId = item.fileId; p.multipartFileId.clear(); p.stage = VdbTransferStage::UploadedAwaitingSubmit; }
      job->batch.setTransferBytes(item.transferId, bytes, bytes);
      job->batch.setPhase(item.transferId, VdbBatchPhase::Submitting, {});
      publishOutcome(job, item.transferId);
      uploaded[index] = true;
    };
    const int workers = qMax(1, job->concurrency);
    if (uploadQueue.size() > 1 && workers > 1) {
      runVdbParallelWorkers(uploadQueue.size(), workers, job->settings, context.cancelled,
                            [&](int qIdx, VdbGateway &wg) { uploadOne(uploadQueue.at(qIdx), wg); });
    } else {
      for (const int idx : uploadQueue) {
        uploadOne(idx, gateway);
        if (wasCancelled.load()) break;
      }
    }
    if (wasCancelled.load()) return cancelled;
  }
  QStringList ready;
  for (int index = 0; index < job->items.size(); ++index)
    if (uploaded.at(index)) ready.append(job->items.at(index).transferId);
  for (int start = 0; start < ready.size(); start += kSubmitBatch) {
    if (interrupted()) return cancelled;
    const int end = qMin(start + kSubmitBatch, ready.size());
    QVector<VdbUploadItem> wire; QVector<int> batch;
    for (int n = start; n < end; ++n) {
      const int index = positions.value(ready.at(n));
      UploadItem &item = job->items[index];
      QString bot, typeId = item.typeId;
      for (const VdbDataset &dataset : datasets) {
        if (dataset.typeCode != item.typeCode) continue;
        if (!item.objectType.isEmpty() && (dataset.bot == item.objectType || dataset.bots.contains(item.objectType))) {
          bot = item.objectType; typeId = dataset.typeId; break;
        }
        if (bot.isEmpty() || (isWellbore(bot) && !isWellbore(dataset.bot))) { bot = dataset.bot; typeId = dataset.typeId; }
      }
      if (typeId.isEmpty() || bot.isEmpty()) {
        fail(item.transferId, QStringLiteral("Permission"), text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "平台没有授权上传 %1")).arg(item.typeCode));
        continue;
      }
      item.typeId = typeId;
      VdbUploadItem resource;
      resource.bo = item.objectName; resource.bot = bot; resource.resourceId = item.resourceId;
      resource.resourceName = item.resourceName; resource.typeId = typeId; resource.fileIds = {item.fileId};
      resource.workArea = item.workArea; resource.epObject = item.objectName; resource.epObjectType = bot;
      resource.description = item.description;
      if (item.typeCode == QLatin1String("VDB_1") && !item.crs.isEmpty())
        resource.crs = resolveWireCrs(gateway, item.crs, &crsCache);
      wire.append(resource); batch.append(index);
    }
    if (wire.isEmpty()) continue;
    const auto failBatch = [&](const VdbError &failure, VdbTransferStage stage) {
      for (const int index : batch) fail(job->items.at(index).transferId, vdbErrorTypeName(failure.kind), failure.message, stage);
    };
    const QString effectiveSoftware = job->receivers.isEmpty() ? QString() : job->receiverSoftware;
    error = validateSubmission(gateway, wire, job->receivers, effectiveSoftware);
    if (error.kind == VdbErrorKind::Cancelled) return cancelled;
    if (error.has()) { failBatch(error, VdbTransferStage::Failed); continue; }
    QStringList logs;
    error = submitUpload(gateway, wire, job->receivers, effectiveSoftware, &logs);
    if (error.kind == VdbErrorKind::SubmissionUnknown) { failBatch(error, VdbTransferStage::NeedsReview); continue; }
    if (error.kind == VdbErrorKind::Cancelled) return cancelled;
    if (error.has()) { failBatch(error, VdbTransferStage::Failed); continue; }
    for (const int index : batch) {
      UploadItem &item = job->items[index];
      UploadOutcome &outcome = job->outcomes[item.transferId];
      outcome.stage = VdbTransferStage::Submitting; outcome.typeId = item.typeId;
      item.logIds = logs; outcome.logIds = logs;
      if (logs.size() == 1) { item.logIds = {logs.first()}; outcome.logIds.clear(); outcome.conversionLogId = logs.first(); }
      job->batch.setPhase(item.transferId, VdbBatchPhase::Converting, {});
    }
    publishOutcome(job, job->items.at(batch.last()).transferId);
  }
  return {};
}

// 传输通道线程：轮询已受理的条目到终态。退避同下载（1 秒起、翻倍、封顶 30 秒，总超时 30 分钟），
// 第一次紧接着提交就问。平台在状态行里带回资源号：整批记着的日志号在这里对上各条。
VdbError VdbExchangeWorkflow::pollUpload(const std::shared_ptr<UploadJob> &job, VdbGateway &gateway,
                                         const VdbJobContext &context) {
  const auto waiting = [job](const UploadItem &item) {
    if (item.logIds.isEmpty()) return false;
    const auto found = job->outcomes.constFind(item.transferId);
    return found == job->outcomes.cend() || !settled(found->stage);
  };
  // 查询失败、等超时：平台已经受理，结果只是没拿到。记录带着日志号进失败，重试只重新查询——
  // 提示里说明白，免得用户以为要重传。
  const auto fail = [job](const UploadItem &item, const QString &type, const QString &reason) {
    UploadOutcome &outcome = job->outcomes[item.transferId];
    outcome.stage = VdbTransferStage::Failed;
    outcome.errorType = type;
    outcome.errorText = text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "平台已受理，但没拿到转换结果（重试只重新查询）：%1"))
                            .arg(reason);
  };
  const VdbError cancelled{VdbErrorKind::Cancelled, cancelledText()};
  QElapsedTimer clock;
  clock.start();
  int delayMs = 0;
  while (true) {
    if (context.cancelled && context.cancelled()) return cancelled; // 受理之后取消只是停止轮询：记录不动
    QStringList pending;
    for (const UploadItem &item : job->items)
      if (waiting(item))
        for (const QString &log : item.logIds)
          if (!pending.contains(log)) pending.append(log);
    if (pending.isEmpty()) return {};
    if (!vdbWaitFor(context.cancelled, delayMs)) return cancelled;
    if (clock.elapsed() > 30 * 60 * 1000) {
      for (const UploadItem &item : job->items)
        if (waiting(item))
          fail(item, QStringLiteral("Limit"),
               text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "转换超时")));
      return {};
    }
    QVector<VdbExchangeStatus> rows;
    const VdbError error = statuses(gateway, pending, &rows);
    if (error.kind == VdbErrorKind::Cancelled) return cancelled;
    if (error.has()) {
      for (const UploadItem &item : job->items)
        if (waiting(item)) fail(item, vdbErrorTypeName(error.kind), error.message);
      return {};
    }
    for (const VdbExchangeStatus &status : rows) {
      for (UploadItem &item : job->items) {
        if (item.resourceId != status.resourceId || !waiting(item)) continue;
        UploadOutcome &outcome = job->outcomes[item.transferId];
        // 对上了：这一条自己的日志号马上落到记录上（之后关工程、重启都按它重新查询）。
        outcome.conversionLogId = status.logId;
        outcome.logIds.clear();
        item.logIds = {status.logId};
        if (status.state == VdbExchangeState::Fail) {
          outcome.stage = VdbTransferStage::Failed;
          outcome.errorType = status.errorType.isEmpty() ? QStringLiteral("Conversion") : status.errorType;
          outcome.errorText = status.errorMessage.isEmpty()
                                  ? text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "平台转换失败"))
                                  : status.errorMessage;
          job->batch.setPhase(item.transferId, VdbBatchPhase::Failed, outcome.errorText);
        } else if (status.state == VdbExchangeState::Success) {
          outcome.stage = VdbTransferStage::UploadSucceeded;
          outcome.clearStaging = true;
          job->batch.setPhase(item.transferId, VdbBatchPhase::Succeeded, {});
        } else {
          outcome.stage = VdbTransferStage::ConvertingUpload;
          job->batch.setPhase(item.transferId, VdbBatchPhase::Converting, {});
          publishOutcome(job, item.transferId);
        }
      }
    }
    const auto alive = QPointer<VdbExchangeWorkflow>(this);
    const VdbBatchProgressSnapshot snap = job->batch.snapshot();
    QMetaObject::invokeMethod(this, [self = alive, job, snap] {
      if (self && self->m_projectGeneration == job->generation && !self->m_destroying)
        emit self->uploadBatchProgress(snap);
    }, Qt::QueuedConnection);
    delayMs = delayMs == 0 ? 1000 : qMin(delayMs * 2, 30000);
  }
}

void VdbExchangeWorkflow::publishOutcome(const std::shared_ptr<UploadJob> &job, const QString &transferId) {
  const auto alive = QPointer<VdbExchangeWorkflow>(this);
  UploadOutcome outcome;
  { QMutexLocker lock(&job->outcomeMutex); outcome = job->outcomes.value(transferId); }
  const VdbBatchProgressSnapshot snap = job->batch.snapshot();
  QMetaObject::invokeMethod(this, [self = alive, job, transferId, outcome, snap] {
    if (self && self->m_projectGeneration == job->generation && self->m_store && self->m_store->isOpen() &&
        self->m_uploadJobs.contains(job->key)) {
      self->applyOutcome(transferId, outcome);
      if (!self->m_destroying) emit self->uploadBatchProgress(snap);
    }
  }, Qt::QueuedConnection);
}

// 工程线程：一个阶段回来了。先把传输线程算出的进展与结局落到记录上，再决定是起轮询还是收尾。
void VdbExchangeWorkflow::continueUpload(qint64 key, const VdbError &error) {
  const auto found = m_uploadJobs.find(key);
  if (found == m_uploadJobs.end()) return;
  const auto job = found.value();
  const bool storeOpen = m_store && m_store->isOpen();
  const bool current = job->generation == m_projectGeneration && storeOpen;
  // 进展与结局照落：按记录号找，存储还开着就写得进去（关工程的路上也落，文件号不丢）；记录换了工程
  // 自然找不到。只有接着轮询必须是同一个工程。
  if (storeOpen)
    for (const UploadItem &item : job->items) {
      const auto outcome = job->outcomes.constFind(item.transferId);
      if (outcome != job->outcomes.cend() && m_store->find(item.transferId))
        applyOutcome(item.transferId, outcome.value());
    }
  // 取消落在提交之后：平台已经受理，结果不能被迟到的取消改写——记录停在提交中，只是不再轮询。
  const bool cancelled = (job->task && job->task->cancelRequested()) || error.kind == VdbErrorKind::Cancelled ||
                         m_closing || m_destroying;
  bool pollNext = false;
  if (!job->polling && !cancelled && !error.has() && current)
    for (const UploadItem &item : job->items) {
      const auto outcome = job->outcomes.constFind(item.transferId);
      if (outcome != job->outcomes.cend() && settled(outcome->stage)) continue;
      if (!item.logIds.isEmpty()) pollNext = true;
    }
  if (pollNext && postUploadPhase(job, true, std::make_shared<qint64>(job->key)) > 0) return;
  finishUploadJob(key, cancelled || !error.has() ? QString() : error.message);
}

// 按传输记录重建上传项（重试、核对用）。已经上传的带着文件号，已受理的带着日志号；都没有的按记录里
// 的井和数据集从工程再读一遍内容，重试时重新生成暂存文件（不信任失败转换残留的旧文件）。
paleo::Result<QVector<VdbExchangeWorkflow::UploadItem>>
VdbExchangeWorkflow::uploadItemsFromRecords(const QStringList &transferIds) const {
  QVector<UploadItem> out;
  if (!hasProject() || !m_store || !m_store->isOpen())
    return vdbError<QVector<UploadItem>>(
        QStringLiteral("vdb_project_not_open"),
        text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "没有打开的工程")),
        QStringLiteral("uploadItemsFromRecords"));
  for (const QString &id : transferIds) {
    const VdbTransferRecord *record = m_store->find(id);
    if (!record || record->direction != VdbDirection::Upload || record->stage == VdbTransferStage::UploadSucceeded) continue;
    bool inFlight = false; // 已经有一个作业带着它：不重复发起
    for (const auto &job : m_uploadJobs)
      if (job->transferIds.contains(id)) inFlight = true;
    if (inFlight) continue;
    UploadItem item;
    item.transferId = id; item.stage = record->stage; item.wellId = record->wellId;
    item.wellName = record->objectName; item.resourceId = record->resourceId;
    item.resourceName = record->resourceName; item.typeCode = record->typeCode;
    item.typeId = record->typeId; item.objectName = record->objectName;
    item.wellbore = record->wellbore; item.workArea = record->workArea;
    item.crs = record->crs; item.versionId = record->versionId;
    item.objectType = record->uploadObjectType; item.description = record->description;
    item.stagingPath = absoluteStaging(record->stagingPath, m_catalog->projectDir());
    item.fileId = record->fileId; item.multipartFileId = record->multipartFileId;
    if (!item.multipartFileId.isEmpty()) { item.multipartBytes = record->bytes; item.multipartSha = record->sha256; }
    item.logIds = record->conversionLogId.isEmpty() ? record->submitLogIds : QStringList{record->conversionLogId};
    if (item.resourceId.isEmpty()) item.resourceId = QStringLiteral("paleo-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (item.fileId.isEmpty() && item.logIds.isEmpty()) {
      UploadItemInput input;
      input.wellId = record->wellId; input.wellName = record->objectName;
      for (const ProjectWell &well : m_project->wells())
        if (well.id == record->wellId) { input.wellName = well.name; break; }
      input.wellboreName = record->wellbore; input.dataset = record->typeCode;
      input.objectName = record->objectName; input.workArea = record->workArea;
      input.versionId = record->versionId;
      input.description = record->description; input.objectType = record->uploadObjectType;
      input.strataLevel = record->strataLevel.isEmpty() ? QStringLiteral("组") : record->strataLevel;
      input.hasBottomMd = record->hasBottomMd; input.bottomMd = record->bottomMd;
      QString reason;
      item.source = outboundSource(input, &reason);
      if (!item.source) item.setupError = reason;
    }
    out.append(item);
  }
  if (out.isEmpty())
    return vdbError<QVector<UploadItem>>(
        QStringLiteral("vdb_not_found"),
        text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "没有可以继续的上传记录")),
        QStringLiteral("uploadItemsFromRecords"));
  return paleo::Result<QVector<UploadItem>>::ok(out);
}

qint64 VdbExchangeWorkflow::retryUpload(const QStringList &transferIds) {
  if (!hasProject() || !m_engine || !m_tasks || !m_store || !m_store->isOpen()) return 0;
  const auto itemsResult = uploadItemsFromRecords(transferIds);
  if (!itemsResult) return 0;
  const auto items = itemsResult.value();
  auto job = std::make_shared<UploadJob>();
  job->generation = m_projectGeneration;
  job->items = items;
  for (const UploadItem &item : items) {
    job->transferIds.append(item.transferId);
    job->dedupeKeys.append(dedupeKey(item.wellId, item.typeCode, item.versionId));
  }
  job->dedupeKeys.sort();
  job->task = m_tasks->beginExternal(tr("VDB 上传"));
  if (!job->task) return 0;
  for (const UploadItem &item : items) {
    if (!item.setupError.isEmpty()) {
      UploadOutcome outcome;
      outcome.stage = VdbTransferStage::Failed; outcome.errorType = QStringLiteral("Conversion"); outcome.errorText = item.setupError;
      job->outcomes.insert(item.transferId, outcome);
    } else if (item.logIds.isEmpty()) {
      m_store->update(item.transferId, [](VdbTransferRecord &r) {
        r.stage = VdbTransferStage::PendingUpload; r.errorType.clear(); r.errorText.clear();
      });
    }
  }
  return startUpload(job);
}

qint64 VdbExchangeWorkflow::resolveNeedsReview(const QString &transferId, bool platformReceived) {
  const VdbTransferRecord *record = m_store && m_store->isOpen() ? m_store->find(transferId) : nullptr;
  if (!record || record->stage != VdbTransferStage::NeedsReview) return 0;
  if (!platformReceived) return retryUpload({transferId}); // 确认平台未收到：沿用资源号和文件号重新提交
  UploadOutcome outcome; // 确认平台已收到：标记完成，暂存文件清掉
  outcome.stage = VdbTransferStage::UploadSucceeded;
  outcome.clearStaging = true;
  applyOutcome(transferId, outcome);
  return 0;
}
} // namespace paleo::vdb
