// 层：数据
#include "vdbwirequery.h"

#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QHttpMultiPart>
#include <QHttpPart>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QThread>
#include <QUrlQuery>

#include <algorithm>
#include <limits>
#include <set>

namespace paleo::vdb {
namespace {

VdbError makeV28Error(VdbErrorKind kind, const QString &message, int httpStatus = 0) {
  return {kind, message, httpStatus};
}

bool readOptString(const QJsonObject &obj, const char *name, QString *out, VdbError *err) {
  const auto value = obj.value(QLatin1String(name));
  if (value.isUndefined() || value.isNull()) {
    out->clear();
    return true;
  }
  if (!value.isString()) {
    if (err) *err = makeV28Error(VdbErrorKind::Contract, QString::fromLatin1(name));
    return false;
  }
  *out = value.toString();
  return true;
}

bool readReqString(const QJsonObject &obj, const char *name, QString *out, VdbError *err) {
  if (!readOptString(obj, name, out, err)) return false;
  if (out->isEmpty()) {
    if (err) *err = makeV28Error(VdbErrorKind::Contract, QString::fromLatin1(name));
    return false;
  }
  return true;
}

bool readNonNegInt(const QJsonValue &v, const char *name, qint64 *out, VdbError *err) {
  if (!v.isDouble() || v.toInteger(-1) < 0) {
    if (err) *err = makeV28Error(VdbErrorKind::Contract, QString::fromLatin1(name));
    return false;
  }
  *out = v.toInteger();
  return true;
}

void addNonEmptyQuery(QUrlQuery &q, const char *key, const QString &val) {
  if (!val.isEmpty()) q.addQueryItem(QLatin1String(key), val);
}

bool readFlexString(const QJsonObject &obj, const char *name, QString *out, VdbError *err) {
  const auto v = obj.value(QLatin1String(name));
  if (v.isUndefined() || v.isNull()) {
    out->clear();
    return true;
  }
  if (v.isString()) {
    *out = v.toString();
    return true;
  }
  if (v.isDouble()) {
    *out = QString::number(v.toInteger());
    return true;
  }
  if (err) *err = makeV28Error(VdbErrorKind::Contract, QString::fromLatin1(name));
  return false;
}

QString sanitizeMultipartFilename(const QString &name) {
  QString out;
  out.reserve(name.size());
  for (const QChar ch : name) {
    const ushort code = ch.unicode();
    if (code < 0x20 || code == 0x7F) continue;
    if (ch == QLatin1Char('"') || ch == QLatin1Char('\\')) out.append(QLatin1Char('\\'));
    out.append(ch);
  }
  return out.isEmpty() ? QStringLiteral("upload") : out;
}

bool isValidMultipartFileName(const QString &name) {
  if (name.isEmpty() || name == QLatin1String(".") || name == QLatin1String(".."))
    return false;
  for (const QChar ch : name) {
    const ushort code = ch.unicode();
    if (code < 0x20 || code == 0x7F || ch == QLatin1Char('/') || ch == QLatin1Char('\\') ||
        ch == QLatin1Char('"'))
      return false;
  }
  return true;
}

} // namespace

VdbError VdbWireQuery::postMultipart(const QByteArray &path, QHttpMultiPart *parts, QJsonValue *data) {
  QNetworkAccessManager *network = ensureNetwork();
  if (!network || network->thread() != QThread::currentThread()) {
    delete parts;
    return makeV28Error(VdbErrorKind::InvalidInput, QStringLiteral("Transport called from a different thread"));
  }
  const QByteArray ticket = activeTicket();
  if (ticket.isEmpty()) {
    delete parts;
    return makeV28Error(VdbErrorKind::Authentication, QStringLiteral("VDB session requires authentication"));
  }
  const QUrl url = QUrl::fromEncoded(m_base.toEncoded() + path, QUrl::StrictMode);
  QNetworkRequest req(url);
  req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
  req.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
  req.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
  req.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
  req.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
  req.setTransferTimeout(m_settings.inactivityTimeoutMs);
  req.setRawHeader("Accept-Encoding", "identity");
  if (url.scheme() == QLatin1String("https")) req.setSslConfiguration(m_tls);
  req.setRawHeader("Ticket", ticket);
  QNetworkReply *reply = network->post(req, parts);
  parts->setParent(reply);
  return decodeEnvelope(reply, false, data);
}

// V2.8 §4.14.1 POST /exchange/getMultipartlargefile
VdbError VdbWireQuery::multipartState(const QString &fileName, qint64 totalBytes, qint64 partBytes,
                                      const QString &existingFileId, VdbMultipartState *out) {
  if (fileName.trimmed().isEmpty() || !isValidMultipartFileName(fileName) || totalBytes <= 0 ||
      partBytes <= 0)
    return makeV28Error(VdbErrorKind::InvalidInput, QStringLiteral("Invalid multipart upload parameters"));
  const QString resumeFileId = existingFileId.trimmed();
  return guarded([&] {
    QJsonObject body{
        {QStringLiteral("fileName"), fileName},
        {QStringLiteral("totalSize"), totalBytes},
        {QStringLiteral("partSize"), partBytes},
    };
    if (!resumeFileId.isEmpty())
      body.insert(QStringLiteral("fileId"), resumeFileId);
    QJsonValue data;
    VdbError err = post("/exchange/getMultipartlargefile", body, &data);
    if (err.has()) return err;
    if (data.isNull() || data.isUndefined())
      return makeV28Error(VdbErrorKind::RemoteFailure,
                          QStringLiteral("Multipart init returned empty data (platform file service unavailable)"), 200);
    if (!data.isObject())
      return makeV28Error(VdbErrorKind::Contract, QStringLiteral("Expected multipart state object"));
    const QJsonObject obj = data.toObject();
    VdbMultipartState state;
    if (!readFlexString(obj, "id", &state.fileId, &err) || state.fileId.isEmpty())
      return err.has() ? err : makeV28Error(VdbErrorKind::Contract, QStringLiteral("Missing multipart fileId"));
    if (!resumeFileId.isEmpty() && state.fileId != resumeFileId)
      return makeV28Error(VdbErrorKind::Contract, QStringLiteral("Mismatched multipart resume task"));
    const QJsonValue mergeVal = obj.value(QLatin1String("isMerge"));
    if (!mergeVal.isBool())
      return makeV28Error(VdbErrorKind::Contract, QStringLiteral("Invalid multipart isMerge"));
    state.isMerge = mergeVal.toBool();
    const qint64 partCount = 1 + (totalBytes - 1) / partBytes;
    const QJsonValue partsVal = obj.value(QLatin1String("parts"));
    if (!partsVal.isUndefined() && !partsVal.isNull()) {
      if (!partsVal.isArray())
        return makeV28Error(VdbErrorKind::Contract, QStringLiteral("Invalid multipart parts array"));
      std::set<int> seenParts;
      for (const auto &entry : partsVal.toArray()) {
        if (!entry.isObject())
          return makeV28Error(VdbErrorKind::Contract, QStringLiteral("Invalid multipart part row"));
        const QJsonObject po = entry.toObject();
        qint64 partNo = 0;
        if (!readNonNegInt(po.value(QLatin1String("partNumber")), "partNumber", &partNo, &err) ||
            partNo <= 0 || partNo > std::numeric_limits<int>::max() || partNo > partCount ||
            !seenParts.insert(int(partNo)).second)
          return err.has() ? err : makeV28Error(VdbErrorKind::Contract, QStringLiteral("Invalid partNumber"));
        const QJsonValue up = po.value(QLatin1String("uploaded"));
        if (!up.isBool())
          return makeV28Error(VdbErrorKind::Contract, QStringLiteral("Invalid multipart uploaded flag"));
        state.parts.append({int(partNo), up.toBool()});
      }
      std::sort(state.parts.begin(), state.parts.end(),
                [](const VdbMultipartPart &a, const VdbMultipartPart &b) { return a.partNumber < b.partNumber; });
    }
    if (out) *out = std::move(state);
    return VdbError{};
  });
}

namespace {
// 流式分片读取设备：避免将 20–200 MiB 大分片整块读入内存（支持 >4 GB 地震体低内存分片上传）。
class FileSliceDevice final : public QIODevice {
public:
  FileSliceDevice(const QString &path, qint64 offset, qint64 length, qint64 totalBytes,
                  QObject *parent = nullptr)
      : QIODevice(parent), m_file(path), m_offset(offset), m_length(length),
        m_totalBytes(totalBytes) {}
  bool openSlice() {
    if (!m_file.open(QIODevice::ReadOnly)) return false;
    if (m_totalBytes >= 0 && m_file.size() != m_totalBytes) return false;
    if (m_offset < 0 || m_length < 0 || m_offset > m_file.size() || m_length > m_file.size() - m_offset)
      return false;
    if (!m_file.seek(m_offset)) return false;
    m_pos = 0;
    return QIODevice::open(QIODevice::ReadOnly);
  }
  bool isSequential() const override { return false; }
  qint64 size() const override { return m_length; }
  qint64 pos() const override { return m_pos; }
  bool seek(qint64 pos) override {
    if (pos < 0 || pos > m_length) return false;
    if (!m_file.seek(m_offset + pos)) return false;
    m_pos = pos;
    return QIODevice::seek(pos);
  }
protected:
  qint64 readData(char *data, qint64 maxlen) override {
    const qint64 remaining = m_length - m_pos;
    if (remaining <= 0) return 0;
    const qint64 got = m_file.read(data, qMin(maxlen, remaining));
    if (got > 0) m_pos += got;
    return got;
  }
  qint64 writeData(const char *, qint64) override { return -1; }
private:
  QFile m_file;
  qint64 m_offset = 0;
  qint64 m_length = 0;
  qint64 m_totalBytes = -1;
  qint64 m_pos = 0;
};
} // namespace

// V2.8 §4.14.2 POST /exchange/multipartUploadlargefile
VdbError VdbWireQuery::uploadPart(const QString &fileId, int partNumber, const QString &localPath,
                                  qint64 offset, qint64 length, qint64 totalBytes) {
  if (fileId.trimmed().isEmpty() || partNumber <= 0 || localPath.isEmpty() || offset < 0 || length <= 0)
    return makeV28Error(VdbErrorKind::InvalidInput, QStringLiteral("Invalid multipart chunk parameters"));
  return guarded([&] {
    auto *multi = new QHttpMultiPart(QHttpMultiPart::FormDataType);
    auto *slice = new FileSliceDevice(localPath, offset, length, totalBytes, multi);
    if (!slice->openSlice()) {
      delete multi;
      return makeV28Error(VdbErrorKind::LocalFile, QStringLiteral("Unable to open local file slice for chunk upload"));
    }
    QHttpPart fileIdPart;
    fileIdPart.setHeader(QNetworkRequest::ContentDispositionHeader,
                         QStringLiteral("form-data; name=\"fileId\""));
    fileIdPart.setBody(fileId.trimmed().toUtf8());
    multi->append(fileIdPart);

    QHttpPart partNoPart;
    partNoPart.setHeader(QNetworkRequest::ContentDispositionHeader,
                         QStringLiteral("form-data; name=\"partNumber\""));
    partNoPart.setBody(QByteArray::number(partNumber));
    multi->append(partNoPart);

    QHttpPart dataPart;
    dataPart.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/octet-stream"));
    const QString safeName = sanitizeMultipartFilename(QFileInfo(localPath).fileName());
    dataPart.setHeader(QNetworkRequest::ContentDispositionHeader,
                       QStringLiteral("form-data; name=\"partData\"; filename=\"%1.part%2\"")
                           .arg(safeName, QString::number(partNumber)));
    dataPart.setBodyDevice(slice);
    multi->append(dataPart);

    QJsonValue data;
    return postMultipart("/exchange/multipartUploadlargefile", multi, &data);
  });
}

// V2.8 §4.14.3 POST /exchange/mergeChunkedfiles
VdbError VdbWireQuery::mergeChunks(const QString &fileId) {
  if (fileId.trimmed().isEmpty())
    return makeV28Error(VdbErrorKind::InvalidInput, QStringLiteral("Missing multipart fileId"));
  return guarded([&] {
    QJsonValue data;
    return post("/exchange/mergeChunkedfiles", QJsonObject{{QStringLiteral("fileId"), fileId.trimmed()}}, &data);
  });
}

// V2.8 §4.16 GET /user/generateVDBTicket（使用协同平台 Bearer Token）
VdbError VdbWireQuery::generateVdbTicket(const QString &bearerToken, const QString &software,
                                         const QString &softwareVersion, QString *outTicket) {
  const QByteArray trimmedToken = bearerToken.trimmed().toUtf8();
  if (trimmedToken.isEmpty() || software.trimmed().isEmpty() || softwareVersion.trimmed().isEmpty())
    return makeV28Error(VdbErrorKind::InvalidInput, QStringLiteral("Missing bearer token or software identity"));
  if (!isValidHeaderToken(trimmedToken))
    return makeV28Error(VdbErrorKind::InvalidInput, QStringLiteral("Invalid bearer token"));
  const VdbError cfgErr = rebuild();
  if (cfgErr.has()) return cfgErr;
  QUrlQuery query;
  addNonEmptyQuery(query, "software", software.trimmed());
  addNonEmptyQuery(query, "softwareVersion", softwareVersion.trimmed());
  const QByteArray auth = "Bearer " + trimmedToken;
  QJsonValue data;
  const VdbError err = getWithAuth("/user/generateVDBTicket", query, "Authorization", auth, &data);
  if (err.has()) return err;
  if (!data.isString() || data.toString().isEmpty())
    return makeV28Error(VdbErrorKind::Contract, QStringLiteral("Expected generated VDB ticket string"));
  if (outTicket) *outTicket = data.toString();
  return {};
}

// V2.8 §4.17 GET /exchange/searchAllPackageList
VdbError VdbWireQuery::allPackages(int current, int size, const QString &software, const QString &creator,
                                   QVector<VdbPackage> *out, qint64 *total) {
  if (current <= 0 || size <= 0)
    return makeV28Error(VdbErrorKind::InvalidInput, QStringLiteral("Invalid pagination"));
  return guarded([&] {
    QUrlQuery query;
    addNonEmptyQuery(query, "current", QString::number(current));
    addNonEmptyQuery(query, "size", QString::number(size));
    addNonEmptyQuery(query, "software", software);
    addNonEmptyQuery(query, "creator", creator);
    QJsonValue data;
    VdbError err = get("/exchange/searchAllPackageList", query, &data);
    if (err.has()) return err;
    return parsePackagePage(data, current, size, out, total);
  });
}

// V2.8 §4.18 GET /exchange/getResourceListBySynergistic
VdbError VdbWireQuery::synergisticResources(const QString &packageId, int current, int size,
                                            const QString &source, const QString &creator,
                                            QVector<VdbResource> *out, qint64 *total) {
  if (current <= 0 || size <= 0)
    return makeV28Error(VdbErrorKind::InvalidInput, QStringLiteral("Invalid pagination"));
  return guarded([&] {
    QUrlQuery query;
    addNonEmptyQuery(query, "packageId", packageId);
    addNonEmptyQuery(query, "current", QString::number(current));
    addNonEmptyQuery(query, "size", QString::number(size));
    addNonEmptyQuery(query, "source", source);
    addNonEmptyQuery(query, "creator", creator);
    QJsonValue data;
    VdbError err = get("/exchange/getResourceListBySynergistic", query, &data);
    if (err.has()) return err;
    if (!data.isObject())
      return makeV28Error(VdbErrorKind::Contract, QStringLiteral("Expected paged data"));
    const QJsonObject pageObj = data.toObject();
    qint64 resCurrent = 0, resTotal = 0;
    if (!readNonNegInt(pageObj.value(QLatin1String("current")), "Invalid current page", &resCurrent, &err) ||
        !readNonNegInt(pageObj.value(QLatin1String("total")), "Invalid page total", &resTotal, &err))
      return err;
    if (resCurrent != current)
      return makeV28Error(VdbErrorKind::Contract, QStringLiteral("Server returned another page"));
    if (!pageObj.value(QLatin1String("records")).isArray())
      return makeV28Error(VdbErrorKind::Contract, QStringLiteral("Invalid page records"));
    const QJsonArray records = pageObj.value(QLatin1String("records")).toArray();
    if (records.size() > size)
      return makeV28Error(VdbErrorKind::Contract, QStringLiteral("Server exceeded requested page size"));
    QVector<VdbResource> rows;
    rows.reserve(records.size());
    for (const auto &entry : records) {
      if (!entry.isObject())
        return makeV28Error(VdbErrorKind::Contract, QStringLiteral("Invalid page row"));
      const QJsonObject ro = entry.toObject();
      VdbResource res;
      if (!readOptString(ro, "id", &res.resourceId, &err)) return err;
      if (res.resourceId.isEmpty() && !readReqString(ro, "resourceId", &res.resourceId, &err)) return err;
      if (!readOptString(ro, "typeId", &res.typeId, &err) ||
          !readOptString(ro, "typeCode", &res.typeCode, &err) ||
          !readOptString(ro, "typeName", &res.typeName, &err) ||
          !readOptString(ro, "dataType", &res.dataType, &err) ||
          !readOptString(ro, "resourceName", &res.resourceName, &err) ||
          !readOptString(ro, "bo", &res.bo, &err) ||
          !readOptString(ro, "bot", &res.bot, &err) ||
          !readOptString(ro, "crs", &res.crs, &err) ||
          !readOptString(ro, "workArea", &res.workArea, &err) ||
          !readOptString(ro, "source", &res.source, &err) ||
          !readOptString(ro, "creator", &res.creator, &err) ||
          !readOptString(ro, "vdbFileId", &res.vdbFileId, &err) ||
          !readOptString(ro, "epObject", &res.epObject, &err) ||
          !readOptString(ro, "epObjectType", &res.epObjectType, &err))
        return err;
      // 规范表用 updateDate，示例用 createTime，两者兼容。
      if (!readOptString(ro, "createTime", &res.createTime, &err)) return err;
      if (res.createTime.isEmpty() && !readOptString(ro, "updateDate", &res.createTime, &err)) return err;
      if (res.epObject.isEmpty()) res.epObject = res.bo;
      if (res.epObjectType.isEmpty()) res.epObjectType = res.bot;
      rows.append(std::move(res));
    }
    if (total) *total = resTotal;
    if (out) *out = std::move(rows);
    return VdbError{};
  });
}

// V2.8 §4.20 POST http://127.0.0.1:<helperPort>/decryptTicket
VdbError VdbWireQuery::decryptTicket(const QString &ticket, VdbTicketUser *out) {
  const VdbError cfgErr = rebuild();
  if (cfgErr.has()) return cfgErr;
  QString token = ticket;
  if (token.isEmpty()) {
    if (m_ticketOverrideInvalid)
      return makeV28Error(VdbErrorKind::InvalidInput, QStringLiteral("Invalid VDB ticket override"));
    token = QString::fromUtf8(activeTicket());
    if (token.isEmpty()) {
      const VdbError authErr = authenticate();
      if (authErr.has()) return authErr;
      token = QString::fromUtf8(activeTicket());
    }
  }
  if (token.isEmpty())
    return makeV28Error(VdbErrorKind::Authentication, QStringLiteral("Missing VDB ticket to decrypt"));
  QJsonValue data;
  const VdbError err = postHelper("/decryptTicket", QJsonObject{{QStringLiteral("ticket"), token}}, &data);
  if (err.has()) return err;
  if (!data.isObject())
    return makeV28Error(VdbErrorKind::Contract, QStringLiteral("Invalid decryptTicket response"));
  const QJsonObject obj = data.toObject();
  VdbTicketUser user;
  VdbError fieldErr;
  if (!readOptString(obj, "software", &user.software, &fieldErr) ||
      !readOptString(obj, "softwareVersion", &user.softwareVersion, &fieldErr) ||
      !readOptString(obj, "loginName", &user.loginName, &fieldErr))
    return fieldErr;
  if (out) *out = std::move(user);
  return {};
}

// V2.8 §4.21 GET /softScenarioMapping/queryDatasetMapping
VdbError VdbWireQuery::datasetMappings(const QString &scenarioId, const QString &software,
                                       const QString &version, QVector<VdbDatasetMapping> *out) {
  if (scenarioId.trimmed().isEmpty() || software.trimmed().isEmpty() || version.trimmed().isEmpty())
    return makeV28Error(VdbErrorKind::InvalidInput, QStringLiteral("Missing scenarioId, software, or version"));
  return guarded([&] {
    QUrlQuery query;
    addNonEmptyQuery(query, "scenarioId", scenarioId.trimmed());
    addNonEmptyQuery(query, "software", software.trimmed());
    addNonEmptyQuery(query, "version", version.trimmed());
    QJsonValue data;
    VdbError err = get("/softScenarioMapping/queryDatasetMapping", query, &data);
    if (err.has()) return err;
    if (!data.isArray())
      return makeV28Error(VdbErrorKind::Contract, QStringLiteral("Expected dataset mapping array"));
    QVector<VdbDatasetMapping> rows;
    for (const auto &entry : data.toArray()) {
      if (!entry.isObject())
        return makeV28Error(VdbErrorKind::Contract, QStringLiteral("Invalid dataset mapping row"));
      const QJsonObject o = entry.toObject();
      VdbDatasetMapping m;
      if (!readOptString(o, "id", &m.id, &err) ||
          !readOptString(o, "scenarioId", &m.scenarioId, &err) ||
          !readOptString(o, "scenarioName", &m.scenarioName, &err) ||
          !readOptString(o, "platformDatasetId", &m.platformDatasetId, &err) ||
          !readOptString(o, "platformDatasetCode", &m.platformDatasetCode, &err) ||
          !readOptString(o, "platformDatasetName", &m.platformDatasetName, &err) ||
          !readOptString(o, "vdbDatasetId", &m.vdbDatasetId, &err) ||
          !readOptString(o, "vdbDatasetCode", &m.vdbDatasetCode, &err) ||
          !readOptString(o, "vdbDatasetName", &m.vdbDatasetName, &err) ||
          !readFlexString(o, "datasetType", &m.datasetType, &err) ||
          !readOptString(o, "desc", &m.desc, &err))
        return err;
      rows.append(std::move(m));
    }
    if (out) *out = std::move(rows);
    return VdbError{};
  });
}

// V2.8 §4.22 POST /softScenarioMapping/queryDataItems（实测请求体必须为 JSON 字符串数组）
VdbError VdbWireQuery::dataItemMappings(const QStringList &mappingIds, QVector<VdbDataItemMapping> *out) {
  QJsonArray body;
  for (const QString &id : mappingIds) {
    if (!id.trimmed().isEmpty()) body.append(id.trimmed());
  }
  if (body.isEmpty())
    return makeV28Error(VdbErrorKind::InvalidInput, QStringLiteral("Missing mappingIds"));
  return guarded([&] {
    QJsonValue data;
    VdbError err = post("/softScenarioMapping/queryDataItems", body, &data);
    if (err.has()) return err;
    if (!data.isArray())
      return makeV28Error(VdbErrorKind::Contract, QStringLiteral("Expected data item mapping array"));
    QVector<VdbDataItemMapping> rows;
    for (const auto &entry : data.toArray()) {
      if (!entry.isObject())
        return makeV28Error(VdbErrorKind::Contract, QStringLiteral("Invalid data item mapping row"));
      const QJsonObject o = entry.toObject();
      VdbDataItemMapping m;
      if (!readOptString(o, "id", &m.id, &err)) return err;
      if (m.id.isEmpty() && !readOptString(o, "Id", &m.id, &err)) return err;
      if (!readOptString(o, "datasetMappingId", &m.datasetMappingId, &err) ||
          !readOptString(o, "platformDataitemCode", &m.platformDataitemCode, &err) ||
          !readOptString(o, "platformDataitemName", &m.platformDataitemName, &err) ||
          !readOptString(o, "vdbDataitemCode", &m.vdbDataitemCode, &err) ||
          !readOptString(o, "vdbDataitemName", &m.vdbDataitemName, &err) ||
          !readFlexString(o, "desc", &m.desc, &err))
        return err;
      rows.append(std::move(m));
    }
    if (out) *out = std::move(rows);
    return VdbError{};
  });
}

// V2.8 §4.23 POST /exchangeResource/oioToSoftware
VdbError VdbWireQuery::pushResourcesToSoftware(const VdbPushToSoftwareRequest &request, bool *accepted) {
  if (request.scenarioId.trimmed().isEmpty() || request.dtoList.isEmpty())
    return makeV28Error(VdbErrorKind::InvalidInput, QStringLiteral("Missing scenarioId or dtoList"));
  return guarded([&] {
    QJsonArray sources;
    for (const QString &s : request.dataSource) sources.append(s);
    QJsonArray dtos;
    for (const VdbPushResourceItem &item : request.dtoList) {
      if (item.id.trimmed().isEmpty() || item.typeId.trimmed().isEmpty())
        return makeV28Error(VdbErrorKind::InvalidInput, QStringLiteral("Push item missing id or typeId"));
      QJsonObject row{
          {QStringLiteral("id"), item.id.trimmed()},
          {QStringLiteral("typeId"), item.typeId.trimmed()},
      };
      if (!item.crs.trimmed().isEmpty()) row.insert(QStringLiteral("crs"), item.crs.trimmed());
      if (!item.inputFormat.trimmed().isEmpty())
        row.insert(QStringLiteral("inputFormat"), item.inputFormat.trimmed());
      dtos.append(row);
    }
    QJsonObject body{
        {QStringLiteral("dataSource"), sources},
        {QStringLiteral("dtoList"), dtos},
        {QStringLiteral("scenarioId"), request.scenarioId.trimmed()},
        {QStringLiteral("localMapping"), request.localMapping},
    };
    if (!request.projectId.trimmed().isEmpty())
      body.insert(QStringLiteral("projectId"), request.projectId.trimmed());
    if (!request.software.trimmed().isEmpty())
      body.insert(QStringLiteral("software"), request.software.trimmed());
    if (!request.receivers.isEmpty()) {
      QJsonArray recs;
      for (const QString &r : request.receivers) recs.append(r);
      body.insert(QStringLiteral("receivers"), recs);
    }
    QJsonValue data;
    VdbError err = post("/exchangeResource/oioToSoftware", body, &data);
    if (err.has()) return err;
    if (accepted) *accepted = data.isBool() ? data.toBool() : true;
    return VdbError{};
  });
}

// V2.8 §4.24 POST /pushDataMsg/resourceList?pushDataBachId=...（保留服务端实际参数拼写 pushDataBachId）
VdbError VdbWireQuery::pushResourceStatuses(const QString &pushDataBatchId,
                                            QVector<VdbPushResourceStatus> *out) {
  if (pushDataBatchId.trimmed().isEmpty())
    return makeV28Error(VdbErrorKind::InvalidInput, QStringLiteral("Missing pushDataBatchId"));
  return guarded([&] {
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("pushDataBachId"), pushDataBatchId.trimmed());
    QJsonValue data;
    VdbError err = postWithQuery("/pushDataMsg/resourceList", query, QJsonValue::Undefined, &data);
    if (err.has()) return err;
    if (!data.isArray())
      return makeV28Error(VdbErrorKind::Contract, QStringLiteral("Expected push resource status array"));
    QVector<VdbPushResourceStatus> rows;
    for (const auto &entry : data.toArray()) {
      if (!entry.isObject())
        return makeV28Error(VdbErrorKind::Contract, QStringLiteral("Invalid push status row"));
      const QJsonObject o = entry.toObject();
      VdbPushResourceStatus st;
      if (!readOptString(o, "id", &st.id, &err) ||
          !readOptString(o, "pushDataId", &st.pushDataId, &err) ||
          !readOptString(o, "resourceId", &st.resourceId, &err) ||
          !readOptString(o, "typeId", &st.typeId, &err) ||
          !readOptString(o, "typeName", &st.typeName, &err) ||
          !readOptString(o, "bo", &st.bo, &err) ||
          !readOptString(o, "bot", &st.bot, &err) ||
          !readOptString(o, "status", &st.status, &err) ||
          !readOptString(o, "createBy", &st.createBy, &err) ||
          !readOptString(o, "createDate", &st.createDate, &err) ||
          !readOptString(o, "errorDetail", &st.errorDetail, &err))
        return err;
      rows.append(std::move(st));
    }
    if (out) *out = std::move(rows);
    return VdbError{};
  });
}

} // namespace paleo::vdb
