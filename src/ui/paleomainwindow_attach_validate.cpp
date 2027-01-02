// 层：视图
// paleomainwindow_attach_validate — 验证与布井辅助接线（W4 拆分段）
#include "paleomainwindow.h"
#include "paleomainwindow_impl.h"
#include "ui/docking/shellwidgetregistry.h"
#include "workspacedockdocuments.h"

#include "../qgis/qgiscanvascontroller.h"
#include "../linkage/threewaylocator.h"
#include "../catalog/datacatalog_api.h"
#include "wellsection/wellsectionpanel.h"
#include "datapreview/datapreviewtabs.h"
#include "pages/pagepanels.h"
#include "pages/pageshared.h"
#include "pages/datalist.h"
#include "pages/wellsitingpanel.h"
#include "qgis/coordinatemaptool.h"
#include "../workflow/wellsitingworkflow.h"
#include "../workflow/workflows.h"
#include "../services/errorhub.h"

#include "paleofiledialog.h"
#include "notifications/paleonotify.h"
#include <QStackedLayout>

#include <QStatusBar>
#include <QSet>
#include <QTabWidget>
#include "paleonotify.h"

// ---------------------------------------------------------------------------
// 验证页接线：三方定位 + 剖面跳页 + 发布门刷新钩（W4 拆分段）
// ---------------------------------------------------------------------------
void PaleoMainWindow::attachValidatePage(ValidatePage *validatePage,
                                         ValidationWorkflow *validate,
                                         DataImportService *importSvc)
{
  if (validate && validatePage)
  {
    // 问题 → 地图/连井联动（阶段C，预览壳重排）：地图移到井点 + 连井滚到
    // 井/分层；地震测线不再走底栏 gotoLine，由「在数据页看这条剖面」显式
    // 切页打开（threewaylocator.h）。缺面板的字段自动跳过。
    auto *threeWay = new ThreeWayLocator(m_impl->m_canvasCtl, this);
    // 验证定位先挂上声明图层，再缩放。问题行的 layerId 是清单 id，不是临时画布对象。
    connect(validatePage, &ValidatePage::locateRequested, this,
            [this](const QString &layerId, const QString &, const QVariantMap &) {
              revealDeclaredLayer(layerId, false);
            });
    connect(validatePage, &ValidatePage::locateRequested, threeWay,
            &ThreeWayLocator::locate);
    // 「测井对比」底栏页签已移除（2026-10-11 用户要求）：连井滚动意图落到
    // 连井剖面 dock——多井对比的现存归宿。目标井不在当前剖面井集里就只留
    // 地图定位，不强行换剖面。
    connect(threeWay, &ThreeWayLocator::bottomTabFocusRequested, this,
            [this](const QString &tabId) {
              if (tabId == QLatin1String("correlation") && m_impl->m_workspaceDocuments)
              {
                m_impl->m_workspaceDocuments->openDocument(QStringLiteral("wellSectionDock"));
              }
            });
    connect(threeWay, &ThreeWayLocator::correlationFocusRequested, this,
            [this](const QString &wellId, const QString &) {
              if (m_impl->m_wellSectionPanel &&
                  m_impl->m_wellSectionPanel->wellIds().contains(wellId))
                m_impl->m_wellSectionPanel->selectWell(wellId);
            });
    // 「在数据页看这条剖面」：切到数据管理页（预览分栏随之可见），打开/
    // 聚焦地震资产标签并把测线拨到载荷里的 inline/time_ms。载荷没有
    // asset_id——测线号落在哪个 survey 的 inline 范围就开它的链接资产
    // （主关联优先）；一条地震资产都没有就不跳页，不造假定位。
    connect(validatePage, &ValidatePage::seismicSectionRequested, this,
            [this, importSvc](const QVariantMap &payload) {
              if (!m_impl->m_previewTabs || !importSvc)
                return;
              const int line = payload.value(QStringLiteral("inline"), -1).toInt();
              if (line < 0)
                return;
              const double timeMs =
                  payload.value(QStringLiteral("time_ms"), -1.0).toDouble();
              DataCatalog *cat = m_impl->m_previewDoc ? m_impl->m_previewDoc->catalog() : nullptr;
              if (!cat) return;
              QSet<QString> candidates;
              const QString requested = payload.value(QStringLiteral("asset_id")).toString();
              for (const EntityAssetLink &l : cat->links())
              {
                if (l.unresolved || l.role != QLatin1String("seismic_volume") ||
                    l.assetId.isEmpty())
                  continue;
                const CatalogEntity s = cat->entityById(l.entityId);
                if (s.entityType == QLatin1String("seismic_survey") &&
                    line >= s.inlineMin && line <= s.inlineMax &&
                    (requested.isEmpty() || requested == l.assetId))
                  candidates.insert(l.assetId);
              }
              if (candidates.size() != 1) {
                const QString msg = candidates.isEmpty()
                    ? tr("没有匹配该剖面的地震资料，请在数据管理中检查测区与资料关联")
                    : tr("多个地震资料包含该测线，无法唯一定位；请在数据管理中选择对应资料");
                if (ErrorHub *hub = ErrorHub::global())
                  hub->raise(ErrorHub::Level::Warning, QStringLiteral("validate"),
                             tr("地震剖面跳转失败"),
                             tr("%1（inline=%2，候选 %3 个）")
                                 .arg(msg).arg(line).arg(candidates.size()));
                paleo::ui::PaleoNotify::statusHint(this, msg, 12000);
                return;
              }
              const QString assetId = *candidates.cbegin();
              showPage(QStringLiteral("data"));
              m_impl->m_previewTabs->openSeismicLine(
                  assetId, QStringLiteral("inline"), line, timeMs);
            });
    // 阶段E 发布门：验证跑完 → 重算逐井残差覆盖（attachMapping 装的钩子，
    // 未装则无事发生）。
    connect(validate, &ValidationWorkflow::validationDone, this,
            [this](int) { if (m_impl->m_refreshPublishGate) m_impl->m_refreshPublishGate(); });
  }
}

// ---------------------------------------------------------------------------
// 方向34：井网辅助接线（验证页双页签 + 地图布点 + 导出）
// ---------------------------------------------------------------------------
void PaleoMainWindow::attachWellSiting(WellSitingWorkflow *wf)
{
  m_impl->m_wellSitingWf = wf;
  if (!wf)
    return;

  // 幂等：页签已建则只刷面板（重挂工程作用域数据）。过滤器注入与
  // plannedWellsChanged→refreshAssetTable 连接也在守卫内——二次调用不叠加。
  if (!m_impl->m_wellSitingPanel)
  {
    // M2 可见性统一：数据页「计划井」组与 siting 文档 retired 面一致——
    // siting 面删的计划井不滞留数据页；变化即刷资产树（公共槽）。
    if (auto *listPanel = paleo::docking::ShellWidgetRegistry::findIn<DataListPanel>(
            this, QStringLiteral("dataListPanel")))
    {
      listPanel->setPlannedVisibilityFilter(
          [wf](const QString &id) { return !wf->isPlannedRetired(id); });
      connect(wf, &WellSitingWorkflow::plannedWellsChanged, listPanel,
              [listPanel]() { listPanel->refreshAssetTable(); });
    }

    auto *host = findChild<QWidget *>(QStringLiteral("rightPanelHost"));
    auto *stack = host ? qobject_cast<QStackedLayout *>(host->layout()) : nullptr;
    if (!stack)
      return;
    const int idx = paleo::pagesinternal::kPageIds.indexOf(QStringLiteral("validate"));
    if (idx < 0 || idx >= stack->count())
      return;
    // PW-042：页序表下标须真对应验证页（否则会把别的页包进页签）；takeAt/
    // insertWidget 会移动 currentIndex——记下并在替换后还原，避免当前页漂移。
    if (QWidget *atIdx = stack->widget(idx);
        !atIdx || !atIdx->findChild<QWidget *>(QStringLiteral("validatePageScroll")))
      return;
    const int prevCurrent = stack->currentIndex();
    QLayoutItem *taken = stack->takeAt(idx);
    QWidget *validatePage = taken ? taken->widget() : nullptr;
    delete taken;
    if (!validatePage)
      return;

    auto *tabs = new QTabWidget(host);
    tabs->setObjectName(QStringLiteral("validatePageTabs"));
    tabs->addTab(validatePage, tr("验证"));
    auto *panel = new WellSitingPanel(wf, tabs);
    m_impl->m_wellSitingPanel = panel;
    if (m_impl->m_canvasCtl) panel->setCoordinateCanvas(m_impl->m_canvasCtl->canvasWidget());
    tabs->addTab(panel, tr("布井辅助"));
    stack->insertWidget(idx, tabs);
    if (prevCurrent >= 0 && prevCurrent < stack->count())
      stack->setCurrentIndex(prevCurrent);
    // 页签不变页义：验证页 ribbon/图层档案映射仍按 "validate" 走。

    // 地图布点意图 → 装拾取工具；拾取点回调面板入 catalog 计划井。
    connect(panel, &WellSitingPanel::mapPlacementRequested, this, [this]() {
      if (!m_impl->m_canvasCtl || !m_impl->m_wellSitingPanel)
        return;
      // #411：重复请求时拆掉仍挂着的旧工具（拾取/Esc 已自清，覆盖的是
      // 「还没点就再点一次」的替换泄漏）。顶替前补发 cancelled——旧工具
      // 可能是坐标对话框的地图选点（共用槽位），不发取消其 restore 回调
      // 被孤儿化、对话框永久隐藏（paleomainwindow_coordinates 同款）；仅
      // 对仍挂在画布上的旧工具补发，已完成的不再打扰。
      if (m_impl->m_sitingPickTool) {
        // #989：cancelled 归工具自己发——cancelIfActive 内部判活，
        // 顶替方只按序调用 + deleteLater，不再替工具伪发。
        m_impl->m_sitingPickTool->cancelIfActive();
        m_impl->m_sitingPickTool->deleteLater();
      }
      auto *tool = new PaleoCoordinateMapTool(m_impl->m_canvasCtl->canvas());
      m_impl->m_sitingPickTool = tool;
      connect(tool, &PaleoCoordinateMapTool::pointPicked, this,
              [this](const auto &point) {
                if (m_impl->m_wellSitingPanel)
                  m_impl->m_wellSitingPanel->placeMapPoint(point.x(), point.y());
              });
      connect(tool, &PaleoCoordinateMapTool::cancelled, this, [this] {
        paleo::ui::PaleoNotify::statusHint(this, tr("已取消地图布点"), 5000);
      });
      m_impl->m_canvasCtl->setMapTool(tool->nativeTool());
      paleo::ui::PaleoNotify::statusHint(this, tr("在地图上单击放置计划井（Esc 或右键取消）"), 8000);
    });

    // 导出：面板只报场景，文件对话框由壳统一管。
    connect(panel, &WellSitingPanel::exportRequested, this,
            [this](const QString &kind, const QString &scenarioId) {
              if (!m_impl->m_wellSitingWf)
                return;
              if (kind == QLatin1String("csv"))
              {
                const QString path = PaleoFileDialog::getSaveFileName(
                    this, tr("导出方案点位表"), QString(), tr("CSV 表 (*.csv)"));
                if (path.isEmpty())
                  return;
                QString err;
                if (!m_impl->m_wellSitingWf->exportScenarioCsv(scenarioId, path, &err))
                  PaleoNotify::warning(this, tr("导出方案点位表"), err);
                else
                  paleo::ui::PaleoNotify::statusHint(this, tr("已导出：%1").arg(path), 8000);
              }
              else if (kind == QLatin1String("chart"))
              {
                const QString path = PaleoFileDialog::getSaveFileName(
                    this, tr("导出覆盖对比图"), QString(), tr("PNG 图 (*.png)"));
                if (path.isEmpty())
                  return;
                QString err;
                if (!m_impl->m_wellSitingWf->exportComparisonChart(path, &err))
                  PaleoNotify::warning(this, tr("导出覆盖对比图"), err);
                else
                  paleo::ui::PaleoNotify::statusHint(this, tr("已导出：%1").arg(path), 8000);
              }
            });
  }
  else
  {
    m_impl->m_wellSitingPanel->reloadFromWorkflow();
  }
}
