// 层：测试壳
// tests/k2_well_display_hostfixture.h — K2 宿主级夹具：current RAW 的 Data_service
// 模型支路 + 生产 runner/Host 装配。
//
// 资产按主干生产口径构造：LAS 文本 → Data_service（paleo::data::DataService）
// → registerAreaWells / registerAreaSources 登记进导入服务的目录（与
// workflow/projectsetup 的生产顺序一致），因此 well_log 的 current RAW 带
// areaModelSourceId，DataPreviewTabs 走 buildAuxiliaryXmlContent 模型预览支路。
// 工具经**生产**装配进入 runner：installAgentWellDisplayAccess（app/
// agentwelldisplaywiring）+ bindChatToolRunner（app/aiwiring）+ CapabilityHost
// （app/capabilityhostwiring）——与产品同源，没有任何测试专用的注入或伪造回包。
#pragma once
#include "k2_well_display_fixture.h"

#include "app/agentwelldisplaywiring.h"
#include "app/aiwiring.h"
#include "app/capabilityhostwiring.h"
#include "catalog/areawellprojection.h"
#include "catalog/areasourceprojection.h"
#include "io/areamodel.h"
#include "linkage/selectioncontext.h"
#include "metadata/projectlock.h"
#include "workflow/aichatcontroller.h"
#include "workflow/aiassistworkflow.h"
#include "workflow/capabilityhost.h"
#include "workflow/documentsession.h"

#include <QElapsedTimer>
#include <QLabel>
#include <QSignalSpy>
#include <QUuid>

#include <paleo_data/service.h>

namespace k2_fixture
{

struct HostFixture
{
  QTemporaryDir tmp;
  QString project, meta, error, asset, well;
  QString documentId = QStringLiteral("k2-host-document");
  std::unique_ptr<PreviewStack> stack;
  std::unique_ptr<PaleoTaskService> tasks;
  std::unique_ptr<paleo::document::DocumentSession> session;
  std::unique_ptr<ProjectDirLock> lock;
  SelectionContext selection;
  paleo::capability::CapabilityHost host;
  std::unique_ptr<AiAssistWorkflow> assist;
  AiChatController chat;
  std::unique_ptr<AgentWellDisplayAdapter> adapter;
  paleo::agent::welldisplay::AgentWellDisplay *installed = nullptr;
  QStringList sessions;

  DataCatalog *catalog() const { return stack->importSvc->catalog(); }
  DataPreviewTabs *preview() const { return stack->preview.get(); }
  AiChatToolRunner *runner() { return chat.toolRunner(); }
  QString version() const { return catalog()->currentVersion(asset).id; }
  QString soleWell() const {
    QStringList wells;
    for (const EntityAssetLink &link : catalog()->linksForAsset(asset))
      if (link.entityType == QLatin1String("well") && !link.unresolved && !link.entityId.isEmpty())
        wells.append(link.entityId);
    return wells.size() == 1 ? wells.first() : QString();
  }
  WellComposite::WellCompositePanel *panel() const {
    for (const DataPreviewTabs::WellDisplayPage &page : stack->preview->wellDisplayPages())
      if (page.assetId == asset)
        return qobject_cast<WellComposite::WellCompositePanel *>(page.panel);
    return nullptr;
  }

  // LAS → Data_service → 目录登记（生产顺序）。
  bool importModel(const QByteArray &las, const QString &name) {
    const QString path = tmp.filePath(name);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(las) != las.size()) {
      error = QStringLiteral("cannot write ") + name;
      return false;
    }
    file.close(); // 小于写缓冲的文件在 close 前还没落盘：读到的会是空文件
    paleo::data::DataService service;
    std::string why;
    const auto root = paleo::area_model::directory(project).toStdString();
    const bool exists = QFileInfo::exists(QString::fromStdString(root) + QStringLiteral("/data.sqlite"));
    if (!(exists ? service.openProject(root, why) : service.createProject(root, "k2-fixture", why))) {
      error = QString::fromStdString(why);
      return false;
    }
    paleo::data::ImportOptions options;
    options.copySources = false;
    paleo::data::ImportReport report;
    if (!service.importFile(path.toUtf8().toStdString(), options, report, why)) {
      error = QString::fromStdString(why);
      return false;
    }
    service.closeProject();
    return registerAreaWells(*catalog(), &error) && registerAreaSources(*catalog(), &error);
  }

  // 唯一的 well_log 资产（模型登记产生）。
  bool locateAsset() {
    QStringList logs;
    for (const CatalogAsset &item : catalog()->assets())
      if (item.type == QLatin1String("well_log"))
        logs.append(item.id);
    if (logs.size() != 1) {
      error = QStringLiteral("expected exactly one well_log asset, got ") + QString::number(logs.size());
      return false;
    }
    asset = logs.first();
    well = soleWell();
    const CatalogVersion current = catalog()->currentVersion(asset);
    if (well.isEmpty() || current.extra.value(QStringLiteral("areaModelSourceId")).toLongLong() <= 0) {
      error = QStringLiteral("asset is not a model-backed RAW log with one resolved well: ") + asset;
      return false;
    }
    return true;
  }

  bool open(bool readOnly, const QVector<CurveColumn> &columns = {}, int rows = 400,
            const QString &wellName = QStringLiteral("K2-MODEL")) {
    if (!tmp.isValid())
      return false;
    project = tmp.filePath(QStringLiteral("proj"));
    meta = project + QStringLiteral("/metadata/project.sqlite");
    stack = paleo::tests::preview::makeStack(project);
    if (!stack)
      return false;
    const QVector<CurveColumn> curves =
        columns.isEmpty()
            ? QVector<CurveColumn>{{QStringLiteral("GR"), QStringLiteral("API")},
                                   {QStringLiteral("RHOB"), QStringLiteral("G/CC")},
                                   {QStringLiteral("NPHI"), QStringLiteral("%")}}
            : columns;
    if (!importModel(lasText(wellName, QStringLiteral("M"), rows, 1000.0, 0.5, curves),
                     QStringLiteral("k2_model.las")) ||
        !locateAsset())
      return false;
    tasks = std::make_unique<PaleoTaskService>(stack->store.get());
    stack->preview->setTaskService(tasks.get());
    stack->preview->resize(1100, 800);
    stack->preview->show();
    session = std::make_unique<paleo::document::DocumentSession>(stack->store.get(), tasks.get());
    if (!session->bind(catalog(), meta, documentId, readOnly, &error))
      return false;
    lock = std::make_unique<ProjectDirLock>(project);
    if (!lock->tryLock(&error))
      return false;
    selection.setActiveHorizon(QStringLiteral("T1"));
    configureCapabilityCallers(&host);
    host.setTaskService(tasks.get());
    host.setBindingProvider([this] {
      return captureCapabilityBinding(session.get(), catalog(), lock.get(), &selection, runner());
    });
    session->setHostContextProvider([this] { return host.context(); });
    assist = std::make_unique<AiAssistWorkflow>(stack->layerSvc.get());
    assist->setCatalog(catalog(), project);
    assist->setTaskService(tasks.get());
    runner()->setTaskService(tasks.get());
    bindChatToolRunner(&chat, assist.get(), stack->layerSvc.get(), catalog(), project,
                       session->documentId(), &host, session.get());
    adapter = std::make_unique<AgentWellDisplayAdapter>(stack->preview.get());
    // 生产装配：适配器经与产品相同的安装函数进入 runner（owner 守卫寿命）。
    installed = installAgentWellDisplayAccess(runner(), &chat, adapter.get());
    return installed != nullptr;
  }

  // 超时诊断：页面与面板此刻的真实事实（只读）。
  QString diagnose() const {
    QStringList lines;
    if (!stack)
      return QStringLiteral("no preview stack");
    QWidget *page = nullptr;
    for (const DataPreviewTabs::WellDisplayPage &entry : stack->preview->wellDisplayPages())
      if (entry.assetId == asset) {
        page = entry.page;
        lines << QStringLiteral("page=%1 panel=%2 gen=%3 requested=%4 pageVersion=%5")
                     .arg(entry.page ? QStringLiteral("yes") : QStringLiteral("no"),
                          entry.panel ? QStringLiteral("yes") : QStringLiteral("no"),
                          QString::number(entry.generation), entry.requestedVersionId,
                          entry.pageVersionId);
      }
    if (!page)
      lines << QStringLiteral("no registered view page; tabs=") + QString::number(stack->preview->tabCount());
    else {
      if (auto *label = page->findChild<QLabel *>(QStringLiteral("stateText")))
        lines << QStringLiteral("stateText=") + label->text().simplified().left(200);
      lines << QStringLiteral("retryBtn=%1").arg(page->findChild<QWidget *>(QStringLiteral("retryBtn")) ? QStringLiteral("yes") : QStringLiteral("no"));
      for (WellComposite::WellCompositePanel *panel : page->findChildren<WellComposite::WellCompositePanel *>())
        lines << QStringLiteral("panel assembled=%1 coverage=%2 reason=%3")
                     .arg(panel->agentAssembled() ? QStringLiteral("yes") : QStringLiteral("no"),
                          panel->agentMdCoverage().ok ? QStringLiteral("ok") : QStringLiteral("no"),
                          panel->agentMdCoverage().reason);
    }
    return lines.join(QStringLiteral(" | "));
  }

  // 经真实 AiChatToolRunner::run 执行一个工具调用（startNext 全链：合同校验、
  // 效果门、readiness、分派、最终化）。
  QJsonObject call(const QString &name, const QJsonObject &args, bool *ok = nullptr,
                   int timeoutMs = 20000) {
    QSignalSpy done(runner(), &AiChatToolRunner::toolFinished);
    runner()->run({QUuid::createUuid().toString(QUuid::WithoutBraces), name,
                   QString::fromUtf8(QJsonDocument(args).toJson(QJsonDocument::Compact))});
    QElapsedTimer timer;
    timer.start();
    while (done.isEmpty() && timer.elapsed() < timeoutMs)
      QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    if (done.isEmpty()) {
      qWarning().noquote() << "K2 fixture: tool call timed out:" << name << diagnose();
      if (ok)
        *ok = false;
      return {{QStringLiteral("ok"), false}, {QStringLiteral("code"), QStringLiteral("test_timeout")},
              {QStringLiteral("detail"), diagnose()}};
    }
    if (ok)
      *ok = done.first().at(1).toBool();
    QJsonObject payload = QJsonDocument::fromJson(done.first().at(2).toString().toUtf8()).object();
    // 终态恰一次：再泵一小会儿，第二次 toolFinished 即视为串台（如实报出，不静默）。
    QTest::qWait(20);
    if (done.size() > 1) {
      payload.insert(QStringLiteral("code"), QStringLiteral("test_double_finish"));
      if (ok)
        *ok = false;
    }
    return payload;
  }

  QJsonObject openView(int timeoutMs = 20000) {
    QJsonObject payload = call(QString::fromLatin1(wd::kOpenCurveViewTool),
                               {{QStringLiteral("asset_id"), asset},
                                {QStringLiteral("version_id"), version()},
                                {QStringLiteral("well_id"), well}},
                               nullptr, timeoutMs);
    if (payload.value(QStringLiteral("ok")).toBool() && !settleViewport(panel()))
      payload.insert(QStringLiteral("detail"), QStringLiteral("viewport was never laid out"));
    return payload;
  }
};

} // namespace k2_fixture
