// 层：组装根
#include "qgis/qgisprojectservice.h"
#include "metadata/managedpath.h"
#include "appcontext.h"
#include "aiconversationwiring.h" // G5：AI 页签操作展示 adapter 装配
#include "agentmapdisplaywiring.h" // I3：地图显示原子装配
#include "agentmapobservationwiring.h" // J2：地图只读观测原子装配
#include "agentnavigationwiring.h" // I4：语义导航原子装配
#include "agentwelldisplaywiring.h" // K2：原生单井曲线视图显示原子装配
#include "agentseismicdisplaywiring.h" // L2：原生地震剖面导航与显示原子装配
#include "agentseismic3ddisplaywiring.h" // M5：已加载主三维场景显示原子装配
#include "agentwellsectiondisplaywiring.h" // M2：已加载主连井图件显示与检查原子装配
#include "../workflow/aichatcontroller.h" // I3/I4：aiChat()->toolRunner() 需完整类型
#include "capabilityhostwiring.h"
#include "pluginhostwiring.h" // 动态运行时功能插件装配
#include "workflow/commanddispatcher.h"
#include "portableenvironment.h"
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonArray>
#include "../workflow/wellfaciesworkflow.h"
#include "../workflow/stratigraphyworkflow.h"
#include "../workflow/workflows.h"
#include "../linkage/selectioncontext.h"
#include "../ui/wellcomposite/wellcompositepanel.h"
#include "../ui/python/pythonconsolepanel.h" // 方向68：脚本面 importRequested 接线
#include "crossplotcontroller.h"
#include "../io/dataimportservice.h" // catalog() — attachMapping 的 OUTPUT 登记
#include "../io/wellcompositexml.h" // D1：wellcomposite 序列化/深度表解析注入（wave/deepen-perf）
#include "../ui/wellcomposite/derivedsink.h" // D1：派生登记 sink 默认实例
#include "../qgis/qgisruntime.h" // defaultPrefixPath——默认 prefix 跟构建链接面走
#include "../services/crashreport.h" // wave4：启动早期装崩溃处理器 + 脏退出提示
#include "../services/startuptrace.h" // goal/perf-systematize 簇1：启动分段仪表
#include "../services/errorhub.h"
#include "../ui/paleomainwindow.h"
#include "../ui/paleotheme.h" // T32：启动注册 vendor 字体 + 正文字体
#include "../ui/paleostartupscreen.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDebug>
#include <QLibraryInfo>
#include <QLocale>
#include <QEventLoop>
#include <QPointer>
#include <QSet>
#include <QStandardPaths>
#include <QString>
#include <QStringList>
#include <QSurfaceFormat>
#include <QTranslator>
#include <QTimer>
#include <qgsapplication.h>
#include <cstdio>
#include <cstdlib>
#include <functional>
#ifdef Q_OS_WIN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#ifdef _MSC_VER
#pragma comment(lib, "shell32.lib")
#endif
#endif

namespace
{
  // Windows 宽字符命令行重建：CRT 按系统 ACP 转换的 argv 会丢非 ACP 字符，
  // 在构造 QCoreApplication 之前用 GetCommandLineW/CommandLineToArgvW 取回。
  QStringList commandLineArguments(int argc, char *argv[])
  {
#ifdef Q_OS_WIN
    int wideArgc = 0;
    if (LPWSTR *wideArgv = CommandLineToArgvW(GetCommandLineW(), &wideArgc))
    {
      QStringList args;
      args.reserve(wideArgc);
      for (int i = 0; i < wideArgc; ++i)
        args.append(QString::fromWCharArray(wideArgv[i]));
      LocalFree(wideArgv);
      if (!args.isEmpty())
        return args;
    }
#endif
    QStringList args;
    args.reserve(argc);
    for (int i = 0; i < argc; ++i)
      args.append(QString::fromLocal8Bit(argv[i]));
    return args;
  }

  bool isChineseLocale(const QString &localeStr)
  {
    QString s = localeStr.trimmed();
    if (s.isEmpty())
      return false;

    // Strip codeset (.UTF-8) and modifier (@pinyin)
    s = s.section(QLatin1Char('.'), 0, 0);
    s = s.section(QLatin1Char('@'), 0, 0);
    s.replace(QLatin1Char('-'), QLatin1Char('_'));

    if (s.compare(QStringLiteral("chinese"), Qt::CaseInsensitive) == 0)
      return true;

    if (s.startsWith(QLatin1Char('_')) || s.endsWith(QLatin1Char('_')))
      return false;

    const QStringList parts = s.split(QLatin1Char('_'));
    if (parts.isEmpty())
      return false;

    // Primary language tag must be "zh"
    if (parts.first().compare(QStringLiteral("zh"), Qt::CaseInsensitive) != 0)
      return false;

    if (parts.size() == 1)
      return true; // "zh" alone

    static const QSet<QString> validScripts = {
        QStringLiteral("hans"), QStringLiteral("hant"), QStringLiteral("latn")
    };
    static const QSet<QString> validTerritories = {
        QStringLiteral("cn"), QStringLiteral("tw"), QStringLiteral("hk"),
        QStringLiteral("mo"), QStringLiteral("sg"), QStringLiteral("my")
    };

    if (parts.size() == 2)
    {
      const QString sub = parts.at(1).toLower();
      return validScripts.contains(sub) || validTerritories.contains(sub);
    }

    if (parts.size() == 3)
    {
      const QString script = parts.at(1).toLower();
      const QString terr = parts.at(2).toLower();
      return validScripts.contains(script) && validTerritories.contains(terr);
    }

    return false;
  }

  bool applyShellCliFlag(const QString &arg)
  {
    if (arg == QStringLiteral("--workbench-shell"))
      return qputenv("PALEO_WORKBENCH_SHELL", "1");
    if (arg == QStringLiteral("--legacy-shell"))
      return qputenv("PALEO_WORKBENCH_SHELL", "0");
    return false;
  }

  void printCliUsage()
  {
    std::printf("Usage: paleo [options] [project_path]\n"
                "Options:\n"
                "  --lang <locale>      Force UI language (e.g. zh_CN, en_US)\n"
                "  --locale <locale>    Alias for --lang\n"
                "  --prefix <path>      Set custom QGIS prefix directory\n"
                "  --qgis-prefix <path> Set custom QGIS prefix directory\n"
                "  --check-runtime     Check bundled CRS databases and transformations\n"
                "  --report <path>     Write the runtime check as JSON\n"
                "  --workbench-shell   Launch with new P4 workbench shell chrome\n"
                "  --legacy-shell      Launch with classic SARibbon shell\n"
                "  --help, -h           Show this help message and exit\n");
  }

  // #973：逐次对象工厂接线独立成短小 adapter，main 的既有装配行序/行数保持守恒。
  std::function<ProjectSetupWorkflow *(QObject *)> projectSetupFactory(AppContext &ctx)
  {
    return [&ctx](QObject *parent) { return ctx.createProjectSetupWorkflow(parent); };
  }

  std::function<WellSectionWorkflow *(DataCatalog *, QObject *)> wellSectionFactory(AppContext &ctx)
  {
    return [&ctx](DataCatalog *catalog, QObject *parent) { return ctx.createWellSectionWorkflow(catalog, parent); };
  }
} // namespace

// App entry. Order matters: QgisRuntime::initialize() (inside AppContext)
// creates the QgsApplication — which IS the process's QApplication — and must
// be the first QGIS/Qt app object. So there is deliberately no `QApplication
// app(argc, argv)` here; the app object comes from the runtime, and we exec on
// the instance once it exists.
int main(int argc, char *argv[])
{
  StartupTrace::mark(QStringLiteral("main_entry"));
  paleo::managedpath::configureApplicationDataLocations();

  // 内嵌 WebEngine 只承载本机 127.0.0.1 服务（office 编辑页），但 Chromium
  // 内核对系统代理回环 bypass 的处理不可靠——系统代理开着时内嵌页会
  // 「页面加载失败」而系统浏览器正常。启动器 bat 之外（双击 exe / 快捷
  // 方式）没有注入渠道，这里在 WebEngine 初始化前缺省直连；conda 构建的
  // 子进程在部分机器上沙箱/GPU 初始化断言崩溃，本地-only 页面一并关掉。
  // 用户显式设置过 QTWEBENGINE_CHROMIUM_FLAGS 时不抢。
  if (qEnvironmentVariableIsEmpty("QTWEBENGINE_CHROMIUM_FLAGS"))
    qputenv("QTWEBENGINE_CHROMIUM_FLAGS",
            "--proxy-server=direct:// --no-sandbox --disable-gpu");

  // QWebEngineView 使用 Qt Quick 合成，必须与 QOpenGLWidget 共用 OpenGL。
  // 此设置适用于所有启动方式，不能受便携包布局或 QT_PLUGIN_PATH 影响；
  // Windows 的 Qt Quick 默认 D3D11，否则打开网页/三维视图会混用图形 API。
  // 必须在 QgsApplication 构造及首个窗口创建之前设置；保留显式环境配置。
  if (qEnvironmentVariableIsEmpty("QSG_RHI_BACKEND"))
    qputenv("QSG_RHI_BACKEND", "opengl");

  const auto portable = initializePortableEnvironment();

  // Parse command line arguments early, before OpenGL, Qt resources, and crash handler.
  // Critical for --help / -h: terminates cleanly without installing CrashReport handlers,
  // preventing orphan .running session flags in <AppDataLocation>/crash/.
  QString qgisPrefix = qEnvironmentVariable("QGIS_PREFIX_PATH", QgisRuntime::defaultPrefixPath());
  QString targetPath;
  QString cliLocale;
  bool checkRuntime = false;
  QString runtimeReportPath; const QStringList cliArgs = commandLineArguments(argc, argv);
  for (int i = 1; i < cliArgs.size(); ++i)
  {
    const QString arg = cliArgs.at(i);
    if (arg == QStringLiteral("--help") || arg == QStringLiteral("-h"))
    {
      printCliUsage();
      return 0;
    }
    else if (arg == QStringLiteral("--check-runtime")) checkRuntime = true;
    else if (applyShellCliFlag(arg)) {}
    else if (arg == QStringLiteral("--report") && i + 1 < cliArgs.size())
      runtimeReportPath = cliArgs.at(++i);
    else if (arg == QStringLiteral("--prefix") || arg == QStringLiteral("--qgis-prefix"))
    {
      if (i + 1 < cliArgs.size())
        qgisPrefix = cliArgs.at(++i);
      else
        std::fprintf(stderr, "paleo: warning: %s requires a path argument\n", qPrintable(arg));
    }
    else if (arg == QStringLiteral("--lang") || arg == QStringLiteral("--locale"))
    {
      if (i + 1 < cliArgs.size())
        cliLocale = cliArgs.at(++i);
      else
      {
        std::fprintf(stderr, "paleo: warning: %s requires a locale argument\n", qPrintable(arg));
        cliLocale = QStringLiteral("invalid");
      }
    }
    else if (arg.startsWith(QStringLiteral("--lang=")))
    {
      cliLocale = arg.mid(7);
    }
    else if (arg.startsWith(QStringLiteral("--locale=")))
    {
      cliLocale = arg.mid(9);
    }
    else if (!arg.startsWith(QLatin1Char('-')))
    {
      if (targetPath.isEmpty())
        targetPath = arg;
    }
  }

  // #483：CLI --prefix 必须压过 QGIS_PREFIX_PATH env（帮助文本「Set custom
  // QGIS prefix directory」语义）。QgisRuntime::initialize 的解析序是
  // env > 显式实参（测试 main 的 "/usr" 兜底实参依赖该序，不可反转）——
  // 故 CLI 值在此先写回 env，经 initialize 的常规序无例外生效。
  if (!qgisPrefix.isEmpty())
    qputenv("QGIS_PREFIX_PATH", qgisPrefix.toUtf8());

  if (checkRuntime) {
    QJsonObject report;
    if (!portable.missing.isEmpty())
      report = {{"ok", false}, {"errors", QJsonArray::fromStringList(portable.missing)}};
    else if (QgisRuntime::initialize(qgisPrefix))
      report = QgisRuntime::coordinateRuntimeReport();
    else report = {{"ok", false}, {"errors", QJsonArray{QStringLiteral("QGIS initialization failed")}}};
    // 降级说明（非 ASCII 安装路径拿不到 ASCII 锚点）是运行环境的真实状态：
    // anchorNote 只写不读等于让它静默腐烂，接进 --check-runtime 报告。
    if (!portable.anchorNote.isEmpty())
      report.insert(QStringLiteral("warnings"),
                    QJsonArray::fromStringList(QStringList{portable.anchorNote}));
    const auto bytes = QJsonDocument(report).toJson();
    bool written = true;
    if (!runtimeReportPath.isEmpty()) {
      QFile output(runtimeReportPath);
      written = output.open(QIODevice::WriteOnly) && output.write(bytes) == bytes.size();
    }
    std::fwrite(bytes.constData(), 1, size_t(bytes.size()), stdout);
    std::fflush(stdout);
    // 诊断子进程：结果已落盘即达意，跳过 QgsApplication 退出清理——便携包
    // 启动器以退出码为闸，退出阶段（exitQgis/析构）偶发的崩溃会把
    // 已经全部通过的检查误报成失败。
    return written && report.value(QStringLiteral("ok")).toBool() ? 0 : 1;
  }

  // OpenGL 3.3 Core Profile default format must precede QApplication / QgsApplication
  // so that shared OpenGL contexts across the application (including QtWebEngine,
  // QGIS Map Canvas, and Seismic 3D Viewport) have compatible Core Profile contexts.
  QSurfaceFormat glFormat;
  glFormat.setVersion(3, 3);
  glFormat.setProfile(QSurfaceFormat::CoreProfile);
  glFormat.setDepthBufferSize(24);
  glFormat.setStencilBufferSize(8);
  glFormat.setSwapBehavior(QSurfaceFormat::DoubleBuffer);
  QSurfaceFormat::setDefaultFormat(glFormat);

  // Initialize static Qt resources bundled in domain/UI shared libraries
  Q_INIT_RESOURCE(seismic_shaders);
  Q_INIT_RESOURCE(translations);

  // Required by QtWebEngine when a process also owns OpenGL-backed widgets
  // (QGIS map canvas). Must precede the QApplication/QgsApplication ctor,
  // which lives inside QgisRuntime::initialize().
  QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);

  // wave4/崩溃报告（§38 本地优先）：趁任何 QGIS/Qt 对象存在之前——落盘目录
  // 解析、致命信号处理器、.running 会话旗标一起就位；残留旗标=上次脏退出。
  // AppDataLocation 依应用名寻址，先钉住（QgsApplication 随后的改名不影响
  // 这里已解析出的路径）。
  QCoreApplication::setApplicationName(QStringLiteral("paleo_workbench"));
  QCoreApplication::setOrganizationName(QStringLiteral("paleo"));
  const CrashReport::SessionStart session = CrashReport::installCrashHandler(
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));
  StartupTrace::mark(QStringLiteral("pre_qt_ready"));

  // The callback runs as soon as QApplication exists, before QGIS providers and
  // services load. AppContext keeps ownership of the runtime and its shutdown.
  std::unique_ptr<PaleoStartupScreen> startup;
  AppContext ctx(qgisPrefix, nullptr, [&startup] {
    PaleoTheme::applyTheme(PaleoTheme::themeFromSettings());
    startup = std::make_unique<PaleoStartupScreen>();
    startup->setStage(QObject::tr("正在加载地图引擎与工作区…"));
    startup->show();
    QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    StartupTrace::mark(QStringLiteral("startup_screen_shown"));
  });
  if (!ctx.ready())
  {
    startup.reset();
    std::fprintf(stderr, "paleo: QgisRuntime::initialize failed for prefix '%s'\n",
                 qPrintable(qgisPrefix));
    return 1;
  }

  ctx.projectSvc()->setWritableProjectRoot(paleo::managedpath::defaultProjectVolume());
  // --- Dynamic Locale & Translation Initialization (R4) ---
  // Precedence: CLI option (--lang/--locale) > PALEO_LOCALE > QLocale::system().name()
  QString requestedLocale;
  QString localeSource;
  if (!cliLocale.trimmed().isEmpty())
  {
    requestedLocale = cliLocale.trimmed();
    localeSource = QStringLiteral("CLI flag --lang");
  }
  else if (qEnvironmentVariableIsSet("PALEO_LOCALE") &&
           !qEnvironmentVariable("PALEO_LOCALE").trimmed().isEmpty())
  {
    requestedLocale = qEnvironmentVariable("PALEO_LOCALE").trimmed();
    localeSource = QStringLiteral("environment variable PALEO_LOCALE");
  }
  else
  {
    requestedLocale = QLocale::system().name();
    localeSource = QStringLiteral("system default (QLocale::system)");
  }

  if (isChineseLocale(requestedLocale))
  {
    // Configure default application locale for formatting
    QLocale::setDefault(QLocale(QLocale::Chinese, QLocale::China));

    // 1. Load Qt base translations (QMessageBox buttons, file dialogs, context menus)
    // Installed first so application-specific translations take precedence in search chain.
    auto *qtTranslator = new QTranslator(QCoreApplication::instance());
    const QString qtTransDir = QLibraryInfo::path(QLibraryInfo::TranslationsPath);
    if (qtTranslator->load(QStringLiteral("qtbase_zh_CN"), qtTransDir) ||
        qtTranslator->load(QStringLiteral("qt_zh_CN"), qtTransDir))
    {
      QCoreApplication::installTranslator(qtTranslator);
      qInfo("paleo: Loaded Qt base translations from '%s'", qPrintable(qtTransDir));
    }
    else
    {
      qWarning("paleo: Qt base translations (qtbase_zh_CN.qm) not found in '%s'; dialog buttons may use English",
               qPrintable(qtTransDir));
      delete qtTranslator;
    }

    // QGIS native dialogs and their original action names use QGIS contexts.
    auto *qgisTranslator = new QTranslator(QCoreApplication::instance());
    if (qgisTranslator->load(QStringLiteral("qgis_zh-Hans"), QgsApplication::i18nPath()) ||
        qgisTranslator->load(QStringLiteral("qgis_zh_CN"), QgsApplication::i18nPath()))
      QCoreApplication::installTranslator(qgisTranslator);
    else
      delete qgisTranslator;

    // 2. Load Paleo Workstation application translations from embedded resource
    auto *paleoTranslator = new QTranslator(QCoreApplication::instance());
    if (paleoTranslator->load(QStringLiteral(":/i18n/paleo_zh_CN.qm")))
    {
      QCoreApplication::installTranslator(paleoTranslator);
      qInfo("paleo: Loaded Chinese translation catalog from ':/i18n/paleo_zh_CN.qm' (locale '%s' via %s)",
            qPrintable(requestedLocale), qPrintable(localeSource));
    }
    else
    {
      qWarning("paleo: Failed to load Chinese translation catalog ':/i18n/paleo_zh_CN.qm'; falling back to English (en_US)");
      delete paleoTranslator;
    }
  }
  else
  {
    // Graceful fallback: non-Chinese locale requested, retain unmodified built-in English strings
    QLocale::setDefault(QLocale(requestedLocale));
    qInfo("paleo: Locale is '%s' (from %s); using built-in English (en_US)",
          qPrintable(requestedLocale), qPrintable(localeSource));
  }

  // Fonts and the saved theme were applied before showing the startup screen.
  StartupTrace::mark(QStringLiteral("theme_ready"));
  startup->setStage(QObject::tr("正在准备工作界面…"));
  PaleoMainWindow window(ctx.canvasCtl(), ctx.projectSvc(), ctx.layerSvc(),
                         ctx.toolSvc(), ctx.selection(), ctx.stratigraphyWf());
  window.setLayerProfileService(ctx.layerProfileSvc()); startup->setStage(QObject::tr("正在加载工作区工具…"));
  window.setWellCompositePanelConfigurator([&ctx, &window](WellComposite::WellCompositePanel *panel) {
    if (!panel || panel->property("comparisonPreview").toBool())
      return;
    panel->bindSelectionContext(ctx.selection());
    auto *wf = new WellFaciesWorkflow(panel);
    if (ctx.importSvc()) wf->setCatalog(ctx.importSvc()->catalog());
    wf->setLayerService(ctx.layerSvc()); wf->setTaskService(ctx.taskSvc());
    QObject::connect(wf, &WellFaciesWorkflow::attributeTableRequested,
                     &window, &PaleoMainWindow::showAttributeTable);
    QObject::connect(wf, &WellFaciesWorkflow::factorMaintenanceRequested, &window, [&ctx, wf] {
      QString error;
      if (!ctx.constraintWf()->maintainWellFactors(ctx.selection()->activeHorizon(), &error))
        wf->reportFactorMaintenanceFailure(error);
    });
    panel->bindFaciesWorkflow(wf);
  });
  QObject::connect(&ctx, &AppContext::projectReadOnlyChanged,
                   &window, &PaleoMainWindow::setProjectReadOnly);
  QObject::connect(&ctx, &AppContext::analysisResultsReady,
                   &window, &PaleoMainWindow::refreshSubIntervalProjectResults);
  if (auto *stratigraphy = ctx.stratigraphyWf())
    QObject::connect(stratigraphy, &StratigraphyWorkflow::classificationChanged,
                     &ctx, &AppContext::refreshAnalysisResults);
  // A-W1（#974）/ #973：注入组装根共享的预览门面与任务服务——主窗、数据预览、剖面
  // dock、3D 浏览共用同一任务面与缓存，不再自建重复缓存与剖面两库（第二批）。
  window.setSharedServices(ctx.previewDoc(), ctx.seismicTaskSvc(), ctx.petroPhysSvc(),
                           ctx.wellSectionStore(), ctx.wellSectionFaultStore()); window.setStorageGovernanceController(ctx.storageGovernance());
  window.setGriddingWorkflow(ctx.griddingWf()); window.setRegistrationWorkflow(ctx.registrationWf()); // #973 批2/批3：共享编排注入（同批1 装配序，先于 attachWorkflows）
  window.setRealizationWorkflow(ctx.realizationWf()); window.setMamclTool(ctx.mamclTool()); // #973 批4/MAMCL：集合与外部程序编排同一装配序
  window.setFolderImportWorkflow(ctx.folderImportWf()); window.setProjectOpenWorkflow(ctx.projectOpenWf()); window.setGraphWorkflows(ctx.dataGraphWf(), ctx.derivationWf());
  window.setProjectSetupWorkflowFactory(projectSetupFactory(ctx)); window.setWellSectionWorkflowFactory(wellSectionFactory(ctx));
  window.attachWorkflows(ctx.predictionWf(), ctx.constraintWf(), ctx.compositionWf(), ctx.validationWf(),
                         ctx.importSvc(), ctx.seismicLink(), ctx.processingSvc(), ctx.store(), ctx.editingSvc(), ctx.layoutSvc(), ctx.taskSvc());
  // goal/time-depth-velocity：层树深度域转换入口（壳接线在 AppContext 绑定
  // catalog 之后重绑生效——rebind 随工程打开）。
  window.attachDepthConversion(ctx.depthConversionWf()); window.setCompanionLayerRegistry(ctx.companionRegistry());
  window.attachDocumentSession(ctx.documentSession()); window.setEditingServices(ctx.snappingSvc(), ctx.topologyGuard());
  bindCapabilityDispatcher(window.commandDispatcher(), ctx.capabilityHost());
  new paleo::crossplot::CrossplotController(&ctx, &window);
  // goal/property-modeling：地层格架属性建模编排接线
  window.attachPropertyModel(ctx.propertyModelWf(), ctx.faultCtl());
  // goal/facies-automapping：证据合成 + QA 报告面板（相图链编排接线）。
  window.attachFaciesMapping(ctx.faciesMappingWf());
  // 方向51：AI 地质对话助手（编排在 AppContext，面板只渲染 + 发意图）。
  window.attachAiAssistant(ctx.aiChat());
  // G5：会话工作台展示 adapter——上下文归属/操作详情走现有 CapabilityHost
  // 与 DocumentSession（依赖不新建服务，装配幂等重挂）。
  installConversationPresentation(&window, ctx.aiChat(), ctx.capabilityHost(),
                                  ctx.documentSession());
  // I4：语义导航原子（paleo.navigation_state / select_wells / clear_well_
  // selection / map_locate / open_well_view / open_seismic_line）——主窗/
  // 共享预览服务/DocumentSession/AI 接线完成后接入 runner 生产链。
  installAgentNavigation(ctx.aiChat()->toolRunner(), &ctx, &window);
  // K2：原生单井曲线视图与显示原子（paleo.well_view_list / well_view_get /
  // open_curve_view / well_view_set_tracks / well_view_set_curve_display /
  // well_view_set_depth_view / well_view_clear_overrides）——主窗预览标签宿主与
  // AI 接线完成后接入 runner 生产链（适配器经主窗工厂，与主窗同寿命，幂等）。
  installAgentWellDisplay(ctx.aiChat()->toolRunner(), &ctx, &window);
  // L2：原生地震剖面导航与显示原子（paleo.seismic_view_list / seismic_view_get /
  // seismic_view_select_slice / set_render / set_gain / set_viewport /
  // clear_overrides）——主窗地震主剖面与 AI 接线完成后接入 runner 生产链。
  installAgentSeismicDisplay(ctx.aiChat()->toolRunner(), &ctx, &window);
  // M5：已加载主三维地震场景显示与缓存检查原子（八个精确名）——主窗 3D
  // 面板与 AI 接线完成后接入 runner 生产链；适配器与主窗同寿命，幂等。
  installAgentSeismic3DDisplay(ctx.aiChat()->toolRunner(), &ctx, &window);
  // M2：已加载主连井图件显示与检查原子（paleo.section_view_* 精确八名）——
  // 主窗主连井面板（不登记 fence 子图）与 AI 接线完成后接入 runner 生产链。
  installAgentWellSectionDisplay(ctx.aiChat()->toolRunner(), &ctx, &window);
  // 方向68：Python 脚本面（服务/编排在 AppContext，面板只渲染 + 发意图）。
  // 结果导入意图在组装根接 DataImportService——视图不碰 io；未打开工程时
  // 导入如实失败并把原因回写控制台。
  if (auto *pythonPanel = window.attachPythonConsole(ctx.pythonConsole()))
  {
    QObject::connect(pythonPanel, &PythonConsolePanel::importRequested, &window,
                     [&ctx, pythonPanel](const QString &path) {
                       QString error;
                       const DataImportService::ImportResult result =
                           ctx.importSvc()->importProjectFileEx(path, &error);
                       QString message;
                       switch (result.outcome)
                       {
                         case DataImportService::ImportOutcome::Imported:
                           message = QCoreApplication::translate("PythonScripting",
                                                                 "已导入：%1")
                                         .arg(path);
                           break;
                         case DataImportService::ImportOutcome::AlreadyStored:
                           message = QCoreApplication::translate(
                                         "PythonScripting",
                                         "已在工程中（跳过重复导入）：%1")
                                         .arg(path);
                           break;
                         case DataImportService::ImportOutcome::Failed:
                           message = QCoreApplication::translate(
                                         "PythonScripting", "导入失败：%1——%2")
                                         .arg(path, error);
                           break;
                       }
                       pythonPanel->appendSystemLine(message);
                     });
  }
  // goal/fault-interpretation：剖面断层拾取/断层管理面板接编排器
  window.attachFaults(ctx.faultCtl());
  // 方向34：井网辅助（验证页「布井辅助」页签 + 地图布点工具）。
  window.attachWellSiting(ctx.wellsitingWf());
  // 方向64：错误呈现（通知卡/severe 模态/状态栏）+ 错误历史 dock。
  window.attachErrorHub(ctx.errorHub());
  // D1（wave/deepen-perf）：wellcomposite 派生登记/井斜时深装配的 io 注入——
  // 组装根是唯一可同时 include io/ 与 ui/ 的非视图目录（视图侧白名单只放
  // 行 io/lasdoc.h）。未注入时 sink 走诚实失败路径（状态栏+日志），不静默。
  if (auto *sink = window.wellCompositeDerivedSink())
  {
    sink->setSerializer([](const WellComposite::ComprehensiveWellData &doc,
                           const QStringList &auditLines) {
      return WellComposite::writeComprehensiveWellXml(doc, auditLines);
    });
    sink->setDepthTableParsers(
        [](const QString &path, QVector<WellComposite::DeviationStation> *out,
           QString *error) {
          QVector<WellComposite::XmlDeviationStation> parsed;
          if (!WellComposite::parseDeviationSurvey(path, parsed, error))
            return false;
          out->reserve(parsed.size());
          for (const auto &s : parsed)
            out->append({s.md, s.inclinationDeg, s.azimuthDeg});
          return true;
        },
        [](const QString &path, QVector<QPair<double, double>> *out,
           QString *error) {
          return WellComposite::parseTimeDepthTable(path, *out, error);
        });
  }
  window.attachMapping(ctx.mappingWf(), ctx.versionCtl(), ctx.versionStore(), ctx.projectData(),
                       ctx.importSvc() ? ctx.importSvc()->catalog() : nullptr);
  window.attachWorkbench(ctx.mappingWorkbench(), ctx.evidenceInteraction());
  // I3：地图显示原子（paleo.map_layer*）——原生窗口/工程/图层服务装配完
  // 成后接入 runner 生产链（adapter 与 AppContext 同寿命，幂等重挂）。
  installAgentMapDisplay(ctx.aiChat()->toolRunner(), ctx.projectSvc(), ctx.layerSvc(),
                         ctx.canvasCtl(), &ctx);
  // J2：受管地图只读观测与空间证据原子（精确四名）——接入 runner 生产链。
  installAgentMapObservation(ctx.aiChat()->toolRunner(), ctx.projectSvc(), ctx.layerSvc(), ctx.canvasCtl(), ctx.taskSvc(), &ctx);
  paleo::app::installRuntimePlugins(&ctx, &window);
  StartupTrace::mark(QStringLiteral("main_window_ready"));
  window.show();
  StartupTrace::mark(QStringLiteral("window_shown"));

  // goal/perf-systematize 簇1：首帧 paint 打点（事件循环内的首个主窗 Paint
  // ≈ 首帧上屏）。offscreen/真实平台都会对 shown 顶层窗投递 Paint。落盘
  // 一次；PALEO_STARTUP_EXIT_AFTER_FRAME=1 时测完即退（自动化口径，产品
  // 路径不设此 env）。
  class FirstPaintMarker : public QObject
  {
    public:
      FirstPaintMarker(QObject *parent, PaleoStartupScreen *startup)
          : QObject(parent), m_startup(startup) {}
      bool eventFilter(QObject *watched, QEvent *ev) override
      {
        if (!m_done && ev->type() == QEvent::Paint)
        {
          m_done = true;
          StartupTrace::mark(QStringLiteral("first_paint"));
          // Finish on the next event-loop turn, after this paint has completed.
          // The splash stays visible until the main window has a complete frame.
          QTimer::singleShot(0, this, [this] {
            if (m_startup)
              m_startup->close();
            StartupTrace::mark(QStringLiteral("startup_screen_closed"));
            StartupTrace::finish();
            if (qEnvironmentVariableIsSet("PALEO_STARTUP_EXIT_AFTER_FRAME"))
              QCoreApplication::exit(0);
          });
          if (QObject *w = watched)
            w->removeEventFilter(this);
        }
        return false;
      }
    private:
      bool m_done = false;
      QPointer<PaleoStartupScreen> m_startup;
  };
  auto *firstPaint = new FirstPaintMarker(&window, startup.get());
  window.installEventFilter(firstPaint);

  if (!targetPath.isEmpty())
    window.openPath(targetPath);

  // Keep recovery diagnostics in the error history; startup opens no extra box.
  if (const QString notice = CrashReport::recoveryNoticeText(session);
      !notice.isEmpty())
  {
    ctx.errorHub()->raise(ErrorHub::Level::Warning, QStringLiteral("startup"),
                          QObject::tr("Paleo 上次异常退出"), notice,
                          QString(), false, true);
  }

  // The QgsApplication built by the runtime is the live QApplication instance.
  const int exitCode = QApplication::exec();
  // QWidget destruction must precede AppContext shutting down QApplication.
  startup.reset();
  // #163：先排空任务池再让 window 析构（栈序：window 先于 ctx 析构）。worker
  // 闭包/finished 槽可能引用主窗口持有的对象（面板、JobRunner、workflow），
  // 旧实现等到 ~AppContext 才排空——那时 window 已析构，在途 worker 向已析构
  // 对象回包 = use-after-free。
  const bool drained = ctx.drainTasks();
  // 只有走到这里（正常退出）才清旗标；崩溃路径进程死在 exec 里，旗标残留
  // 正是下次启动脏退出检测的依据。
  CrashReport::clearRunningFlag();
  if (!drained)
  {
    // review M1：超时仍有不合作 worker（闭包持服务/面板裸指针）。继续走
    // window/ctx 析构 = 在 worker 脚下释放对象（UAF）。exec 已返回（主窗口
    // closeEvent 已跑完），故直接结束进程：泄漏交 OS，不拆除。代价（已知
    // 取舍）：跳过 window/ctx 析构与静态析构/atexit——析构期才落盘的状态
    // 会丢失；局部 QSettings 对象在其作用域结束时已自行 sync。
    std::fflush(stdout);
    std::fflush(stderr);
    std::_Exit(exitCode);
  }
  paleo::app::shutdownRuntimePlugins(&ctx, &window);
  return exitCode;
}
