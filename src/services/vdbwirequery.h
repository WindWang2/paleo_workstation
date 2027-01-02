// 层：数据
#pragma once

#include <QByteArray>
#include <QNetworkAccessManager>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QString>
#include <QUrl>
#include <QVector>

#include <functional>
#include <memory>

#include "domain/vdbtypes.h"

class QHttpMultiPart;
class QJsonObject;
class QJsonValue;
class QNetworkReply;
class QUrlQuery;

namespace paleo::vdb {

// 补齐 Data_service::vdb_exchange 未透出或裁剪展示字段的 VDB V2.8 接口：
//   - GET  /exchange/packageNameList（§4.15 补全 software / softwareVersion / createDate / creator）
//   - POST /exchange/getResourceList（§4.8 补全展示字段并支持可选跨软件 typeCode 放行）
//   - POST/GET /user/getDeptTree（§4.25 保留部门层级与 nickName，兼容模拟器 POST 与 V2.8 GET）
//   - POST /exchange/getMultipartlargefile、multipartUploadlargefile、mergeChunkedfiles（§4.14）
//   - GET  /user/generateVDBTicket（§4.16）
//   - GET  /exchange/searchAllPackageList（§4.17）
//   - GET  /exchange/getResourceListBySynergistic（§4.18）
//   - POST http://127.0.0.1:<helperPort>/decryptTicket（§4.20）
//   - GET  /softScenarioMapping/queryDatasetMapping（§4.21）
//   - POST /softScenarioMapping/queryDataItems（§4.22）
//   - POST /exchangeResource/oioToSoftware（§4.23）
//   - POST /pushDataMsg/resourceList?pushDataBachId=...（§4.24）
// 与 VdbGateway 共用同一线程、同一连接配置、同一取票与 TLS 校验口径，不直接 include paleo_data/*。
class VdbWireQuery {
public:
  VdbWireQuery();
  ~VdbWireQuery();

  void applySettings(const VdbConnectionSettings &settings);
  void setCancelCheck(const std::function<bool()> &cancelled);
  void clearSession();
  // 可选：用 generateVDBTicket() 返回的令牌直接访问 §4.17 / §4.18 等协同接口；传空恢复默认取票会话。
  void setTicketOverride(const QByteArray &ticket);

  VdbError packages(int current, int size, const QString &software, const QString &creator,
                    QVector<VdbPackage> *out, qint64 *total = nullptr);
  VdbError resources(const VdbResourceQuery &query, QVector<VdbResource> *out, qint64 *total = nullptr);
  VdbError deptTree(QVector<VdbDeptNode> *out);

  // V2.8 §4.14 大文件分片上传三步
  VdbError multipartState(const QString &fileName, qint64 totalBytes, qint64 partBytes,
                          const QString &existingFileId, VdbMultipartState *out);
  VdbError uploadPart(const QString &fileId, int partNumber, const QString &localPath,
                      qint64 offset, qint64 length, qint64 totalBytes = -1);
  VdbError mergeChunks(const QString &fileId);

  // V2.8 §4.16~4.18 协同查询与令牌生成
  VdbError generateVdbTicket(const QString &bearerToken, const QString &software,
                             const QString &softwareVersion, QString *outTicket);
  VdbError allPackages(int current, int size, const QString &software, const QString &creator,
                       QVector<VdbPackage> *out, qint64 *total = nullptr);
  VdbError synergisticResources(const QString &packageId, int current, int size,
                                const QString &source, const QString &creator,
                                QVector<VdbResource> *out, qint64 *total = nullptr);

  // V2.8 §4.20 本机代理解密令牌
  VdbError decryptTicket(const QString &ticket, VdbTicketUser *out);

  // V2.8 §4.21~4.24 场景映射与协同推送状态
  VdbError datasetMappings(const QString &scenarioId, const QString &software, const QString &version,
                           QVector<VdbDatasetMapping> *out);
  VdbError dataItemMappings(const QStringList &mappingIds, QVector<VdbDataItemMapping> *out);
  VdbError pushResourcesToSoftware(const VdbPushToSoftwareRequest &request, bool *accepted);
  VdbError pushResourceStatuses(const QString &pushDataBatchId, QVector<VdbPushResourceStatus> *out);

private:
  friend class VdbWireV28TestAccess;
  QNetworkAccessManager *ensureNetwork();
  VdbError rebuild();
  VdbError authenticate();
  QByteArray activeTicket() const;
  VdbError get(const QByteArray &path, const QUrlQuery &query, QJsonValue *data);
  VdbError getWithAuth(const QByteArray &path, const QUrlQuery &query, const QByteArray &authHeader,
                       const QByteArray &authValue, QJsonValue *data);
  VdbError post(const QByteArray &path, const QJsonValue &body, QJsonValue *data);
  VdbError postWithQuery(const QByteArray &path, const QUrlQuery &query, const QJsonValue &body,
                         QJsonValue *data);
  VdbError postMultipart(const QByteArray &path, QHttpMultiPart *parts, QJsonValue *data);
  VdbError postHelper(const QByteArray &path, const QJsonObject &body, QJsonValue *data);
  VdbError parsePackagePage(const QJsonValue &data, int current, int size,
                            QVector<VdbPackage> *out, qint64 *total) const;
  VdbError receive(QNetworkReply *reply, bool helperRequest, QByteArray *body);
  static bool isValidHeaderToken(const QByteArray &token);
  VdbError decodeEnvelope(QNetworkReply *reply, bool helperRequest, QJsonValue *data,
                          const QByteArray &extraSecret = {});
  VdbError guardedCall(const std::function<VdbError()> &operation);
  template <class Operation> VdbError guarded(Operation &&operation) { return guardedCall(operation); }

  VdbConnectionSettings m_settings;
  QString m_connectionKey;
  bool m_configured = false;
  std::function<bool()> m_cancelled;
  std::unique_ptr<QNetworkAccessManager> m_network;
  QUrl m_base;
  QUrl m_helper;
  QSslConfiguration m_tls;
  QSslCertificate m_root;
  QSslCertificate m_intermediate;
  QByteArray m_ticket;
  QByteArray m_ticketOverride;
  bool m_ticketOverrideInvalid = false;
};

} // namespace paleo::vdb
