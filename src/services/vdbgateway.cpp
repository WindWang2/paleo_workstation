// 层：数据
#include "vdbgateway.h"

#include <QDir>
#include <QFileInfo>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "paleo_data/vdb_codec.h"
#include "paleo_data/vdb_field_catalog.h"
#include "paleo_data/vdb_transport.h"
#include "vdbsettings.h"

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
                     QString::number(int(settings.developmentHttp)), QString::number(settings.inactivityTimeoutMs),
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
  for (const auto &item : items) rows.append({fromWire(item.id), fromWire(item.code), fromWire(item.name)});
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

VdbError offlineError(const QString &text) {
  // 编解码器的 message 已经以稳定规则代号开头；实现内部按前缀归 kind，
  // 消费方不再反解 message。输入形状、预算、文件 IO 与其余转换失败分开。
  VdbErrorKind kind = VdbErrorKind::Conversion;
  if (text.startsWith(QStringLiteral("VdbNoStandardProfile")) ||
      text.startsWith(QStringLiteral("VdbUnknownField")))
    kind = VdbErrorKind::InvalidInput;
  else if (text.startsWith(QStringLiteral("VdbJsonSize")) ||
           text.startsWith(QStringLiteral("VdbRecordBudget")))
    kind = VdbErrorKind::Limit;
  else if (text.startsWith(QStringLiteral("VdbFileUnreadable")) ||
           text.startsWith(QStringLiteral("VdbFileChangedOrUnreadable")) ||
           text.startsWith(QStringLiteral("VdbOutputPublishFailed")) ||
           text.startsWith(QStringLiteral("VdbOutputUnavailable")) ||
           text.startsWith(QStringLiteral("VdbOutputWriteFailed")))
    kind = VdbErrorKind::LocalFile;
  return {kind, text, 0};
}
} // namespace

struct VdbGateway::Impl {
  VdbConnectionSettings settings;
  QString transportKey; // 现有连接按哪份连接设置建的（connectionKey）；和当前设置不一致就重建
  std::unique_ptr<engine::Transport> transport;
  std::function<bool()> cancelled;
  bool cancelStale = false; // 连接上的取消回调还没跟上 cancelled
  bool busy = false;        // 有一次调用正在进行

  // 每次调用开头把连接对齐到当前设置：调用进行中改掉的东西到这里才生效（约定见 vdbgateway.h）。
  // 失败不抛异常，原因直接返回；下次调用会重新校验、重建。
  VdbError rebuild() {
    if (transport) {
      if (transportKey != connectionKey(settings)) transport.reset();
      else if (cancelStale) {
        transport->setCancelCheck(cancelled);
        cancelStale = false;
      }
    }
    if (transport) return {};
    if (const auto invalid = validateVdbConnectionSettings(settings); invalid.has()) return invalid;
    try {
      auto fresh = std::make_unique<engine::Transport>(wireSettings(settings));
      fresh->setCancelCheck(cancelled);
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
  else if (impl->transport) impl->transport->setCancelCheck(cancelled);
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
  return impl->guarded([&](engine::Transport &transport) {
    const auto page = transport.workAreas(current, size);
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
  return impl->guarded([&](engine::Transport &transport) {
    const auto page = transport.projects(current, size, toWire(name), {});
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
  return impl->guarded([&](engine::Transport &transport) {
    const auto page = transport.packages(current, size, toWire(software));
    if (total) *total = page.total;
    QVector<VdbChoice> rows;
    rows.reserve(int(page.records.size()));
    for (const auto &record : page.records)
      rows.append({fromWire(record.id), QString(), fromWire(record.name)});
    if (out) *out = rows;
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

VdbError VdbGateway::objects(const QString &bot, int current, int size, const QString &projectId,
                             QVector<VdbChoice> *out, qint64 *total) {
  return impl->guarded([&](engine::Transport &transport) {
    const auto page = transport.objects(toWire(bot), current, size, toWire(projectId), {});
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
    const auto listed = transport.crs(byCode, current, size, toWire(keyword));
    QVector<VdbCrs> rows;
    rows.reserve(int(listed.size()));
    for (const auto &item : listed) rows.append({fromWire(item.code), fromWire(item.description), fromWire(item.wkt)});
    if (out) *out = rows;
  });
}

VdbError VdbGateway::datasets(bool upload, const QString &packageId, QVector<VdbDataset> *out) {
  return impl->guarded([&](engine::Transport &transport) {
    const auto listed = transport.datasets(upload, toWire(packageId), {});
    QVector<VdbDataset> rows;
    for (const auto &dataset : listed) {
      // 一个数据集可以带多个 bot 的元数据：每个 bot 一行；没有元数据的给一行空字段。
      if (dataset.metadata.empty()) {
        rows.append({fromWire(dataset.typeId), fromWire(dataset.typeCode), fromWire(dataset.typeName), QString(), {}});
        continue;
      }
      for (const auto &metadata : dataset.metadata) {
        VdbDataset row;
        row.typeId = fromWire(dataset.typeId);
        row.typeCode = fromWire(dataset.typeCode);
        row.typeName = fromWire(dataset.typeName);
        row.bot = fromWire(metadata.bot);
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
  return impl->guarded([&](engine::Transport &transport) {
    engine::ResourceQuery wire;
    wire.bot = toWire(query.bot);
    wire.projectId = toWire(query.projectId);
    wire.packageId = toWire(query.packageId);
    wire.source = toWire(query.source);
    wire.bos = toWireList(query.bos);
    wire.resourceName = toWire(query.resourceName);
    wire.typeIds = toWireList(query.typeIds);
    wire.current = query.current;
    wire.size = query.size;
    const auto page = transport.resources(wire);
    if (total) *total = page.total;
    QVector<VdbResource> rows;
    rows.reserve(int(page.records.size()));
    for (const auto &record : page.records)
      rows.append({fromWire(record.resourceId), fromWire(record.typeId), fromWire(record.typeCode),
                   fromWire(record.dataType), fromWire(record.resourceName), fromWire(record.bo),
                   fromWire(record.bot), fromWire(record.crs)});
    if (out) *out = rows;
  });
}

VdbError VdbGateway::requestDownload(const QString &bot, const QString &typeId, const QStringList &resourceIds,
                                     QVector<VdbDownloadLog> *out) {
  return impl->guarded([&](engine::Transport &transport) {
    // 引擎按 DownloadItem 收（resourceId 必填，bo / bot / resourceName 可省）；这里只给 resourceId，
    // 目标软件在请求顶层的 bot 里。引擎自带的契约测试也是这么调的。
    std::vector<engine::DownloadItem> items;
    for (const auto &id : resourceIds) items.push_back({toWire(id), {}, {}, {}});
    const auto logs = transport.requestDownload(toWire(bot), toWire(typeId), items);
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

VdbError VdbGateway::decode(const QString &typeCode, const QString &path, QVector<VdbWireRecord> *records) {
  if (!hasStandardProfile(typeCode))
    return offlineError(QStringLiteral("VdbNoStandardProfile: ") + typeCode);
  catalogue::VdbCodecProfile profile;
  catalogue::vdbStandardCodecProfile(toWire(typeCode), profile);
  catalogue::VdbDecodedFile decoded;
  std::string failure;
  if (!catalogue::decodeVdbFile(profile, catalogue::VdbFileFormat::Json, toWire(path), decoded, failure))
    return offlineError(fromWire(failure));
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
  return {};
}

VdbError VdbGateway::encode(const QString &typeCode, const QVector<VdbWireRecord> &records, const QString &path) {
  if (!hasStandardProfile(typeCode))
    return offlineError(QStringLiteral("VdbNoStandardProfile: ") + typeCode);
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
      if (!standard) return offlineError(QStringLiteral("VdbUnknownField: ") + field.first);
      row.properties.push_back({standard->projectRow, toWire(field.first), toWire(field.second.toJson())});
    }
    wire.push_back(std::move(row));
  }
  std::string failure;
  if (!catalogue::writeVdbJsonFile(profile, wire, toWire(path), failure))
    return offlineError(fromWire(failure));
  return {};
}

} // namespace paleo::vdb
