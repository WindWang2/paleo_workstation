// 层：数据
#include "vdbwirequery.h"

#include "vdbsettings.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QFile>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSet>
#include <QSslError>
#include <QSslSocket>
#include <QThread>
#include <QTimer>
#include <QUrlQuery>

#include <algorithm>
#include <memory>
#include <optional>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincrypt.h>
#endif

namespace paleo::vdb {
namespace {

constexpr qint64 kMaxControlBytes = 8LL * 1024 * 1024;
constexpr int kCancelPollMs = 100;

VdbError makeError(VdbErrorKind kind, const QString &message, int httpStatus = 0) {
  return {kind, message, httpStatus};
}

QString connKey(const VdbConnectionSettings &s) {
  return QStringList{s.software, s.softwareVersion, s.baseUrl, s.trustAnchorFile,
                     s.intermediateCaFile, QString::number(s.helperPort),
                     QString::number(int(s.developmentHttp)), QString::number(int(s.allowTestHttp)),
                     QString::number(s.inactivityTimeoutMs),
                     QString::number(s.maxDownloadBytes)}
      .join(QChar(0x1f));
}

bool checkedBaseUrl(const QString &raw, QUrl *out, QString *error) {
  const QUrl url(raw.trimmed(), QUrl::StrictMode);
  if (!url.isValid() || url.isRelative() || url.host().isEmpty() ||
      (url.scheme() != QLatin1String("https") && url.scheme() != QLatin1String("http")) ||
      url.authority().contains(QLatin1Char('@')) || url.hasQuery() || url.hasFragment()) {
    if (error) *error = QStringLiteral("Invalid VDB base URL");
    return false;
  }
  const auto segments = url.path(QUrl::FullyDecoded).split(QLatin1Char('/'));
  if (segments.contains(QStringLiteral("..")) || segments.contains(QStringLiteral(".")) ||
      url.path().contains(QLatin1Char('\\'))) {
    if (error) *error = QStringLiteral("Invalid VDB base path");
    return false;
  }
  *out = url.adjusted(QUrl::StripTrailingSlash);
  return true;
}

bool loadCert(const QString &path, QSslCertificate *out, QString *error) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly) || file.size() > 1024 * 1024) {
    if (error) *error = QStringLiteral("Unable to read configured VDB certificate");
    return false;
  }
  const QByteArray data = file.readAll();
  auto list = QSslCertificate::fromData(data, QSsl::Pem);
  if (list.isEmpty()) list = QSslCertificate::fromData(data, QSsl::Der);
  if (list.size() != 1 || list.first().isNull()) {
    if (error) *error = QStringLiteral("Expected one VDB certificate");
    return false;
  }
  *out = list.first();
  return true;
}

#ifdef Q_OS_WIN
struct WinTrust {
  HCERTSTORE roots = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, CERT_STORE_CREATE_NEW_FLAG, nullptr);
  HCERTSTORE other = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, CERT_STORE_CREATE_NEW_FLAG, nullptr);
  HCERTCHAINENGINE engine = nullptr;
  PCCERT_CONTEXT leaf = nullptr;
  PCCERT_CHAIN_CONTEXT chain = nullptr;
  ~WinTrust() {
    if (chain) CertFreeCertificateChain(chain);
    if (leaf) CertFreeCertificateContext(leaf);
    if (engine) CertFreeCertificateChainEngine(engine);
    if (other) CertCloseStore(other, 0);
    if (roots) CertCloseStore(roots, 0);
  }
};

bool addWinCert(HCERTSTORE store, const QSslCertificate &cert, PCCERT_CONTEXT *context = nullptr) {
  const QByteArray bytes = cert.toDer();
  return !bytes.isEmpty() &&
         CertAddEncodedCertificateToStore(store, X509_ASN_ENCODING,
                                          reinterpret_cast<const BYTE *>(bytes.constData()),
                                          DWORD(bytes.size()), CERT_STORE_ADD_ALWAYS, context);
}

bool verifyWinSiteChain(const QList<QSslCertificate> &peer, const QSslCertificate &root,
                        const QSslCertificate &intermediate, const QString &host) {
  WinTrust trust;
  if (!trust.roots || !trust.other || peer.isEmpty() || !addWinCert(trust.roots, root) ||
      !addWinCert(trust.other, intermediate) || !addWinCert(trust.other, peer.first(), &trust.leaf))
    return false;
  for (qsizetype i = 1; i < peer.size(); ++i)
    if (!addWinCert(trust.other, peer.at(i))) return false;
  CERT_CHAIN_ENGINE_CONFIG config{};
  config.cbSize = sizeof(config);
  config.hExclusiveRoot = trust.roots;
  config.dwFlags = CERT_CHAIN_CACHE_ONLY_URL_RETRIEVAL;
  if (!CertCreateCertificateChainEngine(&config, &trust.engine)) return false;
  CERT_CHAIN_PARA para{};
  para.cbSize = sizeof(para);
  char oid[] = szOID_PKIX_KP_SERVER_AUTH;
  char *usage = oid;
  para.RequestedUsage.dwType = USAGE_MATCH_TYPE_AND;
  para.RequestedUsage.Usage = {1, &usage};
  if (!CertGetCertificateChain(trust.engine, trust.leaf, nullptr, trust.other, &para,
                               CERT_CHAIN_CACHE_ONLY_URL_RETRIEVAL, nullptr, &trust.chain) ||
      trust.chain->TrustStatus.dwErrorStatus)
    return false;
  auto server = host.toStdWString();
  SSL_EXTRA_CERT_CHAIN_POLICY_PARA ssl{};
  ssl.cbSize = sizeof(ssl);
  ssl.dwAuthType = AUTHTYPE_SERVER;
  ssl.pwszServerName = server.data();
  CERT_CHAIN_POLICY_PARA policy{};
  policy.cbSize = sizeof(policy);
  policy.pvExtraPolicyPara = &ssl;
  CERT_CHAIN_POLICY_STATUS status{};
  status.cbSize = sizeof(status);
  return CertVerifyCertificateChainPolicy(CERT_CHAIN_POLICY_SSL, trust.chain, &policy, &status) &&
         status.dwError == 0;
}
#endif

bool peerMatches(const QNetworkReply &reply, const QSslCertificate &root,
                 const QSslCertificate &issuer, bool siteMode) {
  const auto chain = reply.sslConfiguration().peerCertificateChain();
  if (chain.isEmpty()) return false;
  QHostAddress address;
  if (address.setAddress(reply.url().host())) {
    const auto sans = chain.front().subjectAlternativeNames().values(QSsl::IpAddressEntry);
    if (std::none_of(sans.cbegin(), sans.cend(),
                     [&](const QString &san) { return QHostAddress(san) == address; }))
      return false;
  }
  if (!siteMode) return chain.front() == root;
#ifdef Q_OS_WIN
  return verifyWinSiteChain(chain, root, issuer, reply.url().host());
#else
  Q_UNUSED(issuer);
  return true;
#endif
}

void installPeerValidation(QNetworkReply &reply, const QSslCertificate &root,
                           const QSslCertificate &issuer, bool siteMode) {
  QObject::connect(&reply, &QNetworkReply::encrypted, &reply, [&reply, root, issuer, siteMode] {
    if (!peerMatches(reply, root, issuer, siteMode)) {
      reply.setProperty("vdbTrustFailed", true);
      reply.abort();
    }
  });
#ifdef Q_OS_WIN
  QObject::connect(&reply, &QNetworkReply::sslErrors, &reply,
                   [&reply, root, issuer, siteMode](const QList<QSslError> &errors) {
                     if (!siteMode || errors.isEmpty()) return;
                     for (const auto &error : errors) {
                       switch (error.error()) {
                       case QSslError::UnableToGetIssuerCertificate:
                       case QSslError::UnableToGetLocalIssuerCertificate:
                       case QSslError::UnableToVerifyFirstCertificate:
                       case QSslError::CertificateUntrusted:
                       case QSslError::SelfSignedCertificateInChain: break;
                       default: return;
                       }
                     }
                     if (peerMatches(reply, root, issuer, siteMode)) reply.ignoreSslErrors(errors);
                   });
#endif
}

bool readField(const QJsonObject &obj, const char *name, bool mandatory, QString *out, VdbError *err) {
  const auto value = obj.value(QLatin1String(name));
  if (!mandatory && (value.isUndefined() || value.isNull())) {
    out->clear();
    return true;
  }
  if (!value.isString()) {
    if (err) *err = makeError(VdbErrorKind::Contract, QString::fromLatin1(name));
    return false;
  }
  const QString text = value.toString();
  if (mandatory && text.isEmpty()) {
    if (err) *err = makeError(VdbErrorKind::Contract, QString::fromLatin1(name));
    return false;
  }
  *out = text;
  return true;
}

bool readInteger(const QJsonValue &v, const char *name, qint64 *out, VdbError *err) {
  if (!v.isDouble() || v.toInteger(-1) < 0) {
    if (err) *err = makeError(VdbErrorKind::Contract, QString::fromLatin1(name));
    return false;
  }
  *out = v.toInteger();
  return true;
}

void addQuery(QUrlQuery &query, const char *name, const QString &value) {
  if (!value.isEmpty())
    query.addQueryItem(QLatin1String(name), value);
}

void putIfNonEmpty(QJsonObject &obj, const char *name, const QString &value) {
  if (!value.isEmpty()) obj.insert(QLatin1String(name), value);
}

bool parseDeptNode(const QJsonValue &value, int depth, VdbDeptNode *out, VdbError *err) {
  if (depth > 64) {
    if (err) *err = makeError(VdbErrorKind::Contract, QStringLiteral("Organization tree exceeds maximum depth"));
    return false;
  }
  if (!value.isObject()) {
    if (err) *err = makeError(VdbErrorKind::Contract, QStringLiteral("Invalid department"));
    return false;
  }
  const QJsonObject obj = value.toObject();
  VdbDeptNode node;
  if (!readField(obj, "id", false, &node.id, err) ||
      !readField(obj, "parentId", false, &node.parentId, err) ||
      !readField(obj, "name", false, &node.name, err))
    return false;
  if (obj.contains(QLatin1String("sort")) && obj.value(QLatin1String("sort")).isDouble())
    node.sort = obj.value(QLatin1String("sort")).toInt();
  const QJsonValue usersVal = obj.value(QLatin1String("userList"));
  if (!usersVal.isUndefined() && !usersVal.isNull()) {
    if (!usersVal.isArray()) {
      if (err) *err = makeError(VdbErrorKind::Contract, QStringLiteral("Invalid userList"));
      return false;
    }
    for (const auto &entry : usersVal.toArray()) {
      if (!entry.isObject()) {
        if (err) *err = makeError(VdbErrorKind::Contract, QStringLiteral("Invalid user"));
        return false;
      }
      const QJsonObject uo = entry.toObject();
      VdbDeptUser user;
      if (!readField(uo, "id", false, &user.id, err) ||
          !readField(uo, "username", true, &user.username, err) ||
          !readField(uo, "nickName", false, &user.nickName, err) ||
          !readField(uo, "deptId", false, &user.deptId, err))
        return false;
      node.users.append(user);
    }
  }
  const QJsonValue childrenVal = obj.value(QLatin1String("children"));
  if (!childrenVal.isUndefined() && !childrenVal.isNull()) {
    if (!childrenVal.isArray()) {
      if (err) *err = makeError(VdbErrorKind::Contract, QStringLiteral("Invalid departments"));
      return false;
    }
    for (const auto &childVal : childrenVal.toArray()) {
      VdbDeptNode child;
      if (!parseDeptNode(childVal, depth + 1, &child, err)) return false;
      node.children.append(std::move(child));
    }
    std::stable_sort(node.children.begin(), node.children.end(),
                     [](const VdbDeptNode &a, const VdbDeptNode &b) { return a.sort < b.sort; });
  }
  *out = std::move(node);
  return true;
}

} // namespace

VdbWireQuery::VdbWireQuery() = default;
VdbWireQuery::~VdbWireQuery() {
  m_ticket.fill('\0');
  m_ticketOverride.fill('\0');
}

bool VdbWireQuery::isValidHeaderToken(const QByteArray &token) {
  return !token.isEmpty() &&
         !std::any_of(token.cbegin(), token.cend(), [](unsigned char b) { return b < 33 || b >= 127; });
}

QNetworkAccessManager *VdbWireQuery::ensureNetwork() {
  if (!m_network) {
    m_network = std::make_unique<QNetworkAccessManager>();
    m_network->setProxy(QNetworkProxy::NoProxy);
  }
  return m_network.get();
}

void VdbWireQuery::applySettings(const VdbConnectionSettings &settings) {
  m_settings = settings;
}

void VdbWireQuery::setCancelCheck(const std::function<bool()> &cancelled) {
  m_cancelled = cancelled;
}

void VdbWireQuery::clearSession() {
  m_ticket.fill('\0');
  m_ticket.clear();
  if (m_network && m_network->thread() == QThread::currentThread()) m_network->clearAccessCache();
}

void VdbWireQuery::setTicketOverride(const QByteArray &ticket) {
  m_ticketOverride.fill('\0');
  m_ticketOverride.clear();
  if (ticket.isEmpty()) {
    m_ticketOverrideInvalid = false;
    return;
  }
  if (!isValidHeaderToken(ticket)) {
    m_ticketOverrideInvalid = true;
    return;
  }
  m_ticketOverrideInvalid = false;
  m_ticketOverride = ticket;
}

QByteArray VdbWireQuery::activeTicket() const {
  return m_ticketOverride.isEmpty() ? m_ticket : m_ticketOverride;
}

VdbError VdbWireQuery::rebuild() {
  const QString key = connKey(m_settings);
  if (m_configured && m_connectionKey == key) return {};
  clearSession();
  m_configured = false;
  const paleo::VoidResult validation = validateVdbConnectionSettings(m_settings);
  if (!validation)
    return makeError(VdbErrorKind::Configuration, validation.message());
  QString err;
  if (!QCoreApplication::instance())
    return makeError(VdbErrorKind::Configuration, QStringLiteral("Transport requires a running Qt application"));
  if (!checkedBaseUrl(m_settings.baseUrl, &m_base, &err))
    return makeError(VdbErrorKind::Configuration, err);
  m_helper = QUrl(QStringLiteral("http://127.0.0.1:%1/getTicket").arg(m_settings.helperPort));
  if ((m_settings.developmentHttp) != (m_base.scheme() == QLatin1String("http")))
    return makeError(VdbErrorKind::Configuration, QStringLiteral("VDB protocol differs from the configured trust mode"));
  m_root = QSslCertificate();
  m_intermediate = QSslCertificate();
  m_tls = QSslConfiguration();
  if (m_base.scheme() == QLatin1String("https")) {
    if (!QSslSocket::supportsSsl())
      return makeError(VdbErrorKind::Configuration, QStringLiteral("TLS backend unavailable"));
    const auto certs = vdbCertificatePaths(m_settings);
    if (!loadCert(certs.anchor, &m_root, &err))
      return makeError(VdbErrorKind::Configuration, err);
    if (!m_root.isSelfSigned())
      return makeError(VdbErrorKind::Configuration, QStringLiteral("VDB trust anchor must be self-signed"));
    m_tls = QSslConfiguration::defaultConfiguration();
    m_tls.setCaCertificates({m_root});
    m_tls.setPeerVerifyMode(QSslSocket::VerifyPeer);
    if (!certs.intermediate.isEmpty()) {
      if (!loadCert(certs.intermediate, &m_intermediate, &err))
        return makeError(VdbErrorKind::Configuration, err);
      if (m_intermediate.isSelfSigned() || m_intermediate == m_root)
        return makeError(VdbErrorKind::Configuration, QStringLiteral("Site intermediate is not a trust anchor"));
    }
  }
  m_connectionKey = key;
  m_configured = true;
  return {};
}

VdbError VdbWireQuery::receive(QNetworkReply *raw, bool helperRequest, QByteArray *outBody) {
  std::unique_ptr<QNetworkReply> reply(raw);
  constexpr qsizetype block = 64 * 1024;
  reply->setReadBufferSize(4 * block);
  QByteArray body;
  qint64 size = 0;
  std::optional<VdbErrorKind> localFailure;

  auto checkBudget = [&] {
    if (localFailure || !reply->hasRawHeader("Content-Length")) return;
    bool ok = false;
    const qint64 bytes = reply->rawHeader("Content-Length").toLongLong(&ok);
    if (!ok || bytes < 0) localFailure = VdbErrorKind::Contract;
    else if (bytes > kMaxControlBytes) localFailure = VdbErrorKind::Limit;
    if (localFailure) reply->abort();
  };
  auto drain = [&] {
    checkBudget();
    while (reply->bytesAvailable() > 0 && !localFailure) {
      if (m_cancelled && m_cancelled()) {
        localFailure = VdbErrorKind::Cancelled;
        reply->abort();
        break;
      }
      const QByteArray chunk = reply->read(block);
      if (chunk.isEmpty()) break;
      if (chunk.size() > kMaxControlBytes - size) {
        localFailure = VdbErrorKind::Limit;
        reply->abort();
        break;
      }
      size += chunk.size();
      body += chunk;
    }
  };

  QEventLoop loop;
  QTimer idle;
  idle.setSingleShot(true);
  idle.setInterval(m_settings.inactivityTimeoutMs);
  QObject::connect(&idle, &QTimer::timeout, &loop, [&] { reply->abort(); });
  QTimer cancelPoll;
  QObject::connect(&cancelPoll, &QTimer::timeout, &loop, [&] {
    if (!localFailure && m_cancelled && m_cancelled()) {
      localFailure = VdbErrorKind::Cancelled;
      reply->abort();
    }
  });
  QObject::connect(reply.get(), &QNetworkReply::metaDataChanged, &loop, checkBudget);
  QObject::connect(reply.get(), &QNetworkReply::readyRead, &loop, [&] {
    idle.start();
    drain();
  });
  QObject::connect(reply.get(), &QNetworkReply::uploadProgress, &loop, [&](qint64, qint64) { idle.start(); });
  QObject::connect(reply.get(), &QNetworkReply::finished, &loop, &QEventLoop::quit);

  if (reply->url().scheme() == QLatin1String("https"))
    installPeerValidation(*reply, m_root, m_intermediate, !m_intermediate.isNull());
  cancelPoll.start(kCancelPollMs);
  if (!reply->isFinished()) {
    idle.start();
    loop.exec(QEventLoop::ExcludeUserInputEvents);
  }
  drain();

  const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
  if (localFailure == VdbErrorKind::Cancelled)
    return makeError(VdbErrorKind::Cancelled, QStringLiteral("VDB request cancelled"), status);
  if (localFailure)
    return makeError(*localFailure, QStringLiteral("VDB response exceeds budget"), status);
  if (status == 401) {
    clearSession();
    return makeError(VdbErrorKind::Authentication, QStringLiteral("VDB authentication expired"), status);
  }
  if (status == 403)
    return makeError(VdbErrorKind::Permission, QStringLiteral("VDB operation not permitted"), status);
  if (reply->error() == QNetworkReply::SslHandshakeFailedError || reply->property("vdbTrustFailed").toBool())
    return makeError(VdbErrorKind::Configuration, QStringLiteral("VDB TLS validation failed"), status);
  if (status >= 300 && status < 400)
    return makeError(VdbErrorKind::Configuration, QStringLiteral("VDB redirects are not permitted"), status);
  if (reply->error() != QNetworkReply::NoError || status != 200)
    return makeError(VdbErrorKind::Network, QStringLiteral("VDB request did not complete successfully"), status);

  bool lenOk = false;
  const qint64 declared = reply->rawHeader("Content-Length").toLongLong(&lenOk);
  if (reply->hasRawHeader("Content-Length") && (!lenOk || declared != size))
    return makeError(VdbErrorKind::Contract, QStringLiteral("VDB response length mismatch"), status);
  const QByteArray mime = reply->rawHeader("Content-Type").toLower().split(';').front().trimmed();
  if (!helperRequest && mime != "application/json")
    return makeError(VdbErrorKind::Contract, QStringLiteral("VDB control response must be application/json"), status);
  *outBody = std::move(body);
  return {};
}

VdbError VdbWireQuery::decodeEnvelope(QNetworkReply *reply, bool helperRequest, QJsonValue *data,
                                      const QByteArray &extraSecret) {
  QByteArray raw;
  const VdbError netErr = receive(reply, helperRequest, &raw);
  if (netErr.has()) return netErr;
  const QJsonDocument doc = QJsonDocument::fromJson(raw);
  if (!doc.isObject())
    return makeError(VdbErrorKind::Contract, QStringLiteral("Invalid VDB control response"));
  const QJsonObject obj = doc.object();
  qint64 code = 0;
  VdbError err;
  if (!readInteger(obj.value(QLatin1String("code")), "Invalid VDB business code", &code, &err))
    return err;
  if (code != 0) {
    const QString msg = obj.value(QLatin1String("msg")).toString().trimmed();
    if (helperRequest) {
      if (msg == QLatin1String("Credential not found"))
        return makeError(VdbErrorKind::Authentication,
                         QStringLiteral("Workstation helper has no delegated credential (Credential not found)"), 200);
      return makeError(VdbErrorKind::Authentication,
                       QStringLiteral("Workstation helper rejected the request (code %1)").arg(code), 200);
    }
    QByteArray detail = msg.toUtf8();
    if (!m_ticket.isEmpty()) detail.replace(m_ticket, "[redacted]");
    if (!m_ticketOverride.isEmpty()) detail.replace(m_ticketOverride, "[redacted]");
    if (!extraSecret.isEmpty()) {
      detail.replace(extraSecret, "[redacted]");
      if (extraSecret.startsWith("Bearer ")) {
        const QByteArray rawToken = extraSecret.mid(7);
        if (!rawToken.isEmpty()) detail.replace(rawToken, "[redacted]");
      }
    }
    return makeError(VdbErrorKind::RemoteFailure,
                     QStringLiteral("VDB business failure %1: %2")
                         .arg(code)
                         .arg(QString::fromUtf8(detail.left(512))),
                     200);
  }
  *data = obj.value(QLatin1String("data"));
  return {};
}

VdbError VdbWireQuery::authenticate() {
  clearSession();
  QNetworkAccessManager *network = ensureNetwork();
  if (!network || network->thread() != QThread::currentThread())
    return makeError(VdbErrorKind::InvalidInput, QStringLiteral("Transport called from a different thread"));
  QNetworkRequest req(m_helper);
  req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
  req.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
  req.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
  req.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
  req.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
  req.setTransferTimeout(m_settings.inactivityTimeoutMs);
  req.setRawHeader("Accept-Encoding", "identity");
  req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
  const QByteArray payload = QJsonDocument(QJsonObject{
      {QStringLiteral("software"), m_settings.software.trimmed()},
      {QStringLiteral("softwareVersion"), m_settings.softwareVersion.trimmed()}})
      .toJson(QJsonDocument::Compact);
  QJsonValue data;
  const VdbError err = decodeEnvelope(network->post(req, payload), true, &data);
  if (err.has()) return err;
  if (!data.isObject())
    return makeError(VdbErrorKind::Contract, QStringLiteral("Invalid helper response"));
  const QJsonObject obj = data.toObject();
  QString sw, ver, domain, ticket;
  VdbError fieldErr;
  if (!readField(obj, "software", true, &sw, &fieldErr) ||
      !readField(obj, "softwareVersion", true, &ver, &fieldErr) ||
      !readField(obj, "domain", true, &domain, &fieldErr) ||
      !readField(obj, "ticket", true, &ticket, &fieldErr))
    return fieldErr;
  if (sw != m_settings.software.trimmed() || ver != m_settings.softwareVersion.trimmed())
    return makeError(VdbErrorKind::Authentication, QStringLiteral("Helper session belongs to another software identity"));
  QUrl returnedBase;
  QString urlErr;
  if (!checkedBaseUrl(domain, &returnedBase, &urlErr) || returnedBase != m_base)
    return makeError(VdbErrorKind::Configuration, QStringLiteral("Helper returned an unexpected VDB endpoint"));
  const QByteArray candidate = ticket.toUtf8();
  if (std::any_of(candidate.cbegin(), candidate.cend(), [](unsigned char b) { return b < 33 || b >= 127; }))
    return makeError(VdbErrorKind::Contract, QStringLiteral("Invalid helper credential"));
  m_ticket = candidate;
  return {};
}

VdbError VdbWireQuery::get(const QByteArray &path, const QUrlQuery &query, QJsonValue *data) {
  const QByteArray ticket = activeTicket();
  if (ticket.isEmpty())
    return makeError(VdbErrorKind::Authentication, QStringLiteral("VDB session requires authentication"));
  return getWithAuth(path, query, "Ticket", ticket, data);
}

VdbError VdbWireQuery::getWithAuth(const QByteArray &path, const QUrlQuery &query,
                                   const QByteArray &authHeader, const QByteArray &authValue,
                                   QJsonValue *data) {
  QNetworkAccessManager *network = ensureNetwork();
  if (!network || network->thread() != QThread::currentThread())
    return makeError(VdbErrorKind::InvalidInput, QStringLiteral("Transport called from a different thread"));
  if (authHeader.isEmpty() || authValue.isEmpty())
    return makeError(VdbErrorKind::Authentication, QStringLiteral("VDB request requires authentication header"));
  const bool invalidHeaderValue =
      std::any_of(authValue.cbegin(), authValue.cend(), [](unsigned char b) { return b < 32 || b >= 127; });
  if (!isValidHeaderToken(authHeader) || invalidHeaderValue)
    return makeError(VdbErrorKind::InvalidInput, QStringLiteral("Invalid VDB authentication header"));
  QUrl url = QUrl::fromEncoded(m_base.toEncoded() + path, QUrl::StrictMode);
  if (!query.isEmpty()) url.setQuery(query);
  QNetworkRequest req(url);
  req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
  req.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
  req.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
  req.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
  req.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
  req.setTransferTimeout(m_settings.inactivityTimeoutMs);
  req.setRawHeader("Accept-Encoding", "identity");
  if (url.scheme() == QLatin1String("https")) req.setSslConfiguration(m_tls);
  req.setRawHeader(authHeader, authValue);
  return decodeEnvelope(network->get(req), false, data, authValue);
}

VdbError VdbWireQuery::post(const QByteArray &path, const QJsonValue &body, QJsonValue *data) {
  return postWithQuery(path, {}, body, data);
}

VdbError VdbWireQuery::postWithQuery(const QByteArray &path, const QUrlQuery &query,
                                     const QJsonValue &body, QJsonValue *data) {
  QNetworkAccessManager *network = ensureNetwork();
  if (!network || network->thread() != QThread::currentThread())
    return makeError(VdbErrorKind::InvalidInput, QStringLiteral("Transport called from a different thread"));
  const QByteArray ticket = activeTicket();
  if (ticket.isEmpty())
    return makeError(VdbErrorKind::Authentication, QStringLiteral("VDB session requires authentication"));
  QUrl url = QUrl::fromEncoded(m_base.toEncoded() + path, QUrl::StrictMode);
  if (!query.isEmpty()) url.setQuery(query);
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
  QByteArray payload;
  if (!body.isUndefined()) {
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    payload = body.isArray() ? QJsonDocument(body.toArray()).toJson(QJsonDocument::Compact)
                             : QJsonDocument(body.toObject()).toJson(QJsonDocument::Compact);
  }
  return decodeEnvelope(network->post(req, payload), false, data);
}

VdbError VdbWireQuery::postHelper(const QByteArray &path, const QJsonObject &body, QJsonValue *data) {
  QNetworkAccessManager *network = ensureNetwork();
  if (!network || network->thread() != QThread::currentThread())
    return makeError(VdbErrorKind::InvalidInput, QStringLiteral("Transport called from a different thread"));
  const QUrl url(QStringLiteral("http://127.0.0.1:%1%2").arg(m_settings.helperPort).arg(QString::fromLatin1(path)));
  QNetworkRequest req(url);
  req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
  req.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
  req.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
  req.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
  req.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
  req.setTransferTimeout(m_settings.inactivityTimeoutMs);
  req.setRawHeader("Accept-Encoding", "identity");
  req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
  const QByteArray payload = QJsonDocument(body).toJson(QJsonDocument::Compact);
  return decodeEnvelope(network->post(req, payload), true, data);
}

VdbError VdbWireQuery::guardedCall(const std::function<VdbError()> &operation) {
  const VdbError cfgErr = rebuild();
  if (cfgErr.has()) return cfgErr;
  if (m_ticketOverrideInvalid)
    return makeError(VdbErrorKind::InvalidInput, QStringLiteral("Invalid VDB ticket override"));
  if (!m_ticketOverride.isEmpty()) return operation();
  VdbError err = operation();
  if (err.kind != VdbErrorKind::Authentication) return err;
  err = authenticate();
  if (err.has()) return err;
  return operation();
}

VdbError VdbWireQuery::parsePackagePage(const QJsonValue &data, int current, int size,
                                        QVector<VdbPackage> *out, qint64 *total) const {
  if (!data.isObject())
    return makeError(VdbErrorKind::Contract, QStringLiteral("Expected paged data"));
  const QJsonObject pageObj = data.toObject();
  qint64 resCurrent = 0, resTotal = 0;
  VdbError err;
  if (!readInteger(pageObj.value(QLatin1String("current")), "Invalid current page", &resCurrent, &err) ||
      !readInteger(pageObj.value(QLatin1String("total")), "Invalid page total", &resTotal, &err))
    return err;
  if (resCurrent != current)
    return makeError(VdbErrorKind::Contract, QStringLiteral("Server returned another page"));
  if (!pageObj.value(QLatin1String("records")).isArray())
    return makeError(VdbErrorKind::Contract, QStringLiteral("Invalid page records"));
  const QJsonArray records = pageObj.value(QLatin1String("records")).toArray();
  if (records.size() > size)
    return makeError(VdbErrorKind::Contract, QStringLiteral("Server exceeded requested page size"));
  QVector<VdbPackage> rows;
  rows.reserve(records.size());
  for (const auto &entry : records) {
    if (!entry.isObject())
      return makeError(VdbErrorKind::Contract, QStringLiteral("Invalid page row"));
    const QJsonObject ro = entry.toObject();
    VdbPackage pkg;
    if (!readField(ro, "id", true, &pkg.id, &err) ||
        !readField(ro, "packageName", false, &pkg.packageName, &err) ||
        !readField(ro, "software", false, &pkg.software, &err) ||
        !readField(ro, "createDate", false, &pkg.createDate, &err) ||
        !readField(ro, "creator", false, &pkg.creator, &err))
      return err;
    // 兼容 V2.7/V2.8 与模拟器字段拼写 softwareVersion / softwareVerison。
    if (ro.contains(QLatin1String("softwareVersion")) && !ro.value(QLatin1String("softwareVersion")).isNull()) {
      if (!readField(ro, "softwareVersion", false, &pkg.softwareVersion, &err)) return err;
    } else {
      if (!readField(ro, "softwareVerison", false, &pkg.softwareVersion, &err)) return err;
    }
    rows.append(std::move(pkg));
  }
  if (total) *total = resTotal;
  if (out) *out = std::move(rows);
  return {};
}

VdbError VdbWireQuery::packages(int current, int size, const QString &software, const QString &creator,
                                QVector<VdbPackage> *out, qint64 *total) {
  if (current <= 0 || size <= 0)
    return makeError(VdbErrorKind::InvalidInput, QStringLiteral("Invalid pagination"));
  return guarded([&] {
    QUrlQuery query;
    addQuery(query, "current", QString::number(current));
    addQuery(query, "size", QString::number(size));
    addQuery(query, "software", software);
    addQuery(query, "creator", creator);
    QJsonValue data;
    VdbError err = get("/exchange/packageNameList", query, &data);
    if (err.has()) return err;
    return parsePackagePage(data, current, size, out, total);
  });
}

VdbError VdbWireQuery::resources(const VdbResourceQuery &query, QVector<VdbResource> *out, qint64 *total) {
  if (query.current <= 0 || query.size <= 0)
    return makeError(VdbErrorKind::InvalidInput, QStringLiteral("Invalid pagination"));
  if (query.bot.isEmpty() || query.typeIds.isEmpty())
    return makeError(VdbErrorKind::InvalidInput, QStringLiteral("Missing object type or dataset"));
  QSet<QString> allowedTypes;
  for (const QString &id : query.typeIds) {
    if (id.isEmpty() || allowedTypes.contains(id))
      return makeError(VdbErrorKind::InvalidInput, QStringLiteral("Missing or duplicate identifier"));
    allowedTypes.insert(id);
  }
  return guarded([&] {
    QJsonArray typesArray;
    for (const QString &id : query.typeIds) typesArray.append(id);
    QJsonObject body{
        {QStringLiteral("bot"), query.bot},
        {QStringLiteral("current"), query.current},
        {QStringLiteral("size"), query.size},
        {QStringLiteral("types"), typesArray},
    };
    if (!query.bos.isEmpty()) {
      QJsonArray bosArray;
      for (const QString &bo : query.bos) {
        if (bo.isEmpty()) return makeError(VdbErrorKind::InvalidInput, QStringLiteral("Empty identifier"));
        bosArray.append(bo);
      }
      body.insert(QStringLiteral("bos"), bosArray);
    }
    putIfNonEmpty(body, "projectId", query.projectId);
    putIfNonEmpty(body, "packageId", query.packageId);
    putIfNonEmpty(body, "startTime", query.startTime);
    putIfNonEmpty(body, "endTime", query.endTime);
    putIfNonEmpty(body, "source", query.source);
    putIfNonEmpty(body, "creator", query.creator);
    putIfNonEmpty(body, "resourceName", query.resourceName);

    QJsonValue data;
    VdbError err = post("/exchange/getResourceList", body, &data);
    if (err.has()) return err;
    if (!data.isObject())
      return makeError(VdbErrorKind::Contract, QStringLiteral("Expected paged data"));
    const QJsonObject pageObj = data.toObject();
    qint64 resCurrent = 0, resTotal = 0;
    if (!readInteger(pageObj.value(QLatin1String("current")), "Invalid current page", &resCurrent, &err) ||
        !readInteger(pageObj.value(QLatin1String("total")), "Invalid page total", &resTotal, &err))
      return err;
    if (resCurrent != query.current)
      return makeError(VdbErrorKind::Contract, QStringLiteral("Server returned another page"));
    if (!pageObj.value(QLatin1String("records")).isArray())
      return makeError(VdbErrorKind::Contract, QStringLiteral("Invalid page records"));
    const QJsonArray records = pageObj.value(QLatin1String("records")).toArray();
    if (records.size() > query.size)
      return makeError(VdbErrorKind::Contract, QStringLiteral("Server exceeded requested page size"));
    QVector<VdbResource> rows;
    rows.reserve(records.size());
    for (const auto &entry : records) {
      if (!entry.isObject())
        return makeError(VdbErrorKind::Contract, QStringLiteral("Invalid page row"));
      const QJsonObject ro = entry.toObject();
      VdbResource res;
      if (!readField(ro, "typeId", true, &res.typeId, &err) ||
          !readField(ro, "typeCode", true, &res.typeCode, &err))
        return err;
      const bool typeAllowed = allowedTypes.contains(res.typeId) ||
          (query.allowForeignTypeId &&
           (query.expectedTypeCodes.isEmpty() || query.expectedTypeCodes.contains(res.typeCode)));
      if (!typeAllowed)
        return makeError(VdbErrorKind::Contract, QStringLiteral("Resource outside selected dataset"));
      if (!readField(ro, "resourceId", true, &res.resourceId, &err) ||
          !readField(ro, "dataType", true, &res.dataType, &err) ||
          !readField(ro, "resourceName", false, &res.resourceName, &err) ||
          !readField(ro, "bo", false, &res.bo, &err) ||
          !readField(ro, "bot", false, &res.bot, &err) ||
          !readField(ro, "crs", false, &res.crs, &err) ||
          !readField(ro, "typeName", false, &res.typeName, &err) ||
          !readField(ro, "workArea", false, &res.workArea, &err) ||
          !readField(ro, "source", false, &res.source, &err) ||
          !readField(ro, "creator", false, &res.creator, &err) ||
          !readField(ro, "createTime", false, &res.createTime, &err) ||
          !readField(ro, "vdbFileId", false, &res.vdbFileId, &err) ||
          !readField(ro, "epObject", false, &res.epObject, &err) ||
          !readField(ro, "epObjectType", false, &res.epObjectType, &err))
        return err;
      if (res.epObject.isEmpty()) res.epObject = res.bo;
      if (res.epObjectType.isEmpty()) res.epObjectType = res.bot;
      rows.append(std::move(res));
    }
    if (total) *total = resTotal;
    if (out) *out = std::move(rows);
    return VdbError{};
  });
}

VdbError VdbWireQuery::deptTree(QVector<VdbDeptNode> *out) {
  return guarded([&] {
    QJsonValue data;
    // 模拟器校验 POST /user/getDeptTree（空体）；实测 V2.8 服务端仅开放 GET，按 405/不支持方法自动回退。
    VdbError err = post("/user/getDeptTree", QJsonValue::Undefined, &data);
    if (err.has() && (err.httpStatus == 405 ||
                      err.message.contains(QStringLiteral("Request method 'POST' not supported"),
                                           Qt::CaseInsensitive))) {
      err = get("/user/getDeptTree", {}, &data);
    }
    if (err.has()) return err;
    QVector<VdbDeptNode> nodes;
    if (data.isArray()) {
      for (const auto &entry : data.toArray()) {
        VdbDeptNode node;
        if (!parseDeptNode(entry, 0, &node, &err)) return err;
        nodes.append(std::move(node));
      }
    } else {
      VdbDeptNode node;
      if (!parseDeptNode(data, 0, &node, &err)) return err;
      nodes.append(std::move(node));
    }
    std::stable_sort(nodes.begin(), nodes.end(),
                     [](const VdbDeptNode &a, const VdbDeptNode &b) { return a.sort < b.sort; });
    if (out) *out = std::move(nodes);
    return VdbError{};
  });
}

} // namespace paleo::vdb
