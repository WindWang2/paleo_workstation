// 层：功能
#pragma once

#include <QHash>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QVector>

#include <functional>
#include <memory>

#include "../domain/importrows.h"
#include "../domain/vdbtypes.h"
#include "../services/vdbengine.h"
#include "../services/vdbsettings.h"

class DataCatalog;
class FolderImportWorkflow;
class PaleoTask;
class PaleoTaskService;
class ProjectDataFacade;
class QTemporaryDir;

namespace paleo::vdb {

class VdbEngine;
class VdbTransferStore;

// 目录快照：重开面板时用它恢复上次的筛选。
struct VdbCatalogSnapshot {
  QVector<VdbChoice> sources;   // 来源软件
  QVector<VdbChoice> packages;  // 上传记录
  QVector<VdbChoice> workAreas;
  QVector<VdbChoice> objects;   // 对象（井/井筒）
  QVector<VdbCrs> coordinateSystems;
  QVector<VdbDataset> datasets; // 下载侧数据集（按 bot 展开后的行）
  VdbLastSelection lastSelection;
  QString loginName;
};

// 一次“下载并导入”。
struct VdbDownloadRequest {
  QString packageId; // 上传记录；空 = 不限
  QString crs;       // 目标坐标系；空 = 沿用来源
  QVector<VdbResource> resources;
};

enum class VdbDownloadOutcome { Imported, AlreadyInProject, Failed, Cancelled };

QString vdbErrorTypeName(VdbErrorKind kind);

struct VdbDownloadResult {
  QString resourceId;
  VdbDownloadOutcome outcome = VdbDownloadOutcome::Failed;
  QString transferId, assetId, versionId, wellId, message;
  QString errorType;
};

// 与 FolderImportWorkflow::ImportDone 同形；类型来自 domain/importrows.h。
using FolderRowResultSink =
    std::function<void(const QVector<FolderRowResult> &, const QString &, bool cancelled)>;

// 已取到暂存目录、等着导入的一个资源。
struct VdbStagedFile {
  VdbResource resource;
  QString transferId;
  QString path;       // 暂存文件的绝对路径
  QString importType; // well_head / well_stratification / time_depth / well_deviation / well_log
  QString wellName;   // JSON 取首条 Well_Name；LAS 取头段 ~W 的 WELL（没写才是资源名）。导入前绑定检查用，
                      // 与导入器认井的规则一致
  QString wellboreName;
  QString crs;        // 井头表里坐标所在的坐标系（空 = 定不出来）；导入时随表交给导入器
  VdbDownloadReceipt receipt;
};

class VdbExchangeWorkflow : public QObject {
  Q_OBJECT
public:
  VdbExchangeWorkflow(VdbEngine *engine, FolderImportWorkflow *importer, PaleoTaskService *tasks,
                      VdbTransferStore *store, QObject *parent = nullptr);
  ~VdbExchangeWorkflow() override;

  VdbConnectionSettings settings() const;
  // 验证并（可选）保存连接设置，再读两个方向的数据集目录，报告授权数量与当前用户。
  // save 为 false 只验证不保存，给连接对话框的“验证连接”用。走交互通道，不会被传输阻塞。
  qint64 applySettings(const VdbConnectionSettings &settings, bool save,
                       const std::function<void(const VdbError &, const VdbCatalogSnapshot &)> &done);
  qint64 loadCatalog(const std::function<void(const VdbCatalogSnapshot &, const VdbError &)> &done);
  // 回调多一个 total：平台的资源总数，没给时是 -1（分页用）。一次查询只针对一个对象类型。
  qint64 loadResources(const VdbResourceQuery &query,
                       const std::function<void(const QVector<VdbResource> &, qint64 total, const VdbError &)> &done);
  // 记住下载页上次的筛选（写应用设置，下次读目录时带回）。视图经它转交，不直接碰 QSettings。
  void rememberLastSelection(const VdbLastSelection &last);

  // 传输通道：申请转换、轮询、取文件、解码、转表格；回到界面线程后导入、写 extra 与传输记录。
  // 返回作业号，同时在任务面板登记一个任务。没有打开的工程时返回 0 并发出一条失败结果。
  qint64 downloadAndImport(const VdbDownloadRequest &request);
  void cancel(qint64 jobId);

  void setProject(ProjectDataFacade *project, DataCatalog *catalog, bool hasGeoreference = false,
                  const QString &projectCrs = QString(), quint64 projectSession = 0);
  void projectAboutToClose(); // 设计 §14 U4：取消传输，等当前作业结束，关存储
  bool hasProject() const;
  bool projectHasGeoreference() const;
  QString projectCrs() const;
  VdbTransferStore *store() const;

signals:
  void settingsChanged();
  void transfersChanged();
  void downloadFinished(qint64 jobId, const QVector<VdbDownloadResult> &results);
  void projectChanged();

protected:
  // 可替换落点：postJob 默认转调 engine->post；三个网关包装默认转调真实 VdbGateway。
  // 测试子类覆写网关包装即可放假平台，再覆写 postJob 在调用线程同步跑作业，不连模拟器。
  virtual qint64 postJob(VdbLane lane, const VdbEngine::Job &job, const VdbEngine::Done &done);
  virtual VdbError requestDownload(VdbGateway &gateway, const QString &bot, const QString &typeId,
                                   const QStringList &resourceIds, QVector<VdbDownloadLog> *out);
  virtual VdbError statuses(VdbGateway &gateway, const QStringList &logIds,
                            QVector<VdbExchangeStatus> *out);
  virtual VdbError download(VdbGateway &gateway, const QString &fileId, const QString &destination,
                            VdbDownloadReceipt *receipt);
  virtual bool decodeRecords(const QString &typeCode, const QString &path, QVector<VdbWireRecord> *records,
                             QString *error);
  virtual VdbError catalogIdentity(VdbGateway &gateway, const VdbConnectionSettings &settings,
                                   VdbCatalogSnapshot *snapshot);
  virtual VdbError catalogDatasets(VdbGateway &gateway, bool upload, const QString &packageId,
                                   QVector<VdbDataset> *out);
  virtual VdbError catalogObjects(VdbGateway &gateway, const QString &bot, QVector<VdbChoice> *out);
  virtual VdbError catalogCoordinateSystems(VdbGateway &gateway, QVector<VdbCrs> *out);
  virtual VdbError resourcePage(VdbGateway &gateway, const VdbResourceQuery &query,
                                QVector<VdbResource> *out, qint64 *total);
  // tableMappings：按文件给导入器的表映射（井头表的坐标系，crs）。
  virtual void importFiles(PaleoTask *task, const QStringList &paths, const QMap<QString, QString> &overrides,
                           const QMap<QString, QVariantMap> &tableMappings,
                           const std::function<bool()> &projectStillCurrent, const FolderRowResultSink &done);
  virtual void saveLastSelection(const VdbLastSelection &last);

private:
  struct DownloadJob {
    DownloadJob();
    ~DownloadJob();
    VdbDownloadRequest request;
    quint64 generation = 0;
    QPointer<PaleoTask> task;
    std::unique_ptr<QTemporaryDir> staging; // 工程卷上的暂存目录
    QVector<VdbStagedFile> staged;
    QHash<QString, QString> transferIds; // resourceId → 传输记录 id
    QVector<VdbDownloadResult> results;
    VdbError completionError;
  };

  VdbError runDownload(const std::shared_ptr<DownloadJob> &job, VdbGateway &gateway,
                       const VdbJobContext &context); // 传输通道线程；只碰 job 与 gateway
  VdbError readCatalogSnapshot(VdbGateway &gateway, const VdbConnectionSettings &settings,
                               VdbCatalogSnapshot *snapshot);
  qint64 postTrackedJob(VdbLane lane, const VdbEngine::Job &job, const VdbEngine::Done &done);
  void importStaged(qint64 jobId);                              // 界面线程
  void finishJob(qint64 jobId, const QString &taskError = QString());
  void stopJobs(bool destroying);
  void failSetup(const std::shared_ptr<DownloadJob> &job, const QString &message);
  void settleTransfer(const QString &transferId, VdbTransferStage stage, const QString &errorType,
                      const QString &errorText);

  QPointer<VdbEngine> m_engine;
  QPointer<FolderImportWorkflow> m_importer;
  QPointer<PaleoTaskService> m_tasks;
  QPointer<VdbTransferStore> m_store;
  QPointer<ProjectDataFacade> m_project;
  QPointer<DataCatalog> m_catalog;
  VdbConnectionSettings m_settings;
  bool m_hasGeoreference = false;
  QString m_projectCrs;
  bool m_closing = false;
  bool m_destroying = false;
  quint64 m_projectGeneration = 0;
  quint64 m_projectSession = 0;
  QSet<qint64> m_pendingJobs;
  int m_posting = 0;
  QHash<qint64, std::shared_ptr<DownloadJob>> m_jobs;
};

} // namespace paleo::vdb
