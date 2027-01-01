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
#include <optional>

#include "../domain/importrows.h"
#include "../domain/result.h"
#include "../domain/vdbtypes.h"
#include "../services/vdbengine.h"
#include "../services/vdbsettings.h"
#include "vdbbatchprogress.h"

class DataCatalog;
class FolderImportWorkflow;
class PaleoTask;
class PaleoTaskService;
class ProjectDataFacade;
class QTemporaryDir;
struct PaleoGeoreference;

namespace paleo::vdb {

class VdbEngine;
class VdbTransferStore;

// 目录快照：重开面板时用它恢复上次的筛选。
struct VdbCatalogSnapshot {
  QVector<VdbChoice> sources;        // 来源软件
  QVector<VdbPackage> packages;      // 数据上传记录
  qint64 packagesTotal = 0;          // 上传记录总数
  QVector<VdbProject> projects;      // 平台项目列表
  QVector<VdbChoice> workAreas;      // 工区列表
  QVector<VdbChoice> objects;        // 对象（井/井筒）
  QVector<VdbCrs> coordinateSystems;
  QVector<VdbDataset> datasets;       // 下载侧数据集（按 bot 展开后的行）
  QVector<VdbDataset> uploadDatasets; // 上传侧数据集（按 bot 展开后的行）
  VdbLastSelection lastSelection;
  QString loginName;
  QString currentSoftware;            // 当前配置的专业软件代码（上传页默认选中）
  QVector<VdbChoice> relatedSoftware; // 可直发的目标软件（上传页头）
  QVector<VdbDeptNode> deptTree;      // 组织架构树（按人员 / 按部门）
  QStringList receivers;              // 接收人用户名（扁平化）
  VdbError directDeliveryError;       // 上面两项没取到时的原因。不算目录失败（下载不靠它们），上传页照实说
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

// 一次上传结束时每条数据的结局（通知与结果行用）。AwaitingResult：平台已受理，轮询停下了
// （提交受理之后取消），记录停在提交中或转换中，重试只是重新轮询。
enum class VdbUploadOutcome { Succeeded, Failed, Cancelled, NeedsReview, AwaitingResult };
struct VdbUploadResult {
  QString transferId, resourceId, resourceName, wellName;
  VdbUploadOutcome outcome = VdbUploadOutcome::Failed;
  QString message;   // 失败、待核对的原因；其余为空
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
  qint64 loadPackages(int current, int size, const QString &software, const QString &creator,
                      const std::function<void(const QVector<VdbPackage> &, qint64 total, const VdbError &)> &done);
  qint64 loadDatasets(bool upload, const QString &packageId, const QString &relatedSoftwareId,
                      const std::function<void(const QVector<VdbDataset> &, const VdbError &)> &done);
  qint64 loadObjects(const QString &bot, const QString &projectId, const QString &keyword,
                     const std::function<void(const QVector<VdbChoice> &, const VdbError &)> &done);
  qint64 loadWorkAreas(const QString &keyword,
                       const std::function<void(const QVector<VdbChoice> &, const VdbError &)> &done);
  qint64 searchCoordinateSystems(bool byCode, const QString &keyword,
                                 const std::function<void(const QVector<VdbCrs> &, const VdbError &)> &done);
  // 回调多一个 total：平台的资源总数，没给时是 -1（分页用）。一次查询只针对一个对象类型。
  qint64 loadResources(const VdbResourceQuery &query,
                       const std::function<void(const QVector<VdbResource> &, qint64 total, const VdbError &)> &done);
  // ---- VDB V2.8 扩展接口异步编排（§4.14 / §4.16~4.18 / §4.20~4.24）----
  qint64 loadAllPackages(int current, int size, const QString &software, const QString &creator,
                         const std::function<void(const QVector<VdbPackage> &, qint64 total, const VdbError &)> &done);
  qint64 loadSynergisticResources(const QString &packageId, int current, int size,
                                  const QString &source, const QString &creator,
                                  const std::function<void(const QVector<VdbResource> &, qint64 total, const VdbError &)> &done);
  qint64 loadDatasetMappings(const QString &scenarioId, const QString &software, const QString &version,
                             const std::function<void(const QVector<VdbDatasetMapping> &, const VdbError &)> &done);
  qint64 loadDataItemMappings(const QStringList &mappingIds,
                              const std::function<void(const QVector<VdbDataItemMapping> &, const VdbError &)> &done);
  qint64 pushToSoftware(const VdbPushToSoftwareRequest &request,
                        const std::function<void(bool accepted, const VdbError &)> &done);
  qint64 loadPushStatuses(const QString &pushDataBatchId,
                          const std::function<void(const QVector<VdbPushResourceStatus> &, const VdbError &)> &done);
  qint64 generateVdbTicket(const QString &bearerToken, const QString &software, const QString &softwareVersion,
                           const std::function<void(const QString &ticket, const VdbError &)> &done);
  qint64 decryptLocalTicket(const QString &ticket,
                            const std::function<void(const VdbTicketUser &, const VdbError &)> &done);
  qint64 uploadLargeFile(const QString &localPath, const QString &fileName, qint64 partBytes,
                         const QString &existingFileId,
                         const std::function<void(const QString &fileId, const VdbError &)> &done);
  qint64 previewDownloads(const VdbDownloadRequest &request,
                          const std::function<void(const QVector<VdbPreviewFile> &, const VdbError &)> &done);
  // 记住下载页上次的筛选（写应用设置，下次读目录时带回）。视图经它转交，不直接碰 QSettings。
  void rememberLastSelection(const VdbLastSelection &last);

  // 传输通道：申请转换、轮询、取文件、解码、转表格；回到界面线程后导入、写 extra 与传输记录。
  // 返回作业号，同时在任务面板登记一个任务。没有打开的工程时返回 0 并发出一条失败结果。
  qint64 downloadAndImport(const VdbDownloadRequest &request);
  void cancel(qint64 jobId);

  // ---- 上传 ----
  // 当前工程里一口井的一类数据能不能上传（设计 §5.4、§6.3）。reason 是给用户看的原因，可上传时为空。
  struct Uploadable {
    QString wellId, wellName, wellboreName, dataset; // dataset = VDB_1 / VDB_3 / VDB_4 / VDB_16 / VDB_5
    QString displayName;
    bool available = false;
    QString reason;
  };
  // 在工程线程上调用。没有打开的工程时返回 `vdb_project_not_open`。
  paleo::Result<QVector<Uploadable>> listUploadable() const;

  // 一条待上传的数据。井筒名、地层级别是必填的预填值，层底 MD 是预填或用户补填的，都可以改。
  struct UploadItemInput {
    QString wellId, wellName, wellboreName, dataset;
    QString displayName;  // 清单里显示的名字：井名加数据名；测井是文件名
    QString objectName; // 平台上的对象名称；空 = 用井名
    QString workArea;   // 工区；空 = 不写
    QString versionId;  // 仅测井：上传哪一个测井文件；空 = 该井的主文件
    double bottomMd = 0; // 仅分层：没补上层底的层统一用这个层底
    bool hasBottomMd = false;
    QString strataLevel = QStringLiteral("组"); // 仅分层
    QStringList unfilledLayers; // 仅分层：预填之后仍然没有层底的层名（上传页据此点名要补的层）
    qint64 bytes = 0;           // 测井：原件的大小。其余数据集的文件在传输线程里才生成，事先没有大小
    QString objectType;         // 对象类型（如 井筒 / well）
    QString projectName;        // 所属项目名称
    QString filePath;           // 本地文件路径（测井为源文件路径；结构化为预览/导出文件名）
    QString description;        // 资源描述
    QString crs;                // 显式指定的坐标系
  };
  struct UploadPreparation {
    QVector<UploadItemInput> items;
    QStringList blockers; // 没补齐的必填项，例如“井 A-1 分层：缺层底 MD”；非空时不能提交
    QStringList refused;  // 选好之后已经传不了的条目，例如“井 A-1：没有分层”；进不了清单，不挡其余的
  };
  // 把选中的条目展开成清单（一口井的测井有几个文件就是几条），带上预填值和没补齐的必填项。
  UploadPreparation prepareUpload(const QVector<Uploadable> &chosen) const;
  // 按当前工程全部可上传项展开清单（上传页勾选左侧数据集树时立即加载本地数据）。
  UploadPreparation prepareAllUploadable() const;

  // 提交前必须经过确认（设计 §14 U6）：confirmed 为 false 时不做任何上传，返回 0。
  // receiverSoftware 是直发目标软件的编号，空 = 常规回传；直发时 receivers 是接收人用户名。
  // 返回作业号，同时登记一个任务；结束时发 uploadFinished。
  qint64 upload(const QVector<UploadItemInput> &items, const QString &receiverSoftware,
                const QStringList &receivers, bool confirmed);
  // 从传输记录的阶段继续：已上传的文件不重传，已受理的只重新轮询，结果待核对的是重新提交。
  qint64 retryUpload(const QStringList &transferIds);
  // “结果待核对”的记录，用户在平台侧核对之后的两个操作（设计 §5.5）。platformReceived 为 true：
  // 标记上传成功；为 false：确认平台未收到，沿用资源号和文件号重新提交（返回作业号）。
  qint64 resolveNeedsReview(const QString &transferId, bool platformReceived);
  // 预览：把这一条将要上传的文件生成到临时目录，取回开头的文本（JSON 或 LAS）。在工程线程上调用；
  // 不上传、不登记传输记录。读不出内容时返回结构化错误。
  paleo::Result<QString> previewUpload(const UploadItemInput &item) const;
  QVector<VdbPreviewFile> previewUploads(const QVector<UploadItemInput> &items) const;

  // georeference：工程的地理配准。没有经纬度的井位靠它由 X、Y 正算经纬度；传指针，编排留一份副本。
  void setProject(ProjectDataFacade *project, DataCatalog *catalog, bool hasGeoreference = false,
                  const QString &projectCrs = QString(), quint64 projectSession = 0,
                  const PaleoGeoreference *georeference = nullptr);
  // 工程关闭或切换后调用（设计 §14 U4）：取消传输，等当前作业结束，关存储；在途的上传按阶段归位（设计 §7）。
  void projectAboutToClose();
  bool hasProject() const;
  bool projectHasGeoreference() const;
  QString projectCrs() const;
  QString projectName() const;
  VdbTransferStore *store() const;

  // 一条上传项要写进出站文件的全部内容：在工程线程上从工程读好，传输线程只拿它写文件。
  // 只放普通值：适配器的行类型在 io 层，不出现在这个头里。
  struct OutboundLayer {
    QString name;
    double topMd = 0, bottomMd = 0; // bottomMd 为 NaN = 这一层还没有层底
    bool hasTvd = false;
    double tvd = 0;
  };
  struct OutboundStation {
    double md = 0, incl = 0, azim = 0;
  };
  struct OutboundSample {
    double twtMs = 0, tvdss = 0;
    bool hasTvd = false, hasMd = false;
    double tvd = 0, md = 0;
  };
  struct OutboundSource {
    QString typeCode, well, wellbore, crs; // crs：井头的 Horizontal_coordinate_system
    bool geographic = false;              // 井位坐标是度：只写经纬度，不写 X、Y 和坐标系
    double longitude = qQNaN(), latitude = qQNaN();
    bool hasHead = false; // 井头：x、y、kb、td 里 NaN = 没有；wellType 空 = 没有
    double x = qQNaN(), y = qQNaN(), kb = qQNaN(), td = qQNaN();
    QString wellType;
    QString strataLevel;         // 分层：所有层的级别
    double bottomFill = qQNaN(); // 分层：没补上层底的层统一用的层底；NaN = 没补
    QVector<OutboundLayer> layers;
    QVector<OutboundStation> stations;
    QVector<OutboundSample> samples;
    QString logPath, logName; // 测井：原文件与它在平台上的文件名；logPath 空 = 不是测井原件
    bool logIsLas = false;
    QString assetPath;        // 扩展资产原件（属性表/断层/断层多边形/层位/地震体/子波）
    std::shared_ptr<const PaleoGeoreference> georef; // 发起时拷贝的大地参考（供资产经纬度正算）
  };

  // 有没有在途的上传作业（含只重新轮询的）。
  bool uploadBusy() const;
  // 这条传输记录属于哪个在途作业（下载或上传）；0 = 不在途。记录页据此定哪一行可以取消、哪一行可以重试。
  qint64 jobOfTransfer(const QString &transferId) const;

  // 设置保存完成后由本对象自己通知；异步完成回调只调这个入口，不越权 emit。
  void notifySettingsChanged() { emit settingsChanged(); }

signals:
  void settingsChanged();
  void transfersChanged();
  void downloadProgress(qint64 jobId, int completed, int total, int succeeded, int failed, const QString &detail);
  void downloadBatchProgress(const VdbBatchProgressSnapshot &snapshot);
  void downloadFinished(qint64 jobId, const QVector<VdbDownloadResult> &results);
  void uploadBatchProgress(const VdbBatchProgressSnapshot &snapshot);
  void uploadFinished(qint64 jobId, const QVector<VdbUploadResult> &results);
  void projectChanged();

protected:
  // 可替换落点：postJob 默认转调 engine->post；三个网关包装默认转调真实 VdbGateway。
  // 测试子类覆写网关包装即可放假平台，再覆写 postJob 在调用线程同步跑作业，不连模拟器。
  virtual qint64 postJob(VdbLane lane, const VdbEngine::Job &job, const VdbEngine::Done &done);
  // 批量传输（下载取文件与上传传文件）最大并发线程数；测试夹具可覆写为 1 以兼容单线程假平台。
  virtual int transferConcurrency() const { return kDefaultTransferConcurrency; }
  virtual VdbError requestDownload(VdbGateway &gateway, const QString &bot, const QString &typeId,
                                   const QStringList &resourceIds, QVector<VdbDownloadLog> *out);
  virtual VdbError requestDownloadWithCrs(VdbGateway &gateway, const QString &bot, const QString &typeId,
                                          const QVector<VdbResource> &resources, const QString &crs,
                                          QVector<VdbDownloadLog> *out);
  virtual QString resolveWireCrs(VdbGateway &gateway, const QString &crs, QHash<QString, QString> *cache);
  virtual VdbError statuses(VdbGateway &gateway, const QStringList &logIds,
                            QVector<VdbExchangeStatus> *out);
  virtual VdbError download(VdbGateway &gateway, const QString &fileId, const QString &destination,
                            VdbDownloadReceipt *receipt);
  virtual paleo::VoidResult decodeRecords(const QString &typeCode, const QString &path,
                                          QVector<VdbWireRecord> *records);
  virtual VdbError catalogIdentity(VdbGateway &gateway, const VdbConnectionSettings &settings,
                                   VdbCatalogSnapshot *snapshot);
  virtual VdbError catalogPackages(VdbGateway &gateway, int current, int size, const QString &software,
                                   const QString &creator, QVector<VdbPackage> *out, qint64 *total);
  virtual VdbError catalogProjects(VdbGateway &gateway, int current, int size, const QString &name,
                                   QVector<VdbProject> *out, qint64 *total);
  virtual VdbError catalogWorkAreas(VdbGateway &gateway, const QString &keyword, QVector<VdbChoice> *out);
  virtual VdbError catalogDatasets(VdbGateway &gateway, bool upload, const QString &packageId,
                                   QVector<VdbDataset> *out);
  virtual VdbError catalogDatasetsForSoftware(VdbGateway &gateway, bool upload, const QString &packageId,
                                              const QString &relatedSoftwareId, QVector<VdbDataset> *out);
  virtual VdbError catalogObjects(VdbGateway &gateway, const QString &bot, QVector<VdbChoice> *out);
  virtual VdbError catalogObjectsFor(VdbGateway &gateway, const QString &bot, const QString &projectId,
                                     const QString &keyword, QVector<VdbChoice> *out);
  virtual VdbError catalogCoordinateSystems(VdbGateway &gateway, QVector<VdbCrs> *out);
  virtual VdbError catalogCoordinateSystemsQuery(VdbGateway &gateway, bool byCode, const QString &keyword,
                                                 QVector<VdbCrs> *out);
  virtual VdbError catalogRelatedSoftware(VdbGateway &gateway, QVector<VdbChoice> *out);
  virtual VdbError catalogReceivers(VdbGateway &gateway, QStringList *out);
  virtual VdbError catalogDeptTree(VdbGateway &gateway, QVector<VdbDeptNode> *out);
  virtual VdbError resourcePage(VdbGateway &gateway, const VdbResourceQuery &query,
                                QVector<VdbResource> *out, qint64 *total);
  // tableMappings：按文件给导入器的表映射（井头表的坐标系，crs）。
  virtual void importFiles(PaleoTask *task, const QStringList &paths, const QMap<QString, QString> &overrides,
                           const QMap<QString, QVariantMap> &tableMappings,
                           const std::function<bool()> &projectStillCurrent, const FolderRowResultSink &done);
  virtual void saveLastSelection(const VdbLastSelection &last);
  // ---- 上传的可替换落点（同上：测试子类放的就是假平台）----
  // 达到该字节数时自动切换为 V2.8 §4.14 分片续传（默认 4,000,000,000 B / 20 MiB 分片）。
  virtual qint64 ordinaryUploadLimit() const { return 4'000'000'000LL; }
  virtual qint64 multipartChunkBytes() const { return 20LL * 1024 * 1024; }
  virtual VdbError uploadFile(VdbGateway &gateway, const QString &path, const QString &fileName,
                              QString *fileId);
  static VdbError uploadLargeFileWithGateway(VdbGateway &gateway, const QString &localPath,
                                             const QString &fileName, qint64 partBytes,
                                             const QString &existingFileId,
                                             const VdbJobContext &ctx, QString *outFileId);
  static QString outboundFileSuffix(const OutboundSource &source);
  static paleo::Result<QString> previewSeismicAsset(const QString &path);
  static paleo::VoidResult writeOutboundAsset(const OutboundSource &source, const QString &path);
  virtual VdbError validateSubmission(VdbGateway &gateway, const QVector<VdbUploadItem> &items,
                                      const QStringList &receivers, const QString &relatedSoftwareId);
  virtual VdbError submitUpload(VdbGateway &gateway, const QVector<VdbUploadItem> &items,
                                const QStringList &receivers, const QString &relatedSoftwareId,
                                QStringList *logIds);
  // 出站文件的两步：从工程读出一条上传项的内容（工程线程）；把它写成平台要的文件（传输线程）。
  // outboundSource 失败时为空值并写明 reason；writeOutbound 返回结构化错误。
  virtual std::optional<OutboundSource> outboundSource(const UploadItemInput &item, QString *reason) const;
  virtual paleo::VoidResult writeOutbound(const OutboundSource &source, const QString &path) const;

private:
  struct DownloadJob {
    DownloadJob();
    ~DownloadJob();
    VdbDownloadRequest request;
    VdbConnectionSettings settings;
    int concurrency = kDefaultTransferConcurrency;
    quint64 generation = 0;
    QPointer<PaleoTask> task;
    std::unique_ptr<QTemporaryDir> staging; // 工程卷上的暂存目录
    QVector<VdbStagedFile> staged;
    QHash<QString, QString> transferIds; // resourceId → 传输记录 id
    QVector<VdbDownloadResult> results;
    VdbError completionError;
    VdbBatchProgressTracker batch;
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

  // ---- 上传（实现在 vdbexchangeworkflow_upload.cpp、_prefill.cpp）----
  struct UploadJob;
  struct UploadItem;
  struct UploadOutcome;
  // 传输通道线程：生成、上传、校验、分批提交；轮询。只碰 job 与 gateway。记录的改动不直接落笔，
  // 经 job->outcomes 带回工程线程统一写（同一轮里的先后也就有了确定的次序）。
  VdbError runUpload(const std::shared_ptr<UploadJob> &job, VdbGateway &gateway, const VdbJobContext &context);
  VdbError pollUpload(const std::shared_ptr<UploadJob> &job, VdbGateway &gateway, const VdbJobContext &context);
  // 发提交阶段或轮询阶段的作业。key：作业回来时按它找得到这一份（工程线程上把作业号换成登记号）。
  qint64 postUploadPhase(const std::shared_ptr<UploadJob> &job, bool poll, const std::shared_ptr<qint64> &key);
  qint64 startUpload(const std::shared_ptr<UploadJob> &job); // 发一个上传作业，返回作业号
  void continueUpload(qint64 key, const VdbError &error); // 工程线程：作业回来后落记录，再决定下一步
  // 作业里各条的记录翻成结果行；停在提交之前的条目按这一趟的结局落笔（setupFailure 非空 = 发起不成）。
  QVector<VdbUploadResult> uploadResults(const std::shared_ptr<UploadJob> &job, const QString &setupFailure);
  // 记录落笔的两个入口。applyOutcome（工程线程）把一条的进展或结局写进记录；publishOutcome 在传输
  // 线程调用，把进展拷下来排到工程线程再写。
  void applyOutcome(const QString &transferId, const UploadOutcome &outcome);
  void publishOutcome(const std::shared_ptr<UploadJob> &job, const QString &transferId);
  void finishUploadJob(qint64 key, const QString &taskError);
  void failUploadSetup(const std::shared_ptr<UploadJob> &job, const QString &message);
  // UploadJob / UploadItem 的定义只在 _upload.cpp 里。主文件里的几处（进度、取消、停作业）经下面
  // 三个入口看在途的上传作业，不碰作业内部。
  bool uploadProgress(qint64 engineJobId, const QString &text, qint64 done, qint64 total); // 对上了哪一条就返回 true
  bool cancelUploadJob(qint64 jobId); // 是上传作业的号才处理，返回 true
  QVector<qint64> uploadEngineJobs() const; // 在途上传作业当前阶段的引擎作业号（都大于 0）
  QVector<QPointer<PaleoTask>> uploadTasks() const;
  qint64 uploadJobOfTransfer(const QString &transferId) const; // 带着这条记录的在途上传作业号；0 = 没有
  // 按传输记录重建上传项（重试、核对用）；没有可继续的记录时返回 `vdb_not_found`。
  paleo::Result<QVector<UploadItem>> uploadItemsFromRecords(const QStringList &transferIds) const;

  QPointer<VdbEngine> m_engine;
  QPointer<FolderImportWorkflow> m_importer;
  QPointer<PaleoTaskService> m_tasks;
  QPointer<VdbTransferStore> m_store;
  QPointer<ProjectDataFacade> m_project;
  QPointer<DataCatalog> m_catalog;
  VdbConnectionSettings m_settings;
  bool m_hasGeoreference = false;
  QString m_projectCrs;
  std::shared_ptr<const PaleoGeoreference> m_georeference; // 工程地理配准的副本；空 = 没有
  bool m_closing = false;
  bool m_destroying = false;
  quint64 m_projectGeneration = 0;
  quint64 m_projectSession = 0;
  QSet<qint64> m_pendingJobs;
  int m_posting = 0;
  QHash<qint64, std::shared_ptr<DownloadJob>> m_jobs;
  QHash<qint64, std::shared_ptr<UploadJob>> m_uploadJobs;
};

} // namespace paleo::vdb
