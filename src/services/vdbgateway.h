// 层：数据
#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>
#include <memory>

#include "domain/vdbtypes.h"

namespace paleo::vdb {

// 引擎网关：Paleo 里唯一 include paleo_data/* 的文件（#970 白名单）。
// 一个实例只属于一个线程，由 VdbEngine 的通道线程持有。设置变更后下一次调用按新设置重建连接；
// 平台会话过期（401）时自动重取票并重试一次。所有失败都通过 VdbError 返回，不抛异常。
class VdbGateway {
public:
  VdbGateway();
  ~VdbGateway();
  VdbGateway(const VdbGateway &) = delete;
  VdbGateway &operator=(const VdbGateway &) = delete;

  void applySettings(const VdbConnectionSettings &settings);
  const VdbConnectionSettings &settings() const;
  void setCancelCheck(const std::function<bool()> &cancelled);

  VdbError authenticate();
  VdbError localUser(QString *loginName);

  VdbError workAreas(int current, int size, QVector<VdbChoice> *out);
  VdbError projects(int current, int size, const QString &name, QVector<VdbProject> *out);
  VdbError packages(int current, int size, const QString &software, QVector<VdbChoice> *out);
  // 下载页筛选条与上传页头要的几个下拉。
  VdbError sources(QVector<VdbChoice> *out);                 // 来源软件
  VdbError relatedSoftware(QVector<VdbChoice> *out);         // 可直发的目标软件
  VdbError receivers(QStringList *out);                      // 接收人用户名
  VdbError objects(const QString &bot, int current, int size, const QString &projectId, QVector<VdbChoice> *out);
  VdbError coordinateSystems(bool byCode, int current, int size, const QString &keyword, QVector<VdbCrs> *out);
  VdbError datasets(bool upload, const QString &packageId, QVector<VdbDataset> *out);
  VdbError resources(const VdbResourceQuery &query, QVector<VdbResource> *out);
  VdbError requestDownload(const QString &bot, const QString &typeId, const QStringList &resourceIds,
                           QVector<VdbDownloadLog> *out);
  VdbError statuses(const QStringList &logIds, QVector<VdbExchangeStatus> *out);
  VdbError download(const QString &fileId, const QString &destination, VdbDownloadReceipt *receipt);
  VdbError upload(const QString &path, const QString &fileName, QString *fileId);
  VdbError validateSubmission(const QVector<VdbUploadItem> &items, const QStringList &receivers,
                              const QString &relatedSoftwareId);
  VdbError submit(const QVector<VdbUploadItem> &items, const QStringList &receivers,
                  const QString &relatedSoftwareId, QStringList *logIds);

private:
  struct Impl;
  std::unique_ptr<Impl> impl;
};

} // namespace paleo::vdb
