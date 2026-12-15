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

class QJsonObject;
class QJsonValue;
class QNetworkReply;
class QUrlQuery;

namespace paleo::vdb {

// 补齐 Data_service::vdb_exchange 对三个只读接口裁剪掉的展示/树字段：
//   - GET  /exchange/packageNameList（补全 software / softwareVersion / createDate / creator）
//   - POST /exchange/getResourceList（补全 typeName / workArea / source / creator / createTime / vdbFileId / epObject*）
//   - POST /user/getDeptTree（保留部门层级与 nickName，不扁平化）
// 与 VdbGateway 共用同一线程、同一连接配置、同一取票与 TLS 校验口径，不直接 include paleo_data/*。
class VdbWireQuery {
public:
  VdbWireQuery();
  ~VdbWireQuery();

  void applySettings(const VdbConnectionSettings &settings);
  void setCancelCheck(const std::function<bool()> &cancelled);
  void clearSession();

  VdbError packages(int current, int size, const QString &software, const QString &creator,
                    QVector<VdbPackage> *out, qint64 *total = nullptr);
  VdbError resources(const VdbResourceQuery &query, QVector<VdbResource> *out, qint64 *total = nullptr);
  VdbError deptTree(QVector<VdbDeptNode> *out);

private:
  QNetworkAccessManager *ensureNetwork();
  VdbError rebuild();
  VdbError authenticate();
  VdbError get(const QByteArray &path, const QUrlQuery &query, QJsonValue *data);
  VdbError post(const QByteArray &path, const QJsonValue &body, QJsonValue *data);
  VdbError receive(QNetworkReply *reply, bool helperRequest, QByteArray *body);
  VdbError decodeEnvelope(QNetworkReply *reply, bool helperRequest, QJsonValue *data);
  template <class Operation> VdbError guarded(Operation &&operation);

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
};

} // namespace paleo::vdb
