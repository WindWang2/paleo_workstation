// 层：数据
#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>
#include <memory>

#include "domain/result.h"
#include "domain/vdbtypes.h"

namespace paleo::vdb {

// 引擎网关：Paleo 里唯一 include paleo_data/* 的文件（#970 白名单）。
// 一个实例只属于一个线程，由 VdbEngine 的通道线程持有。平台收发失败通过 VdbError 返回；离线编解码走 paleo::Result，不抛异常。
// 平台会话过期（401）时自动重取票并重试一次。
//
// 引擎每个请求里都跑一层嵌套事件循环，调用进行中同线程的排队回调可能插进来，所以约定：
//  - 改设置、换取消回调，都只记下，下一次调用开头才落到连接上（不碰正在用的连接）；
//  - 调用进行中再进来一次调用，直接返回 InvalidInput。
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

  // 分页的调用把平台报的总条数写进 total（界面翻页用）；不传就不写。
  VdbError workAreas(int current, int size, QVector<VdbChoice> *out, qint64 *total = nullptr);
  VdbError workAreas(int current, int size, const QString &keyword, QVector<VdbChoice> *out,
                     qint64 *total = nullptr);
  VdbError projects(int current, int size, const QString &name, QVector<VdbProject> *out,
                    qint64 *total = nullptr);
  VdbError projects(int current, int size, const QString &name, const QString &userName,
                    QVector<VdbProject> *out, qint64 *total = nullptr);
  VdbError packages(int current, int size, const QString &software, QVector<VdbChoice> *out,
                    qint64 *total = nullptr);
  VdbError packages(int current, int size, const QString &software, const QString &creator,
                    QVector<VdbPackage> *out, qint64 *total = nullptr);
  // 下载页筛选条与上传页头要的几个下拉。
  VdbError sources(QVector<VdbChoice> *out);                 // 来源软件
  VdbError relatedSoftware(QVector<VdbChoice> *out);         // 可直发的目标软件
  VdbError receivers(QStringList *out);                      // 接收人用户名
  VdbError deptTree(QVector<VdbDeptNode> *out);              // 组织架构树（按人员/按部门选择）
  VdbError objects(const QString &bot, int current, int size, const QString &projectId,
                   QVector<VdbChoice> *out, qint64 *total = nullptr);
  VdbError objects(const QString &bot, int current, int size, const QString &projectId,
                   const QString &keyword, QVector<VdbChoice> *out, qint64 *total = nullptr);
  VdbError coordinateSystems(bool byCode, int current, int size, const QString &keyword, QVector<VdbCrs> *out);
  VdbError datasets(bool upload, const QString &packageId, QVector<VdbDataset> *out);
  VdbError datasets(bool upload, const QString &packageId, const QString &relatedSoftwareId,
                    QVector<VdbDataset> *out);
  VdbError resources(const VdbResourceQuery &query, QVector<VdbResource> *out, qint64 *total = nullptr);
  VdbError requestDownload(const QString &bot, const QString &typeId, const QStringList &resourceIds,
                           QVector<VdbDownloadLog> *out);
  VdbError requestDownload(const QString &bot, const QString &typeId, const QVector<VdbResource> &resources,
                           const QString &crs, QVector<VdbDownloadLog> *out);
  VdbError statuses(const QStringList &logIds, QVector<VdbExchangeStatus> *out);
  VdbError download(const QString &fileId, const QString &destination, VdbDownloadReceipt *receipt);
  VdbError upload(const QString &path, const QString &fileName, QString *fileId);
  VdbError validateSubmission(const QVector<VdbUploadItem> &items, const QStringList &receivers,
                              const QString &relatedSoftwareId);
  VdbError submit(const QVector<VdbUploadItem> &items, const QStringList &receivers,
                  const QString &relatedSoftwareId, QStringList *logIds);

  // ---- VDB V2.8 扩展接口（§4.14 / §4.16~4.18 / §4.20~4.24）----
  void setTicketOverride(const QByteArray &ticket);
  VdbError multipartState(const QString &fileName, qint64 totalBytes, qint64 partBytes,
                          const QString &existingFileId, VdbMultipartState *out);
  VdbError uploadPart(const QString &fileId, int partNumber, const QString &localPath,
                      qint64 offset, qint64 length, qint64 totalBytes = -1);
  VdbError mergeChunks(const QString &fileId);
  VdbError generateVdbTicket(const QString &bearerToken, const QString &software,
                             const QString &softwareVersion, QString *outTicket);
  VdbError allPackages(int current, int size, const QString &software, const QString &creator,
                       QVector<VdbPackage> *out, qint64 *total = nullptr);
  VdbError synergisticResources(const QString &packageId, int current, int size,
                                const QString &source, const QString &creator,
                                QVector<VdbResource> *out, qint64 *total = nullptr);
  VdbError decryptTicket(const QString &ticket, VdbTicketUser *out);
  VdbError datasetMappings(const QString &scenarioId, const QString &software, const QString &version,
                           QVector<VdbDatasetMapping> *out);
  VdbError dataItemMappings(const QStringList &mappingIds, QVector<VdbDataItemMapping> *out);
  VdbError pushResourcesToSoftware(const VdbPushToSoftwareRequest &request, bool *accepted);
  VdbError pushResourceStatuses(const QString &pushDataBatchId, QVector<VdbPushResourceStatus> *out);

  // ---- 离线能力：静态函数，不连网络、不碰连接，任何线程都能调 ----
  // 字段规则来自 Data_service 的字段目录（类型、精度、必填都取合并后的规则）；不认识的数据集返回空表。
  static QVector<VdbFieldRule> fields(const QString &typeCode);
  // 该数据集有没有标准 JSON 档案（下载侧是模型定义的 JSON）。原始 LAS / zmap+grid 数据集没有。
  static bool supportsJson(const QString &typeCode);
  // 该数据集是不是 zmap+grid 网格档案（VDB_305 时间域 / VDB_306 深度域）。
  static bool supportsZmapGrid(const QString &typeCode);
  // 按标准档案解码 / 编码，统一返回 `paleo::VoidResult`（`vdb_codec_failed`）。底层规则代号在
  // context 的 `rule`：网关自己给的 `VdbNoStandardProfile`、`VdbUnknownField`，其余来自编解码器，
  // 例如 `VdbFieldEnum`、`VdbMissingField`；规则参数留在 message，不进结构化 context。
  // decode 成功才动 records；encode 失败不留下目标文件。两者都不接取消回调。
  static paleo::VoidResult decode(const QString &typeCode, const QString &path,
                                  QVector<VdbWireRecord> *records);
  static paleo::VoidResult encode(const QString &typeCode, const QVector<VdbWireRecord> &records,
                                  const QString &path);
  static paleo::Result<VdbZmapGrid> decodeZmapGrid(const QString &typeCode, const QString &path);
  static paleo::VoidResult encodeZmapGrid(const QString &typeCode, const VdbZmapGrid &grid,
                                          const QString &path);

private:
  struct Impl;
  std::unique_ptr<Impl> impl;
};

} // namespace paleo::vdb
