// 层：视图
// paleomainwindow_attach_data — 数据管理页接线（W4 拆分段）
#include "paleomainwindow.h"
#include "paleomainwindow_impl.h"
#include "ui/chrome/workbenchshell.h"
#include "ui/docking/shellwidgetregistry.h"
#include "workspacedockdocuments.h" // W4：看板让位给已开文档/会话恢复
#include "workspacefocus.h"
#include "services/workspace/viewdescriptor.h"
#include "pages/datagraphpage.h"
#include "taskpanel.h"

#include "paleotheme.h"
#include "../qgis/qgiscanvascontroller.h"
#include "../qgis/qgisprojectservice.h"
#include "../qgis/qgisauxiliarylayerhelper.h"
#include "../qgis/spatialcompanionlayerregistry.h"
#include "layers/layertreeadddialog.h"
#include "layers/layertreepanel.h"
#include "notifications/paleonotify.h"
#include "../services/toolavailability.h"  // 导入门控取禁令理由需完整类型
#include "../qgis/qgislayerservice.h"
#include "../linkage/selectioncontext.h"
#include "../linkage/viewlinkagehub.h"
#include "workspace/compositeviewtab.h"
#include "ui/host/ipaleoview.h"
#include "../domain/projectclassifier.h"
#include "../services/previewdoc.h"
#include "../catalog/datacatalog.h"
#include "dialogs/folderconfirm.h"
#include "dialogs/importsourcedialog.h"
#include "dialogs/offlinebasemapdialog.h"
#include "datapreview/datapreviewtabs.h"
#include "pages/pagepanels.h"
#include "pages/dataops/dataopsimportqueue.h"
#include "pages/datalist.h"
#include "ui/host/viewregistry.h"
#include "../workflow/commanddispatcher.h"
#include "../workflow/folderimport.h"

#include <qgsmapcanvas.h>
#include <qgsproject.h>
#include <qgsmaplayer.h>
#include <qgslayertree.h>
#include <qgslayertreelayer.h>
#include <qgsmessagelog.h>

#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QPushButton>
#include <QStackedWidget>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QComboBox>
#include <QCheckBox>
#include <QFileInfo>
#include <QLineEdit>
#include <functional>
#include <memory>
#include "paleonotify.h"

namespace
{
auto connectCatalogRefresh(DataCatalog *catalog, QgisProjectService *project, DataPage *page,
                           const std::function<void()> &syncSeismic)
{
  const auto pending = std::make_shared<bool>(false);
  const auto refresh = [page, pending, syncSeismic] {
    *pending = false;
    page->refreshAssetTable();
    syncSeismic();
  };
  QObject::connect(catalog, &DataCatalog::changed, page, [project, pending, refresh] {
    if (project && project->isOpening()) *pending = true;
    else refresh();
  });
  if (project)
    QObject::connect(project, &QgisProjectService::openFinished, page, [refresh, pending] {
      // Catalog adoption and projectOpened can invalidate the same view.
      // On cancellation, present any pending change to the surviving catalog.
      if (*pending) refresh();
    });
  return refresh;
}

void connectPreviewContext(DataPage *dataPage, DataPreviewTabs *preview)
{
  QObject::connect(preview, &DataPreviewTabs::activePreviewContextChanged, preview,
          [preview, dataPage](const QVariantMap &context) {
            if (preview->property("paleo.versionNavigation").toBool())
              return;
            const QString key = context.value(QStringLiteral("key")).toString();
            const QString assetId = context.value(QStringLiteral("assetId")).toString();
            const QString versionId = context.value(QStringLiteral("versionId")).toString();
            const QString entityId = context.value(QStringLiteral("entityId")).toString();
            if (key.isEmpty()) {
              dataPage->selectAsset(QString());
              return;
            }
            if (key == QLatin1String("project_dashboard") || key == QLatin1String("survey_area")) {
              dataPage->selectAsset(key);
              return;
            }
            if (key == QLatin1String("graph")) {
              if (!entityId.isEmpty()) {
                const QSignalBlocker block(dataPage); // 图谱上下文不再次激活关联资产
                dataPage->selectAssetsForEntities({entityId});
              }
              else if (!versionId.isEmpty()) dataPage->focusVersion(assetId, versionId);
              else if (!assetId.isEmpty()) dataPage->selectAsset(assetId);
              else dataPage->selectAsset(QString());
              return;
            }
            if (key.startsWith(QLatin1String("model-well:"))) {
              dataPage->selectAsset(key);
              return;
            }
            if (!versionId.isEmpty()) dataPage->focusVersion(key, versionId);
            else dataPage->selectAsset(key);
          });
}

void connectGraphManagement(PaleoMainWindow *win, DataPage *dataPage, PreviewDocService *previewDoc)
{
  QObject::connect(dataPage->graphPage(), &DataGraphPage::managementRequested, win,
          [win, dataPage, previewDoc](const QString &action, const QString &asset, const QString &version) {
    auto *list = dataPage->listPanel();
    if (!asset.isEmpty()) {
      if (!previewDoc || !previewDoc->catalog() || previewDoc->catalog()->assetById(asset).id.isEmpty()) return;
      dataPage->selectAsset(asset);
      if (!version.isEmpty()) dataPage->focusVersion(asset, version);
      if (list->currentAssetSelection() != QSet<QString>{asset}) {
        paleo::ui::PaleoNotify::statusHint(win, PaleoMainWindow::tr("所选资料已移入回收清单，无法执行文件操作"), 8000);
        return;
      }
    }
    if (action == "health") list->showHealthCheck();
    else if (action == "recycle") list->showRecycleBin();
    else if (action == "imports") list->showImportLedger();
    else if (action == "storage") list->showStorageGovernance();
    else if (!asset.isEmpty() && action == "versions") list->showVersionTable();
    else if (!asset.isEmpty() && action == "role") list->editRoleForSelection();
    else if (!asset.isEmpty() && action == "tag") list->batchAddTag();
    else if (!asset.isEmpty() && action == "remove") list->batchRemoveSoft();
  });
}
}

// ---------------------------------------------------------------------------
// 数据页接线：门面绑定 / catalog 联动 / 预览分栏 / 导入意图（W4 拆分段）
// ---------------------------------------------------------------------------
void PaleoMainWindow::attachDataProjectOpen(DataPage *dataPage)
{
  if (dataPage && dataPage->listPanel()) {
    dataPage->listPanel()->setViewRegistry(viewRegistry());
    connect(dataPage->listPanel(), &DataListPanel::openAssetWithViewRequested,
            this, &PaleoMainWindow::openAssetWithView, Qt::UniqueConnection);
    if (!dataPage->listPanel()->property("paleo.overlayAssetWired").toBool()) {
      dataPage->listPanel()->setProperty("paleo.overlayAssetWired", true);
      connect(dataPage->listPanel(), &DataListPanel::overlayAssetOnMapRequested,
              this, [this](const QString &assetId) {
        DataCatalog *cat = m_impl->m_previewDoc ? m_impl->m_previewDoc->catalog() : nullptr;
        const QString projDir = m_impl->m_projectSvc ? QFileInfo(m_impl->m_projectSvc->projectPath()).absolutePath() : QString();
        const auto r = QgisAuxiliaryLayerHelper::addCatalogAssetAsOverlay(
            m_impl->m_projectSvc, m_impl->m_canvasCtl, m_impl->m_layerSvc, cat, projDir, assetId, true);
        if (!r)
        {
          if (!r.message().isEmpty())
            PaleoNotify::warning(this, tr("叠加辅助图层"), r.message());
        }
        else if (statusBar())
          paleo::ui::PaleoNotify::statusHint(this, tr("已将资产叠加到当前地图（只读辅助参考）"), 5000);
      });
      connect(dataPage->listPanel(), &DataListPanel::editPaleomapOnMapRequested,
              this, [this](const QString &assetId) {
                (void)openPaleogeographicMapForEditing(assetId);
              });
      connect(dataPage->listPanel(), &DataListPanel::openAssetSplitRightRequested,
              this, &PaleoMainWindow::openAssetSplitRight);
      dataPage->listPanel()->setOpenViewsProvider([this] {
        QVector<DataListPanel::OpenViewTarget> out;
        auto *hub = linkageHub();
        if (m_impl->m_projectSvc && !m_impl->m_projectSvc->projectPath().isEmpty()) {
          DataListPanel::OpenViewTarget mainMap;
          mainMap.docId = QStringLiteral("surface:compose");
          mainMap.viewInstanceId = QStringLiteral("surface.compose");
          mainMap.viewTypeId = QString::fromLatin1(paleo::workspace::ViewTypeIds::kMap2D);
          mainMap.title = tr("主平面图");
          if (hub)
            mainMap.channelLabel = paleo::workspace::linkageChannelId(
                hub->viewChannel(QStringLiteral("surface.compose")));
          mainMap.active = m_impl->m_workspaceDocuments &&
                           m_impl->m_workspaceDocuments->currentSurface() == QLatin1String("compose");
          out.append(mainMap);
        }
        if (m_impl->m_workspaceDocuments) {
          for (const auto &v : m_impl->m_workspaceDocuments->openViews()) {
            if (v.id.isEmpty() || v.surface == QLatin1String("data"))
              continue;
            DataListPanel::OpenViewTarget t;
            t.docId = v.id;
            t.viewTypeId = v.viewTypeId;
            t.title = v.title;
            t.active = v.active;
            if (v.content) {
              t.viewInstanceId = v.content->property("paleo.viewInstanceId").toString();
              if (hub && !t.viewInstanceId.isEmpty())
                t.channelLabel = paleo::workspace::linkageChannelId(hub->viewChannel(t.viewInstanceId));
            }
            out.append(t);
          }
        }
        return out;
      });
      connect(dataPage->listPanel(), &DataListPanel::overlayItemOnViewRequested, this,
              [this](const paleo::workspace::DataItemRef &item, const QString &,
                     const QString &targetDocId, const QString &targetViewTypeId) {
        using namespace paleo::workspace;
        if (targetDocId == QLatin1String("surface:compose")) {
          if (item.kind == QLatin1String(DataItemKinds::kCatalogAsset)) {
            DataCatalog *cat = m_impl->m_previewDoc ? m_impl->m_previewDoc->catalog() : nullptr;
            const QString projDir = m_impl->m_projectSvc ? QFileInfo(m_impl->m_projectSvc->projectPath()).absolutePath() : QString();
            const auto r = QgisAuxiliaryLayerHelper::addCatalogAssetAsOverlay(
                m_impl->m_projectSvc, m_impl->m_canvasCtl, m_impl->m_layerSvc, cat, projDir, item.id, true);
            if (!r && !r.message().isEmpty())
              PaleoNotify::warning(this, tr("叠加辅助图层"), r.message());
            else if (statusBar())
              paleo::ui::PaleoNotify::statusHint(this, tr("已将资产叠加到主平面图（只读辅助参考）"), 5000);
          } else if (item.kind == QLatin1String(DataItemKinds::kSeismicSectionObject)) {
            if (auto *dl = findChild<DataListPanel *>()) {
              emit dl->seismicSectionToggleMapVisibleRequested(item.id, true);
              emit dl->seismicSectionLocateRequested(item.id);
            }
          } else if (item.kind == QLatin1String(DataItemKinds::kModelWell) && m_impl->m_selection) {
            m_impl->m_selection->setSelection({item.id}, QStringLiteral("tree"));
          }
          return;
        }
        if (targetViewTypeId == QLatin1String(ViewTypeIds::kSeismic3D) &&
            item.kind == QLatin1String(DataItemKinds::kSeismicSectionObject)) {
          if (auto *d = commandDispatcher())
            (void)d->trigger(QStringLiteral("view.projectSectionTo3D"), d->currentContext(),
                             {{QStringLiteral("sectionId"), item.id}});
          return;
        }
        if (!m_impl->m_workspaceDocuments) return;
        QWidget *content = m_impl->m_workspaceDocuments->documentContent(targetDocId);
        if (auto *comp = qobject_cast<CompositeViewTab *>(content))
          content = comp->paneContent(comp->focusedPaneId());
        if (auto *view = dynamic_cast<IPaleoView *>(content)) {
          const auto r = view->addOverlayItem(item);
          if (!r && !r.message().isEmpty()) {
            PaleoNotify::warning(this, tr("叠加到视图"), r.message());
            return;
          }
          m_impl->m_workspaceDocuments->openDocument(targetDocId);
          if (statusBar())
            paleo::ui::PaleoNotify::statusHint(this, tr("已叠加到「%1」").arg(view->title()), 4000);
        }
      });
      connect(dataPage->listPanel(), &DataListPanel::modelWellOpenModeRequested, this,
              [this](qlonglong modelWellId, const QString &wellName, const QString &entityId, const QString &mode) {
        if (mode == QLatin1String("chart")) {
          if (modelWellId > 0) {
            if (auto *dl = findChild<DataListPanel *>()) emit dl->modelWellChartRequested(modelWellId, wellName);
          } else if (m_impl->m_previewTabs && !entityId.isEmpty()) {
            showPage(QStringLiteral("data"));
            m_impl->m_previewTabs->openAsset(entityId);
          }
        } else if (mode == QLatin1String("map_locate")) {
          if (!entityId.isEmpty() && m_impl->m_selection)
            m_impl->m_selection->setSelection({entityId}, QStringLiteral("tree"));
          showPage(QStringLiteral("compose"));
        } else if (mode == QLatin1String("well_section")) {
          if (m_impl->m_wellSectionDock) WorkspaceDockDocuments::open(this, m_impl->m_wellSectionDock);
        } else if (mode == QLatin1String("correlation")) {
          if (!entityId.isEmpty() && m_impl->m_selection)
            m_impl->m_selection->setSelection({entityId}, QStringLiteral("tree"));
          showPage(QStringLiteral("correlation"));
        }
      });
      connect(dataPage->listPanel(), &DataListPanel::seismicLineOpenModeRequested, this,
              [this](const QString &assetId, const QString &sliceAxis, const QString &mode) {
        if (mode == QLatin1String("3d")) {
          openAssetWithView(assetId, QString::fromLatin1(paleo::workspace::ViewTypeIds::kSeismic3D));
        } else if (mode == QLatin1String("locate_map")) {
          showPage(QStringLiteral("compose"));
          if (m_impl->m_selection) m_impl->m_selection->setSelection({assetId}, QStringLiteral("tree"));
        } else {
          if (auto *dl = findChild<DataListPanel *>()) emit dl->seismicLineActivated(assetId, sliceAxis);
          if (mode == QLatin1String("split") && m_impl->m_workspaceDocuments) {
            const QString docId = m_impl->m_workspaceDocuments->currentDocumentId();
            if (!docId.isEmpty()) (void)m_impl->m_workspaceDocuments->splitDocument(docId, paleo::docking::DockSide::Right);
          }
        }
      });
    }
  }
  if (m_impl->m_layerPanel && !m_impl->m_layerPanel->property("paleo.auxLayerPanelWired").toBool()) {
    m_impl->m_layerPanel->setProperty("paleo.auxLayerPanelWired", true);
    connect(m_impl->m_layerPanel, &LayerTreePanel::addLayerRequested,
            this, &PaleoMainWindow::openReferenceOverlayDialog);
    connect(m_impl->m_layerPanel, &LayerTreePanel::layerActionFeedback, this, [this](const QString &msg) {
      if (statusBar())
        paleo::ui::PaleoNotify::statusHint(this, msg, 6000);
    });
    connect(m_impl->m_layerPanel, &LayerTreePanel::pinCompanionLayerRequested, this,
            [this](const QString &layerId) {
      if (!m_impl->m_companionRegistry)
        return;
      const auto pinned = m_impl->m_companionRegistry->pinLayerToReference(layerId);
      if (!pinned)
      {
        if (!pinned.message().isEmpty())
          PaleoNotify::warning(this, tr("固定伴生参考层"), pinned.message());
      }
      else if (statusBar())
        paleo::ui::PaleoNotify::statusHint(this, tr("已将伴生图层固定为常驻参考图层"), 5000);
    });
  }
  if (m_impl->m_canvasCtl && !m_impl->m_canvasCtl->property("paleo.overlayDropWired").toBool()) {
    m_impl->m_canvasCtl->setProperty("paleo.overlayDropWired", true);
    connect(m_impl->m_canvasCtl, &QgisCanvasController::overlayDropped, this,
            [this](const QStringList &assets, const QStringList &decls, const QStringList &files) {
      DataCatalog *cat = m_impl->m_previewDoc ? m_impl->m_previewDoc->catalog() : nullptr;
      const QString projDir = m_impl->m_projectSvc ? QFileInfo(m_impl->m_projectSvc->projectPath()).absolutePath() : QString();
      QStringList errs;
      const int added = QgisAuxiliaryLayerHelper::applyOverlayDrop(
          m_impl->m_projectSvc, m_impl->m_canvasCtl, m_impl->m_layerSvc, cat, projDir, assets, decls, files, true, &errs);
      if (!errs.isEmpty())
        PaleoNotify::warning(this, tr("拖放叠加辅助图层"), errs.join(QLatin1Char('\n')));
      if (added > 0 && statusBar())
        paleo::ui::PaleoNotify::statusHint(this, tr("已拖入并叠加 %1 个辅助参考图层").arg(added), 5000);
    });
  }
  if (!m_impl->m_projectSvc) return;
  dataPage->setProjectService(m_impl->m_projectSvc);
  connect(m_impl->m_projectSvc, &QgisProjectService::openFinished, this, [this](bool success) {
    if (!success) return;
    const auto session = m_impl->m_projectSvc->sessionId();
    QTimer::singleShot(16, this, [this, session] {
      if (m_impl->m_projectSvc && m_impl->m_projectSvc->sessionId() == session) {
        // #481 P3-3：自动装载记账随会话重置（新工程重扫）。
        m_impl->m_seismicAutoLoadedPaths.clear();
        syncSeismicVolumeToDocks(false);
      }
    });
  });
}


// 数据页导入按钮的门控开关（#481 P2-4）：禁用存 tooltip、启用原样还原；
// 与工程门取与——目录禁令解除≠全局门放开，谁的禁令用谁的理由。
void PaleoMainWindow::setImportToolsEnabled(bool enabled)
{
  QString reason;
  if (enabled && m_impl->m_tools && !m_impl->m_tools->check(QString(), &reason))
    enabled = false;
  if (m_impl->m_dataPage)
    m_impl->m_dataPage->setImportToolsEnabled(enabled, reason);
}

void PaleoMainWindow::attachDataPage(DataPage *dataPage,
                                     DataImportService *importSvc,
                                     PaleoTaskService *taskSvc)
{
  if (m_impl->m_widgetRegistry && dataPage && dataPage->listPanel())
    m_impl->m_widgetRegistry->registerWidget(QStringLiteral("dataListPanel"), dataPage->listPanel(),
                                     QStringLiteral("dataListPanel"));
  attachPaleomapLibrary(dataPage);
  attachDataProjectOpen(dataPage);
  // Panel intents → workflows / selection. Params stay minimal for the shell
  // milestone — full parameter dialogs are per-panel follow-up work.
  if (importSvc && dataPage && !m_impl->m_previewDoc && statusBar()) paleo::ui::PaleoNotify::statusHint(this, tr("数据预览服务未注入，数据页导入与预览不可用"), 8000);
  if (importSvc && dataPage && m_impl->m_previewDoc)
  {
    // §3/§4 数据契约接线：数据页绑定导入服务，资产表跟 catalog 走，
    // 列表选中在中央预览标签（地图下方分栏）打开（确认入库后才开标签）。
    dataPage->setProperty("paleo.page.importsvc", QVariant::fromValue<QObject *>(m_impl->m_previewDoc));
    const auto refreshCatalog = connectCatalogRefresh(m_impl->m_previewDoc->catalog(), m_impl->m_projectSvc, dataPage,
                                                     [this] { syncSeismicVolumeToDocks(false); });
    dataPage->refreshAssetTable(); syncSeismicVolumeToDocks(false);
    // B2（wave/deepen-perf）：导入队列生产 runner（GAPS G-2.3 收口）——串行
    // 驱动 + loud 任务池逐文件导入 + 取消/重试状态机。面板持有 runner 闭包
    //（shared_ptr Hub 续命，GUI 线程投递），适配器本体随本栈析构不悬空。
    if (taskSvc && dataPage->listPanel())
    {
      paleo::dataops::FolderImportQueueAdapter importRunner(m_impl->m_previewDoc, taskSvc);
      importRunner.attach(dataPage->listPanel()->importQueuePanel());
    }
    // D6 地图→表联动：画布上拾取的实体（WellMapLink → ctx）→ 资产表选中
    // 其已决关联的行；选中走同一条 assetActivated → 预览照开。
    if (m_impl->m_selection)
      connect(m_impl->m_selection, &SelectionContext::selectionChanged, dataPage,
              [dataPage](const QStringList &ids, const QString &origin) {
                if (origin != QLatin1String("datapreview") && origin != QLatin1String("datatree"))
                  dataPage->selectAssetsForEntities(ids);
              });

    // ---- T20 余项：catalogOpenFailed 的状态栏露出 ----
    // 常驻红胶囊（DESIGN.md error token）写打开失败原因；恢复（工程重开且
    // catalog 打开成功）前，数据页的导入类动作保持禁用——失败的 catalog 拒
    // 绝写入，导入必然失败，不给用户一个假入口。
    auto *catalogError =
        PaleoTheme::capsuleLabel(QString(), PaleoTheme::CapsuleKind::Error, this);
    catalogError->setObjectName(QStringLiteral("statusCatalogError"));
    catalogError->hide();
    statusBar()->addPermanentWidget(catalogError);
    // #481 P2-4：与 attach.cpp 的 applyProjectGate 同一套 tooltip 存还纪律
    //（门态存 paleoGateSavedTip、开门还原），且开门与工程门取与——目录禁令
    // 解除≠全局门放开，谁的禁令用谁的理由（旧实现开门清空原 tooltip、不
    // 看工程门就 enable）。
    const auto setImportsEnabled = [this](bool enabled) { setImportToolsEnabled(enabled); };
    connect(m_impl->m_previewDoc, &PreviewDocService::catalogOpenFailed, this,
            [catalogError, setImportsEnabled](const QString &error) {
              const QString fullMsg = tr("数据目录打开失败：%1").arg(error);
              catalogError->setToolTip(fullMsg);
              catalogError->setText(fullMsg);
              catalogError->setMinimumWidth(catalogError->sizeHint().width());
              catalogError->show();
              setImportsEnabled(false);
            });
    // 恢复：projectOpened 后（AppContext 已同步重设 projectDir）错误清空 →
    // 收告警、放开导入。
    if (m_impl->m_projectSvc)
      connect(m_impl->m_projectSvc, &QgisProjectService::projectOpened, this,
              [this, catalogError, setImportsEnabled, refreshCatalog](const QString &) {
                if (m_impl->m_previewTabs && m_impl->m_projectSvc)
                  m_impl->m_previewTabs->setProject(m_impl->m_projectSvc->project());
                if (m_impl->m_previewDoc->catalogOpenError().isEmpty())
                {
                  catalogError->hide();
                  setImportsEnabled(true);
                }
                else
                  setImportsEnabled(false); // 换了个工程仍然失败 → 保持禁用
                refreshCatalog();
              });
    DataPreviewTabs *preview = m_impl->m_previewTabs;
    if (preview)
    {
      if (m_impl->m_previewDoc)
        preview->setDocService(m_impl->m_previewDoc);
      connect(dataPage->listPanel(), &DataListPanel::assetAssociationChanged, preview, &DataPreviewTabs::refreshAssetAssociations);
      preview->setTaskService(taskSvc); // D1：剖面索引/解码异步化（nullptr 时请求按 missingExecutor 立即失败，#1170）
      const auto openGraph = [this](const QString &asset, const QString &version) {
        openDataGraph(asset, version);
      };
      connect(dataPage, &DataPage::graphRequested, this, openGraph);
      connect(dataPage, &DataPage::entityGraphRequested, this,
              [this](const QString &entity, const QString &asset, const QString &version) { openDataGraph(asset, version, entity); });
      connect(preview, &DataPreviewTabs::graphRequested, this, openGraph);
      connect(dataPage->graphPage(), &DataGraphPage::taskCenterRequested,
              this, &PaleoMainWindow::openTaskCenter);
      connectGraphManagement(this, dataPage, m_impl->m_previewDoc);
      attachProjectDashboard(dataPage, preview);
      // D11 临时配准：GeoJSON 标签手工仿射 → DERIVED + 水印图层（#973 批3：编排归组装根注入）。
      connect(preview, &DataPreviewTabs::provisionalRegistrationRequested, this,
              [this](const QString &assetId, const QVariantMap &params) {
                applyProvisionalRegistration(assetId, params);
              });
      connect(dataPage, &DataPage::versionActivated, preview, &DataPreviewTabs::openVersion);
      connect(preview, &DataPreviewTabs::versionContextChanged, dataPage, &DataPage::focusVersion);
      connect(dataPage, &DataPage::assetActivated, preview, &DataPreviewTabs::openAsset);
      connect(dataPage, &DataPage::assetActivated, dataPage,
              [preview, dataPage](const QString &assetId) {
                dataPage->selectAsset(assetId);
                // 已有预览可能保留历史版本；列表重选不能用 latest 覆盖它。
                if (preview->currentAssetKey() == assetId)
                {
                  const QString vid = preview->currentVersionId();
                  if (!vid.isEmpty()) dataPage->focusVersion(assetId, vid);
                }
              });
      connect(dataPage, &DataPage::assetWellActivated, preview, &DataPreviewTabs::openAssetForWell);
      connect(dataPage, &DataPage::modelWellChartRequested, preview, &DataPreviewTabs::openModelWell);
      connect(dataPage, &DataPage::seismicLineActivated, preview,
              [preview](const QString &aid, const QString &mode) {
                preview->openSeismicLine(aid, mode, 0, 0.0);
              });

      connect(preview, &DataPreviewTabs::requestShowOnMainCanvas, this, [this]() {
        if (m_impl->m_workspaceStack)
          m_impl->m_workspaceStack->setCurrentIndex(0);
      });
      connectPreviewContext(dataPage, preview);
      // well_head 预览 / 井树选中 → 地图高亮该井（§4；Direction B 经 SelectionContext）。
      if (m_impl->m_selection)
      {
        connect(dataPage, &DataPage::wellSelected, this,
                [this](const QString &wellEntityId) {
                  m_impl->m_selection->setSelection({wellEntityId}, QStringLiteral("datatree"));
                });
        connect(preview, &DataPreviewTabs::wellSelected, this,
                [this, dataPage](const QString &wellEntityId) {
                  dataPage->focusWell(wellEntityId); m_impl->m_selection->setSelection({wellEntityId}, QStringLiteral("datapreview"));
                });
      }
      // horizon 预览「在地图上显示」（§4/T29 双向同步）：实例化派生栅格 →
      // 缩放到该图层 → 闪烁定位 ~400ms → 勾上图层树节点 → 按钮置「已在
      // 地图上」；图层树里取消勾选时按钮态跟随（node visibilityChanged，
      // QGIS 4：可见性归图层树管，不在 QgsMapLayer 上）。
      if (m_impl->m_layerSvc)
        connect(preview, &DataPreviewTabs::showHorizonOnMapRequested, this,
                [this, preview](const QString &layerId) {
                  QString err;
                  QgsMapLayer *layer = m_impl->m_layerSvc->instantiate(layerId, &err);
                  if (!layer)
                  {
                    QgsMessageLog::logMessage(tr("在地图上显示失败：%1").arg(err),
                                              QStringLiteral("Paleo"), Qgis::Critical);
                    return;
                  }
                  if (m_impl->m_canvasCtl)
                  {
                    m_impl->m_canvasCtl->zoomToLayer(layerId);
                    flashHorizonLayer(layer);
                  }
                  QgsProject *proj = m_impl->m_projectSvc ? m_impl->m_projectSvc->project() : nullptr;
                  QgsLayerTree *treeRoot = proj ? proj->layerTreeRoot() : nullptr;
                  if (QgsLayerTreeLayer *node =
                          treeRoot ? treeRoot->findLayer(layer->id()) : nullptr)
                  {
                    node->setItemVisibilityChecked(true); // 显示意图（可能已在）
                    // 重复点击同一图层不叠加 connect：节点属性作去重标记
                    // （UniqueConnection 只支持成员函数槽，lambda 不可用）。
                    if (!node->property("paleo.visSync").toBool())
                    {
                      node->setProperty("paleo.visSync", true);
                      connect(node, &QgsLayerTreeNode::visibilityChanged, preview,
                              [preview, layerId](QgsLayerTreeNode *n) {
                                preview->setHorizonOnMap(
                                    layerId, n->itemVisibilityChecked());
                              });
                    }
                  }
                  preview->setHorizonOnMap(layerId, true);
                });
    }
    wireDataImportRequests(dataPage, importSvc, preview);
  }
    // Imported assets feed the bottom-dock correlation panel and the central
    // preview tabs (§4: the preview tab opens only after the import is
    // confirmed; 地震预览不再走底栏面板，预览壳直接按资产渲染测线控件)。
    DataPreviewTabs *previewForImport = m_impl->m_previewTabs;
    // m_previewDoc 只由组装根/测试夹具注入；无注入的壳在此处
    // connect(nullptr)——产生空连接告警且接线静默失效，一并挪进守卫。
    if (m_impl->m_previewDoc)
      connect(m_impl->m_previewDoc, &PreviewDocService::assetImported, this,
              [this, previewForImport](const QString &kind, const QString &assetId, const QString &) {
                // 文件夹导入期间不逐文件开标签——确认后只开井口标签（§4）。
                if (previewForImport && !m_impl->m_folderImportActive)
                  previewForImport->openAsset(assetId);
                // (#156：井集与工程打开同一来源——catalog 全部 well_log)。
                if (kind == QLatin1String("well_log"))
                  refreshCorrelationWells();
              });
}

void PaleoMainWindow::openDataGraph(const QString &asset, const QString &version,
                                   const QString &entity, bool lineage) {
  auto *dataPage = findChild<DataPage *>();
  if (!dataPage || !m_impl->m_previewTabs || !m_impl->m_previewDoc || !m_impl->m_previewDoc->catalog()) return;
  auto *catalog = m_impl->m_previewDoc->catalog();
  if ((!version.isEmpty() && catalog->versionById(version).id.isEmpty()) ||
      (!asset.isEmpty() && catalog->assetById(asset).id.isEmpty()) ||
      (!entity.isEmpty() && catalog->entityById(entity).id.isEmpty())) {
    paleo::ui::PaleoNotify::statusHint(this, tr("关联资料已移除或不属于当前工区"), 8000); return;
  }
  showPage(QStringLiteral("data"));
  if (!version.isEmpty()) dataPage->focusVersion(catalog->versionById(version).assetId, version);
  else if (!asset.isEmpty()) dataPage->selectAsset(asset);
  else if (!entity.isEmpty()) dataPage->selectAssetsForEntities({entity});
  auto *graph = dataPage->graphPage();
  graph->setProperty("paleo.graph.assetId", asset);
  graph->setProperty("paleo.graph.versionId", version);
  graph->setProperty("paleo.graph.entityId", entity);
  graph->setPresentation(dataPage->listPanel()->graphPresentation());
  m_impl->m_previewTabs->openWorkspace(graph, tr("资料图谱"));
  if (lineage) graph->openLineage(asset, version);
  else graph->openRelations(asset, version, entity);
} // W4：资料图谱是中央文档（openWorkspace 已登记并激活），不再硬切堆叠面板
void PaleoMainWindow::openAssetWithView(const QString &assetId, const QString &viewTypeId)
{
  if (assetId.isEmpty())
    return;
  using namespace paleo::workspace;
  if (viewTypeId == QLatin1String(ViewTypeIds::kSeismic3D)) {
    setProperty("paleo.seismicTargetAsset", assetId);
    syncSeismicVolumeToDocks(true);
    setProperty("paleo.seismicTargetAsset", QVariant());
    if (m_impl->m_workspaceDocuments)
      m_impl->m_workspaceDocuments->openDocument(QStringLiteral("seismic3dDock"));
    return;
  }
  if (viewTypeId == QLatin1String(ViewTypeIds::kSeismicSection)) {
    setProperty("paleo.seismicTargetAsset", assetId);
    syncSeismicVolumeToDocks(true);
    setProperty("paleo.seismicTargetAsset", QVariant());
    if (auto *dock = paleo::docking::ShellWidgetRegistry::findIn<QDockWidget>(
            this, QStringLiteral("seismicSectionDock")))
      WorkspaceDockDocuments::open(this, dock);
    return;
  }
  if (viewTypeId == QLatin1String(ViewTypeIds::kStratigraphyCorr)) {
    if (DataCatalog *cat = m_impl->m_previewDoc ? m_impl->m_previewDoc->catalog() : nullptr; cat && m_impl->m_selection) {
      QStringList linkedWells;
      for (const EntityAssetLink &l : cat->linksForAsset(assetId))
        if (!l.unresolved && !l.entityId.isEmpty()) linkedWells.append(l.entityId);
      if (!linkedWells.isEmpty()) m_impl->m_selection->setSelection(linkedWells, QStringLiteral("tree"));
    }
    showPage(QStringLiteral("correlation"));
    return;
  }
  if (viewTypeId == QLatin1String(ViewTypeIds::kWellSection)) {
    if (DataCatalog *cat = m_impl->m_previewDoc ? m_impl->m_previewDoc->catalog() : nullptr; cat && m_impl->m_selection) {
      QStringList linkedWells;
      for (const EntityAssetLink &l : cat->linksForAsset(assetId))
        if (!l.unresolved && !l.entityId.isEmpty()) linkedWells.append(l.entityId);
      if (!linkedWells.isEmpty()) m_impl->m_selection->setSelection(linkedWells, QStringLiteral("tree"));
    }
    if (m_impl->m_wellSectionDock)
      WorkspaceDockDocuments::open(this, m_impl->m_wellSectionDock);
    return;
  }
  if (viewTypeId == QLatin1String(ViewTypeIds::kWellComposite)) {
    if (DataCatalog *cat = m_impl->m_previewDoc ? m_impl->m_previewDoc->catalog() : nullptr; cat && m_impl->m_selection) {
      for (const EntityAssetLink &l : cat->linksForAsset(assetId)) {
        if (!l.unresolved && !l.entityId.isEmpty()) {
          m_impl->m_selection->setSelection({l.entityId}, QStringLiteral("tree"));
          break;
        }
      }
    }
    showPage(QStringLiteral("data"));
    if (m_impl->m_previewTabs) m_impl->m_previewTabs->openAsset(assetId);
    return;
  }
  if (viewTypeId == QLatin1String(ViewTypeIds::kMap2D)) {
    showPage(QStringLiteral("compose"));
    if (m_impl->m_previewTabs)
      m_impl->m_previewTabs->openAsset(assetId);
    return;
  }
  showPage(QStringLiteral("data"));
  if (m_impl->m_previewTabs)
    m_impl->m_previewTabs->openAsset(assetId);
}

LayerPropertiesDialog *PaleoMainWindow::layerPropertiesDialog() const { return m_impl ? m_impl->m_layerProps : nullptr; }
WorkspaceDockDocuments *PaleoMainWindow::workspaceDocuments() const { return m_impl ? m_impl->m_workspaceDocuments : nullptr; }
void PaleoMainWindow::setBeforeDestroyCallback(std::function<void()> cb) { if (m_impl) m_impl->m_beforeDestroy = std::move(cb); }

void PaleoMainWindow::openReferenceOverlayDialog()
{
  DataCatalog *cat = m_impl->m_previewDoc ? m_impl->m_previewDoc->catalog() : nullptr;
  const QString projDir = m_impl->m_projectSvc ? QFileInfo(m_impl->m_projectSvc->projectPath()).absolutePath() : QString();
  const QString activeH = m_impl->m_selection ? m_impl->m_selection->activeHorizon() : QString();
  const QString activeU = m_impl->m_selection ? m_impl->m_selection->activeUnit().intervalId : QString();
  QString status;
  const int n = LayerTreeAddDialog::promptAndAddLayers(
      this, m_impl->m_projectSvc, m_impl->m_canvasCtl, m_impl->m_layerSvc, cat, projDir, activeH, activeU, &status);
  if (n > 0 && statusBar() && !status.isEmpty())
    paleo::ui::PaleoNotify::statusHint(this, status, 5000);
}

bool PaleoMainWindow::openPaleogeographicMapForEditing(const QString &assetId)
{
  if (!m_impl->m_projectSvc || m_impl->m_projectSvc->projectPath().isEmpty() || m_impl->m_projectSvc->isOpening()) {
    PaleoNotify::warning(this, tr("编辑古地理图"), tr("请先打开工程。"));
    return false;
  }
  if (isProjectReadOnly()) {
    PaleoNotify::warning(this, tr("编辑古地理图"), tr("当前工程为只读模式，不能编辑古地理图。"));
    return false;
  }
  showPage(QStringLiteral("compose"));
  DataCatalog *cat = m_impl->m_previewDoc ? m_impl->m_previewDoc->catalog() : nullptr;
  const QString projDir = QFileInfo(m_impl->m_projectSvc->projectPath()).absolutePath();
  const QString activeH = m_impl->m_selection ? m_impl->m_selection->activeHorizon() : QString();
  const QString activeU = m_impl->m_selection ? m_impl->m_selection->activeUnit().intervalId : QString();
  const auto resolved = assetId.trimmed().isEmpty()
      ? QgisAuxiliaryLayerHelper::resolveEditablePaleomapLayer(
            m_impl->m_projectSvc, m_impl->m_canvasCtl, m_impl->m_layerSvc, cat, projDir, activeH, activeU)
      : QgisAuxiliaryLayerHelper::ensureCatalogAssetEditableOnMap(
            m_impl->m_projectSvc, m_impl->m_canvasCtl, m_impl->m_layerSvc, cat, projDir, assetId.trimmed());
  if (!resolved) {
    PaleoNotify::warning(this, tr("编辑古地理图"), resolved.message());
    return false;
  }
  if (resolved.value().isEmpty()) {
    if (auto *d = commandDispatcher())
      (void)d->trigger(QStringLiteral("compose.newMap"), d->currentContext());
    if (statusBar())
      paleo::ui::PaleoNotify::statusHint(this, tr("当前层位尚无古地理图矢量层，已引导新建相图"), 6000);
    return true;
  }
  if (auto *d = commandDispatcher())
    (void)d->trigger(QStringLiteral("edit.mode"), d->currentContext(),
                     {{QStringLiteral("checked"), true}});
  if (statusBar())
    paleo::ui::PaleoNotify::statusHint(this, tr("已进入古地理图编辑模式"), 5000);
  return true;
}

void PaleoMainWindow::openSplitMap2DView(const QString &title)
{
  using namespace paleo::workspace;
  if (!m_impl->m_workspaceDocuments || !viewRegistry())
    return;
  static int s_seq = 0;
  const QString docId = QStringLiteral("map2d:compare:%1").arg(++s_seq);
  ViewOpenRequest req;
  req.preferredViewTypeId = QString::fromLatin1(ViewTypeIds::kMap2D);
  req.linkageChannel = LinkageChannel::A;
  const auto created = viewRegistry()->createView(req, this);
  if (!created || !created.value() || !created.value()->widget())
    return;
  IPaleoView *view = created.value();
  QWidget *vw = view->widget();
  const QString tabTitle = title.trimmed().isEmpty()
      ? tr("2D 对比图 %1").arg(s_seq)
      : title.trimmed();
  vw->setProperty("paleo.viewInstanceId", view->viewInstanceId());
  const bool ownsSelf = (dynamic_cast<QWidget *>(view) == vw);
  QObject::connect(vw, &QObject::destroyed, vw, [view, ownsSelf] {
    if (!ownsSelf) delete view;
  });
  m_impl->m_workspaceDocuments->adoptDocument(docId, vw, tabTitle, true);
  m_impl->m_workspaceDocuments->setDocumentViewType(docId, QString::fromLatin1(ViewTypeIds::kMap2D));
  m_impl->m_workspaceDocuments->openDocument(docId);
  (void)m_impl->m_workspaceDocuments->splitDocument(docId, paleo::docking::DockSide::Right);
}

void PaleoMainWindow::openAssetSplitRight(const QString &assetId)
{
  if (assetId.isEmpty() || !m_impl->m_previewTabs || !m_impl->m_workspaceDocuments)
    return;
  m_impl->m_previewTabs->openAsset(assetId);
  const QString docId = m_impl->m_workspaceDocuments->currentDocumentId();
  if (!docId.isEmpty())
    (void)m_impl->m_workspaceDocuments->splitDocument(docId, paleo::docking::DockSide::Right);
}

void PaleoMainWindow::openReferenceSplitPicker()
{
  if (QGuiApplication::platformName() == QLatin1String("offscreen"))
    return;
  static const QSet<QString> kSpatialTypes{
      QStringLiteral("paleogeographic_map"), QStringLiteral("existing_paleomap"),
      QStringLiteral("facies_polygons"),     QStringLiteral("edited_facies"),
      QStringLiteral("composed_facies"),     QStringLiteral("single_factor_raster"),
      QStringLiteral("contour_lines"),       QStringLiteral("seismic_prediction"),
      QStringLiteral("facies_fusion_raster"),QStringLiteral("horizon"),
      QStringLiteral("source_sink_system"),  QStringLiteral("boundary"),
      QStringLiteral("fault_set"),           QStringLiteral("well_head"),
      QStringLiteral("geojson"),             QStringLiteral("vector"),
      QStringLiteral("raster"),              QStringLiteral("shapefile")};

  QDialog dlg(this);
  dlg.setObjectName(QStringLiteral("referenceSplitPickerDialog"));
  dlg.setWindowTitle(tr("同屏对比与参考图层"));
  dlg.resize(520, 480);
  auto *lay = new QVBoxLayout(&dlg);
  auto *filter = new QLineEdit(&dlg);
  filter->setObjectName(QStringLiteral("refPickerFilterEdit"));
  filter->setPlaceholderText(tr("筛选视图、平面图或参考资料…"));
  filter->setClearButtonEnabled(true);
  lay->addWidget(filter);

  auto *tree = new QTreeWidget(&dlg);
  tree->setObjectName(QStringLiteral("refPickerTree"));
  tree->setHeaderLabels({tr("名称"), tr("类型 / 说明")});
  lay->addWidget(tree, 1);

  auto *grpOpen = new QTreeWidgetItem(tree, {tr("已打开视图"), QString()});
  if (m_impl->m_workspaceDocuments) {
    for (const auto &v : m_impl->m_workspaceDocuments->openViews()) {
      if (v.id.isEmpty()) continue;
      auto *item = new QTreeWidgetItem(grpOpen, {v.title, v.viewTypeId});
      item->setData(0, Qt::UserRole, QStringLiteral("openView"));
      item->setData(0, Qt::UserRole + 1, v.id);
    }
  }
  auto *grpPlan = new QTreeWidgetItem(tree, {tr("平面图 / 成果图件"), QString()});
  auto *grpOther = new QTreeWidgetItem(tree, {tr("其他参考资料"), QString()});
  if (DataCatalog *cat = m_impl->m_previewDoc ? m_impl->m_previewDoc->catalog() : nullptr) {
    for (const CatalogAsset &a : cat->assets()) {
      const bool spatial = kSpatialTypes.contains(a.type);
      auto *parent = spatial ? grpPlan : grpOther;
      auto *item = new QTreeWidgetItem(parent, {a.displayName, a.type});
      item->setData(0, Qt::UserRole, QStringLiteral("asset"));
      item->setData(0, Qt::UserRole + 1, a.id);
      item->setData(0, Qt::UserRole + 2, spatial);
    }
  }
  tree->expandAll();

  connect(filter, &QLineEdit::textChanged, &dlg, [tree](const QString &q) {
    const QString needle = q.trimmed();
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
      auto *top = tree->topLevelItem(i);
      bool any = false;
      for (int j = 0; j < top->childCount(); ++j) {
        auto *ch = top->child(j);
        const bool show = needle.isEmpty() ||
            ch->text(0).contains(needle, Qt::CaseInsensitive) ||
            ch->text(1).contains(needle, Qt::CaseInsensitive);
        ch->setHidden(!show);
        any |= show;
      }
      top->setHidden(!any && !needle.isEmpty());
    }
  });

  auto *btnRow = new QHBoxLayout;
  auto *newMapBtn = new QPushButton(tr("新建联动 2D 对比图"), &dlg);
  newMapBtn->setObjectName(QStringLiteral("refPickerNewMap2DBtn"));
  auto *overlayBtn = new QPushButton(tr("叠加为平面图层"), &dlg);
  overlayBtn->setObjectName(QStringLiteral("refPickerOverlayBtn"));
  overlayBtn->setEnabled(false);
  auto *splitBtn = new QPushButton(tr("右侧同屏打开"), &dlg);
  splitBtn->setObjectName(QStringLiteral("refPickerSplitRightBtn"));
  splitBtn->setEnabled(false);
  auto *closeBtn = new QPushButton(tr("关闭"), &dlg);
  btnRow->addWidget(newMapBtn);
  btnRow->addStretch(1);
  btnRow->addWidget(overlayBtn);
  btnRow->addWidget(splitBtn);
  btnRow->addWidget(closeBtn);
  lay->addLayout(btnRow);

  const auto syncButtons = [tree, overlayBtn, splitBtn] {
    QTreeWidgetItem *cur = tree->currentItem();
    const QString kind = cur ? cur->data(0, Qt::UserRole).toString() : QString();
    const bool hasItem = !kind.isEmpty();
    const bool isSpatial = cur && kind == QLatin1String("asset") && cur->data(0, Qt::UserRole + 2).toBool();
    splitBtn->setEnabled(hasItem);
    overlayBtn->setEnabled(isSpatial);
  };
  connect(tree, &QTreeWidget::currentItemChanged, &dlg, syncButtons);
  connect(newMapBtn, &QPushButton::clicked, &dlg, [this, &dlg] {
    openSplitMap2DView();
    dlg.accept();
  });
  connect(overlayBtn, &QPushButton::clicked, &dlg, [this, tree, &dlg] {
    QTreeWidgetItem *cur = tree->currentItem();
    if (!cur || cur->data(0, Qt::UserRole).toString() != QLatin1String("asset")) return;
    DataCatalog *cat = m_impl->m_previewDoc ? m_impl->m_previewDoc->catalog() : nullptr;
    const QString projDir = m_impl->m_projectSvc ? QFileInfo(m_impl->m_projectSvc->projectPath()).absolutePath() : QString();
    const auto r = QgisAuxiliaryLayerHelper::addCatalogAssetAsOverlay(
        m_impl->m_projectSvc, m_impl->m_canvasCtl, m_impl->m_layerSvc, cat, projDir,
        cur->data(0, Qt::UserRole + 1).toString(), true);
    if (!r) PaleoNotify::warning(&dlg, tr("叠加参考图层"), r.message());
    else dlg.accept();
  });
  connect(splitBtn, &QPushButton::clicked, &dlg, [this, tree, &dlg] {
    QTreeWidgetItem *cur = tree->currentItem();
    if (!cur) return;
    const QString kind = cur->data(0, Qt::UserRole).toString();
    const QString id = cur->data(0, Qt::UserRole + 1).toString();
    if (kind == QLatin1String("openView") && m_impl->m_workspaceDocuments)
      (void)m_impl->m_workspaceDocuments->splitDocument(id, paleo::docking::DockSide::Right);
    else if (kind == QLatin1String("asset"))
      openAssetSplitRight(id);
    dlg.accept();
  });
  connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
  dlg.exec();
}

void PaleoMainWindow::openTaskCenter() {
  exitWorkspaceFocus(this);
  if (auto *tabs = paleo::docking::ShellWidgetRegistry::findIn<QTabWidget>(
          this, QStringLiteral("bottomTabs")))
    if (auto *panel = paleo::docking::ShellWidgetRegistry::findIn<TaskPanel>(
            this, QStringLiteral("taskPanel"))) {
      tabs->setCurrentWidget(panel); panel->refresh();
    }
  if (m_impl->m_workbenchShell)
    m_impl->m_workbenchShell->setBottomVisible(true);
}

void PaleoMainWindow::wireDataImportRequests(DataPage *dataPage, DataImportService *importSvc, DataPreviewTabs *preview) {
    connect(dataPage, &DataPage::importRequested, this,
            [this, importSvc, preview](const QString &kind) {
              if (kind.startsWith(QLatin1String("paleomap"))) return;
              if (kind == QLatin1String("offline_basemap")) { openOfflineBasemapImport(m_impl->m_projectSvc, m_impl->m_layerSvc, m_impl->m_taskSvc, this); return; }
              if (!m_impl->m_projectSvc || m_impl->m_projectSvc->projectPath().isEmpty() ||
                  isProjectReadOnly() || m_impl->m_projectSvc->isOpening())
              {
                const QString msg = !m_impl->m_projectSvc || m_impl->m_projectSvc->projectPath().isEmpty()
                                        ? tr("请先打开工程，再导入资料")
                                    : m_impl->m_projectSvc->isOpening() ? tr("工程正在打开，请稍后再导入")
                                                                : tr("工程以只读模式运行（写操作已禁用）");
                if (statusBar())
                  paleo::ui::PaleoNotify::statusHint(this, msg, 12000);
                PaleoNotify::warning(this, tr("导入资料"), msg);
                return;
              }
              const auto session = m_impl->m_projectSvc->sessionId();
              if (kind == QLatin1String("original_package")) { pickOriginalPackage(session); return; }
              ImportSourceDialog source(kind, this);
              if (source.exec() != QDialog::Accepted) return;
              if (m_impl->m_projectSvc->sessionId() != session) { PaleoNotify::warning(this, tr("导入资料"), tr("工程已变化，请重新选择资料。")); return; }
              if (!source.folder().isEmpty()) { runFolderImportAt(importSvc, source.folder(), kind); return; }
              const auto picked = source.files();
              if (picked.isEmpty()) return;
              // Single files share the batch preview, ownership, hash and retry contract.
              runFilesImportAt(importSvc, picked, kind);
            });
}

void PaleoMainWindow::attachProjectDashboard(DataPage *dataPage, DataPreviewTabs *preview)
{
  connect(dataPage, &DataPage::surveyAreaActivated, preview, &DataPreviewTabs::openSurveyArea);
  connect(dataPage, &DataPage::projectDashboardActivated, preview, &DataPreviewTabs::openProjectDashboard);
  if (!m_impl->m_projectSvc) return;
  preview->setProject(m_impl->m_projectSvc->project());
  const auto schedule = [this, dataPage, preview] {
    const auto session = m_impl->m_projectSvc->sessionId();
    const auto page = currentPage();
    // projectOpened 的同步槽先完成目录绑定；新建、同步打开与后台打开共用此入口。
    QTimer::singleShot(0, this, [this, dataPage, preview, session, page] {
      if (!m_impl->m_projectSvc || m_impl->m_projectSvc->sessionId() != session || m_impl->m_projectSvc->projectPath().isEmpty()) return;
      // W4 D7：先按会话恢复；恢复不出任何文档且页面没变才开看板（看板自己也是预览文档）。
      const int restored = restoreViewSession(session);
      // 已开过任何文档（含停靠文档）也视为显式导航：不把看板压到用户刚开的视图上。
      const bool noDocuments = !m_impl->m_workspaceDocuments || m_impl->m_workspaceDocuments->documentNames().isEmpty();
      if (restored == 0 && noDocuments && preview->tabCount() == 0 && currentPage() == page) {
        showPage(QStringLiteral("data"));
        preview->openProjectDashboard();
        dataPage->selectAsset(QStringLiteral("project_dashboard"));
      }
    });
  };
  connect(m_impl->m_projectSvc, &QgisProjectService::projectOpened, this, schedule);
  if (!m_impl->m_projectSvc->projectPath().isEmpty()) schedule();
}
