// 层：测试壳
#include <QtTest>

#include "../../src/app/appcontext.h"
#include "../../src/app/appcontexthostadapter.h"
#include "../../src/qgis/qgisruntime.h"
#include "../../src/services/host/ilocalonnxbackend.h"
#include "../../src/services/host/ipaleoappcontext.h"
#include "../../src/services/host/paleopluginhost.h"
#include "../../src/ui/host/ipaleoshellhost.h"
#include "../../src/ui/host/paleoshellhostadapter.h"
#include "../../src/ui/chrome/workbenchcontexttoolbar.h"
#include "../../src/ui/chrome/workbenchinspector.h"
#include "../../src/ui/chrome/workbenchshell.h"
#include "../../src/ui/paleomainwindow.h"
#include "../../src/workflow/commanddispatcher.h"

#include <QAction>
#include <QCoreApplication>
#include <QDir>
#include <QDockWidget>
#include <QLabel>
#include <QFile>
#include <QFileInfo>
#include <QSettings>

#if defined(Q_OS_WIN)
#  include <cstring>
#  include <vector>
#endif

namespace {

class TestInspectorProvider final : public QWidget, public paleo::chrome::IInspectorProvider {
public:
  explicit TestInspectorProvider(const QString &title) : m_title(title) {}
  QWidget *inspectorWidget() override { return this; }
  QString title() const override { return m_title; }

private:
  QString m_title;
};

class TestContextToolbarProvider final : public QWidget, public paleo::chrome::IContextToolbarProvider {
public:
  explicit TestContextToolbarProvider(const QString &title) : m_title(title) {}
  QWidget *contextToolbarWidget() override { return this; }
  QString title() const override { return m_title; }

private:
  QString m_title;
};

#if defined(Q_OS_WIN)
struct PeSection {
  quint32 virtualAddress = 0;
  quint32 virtualSize = 0;
  quint32 rawOffset = 0;
  quint32 rawSize = 0;
};

template <typename T>
bool readPod(const QByteArray &buf, qsizetype off, T &out) {
  if (off < 0 || off + qsizetype(sizeof(T)) > buf.size()) return false;
  std::memcpy(&out, buf.constData() + off, sizeof(T));
  return true;
}

qsizetype rvaToOffset(quint32 rva, const std::vector<PeSection> &sections) {
  for (const auto &sec : sections) {
    const quint32 span = std::max(sec.virtualSize, sec.rawSize);
    if (rva >= sec.virtualAddress && rva < sec.virtualAddress + span) {
      return qsizetype(sec.rawOffset) + qsizetype(rva - sec.virtualAddress);
    }
  }
  return -1;
}

bool readPeExports(const QString &dllPath, QStringList *outExports, QString *outError) {
  QFile f(dllPath);
  if (!f.open(QIODevice::ReadOnly)) {
    *outError = QStringLiteral("Cannot open PE file: %1").arg(dllPath);
    return false;
  }
  const QByteArray data = f.readAll();
  quint16 mz = 0;
  quint32 eLfanew = 0;
  if (!readPod(data, 0, mz) || mz != 0x5A4D || !readPod(data, 0x3C, eLfanew)) {
    *outError = QStringLiteral("Invalid DOS header: %1").arg(dllPath);
    return false;
  }
  quint32 peSig = 0;
  if (!readPod(data, qsizetype(eLfanew), peSig) || peSig != 0x00004550u) {
    *outError = QStringLiteral("Invalid PE signature: %1").arg(dllPath);
    return false;
  }
  const qsizetype fileHdrOff = qsizetype(eLfanew) + 4;
  quint16 numSections = 0;
  quint16 optHdrSize = 0;
  if (!readPod(data, fileHdrOff + 2, numSections) || !readPod(data, fileHdrOff + 16, optHdrSize)) {
    *outError = QStringLiteral("Truncated COFF header: %1").arg(dllPath);
    return false;
  }
  const qsizetype optOff = fileHdrOff + 20;
  quint16 magic = 0;
  if (!readPod(data, optOff, magic) || (magic != 0x020Bu && magic != 0x010Bu)) {
    *outError = QStringLiteral("Unsupported PE magic 0x%1: %2").arg(magic, 0, 16).arg(dllPath);
    return false;
  }
  const qsizetype ddOff = optOff + (magic == 0x020Bu ? 112 : 96);
  quint32 exportRva = 0;
  quint32 exportSize = 0;
  if (!readPod(data, ddOff, exportRva) || !readPod(data, ddOff + 4, exportSize)) {
    *outError = QStringLiteral("Missing export data directory: %1").arg(dllPath);
    return false;
  }

  std::vector<PeSection> sections;
  sections.reserve(numSections);
  const qsizetype secTableOff = optOff + qsizetype(optHdrSize);
  for (quint16 i = 0; i < numSections; ++i) {
    const qsizetype sOff = secTableOff + qsizetype(i) * 40;
    PeSection sec;
    if (!readPod(data, sOff + 8, sec.virtualSize) ||
        !readPod(data, sOff + 12, sec.virtualAddress) ||
        !readPod(data, sOff + 16, sec.rawSize) ||
        !readPod(data, sOff + 20, sec.rawOffset)) {
      *outError = QStringLiteral("Truncated section header: %1").arg(dllPath);
      return false;
    }
    sections.push_back(sec);
  }

  if (exportRva == 0 || exportSize == 0) {
    outExports->clear();
    return true;
  }
  const qsizetype expOff = rvaToOffset(exportRva, sections);
  if (expOff < 0) {
    *outError = QStringLiteral("Export RVA unmapped: %1").arg(dllPath);
    return false;
  }
  quint32 numberOfNames = 0;
  quint32 addrOfNamesRva = 0;
  if (!readPod(data, expOff + 24, numberOfNames) || !readPod(data, expOff + 32, addrOfNamesRva)) {
    *outError = QStringLiteral("Truncated IMAGE_EXPORT_DIRECTORY: %1").arg(dllPath);
    return false;
  }
  const qsizetype namesOff = rvaToOffset(addrOfNamesRva, sections);
  if (namesOff < 0 && numberOfNames > 0) {
    *outError = QStringLiteral("AddressOfNames unmapped: %1").arg(dllPath);
    return false;
  }

  QStringList names;
  names.reserve(int(numberOfNames));
  for (quint32 i = 0; i < numberOfNames; ++i) {
    quint32 nameRva = 0;
    if (!readPod(data, namesOff + qsizetype(i) * 4, nameRva)) {
      *outError = QStringLiteral("Truncated name RVA: %1").arg(dllPath);
      return false;
    }
    const qsizetype nameOff = rvaToOffset(nameRva, sections);
    if (nameOff < 0 || nameOff >= data.size()) {
      *outError = QStringLiteral("Unmapped export name RVA: %1").arg(dllPath);
      return false;
    }
    const int maxLen = int(data.size() - nameOff);
    const char *raw = data.constData() + nameOff;
    const int len = int(qstrnlen(raw, maxLen));
    names << QString::fromLatin1(raw, len);
  }
  names.sort();
  *outExports = names;
  return true;
}
#endif

} // namespace

class TstPluginAbi : public QObject {
  Q_OBJECT
public:
  explicit TstPluginAbi(AppContext *ctx) : m_ctx(ctx) {}

private:
  AppContext *m_ctx = nullptr;

private slots:
  void everyPluginExportsOnlyQtPluginEntryPoints() {
    const QDir pluginDir(QStringLiteral(PALEO_PROD_PLUGIN_DIR));
    QVERIFY2(pluginDir.exists(), qPrintable(pluginDir.absolutePath()));

    QStringList expectedFiles = {
        QStringLiteral("paleo_plugin_data_preview"),
        QStringLiteral("paleo_plugin_vdb"),
        QStringLiteral("paleo_plugin_stratigraphy"),
        QStringLiteral("paleo_plugin_seismic"),
        QStringLiteral("paleo_plugin_ai_agent"),
        QStringLiteral("paleo_plugin_mapping"),
        QStringLiteral("paleo_plugin_wells"),
    };
#if PALEO_HAVE_ORT
    expectedFiles << QStringLiteral("paleo_plugin_onnx");
#endif

    for (const QString &stem : expectedFiles) {
#if defined(Q_OS_WIN)
      const QString filePath = pluginDir.filePath(stem + QStringLiteral(".dll"));
      QVERIFY2(QFileInfo::exists(filePath), qPrintable(filePath));
      QStringList exports;
      QString err;
      QVERIFY2(readPeExports(filePath, &exports, &err), qPrintable(err));
      const QStringList expectedExports = {
          QStringLiteral("qt_plugin_instance"),
          QStringLiteral("qt_plugin_query_metadata_v2"),
      };
      QCOMPARE(exports, expectedExports);
#else
      const QString soPath = pluginDir.filePath(QStringLiteral("lib") + stem + QStringLiteral(".so"));
      const QString altPath = pluginDir.filePath(stem + QStringLiteral(".so"));
      QVERIFY2(QFileInfo::exists(soPath) || QFileInfo::exists(altPath), qPrintable(soPath));
#endif
    }
  }

  void allRuntimePluginsLoadInTopologicalOrderAndAttachToRealShell() {
    QVERIFY2(m_ctx && m_ctx->ready(), "AppContext failed to initialize QGIS runtime");
    QSettings(QStringLiteral("paleo"), QStringLiteral("paleo")).clear();

    auto *win = new PaleoMainWindow(m_ctx->canvasCtl(), m_ctx->projectSvc(), m_ctx->layerSvc(),
                                    m_ctx->toolSvc(), m_ctx->selection(), m_ctx->stratigraphyWf());
    win->setLayerProfileService(m_ctx->layerProfileSvc());
    win->setFolderImportWorkflow(m_ctx->folderImportWf());
    win->setProjectOpenWorkflow(m_ctx->projectOpenWf());
    win->setGraphWorkflows(m_ctx->dataGraphWf(), m_ctx->derivationWf());
    win->setSharedServices(m_ctx->previewDoc(), m_ctx->seismicTaskSvc(), m_ctx->petroPhysSvc(),
                           m_ctx->wellSectionStore(), m_ctx->wellSectionFaultStore());
    win->attachWorkflows(m_ctx->predictionWf(), m_ctx->constraintWf(), m_ctx->compositionWf(),
                         m_ctx->validationWf(), m_ctx->importSvc(), m_ctx->seismicLink(),
                         m_ctx->processingSvc(), m_ctx->store(), m_ctx->editingSvc(),
                         m_ctx->layoutSvc(), m_ctx->taskSvc());
    win->show();
    QApplication::processEvents();

    auto *appHost = paleo::app::AppContextHostAdapter::ensureForContext(m_ctx);
    auto *shellHost = paleo::host::PaleoShellHostAdapter::ensureForWindow(win);
    QVERIFY(appHost && shellHost);

    paleo::host::PaleoPluginHost host;
    const paleo::VoidResult loadRes = host.loadDirectory(QStringLiteral(PALEO_PROD_PLUGIN_DIR), m_ctx->errorHub());
    QVERIFY2(loadRes.hasValue(), qPrintable(loadRes.message()));

    const QStringList ids = host.loadedPluginIds();
    QVERIFY(ids.contains(QStringLiteral("paleo.data_preview")));
    QVERIFY(ids.contains(QStringLiteral("paleo.vdb")));
    QVERIFY(ids.contains(QStringLiteral("paleo.stratigraphy")));
    QVERIFY(ids.contains(QStringLiteral("paleo.seismic")));
    QVERIFY(ids.contains(QStringLiteral("paleo.ai_agent")));
    QVERIFY(ids.contains(QStringLiteral("paleo.mapping")));
    QVERIFY(ids.contains(QStringLiteral("paleo.wells")));
#if PALEO_HAVE_ORT
    QVERIFY(ids.contains(QStringLiteral("com.paleo.plugin.onnx")));
#else
    QVERIFY(!ids.contains(QStringLiteral("com.paleo.plugin.onnx")));
#endif

    // Verify topological dependency order
    QVERIFY(ids.indexOf(QStringLiteral("paleo.data_preview")) < ids.indexOf(QStringLiteral("paleo.vdb")));
    QVERIFY(ids.indexOf(QStringLiteral("paleo.data_preview")) < ids.indexOf(QStringLiteral("paleo.stratigraphy")));
    QVERIFY(ids.indexOf(QStringLiteral("paleo.data_preview")) < ids.indexOf(QStringLiteral("paleo.seismic")));
    QVERIFY(ids.indexOf(QStringLiteral("paleo.data_preview")) < ids.indexOf(QStringLiteral("paleo.ai_agent")));
    QVERIFY(ids.indexOf(QStringLiteral("paleo.data_preview")) < ids.indexOf(QStringLiteral("paleo.wells")));
    QVERIFY(ids.indexOf(QStringLiteral("paleo.stratigraphy")) < ids.indexOf(QStringLiteral("paleo.mapping")));
    QVERIFY(ids.indexOf(QStringLiteral("paleo.seismic")) < ids.indexOf(QStringLiteral("paleo.mapping")));

    for (const auto &rec : host.records()) {
      QCOMPARE(rec.abiVersion, paleo::host::kPaleoPluginAbiVersion);
    }

    const paleo::VoidResult initRes = host.initializeAll(*appHost);
    QVERIFY2(initRes.hasValue(), qPrintable(initRes.message()));

    const paleo::VoidResult attachRes = host.attachWindowAll(*shellHost);
    QVERIFY2(attachRes.hasValue(), qPrintable(attachRes.message()));
    QApplication::processEvents();

    QVERIFY(shellHost->findUiBridgeRaw(QString::fromLatin1(paleo::host::UiBridgeIds::kDataPageHost)) != nullptr);
    QVERIFY(appHost->findServiceRaw(QString::fromLatin1(paleo::host::ServiceIds::kVdbExchangeWorkflow)) != nullptr);
    QVERIFY(appHost->findServiceRaw(QString::fromLatin1(paleo::host::ServiceIds::kSeismicSectionObjectController)) != nullptr);

#if PALEO_HAVE_ORT
    QVERIFY(appHost->findServiceRaw(QString::fromLatin1(paleo::host::ServiceIds::kLocalOnnxBackend)) != nullptr);
#else
    QVERIFY(appHost->findServiceRaw(QString::fromLatin1(paleo::host::ServiceIds::kLocalOnnxBackend)) == nullptr);
#endif

    QCOMPARE(paleo::host::kPaleoPluginAbiVersion, 3);
    const auto modules = shellHost->declaredModules();
    QCOMPARE(modules.size(), 5);
    QCOMPARE(modules[0].moduleId, QStringLiteral("data"));
    QCOMPARE(modules[1].moduleId, QStringLiteral("correlation"));
    QCOMPARE(modules[2].moduleId, QStringLiteral("predict"));
    QCOMPARE(modules[3].moduleId, QStringLiteral("seismic"));
    QCOMPARE(modules[4].moduleId, QStringLiteral("compose"));

    auto *dispatcher = win->commandDispatcher();
    QVERIFY(dispatcher);
    QVERIFY(dispatcher->isBound(QStringLiteral("view.open.vdbDownload")));
    QVERIFY(dispatcher->isBound(QStringLiteral("view.open.vdbUpload")));
    QVERIFY(dispatcher->isBound(QStringLiteral("view.open.vdbTransfers")));
    QVERIFY(dispatcher->isBound(QStringLiteral("view.seismicSectionObjects")));
    QVERIFY(shellHost->hasPanel(QStringLiteral("seismicSectionObjectsDock")));
    QVERIFY(shellHost->panelContent(QStringLiteral("seismicSectionObjectsDock")) != nullptr);
    QVERIFY(!shellHost->isPanelVisible(QStringLiteral("seismicSectionObjectsDock")));
    QVERIFY(shellHost->triggerCommand(QStringLiteral("view.seismicSectionObjects")));
    QVERIFY(shellHost->isPanelVisible(QStringLiteral("seismicSectionObjectsDock")));

    QVERIFY(win->findChild<QAction *>(QStringLiteral("ribbonPredictSeismicSectionObjects")) != nullptr);
    QVERIFY(win->findChild<QAction *>(QStringLiteral("ribbonPredictDrawSeismicSection")) != nullptr);
    QVERIFY(win->findChild<QAction *>(QStringLiteral("ribbonOpenTask.data.vdbDownload")) != nullptr);
    QVERIFY(win->findChild<QAction *>(QStringLiteral("ribbonOpenTask.data.vdbUpload")) != nullptr);

    shellHost->setCommandVisible(QStringLiteral("view.open.vdbDownload"), true);
    QVERIFY(shellHost->isCommandVisible(QStringLiteral("view.open.vdbDownload")));
    shellHost->setCommandVisible(QStringLiteral("view.open.vdbDownload"), false);
    QVERIFY(!shellHost->isCommandVisible(QStringLiteral("view.open.vdbDownload")));

    host.detachWindowAll(*shellHost);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(!shellHost->hasPanel(QStringLiteral("seismicSectionObjectsDock")));
    QVERIFY(shellHost->declaredModules().isEmpty());
    QVERIFY(win->findChild<QAction *>(QStringLiteral("ribbonPredictSeismicSectionObjects")) == nullptr);
    QVERIFY(!dispatcher->isBound(QStringLiteral("view.seismicSectionObjects")));
    QVERIFY(!dispatcher->isBound(QStringLiteral("view.open.vdbDownload")));
    host.shutdownAll();

    QVERIFY(host.loadedPluginIds().isEmpty());
    QVERIFY(shellHost->findUiBridgeRaw(QString::fromLatin1(paleo::host::UiBridgeIds::kDataPageHost)) == nullptr);
    QVERIFY(appHost->findServiceRaw(QString::fromLatin1(paleo::host::ServiceIds::kVdbExchangeWorkflow)) == nullptr);
    QVERIFY(appHost->findServiceRaw(QString::fromLatin1(paleo::host::ServiceIds::kSeismicSectionObjectController)) == nullptr);

    delete win;
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }

  void pluginShellDeclarationV3InspectorAndContextToolbarProviders() {
    paleo::host::PluginShellDeclaration decl;
    QVERIFY(decl.isEmpty());
    paleo::host::PluginInspectorDeclaration insp;
    insp.providerId = QStringLiteral("test.inspector");
    insp.moduleId = QStringLiteral("seismic");
    insp.order = 2;
    decl.inspectors.append(insp);
    QVERIFY(!decl.isEmpty());
    paleo::host::PluginContextToolbarDeclaration tb;
    tb.providerId = QStringLiteral("test.toolbar");
    tb.viewTypeId = QStringLiteral("map2d");
    decl.contextToolbars.append(tb);
    QCOMPARE(decl.inspectors.size(), 1);
    QCOMPARE(decl.contextToolbars.size(), 1);
    QCOMPARE(decl.inspectors.first().providerId, QStringLiteral("test.inspector"));
    QCOMPARE(decl.contextToolbars.first().providerId, QStringLiteral("test.toolbar"));

    QVERIFY2(m_ctx && m_ctx->ready(), "AppContext failed to initialize QGIS runtime");
    auto *win = new PaleoMainWindow(m_ctx->canvasCtl(), m_ctx->projectSvc(), m_ctx->layerSvc(),
                                    m_ctx->toolSvc(), m_ctx->selection(), m_ctx->stratigraphyWf());
    win->show();
    QApplication::processEvents();
    auto *shellHost = paleo::host::PaleoShellHostAdapter::ensureForWindow(win);
    QVERIFY(shellHost);
    QVERIFY(win->workbenchShell());
    auto *inspector = win->workbenchShell()->inspector();
    auto *toolbar = win->workbenchShell()->contextToolbar();
    QVERIFY(inspector && toolbar);
    auto *defaultProvider = inspector->inspectorProvider();

    const auto applied = shellHost->applyPluginDeclaration(QStringLiteral("test.v3"), decl);
    QVERIFY2(applied.hasValue(), qPrintable(applied.message()));
    QCOMPARE(shellHost->declaredInspectors().size(), 1);
    QCOMPARE(shellHost->declaredContextToolbars().size(), 1);

    auto *inspProvider = new TestInspectorProvider(QStringLiteral("Plugin Inspector"));
    auto *tbProvider = new TestContextToolbarProvider(QStringLiteral("Plugin Tools"));
    QVERIFY(shellHost->registerInspectorProvider(QStringLiteral("test.inspector"), inspProvider));
    QVERIFY(!shellHost->registerInspectorProvider(QStringLiteral("test.inspector"), inspProvider));
    QVERIFY(!shellHost->registerInspectorProvider(QString(), inspProvider));
    QVERIFY(shellHost->registerContextToolbarProvider(QStringLiteral("test.toolbar"), tbProvider));
    QVERIFY(!shellHost->registerContextToolbarProvider(QStringLiteral("test.toolbar"), tbProvider));

    QCOMPARE(shellHost->inspectorProvider(QStringLiteral("test.inspector")),
             static_cast<paleo::chrome::IInspectorProvider *>(inspProvider));
    QCOMPARE(shellHost->contextToolbarProvider(QStringLiteral("test.toolbar")),
             static_cast<paleo::chrome::IContextToolbarProvider *>(tbProvider));
    QVERIFY(shellHost->registeredInspectorProviderIds().contains(QStringLiteral("test.inspector")));
    QVERIFY(shellHost->registeredContextToolbarProviderIds().contains(QStringLiteral("test.toolbar")));
    QVERIFY(inspector->hasInspectorProvider(QStringLiteral("test.inspector")));
    QCOMPARE(inspector->inspectorProvider(), static_cast<paleo::chrome::IInspectorProvider *>(inspProvider));
    QVERIFY(toolbar->hasContextToolbarProvider(QStringLiteral("test.toolbar")));
    QCOMPARE(tbProvider->parentWidget(), toolbar->pluginToolsHost());

    // 显式注销：控件交还提供者，检查器恢复默认提供者。
    QVERIFY(shellHost->unregisterInspectorProvider(QStringLiteral("test.inspector")));
    QVERIFY(!shellHost->unregisterInspectorProvider(QStringLiteral("test.inspector")));
    QVERIFY(shellHost->inspectorProvider(QStringLiteral("test.inspector")) == nullptr);
    QVERIFY(!inspector->hasInspectorProvider(QStringLiteral("test.inspector")));
    QCOMPARE(inspector->inspectorProvider(), defaultProvider);
    QCOMPARE(inspProvider->parentWidget(), static_cast<QWidget *>(nullptr));
    QVERIFY(shellHost->unregisterContextToolbarProvider(QStringLiteral("test.toolbar")));
    QVERIFY(!toolbar->hasContextToolbarProvider(QStringLiteral("test.toolbar")));
    QCOMPARE(tbProvider->parentWidget(), static_cast<QWidget *>(nullptr));

    // 重新注册后不显式注销，removePluginDeclaration 按声明 ID 兜底回收。
    QVERIFY(shellHost->registerInspectorProvider(QStringLiteral("test.inspector"), inspProvider));
    QVERIFY(shellHost->registerContextToolbarProvider(QStringLiteral("test.toolbar"), tbProvider));
    shellHost->removePluginDeclaration(QStringLiteral("test.v3"));
    QVERIFY(shellHost->registeredInspectorProviderIds().isEmpty());
    QVERIFY(shellHost->registeredContextToolbarProviderIds().isEmpty());
    QVERIFY(!inspector->hasInspectorProvider(QStringLiteral("test.inspector")));
    QVERIFY(!toolbar->hasContextToolbarProvider(QStringLiteral("test.toolbar")));
    QCOMPARE(inspector->inspectorProvider(), defaultProvider);
    QVERIFY(shellHost->declaredInspectors().isEmpty());
    QVERIFY(shellHost->declaredContextToolbars().isEmpty());

    // 提供者控件先于注销被销毁：登记自动清除，不留悬空指针。
    auto *transient = new TestInspectorProvider(QStringLiteral("Transient"));
    QVERIFY(shellHost->registerInspectorProvider(QStringLiteral("test.transient"), transient));
    delete transient;
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(shellHost->inspectorProvider(QStringLiteral("test.transient")) == nullptr);
    QVERIFY(!inspector->hasInspectorProvider(QStringLiteral("test.transient")));
    QCOMPARE(inspector->inspectorProvider(), defaultProvider);

    delete inspProvider;
    delete tbProvider;
    delete win;
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void repeatedAttachResetDetachHasZeroDanglingHooks() {
    QVERIFY2(m_ctx && m_ctx->ready(), "AppContext failed to initialize QGIS runtime");
    auto *win = new PaleoMainWindow(m_ctx->canvasCtl(), m_ctx->projectSvc(), m_ctx->layerSvc(),
                                    m_ctx->toolSvc(), m_ctx->selection(), m_ctx->stratigraphyWf());
    win->setSharedServices(m_ctx->previewDoc(), m_ctx->seismicTaskSvc(), m_ctx->petroPhysSvc(),
                           m_ctx->wellSectionStore(), m_ctx->wellSectionFaultStore());
    win->attachWorkflows(m_ctx->predictionWf(), m_ctx->constraintWf(), m_ctx->compositionWf(),
                         m_ctx->validationWf(), m_ctx->importSvc(), m_ctx->seismicLink(),
                         m_ctx->processingSvc(), m_ctx->store(), m_ctx->editingSvc(),
                         m_ctx->layoutSvc(), m_ctx->taskSvc());
    win->show();
    QApplication::processEvents();

    auto *appHost = paleo::app::AppContextHostAdapter::ensureForContext(m_ctx);
    auto *shellHost = paleo::host::PaleoShellHostAdapter::ensureForWindow(win);
    QVERIFY(appHost && shellHost);

    paleo::host::PaleoPluginHost host;
    const auto loadRes = host.loadDirectory(QStringLiteral(PALEO_PROD_PLUGIN_DIR), m_ctx->errorHub());
    QVERIFY2(loadRes.hasValue(), qPrintable(loadRes.message()));
    const auto initRes = host.initializeAll(*appHost);
    QVERIFY2(initRes.hasValue(), qPrintable(initRes.message()));

    for (int cycle = 0; cycle < 3; ++cycle) {
      const auto attachRes = host.attachWindowAll(*shellHost);
      QVERIFY2(attachRes.hasValue(), qPrintable(attachRes.message()));
      win->setProjectReadOnly(cycle % 2 == 1);
      win->resetProjectScopedState();
      QApplication::processEvents();
      host.detachWindowAll(*shellHost);
      QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    // Trigger reset & readOnly AFTER detach to verify zero dangling hooks/connections.
    win->setProjectReadOnly(false);
    win->resetProjectScopedState();
    QApplication::processEvents();

    host.shutdownAll();
    delete win;
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }

  void beforeDestroyCallbackRunsWhileWindowAlive() {
    QVERIFY2(m_ctx && m_ctx->ready(), "AppContext failed to initialize QGIS runtime");
    auto *win = new PaleoMainWindow(m_ctx->canvasCtl(), m_ctx->projectSvc(), m_ctx->layerSvc(),
                                    m_ctx->toolSvc(), m_ctx->selection(), m_ctx->stratigraphyWf());
    bool invoked = false;
    bool dispatcherAlive = false;
    win->setBeforeDestroyCallback([&] {
      invoked = true;
      dispatcherAlive = (win->commandDispatcher() != nullptr);
    });
    delete win;
    QVERIFY(invoked);
    QVERIFY(dispatcherAlive);
  }
};

int main(int argc, char *argv[]) {
  if (qgetenv("QT_QPA_PLATFORM").isEmpty()) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
  }
  AppContext ctx(qEnvironmentVariable("QGIS_PREFIX_PATH", QgisRuntime::defaultPrefixPath()));
  if (!ctx.ready()) {
    qFatal("AppContext failed to initialize the QGIS runtime");
  }
  TstPluginAbi tc(&ctx);
  return QTest::qExec(&tc, argc, argv);
}
#include "tst_plugin_abi.moc"
