// 层：视图
// paleomainwindow_attach_linkage — 数据列表联动/打开路由接线与视图联动注册
//（从 paleomainwindow_attach_data / paleomainwindow_undogroup 拆出，守住文件规模预算）。
#include "paleomainwindow.h"
#include "paleomainwindow_impl.h"

#include "../catalog/datacatalog.h"
#include "../linkage/selectioncontext.h"
#include "../linkage/viewlinkagehub.h"
#include "../qgis/qgisauxiliarylayerhelper.h"
#include "../qgis/qgisprojectservice.h"
#include "../services/previewdoc.h"
#include "../services/workspace/viewdescriptor.h"
#include "../workflow/commanddispatcher.h"
#include "datapreview/datapreviewtabs.h"
#include "notifications/paleonotify.h"
#include "paleonotify.h"
#include "pages/datapage.h"
#include "pages/datalist.h"
#include "ui/host/ipaleoview.h"
#include "workspace/compositeviewtab.h"
#include "workspace/map2dview.h"
#include "workspace/mapcanvaslinkageadapter.h"
#include "workspacedockdocuments.h"

#include <QFileInfo>
#include <QStatusBar>
#include <QWidget>

void PaleoMainWindow::attachDataListLinkage(DataPage *dataPage)
{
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
          dl->notifySeismicSectionToggleMapVisibleRequested(item.id, true);
          dl->notifySeismicSectionLocateRequested(item.id);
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
        if (auto *dl = findChild<DataListPanel *>()) dl->notifyModelWellChartRequested(modelWellId, wellName);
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
      if (auto *dl = findChild<DataListPanel *>()) dl->notifySeismicLineActivated(assetId, sliceAxis);
      if (mode == QLatin1String("split") && m_impl->m_workspaceDocuments) {
        const QString docId = m_impl->m_workspaceDocuments->currentDocumentId();
        if (!docId.isEmpty()) (void)m_impl->m_workspaceDocuments->splitDocument(docId, paleo::docking::DockSide::Right);
      }
    }
  });
}

void PaleoMainWindow::registerLinkageView(paleo::workspace::ViewLinkageHub *hub,
                                          const QString &activeInstanceId,
                                          paleo::workspace::LinkageChannel defaultChannel)
{
  using namespace paleo::workspace;
  if (activeInstanceId == QLatin1String("surface.compose")) {
    MapCanvasLinkageAdapter::Hooks mapHooks;
    mapHooks.onSelectWells = [this](const QStringList &wellIds) {
      if (m_impl && m_impl->m_selection && !wellIds.isEmpty())
        m_impl->m_selection->setSelection(wellIds, QStringLiteral("linkage"));
    };
    mapHooks.onActiveHorizonChanged = [this](const QString &horizon) {
      if (m_impl && m_impl->m_selection && !horizon.isEmpty())
        m_impl->m_selection->setActiveHorizon(horizon);
    };
    mapHooks.onHighlightPoint = [this](double x, double y, const QString &crs, bool) {
      for (Map2DView *mv : findChildren<Map2DView *>()) {
        if (mv && mv->isVisible()) (void)mv->ensureExtentVisible(x - 100.0, y - 100.0, x + 100.0, y + 100.0, crs);
      }
    };
    new MapCanvasLinkageAdapter(hub, activeInstanceId, defaultChannel, std::move(mapHooks), this);
    return;
  }
  hub->registerView(activeInstanceId, defaultChannel, ViewCapability::SupportsStratigraphicContext, {});
}
