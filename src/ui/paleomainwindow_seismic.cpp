// 层：视图
// paleomainwindow：地震体同步到各停靠面板（file-budget 拆分）

#include "paleomainwindow.h"
#include "windowsizing_internal.h"
#include "paleomainwindow_internal.h"
#include "uienv_internal.h"
#include "paleodockmanager.h"
#include "paleotheme.h" // T32：焦点环/mono 数字面 token 出口；暗色翻案 token 全集
#include "paleoribbon.h" // SARibbon 壳公用件：主题/命令镜像
#include "correlationpanel.h"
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

#include "../services/paleotaskservice.h"
#include "../services/toolavailability.h" // 全局门控（无工程置灰导入命令）
#include "../services/fspathutils.h" // #291 QString↔filesystem::path 走 UTF-16（MSVC 窄构造按 ANSI 解码）
#include "../workflow/registration.h"
#include "../workflow/documentsession.h"
#include "../workflow/sectionworkbench.h" // cancelPreviewData 解引用需完整类型（#156；resetProjectScopedState 同款）
#include "domain/seismic/sgyvolume.h"
#include "metadata/paleoprojectstore.h"
#include "qgis/projectmapreference.h" // restoreCanvasExtent 的跨 CRS 范围换算
#include <qgis.h> // Qgis::MapToolUnit / MessageLevel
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

void PaleoMainWindow::syncSeismicVolumeToDocks(bool includeLargeVolumes)
{
  if (m_projectSvc && m_projectSvc->isOpening()) return;
  DataCatalog *cat = m_previewDoc ? m_previewDoc->catalog() : nullptr;
  if (!cat || !cat->isOpen() || !m_seismicTaskSvc)
    return;
  const auto selection=m_documentSession ? m_documentSession->interpretationSelection()
                                         : paleo::document::InterpretationSelection{};
  const bool pinned=selection.context.has_value();
  const auto &target=selection.volume;
  if ((pinned || !selection.error.isEmpty()) && m_seismicOpenTask && m_seismicOpenTask->running() &&
      (target.path.isEmpty() || QDir::cleanPath(target.path)!=QDir::cleanPath(m_seismicOpenPath)))
    m_seismicOpenTask->requestCancel();
  if (!selection.error.isEmpty() || (pinned && !selection.context->targetVolume))
    return;
  const auto assets=pinned ? QVector<CatalogAsset>{cat->assetById(target.assetId)} : cat->assets();
  for (const CatalogAsset &asset : assets)
  {
    if (asset.type != QLatin1String("seismic"))
      continue;
    const auto version = pinned ? cat->versionById(target.versionId) : cat->currentVersion(asset.id);
    // #226：解释登记链生产接线——dock 注入 catalog + 源体资产/版本 +
    // 解释产物目录（工程受管 artifacts/derived/interpretation：拾取 CSV/
    // 断层/属性扫描产物全部落此并登记 DERIVED，对 catalog/治理/版本溯源
    // 可见）。调用时现取工程目录（attach 期没有工程——同 #275 口径）。
    if (m_seismicSectionDock && !version.id.isEmpty())
    {
      const QString projDir =
          m_projectSvc && !m_projectSvc->projectPath().isEmpty()
              ? QFileInfo(m_projectSvc->projectPath()).absolutePath()
              : QString();
      m_seismicSectionDock->setInterpretationCatalog(
          cat, asset.id, version.id,
          projDir.isEmpty()
              ? QString()
              : QDir(projDir).filePath(
                    QStringLiteral("artifacts/derived/interpretation")));
    }
    const QString path = pinned ? target.path : m_previewDoc->absolutePathForVersion(version);
    if (path.isEmpty() || !QFile::exists(path))
      continue;
    if (!includeLargeVolumes && QFileInfo(path).size() > 2LL * 1024 * 1024 * 1024)
      continue;
    const auto matches = [&path](const auto &volume) {
      return volume && QDir::cleanPath(paleo::fromFsPath(volume->Path()))==QDir::cleanPath(path);
    };
    const bool need3d = m_seismic3dPanel && !matches(m_seismic3dPanel->volume());
    const bool needSection = m_seismicSectionDock && !matches(m_seismicSectionDock->volume());
    // #481 P3-3：已就位/已记账/在途的体 continue 跳过（旧 return 吞后续体）；余体由终态回调串行推进。
    if ((!need3d && !needSection) || ((!pinned || !includeLargeVolumes) && m_seismicAutoLoadedPaths.contains(path)) ||
        (m_seismicOpenPath == path && m_seismicOpenTask && m_seismicOpenTask->running()))
      continue;
    if (m_seismicOpenTask)
      m_seismicOpenTask->requestCancel();
    const quint64 generation = ++m_seismicOpenGeneration;
    m_seismicOpenPath = path;
    m_seismicAutoLoadedPaths.insert(path);
    const quint64 session = m_projectSvc ? m_projectSvc->sessionId() : 0;
    double origin = 0;
    for (const auto &link : cat->linksForAsset(asset.id))
      if (!link.unresolved && link.entityType == QLatin1String("seismic_survey")) {
        origin = cat->entityById(link.entityId).startTimeMs;
        break;
      }
    auto *status = m_projectSeismicLoadStatus.data();
    auto *progress = m_projectSeismicLoadProgress.data();
    if (!status) {
      status = new QLabel(this);
      status->setObjectName(QStringLiteral("projectSeismicLoadStatus"));
      m_projectSeismicLoadStatus = status;
      progress = new QProgressBar(this);
      progress->setObjectName(QStringLiteral("projectSeismicLoadProgress"));
      m_projectSeismicLoadProgress = progress;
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
    m_seismicOpenTask = m_seismicTaskSvc->startVolumeLoad(path,
        [guard, generation, session, origin, statusGuard, progressGuard, includeLargeVolumes, path,
         assetId = asset.id, versionId = version.id](bool ok,
              std::shared_ptr<seismic::SgyVolume> volume, const QString &error) {
      if (!guard || generation != guard->m_seismicOpenGeneration ||
          (guard->m_projectSvc && session != guard->m_projectSvc->sessionId()))
        return;
      if (statusGuard) statusGuard->hide();
      if (progressGuard) progressGuard->hide();
      guard->m_seismicOpenPath.clear();
      const auto current=guard->m_documentSession ? guard->m_documentSession->interpretationSelection()
                                                 : paleo::document::InterpretationSelection{};
      if (!current.error.isEmpty() || (current.context &&
          (!current.context->targetVolume || QDir::cleanPath(current.volume.path)!=QDir::cleanPath(path))))
        return;
      if (!ok || !volume) {
        guard->statusBar()->showMessage(error, 10000);
        if (!current.context)
          guard->syncSeismicVolumeToDocks(includeLargeVolumes); // #481 P3-8：失败终态同样推进余体
        return;
      }
      if (guard->m_seismic3dPanel) {
        guard->m_seismic3dPanel->setTaskService(guard->m_seismicTaskSvc);
        guard->m_seismic3dPanel->setVolume(volume);
        if (guard->m_seismic3dPanel->viewport() &&
            guard->m_seismic3dPanel->volume().get() == volume.get()) {
          seismic::AgentSeismic3DSourceBinding binding;
          binding.documentId = guard->m_documentSession
                                   ? guard->m_documentSession->documentId()
                                   : QString();
          binding.projectSession = session;
          binding.hostLoadGeneration = generation;
          binding.assetId = assetId;
          binding.versionId = versionId;
          binding.volumeIdentity = volume.get();
          guard->m_seismic3dPanel->agentBridge().bindSource(binding);
        }
        if (guard->m_seismic3dPanel->viewport()) {
          guard->m_seismic3dPanel->viewport()->setPresetView(seismic::SeismicCameraController::PresetView::Isometric);
          guard->m_seismic3dPanel->viewport()->fitToBounds();
        }
      }
      if (guard->m_seismicSectionDock) {
        guard->m_seismicSectionDock->setTimeOriginMs(origin);
        if (guard->m_sectionLink)
          paleo::mainwindow_internal::setSectionLinkVolume(guard->m_sectionLink, volume);
        else
          guard->m_seismicSectionDock->setVolume(volume);
        // L2：宿主绑定来源（资产/版本）在体装载成功后登记——与切体时的重置成对
        if (guard->m_seismicSectionDock->agentDisplay())
          guard->m_seismicSectionDock->agentDisplay()->bindSource(assetId, versionId);
      }
      guard->statusBar()->showMessage(QObject::tr("地震体加载完成"), 5000);
      // #481 P3-8 后半：终态后重扫余体（多体串行装载，已记账路径不重试）；循环尾 return 保单在途体。
      if (!current.context)
        guard->syncSeismicVolumeToDocks(includeLargeVolumes);
    }, /*quiet=*/true); // 状态栏已有进度；自动加载不反复展开/收起底栏。
    if (m_seismicOpenTask) {
      QPointer<PaleoTask> task = m_seismicOpenTask;
      connect(task, &PaleoTask::changed, this, [task, progressGuard, generation, this] {
        if (!task || !progressGuard || generation != m_seismicOpenGeneration) return;
        const int percent = task->percent();
        progressGuard->setRange(0, percent < 0 ? 0 : 100);
        if (percent >= 0) progressGuard->setValue(percent);
      });
    }
    return;
  }
}


// ---- 地震剖面数据对象壳接线（原独立 TU；主窗成员粘合不得新增巨库源，并入本既有壳 TU）----
// 停靠面板、QGIS 平面测线叠加器、剖面画布点位标注叠加、双向位置联动与命令/功能区入口。
#include "paleomainwindow.h"

#include <QAction>
#include <QDebug>
#include <QDialog>
#include <QDockWidget>
#include <SARibbon.h>

#include "notifications/paleonotify.h"
#include "paleoicons.h"
#include "qgis/qgiscanvascontroller.h"
#include "qgis/seismicsectionmapoverlay.h"
#include "seismicsection/seismicsectioncanvas.h"
#include "seismicsection/seismicsectiondockwidget.h"
#include "seismicsection/seismicsectionobjectdialogs.h"
#include "seismicsection/seismicsectionobjectpanel.h"
#include "workspacedockdocuments.h"
#include "workflow/seismicsectionobjectcontroller.h"

#include <algorithm>
#include <cmath>

namespace {

using paleo::seismicobj::SectionKind;
using paleo::seismicobj::SectionPointMarker;
using paleo::seismicobj::SectionPointMarkerEditDialog;
using paleo::seismicobj::SectionPlanarEditDialog;
using paleo::seismicobj::SeismicSectionObject;
using paleo::seismicobj::SeismicSectionObjectController;
using paleo::seismicobj::SeismicSectionObjectPanel;

QVector<seismic::SeismicSectionCanvas::SectionPointMarkerDisplay>
buildCanvasMarkers(const SeismicSectionObject *sec, const QString &activeMarkerId) {
  QVector<seismic::SeismicSectionCanvas::SectionPointMarkerDisplay> out;
  if (!sec) return out;
  out.reserve(sec->markers.size());
  for (const auto &m : sec->markers) {
    seismic::SeismicSectionCanvas::SectionPointMarkerDisplay d;
    d.id = m.id;
    d.name = m.name;
    d.category = m.category;
    d.traceFrac = m.traceFrac;
    d.twtMs = m.twtMs;
    d.color = QColor(m.colorHex);
    d.selected = (!activeMarkerId.isEmpty() && m.id == activeMarkerId);
    d.visible = m.visible;
    out.append(d);
  }
  return out;
}

SeismicSectionObject buildCapturedSectionObject(seismic::SeismicSectionDockWidget *dock) {
  SeismicSectionObject sec;
  if (!dock || !dock->canvas()) return sec;
  auto *canvas = dock->canvas();

  sec.name = dock->currentSectionTitle();
  if (sec.name.trimmed().isEmpty()) sec.name = QObject::tr("地震剖面");

  const int sliceIdx = dock->currentSliceIndex();
  const auto &route = dock->currentRoute();
  const auto &gridPath = dock->currentPathPoints();
  if (!gridPath.empty()) {
    sec.profile.kind = dock->selectedWellIds().isEmpty() ? SectionKind::ArbitraryLine
                                                         : SectionKind::WellLine;
  } else {
    switch (dock->currentSliceType()) {
    case seismic::SgySliceType::Inline: sec.profile.kind = SectionKind::Inline; break;
    case seismic::SgySliceType::Xline: sec.profile.kind = SectionKind::Crossline; break;
    case seismic::SgySliceType::Time: sec.profile.kind = SectionKind::TimeSlice; break;
    }
  }
  sec.profile.lineIndex = sliceIdx;
  sec.profile.sourceVolumePath = dock->currentSourcePath();
  sec.profile.traceCount = canvas->traceCount();
  sec.profile.sampleCount = canvas->sampleCount();
  sec.profile.startTimeMs = canvas->startSampleMs();
  sec.profile.sampleIntervalMs = canvas->sampleIntervalMs();
  sec.profile.endTimeMs =
      canvas->startSampleMs() + std::max(0, canvas->sampleCount() - 1) * canvas->sampleIntervalMs();
  sec.profile.wellIds = dock->selectedWellIds();
  for (const auto &gp : gridPath)
    sec.profile.gridPath.append({gp.x, gp.y});

  sec.planar.crs = canvas->property("seismicSourceCrs").toString();
  if (!route.empty()) {
    for (const auto &pt : route)
      sec.planar.polyline.append({pt.x, pt.y});
  } else {
    const auto &coords = canvas->mapCoords();
    if (coords.size() >= 2) {
      sec.planar.polyline.append({coords.front().x, coords.front().y});
      sec.planar.polyline.append({coords.back().x, coords.back().y});
    } else if (coords.size() == 1) {
      sec.planar.polyline.append({coords.front().x, coords.front().y});
    }
  }
  sec.planar.recomputeMetrics();
  return sec;
}

void wireCanvasAndOverlaySync(PaleoMainWindow *win,
                              SeismicSectionObjectController *ctl,
                              seismic::SeismicSectionDockWidget *secDock,
                              SeismicSectionObjectPanel *panel,
                              SeismicSectionMapOverlay *overlay) {
  auto *canvas = secDock ? secDock->canvas() : nullptr;

  const auto syncViews = [ctl, canvas, overlay] {
    if (!ctl) return;
    if (overlay) {
      overlay->setSections(ctl->collection(), ctl->activeSectionId(), ctl->activeMarkerId());
    }
    if (canvas) {
      canvas->setPointMarkerOverlays(
          buildCanvasMarkers(ctl->activeSection(), ctl->activeMarkerId()));
    }
  };
  QObject::connect(ctl, &SeismicSectionObjectController::collectionChanged, win, syncViews);
  QObject::connect(ctl, &SeismicSectionObjectController::activeSectionChanged, win, syncViews);
  QObject::connect(ctl, &SeismicSectionObjectController::sectionUpdated, win, syncViews);
  QObject::connect(ctl, &SeismicSectionObjectController::activeMarkerChanged, win, syncViews);

  if (canvas) {
    QObject::connect(canvas, &seismic::SeismicSectionCanvas::traceHovered, ctl,
                     [ctl, canvas](int traceIndex, double twtMs, double, float, double mapX, double mapY) {
                       const double frac = canvas->traceCount() > 1
                                               ? static_cast<double>(traceIndex) /
                                                     static_cast<double>(canvas->traceCount() - 1)
                                               : 0.0;
                       ctl->onSectionCursorMoved(frac, twtMs, mapX, mapY);
                     });
    QObject::connect(canvas, &seismic::SeismicSectionCanvas::traceHoverLeft, ctl,
                     &SeismicSectionObjectController::onSectionCursorLeft);
    QObject::connect(canvas, &seismic::SeismicSectionCanvas::traceClicked, ctl,
                     [ctl, canvas](int traceIndex, double twtMs, double, float, double mapX, double mapY) {
                       const double frac = canvas->traceCount() > 1
                                               ? static_cast<double>(traceIndex) /
                                                     static_cast<double>(canvas->traceCount() - 1)
                                               : 0.0;
                       ctl->onSectionPositionClicked(frac, twtMs, mapX, mapY);
                     });
    QObject::connect(canvas, &seismic::SeismicSectionCanvas::pointMarkerPlaced, win,
                     [win, ctl, panel](int traceCol, double traceFrac, double twtMs,
                                        double depthM, double mapX, double mapY) {
                       const auto *sec = ctl->activeSection();
                       if (!sec) {
                         PaleoNotify::warning(win, QObject::tr("无法添加点位标注"),
                                              QObject::tr("请先捕获或选中一个地震剖面对象"));
                         return;
                       }
                       SectionPointMarker seed;
                       seed.tracePos = traceCol;
                       seed.traceFrac = traceFrac;
                       seed.twtMs = twtMs;
                       seed.depthM = depthM;
                       seed.mapX = mapX;
                       seed.mapY = mapY;
                       seed.category = QObject::tr("亮点");
                       QStringList strata;
                       for (const auto &s : sec->strata) strata << s.name;
                       SectionPointMarkerEditDialog dlg(seed, strata, win);
                       if (dlg.exec() != QDialog::Accepted) return;
                       const auto added = ctl->addMarker(sec->id, dlg.result());
                       if (!added) {
                         PaleoNotify::warning(win, QObject::tr("添加点位标注失败"), added.message());
                       } else if (panel) {
                         panel->setPointPickModeActive(false);
                       }
                     });
    QObject::connect(canvas, &seismic::SeismicSectionCanvas::pointMarkerClicked, ctl,
                     [ctl](const QString &markerId) {
                       if (!ctl->activeSectionId().isEmpty())
                         ctl->locateMarker(ctl->activeSectionId(), markerId);
                     });
  }

  if (overlay) {
    QObject::connect(overlay, &SeismicSectionMapOverlay::mapPointHovered, ctl,
                     &SeismicSectionObjectController::onMapPointHovered);
    QObject::connect(overlay, &SeismicSectionMapOverlay::mapHoverLeft, ctl,
                     [canvas] {
                       if (canvas) canvas->setMapSyncCursor(false, 0.0);
                     });
    QObject::connect(overlay, &SeismicSectionMapOverlay::mapPointClicked, ctl,
                     &SeismicSectionObjectController::onMapPointClicked);
    QObject::connect(ctl, &SeismicSectionObjectController::mapCursorPositionChanged, overlay,
                     &SeismicSectionMapOverlay::setSectionCursor);
    QObject::connect(ctl, &SeismicSectionObjectController::mapFocusRequested, overlay,
                     &SeismicSectionMapOverlay::focusMapPoint);
  }

  QObject::connect(ctl, &SeismicSectionObjectController::sectionCursorHighlightChanged, win,
                   [canvas](bool visible, double traceFrac, double) {
                     if (canvas) canvas->setMapSyncCursor(visible, traceFrac);
                   });
  QObject::connect(ctl, &SeismicSectionObjectController::sectionPositionFocused, win,
                   [win, canvas, secDock](const QString &, double traceFrac, double, const QString &) {
                     if (canvas) {
                       canvas->setMapSyncCursor(true, traceFrac);
                       canvas->centerOnTraceFrac(traceFrac);
                     }
                     if (secDock) WorkspaceDockDocuments::open(win, secDock);
                   });
}

void wirePanelAndActivation(PaleoMainWindow *win,
                            SeismicSectionObjectController *ctl,
                            seismic::SeismicSectionDockWidget *secDock,
                            SeismicSectionObjectPanel *panel,
                            SeismicSectionMapOverlay *overlay) {
  QObject::connect(panel, &SeismicSectionObjectPanel::pointPickModeToggled, win,
                   [secDock](bool enabled) {
                     if (secDock) {
                       secDock->setPickMode(enabled ? seismic::SectionPickMode::PointMarker
                                                    : seismic::SectionPickMode::None);
                     }
                   });
  QObject::connect(panel, &SeismicSectionObjectPanel::mapOverlayVisibleToggled, win,
                   [overlay](bool visible) {
                     if (overlay) overlay->setOverlayVisible(visible);
                   });
  QObject::connect(panel, &SeismicSectionObjectPanel::mapFocusSectionRequested, win,
                   [ctl, overlay](const QString &sectionId) {
                     const auto *sec = ctl ? ctl->sectionById(sectionId) : nullptr;
                     if (sec && overlay) overlay->focusSectionExtent(*sec);
                   });
  QObject::connect(panel, &SeismicSectionObjectPanel::captureCurrentSectionRequested, win,
                   [win, ctl, secDock] {
                     if (!secDock || !secDock->canvas() || !secDock->canvas()->hasData()) {
                       PaleoNotify::warning(win, QObject::tr("无法捕获剖面"),
                                            QObject::tr("当前地震剖面视口尚无已提取的数据"));
                       return;
                     }
                     SeismicSectionObject seed = buildCapturedSectionObject(secDock);
                     SectionPlanarEditDialog dlg(seed, win);
                     if (dlg.exec() != QDialog::Accepted) return;
                     const auto created = ctl->createSection(dlg.result());
                     if (!created) {
                       PaleoNotify::warning(win, QObject::tr("保存剖面对象失败"), created.message());
                     }
                   });
  QObject::connect(ctl, &SeismicSectionObjectController::sectionActivationRequested, win,
                   [win, secDock, overlay](const SeismicSectionObject &sec) {
                     if (overlay) overlay->focusSectionExtent(sec);
                     if (!secDock) return;
                     WorkspaceDockDocuments::open(win, secDock);
                     auto vol = secDock->volume();
                     if (!vol) return;
                     if (sec.profile.kind == SectionKind::Inline && sec.profile.lineIndex >= 0) {
                       secDock->setSectionMode(0);
                       secDock->extractSliceAsync(seismic::SgySliceType::Inline, sec.profile.lineIndex);
                     } else if (sec.profile.kind == SectionKind::Crossline && sec.profile.lineIndex >= 0) {
                       secDock->setSectionMode(1);
                       secDock->extractSliceAsync(seismic::SgySliceType::Xline, sec.profile.lineIndex);
                     } else if (sec.profile.kind == SectionKind::TimeSlice && sec.profile.lineIndex >= 0) {
                       secDock->setSectionMode(2);
                       secDock->extractSliceAsync(seismic::SgySliceType::Time, sec.profile.lineIndex);
                     } else if (sec.profile.gridPath.size() >= 2) {
                       std::vector<glm::ivec2> path;
                       path.reserve(sec.profile.gridPath.size());
                       for (const auto &gp : sec.profile.gridPath)
                         path.push_back(glm::ivec2(gp.first, gp.second));
                       std::vector<glm::dvec2> polyline;
                       polyline.reserve(sec.planar.polyline.size());
                       for (const auto &pt : sec.planar.polyline)
                         polyline.push_back(glm::dvec2(pt.first, pt.second));
                       secDock->extractSectionFromVolumeAsync(
                           vol, path, sec.name, polyline, secDock->candidateWells(), sec.profile.wellIds);
                     }
                   });
}

} // namespace

void PaleoMainWindow::attachSeismicSectionObjects(paleo::seismicobj::SeismicSectionObjectController *controller) {
  if (!controller || m_seismicSectionObjectsDock) return;

  m_seismicSectionObjectsCtl = controller;
  m_seismicSectionObjectsPanel = new paleo::seismicobj::SeismicSectionObjectPanel(controller, this);
  m_seismicSectionObjectsPanel->setReadOnly(m_isProjectReadOnly);

  m_seismicSectionObjectsDock = new PaleoDockWidget(tr("地震剖面对象"), this);
  m_seismicSectionObjectsDock->setObjectName(QStringLiteral("seismicSectionObjectsDock"));
  m_seismicSectionObjectsDock->setWidget(m_seismicSectionObjectsPanel);
  addDockWidget(Qt::RightDockWidgetArea, m_seismicSectionObjectsDock);
  if (m_rightDock)
    tabifyDockWidget(m_rightDock, m_seismicSectionObjectsDock);
  m_seismicSectionObjectsDock->hide();

  connect(this, &PaleoMainWindow::projectReadOnlyChanged, m_seismicSectionObjectsPanel,
          &paleo::seismicobj::SeismicSectionObjectPanel::setReadOnly);

  if (m_canvasCtl && m_canvasCtl->canvas()) {
    m_seismicSectionMapOverlay = new SeismicSectionMapOverlay(m_canvasCtl->canvas(), this);
    m_seismicSectionMapOverlay->setSections(
        controller->collection(), controller->activeSectionId(), controller->activeMarkerId());
  }

  wireCanvasAndOverlaySync(this, controller, m_seismicSectionDock,
                           m_seismicSectionObjectsPanel, m_seismicSectionMapOverlay);
  wirePanelAndActivation(this, controller, m_seismicSectionDock,
                         m_seismicSectionObjectsPanel, m_seismicSectionMapOverlay);

  bindCommand(QStringLiteral("view.seismicSectionObjects"),
              [this](const QVariantMap &) {
                if (!m_seismicSectionObjectsDock) return;
                m_seismicSectionObjectsDock->show();
                m_seismicSectionObjectsDock->raise();
              },
              [this] {
                return m_seismicSectionObjectsDock ? QString() : tr("地震剖面对象面板不可用");
              });
}

void PaleoMainWindow::attachSeismicSectionObjectsRibbonEntry() {
  if (findChild<QAction *>(QStringLiteral("ribbonPredictSeismicSectionObjects"))) return;
  auto *panel = findChild<SARibbonPanel *>(QStringLiteral("ribbonPanel.predict.compare"));
  if (!panel) return;

  auto *act = new QAction(PaleoIcons::qgisTheme(QLatin1String("mActionAddPolyline.svg")),
                          tr("剖面对象"), this);
  act->setObjectName(QStringLiteral("ribbonPredictSeismicSectionObjects"));
  act->setToolTip(tr("管理地震剖面数据对象、地层属性、平面测线与点位标注联动"));
  act->setWhatsThis(act->toolTip());
  panel->addLargeAction(act);
  routeCommand(act, QStringLiteral("view.seismicSectionObjects"));
}
