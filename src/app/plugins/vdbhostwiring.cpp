// 层：组装根
#include "vdbhostwiring.h"

#include "../../qgis/qgisprojectservice.h"
#include "../../services/host/ipaleoappcontext.h"
#include "../../services/projectdata.h"
#include "../../services/vdbengine.h"
#include "../../services/vdbsettings.h"
#include "../../services/vdbtransferstore.h"
#include "../../ui/common/screenfit.h"
#include "../../ui/host/idatapagehost.h"
#include "../../ui/host/ipaleoshellhost.h"
#include "../../ui/notifications/paleonotify.h"
#include "../../ui/paleoicons.h"
#include "../../ui/vdb/vdbdownloadpage.h"
#include "../../ui/vdb/vdbexchangedialog.h"
#include "../../ui/vdb/vdbpanelwiring.h"
#include "../../ui/vdb/vdbresulttext.h"
#include "../../ui/vdb/vdbtransferspage.h"
#include "../../ui/vdb/vdbuploadpage.h"
#include "../../ui/pages/datalist.h"
#include "../../ui/pages/datapage.h"
#include "../../workflow/folderimport.h"
#include "../../workflow/vdbexchangeworkflow.h"

#include <QAction>
#include <QCoreApplication>
#include <QDebug>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QScrollArea>
#include <QWidget>

namespace paleo::vdb {
namespace {

void presentVdbDialog(VdbExchangeDialog *dialog) {
  if (!dialog) return;
  if (dialog->isMinimized()) dialog->showNormal();
  else dialog->show();
  dialog->raise();
  dialog->activateWindow();
}

void bindProject(paleo::host::IPaleoAppContext &app,
                 QgisProjectService *projectSvc,
                 ProjectDataFacade *projectData,
                 VdbExchangeWorkflow *workflow) {
  if (!projectSvc || !workflow) return;
  DataCatalog *catalog = app.catalog();
  const auto &georeference = projectSvc->georeference();
  const QString projectCrs =
      georeference && georeference->kind == QLatin1String("crs") ? georeference->sourceCrs : QString();
  workflow->setProject(projectData, catalog, georeference && georeference->isComplete(), projectCrs,
                       projectSvc->sessionId(), georeference ? &*georeference : nullptr);
}

void followProjects(paleo::host::IPaleoAppContext &app, VdbExchangeWorkflow *workflow) {
  auto *projectSvc = app.findService<QgisProjectService>(
      QString::fromLatin1(paleo::host::ServiceIds::kQgisProjectService));
  auto *projectData = app.findService<ProjectDataFacade>(
      QString::fromLatin1(paleo::host::ServiceIds::kProjectDataService));
  if (!projectSvc || !workflow) return;

  QObject::connect(projectSvc, &QgisProjectService::projectOpened, workflow, [&app, projectSvc, projectData, workflow] {
    DataCatalog *catalog = app.catalog();
    const paleo::VoidResult opened =
        catalog ? workflow->store()->open(catalog) : paleo::VoidResult::ok(paleo::Unit{});
    if (!opened) {
      qWarning() << "VDB transfers:" << opened.message();
      workflow->projectAboutToClose();
      return;
    }
    bindProject(app, projectSvc, projectData, workflow);
  });

  QObject::connect(projectSvc, &QgisProjectService::mapConfigurationChanged, workflow,
                   [&app, projectSvc, projectData, workflow] {
                     if (workflow->hasProject()) {
                       bindProject(app, projectSvc, projectData, workflow);
                     }
                   });

  QObject::connect(projectSvc, &QgisProjectService::projectAboutToClose, workflow, [workflow] {
    workflow->projectAboutToClose();
  });

  // In case plugin loads when a project is already open:
  if (!app.currentProjectPath().isEmpty()) {
    DataCatalog *catalog = app.catalog();
    const paleo::VoidResult opened =
        catalog ? workflow->store()->open(catalog) : paleo::VoidResult::ok(paleo::Unit{});
    if (opened) {
      bindProject(app, projectSvc, projectData, workflow);
    }
  }
}

void showVdbResults(QWidget *parent, VdbDownloadPage *page, const QVector<VdbDownloadResult> &results) {
  const auto notice = vdbResultNotice(results, [page](const QString &resourceId) {
    return page ? page->resourceName(resourceId) : QString();
  });
  if (notice.level == 2) PaleoNotify::warning(parent, notice.title, notice.text);
  else if (notice.level == 1) PaleoNotify::information(parent, notice.title, notice.text);
}

void locateVdbAsset(paleo::host::IPaleoShellHost &shell, const QString &assetId) {
  if (assetId.isEmpty()) return;
  shell.showPage(QStringLiteral("data"));
  if (auto *bridge = shell.findUiBridge<paleo::host::IDataPageHost>(
          QString::fromLatin1(paleo::host::UiBridgeIds::kDataPageHost))) {
    bridge->selectAsset(assetId);
  }
  if (QWidget *mw = shell.mainWindowWidget()) {
    mw->raise();
    mw->activateWindow();
  }
}

} // namespace

VdbExchangeWorkflow *ensureVdbExchangeWorkflow(paleo::host::IPaleoAppContext &app) {
  QObject *owner = app.asQObject();
  if (!owner) return nullptr;

  auto *engine = owner->findChild<VdbEngine *>(QStringLiteral("vdbExchangeEngine"));
  auto *store = owner->findChild<VdbTransferStore *>(QStringLiteral("vdbTransferStore"));
  if (!engine) {
    engine = new VdbEngine(owner);
    engine->setObjectName(QStringLiteral("vdbExchangeEngine"));
    engine->applySettings(loadVdbConnectionSettings());
  }
  if (!store) {
    store = new VdbTransferStore(owner);
    store->setObjectName(QStringLiteral("vdbTransferStore"));
  }
  auto *workflow = owner->findChild<VdbExchangeWorkflow *>(QStringLiteral("vdbExchangeWorkflow"));
  if (!workflow) {
    auto *folderImport = app.findService<FolderImportWorkflow>(
        QString::fromLatin1(paleo::host::ServiceIds::kFolderImportWorkflow));
    workflow = new VdbExchangeWorkflow(engine, folderImport, app.taskService(), store, owner);
    workflow->setObjectName(QStringLiteral("vdbExchangeWorkflow"));
    followProjects(app, workflow);
    app.registerService(QString::fromLatin1(paleo::host::ServiceIds::kVdbExchangeWorkflow), workflow);
  }
  return workflow;
}

void attachVdbExchangeWindow(paleo::host::IPaleoAppContext &app, paleo::host::IPaleoShellHost &shell) {
  VdbExchangeWorkflow *workflow = ensureVdbExchangeWorkflow(app);
  QWidget *mw = shell.mainWindowWidget();
  if (!workflow || !mw) return;

  if (!mw->findChild<VdbExchangeDialog *>(QStringLiteral("vdbDownloadDialog"))) {
    auto *downloadPage = new VdbDownloadPage();
    auto *downloadDialog = new VdbExchangeDialog(
        downloadPage, QCoreApplication::translate("PaleoMainWindow", "VDB 数据下载"), true, mw);
    downloadDialog->setObjectName(QStringLiteral("vdbDownloadDialog"));
    if (auto *scroll = downloadDialog->scrollArea()) {
      scroll->setObjectName(QStringLiteral("vdbDownloadScroll"));
    }
    paleo::ui::resizeWithinScreen(downloadDialog, 1360, 820);
    downloadDialog->hide();

    auto *uploadPage = new VdbUploadPage();
    auto *uploadDialog = new VdbExchangeDialog(
        uploadPage, QCoreApplication::translate("PaleoMainWindow", "VDB 数据上传"), true, mw);
    uploadDialog->setObjectName(QStringLiteral("vdbUploadDialog"));
    if (auto *scroll = uploadDialog->scrollArea()) {
      scroll->setObjectName(QStringLiteral("vdbUploadScroll"));
    }
    paleo::ui::resizeWithinScreen(uploadDialog, 1360, 820);
    uploadDialog->hide();

    auto *recordsPage = new VdbTransferRecordsPage();
    auto *recordsDialog = new VdbExchangeDialog(
        recordsPage, QCoreApplication::translate("PaleoMainWindow", "VDB 传输记录"), false, mw);
    recordsDialog->setObjectName(QStringLiteral("vdbRecordsDialog"));
    if (auto *scroll = recordsDialog->scrollArea()) {
      scroll->setObjectName(QStringLiteral("vdbRecordsScroll"));
    }
    paleo::ui::resizeWithinScreen(recordsDialog, 1100, 680);
    recordsDialog->hide();

    const QPointer<VdbExchangeDialog> safeDl(downloadDialog);
    const QPointer<VdbExchangeDialog> safeUl(uploadDialog);
    const QPointer<VdbExchangeDialog> safeRec(recordsDialog);
    const QPointer<VdbDownloadPage> safeDlPage(downloadPage);
    const QPointer<QWidget> safeMw(mw);

    shell.bindCommand(
        QStringLiteral("view.open.vdbDownload"),
        [safeDl](const paleo::command::CommandContext &, const QVariantMap &) {
          presentVdbDialog(safeDl);
        },
        [safeDl](const paleo::command::CommandContext &) {
          paleo::command::CommandState st;
          st.enabled = !safeDl.isNull();
          if (!st.enabled) {
            st.reason = QCoreApplication::translate("PaleoMainWindow", "VDB 下载对话框不可用");
          }
          return st;
        });

    shell.bindCommand(
        QStringLiteral("view.open.vdbUpload"),
        [safeUl](const paleo::command::CommandContext &, const QVariantMap &) {
          presentVdbDialog(safeUl);
        },
        [safeUl](const paleo::command::CommandContext &) {
          paleo::command::CommandState st;
          st.enabled = !safeUl.isNull();
          if (!st.enabled) {
            st.reason = QCoreApplication::translate("PaleoMainWindow", "VDB 上传对话框不可用");
          }
          return st;
        });

    shell.bindCommand(
        QStringLiteral("view.open.vdbTransfers"),
        [safeRec](const paleo::command::CommandContext &, const QVariantMap &) {
          presentVdbDialog(safeRec);
        },
        [safeRec](const paleo::command::CommandContext &) {
          paleo::command::CommandState st;
          st.enabled = !safeRec.isNull();
          if (!st.enabled) {
            st.reason = QCoreApplication::translate("PaleoMainWindow", "VDB 传输记录对话框不可用");
          }
          return st;
        });

    VdbPanelHost host;
    host.finished = [safeMw, safeDlPage](const QVector<VdbDownloadResult> &results) {
      showVdbResults(safeMw, safeDlPage, results);
    };
    host.locate = [safeMw, &shell](const QString &assetId) {
      if (safeMw) locateVdbAsset(shell, assetId);
    };
    host.uploaded = [safeMw](const QVector<VdbUploadResult> &results) {
      const auto notice = vdbUploadNotice(results);
      if (notice.level == 2) PaleoNotify::warning(safeMw, notice.title, notice.text);
      else if (notice.level == 1) PaleoNotify::information(safeMw, notice.title, notice.text);
    };
    connectVdbDialogs(
        {downloadDialog, uploadDialog, recordsDialog, downloadPage, uploadPage, recordsPage},
        workflow, host, mw);

    // 系统侧结合处：DataList 右键「添加到 VDB 上传清单」→ 现有 listUploadable/prepareUpload/addItems。
    // 不改上传页文案或灌入逻辑；只把工程列表选中的井映射进既有 API。
    DataListPanel *dataList = mw->findChild<DataListPanel *>();
    if (!dataList) {
      if (auto *dp = mw->findChild<DataPage *>())
        dataList = dp->listPanel();
    }
    if (dataList) {
      const QPointer<VdbUploadPage> safeUploadPage(uploadPage);
      const QPointer<VdbExchangeDialog> safeUploadDialog(uploadDialog);
      const QPointer<VdbExchangeWorkflow> safeWorkflow(workflow);
      dataList->setVdbUploadHandler(
          [safeUploadPage, safeUploadDialog, safeWorkflow](const QStringList &wellIds,
                                                           const QStringList & /*assetIds*/) {
            if (!safeUploadPage || !safeUploadDialog || !safeWorkflow)
              return;
            const auto listed = safeWorkflow->listUploadable();
            const auto all = listed.valueOr(QVector<VdbExchangeWorkflow::Uploadable>());
            QSet<QString> want;
            for (const QString &id : wellIds)
              if (!id.isEmpty())
                want.insert(id);
            if (want.isEmpty())
              return;
            QVector<VdbExchangeWorkflow::Uploadable> chosen;
            for (const auto &item : all) {
              if (want.contains(item.wellId))
                chosen.append(item);
            }
            if (chosen.isEmpty())
              return;
            const auto prep = safeWorkflow->prepareUpload(chosen);
            safeUploadPage->addItems(prep.items, prep.refused + prep.blockers);
            presentVdbDialog(safeUploadDialog);
          });
    }
  }

  if (!mw->findChild<QAction *>(QStringLiteral("ribbonOpenTask.data.vdbDownload"))) {
    QAction *downloadAction = shell.addRibbonLargeAction(
        QStringLiteral("ribbonPanel.data.import"),
        QStringLiteral("ribbonOpenTask.data.vdbDownload"),
        PaleoIcons::qgisTheme(QLatin1String("mActionArrowDown.svg")),
        QCoreApplication::translate("PaleoMainWindow", "VDB 下载"),
        QCoreApplication::translate("PaleoMainWindow",
                                    "打开 VDB 数据下载对话框，从 VDB 下载井筒数据到当前工程。"),
        QStringLiteral("view.open.vdbDownload"));

    QAction *uploadAction = shell.addRibbonLargeAction(
        QStringLiteral("ribbonPanel.data.import"),
        QStringLiteral("ribbonOpenTask.data.vdbUpload"),
        PaleoIcons::qgisTheme(QLatin1String("mActionArrowUp.svg")),
        QCoreApplication::translate("PaleoMainWindow", "VDB 上传"),
        QCoreApplication::translate("PaleoMainWindow",
                                    "打开 VDB 数据上传对话框，把当前工程的井筒数据上传到 VDB。"),
        QStringLiteral("view.open.vdbUpload"));

    if (downloadAction || uploadAction) {
      const QPointer<QAction> safeDlAction(downloadAction);
      const QPointer<QAction> safeUlAction(uploadAction);
      const auto updateVisibility = [safeDlAction, safeUlAction] {
        const bool visible = loadVdbConnectionSettings().entryEnabled;
        if (safeDlAction) safeDlAction->setVisible(visible);
        if (safeUlAction) safeUlAction->setVisible(visible);
      };
      updateVisibility();
      QObject::connect(workflow, &VdbExchangeWorkflow::settingsChanged, mw, updateVisibility);
    }
  }
}

void detachVdbExchangeWindow(paleo::host::IPaleoShellHost &shell) {
  QWidget *mw = shell.mainWindowWidget();
  if (!mw) return;
  for (const char *name : {"vdbDownloadDialog", "vdbUploadDialog", "vdbRecordsDialog"}) {
    if (auto *dlg = mw->findChild<VdbExchangeDialog *>(QString::fromLatin1(name))) {
      dlg->close();
      dlg->deleteLater();
    }
  }
}

void installVdbExchangeOnHost(paleo::host::IPaleoAppContext &app, paleo::host::IPaleoShellHost &shell) {
  attachVdbExchangeWindow(app, shell);
}

} // namespace paleo::vdb
