// 层：组装根
#include "appcontext.h"
#include "capabilityhostwiring.h"
#include "workflow/documentsession.h"
#include "io/areamodelpublication.h"
#include "io/areamodel.h"
#include "io/areamodel_conventions.h"
#include "../ai/chat/llmclient.h" // 方向51：LLM 配置 + 助手编排
#include "../ai/chat/llmkeystore.h"
#include "../ai/remotepredictconfig.h"
#include "../qgis/wellattributestore.h"
#include "../services/errorhub.h" // 方向64：统一错误通道
#include "../services/imagelod.h"
#include "../workflow/aichatcontroller.h"
#include "../workflow/mappingworkbench.h"
#include "../workflow/storagegovernancecontroller.h"
#include "../workflow/evidenceinteraction.h"
#include "../workflow/projectlayerrefresh.h"
#include "../workflow/welltrajectorylayer.h" // goal/well-trajectory 轨迹线层组装
#include "aiwiring.h"                        // 方向51：远端预测装配（唯一入口）
#include "onnxwiring.h"                      // 方向83：ONNX 模型注册表装配
#include <QFile>
#include <QTimer>
#include <QStandardPaths>
#include "../ai/onnxpredictionservice.h" // ORT-free header; instantiation is PALEO_HAVE_ORT-guarded
#if PALEO_HAVE_ORT
#include "../ai/modelregistry.h" // 注册表如实扫描（未装模型降级）
#include "../workflow/aiassistworkflow.h"
#endif
#include "../qgis/qgisruntime.h"
#include "../qgis/qgiscanvascontroller.h"
#include "../qgis/qgisprojectservice.h"
#include "../qgis/qgislayerservice.h"
#include "../qgis/qgislayerorganizer.h" // 图层树布局器：置顶共享 + 层位组
#include "../qgis/qgisprocessingservice.h"
#include "../qgis/qgiseditingservice.h"
#include "../qgis/qgisstyleservice.h"
#include "../services/toolavailability.h"
#include "../services/paleotaskservice.h"
#include "../services/previewdoc.h" // A-W1：共享预览门面（组装根拥有）
#include "../services/seismictaskservice.h" // A-W1：共享地震任务服务
#include "../services/petrophyscomputeservice.h" // #973：测井计算批任务服务（组装根持有）
#include "../services/scriptrunner.h"  // 方向68：Python 脚本运行服务
#include "../services/pythonrepl.h"    // 方向68：REPL 会话桥（实验性）
#include "../services/pythonenv.h" // #973 MAMCL 批：外部 Python 环境底座（组装根持有）
#include "../workflow/mamcltool.h" // #973 MAMCL 批：MAMCL 外部程序编排（组装根持有）
#include "../workflow/pythonconsolecontroller.h" // 方向68：脚本面编排
#include "../services/startuptrace.h" // goal/perf-systematize 簇1：启动分段打点
#include "../services/crashreport.h" // wave4：projectOpened → 报告头工程路径
#include "../domain/arearules.h"         // wave4 接线点：projectOpened → setProjectDir
#include "../linkage/selectioncontext.h"
#include "../linkage/seismicmaplink.h"
#include "../linkage/wellmaplink.h"
#include "../catalog/datacatalog.h"
#include "../metadata/paleoprojectstore.h"
#include "../metadata/projectlock.h"
#include "../metadata/layermanifest.h"
#include "../qgis/manifestprojection.h"
#include "../io/dataimportservice.h"
#include "../qgis/qgislayoutservice.h"
#include "../workflow/workflows.h"
#include "../workflow/wellsitingworkflow.h"
#include "../workflow/surfacegridding.h" // #973 批2：网格化/面运算共享编排
#include "../workflow/registration.h" // #973 批3：临时配准编排（组装根持有）
#include "../workflow/realizationworkflow.h" // #973 批4：realization 集合编排（组装根持有）
#include "../workflow/stratigraphyworkflow.h" // #973 stratigraphy 批：地层对比编排（组装根持有）
#include "../workflow/folderimport.h" // #973 project-open 批：文件夹导入编排（组装根持有）
#include "../workflow/projectopen.h" // #973 project-open 批：工程打开编排（组装根持有）
#include "../workflow/projectsetup.h" // #973 projectsetup 批：逐次工程设置编排工厂
#include "../workflow/datagraphworkflow.h" // #973 datagraph 批：资料图谱编排（组装根持有）
#include "../workflow/derivationworkflow.h" // #973 derivation 批：血缘查询编排（组装根持有）
#include "../workflow/faultinterpretationcontroller.h" // goal/fault-interpretation
#include "../services/projectdata.h"
#include "../workflow/mappingworkflow.h"
#include "../workflow/depthconversionworkflow.h"
#include "../workflow/propertymodelworkflow.h"
#include "../workflow/faciesmappingworkflow.h"
#include "../metadata/mapversionstore.h"
#include "../metadata/metastore.h"
#include "../workflow/mapversioncontroller.h"
#include <QApplication>
#include <QThread>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QScopedValueRollback>
#include <QFileInfo>
#include <QGuiApplication>
#include <QSet>
#include <QDebug>
#include "../ui/notifications/paleonotify.h" // 用户裁决确认统一出口（DESIGN.md 收敛契约）
#include <qgsproject.h>
#include <qgsmaplayer.h>
#include <qgsmessagelog.h>
#include <qgsvectorlayer.h>
#include <qgsmarkersymbol.h>
#include <qgsfillsymbol.h>
#include <qgssinglesymbolrenderer.h>
#include <qgspallabeling.h>
#include <qgsvectorlayerlabeling.h>
#include <qgstextformat.h>
// Composition root. QgisRuntime::initialize() must run before any Qgs*
// construction (it owns the QgsApplication), so it is the very first thing the
// ctor does; everything else hangs off `this` as a QObject child and dies in
// the dtor before QgisRuntime::shutdown().
struct AppProjectOpenData {
  QString directory;
  std::shared_ptr<DataCatalog> catalog;
  QStringList mappingBoundaries;
  QString mappingStamp;
  QString verifiedHorizonStamp;
  QByteArray wellsBytes, trajectoryBytes;
  bool wellsPrepared = false, trajectoriesPrepared = false;
#if PALEO_HAVE_ORT
  ModelRegistryScan models;
#endif
};

// Only final atomic publication touches the active directory. Preparation can
// be canceled without writing into a project whose lock has been released.
static bool publishPreparedLayer(const QString &path, const QByteArray &bytes)
{
  if (bytes.isEmpty()) return true;
  // 内容没变就不要重写：mtime 一变，井点提取会把仍有效的快照当成过期，
  // 结果表被清成「尚未提取」。
  QFile existing(path);
  if (existing.open(QIODevice::ReadOnly) && existing.readAll() == bytes)
    return true;
  if (!QDir().mkpath(QFileInfo(path).absolutePath())) return false;
  QSaveFile file(path); file.setDirectWriteFallback(false);
  return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

// Manifest: §37 declares the manifest the layer-set authority, persisted per
// project at "<qgz>.project.sqlite" (interim convention; the full
// metadata/project.sqlite layout from §4 lands with the store migration). A
// LayerManifest object exists from ctor — bound to an empty path, never opened
// — so QgisLayerService captures a permanently valid pointer. On
// projectOpened the object is copy-assigned in place to the real path
// (LayerManifest is a plain value type over a QString path, and the sqlite
// connection is looked up lazily per path in layermanifest.cpp), then opened.
namespace
{
  // Which AppContext instances performed the initialize() — mirrors the
  // file-scope guard pattern in qgiscanvascontroller.cpp so the header's
  // member set stays untouched. Only the initializing context shuts down.
  QSet<AppContext *> s_runtimeOwners;

  QString manifestPathFor(const QString &qgzPath)
  {
    return qgzPath + QStringLiteral(".project.sqlite");
  }

  QString gpkgPathFor(const QString &qgzPath)
  {
    const QFileInfo fi(qgzPath);
    return fi.absoluteDir().filePath(fi.completeBaseName() + QStringLiteral(".gpkg"));
  }
} // namespace

AppContext::AppContext(const QString &qgisPrefix, QObject *parent,
                       const std::function<void()> &applicationCreated)
  : QObject(parent)
{
  // QgsApplication is a QApplication: initialize() creates it, and it must be
  // the process's only Q(Core)Application. If some bootstrap already brought
  // the runtime up we are ready but do not own its shutdown.
  if (QgisRuntime::isInitialized())
  {
    m_ready = true;
  }
  else if (QgisRuntime::initialize(qgisPrefix, applicationCreated))
  {
    s_runtimeOwners.insert(this);
    m_ready = true;
  }

  if (!m_ready)
  {
    qWarning() << "AppContext: QgisRuntime not initialized (prefix" << qgisPrefix
               << ") — all service accessors will return nullptr";
    return;
  }
  // 判别力测试缝（goal/perf-systematize 簇1）：注入已知劣化进 qgis 初始化
  // 段——它是启动比率门 qgis_init_share 的分子，tst_startup_trace 用它证明
  // 门对真实进程劣化必红。产品路径不设此 env。
  if (const QByteArray inj = qgetenv("PALEO_STARTUP_INJECT_DELAY_MS"); !inj.isEmpty())
    QThread::msleep(qMax<qint64>(0, inj.toLongLong()));
  StartupTrace::mark(QStringLiteral("qgis_app_ready")); // QgsApplication+initQgis 完
  m_store = new PaleoProjectStore(this); m_taskSvc = new PaleoTaskService(m_store, this);
  paleo::imagelod::FullImageCache::shared().setTaskService(m_taskSvc);
  m_projectSvc = new QgisProjectService(this);
  // #773：后台工程读取走任务服务专用池（退出 shutdown 排空 + 取消联动），
  // 不占 QtConcurrent 全局池。
  m_projectSvc->setTaskService(m_taskSvc);

  // Deferred binding: constructed un-opened on an empty path; rebound (same
  // object, same pointer the layer service holds) when a project opens.
  m_manifest = new LayerManifest(QString()); m_layerSvc = new QgisLayerService(m_projectSvc, m_manifest, this);
  // 图层树布局器：声明驱动摆放（测区/测井置顶共享，层位构成组）。须在
  // 首个 instantiate 之前建好——legendLayersAdded 归位与图层上图同步发生。
  m_layerOrganizer = new QgisLayerOrganizer(m_projectSvc, m_layerSvc, this);

  // §37: every project write embeds the full declared layer set so
  // uninstantiated declarations survive the .qgz projection. The provider is
  // the error-reporting tryDeclared — a manifest read failure fails the write
  // instead of silently embedding an empty declaration set.
  m_projectSvc->setDeclarationProvider(
      [this](QVector<LayerDeclaration> *out, QString *error) {
        const QString target = manifestPathFor(m_projectSvc->projectPath());
        if (target == m_metaPath) return m_layerSvc->tryDeclared(out, error);
        // createProject writes the destination before projectContextRequested
        // binds its stores. An existing destination owns its own declarations.
        out->clear();
        return !QFileInfo::exists(target) || LayerManifest(target).readAll(out, error);
      });

  m_import = new DataImportService(m_store, this);
  m_folderImportWf = new FolderImportWorkflow(m_import, m_taskSvc, this); m_projectOpenWf = new ProjectOpenWorkflow(m_projectSvc, this);
  // A-W1（#974）：共享预览/地震服务收归组装根——主窗、数据预览、剖面 dock 与 3D 浏览
  // 经注入共用同一任务面与 256MiB 数据缓存（SgyDataCache 占用经 SeismicCacheBudgetAdapter
  // 纳入统一预算，A-W5）；窗口装配（main.cpp setSharedServices）只取用不重建；#973 测井计算批任务服务同归此处。
  m_seismicTaskSvc = new seismic::SeismicTaskService(m_taskSvc, 256, this);
  m_petroPhysSvc = new paleo::petrophys::PetroPhysTaskService(m_taskSvc, m_store, this);
  m_storageGovernance = new StorageGovernanceController(this); m_previewDoc = new PreviewDocService(m_import, this);
  m_previewDoc->setTaskService(m_taskSvc); m_previewDoc->setSeismicTaskService(m_seismicTaskSvc);
  m_dataGraphWf = new DataGraphWorkflow(this); m_derivationWf = new DerivationWorkflow(this);
  m_documentSession = new paleo::document::DocumentSession(m_store, m_taskSvc, this);
  m_capabilityHost = new paleo::capability::CapabilityHost(this); m_capabilityHost->setTaskService(m_taskSvc); configureCapabilityCallers(m_capabilityHost);
  m_capabilityHost->setBindingProvider([this] {
      return captureCapabilityBinding(m_documentSession,m_import->catalog(),m_projectLock.get(),m_selection,
                                      m_aiChat?m_aiChat->toolRunner():nullptr);
  });
  m_documentSession->setHostContextProvider([this] { return m_capabilityHost->context(); });
  connect(m_documentSession, &paleo::document::DocumentSession::sessionChanged,
          m_capabilityHost, &paleo::capability::CapabilityHost::invalidate);
  connect(m_import, &DataImportService::layerDeclared, this,
          [this](const LayerDeclaration &decl) {
            if (m_layerSvc) {
              QString derr;
              // declare 失败（清单冲突/来源被拒）不再静默吞掉——否则导入
              // 产物层静默不上图且无任何线索。与 project open 的告警同口径。
              if (!m_layerSvc->declare(decl, &derr))
                qWarning() << "AppContext: import layer declare failed:" << derr;
            }
          });

  m_canvasCtl = new QgisCanvasController(this);
  m_canvasCtl->setLayerResolver([this](const QString &layerId) -> QgsMapLayer * {
    return m_layerSvc ? m_layerSvc->instantiate(layerId, nullptr) : nullptr;
  });
  m_procSvc = new QgisProcessingService(m_store, this); m_procSvc->setProject(m_projectSvc->project());
  m_editSvc = new QgisEditingService(m_store, this); m_styleSvc = new QgisStyleService(this); m_toolSvc = new ToolAvailabilityService(m_store, this);
  // 方向64：统一错误通道——视图层 PaleoNotify 经 ErrorHub::global() 入账。
  m_errorHub = new ErrorHub(this); ErrorHub::installGlobal(m_errorHub);
  m_selection = new SelectionContext(this);

  // goal/fault-interpretation：断层解释编排器（存储值成员在 projectOpened
  // 重绑到本工程 meta 库；控制器地址稳定，撤销栈不因重开工程丢失）。
  m_faultCtl = new paleo::fault::FaultInterpretationController(&m_faultStore, m_selection, this);

  // 地震—地图联动: binds the selection context to the canvas. Forcing canvas()
  // here materializes the widget early; the main window reparents it into the
  // center stack. The link holds the context via its constructor — the
  // "paleo.seismic.ctx" dynamic property existed for SeismicPreviewPanel,
  // which is retired (T30); nothing else reads it.
  m_seismicLink = new SeismicMapLink(m_canvasCtl->canvas(), m_selection, this);

  // 井—地图联动（§31，预览壳重排接入）：与地震同一模式——画布拾取 ⇄
  // SelectionContext。wells 图层在项目打开时由 catalog 井点 GeoJSON
  // 声明/实例化后绑定（refreshWellsLayer），图层对象出现前链接静默空转。
  m_wellLink = new WellMapLink(m_canvasCtl->canvas(), m_selection, this);
  // catalog 每次变更（井新增/井口重挂/关联撤销）都重写井点 GeoJSON 并
  // 刷新图层——稳定指针（catalog 由 importSvc 持有，open 原地重绑）。
  // D6：导入使井点范围变大时 zoom-to-content（无关变更只重写同一份
  // geojson，范围不变不抢视野）。
  m_projectLayerRefresh = new ProjectLayerRefreshWorkflow(this); m_projectLayerRefresh->setTaskService(m_taskSvc);
  connect(m_projectLayerRefresh, &ProjectLayerRefreshWorkflow::prepared, this,
          [this](const QString &directory, quint64 sequence, const ProjectLayerData &data) {
    if (directory != m_projectDir || m_projectSvc->projectPath().isEmpty() ||
        sequence != m_import->catalog()->mutationSeq()) return;
    for (const auto &warning : data.warnings) qWarning() << "project layer refresh:" << warning;
    emit analysisResultsReady();
    const bool readOnly = isProjectReadOnly();
    if (readOnly || (data.wellsPrepared && publishPreparedLayer(directory + "/artifacts/layers/wells.geojson", data.wellsBytes)))
      refreshWellsLayer(true, true);
    if (readOnly || (data.trajectoriesPrepared && publishPreparedLayer(directory + "/artifacts/layers/well_trajectories.geojson", data.trajectoryBytes)))
      refreshWellTrajectoriesLayer(true);
  });
  connect(m_import->catalog(), &DataCatalog::changed, this, [this] {
    if (m_bindingProject) return; // new tables must never write into the old directory
    m_projectLayerRefresh->request(m_import->catalog(), m_projectDir);
    refreshSurveyLayer();
    // 方向77：catalog 变更（导入/登记）刷新工程摘要常驻段——system prompt
    // 里的计数不留在旧值（工具实查永远最新，这段只是开局指北针）。
    if (m_aiChat)
      m_aiChat->setProjectBrief(AiChatToolRunner::projectBrief(
        m_import->catalog(), m_projectDir));
  });

  // Layout service rides the service-owned QgsProject (eager — valid already).
  m_layoutSvc = new QgisLayoutService(m_projectSvc->project(), this);

  // Workflow orchestrators — thin bindings over the services above.
  m_predictionWf = new PredictionWorkflow(m_procSvc, m_layerSvc, this);
#if PALEO_HAVE_ORT
  // onnx:* 算法由 PaleoOnnxService 提供（ET4 spike 产物）。恒绑定：没有运行
  // 库或 models/ 里没有模型时服务自己如实报告——availableModels() 为空，
  // onnx:* 就不出现在 availableAlgorithms() 里。模型根在 projectOpened 时
  // 指向 <工程目录>/models。
  m_onnxSvc = new PaleoOnnxService(this);
  m_predictionWf->setOnnxService(m_onnxSvc);
  // AI 辅助编排（tile 分类产品/追踪建议）：推理服务 + 任务池都在场时即刻
  // 绑定；catalog 通道随工程打开补绑（同 predictionWf 的 T26 位点）。
  m_aiAssistWf = new AiAssistWorkflow(m_layerSvc, this);
  m_aiAssistWf->setOnnxService(m_onnxSvc);
  if (m_taskSvc)
    m_aiAssistWf->setTaskService(m_taskSvc);
#endif
  m_constraintWf = new ConstraintWorkflow(m_procSvc, m_layerSvc, this); m_constraintWf->setTaskService(m_taskSvc);
  m_constraintWf->setStore(m_store); // GeoPackage constraint persistence (wave/constraint-gpkg)
  m_constraintWf->setEditingService(m_editSvc); // P3 (a)：绘制自动开会话的无 UI 回退
  m_mappingWorkbench = new MappingWorkbench(m_layerSvc, m_procSvc, m_projectSvc, m_constraintWf, this);
  m_mappingWorkbench->setTaskService(m_taskSvc); // 智能预测进任务中心（后台执行、可取消）
  m_evidenceInteraction = new EvidenceInteraction(m_mappingWorkbench, m_selection,
      m_layerSvc, m_projectSvc, m_canvasCtl, this);
  // 方向51：远端预测装配—— MappingWorkbench 自己的那份替身 Mock 已删除，
  // 这里显式装入 RemotePredictionRouter。端点未配置时 router 不带传输，
  // 地震请求由该 router 执行；测井另接 API 2.0 服务，与测井面板共用
  // 配置和密钥。未配置的对应入口如实失败并显示其服务状态。
  {
    const RemotePredictConfig remoteConfig = RemotePredictConfig::load();
    const RemotePredictionAssembly assembly = installRemotePrediction(
        m_mappingWorkbench, remoteConfig, m_onnxSvc, QString(), this);
    m_remotePredict = assembly.router;
    m_remotePredictHint = assembly.statusHint;
  }
  // 方向51：AI 对话助手编排。端点/模型从用户配置读，密钥由系统钥匙串异步
  // 补齐——补齐前是禁用态（UI 显示禁用原因），不静默跑假回答。
  m_aiChat = new AiChatController(this); m_aiChat->toolRunner()->setTaskService(m_taskSvc);
  if (m_mappingWorkbench) {
    connect(m_aiChat, &AiChatController::configChanged, m_mappingWorkbench,
            &MappingWorkbench::setLlmConfig);
  }
  // 方向61/77：工具执行回路装配（tile 分类起步；工程打开处随 AreaRules 重绑）。
  // 只读工程工具（query/lineage）不依赖 ORT——无 ORT 构建也绑（assist 为空
  // 时 tile/horizon 由执行器按调用如实报错）。
  bindChatToolRunner(m_aiChat, m_aiAssistWf, m_layerSvc,
                     m_import->catalog(), QString(), QString(), m_capabilityHost, m_documentSession);
  {
    LlmConfig llm = LlmConfig::load();
    if (m_mappingWorkbench)
      m_mappingWorkbench->setLlmConfig(llm);
    LlmKeyStore::read(this, [this, llm](bool ok, const QByteArray &key,
                                        const QString &) mutable {
      if (ok)
        llm.apiKey = key;
      if (m_aiChat)
        m_aiChat->setConfig(llm);
      else if (m_mappingWorkbench)
        m_mappingWorkbench->setLlmConfig(llm);
    });
  }
  // 方向68：Python 脚本面三件；脚本执行恒为显式用户动作，无沙箱，安全性用户自担。
  m_scriptRunner = new ScriptRunnerService(this); m_pythonRepl = new PythonReplSession(this);
  m_pythonConsole = new PythonConsoleController(m_scriptRunner, m_pythonRepl, this);
  m_pythonEnvSvc = new PythonEnvService(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/external/mamcl"), this);
  m_mamclTool = new MamclTool(m_pythonEnvSvc, this); m_compositionWf = new CompositionWorkflow(m_procSvc, m_layerSvc, this);
  m_compositionWf->setTaskService(m_taskSvc); // facies-ux 1：相多边形转换进任务中心
  m_validationWf = new ValidationWorkflow(m_layerSvc, m_store, this);
  m_validationWf->setTaskService(m_taskSvc); m_griddingWf = new SurfaceGriddingWorkflow(m_layerSvc, this); // #973 批2 共享编排
  m_registrationWf = new RegistrationWorkflow(m_import, m_layerSvc, this); // #973 批3：临时配准编排归组装根
  m_realizationWf = new RealizationWorkflow(this); m_realizationWf->setTaskService(m_taskSvc); // #973 批4：集合编排归组装根
  m_stratigraphyWf = new StratigraphyWorkflow(m_taskSvc, this); // #973 stratigraphy 批：地层对比编排归组装根
  m_wellsitingWf = new WellSitingWorkflow(m_layerSvc, m_store, this); m_wellsitingWf->setTaskService(m_taskSvc); // PW-034
  m_wellsitingWf->setConstraintProvider([this]() -> QList<SitingConstraintGeometry> {
    QList<SitingConstraintGeometry> out;
    if (!m_constraintWf)
      return out;
    for (const QVariantMap &row : m_constraintWf->loadConstraints()) {
      SitingConstraintGeometry g;
      g.wkt = row.value(QStringLiteral("wkt")).toString();
      g.type = row.value(QStringLiteral("type")).toString();
      if (!g.wkt.isEmpty())
        out.append(g);
    }
    return out;
  });
  m_wellsitingWf->setFaultCutsProvider([this]() -> QStringList {
    QStringList out;
    if (!m_faultCtl)
      return out;
    for (const auto &fault : m_faultCtl->faultSet().faults())
      for (const auto &cut : fault.cuts)
        if (!cut.wkt.isEmpty())
          out.append(cut.wkt);
    return out;
  });
  // wave/mapping-pipeline 阶段C+E — 读侧门面 / D61 编图链 / 版本状态机。
  // catalog.json 由数据底座包落位；这里只在工程目录里发现它时绑定（未合
  // 并期间手工放置合成 catalog 亦可驱动整条链）。版本存储与 LayerManifest
  // 同库（meta sqlite），路径在 projectOpened 时原地重绑。
  m_projectData = new ProjectDataFacade(this);
  m_mappingWf = new MappingWorkflow(m_constraintWf, m_compositionWf, m_layerSvc, this);
  m_mappingWf->setTaskService(m_taskSvc);
  m_mappingWf->setDocumentSession(m_documentSession);
  m_depthWf = new DepthConversionWorkflow(nullptr, QString(), this); // catalog 绑定随工程打开
  m_depthWf->setTaskService(m_taskSvc); // facies-ux 6 / UIS-20：建模 + 换算走任务中心
  m_propModelWf = new PropertyModelWorkflow(nullptr, QString(), this); // catalog 绑定随工程打开
  // goal/facies-automapping：catalog/约束库绑定随工程打开（rebind 块）。
  m_faciesMappingWf = new FaciesMappingWorkflow(nullptr, QString(), this);
  m_faciesMappingWf->attachLayerService(m_layerSvc);
  m_mappingWf->setProjectData(m_projectData);
  m_projectData->setInterpretationPlanProvider([document=m_documentSession] {return document->captureInterpretationPlan();});
  m_validationWf->setProjectData(m_projectData); // validate() 增加时间残差
  m_wellsitingWf->setProjectData(m_projectData);   // 方向34：层位井控密度走 tops
  m_validationWf->setResidualThresholdMs(10.0);  // autoplan §5C：D61 残差阈值 10 ms
  m_versionStore = new MapVersionStore(QString());
  m_versionCtl = new MapVersionController(m_versionStore, m_layerSvc, this);
  m_versionCtl->setEditingService(m_editSvc);
  m_versionCtl->setProjectStore(m_store);
  m_versionCtl->setTaskService(m_taskSvc);
  // releaseHorizon 遇编辑中图层时经服务回滚（busy 随会话释放）——与
  // versionCtl 同一编辑服务实例。
  m_layerSvc->setEditingService(m_editSvc);

  // #152/#153 工程生命周期中枢：
  //   * 打开闸门：锁/只读决策在 QgisProjectService 读新工程**之前**做——锁冲突
  //     时用户点「取消」，旧工程（含它的锁、路径、图层）原样保留；
  //   * projectAboutToClose：旧工程仍完整时开新任务会话（在途任务全部取消，
  //     JobRunner/finished 槽据 Cancelled 丢弃旧工程结果）；面板各自接同一信号
  //     清工程作用域状态（PaleoMainWindow::resetProjectScopedState）；
  //   * projectClosed：释放锁与 sqlite 句柄、回落可写默认。
  m_projectSvc->setOpenGate([this](const QString &projectDir, bool creating, QString *error,
                                   bool *cancelled, bool *readOnly) {
    if (!acquireProjectLock(projectDir, creating, error, cancelled))
      return false;
    *readOnly = m_pendingLock && !m_pendingLock->isHeld();
    return true;
  });
  connect(m_projectSvc, &QgisProjectService::projectAboutToClose, this, [this]() {
    m_selection->clearActiveUnit();
    m_projectLayerRefresh->cancel();
    if (m_mappingWorkbench)
      m_mappingWorkbench->cancelBackgroundExplanation();
    if (m_aiChat)
      m_aiChat->interrupt();
    if (m_versionCtl)
      m_versionCtl->abandonForProjectClose();
    if (m_taskSvc)
      m_taskSvc->beginNewSession();
  });
  connect(m_projectSvc, &QgisProjectService::projectClosed, this,
          [this]() { releaseProjectSession(); });
  connect(m_projectSvc, &QgisProjectService::openAborted, this, [this] {
    if (m_projectSvc->isBackgroundOpenRunning()) return;
    m_pendingLock.reset();
    m_pendingLockReuse = false;
    m_preparedOpenData.reset();
  });
  connect(m_projectSvc, &QgisProjectService::openWorkerFinished, this, [this] {
    if (m_projectSvc->isOpening()) return;
    m_pendingLock.reset();
    m_pendingLockReuse = false;
    m_preparedOpenData.reset();
  });

  // ensureManifest-on-open: first point a per-project path is derivable.
  connect(m_projectSvc, &QgisProjectService::projectContextRequested, this,
          [this](const QString &qgzPath) { bindProjectOpened(qgzPath); });
  m_projectSvc->setOpenPreparation([this](const QString &directory) {
    auto data = std::make_shared<AppProjectOpenData>();
    data->directory = directory;
    m_preparedOpenData = data;
    const bool readOnly = m_pendingLock ? !m_pendingLock->isHeld() : isProjectReadOnly();
    const bool projectChanged = QDir::cleanPath(directory) != QDir::cleanPath(m_projectDir);
    // No live QObject/service is captured by the worker closure.
    return [data, readOnly, projectChanged](const std::function<bool()> &cancelled) {
      const auto stopped = [&cancelled] { return cancelled && cancelled(); };
      if (stopped()) return;
      data->catalog = DataCatalog::prepareOpen(data->directory, readOnly);
      if (stopped()) return;
      const auto root = paleo::area_model::directory(data->directory);
      auto stamp = paleo::area_model::databaseStamp(root);
      data->mappingBoundaries = paleo::area_model::mappingBoundaries(data->directory);
      if (stamp == paleo::area_model::databaseStamp(root)) data->mappingStamp = stamp;
      if (stopped()) return;
      if (data->catalog->isOpen() && !readOnly) {
        if (projectChanged)
          data->verifiedHorizonStamp = paleo::area_model::verifiedHorizonConventionsStamp(data->directory);
        if (stopped()) return;
        const auto layers = ProjectLayerRefreshWorkflow::prepare(*data->catalog, data->directory);
        data->wellsBytes = layers.wellsBytes;
        data->trajectoryBytes = layers.trajectoryBytes;
        data->wellsPrepared = layers.wellsPrepared;
        data->trajectoriesPrepared = layers.trajectoriesPrepared;
        for (const auto &warning : layers.warnings) qWarning() << "project open:" << warning;
        if (stopped()) return;
      }
#if PALEO_HAVE_ORT
      if (stopped()) return;
      data->models = ModelRegistry::scan(QDir(data->directory).filePath("models"));
      if (stopped()) return;
#endif
    };
  });
  StartupTrace::mark(QStringLiteral("services_ready")); // 服务装配完（簇1 仪表）
  connect(m_projectSvc, &QgisProjectService::mapConfigurationChanged, this, [this] {
    if (m_projectSvc->georeference()) m_import->setGeoreference(*m_projectSvc->georeference());
    else m_import->clearGeoreference();
    m_layerSvc->refreshBasemaps();
  });
}

ProjectSetupWorkflow *AppContext::createProjectSetupWorkflow(QObject *parent) const
{
  auto *workflow = new ProjectSetupWorkflow(m_projectSvc, m_folderImportWf, parent);
  workflow->setRequiredProjectRoot(ProjectSetupWorkflow::defaultProjectVolume()); workflow->setMapImportServices(m_layerSvc, m_taskSvc);
  return workflow;
}

bool AppContext::isProjectReadOnly() const
{
  return m_projectLock && !m_projectLock->isHeld();
}

bool AppContext::acquireProjectLock(const QString &projectDir, bool creating, QString *error,
                                    bool *cancelled)
{
  m_pendingLock.reset();
  m_pendingLockReuse = false;
  auto candidate = std::make_unique<ProjectDirLock>(projectDir);
  if (!m_projectSvc->allowsProjectWritesAt(projectDir)) {
    if (creating) {
      if (error) *error = tr("请将新工程保存到可用的数据盘 %1。").arg(m_projectSvc->writableProjectRoot());
      return false;
    }
    m_pendingLock = std::move(candidate); // Preflight never creates lock directories on the original volume.
    return true;
  }
  if (m_projectLock && m_projectLock->isHeld() &&
      m_projectLock->lockPath() == candidate->lockPath())
  {
    m_pendingLockReuse = true; // 同目录重开：沿用已持有的锁
    return true;
  }
  QString lockErr;
  if (candidate->tryLock(&lockErr))
  {
    m_pendingLock = std::move(candidate);
    return true;
  }
  if (creating)
  {
    if (error)
      *error = tr("工程目录已被另一个实例锁定（%1），创建被拒绝").arg(lockErr);
    return false;
  }

  qWarning() << "AppContext: project lock refused:" << lockErr;
  bool readOnly = true; // 无头/测试：自动只读降级（既有语义）
  if (m_lockConflictResolver)
    readOnly = m_lockConflictResolver(lockErr);
  else
  {
    const bool isHeadless = (QGuiApplication::platformName() == QStringLiteral("offscreen") ||
                             QGuiApplication::platformName() == QStringLiteral("minimal") ||
                             !qobject_cast<QApplication *>(QCoreApplication::instance()));
    if (!isHeadless)
    {
      // 用户裁决走 PaleoNotify 统一确认出口（DESIGN.md「全局统一走
      // ui/notifications/paleonotify.h 的 ask / askSaveDiscard 收口，消除
      // 散弹式裸 QMessageBox 调用」）。按钮角色/默认键与迁移前逐一对应：
      // 接受键（AcceptRole，原「只读打开」）且为默认键，拒绝键（RejectRole，
      // 「取消」）——按钮文案取应用其余确认面一致的标准对，语义由正文
      // 「是否以只读模式继续打开？」说清。
      readOnly = PaleoNotify::ask(
          nullptr, tr("工程已被另一个实例锁定"),
          tr("工程目录正被另一个 Paleo 实例编辑：\n%1\n\n同一工程同时只允许一个写实例。\n是否以只读模式继续打开？").arg(lockErr),
          PaleoNotify::AskButtons::OkCancel, PaleoNotify::AskDefault::Accept,
          PaleoNotify::AskIcon::Warning);
    }
  }
  if (!readOnly)
  {
    // 取消：什么都不动——不读新工程、不发 projectAboutToClose，当前工程与
    // 它的锁原样保留（#152 旧实现此时已释放旧锁并清空工程）。
    if (cancelled)
      *cancelled = true;
    if (error)
      *error = tr("已取消打开：工程被另一个实例锁定（%1）").arg(lockErr);
    return false;
  }
  QgsMessageLog::logMessage(
      tr("工程已被另一个实例锁定（%1），当前以只读模式打开——"
         "导入/保存/图层清单/版本登记都会被拒绝")
          .arg(lockErr),
      QStringLiteral("Paleo"), Qgis::MessageLevel::Warning);
  m_pendingLock = std::move(candidate); // 未持有 = 只读
  return true;
}

void AppContext::closeProject()
{
  // 经工程服务关闭：发 projectAboutToClose（面板清状态、在途任务取消）→ 清 QgsProject
  // → projectClosed → releaseProjectSession()。工程服务已无工程时直接释放会话资源（幂等）。
  const bool hadProject = m_projectSvc && !m_projectSvc->projectPath().isEmpty();
  if (m_projectSvc) m_projectSvc->closeProject();
  if (!hadProject)
    releaseProjectSession();
}

void AppContext::releaseProjectSession()
{
  if (m_documentSession) m_documentSession->close();
  if (m_projectSvc && m_projectSvc->isBackgroundOpenRunning()) {
    // 同目录重开复用当前锁；关闭会话也要等后台读写退出才放锁。
    if (m_pendingLockReuse && !m_pendingLock) m_pendingLock = std::move(m_projectLock);
  } else {
    m_pendingLock.reset();
    m_pendingLockReuse = false;
  }
  // #80：关闭工程即释放本线程持有的 project.sqlite 句柄（Windows 上旧句柄
  // 会阻止删除/移动刚关闭的工程目录）。
  if (!m_metaPath.isEmpty())
  {
    MetaStore::closeConnectionsFor(m_metaPath);
    m_metaPath.clear();
  }
  m_projectLock.reset();
  m_lastReadOnlyNotified = false;
  if (m_store) {
    // readOnlyChanged is synchronous: observers must already see a closed store.
    m_store->setProjectPaths({}, {}, {});
    m_store->setReadOnly(false);
  }
  if (m_import && m_import->catalog())
    m_import->catalog()->setLockedReadOnly(true); // The previous catalog has no active write lock.

  // M-06: 显式重置断层解释与井位编排器，杜绝跨会话脏数据残留
  resetWellSectionStores(); // #973 第二批：先松剖面两库的工程绑定
  if (m_faultCtl)
    m_faultCtl->reset();
  if (m_wellsitingWf) {
    m_wellsitingWf->setCatalog(nullptr, QString());
    m_wellsitingWf->setSitingStore(nullptr);
    // #212：catalog 已解绑而 projectData 未解绑时，布井的 facade 回退分支
    // 会继续读上一个工程的井——一并摘掉，打开新工程时随 setCatalog 重绑。
    m_wellsitingWf->setProjectData(nullptr);
  }
  m_faultStore = FaultSetStore(QString(), nullptr);
  m_wellsitingStore = WellSitingStore(QString(), nullptr);

  // 无工程窗口期的项目级全局态（#589 C.15）：
  //  · AreaRules 保留已关闭工区的 project_area.json 参数（层位名单/分类
  //    规则/SEG-Y 偏移/ONNX 网格/标定层位），下一轮无工程动作会按旧工区数据
  //    行事——显式 reset() 回内置默认（setProjectDir("") 同义，arearules.cpp
  //    已提供该入口）。
  //  · 聊天工具上下文仍绑在已关闭工程的 catalog/projectDir/horizon 上：
  //    catalog 只在 setProjectDir 时开关、关闭路径不关，故 query_project 的
  //    catalog->isOpen() 校验拦不住，助手会继续拿旧工程数据作答。按「无工程」
  //    重绑——query/lineage 如实报「未绑定工程目录」，brief 回落「未打开」。
  AreaRules::reset();
  if (m_aiChat) {
    bindChatToolRunner(m_aiChat, m_aiAssistWf, m_layerSvc, nullptr, QString(), QString(), m_capabilityHost, m_documentSession);
  }

  emit projectReadOnlyChanged(false);
}


bool AppContext::drainTasks(int timeoutMs)
{
  // A-W6：先停本任务族生产者再排空——shutdown 泵事件期间 catalog/tab/
  // finished 信号不得重新提交预热或预览（交会清单刷新经 previewsQuiesced
  // 门拒收；预览请求经 PreviewDocService::quiesce 以真实原因拒绝）。
  m_previewQuiesced = true;
  if (m_mappingWorkbench)
    m_mappingWorkbench->cancelBackgroundExplanation();
  if (m_previewDoc)
    m_previewDoc->quiesce();
  if (!m_taskSvc)
    return true;
  const bool ok = m_taskSvc->shutdown(timeoutMs);
  if (!ok)
    qWarning("AppContext: task workers did not drain before teardown");
  return ok;
}
// #483：projectOpened 绑定体（原 ~260 行内联 lambda）抽为具名方法——连接处
// 只剩一行，绑定序（锁接管 → 只读降级 → 双 store 重绑 → journal 恢复 →
// manifest rehydrate → 派生 workflow/catalog 重绑 → 图层树规整）可读可审；
// 纯机械搬移，行为零改动。
void AppContext::bindProjectOpened(const QString &qgzPath)
{
  QScopedValueRollback<bool> binding(m_bindingProject, true);
  const auto prepared = m_preparedOpenData;
  m_preparedOpenData.reset();
  // #152：锁已由打开闸门（acquireProjectLock）在 read() 之前取好；
  // 这里只接管。同目录重开时闸门复用现有锁（QLockFile 同进程不可
  // 重入，先放后取会在窗口期丢锁）。无闸门结果（理论不可达）时
  // 兜底按旧语义就地取锁。
  const QFileInfo fi(qgzPath);
  if (m_pendingLock)
    m_projectLock = std::move(m_pendingLock);
  else if (!m_pendingLockReuse || !m_projectLock)
  {
    auto lock = std::make_unique<ProjectDirLock>(fi.absolutePath());
    QString lockErr;
    if (!lock->tryLock(&lockErr))
      qWarning() << "AppContext: project lock refused:" << lockErr;
    m_projectLock = std::move(lock);
  }
  m_pendingLockReuse = false;
  // T4 单写实例降级：锁失败 = 真只读。四个落盘面全部接线——
  // catalog（save/mutator 回滚）、工程存储（gpkg/qgz/journal）、
  // 图层清单（manifest sqlite）、版本库（map_versions）。读面照常。
  // #80：先关上一会话（旧工程或同路径旧会话）在本线程的 sqlite 连接
  // ——切换工程不留句柄；同路径重开不复用可能指向旧 inode 的连接。
  // 各 store 的连接都是按调用懒开，关掉后下次访问自动重建。
  if (!m_metaPath.isEmpty())
    MetaStore::closeConnectionsFor(m_metaPath);
  const QString metaPath = manifestPathFor(qgzPath);
  const bool metaExisted = QFileInfo::exists(metaPath);
  m_metaPath = metaPath;
  m_store->setProjectPaths(qgzPath, gpkgPathFor(qgzPath), metaPath);
  const bool writable = m_projectLock->isHeld();
  m_store->setReadOnly(!writable);
  m_projectSvc->setReadOnly(!writable);
  if (DataCatalog *cat = m_import->catalog())
    cat->setLockedReadOnly(!writable); // 实例级模式，open() 不清除
  // 广播去重：同工程重复打开（理论不可达）不重复弹。
  if (m_lastReadOnlyNotified != !writable)
  {
    m_lastReadOnlyNotified = !writable;
    emit projectReadOnlyChanged(!writable);
  }

  // 发布记档与工程提交记档同目录。先补登记中断的发布，再扫描未完成
  // 记档，避免一次已经补完的发布仍被报成未完成。只读实例不补登记。
  if (writable)
  {
    MapVersionStore publicationRecovery(metaPath);
    QString recoverErr;
    if (!publicationRecovery.open(&recoverErr))
      qWarning() << "AppContext: map publication recovery failed" << metaPath << recoverErr;
  }

  // data/commit-coord：提交 journal 恢复扫描。上次 commitAll 若在
  // catalog→qgz 写序中途崩溃会留下未 complete 的记档；如实上报
  // （qWarning + QGIS 消息日志 → 状态面），绝不自动重放——记档
  // 摘要不足以证明重跑安全，操作者重新保存即以同 opId 续跑。
  const QVector<PaleoProjectStore::CommitOp> unfinishedCommits =
      m_store->recoverCommitJournal();
  for (const PaleoProjectStore::CommitOp &op : unfinishedCommits)
  {
    qWarning() << "AppContext: unfinished commit op" << op.opId
               << "at stage" << op.stage;
    QgsMessageLog::logMessage(
        tr("检测到未完成的提交 %1（阶段：%2）——上次保存可能中途崩溃，"
           "请检查数据后重新保存")
            .arg(op.opId, op.stage),
        QStringLiteral("Paleo"), Qgis::MessageLevel::Warning);
  }

  // complete 记档是幂等重入凭证、只增不减——打开路径顺带封顶清理
  // （默认留 32 条）。未完成记档不清理，上面已如实上报。
  m_store->pruneCommitJournal();

  // §37 recovery: the SQLite manifest is authoritative, but the .qgz
  // carries an embedded copy of the declared set. Rehydrate ONLY when
  // the store file does not exist — a .qgz moved/shared without its
  // sidecar must not lose its layer set, while an existing store
  // (even a deliberately emptied one) is never overwritten.
  *m_manifest = LayerManifest(metaPath); // rebind in place
  m_manifest->setReadOnly(!writable); // 值重绑带回可写默认——重设
  QString err;
  if (!m_manifest->open(&err))
    qWarning() << "AppContext: failed to open layer manifest" << metaPath << err;

  if (!metaExisted && !writable)
  {
    // 只读实例不做 rehydrate 写入（.qgz 内嵌清单本就来自第一实例
    // 的 manifest；这里写入既越权也会在 upsert 门上如实失败）。
    qWarning() << "AppContext: read-only instance skips manifest rehydrate";
  }
  else if (!metaExisted)
  {
    const QVector<LayerDeclaration> embedded =
        ManifestProjection::extractDeclarations(m_projectSvc->project());
    for (const LayerDeclaration &d : embedded)
    {
      LayerDeclaration copy = d;
      copy.instantiated = false; // runtime flag — layer service decides
      if (!m_manifest->upsert(copy, &err))
        qWarning() << "AppContext: manifest rehydrate failed for" << d.layerId << err;
    }
    if (!embedded.isEmpty())
      qInfo() << "AppContext: manifest store missing — restored"
              << embedded.size() << "declarations from .qgz projection";
  }

  m_styleSvc->setStylesRoot(fi.absoluteDir().filePath(QStringLiteral("styles")));
  // 工程级参数（AREA_PARAMETERS）：project_area.json → 层位名单/
  // 分类规则/SEG-Y 偏移/ONNX 网格/标定层位。必须在 importSvc/
  // catalog 之前装载——分类器与层位词表消费 active()。坏 JSON
  // 如实上报（active 保持默认），不静默。
  const bool preparedForProject = prepared && prepared->directory == fi.absolutePath();
  const bool boundariesCurrent = preparedForProject && !prepared->mappingStamp.isEmpty() &&
      prepared->mappingStamp == paleo::area_model::databaseStamp(paleo::area_model::directory(fi.absolutePath()));
  AreaRules::setProjectDir(fi.absolutePath(), boundariesCurrent ? prepared->mappingBoundaries
                                                              : paleo::area_model::mappingBoundaries(fi.absolutePath()));
  if (!AreaRules::lastError().isEmpty())
  {
    qWarning() << "AppContext: area rules rejected:" << AreaRules::lastError();
    QgsMessageLog::logMessage(
        tr("工程参数文件 project_area.json 被拒用（%1）——本工程按内置"
           "默认参数运行")
            .arg(AreaRules::lastError()),
        QStringLiteral("Paleo"), Qgis::MessageLevel::Warning);
  }
  m_import->setProjectDir(fi.absolutePath(), preparedForProject ? prepared->catalog : nullptr,
                          preparedForProject ? prepared->verifiedHorizonStamp : QString());
  const auto documentFile = readProjectFile(paleoProjectFilePath(fi.absolutePath()));
  QString sourceError;
  if (m_import->catalog() && paleo::area_model::hasPendingModelPublication(fi.absolutePath()))
  {
    if (paleo::area_model::recoverModelPublication(*m_import->catalog(), &sourceError))
      AreaRules::setProjectDir(fi.absolutePath(), paleo::area_model::mappingBoundaries(fi.absolutePath()));
    else
      qWarning() << "AppContext: model publication needs recovery:" << sourceError;
  }
  if (!m_documentSession->bind(m_import->catalog(), metaPath, documentFile.projectId, !writable, &sourceError))
    qWarning() << "AppContext: document sources unavailable:" << sourceError;
  // 工程级地理配准（project.paleo georeference 节）：导入服务带上
  // 局部网格→WGS84 变换——建井时写 coordinateStatus=ok + extra
  // 经纬度；无配准工程保持 untransformed 现状。
  if (m_projectSvc->georeference())
    m_import->setGeoreference(*m_projectSvc->georeference());
  else
    m_import->clearGeoreference();
  // wave4/崩溃报告：报告头的「当前工程路径」随工程打开更新（落点
  // 不变——AppData 下，脏退出检测要求先于工程存在）。
  CrashReport::setProjectContext(fi.absolutePath());

  // T26（wave3/derived-publish）：四个写出派生产物的 workflow 绑上
  // importSvc 持有的同一 catalog 实例（catalog.json 整文件重写，两
  // 个实例交错写会互相覆盖）——厚度/预测/IDW/融合/相多边形从此落
  // artifacts/derived/ 并登记 DERIVED 版本，不再有 /tmp 死链。
  if (DataCatalog *derivedCatalog = m_import->catalog())
  {
    m_mappingWf->setCatalog(derivedCatalog, fi.absolutePath());
    m_predictionWf->setCatalog(derivedCatalog, fi.absolutePath());
    m_constraintWf->setCatalog(derivedCatalog, fi.absolutePath());
    m_compositionWf->setCatalog(derivedCatalog, fi.absolutePath());
    m_mappingWorkbench->bindCatalog(derivedCatalog, fi.absolutePath());
    m_versionCtl->setCatalog(derivedCatalog);
    WellAttributeStore::open(derivedCatalog, fi.absolutePath(), m_layerSvc, false, false);
    WellAttributeStore::open(derivedCatalog, fi.absolutePath(), m_layerSvc, true, false);
    WellAttributeStore::open(derivedCatalog, fi.absolutePath(), m_layerSvc, WellAttributeStore::Table::Formations, false);
#if PALEO_HAVE_ORT
    if (m_aiAssistWf)
      m_aiAssistWf->setCatalog(derivedCatalog, fi.absolutePath());
#endif
    // 方向61/77：工程打开 → 重绑聊天工具上下文（AreaRules 按工区钉
    // targetHorizon，层位名与栅格声明都可能换了；只读工程工具的
    // catalog/projectDir 同步换绑）。无 ORT 构建也重绑（assist 为空）。
    bindChatToolRunner(m_aiChat, m_aiAssistWf, m_layerSvc,
                       derivedCatalog, fi.absolutePath(), m_documentSession->documentId(), m_capabilityHost, m_documentSession);
    // goal/time-depth-velocity：同一 catalog 实例纪律（整文件重写，
    // 交错写互覆）——层深转换产物落 artifacts/derived/。
    m_depthWf->rebind(derivedCatalog, fi.absolutePath());
    m_propModelWf->rebind(derivedCatalog, fi.absolutePath());
    // goal/facies-automapping：同 catalog 实例纪律；约束库走
    // ConstraintWorkflow 的共享 store（单写者）。
    m_faciesMappingWf->rebind(derivedCatalog, fi.absolutePath());
    m_faciesMappingWf->setConstraintStore(m_constraintWf->constraintStore());
  }
  // onnx:* 模型注册表装配（方向 83 抽至 app/onnxwiring）。
  // 后台准备扫过同一工程时用那份结果，避免打开时再扫一遍。
  const ModelRegistryScan *preparedModels = nullptr;
#if PALEO_HAVE_ORT
  if (prepared && prepared->directory == fi.absolutePath())
    preparedModels = &prepared->models;
#endif
  paleo::app::installOnnxModelsOnOpen(m_onnxSvc, fi.absolutePath(), preparedModels);

  // wave/mapping-pipeline：版本存储重绑到本工程 meta 库；读侧门面
  // 接上数据底座的 catalog（<工程目录>/artifacts/metadata/catalog.json）。
  *m_versionStore = MapVersionStore(metaPath);
  m_versionStore->setReadOnly(!writable); // 值重绑带回可写默认——重设
  QString versionErr;
  if (!m_versionStore->open(&versionErr))
    qWarning() << "AppContext: map version store open failed" << metaPath << versionErr;
  // Use the already-loaded catalog; never open/read a second copy.
  m_projectData->setCatalog(m_import->catalog(), fi.absolutePath());
  m_projectLayerRefresh->request(m_import->catalog(), fi.absolutePath());
  m_projectData->setManifest(m_manifest);
  m_wellsitingWf->setProjectData(m_projectData); // #212：关工程时摘掉过，开工程重绑

  // §4 井位图层（预览壳重排）：catalog 已随 setProjectDir 打开——
  // 井点写 GeoJSON、声明「wells」、实例化后绑给 WellMapLink。
  m_projectDir = fi.absolutePath();
  if (prepared && prepared->directory == m_projectDir && m_import->catalog()->isOpen()) {
    if (prepared->wellsPrepared)
      prepared->wellsPrepared = publishPreparedLayer(m_projectDir + "/artifacts/layers/wells.geojson", prepared->wellsBytes);
    if (prepared->trajectoriesPrepared)
      prepared->trajectoriesPrepared = publishPreparedLayer(m_projectDir + "/artifacts/layers/well_trajectories.geojson", prepared->trajectoryBytes);
  }
  const bool wellsPrepared = prepared && prepared->wellsPrepared;
  const bool trajectoriesPrepared = prepared && prepared->trajectoriesPrepared;
  if (m_projectSvc->isOpening()) {
    const auto directory = m_projectDir;
    const auto session = m_projectSvc->sessionId();
    connect(m_projectSvc, &QgisProjectService::openFinished, this,
            [this, directory, session, wellsPrepared, trajectoriesPrepared](bool success) {
      if (!success) return;
      QTimer::singleShot(16, this, [this, directory, session, wellsPrepared, trajectoriesPrepared] {
        restoreProjectLayers(directory, session, wellsPrepared, trajectoriesPrepared);
      });
    }, Qt::SingleShotConnection);
  } else {
    m_layerSvc->refreshBasemaps();
    refreshSurveyLayer();
    if (m_import->catalog()->isOpen()) {
      refreshWellsLayer(false, wellsPrepared);
      refreshWellTrajectoriesLayer(trajectoriesPrepared);
    }
  }

  // goal/fault-interpretation：FaultSet 存储值重绑本工程 meta 库并读回；工程有断层时
  // 切割镜像层上图（内存层由模型整刷）。catalog 角色：有 seismic_survey 实体及其
  // 地震体资产时挂上下文（首次写断层时 ensure "fault" 角色链接，幂等）。
  m_faultStore = FaultSetStore(metaPath, m_store);
  m_faultStore.setReadOnly(!writable); // 值重绑带回可写默认——重设
  QString faultStoreErr;
  if (!m_faultStore.open(&faultStoreErr))
    qWarning() << "AppContext: fault set store open failed" << metaPath
               << faultStoreErr;
  QString faultErr;
  if (!m_faultCtl->reload(&faultErr))
    qWarning() << "AppContext: fault set reload failed" << faultErr;
  rebindWellSectionStores(metaPath, writable); // #973 第二批：剖面两库同款值重绑

  // 方向34：布井方案集存储值重绑本工程 meta 库；编排器接上
  // catalog（planned 实体）与 store。
  m_wellsitingStore = WellSitingStore(metaPath, m_store);
  m_wellsitingStore.setReadOnly(!writable); // 值重绑带回可写默认——重设
  QString sitingStoreErr;
  if (!m_wellsitingStore.open(&sitingStoreErr))
    qWarning() << "AppContext: well siting store open failed" << metaPath
               << sitingStoreErr;
  m_wellsitingWf->setSitingStore(&m_wellsitingStore);
  if (m_import && m_import->catalog())
    m_wellsitingWf->setCatalog(m_import->catalog(), fi.absolutePath());
  if (m_import && m_import->catalog()) {
    DataCatalog *cat = m_import->catalog();
    const auto surveys = cat->entities(QStringLiteral("seismic_survey"));
    if (!surveys.isEmpty()) {
      const QString surveyId = surveys.first().id;
      QString volumeAssetId;
      for (const EntityAssetLink &l : cat->linksForEntity(surveyId)) {
        if (l.role == QLatin1String("seismic_volume") && !l.assetId.isEmpty()) {
          volumeAssetId = l.assetId;
          break;
        }
      }
      if (!volumeAssetId.isEmpty())
        m_faultCtl->setCatalogContext(cat, surveyId, volumeAssetId);
    }
  }
  if (m_faultCtl->faultSet().faultCount() > 0)
    m_faultCtl->ensureMapLayer(DataCatalog::localGridCrsWkt());

  // 图层树规整：manifest/目录都重绑完后跑一次全量归位——旧工程
  // 的平铺树收成「置顶共享 + 层位组」，未实例化层位补齐占位组。
  if (m_layerOrganizer)
    m_layerOrganizer->reorganize();
}


AppContext::~AppContext()
{
  // Services embed Qgs* objects whose destruction can touch providers —
  // they must die while the runtime is still up. They are all direct
  // children; delete them explicitly before shutdown instead of leaving
  // them to ~QObject (which runs after this body).
  //
  // H-2：先排空任务池——worker 闭包捕获的是服务裸指针（DataImportService*、
  // workflow* 等），必须在任何依赖对象析构之前让 worker 全部退出。泵事件让
  // worker 排队回主线程的回包落地（导入链的旧 catInvoke BlockingQueued 已移除）。
  // 正常 GUI 退出时 main() 已先经 drainTasks() 在主窗口析构前排空（#163），
  // 这里是幂等兜底。
  if (!drainTasks())
  {
    // review M1：超时仍有不合作 worker（长 GDAL/QgsProcessing 调用不轮询取消）
    // 在跑——它们的闭包持有服务裸指针（H-2）与 m_proc.data() 等。此时析构
    // 任何依赖对象都是 use-after-free；泄漏优于 UAF：子对象全部脱父放生，
    // manifest/versionStore/QgisRuntime 也不拆除（进程即将退出，由 OS 回收）。
    qWarning("AppContext: leaking services/runtime — workers still running");
    const QObjectList stuck = children();
    for (QObject *child : stuck)
      child->setParent(nullptr);
    m_manifest = nullptr;
    m_versionStore = nullptr;
    m_projectLock.reset(); // 锁与 worker 无关：照常释放，免得下次启动误判占用
    s_runtimeOwners.remove(this);
    return;
  }
  // 再按创建的逆序删除：后建者（workflow/linkage）依赖先建者（store/services），
  // 依赖方先走。children() 是创建顺序，正序删除会让 m_taskSvc/m_store 先于
  // DataImportService 等依赖方析构。
  const QObjectList kids = children();
  for (auto it = kids.crbegin(); it != kids.crend(); ++it)
    delete *it;

  delete m_manifest; // not a QObject — plain path-holding value type
  m_manifest = nullptr;
  delete m_versionStore; // same idiom as the manifest (wave/mapping-pipeline)
  m_versionStore = nullptr;
  m_projectLock.reset();

  if (s_runtimeOwners.remove(this))
    QgisRuntime::shutdown();
}

void AppContext::refreshAnalysisResults()
{
  if (m_projectLayerRefresh && m_import && !m_projectDir.isEmpty())
    m_projectLayerRefresh->request(m_import->catalog(), m_projectDir);
}
