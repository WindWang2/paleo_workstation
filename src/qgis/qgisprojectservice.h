// 层：QGIS 封装
#pragma once
#include "domain/paleoexport.h"
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>
#include <functional>
#include <QFuture>
#include <memory>

#include "../metadata/layermanifest.h"
#include "../metadata/paleoprojectfile.h"

#include <optional>

class QgsProject;
struct ProjectLoadState;
class PaleoTaskService;
class QgisEditingService;

// P0 spine service — owns QgsProject open/save. Never write .qgz directly:
// writes are sequenced by PaleoProjectStore (gpkg commit -> .qgz backup -> atomic .qgz write).
// Lazy loading: the project file persists the DECLARED layer set (manifest), not just
// instantiated layers — uninstantiated layers serialize as placeholder references (§37).
class PALEO_DATA_GIS_EXPORT QgisProjectService : public QObject
{
  Q_OBJECT
  public:
    explicit QgisProjectService(QObject *parent = nullptr);
    ~QgisProjectService() override;

    QgsProject *project() const;                    // never null after open/create
    // 编辑中且已修改的矢量图层审查（#1387/#1389 关窗检查链用）——枚举细节
    //（mapLayers/qobject_cast/isEditable/isModified）收在 qgis 封装内，
    // 视图侧只拿 id+name 做三选一展示，不出现 Qgs 符号（qgis_spread 闸）。
    struct DirtyEditableLayer {
      QString id;
      QString name;
      QString paleoLayerId;  // customProperty("paleoLayerId")——草稿重试复核键，与图层 id 不同
    };
    QList<DirtyEditableLayer> dirtyEditableVectorLayers() const;
    // 工程级脏状态（QgsProject::isDirty 的无 Qgs 符号封装）：版面/样式/图层树/
    // 工程属性等只存 .qgz 的改动也计入，与窗口标题 [*] 同口径。
    bool isProjectDirty() const;
    bool openProject(const QString &qgzPath);       // resolves manifest placeholders on demand
    bool openProjectAsync(const QString &input);
    // Called on the owner thread to capture a worker-only preparation closure.
    // The worker receives a cancel predicate and must stop between stages.
    using OpenPreparation =
        std::function<std::function<void(const std::function<bool()> &cancelled)>(
            const QString &projectDir)>;
    OpenPreparation openPreparation() const { return m_openPreparation; }
    void setOpenPreparation(const OpenPreparation &prepare) { m_openPreparation = prepare; }
    // 旧工厂不接收谓词（工人闭包看不到取消）。适配后仍可登记，谓词被忽略。
    void setOpenPreparation(
        const std::function<std::function<void()>(const QString &projectDir)> &prepare);
    void cancelOpen();
    bool isOpening() const { return m_opening; }
    bool isBackgroundOpenRunning() const { return m_openFuture.isRunning(); }
    // #773：后台打开读取改跑 PaleoTaskService 的专用 workerPool（≤4 线程）
    // ——退出时 AppContext 的 shutdown 排空会清掉排队读取、等在飞读取，
    // 不再占 QtConcurrent 全局池；同时 cancelOpen() 取消 future，worker 经
    // promise.future().isCanceled() 协作退出。不设（测试壳）回落全局池。
    void setTaskService(PaleoTaskService *service) { m_taskService = service; }
    // 工程级编辑服务句柄（AppContext 装配）：原生图层右键「切换编辑状态」等
    // 动作经它统一走 busy 标记/单写队列；未注入（测试壳）时为空，调用方回退
    // 裸图层编辑。
    void setEditingService(QgisEditingService *service) { m_editingSvc = service; }
    QgisEditingService *editingService() const { return m_editingSvc; }
    bool createProject(const QString &qgzPath);
    bool writeProject();                            // atomic temp+rename via store ordering
    QString projectPath() const;
    QStringList lastErrors() const { return m_errors; }

    // 工程级地理配准（project.paleo 的 georeference 节；.qgz 内嵌副本兜底）。
    // 打开/新建/关闭时重置；无配准工程为 nullopt。设置侧走 writeProjectFile
    //（工程清单是权威），本服务在 writeProject 时把它镜像进 QgsProject 自定义
    // 属性（paleo/georeference）随 .qgz 持久化。
    const std::optional<PaleoGeoreference> &georeference() const { return m_georeference; }
    void setGeoreference(const PaleoGeoreference &reference);
    void clearGeoreference();
    // 工程还没有配准时，采用工区模型里已确认的米制 EPSG，保证 QGIS 来源可转换。
    void adoptConfirmedGeoreference(const QString &projectDir);
    const PaleoProjectFile &mapConfiguration() const { return m_mapConfiguration; }
    static bool validateMapReference(const PaleoProjectFile &configuration, QString *error);
    bool updateMapConfiguration(const PaleoProjectFile &configuration, QString *error = nullptr);
    void setReadOnly(bool readOnly) { m_readOnly = readOnly; }
    bool isReadOnly() const { return m_readOnly; }
    void setWritableProjectRoot(const QString &root) { m_writableProjectRoot = root; }
    QString writableProjectRoot() const { return m_writableProjectRoot; }
    bool allowsProjectWritesAt(const QString &directory) const;
    QString projectEntryPath() const { return m_entryPath.isEmpty() || m_path.isEmpty() ? m_path : m_entryPath; }

    // 关闭当前工程（#152/#153）：发 projectAboutToClose → clear() → 清路径
    // → 发 projectClosed。未打开工程时为空操作。关闭后 writeProject() 拒写
    // （路径为空），不会再把空工程覆盖到任何 .qgz 上。
    void closeProject();

    // 工程会话序号：每次成功 open/create/close 自增。注意：此序号目前**无
    // 框架消费**——在途任务的过期防线在 JobRunner（比对 PaleoTask::session()
    // 与 PaleoTaskService::session()，#235）。新增非 JobRunner 的登记型回调
    // 时如需同款防线，在此自行比对，勿假设已有机制兜底。
    quint64 sessionId() const { return m_sessionId; }

    // 打开闸门（#152）：openProject/createProject 在任何读写（含清单收养、
    // m_project->read/clear）之前调用。返回 false = 拒绝打开，当前工程原样
    // 保留（不发 projectAboutToClose，不动 m_path）；*cancelled = true 表示
    // 用户主动取消（调用方据 lastOpenCancelled() 不弹错误框）。
    // creating = createProject 路径（锁冲突时不提供只读降级）。
    // *readOnly 描述即将打开的工程，由服务在成功接管时应用。
    using OpenGate = std::function<bool( const QString &projectDir, bool creating,
                                         QString *error, bool *cancelled, bool *readOnly )>;
    void setOpenGate( const OpenGate &gate ) { m_openGate = gate; }
    bool lastOpenCancelled() const { return m_lastOpenCancelled; }

    // §37 projection hook: when set, writeProject() embeds the provider's
    // declared set into the .qgz (ManifestProjection custom property) so the
    // saved file describes all declarations, not just instantiated layers.
    // Wire e.g. to QgisLayerService::tryDeclared() / LayerManifest::readAll().
    // Provider must report read failure (false + error) — an empty set would
    // otherwise be indistinguishable from a legitimately empty manifest and
    // silently drop every declaration on write.
    void setDeclarationProvider(const std::function<bool(QVector<LayerDeclaration> *, QString *)> &provider);
    QString readProjectEntry(const QString &scope, const QString &key) const;
    void writeProjectEntry(const QString &scope, const QString &key, const QString &value);
    void removeProjectEntry(const QString &scope, const QString &key);

  signals:
    // 即将替换/关闭当前工程（只在已有工程时发）：面板清工程作用域状态、
    // 在途任务取消——此刻旧工程的 QgsProject/catalog 仍完整可读。
    void projectAboutToClose();
    void projectClosed();
    // 工程路径与原生图层已就绪；组装根在 projectOpened 通知视图之前重绑目录和存储。
    void projectContextRequested(const QString &path);
    void projectOpened(const QString &path);
    void projectWritten(const QString &path);
    void openActiveChanged(bool active);
    void openProgress(int percent, const QString &status);
    void openFinished(bool success);
    void openAborted(); // 取消接管；后台读写结束后才能释放工程锁
    void openWorkerFinished();
    void mapConfigurationChanged();
    // 转发 QgsProject::isDirtyChanged（工程实例随服务常驻，构造时一次性接线）。
    void projectDirtyChanged(bool dirty);

  private:
    void adoptBackgroundOpen(const std::shared_ptr<ProjectLoadState> &state, quint64 generation, int phase);
    bool runGate( const QString &projectDir, bool creating, bool &readOnly );
    void notifyAboutToClose();
    bool finishSynchronousOpen();
    void failAfterClose();
    void applyMapConfiguration();
    bool prepareBasemapMembers(QString *error);

  QgsProject *m_project = nullptr;
  quint64 m_sessionId = 0;
  bool m_lastOpenCancelled = false;
  OpenGate m_openGate;
  QString m_path, m_entryPath, m_writableProjectRoot;
  QStringList m_errors;
  std::optional<PaleoGeoreference> m_georeference;
  PaleoProjectFile m_mapConfiguration;
  bool m_readOnly = false;
  std::function<bool(QVector<LayerDeclaration> *, QString *)> m_declarationProvider;
  bool m_opening = false;
  quint64 m_openGeneration = 0;
  QFuture<void> m_openFuture;
  std::shared_ptr<ProjectLoadState> m_pendingLoad;
  OpenPreparation m_openPreparation;
  PaleoTaskService *m_taskService = nullptr;
  QgisEditingService *m_editingSvc = nullptr;
};
