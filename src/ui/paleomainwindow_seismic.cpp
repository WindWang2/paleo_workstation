// 层：视图
// paleomainwindow：地震体同步到各停靠面板（file-budget 拆分）

#include "paleomainwindow.h"
#include "paleomainwindow_impl.h"
#include "windowsizing_internal.h"
#include "paleomainwindow_internal.h"
#include "uienv_internal.h"
#include "paleodockmanager.h"
#include "paleotheme_tokens.h" // T32：焦点环/mono 数字面 token 出口；暗色翻案 token 全集
#include "datapreview/datapreviewtabs.h"
#include "decorations/paleodecorations.h"
#include "edittools/editingtoolbar.h"
#include "horizonchipbar.h"
#include "layout/mapbookcontroller.h" // #148：工程关闭时 resetProject
#include "layout/mapbookpanel.h"
#include "notifications/paleonotify.h"
#include "pages/pageshared.h" // kPageIds（W4 跨 TU 页序表）
#include "pages/predictpage.h" // setHorizons（工程打开填充预测页层位下拉）
#include "pages/constraintpage.h" // setHorizons（同上，单因素页）
#include "pages/validatepage.h" // clearResults（工程边界清验证产物展示）
#include "shortcuts/shortcutcatalog.h" // 方向63：注册表健康度进启动日志
#include "help/whatsthiscatalog.h"     // 方向63：壳控件 whatsThis 回填
#include <QComboBox> // findChildren<QComboBox*>（层位下拉 chip 联动）
#include <QGuiApplication>
#include <QScreen>
#include "ui/seismic3d/seismic3dviewpanel.h"
#include "ui/seismic3d/seismic3dviewpanel_agent.h"
#include "ui/seismic3d/seismic3dviewportwidget.h" // 3D 视口 presetView/fitToBounds
#include "ui/seismicsection/seismicsectiondockwidget.h"
#include "ui/seismicsection/seismicsection_agentdisplay.h" // L2：主剖面 Agent 显示层（来源绑定）
#include "../catalog/datacatalog.h"
#include "../domain/arearules.h"
#include "../domain/mappinghorizons.h" // baseHorizonFor（工程打开后的层位文案）
#include "../linkage/selectioncontext.h" // ctor 的 activeHorizonChanged 接线
#include "../workflow/sectionworkbench.h" // m_sectionWorkbench->cancelPreviewData（resetProjectScopedState）
#include "../qgis/qgiscanvascontroller.h"
#include "../qgis/qgisprojectservice.h"
#include "../qgis/qgislayerservice.h"
#include "../qgis/qgislayerprofile.h"
#include "../qgis/qgiseditingservice.h" // resolveDirtyLayerEdits 走编辑服务提交/回滚

#include "../services/paleotask.h"
#include "../services/toolavailability.h" // 全局门控（无工程置灰导入命令）
#include "../domain/fspathutils.h" // #291 QString↔filesystem::path 走 UTF-16（MSVC 窄构造按 ANSI 解码）
#include "../workflow/registration.h"
#include "../workflow/documentsession.h"
#include "../workflow/sectionworkbench.h" // cancelPreviewData 解引用需完整类型（#156；resetProjectScopedState 同款）
#include "domain/seismic/sgyvolume.h"
#include "metadata/paleoprojectstore.h"
#include "qgis/projectmapreference.h" // restoreCanvasExtent 的跨 CRS 范围换算
#include <QCloseEvent>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QListWidget>
#include <QPointer>
#include <QProgressBar>
#include <QSettings>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTableWidget>
#include <QTimer>
#include <memory>
#include "paleonotify.h"

void PaleoMainWindow::syncSeismicVolumeToDocks(bool includeLargeVolumes)
{
  if (m_impl->m_projectSvc && m_impl->m_projectSvc->isOpening()) return;
  DataCatalog *cat = m_impl->m_previewDoc ? m_impl->m_previewDoc->catalog() : nullptr;
  if (!cat || !cat->isOpen() || !m_impl->m_seismicTaskSvc)
    return;
  const auto selection=m_impl->m_documentSession ? m_impl->m_documentSession->interpretationSelection()
                                         : paleo::document::InterpretationSelection{};
  const bool pinned=selection.context.has_value();
  const auto &target=selection.volume;
  QStringList skipped;
  if ((pinned || !selection.error.isEmpty()) && m_impl->m_seismicOpenTask && m_impl->m_seismicOpenTask->running() &&
      (target.path.isEmpty() || QDir::cleanPath(target.path)!=QDir::cleanPath(m_impl->m_seismicOpenPath)))
    m_impl->m_seismicOpenTask->requestCancel();
  const auto seismicViewWaiting = [this, includeLargeVolumes] {
    auto *p3 = m_impl->m_seismic3dPanel; auto *docs = m_impl->m_workspaceDocuments; auto *sd = m_impl->m_seismicSectionDock;
    const bool sectionWaiting = sd && !sd->volume() && (sd->isVisible() || (docs && docs->isDocumentVisible("seismicSectionDock")));
    return includeLargeVolumes || sectionWaiting || (p3 && !p3->volume() && (p3->isVisible() || (docs && docs->isDocumentVisible("seismic3dDock"))));
  };
  if (!selection.error.isEmpty() || (pinned && !selection.context->targetVolume)) {
    if (seismicViewWaiting() && statusBar()) {
      const QString why = !selection.error.isEmpty() ? tr("地震体未装载：%1").arg(selection.error)
          : tr("当前解释未指定地震体，剖面与三维视图未装载");
      if (statusBar()->currentMessage() != why) paleo::ui::PaleoNotify::statusHint(this, why, 10000);
    }
    return;
  }
  const auto assets=pinned ? QVector<CatalogAsset>{cat->assetById(target.assetId)} : cat->assets();
  // 「打开方式」可临时指定目标资产（openAssetWithView 同步调用期间经动态属性传入）：
  // 只装载该资产，已装载时不再跳到其它体。
  const QString targetAssetId = property("paleo.seismicTargetAsset").toString();
  const bool targeted = !pinned && !targetAssetId.isEmpty();
  for (const CatalogAsset &asset : assets)
  {
    if (asset.type != QLatin1String("seismic"))
      continue;
    if (targeted && asset.id != targetAssetId)
      continue;
    const auto version = pinned ? cat->versionById(target.versionId) : cat->currentVersion(asset.id);
    // #226：解释登记链生产接线——dock 注入 catalog + 源体资产/版本 +
    // 解释产物目录（工程受管 artifacts/derived/interpretation：拾取 CSV/
    // 断层/属性扫描产物全部落此并登记 DERIVED，对 catalog/治理/版本溯源
    // 可见）。调用时现取工程目录（attach 期没有工程——同 #275 口径）。
    if (m_impl->m_seismicSectionDock && !version.id.isEmpty())
    {
      const QString projDir =
          m_impl->m_projectSvc && !m_impl->m_projectSvc->projectPath().isEmpty()
              ? QFileInfo(m_impl->m_projectSvc->projectPath()).absolutePath()
              : QString();
      m_impl->m_seismicSectionDock->setInterpretationCatalog(
          cat, asset.id, version.id,
          projDir.isEmpty()
              ? QString()
              : QDir(projDir).filePath(
                    QStringLiteral("artifacts/derived/interpretation")));
    }
    const QString path = pinned ? target.path : m_impl->m_previewDoc->absolutePathForVersion(version);
    const QString label = !asset.displayName.isEmpty() ? asset.displayName
        : (path.isEmpty() ? asset.id : QFileInfo(path).fileName());
    if (path.isEmpty() || !QFile::exists(path)) {
      skipped << tr("%1：%2").arg(label, path.isEmpty() ? tr("没有文件路径") : tr("文件不存在"));
      continue;
    }
    if (!includeLargeVolumes && QFileInfo(path).size() > 2LL * 1024 * 1024 * 1024) {
      skipped << tr("%1：超过 2GB，自动同步已跳过").arg(label);
      continue;
    }
    const auto matches = [&path](const auto &volume) {
      return volume && QDir::cleanPath(paleo::fromFsPath(volume->Path()))==QDir::cleanPath(path);
    };
    const bool need3d = m_impl->m_seismic3dPanel && !matches(m_impl->m_seismic3dPanel->volume());
    const bool needSection = m_impl->m_seismicSectionDock && !matches(m_impl->m_seismicSectionDock->volume());
    // #481 P3-3：已就位/已记账/在途的体 continue 跳过（旧 return 吞后续体）；余体由终态回调串行推进。
    if ((!need3d && !needSection) || ((!pinned || !includeLargeVolumes) && m_impl->m_seismicAutoLoadedPaths.contains(path)) ||
        (m_impl->m_seismicOpenPath == path && m_impl->m_seismicOpenTask && m_impl->m_seismicOpenTask->running()))
      continue;
    if (m_impl->m_seismicOpenTask)
      m_impl->m_seismicOpenTask->requestCancel();
    const quint64 generation = ++m_impl->m_seismicOpenGeneration;
    m_impl->m_seismicOpenPath = path;
    m_impl->m_seismicAutoLoadedPaths.insert(path);
    const quint64 session = m_impl->m_projectSvc ? m_impl->m_projectSvc->sessionId() : 0;
    double origin = 0;
    for (const auto &link : cat->linksForAsset(asset.id))
      if (!link.unresolved && link.entityType == QLatin1String("seismic_survey")) {
        origin = cat->entityById(link.entityId).startTimeMs;
        break;
      }
    auto *status = m_impl->m_projectSeismicLoadStatus.data();
    auto *progress = m_impl->m_projectSeismicLoadProgress.data();
    if (!status) {
      status = new QLabel(this);
      status->setObjectName(QStringLiteral("projectSeismicLoadStatus"));
      m_impl->m_projectSeismicLoadStatus = status;
      progress = new QProgressBar(this);
      progress->setObjectName(QStringLiteral("projectSeismicLoadProgress"));
      m_impl->m_projectSeismicLoadProgress = progress;
      progress->setMaximumWidth(paleo::ui_detail::charColumns(progress, 22)); // R6 #845
      statusBar()->addPermanentWidget(status);
      statusBar()->addPermanentWidget(progress);
    }
    status->setText(tr("后台加载地震体：%1").arg(QFileInfo(path).fileName()));
    progress->setRange(0, 0);
    status->show(); progress->show();
    QPointer<PaleoMainWindow> guard(this);
    // #481 P3-6：状态条控件按 QPointer 捕获（attach_models 范本），窗口先亡不解引用。
    const QPointer<QLabel> statusGuard(status);
    const QPointer<QProgressBar> progressGuard(progress);
    m_impl->m_seismicOpenTask = m_impl->m_seismicTaskSvc->startVolumeLoad(path,
        [guard, generation, session, origin, statusGuard, progressGuard, includeLargeVolumes, path,
         assetId = asset.id, versionId = version.id, targeted](bool ok,
              std::shared_ptr<seismic::SgyVolume> volume, const QString &error) {
      if (!guard || generation != guard->m_impl->m_seismicOpenGeneration ||
          (guard->m_impl->m_projectSvc && session != guard->m_impl->m_projectSvc->sessionId()))
        return;
      if (statusGuard) statusGuard->hide();
      if (progressGuard) progressGuard->hide();
      guard->m_impl->m_seismicOpenPath.clear();
      const auto current=guard->m_impl->m_documentSession ? guard->m_impl->m_documentSession->interpretationSelection()
                                                 : paleo::document::InterpretationSelection{};
      if (!current.error.isEmpty() || (current.context &&
          (!current.context->targetVolume || QDir::cleanPath(current.volume.path)!=QDir::cleanPath(path)))) {
        const bool changed = current.error.isEmpty() && current.context->targetVolume;
        const QString why = !current.error.isEmpty() ? QObject::tr("地震体未装载：%1").arg(current.error)
            : (changed ? QObject::tr("解释选择的地震体已变更，本次加载已取消")
                       : QObject::tr("解释选择未指定地震体，本次加载已取消"));
        if (guard->statusBar()) paleo::ui::PaleoNotify::statusHint(guard, why, 10000);
        if (changed && !targeted) guard->syncSeismicVolumeToDocks(includeLargeVolumes);
        return;
      }
      if (!ok || !volume) {
        paleo::ui::PaleoNotify::statusHint(guard, error, 10000);
        if (!current.context && !targeted)
          guard->syncSeismicVolumeToDocks(includeLargeVolumes); // #481 P3-8：失败终态同样推进余体
        return;
      }
      if (guard->m_impl->m_seismic3dPanel) {
        guard->m_impl->m_seismic3dPanel->setTaskService(guard->m_impl->m_seismicTaskSvc);
        guard->m_impl->m_seismic3dPanel->setTimeOriginMs(origin); guard->m_impl->m_seismic3dPanel->setVolume(volume);
        if (guard->m_impl->m_seismic3dPanel->viewport() &&
            guard->m_impl->m_seismic3dPanel->volume().get() == volume.get()) {
          seismic::AgentSeismic3DSourceBinding binding;
          binding.documentId = guard->m_impl->m_documentSession
                                   ? guard->m_impl->m_documentSession->documentId()
                                   : QString();
          binding.projectSession = session;
          binding.hostLoadGeneration = generation;
          binding.assetId = assetId;
          binding.versionId = versionId;
          binding.volumeIdentity = volume.get();
          guard->m_impl->m_seismic3dPanel->agentBridge().bindSource(binding);
        }
        if (guard->m_impl->m_seismic3dPanel->viewport()) {
          guard->m_impl->m_seismic3dPanel->viewport()->setPresetView(seismic::SeismicCameraController::PresetView::Isometric);
          guard->m_impl->m_seismic3dPanel->viewport()->fitToBounds();
        }
      }
      bool sectionSwitched = true;
      if (guard->m_impl->m_seismicSectionDock) {
        const double prevOrigin = guard->m_impl->m_seismicSectionDock->timeOriginMs();
        guard->m_impl->m_seismicSectionDock->setTimeOriginMs(origin);
        if (guard->m_impl->m_sectionLink)
          paleo::mainwindow_internal::setSectionLinkVolume(guard->m_impl->m_sectionLink, volume);
        else
          guard->m_impl->m_seismicSectionDock->setVolume(volume);
        // LNK-06 / 未保存取消：link 拒绝切体或 dock 早退时保持旧体状态，
        // 不得改写时间原点、绑定 Agent 来源或报成功。
        sectionSwitched = guard->m_impl->m_seismicSectionDock->volume().get() == volume.get();
        if (!sectionSwitched)
          guard->m_impl->m_seismicSectionDock->setTimeOriginMs(prevOrigin);
        else if (guard->m_impl->m_seismicSectionDock->agentDisplay())
          guard->m_impl->m_seismicSectionDock->agentDisplay()->bindSource(assetId, versionId);
      }
      if (sectionSwitched)
        paleo::ui::PaleoNotify::statusHint(guard, QObject::tr("地震体加载完成"), 5000);
      else
        paleo::ui::PaleoNotify::statusHint(guard, QObject::tr("地震剖面未切换地震体（当前体保留）"), 8000);
      // #481 P3-8 后半：终态后重扫余体（多体串行装载，已记账路径不重试）；循环尾 return 保单在途体。
      // 「打开方式」只装载指定资产，不推进其它体。
      if (!current.context && !targeted)
        guard->syncSeismicVolumeToDocks(includeLargeVolumes);
    }, /*quiet=*/true); // 状态栏已有进度；自动加载不反复展开/收起底栏。
    if (m_impl->m_seismicOpenTask) {
      QPointer<PaleoTask> task = m_impl->m_seismicOpenTask;
      connect(task, &PaleoTask::changed, this, [task, progressGuard, generation, this] {
        if (!task || !progressGuard || generation != m_impl->m_seismicOpenGeneration) return;
        const int percent = task->percent();
        progressGuard->setRange(0, percent < 0 ? 0 : 100);
        if (percent >= 0) progressGuard->setValue(percent);
      });
    }
    return;
  }
  if (!skipped.isEmpty() && seismicViewWaiting() && statusBar() &&
      !(m_impl->m_seismicOpenTask && m_impl->m_seismicOpenTask->running()) &&
      (!m_impl->m_seismic3dPanel || !m_impl->m_seismic3dPanel->volume()) &&
      (!m_impl->m_seismicSectionDock || !m_impl->m_seismicSectionDock->volume())) {
    const QString text = tr("地震体未装载：%1").arg(skipped.mid(0, 3).join(QStringLiteral("；")));
    if (statusBar()->currentMessage() != text) paleo::ui::PaleoNotify::statusHint(this, text, 12000);
  }
}
