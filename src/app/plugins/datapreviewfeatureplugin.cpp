// 层：组装根
#include "datapreviewfeatureplugin.h"

#include "../../linkage/viewlinkagehub.h"
#include "../../services/host/ipaleoappcontext.h"
#include "../../services/previewdoc.h"
#include "../../ui/datapreview/dashboardview.h"
#include "../../ui/datapreview/datapreviewtabs.h"
#include "../../ui/host/idatapagehost.h"
#include "../../ui/host/ipaleoshellhost.h"
#include "../../ui/host/viewregistry.h"
#include "../../ui/pages/datapage.h"

#include <QPointer>
#include <QWidget>

namespace paleo::app::plugins {

class DataPageHostBridge final : public paleo::host::IDataPageHost {
public:
  explicit DataPageHostBridge(QWidget *mainWindow) : m_mainWindow(mainWindow) {}

  void selectAsset(const QString &assetId) override {
    if (!m_mainWindow || assetId.isEmpty()) return;
    if (auto *page = m_mainWindow->findChild<DataPage *>()) {
      page->selectAsset(assetId);
    }
  }

private:
  QPointer<QWidget> m_mainWindow;
};

DataPreviewFeaturePlugin::DataPreviewFeaturePlugin(QObject *parent) : QObject(parent) {}

DataPreviewFeaturePlugin::~DataPreviewFeaturePlugin() {
  shutdown();
}

QString DataPreviewFeaturePlugin::pluginId() const {
  return QStringLiteral("paleo.data_preview");
}

QString DataPreviewFeaturePlugin::displayName() const {
  return QStringLiteral("Data & Preview Workspace");
}

QStringList DataPreviewFeaturePlugin::dependsOn() const {
  return {};
}

paleo::host::PluginShellDeclaration DataPreviewFeaturePlugin::shellDeclaration() const {
  paleo::host::PluginShellDeclaration decl;
  decl.modules.append({QStringLiteral("data"), "数据", QStringLiteral("folder"),
                       QStringLiteral("view.stage.data"), 10});
  return decl;
}

paleo::VoidResult DataPreviewFeaturePlugin::initialize(paleo::host::IPaleoAppContext &app) {
  m_app = &app;
  return paleo::VoidResult::ok({});
}

paleo::VoidResult DataPreviewFeaturePlugin::attachWindow(paleo::host::IPaleoShellHost &shell) {
  QWidget *mw = shell.mainWindowWidget();
  if (!mw) {
    return paleo::VoidResult::ok({});
  }
  auto &slot = m_bridges[mw];
  if (!slot) {
    slot = std::make_unique<DataPageHostBridge>(mw);
  }
  shell.registerUiBridge(QString::fromLatin1(paleo::host::UiBridgeIds::kDataPageHost), slot.get());

  if (auto *registry = shell.viewRegistry()) {
    registry->unregisterFactory(QString::fromLatin1(paleo::workspace::ViewTypeIds::kDashboard));
    DashboardViewHooks dashHooks;
    auto *docSvc = m_app ? m_app->findService<PreviewDocService>(
                               QString::fromLatin1(paleo::host::ServiceIds::kPreviewDocService))
                         : nullptr;
    QPointer<PreviewDocService> docForDash(docSvc);
    dashHooks.catalogProvider = [docForDash] {
      return docForDash ? docForDash->catalogQuery() : CatalogQuery();
    };
    dashHooks.docService = docSvc;
    dashHooks.linkageHub = shell.linkageHub();
    // 宿主桥由主窗口 attachProjectDashboard 发布（或此处先创建、稍后填充）；
    // 工厂创建的 DashboardView 也可沿父链自行找到它。
    dashHooks.hostBridge = paleo::dashboard::WorkspaceDashboardHostBridge::ensureFor(mw);
    QPointer<QWidget> mwPtr(mw);
    dashHooks.onSurveyMapRequested = [mwPtr] {
      if (!mwPtr) return;
      if (auto *tabs = mwPtr->findChild<DataPreviewTabs *>()) {
        (void)tabs->openDocumentById(QStringLiteral("survey_area"));
      }
    };
    (void)registry->registerFactory(createDashboardViewFactory(std::move(dashHooks)));
  }

  return paleo::VoidResult::ok({});
}

void DataPreviewFeaturePlugin::detachWindow(paleo::host::IPaleoShellHost &shell) {
  if (auto *registry = shell.viewRegistry()) {
    registry->unregisterFactory(QString::fromLatin1(paleo::workspace::ViewTypeIds::kDashboard));
  }
  shell.unregisterUiBridge(QString::fromLatin1(paleo::host::UiBridgeIds::kDataPageHost));
  if (QWidget *mw = shell.mainWindowWidget()) {
    m_bridges.erase(mw);
  }
}

void DataPreviewFeaturePlugin::shutdown() {
  m_bridges.clear();
  m_app = nullptr;
}

} // namespace paleo::app::plugins
