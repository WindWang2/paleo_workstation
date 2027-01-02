// 层：数据
#include "vdbgateway.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "paleo_data/vdb_codec.h"
#include "paleo_data/vdb_field_catalog.h"
#include "paleo_data/vdb_transport.h"
#include "vdbsettings.h"
#include "vdbwirequery.h"

namespace paleo::vdb {
namespace engine = paleo::data::vdb;
namespace catalogue = paleo::data; // 离线编解码、字段目录

namespace {
// 只留这一个 fromWire：引擎的 std::string、字段目录的 string_view、what() 的字面量都能转成
// string_view。另设 const std::string& 重载的话，字面量实参在两个重载之间二义。
QString fromWire(std::string_view text) {
  return QString::fromUtf8(text.data(), int(text.size()));
}

std::string toWire(const QString &text) {
  return text.toUtf8().toStdString();
}

VdbError translate(const engine::TransportError &error) {
  VdbError result;
  switch (error.kind()) {
  case engine::TransportFailure::InvalidArgument: result.kind = VdbErrorKind::InvalidInput; break;
  case engine::TransportFailure::Authentication: result.kind = VdbErrorKind::Authentication; break;
  case engine::TransportFailure::Permission: result.kind = VdbErrorKind::Permission; break;
  case engine::TransportFailure::Configuration: result.kind = VdbErrorKind::Configuration; break;
  case engine::TransportFailure::Contract: result.kind = VdbErrorKind::Contract; break;
  case engine::TransportFailure::Network: result.kind = VdbErrorKind::Network; break;
  case engine::TransportFailure::RemoteFailure: result.kind = VdbErrorKind::RemoteFailure; break;
  case engine::TransportFailure::LocalFile: result.kind = VdbErrorKind::LocalFile; break;
  case engine::TransportFailure::Limit: result.kind = VdbErrorKind::Limit; break;
  case engine::TransportFailure::SubmissionUnknown: result.kind = VdbErrorKind::SubmissionUnknown; break;
  case engine::TransportFailure::Cancelled: result.kind = VdbErrorKind::Cancelled; break;
  }
  result.message = fromWire(error.what());
  result.httpStatus = error.httpStatus();
  return result;
}

VdbError configuration(const QString &message) { return {VdbErrorKind::Configuration, message, 0}; }

VdbError busyError() {
  return {VdbErrorKind::InvalidInput, QStringLiteral("VdbGateway is already running a call"), 0};
}

// 标记一次调用正在进行；异常出去也复位。
struct InCall {
  bool &flag;
  explicit InCall(bool &flag) : flag(flag) { flag = true; }
  ~InCall() { flag = false; }
  InCall(const InCall &) = delete;
  InCall &operator=(const InCall &) = delete;
};

engine::TransportSettings wireSettings(const VdbConnectionSettings &settings) {
  engine::TransportSettings wire;
  wire.software = toWire(settings.software.trimmed());
  wire.softwareVersion = toWire(settings.softwareVersion.trimmed());
  wire.expectedBaseUrl = toWire(settings.baseUrl.trimmed());
  // 证书路径按校验时同一份口径归一（vdbCertificatePaths）：全是空白的下级 CA 当作没给。
  const auto certificates = vdbCertificatePaths(settings);
  // 明文 HTTP 只对应本机回环模拟器；HTTPS 只给根证书是开发自签，另给下级 CA 是现场链。
  wire.trust = settings.developmentHttp
                   ? engine::TrustMode::DevelopmentHttp
                   : (certificates.intermediate.isEmpty() ? engine::TrustMode::DevelopmentHttps
                                                          : engine::TrustMode::SiteHttps);
  wire.trustAnchorFile = toWire(certificates.anchor);
  wire.intermediateCaFile = toWire(certificates.intermediate);
  wire.helperPort = settings.helperPort;
  wire.inactivityTimeoutMs = settings.inactivityTimeoutMs;
  wire.maxDownloadBytes = settings.maxDownloadBytes;
  return wire;
}

// 只有这些字段变了才需要重建连接；entryEnabled 只影响界面。
QString connectionKey(const VdbConnectionSettings &settings) {
  return QStringList{settings.software, settings.softwareVersion, settings.baseUrl, settings.trustAnchorFile,
                     settings.intermediateCaFile, QString::number(settings.helperPort),
                     QString::number(int(settings.developmentHttp)), QString::number(int(settings.allowTestHttp)),
                     QString::number(settings.inactivityTimeoutMs),
                     QString::number(settings.maxDownloadBytes)}
      .join(QChar(0x1f));
}

std::vector<std::string> toWireList(const QStringList &items) {
  std::vector<std::string> result;
  for (const auto &item : items) result.push_back(toWire(item));
  return result;
}

QVector<VdbChoice> toChoices(const std::vector<engine::SoftwareInfo> &items) {
  QVector<VdbChoice> rows;
  rows.reserve(int(items.size()));
  for (const auto &item : items)
    rows.append({fromWire(item.id), fromWire(item.code), fromWire(item.name), fromWire(item.version)});
  return rows;
}

std::vector<engine::UploadResource> toWireUploads(const QVector<VdbUploadItem> &items) {
  std::vector<engine::UploadResource> result;
  for (const auto &item : items) {
    engine::UploadResource wire;
    wire.bo = toWire(item.bo);
    wire.bot = toWire(item.bot);
    wire.resourceId = toWire(item.resourceId);
    wire.resourceName = toWire(item.resourceName);
    wire.typeId = toWire(item.typeId);
    wire.fileIds = toWireList(item.fileIds);
    wire.workArea = toWire(item.workArea);
    wire.epObject = toWire(item.epObject);
    wire.epObjectType = toWire(item.epObjectType);
    wire.crs = toWire(item.crs);
    wire.description = toWire(item.description);
    for (const auto &field : item.metadata)
      wire.metadata.push_back({toWire(field.code), toWire(field.name), toWire(field.type), toWire(field.valueJson),
                               field.required});
    result.push_back(wire);
  }
  return result;
}

// 下载侧是模型定义的 JSON 数据集才有标准档案（原始 LAS、二进制数据集没有）。
bool hasStandardProfile(const QString &typeCode) {
  catalogue::VdbCodecProfile profile;
  return catalogue::vdbStandardCodecProfile(toWire(typeCode), profile);
}

paleo::VoidResult codecError(const QString &operation, const QString &typeCode, const QString &path,
                             const QString &detail) {
  const int separator = detail.indexOf(QLatin1Char(':'));
  const QString rule = separator > 0 ? detail.left(separator) : detail;
  return paleo::VoidResult::error(
      QStringLiteral("vdb_codec_failed"), detail,
      {{QStringLiteral("operation"), operation},
       {QStringLiteral("typeCode"), typeCode},
       {QStringLiteral("path"), path},
       {QStringLiteral("rule"), rule}});
}
} // namespace

struct VdbGateway::Impl {
  VdbConnectionSettings settings;
  QString transportKey; // 现有连接按哪份连接设置建的（connectionKey）；和当前设置不一致就重建
  std::unique_ptr<engine::Transport> transport;
  VdbWireQuery wireQuery;
  std::function<bool()> cancelled;
  bool cancelStale = false; // 连接上的取消回调还没跟上 cancelled
  bool busy = false;        // 有一次调用正在进行

  // 每次调用开头把连接对齐到当前设置：调用进行中改掉的东西到这里才生效（约定见 vdbgateway.h）。
  // 失败不抛异常，原因直接返回；下次调用会重新校验、重建。
  VdbError rebuild() {
    wireQuery.applySettings(settings);
    if (transport) {
      if (transportKey != connectionKey(settings)) {
        transport.reset();
        wireQuery.clearSession();
      } else if (cancelStale) {
        transport->setCancelCheck(cancelled);
        wireQuery.setCancelCheck(cancelled);
        cancelStale = false;
      }
    }
    if (transport) return {};
    const paleo::VoidResult validation = validateVdbConnectionSettings(settings);
    if (!validation) return configuration(validation.message());
    try {
      auto fresh = std::make_unique<engine::Transport>(wireSettings(settings));
      fresh->setCancelCheck(cancelled);
      wireQuery.setCancelCheck(cancelled);
      cancelStale = false;
      transportKey = connectionKey(settings);
      transport = std::move(fresh);
      return {};
    } catch (const engine::TransportError &failure) {
      return translate(failure);
    }
  }

  // 平台回 401（引擎已清掉会话）、还没取过票（请求没发出去）、本机代理解票被拒：都当会话失效，
  // 重取票一次再重试。其余错误（含“提交结果未知”）原样返回，绝不自动重发。
  template <class Operation> VdbError guarded(Operation &&operation) {
    if (busy) return busyError(); // 同一条连接不能并发用（嵌套事件循环里插进来的调用）
    const auto error = rebuild();
    if (error.has()) return error;
    const InCall inCall(busy);
    try {
      operation(*transport);
      return {};
    } catch (const engine::TransportError &error) {
      if (error.kind() != engine::TransportFailure::Authentication) return translate(error);
    }
    try {
      transport->authenticate();
      operation(*transport);
      return {};
    } catch (const engine::TransportError &error) {
      return translate(error);
    }
  }

  template <class Operation> VdbError guardedWire(Operation &&operation) {
    if (busy) return busyError();
    const auto error = rebuild();
    if (error.has()) return error;
    const InCall inCall(busy);
    return operation(wireQuery);
  }
};

VdbGateway::VdbGateway() : impl(std::make_unique<Impl>()) {}
VdbGateway::~VdbGateway() = default;

void VdbGateway::applySettings(const VdbConnectionSettings &settings) {
  // 只记下；连接留到下一次调用开头对齐，调用进行中改设置也不例外（不碰正在用的连接）。
  impl->settings = settings;
}

const VdbConnectionSettings &VdbGateway::settings() const { return impl->settings; }

void VdbGateway::setCancelCheck(const std::function<bool()> &cancelled) {
  impl->cancelled = cancelled;
  if (impl->busy) impl->cancelStale = true; // 引擎正在用它，下一次调用开头再换
  else {
    if (impl->transport) impl->transport->setCancelCheck(cancelled);
    impl->wireQuery.setCancelCheck(cancelled);
  }
}

VdbError VdbGateway::authenticate() {
  if (impl->busy) return busyError();
  const auto error = impl->rebuild();
  if (error.has()) return error;
  const InCall inCall(impl->busy);
  try {
    impl->transport->authenticate();
    return {};
  } catch (const engine::TransportError &error) {
    return translate(error);
  }
}

VdbError VdbGateway::localUser(QString *loginName) {
  return impl->guarded([&](engine::Transport &transport) {
    const auto user = transport.localUser();
    if (loginName) *loginName = fromWire(user.loginName);
  });
}

VdbError VdbGateway::workAreas(int current, int size, QVector<VdbChoice> *out, qint64 *total) {
  return workAreas(current, size, QString(), out, total);
}

VdbError VdbGateway::workAreas(int current, int size, const QString &keyword, QVector<VdbChoice> *out, qint64 *total) {
  return impl->guarded([&](engine::Transport &transport) {
    const auto page = transport.workAreas(current, size, toWire(keyword));
    if (total) *total = page.total;
    QVector<VdbChoice> rows;
    rows.reserve(int(page.records.size()));
    for (const auto &record : page.records)
      rows.append({fromWire(record.id), fromWire(record.code), fromWire(record.name)});
    if (out) *out = rows;
  });
}

VdbError VdbGateway::projects(int current, int size, const QString &name, QVector<VdbProject> *out,
                              qint64 *total) {
  return projects(current, size, name, QString(), out, total);
}

VdbError VdbGateway::projects(int current, int size, const QString &name, const QString &userName,
                              QVector<VdbProject> *out, qint64 *total) {
  return impl->guarded([&](engine::Transport &transport) {
    const auto page = transport.projects(current, size, toWire(name), toWire(userName));
    if (total) *total = page.total;
    QVector<VdbProject> rows;
    rows.reserve(int(page.records.size()));
    for (const auto &record : page.records)
      rows.append({fromWire(record.id), fromWire(record.name), fromWire(record.creator)});
    if (out) *out = rows;
  });
}

VdbError VdbGateway::packages(int current, int size, const QString &software, QVector<VdbChoice> *out,
                              qint64 *total) {
  QVector<VdbPackage> full;
  const VdbError error = packages(current, size, software, QString(), &full, total);
  if (error.has()) return error;
  if (out) {
    QVector<VdbChoice> rows;
    rows.reserve(full.size());
    for (const auto &pkg : full) rows.append({pkg.id, pkg.software, pkg.packageName, pkg.softwareVersion});
    *out = std::move(rows);
  }
  return {};
}

VdbError VdbGateway::packages(int current, int size, const QString &software, const QString &creator,
                              QVector<VdbPackage> *out, qint64 *total) {
  return impl->guardedWire([&](VdbWireQuery &wire) {
    return wire.packages(current, size, software, creator, out, total);
  });
}

VdbError VdbGateway::sources(QVector<VdbChoice> *out) {
  return impl->guarded([&](engine::Transport &transport) {
    if (out) *out = toChoices(transport.sources());
  });
}

VdbError VdbGateway::relatedSoftware(QVector<VdbChoice> *out) {
  return impl->guarded([&](engine::Transport &transport) {
    if (out) *out = toChoices(transport.relatedSoftware());
  });
}

VdbError VdbGateway::receivers(QStringList *out) {
  return impl->guarded([&](engine::Transport &transport) {
    const auto listed = transport.receiverUsernames();
    QStringList rows;
    for (const auto &name : listed) rows << fromWire(name);
    if (out) *out = rows;
  });
}

VdbError VdbGateway::deptTree(QVector<VdbDeptNode> *out) {
  return impl->guardedWire([&](VdbWireQuery &wire) {
    return wire.deptTree(out);
  });
}

VdbError VdbGateway::objects(const QString &bot, int current, int size, const QString &projectId,
                             QVector<VdbChoice> *out, qint64 *total) {
  return objects(bot, current, size, projectId, QString(), out, total);
}

VdbError VdbGateway::objects(const QString &bot, int current, int size, const QString &projectId,
                             const QString &keyword, QVector<VdbChoice> *out, qint64 *total) {
  return impl->guarded([&](engine::Transport &transport) {
    const auto page = transport.objects(toWire(bot), current, size, toWire(projectId), toWire(keyword));
    if (total) *total = page.total;
    QVector<VdbChoice> rows;
    rows.reserve(int(page.records.size()));
    for (const auto &record : page.records)
      rows.append({fromWire(record.id), fromWire(record.code), fromWire(record.name)});
    if (out) *out = rows;
  });
}

VdbError VdbGateway::coordinateSystems(bool byCode, int current, int size, const QString &keyword,
                                       QVector<VdbCrs> *out) {
  return impl->guarded([&](engine::Transport &transport) {
    // 实测 V2.8 服务端 getCrsListByPage(@RequestBody Map) 要求 JSON body；Query 会报 Content-Type 不支持。
    const auto listed = transport.crs(byCode, current, size, toWire(keyword),
                                      engine::CrsParameterLocation::JsonBody);
    QVector<VdbCrs> rows;
    rows.reserve(int(listed.size()));
    for (const auto &item : listed) rows.append({fromWire(item.code), fromWire(item.description), fromWire(item.wkt)});
    if (out) *out = rows;
  });
}

VdbError VdbGateway::datasets(bool upload, const QString &packageId, QVector<VdbDataset> *out) {
  return datasets(upload, packageId, QString(), out);
}

VdbError VdbGateway::datasets(bool upload, const QString &packageId, const QString &relatedSoftwareId,
                              QVector<VdbDataset> *out) {
  return impl->guarded([&](engine::Transport &transport) {
    const auto listed = transport.datasets(upload, toWire(packageId), toWire(relatedSoftwareId));
    QVector<VdbDataset> rows;
    for (const auto &dataset : listed) {
      QStringList botKeys;
      if (!dataset.botPtsJson.empty()) {
        const auto doc = QJsonDocument::fromJson(QByteArray::fromStdString(dataset.botPtsJson));
        if (doc.isObject()) botKeys = doc.object().keys();
      }
      const QString typeId = fromWire(dataset.typeId);
      const QString typeCode = fromWire(dataset.typeCode);
      const QString typeName = fromWire(dataset.typeName);
      const QString typePath = fromWire(dataset.typePath);
      // 一个数据集可以带多个 bot 的元数据：每个 bot 一行；没有元数据时按 botPts 键展开，都没有则给空 bot 行。
      if (dataset.metadata.empty()) {
        if (botKeys.isEmpty()) {
          rows.append({typeId, typeCode, typeName, QString(), {}, typePath, dataset.structured, {}});
        } else {
          for (const QString &botKey : botKeys)
            rows.append({typeId, typeCode, typeName, botKey, {}, typePath, dataset.structured, botKeys});
        }
        continue;
      }
      for (const auto &metadata : dataset.metadata) {
        VdbDataset row;
        row.typeId = typeId;
        row.typeCode = typeCode;
        row.typeName = typeName;
        row.bot = fromWire(metadata.bot);
        row.typePath = typePath;
        row.structured = dataset.structured;
        row.bots = botKeys.isEmpty() ? (row.bot.isEmpty() ? QStringList{} : QStringList{row.bot}) : botKeys;
        for (const auto &field : metadata.fields)
          row.metadata.append({fromWire(field.code), fromWire(field.name), fromWire(field.type),
                               fromWire(field.valueJson), field.required});
        rows.append(row);
      }
    }
    if (out) *out = rows;
  });
}

VdbError VdbGateway::resources(const VdbResourceQuery &query, QVector<VdbResource> *out, qint64 *total) {
  return impl->guardedWire([&](VdbWireQuery &wire) {
    return wire.resources(query, out, total);
  });
}

VdbError VdbGateway::requestDownload(const QString &bot, const QString &typeId, const QStringList &resourceIds,
                                     QVector<VdbDownloadLog> *out) {
  QVector<VdbResource> items;
  items.reserve(resourceIds.size());
  for (const QString &id : resourceIds) {
    VdbResource item;
    item.resourceId = id;
    items.append(item);
  }
  return requestDownload(bot, typeId, items, QString(), out);
}

VdbError VdbGateway::requestDownload(const QString &bot, const QString &typeId, const QVector<VdbResource> &resources,
                                     const QString &crs, QVector<VdbDownloadLog> *out) {
  return impl->guarded([&](engine::Transport &transport) {
    std::vector<engine::DownloadItem> items;
    items.reserve(size_t(resources.size()));
    for (const auto &r : resources)
      items.push_back({toWire(r.resourceId), toWire(r.bo), toWire(r.bot), toWire(r.resourceName)});
    const auto logs = transport.requestDownload(toWire(bot), toWire(typeId), items, toWire(crs));
    QVector<VdbDownloadLog> rows;
    rows.reserve(int(logs.size()));
    for (const auto &log : logs) rows.append({fromWire(log.resourceId), fromWire(log.logId)});
    if (out) *out = rows;
  });
}

VdbError VdbGateway::statuses(const QStringList &logIds, QVector<VdbExchangeStatus> *out) {
  return impl->guarded([&](engine::Transport &transport) {
    const auto listed = transport.statuses(toWireList(logIds));
    QVector<VdbExchangeStatus> rows;
    rows.reserve(int(listed.size()));
    for (const auto &status : listed) {
      VdbExchangeStatus row;
      row.logId = fromWire(status.logId);
      row.resourceId = fromWire(status.resourceId);
      row.typeId = fromWire(status.typeId);
      row.fileId = fromWire(status.fileId);
      row.errorType = fromWire(status.errorType);
      row.errorMessage = fromWire(status.errorMessage);
      switch (status.state) {
      case engine::ExchangeState::Wait: row.state = VdbExchangeState::Wait; break;
      case engine::ExchangeState::Process: row.state = VdbExchangeState::Process; break;
      case engine::ExchangeState::Success: row.state = VdbExchangeState::Success; break;
      case engine::ExchangeState::Fail: row.state = VdbExchangeState::Fail; break;
      }
      rows.append(row);
    }
    if (out) *out = rows;
  });
}

VdbError VdbGateway::download(const QString &fileId, const QString &destination, VdbDownloadReceipt *receipt) {
  return impl->guarded([&](engine::Transport &transport) {
    // 连接校验过了才建目录：设置不对时不在盘上留空目录。
    QDir().mkpath(QFileInfo(destination).absolutePath());
    const auto got = transport.download(toWire(fileId), toWire(destination));
    VdbDownloadReceipt row;
    row.bytes = got.bytes;
    row.sha256 = fromWire(got.sha256);
    row.contentDisposition = fromWire(got.contentDisposition);
    if (receipt) *receipt = row;
  });
}

VdbError VdbGateway::upload(const QString &path, const QString &fileName, QString *fileId) {
  return impl->guarded([&](engine::Transport &transport) {
    const auto id = transport.upload(toWire(path), toWire(fileName));
    if (fileId) *fileId = fromWire(id);
  });
}

VdbError VdbGateway::validateSubmission(const QVector<VdbUploadItem> &items, const QStringList &receivers,
                                        const QString &relatedSoftwareId) {
  return impl->guarded([&](engine::Transport &transport) {
    transport.validateSubmission(toWireUploads(items), toWireList(receivers), toWire(relatedSoftwareId));
  });
}

VdbError VdbGateway::submit(const QVector<VdbUploadItem> &items, const QStringList &receivers,
                            const QString &relatedSoftwareId, QStringList *logIds) {
  return impl->guarded([&](engine::Transport &transport) {
    const auto logs = transport.submit(toWireUploads(items), toWireList(receivers), toWire(relatedSoftwareId));
    QStringList rows;
    for (const auto &log : logs) rows << fromWire(log);
    if (logIds) *logIds = rows;
  });
}

// ---- VDB V2.8 扩展接口 ----

void VdbGateway::setTicketOverride(const QByteArray &ticket) {
  impl->wireQuery.setTicketOverride(ticket);
  // engine::Transport（vendor/Data_service）当前未提供外部票据覆盖接口；
  // 切换覆盖票据时先清空既有 helper 会话，避免旧凭据继续复用。
  if (impl->transport) impl->transport->clearSession();
}

VdbError VdbGateway::multipartState(const QString &fileName, qint64 totalBytes, qint64 partBytes,
                                    const QString &existingFileId, VdbMultipartState *out) {
  return impl->guardedWire([&](VdbWireQuery &wire) {
    return wire.multipartState(fileName, totalBytes, partBytes, existingFileId, out);
  });
}

VdbError VdbGateway::uploadPart(const QString &fileId, int partNumber, const QString &localPath,
                                qint64 offset, qint64 length, qint64 totalBytes) {
  return impl->guardedWire([&](VdbWireQuery &wire) {
    return wire.uploadPart(fileId, partNumber, localPath, offset, length, totalBytes);
  });
}

VdbError VdbGateway::mergeChunks(const QString &fileId) {
  return impl->guardedWire([&](VdbWireQuery &wire) { return wire.mergeChunks(fileId); });
}

VdbError VdbGateway::generateVdbTicket(const QString &bearerToken, const QString &software,
                                       const QString &softwareVersion, QString *outTicket) {
  return impl->guardedWire([&](VdbWireQuery &wire) {
    return wire.generateVdbTicket(bearerToken, software, softwareVersion, outTicket);
  });
}

VdbError VdbGateway::allPackages(int current, int size, const QString &software, const QString &creator,
                                 QVector<VdbPackage> *out, qint64 *total) {
  return impl->guardedWire([&](VdbWireQuery &wire) {
    return wire.allPackages(current, size, software, creator, out, total);
  });
}

VdbError VdbGateway::synergisticResources(const QString &packageId, int current, int size,
                                          const QString &source, const QString &creator,
                                          QVector<VdbResource> *out, qint64 *total) {
  return impl->guardedWire([&](VdbWireQuery &wire) {
    return wire.synergisticResources(packageId, current, size, source, creator, out, total);
  });
}

VdbError VdbGateway::decryptTicket(const QString &ticket, VdbTicketUser *out) {
  return impl->guardedWire([&](VdbWireQuery &wire) { return wire.decryptTicket(ticket, out); });
}

VdbError VdbGateway::datasetMappings(const QString &scenarioId, const QString &software,
                                     const QString &version, QVector<VdbDatasetMapping> *out) {
  return impl->guardedWire([&](VdbWireQuery &wire) {
    return wire.datasetMappings(scenarioId, software, version, out);
  });
}

VdbError VdbGateway::dataItemMappings(const QStringList &mappingIds, QVector<VdbDataItemMapping> *out) {
  return impl->guardedWire([&](VdbWireQuery &wire) { return wire.dataItemMappings(mappingIds, out); });
}

VdbError VdbGateway::pushResourcesToSoftware(const VdbPushToSoftwareRequest &request, bool *accepted) {
  return impl->guardedWire([&](VdbWireQuery &wire) { return wire.pushResourcesToSoftware(request, accepted); });
}

VdbError VdbGateway::pushResourceStatuses(const QString &pushDataBatchId,
                                          QVector<VdbPushResourceStatus> *out) {
  return impl->guardedWire([&](VdbWireQuery &wire) { return wire.pushResourceStatuses(pushDataBatchId, out); });
}

// ---- 离线能力：静态函数，不碰连接，也不碰 impl ----

QVector<VdbFieldRule> VdbGateway::fields(const QString &typeCode) {
  QVector<VdbFieldRule> result;
  const auto *group = catalogue::vdbDatasetByCode(toWire(typeCode));
  if (!group) return result; // 不认识的数据集：空表，调用方据此关掉入口
  for (const auto &field : catalogue::vdbStandardFields(*group)) {
    // 类型、精度、必填都取合并后的规则：编解码器校验值用的就是它，两边不能各看一张表。
    const auto rule = catalogue::vdbWireFieldRule(field);
    VdbFieldRule row;
    row.wireCode = fromWire(field.code);
    row.valueType = fromWire(rule.valueType);
    row.constraint = fromWire(field.constraint);
    row.decimals = rule.decimals;
    row.required = rule.required();
    result.append(row);
  }
  return result;
}

bool VdbGateway::supportsJson(const QString &typeCode) { return hasStandardProfile(typeCode); }

bool VdbGateway::supportsZmapGrid(const QString &typeCode) {
  const auto *group = catalogue::vdbDatasetByCode(toWire(typeCode));
  return group && group->formats[0] == catalogue::VdbFileFormat::ZmapGrid;
}

paleo::Result<VdbZmapGrid> VdbGateway::decodeZmapGrid(const QString &typeCode, const QString &path) {
  if (!supportsZmapGrid(typeCode)) {
    const auto err = codecError(QStringLiteral("decodeZmapGrid"), typeCode, path,
                                QStringLiteral("VdbNoZmapGridProfile: ") + typeCode);
    return paleo::Result<VdbZmapGrid>::error(err.code(), err.message(), err.context());
  }
  catalogue::VdbZmapGrid wire;
  std::string failure;
  if (!catalogue::parseVdbZmapGridFile(toWire(typeCode), toWire(path), wire, failure)) {
    const auto err = codecError(QStringLiteral("decodeZmapGrid"), typeCode, path, fromWire(failure));
    return paleo::Result<VdbZmapGrid>::error(err.code(), err.message(), err.context());
  }
  VdbZmapGrid out;
  out.typeCode = fromWire(wire.typeCode);
  out.comments.reserve(int(wire.comments.size()));
  for (const auto &c : wire.comments) out.comments.append(fromWire(c));
  out.fileType = fromWire(wire.fileType);
  out.nodesPerLine = wire.nodesPerLine;
  out.fieldWidth = wire.fieldWidth;
  out.nullValue = wire.nullValue;
  out.nullText = fromWire(wire.nullText);
  out.decimalPlaces = wire.decimalPlaces;
  out.startColumn = wire.startColumn;
  out.rowCount = wire.rowCount;
  out.colCount = wire.colCount;
  out.xMin = wire.xMin;
  out.xMax = wire.xMax;
  out.yMin = wire.yMin;
  out.yMax = wire.yMax;
  out.rotationAngle = wire.rotationAngle;
  out.dx = wire.dx;
  out.dy = wire.dy;
  out.values.reserve(int(wire.values.size()));
  for (double v : wire.values) out.values.append(v);
  return paleo::Result<VdbZmapGrid>::ok(std::move(out));
}

paleo::VoidResult VdbGateway::encodeZmapGrid(const QString &typeCode, const VdbZmapGrid &grid,
                                             const QString &path) {
  if (!supportsZmapGrid(typeCode))
    return codecError(QStringLiteral("encodeZmapGrid"), typeCode, path,
                      QStringLiteral("VdbNoZmapGridProfile: ") + typeCode);
  catalogue::VdbZmapGrid wire;
  wire.typeCode = toWire(typeCode);
  for (const auto &c : grid.comments) wire.comments.push_back(toWire(c));
  wire.fileType = toWire(grid.fileType);
  wire.nodesPerLine = grid.nodesPerLine;
  wire.fieldWidth = grid.fieldWidth;
  wire.nullValue = grid.nullValue;
  wire.nullText = toWire(grid.nullText);
  wire.decimalPlaces = grid.decimalPlaces;
  wire.startColumn = grid.startColumn;
  wire.rowCount = grid.rowCount;
  wire.colCount = grid.colCount;
  wire.xMin = grid.xMin;
  wire.xMax = grid.xMax;
  wire.yMin = grid.yMin;
  wire.yMax = grid.yMax;
  wire.rotationAngle = grid.rotationAngle;
  wire.dx = grid.dx;
  wire.dy = grid.dy;
  wire.values.reserve(size_t(grid.values.size()));
  for (double v : grid.values) wire.values.push_back(v);
  std::string failure;
  if (!catalogue::writeVdbZmapGridFile(wire, toWire(path), failure))
    return codecError(QStringLiteral("encodeZmapGrid"), typeCode, path, fromWire(failure));
  return paleo::VoidResult::ok(paleo::Unit{});
}

paleo::VoidResult VdbGateway::decode(const QString &typeCode, const QString &path,
                                     QVector<VdbWireRecord> *records) {
  if (!hasStandardProfile(typeCode))
    return codecError(QStringLiteral("decode"), typeCode, path,
                      QStringLiteral("VdbNoStandardProfile: ") + typeCode);
  catalogue::VdbCodecProfile profile;
  catalogue::vdbStandardCodecProfile(toWire(typeCode), profile);
  catalogue::VdbDecodedFile decoded;
  std::string failure;
  if (!catalogue::decodeVdbFile(profile, catalogue::VdbFileFormat::Json, toWire(path), decoded, failure))
    return codecError(QStringLiteral("decode"), typeCode, path, fromWire(failure));
  QVector<VdbWireRecord> rows;
  rows.reserve(int(decoded.records.size()));
  for (const auto &record : decoded.records) {
    VdbWireRecord row;
    for (const auto &property : record.properties)
      row.set(fromWire(property.wireCode), VdbWireValue::fromJson(fromWire(property.valueJson)));
    rows.append(row);
  }
  // 解析成功才动调用方的数据，和其余调用一个口径。
  if (records) *records = rows;
  return paleo::VoidResult::ok(paleo::Unit{});
}

paleo::VoidResult VdbGateway::encode(const QString &typeCode, const QVector<VdbWireRecord> &records,
                                     const QString &path) {
  if (!hasStandardProfile(typeCode))
    return codecError(QStringLiteral("encode"), typeCode, path,
                      QStringLiteral("VdbNoStandardProfile: ") + typeCode);
  catalogue::VdbCodecProfile profile;
  catalogue::vdbStandardCodecProfile(toWire(typeCode), profile);
  const auto *group = catalogue::vdbDatasetByCode(toWire(typeCode));
  std::vector<catalogue::VdbRecord> wire;
  for (const auto &record : records) {
    catalogue::VdbRecord row;
    for (const auto &field : record.fields) {
      // 字段编码对目录要精确匹配。projectRow 取自目录；编解码器用它核对的是字段归属
      // （对不上报 VdbFieldBinding）。
      const auto *standard = catalogue::vdbStandardFieldByCode(*group, toWire(field.first));
      if (!standard)
        return codecError(QStringLiteral("encode"), typeCode, path,
                          QStringLiteral("VdbUnknownField: ") + field.first);
      row.properties.push_back({standard->projectRow, toWire(field.first), toWire(field.second.toJson())});
    }
    wire.push_back(std::move(row));
  }
  std::string failure;
  if (!catalogue::writeVdbJsonFile(profile, wire, toWire(path), failure))
    return codecError(QStringLiteral("encode"), typeCode, path, fromWire(failure));
  return paleo::VoidResult::ok(paleo::Unit{});
}

} // namespace paleo::vdb
