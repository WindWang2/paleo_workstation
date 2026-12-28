// 层：数据
#include "vdbsettings.h"

#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QSettings>
#include <QUrl>

#include <memory>

namespace paleo::vdb {
namespace {
constexpr auto kSoftware = "software";
constexpr auto kSoftwareVersion = "softwareVersion";
constexpr auto kBaseUrl = "baseUrl";
constexpr auto kTrustAnchorFile = "trustAnchorFile";
constexpr auto kIntermediateCaFile = "intermediateCaFile";
constexpr auto kHelperPort = "helperPort";
constexpr auto kDevelopmentHttp = "developmentHttp";
constexpr auto kAllowTestHttp = "allowTestHttp";
constexpr auto kInactivityTimeoutMs = "inactivityTimeoutMs";
constexpr auto kMaxDownloadBytes = "maxDownloadBytes";
constexpr auto kEntryEnabled = "entryEnabled";
constexpr auto kLastSource = "lastSource";
constexpr auto kLastPackage = "lastPackage";
constexpr auto kLastWorkArea = "lastWorkArea";
constexpr auto kLastObject = "lastObject";
constexpr auto kLastTargetCrs = "lastTargetCrs";
constexpr auto kLastDatasetIds = "lastDatasetIds";

paleo::VoidResult invalidConfiguration(const QString &message, const QString &field = QString()) {
  QVariantMap context{{QStringLiteral("operation"), QStringLiteral("validateVdbConnectionSettings")}};
  if (!field.isEmpty()) context.insert(QStringLiteral("field"), field);
  return paleo::VoidResult::error(QStringLiteral("vdb_invalid_configuration"), message, context);
}

bool isLoopback(const QString &host) {
  return host == QStringLiteral("localhost") || host == QStringLiteral("127.0.0.1") || host == QStringLiteral("::1");
}

bool isPrivateTestIpv4(const QString &host) {
  QHostAddress addr;
  if (!addr.setAddress(host) || addr.protocol() != QAbstractSocket::IPv4Protocol)
    return false;
  const quint32 ip = addr.toIPv4Address();
  return (ip >= 0x0A000000U && ip <= 0x0AFFFFFFU) ||   // 10.0.0.0/8
         (ip >= 0xAC100000U && ip <= 0xAC1FFFFFU) ||   // 172.16.0.0/12
         (ip >= 0xC0A80000U && ip <= 0xC0A8FFFFU);     // 192.168.0.0/16
}

// 设置里只记证书的路径。能拿去建连接的是绝对路径上的普通文件，而且现在读得开。
bool readableFile(const QString &path) {
  const QFileInfo info(path);
  if (!info.isAbsolute() || !info.isFile())
    return false;
  QFile file(path);
  return file.open(QIODevice::ReadOnly);
}
} // namespace

VdbConnectionSettings loadVdbConnectionSettings(QSettings *store) {
  // 没给 store 才打开应用自己的设置；测试传一个临时文件，不碰注册表。
  const std::unique_ptr<QSettings> owned(store ? nullptr
                                                : new QSettings(QStringLiteral("paleo"), QStringLiteral("paleo")));
  QSettings &settings = store ? *store : *owned;
  VdbConnectionSettings result;
  settings.beginGroup(QStringLiteral("vdb"));
  const QString savedSoftware = settings.value(kSoftware).toString().trimmed();
  const QString savedVersion = settings.value(kSoftwareVersion).toString().trimmed();
  result.software = savedSoftware.isEmpty() ? result.software : savedSoftware;
  result.softwareVersion = savedVersion.isEmpty() ? result.softwareVersion : savedVersion;
  result.baseUrl = settings.value(kBaseUrl).toString();
  result.trustAnchorFile = settings.value(kTrustAnchorFile).toString();
  result.intermediateCaFile = settings.value(kIntermediateCaFile).toString();
  result.helperPort = settings.value(kHelperPort, result.helperPort).toInt();
  result.developmentHttp = settings.value(kDevelopmentHttp, false).toBool();
  result.allowTestHttp = settings.value(kAllowTestHttp, false).toBool();
  result.inactivityTimeoutMs = settings.value(kInactivityTimeoutMs, result.inactivityTimeoutMs).toInt();
  result.maxDownloadBytes = settings.value(kMaxDownloadBytes, result.maxDownloadBytes).toLongLong();
  result.entryEnabled = settings.value(kEntryEnabled, false).toBool();
  settings.endGroup();
  return result;
}

void saveVdbConnectionSettings(const VdbConnectionSettings &settings, QSettings *store) {
  const std::unique_ptr<QSettings> owned(store ? nullptr
                                                : new QSettings(QStringLiteral("paleo"), QStringLiteral("paleo")));
  QSettings &target = store ? *store : *owned;
  target.beginGroup(QStringLiteral("vdb"));
  target.setValue(kSoftware, settings.software);
  target.setValue(kSoftwareVersion, settings.softwareVersion);
  target.setValue(kBaseUrl, settings.baseUrl);
  target.setValue(kTrustAnchorFile, settings.trustAnchorFile);
  target.setValue(kIntermediateCaFile, settings.intermediateCaFile);
  target.setValue(kHelperPort, settings.helperPort);
  target.setValue(kDevelopmentHttp, settings.developmentHttp);
  target.setValue(kAllowTestHttp, settings.allowTestHttp);
  target.setValue(kInactivityTimeoutMs, settings.inactivityTimeoutMs);
  target.setValue(kMaxDownloadBytes, settings.maxDownloadBytes);
  target.setValue(kEntryEnabled, settings.entryEnabled);
  target.endGroup();
}

VdbLastSelection loadVdbLastSelection(QSettings *store) {
  const std::unique_ptr<QSettings> owned(store ? nullptr
                                                : new QSettings(QStringLiteral("paleo"), QStringLiteral("paleo")));
  QSettings &settings = store ? *store : *owned;
  VdbLastSelection result;
  settings.beginGroup(QStringLiteral("vdb"));
  result.source = settings.value(kLastSource).toString();
  result.package = settings.value(kLastPackage).toString();
  result.workArea = settings.value(kLastWorkArea).toString();
  result.object = settings.value(kLastObject).toString();
  result.targetCrs = settings.value(kLastTargetCrs).toString();
  result.datasetIds = settings.value(kLastDatasetIds).toStringList();
  settings.endGroup();
  return result;
}

void saveVdbLastSelection(const VdbLastSelection &selection, QSettings *store) {
  const std::unique_ptr<QSettings> owned(store ? nullptr
                                                : new QSettings(QStringLiteral("paleo"), QStringLiteral("paleo")));
  QSettings &target = store ? *store : *owned;
  target.beginGroup(QStringLiteral("vdb"));
  target.setValue(kLastSource, selection.source);
  target.setValue(kLastPackage, selection.package);
  target.setValue(kLastWorkArea, selection.workArea);
  target.setValue(kLastObject, selection.object);
  target.setValue(kLastTargetCrs, selection.targetCrs);
  target.setValue(kLastDatasetIds, selection.datasetIds);
  target.endGroup();
}

paleo::VoidResult validateVdbConnectionSettings(const VdbConnectionSettings &settings) {
  if (settings.software.trimmed().isEmpty() || settings.softwareVersion.trimmed().isEmpty())
    return invalidConfiguration(QStringLiteral("VDB software identity is not configured"), QStringLiteral("software"));
  if (settings.helperPort <= 0 || settings.helperPort > 65535)
    return invalidConfiguration(QStringLiteral("VDB helper port is out of range"), QStringLiteral("helperPort"));
  if (settings.inactivityTimeoutMs <= 0 || settings.maxDownloadBytes <= 0)
    return invalidConfiguration(QStringLiteral("VDB timeouts and size limits must be positive"), QStringLiteral("limits"));
  const QUrl url(settings.baseUrl.trimmed());
  if (!url.isValid() || url.isRelative() || url.host().isEmpty())
    return invalidConfiguration(QStringLiteral("VDB base URL is missing or malformed"), QStringLiteral("baseUrl"));
  // 连接设置不存任何凭据：地址里的用户名、密码会原样落进 QSettings，当场拒掉（引擎建连接时也拒）。
  if (url.authority().contains(QLatin1Char('@')))
    return invalidConfiguration(QStringLiteral("VDB base URL must not carry user credentials"), QStringLiteral("baseUrl"));
  const QString scheme = url.scheme().toLower();
  if (scheme == QStringLiteral("http")) {
    if (!settings.developmentHttp)
      return invalidConfiguration(QStringLiteral("Plain HTTP needs the development switch"), QStringLiteral("developmentHttp"));
    const QString host = url.host();
    if (!isLoopback(host) && !(settings.allowTestHttp && isPrivateTestIpv4(host)))
      return invalidConfiguration(QStringLiteral("Plain HTTP is only allowed for a loopback address or an opted-in intranet test IP"), QStringLiteral("baseUrl"));
  } else if (scheme == QStringLiteral("https")) {
    if (settings.developmentHttp)
      return invalidConfiguration(QStringLiteral("An HTTPS VDB must not use the development HTTP mode"), QStringLiteral("developmentHttp"));
    const auto certificates = vdbCertificatePaths(settings);
    if (!readableFile(certificates.anchor))
      return invalidConfiguration(QStringLiteral("An HTTPS VDB needs a readable trust anchor certificate"), QStringLiteral("trustAnchorFile"));
    if (!certificates.intermediate.isEmpty() && !readableFile(certificates.intermediate))
      return invalidConfiguration(QStringLiteral("The intermediate CA certificate is not a readable file"), QStringLiteral("intermediateCaFile"));
  } else {
    return invalidConfiguration(QStringLiteral("VDB base URL must use http or https"), QStringLiteral("baseUrl"));
  }
  return paleo::VoidResult::ok(paleo::Unit{});
}

VdbCertificatePaths vdbCertificatePaths(const VdbConnectionSettings &settings) {
  VdbCertificatePaths paths;
  paths.anchor = settings.trustAnchorFile.trimmed();
  paths.intermediate = settings.intermediateCaFile.trimmed();
  return paths;
}

} // namespace paleo::vdb
