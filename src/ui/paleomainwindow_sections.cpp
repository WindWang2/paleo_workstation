// 层：视图
// 剖面路径橡皮筋描边走主题 primary（interactionhighlight.h）。
#include "linkage/seismicmaplink.h"
#include "../services/previewdoc.h"
#include "paleomainwindow_internal.h" // setSectionLinkVolume 定义
#include "linkage/selectioncontext.h"
#include "paleoicons.h"
#include "paleomainwindow.h"
#include "paleomainwindow_impl.h"
#include "interactionhighlight.h" // #1001：路径橡皮筋取主题 primary
#include "qgis/qgiscanvascontroller.h"
#include "qgis/seismicsectiontool.h"
#include "catalog/datacatalog.h"
#include "seismicsection/sectionsetupdialog.h"
#include "seismicsection/seismicsectiondockwidget.h"
#include "domain/fspathutils.h" // #291 QString↔filesystem::path 走 UTF-16（MSVC 窄构造按 ANSI 解码）

#include "services/paleotask.h"
#include "workflow/sectionworkbench.h"
#include "wellcomposite/derivedsink.h"
#include "wellcomposite/wellcompositepanel.h"
#include "wellsection/wellsectionpanel.h"
#include <QAction>
#include <QFileInfo>
#include <QPointer>
#include <QStatusBar>
#include <qgsmapcanvas.h>
#include <qgsmaptool.h>
#include <qgsrubberband.h>
#include <qgsgeometry.h>
#include "paleonotify.h"

// 剖面画布 → 地图定位接线（attachSections 拆出：hover 十字标 + 点击居中，
// TimeSlice 域按测网几何换算）。只用入参局部，无壳成员。
namespace {
SectionSetupDialog *createSectionSetup(QWidget *parent,const std::function<void(const QStringList&)> &open){
  auto *setup=new SectionSetupDialog(parent);
  QObject::connect(setup,&SectionSetupDialog::timeDepthSettingsRequested,setup,open);return setup;
}
void ensureSectionSetupVolume(SectionSetupDialog *setup,SeismicMapLink *link,SectionWorkbench *workbench,
                      const std::function<PaleoTask*()> &load) {
  const auto selectionForActive=[link,workbench] {
    const auto volume=link->activeVolume();
    return workbench->sectionInterpretation(volume?paleo::fromFsPath(volume->Path()):QString());
  };
  const auto selection=selectionForActive();
  if(link->activeVolume()&&selection.error.isEmpty()){
    setup->setSeismicState(link->gridGeometry().valid,link->gridGeometry().valid?QString():QObject::tr("地震体缺少有效 XY 测网几何，请检查道头坐标"));return;
  }
  if(!selection.error.isEmpty()&&(!selection.context||!selection.context->targetVolume))return;
  setup->setSeismicState(false,QObject::tr("正在加载工区地震体及测网，请稍候…"));
  QPointer<PaleoTask> task=load();
  if(task&&task->running()){
    QObject::connect(task,&PaleoTask::finished,setup,[setup,link,task,selectionForActive]{
      if(!link->activeVolume()||!selectionForActive().error.isEmpty())
        setup->setSeismicState(false,task&&!task->errorText().isEmpty()?task->errorText():QObject::tr("地震体加载未完成，请重新打开连井剖面"));
    },Qt::SingleShotConnection);
  }else if(!link->activeVolume()||!selectionForActive().error.isEmpty())
    setup->setSeismicState(false,QObject::tr("工区未找到可加载的地震体，请检查数据管理中的来源"));
}
std::function<void()> wireSectionSetup(SectionSetupDialog *setup,SeismicMapLink *link,
    SectionWorkbench *workbench,const std::function<void()> &refresh,const std::function<PaleoTask*()> &load){
  const auto prepare=[setup,link,workbench,refresh,load]{
    refresh();
    if(setup->isVisible())ensureSectionSetupVolume(setup,link,workbench,load);
  };
  QObject::connect(workbench,&SectionWorkbench::alignmentsChanged,setup,prepare);
  QObject::connect(link,&SeismicMapLink::sectionVolumeChanged,setup,[setup,link](const auto &volume){
    const bool ready=volume&&link->gridGeometry().valid;
    setup->setSeismicState(ready,ready?QObject::tr("地震体及测网已就绪"):QObject::tr("地震体或 XY 测网未就绪，不能生成剖面"));
  });
  return [setup,prepare]{setup->show();setup->raise();setup->activateWindow();prepare();};
}
void refreshSectionCandidates(SectionWorkbench *workbench,SectionSetupDialog *setup,
  seismic::SeismicSectionDockWidget *dock,SeismicMapLink *link) {
    setup->setSavedSections(workbench->savedSections());
    if(!setup->isVisible()&&!link->activeVolume()) {
      workbench->cancelPreviewData();setup->setWells({});dock->setCandidateWells({});return;
    }
    const auto volume=link->activeVolume();
    const auto selection=workbench->sectionInterpretation(volume?paleo::fromFsPath(volume->Path()):QString());
    const bool sectionAllowed=volume && selection.error.isEmpty();
    if(!selection.error.isEmpty())setup->setSeismicState(false,selection.error);
    else if(volume)setup->setSeismicState(link->gridGeometry().valid);
    workbench->requestPreviewData([setup,dock,link,sectionAllowed](const SectionWorkbench::PreviewData &data) {
      setup->setWells(data.wells);
      dock->setCandidateWells(sectionAllowed && link->activeVolume() ? data.sectionWells
                                                 : std::vector<seismic::SectionWellInfo>{});
    },sectionAllowed);
  }
bool extractWithInterpretation(SectionWorkbench *workbench,seismic::SeismicSectionDockWidget *dock,
    SectionSetupDialog *setup,const std::shared_ptr<const seismic::SgyVolume> &volume,
    const std::vector<glm::ivec2> &points,const QString &title,const std::vector<glm::dvec2> &line,
    const QStringList &wellIds,const std::vector<seismic::SectionWellInfo> &sectionWells) {
  const auto selection=workbench->sectionInterpretation(volume?paleo::fromFsPath(volume->Path()):QString());
  if(!selection.error.isEmpty()){setup->setMessage(selection.error);return false;}
  if(!sectionWells.empty()) {
    dock->extractSectionFromVolumeAsync(volume,points,title,line,sectionWells,wellIds,selection.context?&selection:nullptr);
  } else if(selection.context) {
    const QPointer<seismic::SeismicSectionDockWidget> guard(dock);
    workbench->requestPreviewData([guard,volume,points,title,line,wellIds,selection](const auto &data) {
      if(guard && guard->volume()==volume)
        guard->extractSectionFromVolumeAsync(volume,points,title,line,data.sectionWells,wellIds,&selection);
    });
  } else dock->extractSectionFromVolumeAsync(volume,points,title,line,workbench->sectionWells(),wellIds);
  setup->setMessage(QObject::tr("正在提取剖面；沿线井按各自时深关系叠加。"));
  return true;
}

void buildOrderedSeismicSection(SeismicMapLink *link,SectionWorkbench *workbench,
    const QStringList &ids,const std::function<void(const QString &)> &report) {
  const auto volume=link->activeVolume();
  if(!volume||!link->gridGeometry().valid) {
    report(QObject::tr("请先在连井 / 时深对齐中加载带有效坐标的地震体。"));
    return;
  }
  const auto selection=workbench->sectionInterpretation(paleo::fromFsPath(volume->Path()));
  if(!selection.error.isEmpty()){report(selection.error);return;}
  report(QObject::tr("正在读取所选井的轨迹和时深关系…"));
  workbench->requestPreviewData([guard=QPointer<SeismicMapLink>(link),volume,workbench,ids,report](const auto &data){
    if(!guard||guard->activeVolume()!=volume)return;
    QString error;
    const auto wellheads=workbench->wellRoute(ids,&error,&data.sectionWells);
    if(wellheads.empty()){report(error);return;}
    guard->triggerSectionFromWellRoute(wellheads,data.sectionWells,ids);
  });
}
void wireCapturedSection(SeismicSectionTool *tool, SeismicMapLink *link, SectionWorkbench *workbench) {
  // A subsequent freehand route can dispatch immediately while a snapped route is still loading its wells.
  QObject::connect(tool, &SeismicSectionTool::sectionPathCaptured, workbench,
      [workbench](const auto &, const QStringList &ids) { if (ids.size() < 2) workbench->cancelPreviewData(); });
  QObject::connect(tool, &SeismicSectionTool::sectionPathCaptured, link,
      [link](const QVector<QgsPointXY> &points, const QStringList &wellIds,
             const QStringList &vertexWellIds) {
        QVector<QPointF> pts;
        pts.reserve(points.size());
        for (const auto &p : points)
          pts.append(QPointF(p.x(), p.y()));
        link->onSectionPathCaptured(pts, wellIds, vertexWellIds);
      });
  QObject::connect(link, &SeismicMapLink::snappedWellRouteCaptured, tool,
      [link, workbench](const auto &route, const QStringList &ids, const QStringList &vertexIds) {
    const auto volume = link->activeVolume();
    workbench->requestPreviewData([guard=QPointer<SeismicMapLink>(link),volume,route,ids,vertexIds](const auto &data) {
      if (guard && guard->activeVolume() == volume)
        guard->triggerSectionFromWellRoute(route, data.sectionWells, ids, vertexIds);
    });
  });
}
void wireSectionTraceLocate(SeismicMapLink *link,
                            seismic::SeismicSectionDockWidget *dock) {
  auto locate = [link, dock](bool clicked, int trace, double time, double depth,
                             float amp, double x, double y) {
    if (dock->canvas()->orientation() ==
        seismic::SectionOrientation::TimeSlice) {
      const auto grid = link->gridGeometry();
      if (!grid.valid)
        return;
      const double inl = y, xl = x;
      grid.inlineXlineToXy(inl, xl, &x, &y);
    }
    if (clicked)
      link->onSectionTraceClicked(trace, time, depth, amp, x, y);
    else
      link->onSectionTraceHovered(trace, time, depth, amp, x, y);
  };
  QObject::connect(dock->canvas(), &seismic::SeismicSectionCanvas::traceHovered, link,
          [locate](int a, double b, double c, float d, double e, double f) {
            locate(false, a, b, c, d, e, f);
          });
  QObject::connect(dock->canvas(), &seismic::SeismicSectionCanvas::traceClicked, link,
          [locate](int a, double b, double c, float d, double e, double f) {
            locate(true, a, b, c, d, e, f);
          });
  QObject::connect(dock,&seismic::SeismicSectionDockWidget::sectionExtractionFinished,link,
          [link,dock](bool ok,const QString&){if(ok)link->setSourceCrs(dock->canvas()->property("seismicSourceCrs").toString());});
}
void wireWellCompositeAlignmentSink(WellComposite::WellCompositeDerivedSink *sink,
                                    DataCatalog *catalog,
                                    SectionWorkbench *workbench) {
  if (!sink || !catalog || !workbench)
    return;
  QPointer<SectionWorkbench> guarded = workbench;
  sink->setAlignmentProvider([guarded](WellComposite::WellCompositePanel *panel) {
    if (!guarded || panel->isReferenceWell())
      return;
    const QString id = panel->modelWellId() > 0
                           ? guarded->wellForModel(panel->modelWellId())
                           : guarded->wellForSource(panel->sourceDataPath(),
                                                    panel->wellName());
    if (id.isEmpty()) {
      panel->applyTimeDepthAlignment(std::nullopt, 0.0, QObject::tr("未关联工程井"));
      return;
    }
    seismic::TimeDepthModel model;
    double shift = 0.0;
    QString status;
    const bool ok = guarded->mdTimeDepth(id, &model, &shift, &status);
    panel->applyTimeDepthAlignment(
        ok ? std::optional<seismic::TimeDepthModel>(model) : std::nullopt,
        shift, status);
  });
  QObject::connect(workbench, &SectionWorkbench::alignmentsChanged, sink,
                   &WellComposite::WellCompositeDerivedSink::refreshAlignments);
  QObject::connect(catalog, &DataCatalog::changed, sink,
                   &WellComposite::WellCompositeDerivedSink::refreshAlignments);
}
} // namespace

void paleo::mainwindow_internal::setSectionLinkVolume(
    SeismicMapLink *link, std::shared_ptr<const seismic::SgyVolume> volume) {
  if (link)
    link->setActiveVolume(std::move(volume));
}

// A-W1（#974）装配分步：地震服务注入先于一切早退——不依赖测线 link、
// 右侧页或当前工程资料恰好存在（dock 构造已不自建私有任务池/缓存）。
seismic::SeismicSectionDockWidget *
PaleoMainWindow::attachSectionDockService(SeismicMapLink *link) {
  m_impl->m_sectionLink = link;
  auto *dock = m_impl->m_seismicSectionDock;
  if (dock && m_impl->m_seismicTaskSvc)
    dock->setTaskService(m_impl->m_seismicTaskSvc);
  return (link && dock && m_impl->m_previewDoc) ? dock : nullptr;
}

void PaleoMainWindow::attachSections(SeismicMapLink *link) {
  auto *dock = attachSectionDockService(link); // A-W1：注入先于早退
  if (!dock) return;
  auto *workbench = new SectionWorkbench(m_impl->m_previewDoc->catalog(), this);
  workbench->setTaskService(m_impl->m_taskSvc);
  m_impl->m_sectionWorkbench = workbench; // 连井剖面共享逐井时深校正
  wireWellCompositeAlignmentSink(m_impl->m_wellCompositeDerivedSink, m_impl->m_previewDoc->catalog(), workbench);
  auto *setup = createSectionSetup(this,[this](const QStringList &ids){showTimeDepthAlignment(ids);});
  connect(workbench,&SectionWorkbench::alignmentsChanged,dock,&seismic::SeismicSectionDockWidget::invalidateInterpretation);
  auto route = std::make_shared<std::vector<glm::dvec2>>();
  auto routeHorizon = std::make_shared<QString>();
  auto refresh = [workbench, setup, dock, link] {
    refreshSectionCandidates(workbench,setup,dock,link);
  };
  auto report = [this, setup](const QString &message) {
    setup->setMessage(message);
    paleo::ui::PaleoNotify::statusHint(this, message, 10000);
  };
  auto open = wireSectionSetup(setup,link,workbench,refresh,[this]{
      if(!m_impl->m_seismicOpenTask||!m_impl->m_seismicOpenTask->running())m_impl->m_seismicAutoLoadedPaths.clear();
      syncSeismicVolumeToDocks(true);
      return m_impl->m_seismicOpenTask.data();
  });
  auto drawingFromSetup = std::make_shared<bool>(false);
  auto *action = new QAction(tr("连井 / 时深对齐"), this);
  action->setObjectName("sectionWorkbenchAction");
  action->setIcon(PaleoIcons::qgisTheme("mActionElevationProfile.svg"));
  action->setToolTip(
      tr("按井顺序或地图折线提取地震剖面，叠加测井与分层并校正时深关系"));
  action->setWhatsThis(action->toolTip());
  connect(action, &QAction::triggered, this, open);
  connect(dock, &seismic::SeismicSectionDockWidget::setupRequested, this, open);
  connect(link, &SeismicMapLink::sectionVolumeChanged, dock,
          &seismic::SeismicSectionDockWidget::setVolume);
  // #225：IL/XL 剖面同样需要候选井（井旁道 / 子波提取 / 反演低频井）——
  // 体就绪后常驻注入工程井（连接序在 setVolume 之后）。
  connect(link, &SeismicMapLink::sectionVolumeChanged, dock,
          [dock, workbench, refresh](std::shared_ptr<const seismic::SgyVolume> volume) {
            dock->setCandidateWells({});
            if (volume) refresh();
            else workbench->cancelPreviewData();
          });
  connect(link, &SeismicMapLink::sectionVolumeChanged, this, [route] {
    route->clear();
  });
  auto catalogPath =
      std::make_shared<QString>(m_impl->m_previewDoc->catalog()->catalogPath());
  connect(m_impl->m_previewDoc->catalog(), &DataCatalog::changed, this,
          [this, catalogPath, link, refresh, setup] {
            const auto path = m_impl->m_previewDoc->catalog()->catalogPath();
            if (*catalogPath != path) {
              *catalogPath = path;
              setup->requestWellOrder({});
              link->setActiveVolume(nullptr);
              refresh();
            }
          });
  wireSectionTraceLocate(link, dock);
  connect(link, &SeismicMapLink::sectionExtractedFromMap, this,
          [report, setup, drawingFromSetup](bool ok, const QString &error) {
            if (*drawingFromSetup)
            {
              *drawingFromSetup = false;
              setup->show(); // 成功也唤回：接着做时深对齐/保存版本（吸附成线即回）
              setup->raise();
            }
            if (!ok)
              report(error);
          });
  connect(link, &SeismicMapLink::sectionCaptureCancelled, this,
          [setup, report, drawingFromSetup] {
            if (!*drawingFromSetup)
              return;
            *drawingFromSetup = false;
            report(QObject::tr("已取消剖面绘制"));
            setup->show();
            setup->raise();
          });
  if (QgsMapCanvas *canvas = m_impl->m_canvasCtl->canvas())
    connect(canvas, &QgsMapCanvas::mapToolSet, this,
            [this, setup, drawingFromSetup](QgsMapTool *now, QgsMapTool *old) {
              if (*drawingFromSetup && old == m_impl->m_sectionCaptureTool && now != old)
                *drawingFromSetup = false, setup->show(), setup->raise();
            });
  // 「清除剖面连线」：清路线与 dock 侧 route（平面测线显示统一由 SeismicSectionMapOverlay 负责）。
  connect(setup, &SectionSetupDialog::clearRequested, this,
          [route, dock, workbench, report] {
            workbench->cancelPreviewData();
            route->clear();
            dock->clearRoute();
            report(QObject::tr("已清除剖面连线"));
          });
  connect(link, &SeismicMapLink::sectionExtractRequested, dock,
          [this, dock, workbench, route, routeHorizon, link,
           setup](std::shared_ptr<const seismic::SgyVolume> volume,
                  std::vector<glm::ivec2> points, QString title,
                  std::vector<glm::dvec2> line,QStringList selectedWellIds,const std::vector<seismic::SectionWellInfo> &sectionWells) {
            if(!extractWithInterpretation(workbench,dock,setup,volume,points,title,line,selectedWellIds,sectionWells))return;
            *route = line;
            *routeHorizon =
                m_impl->m_selection ? m_impl->m_selection->activeHorizon() : QString();
            if (m_impl->m_workspaceDocuments)
              m_impl->m_workspaceDocuments->openDocument(QStringLiteral("seismicSectionDock"));
          });
  connect(dock, &seismic::SeismicSectionDockWidget::sectionExtractionFinished,
          this, [dock, report](bool ok, const QString &error) {
            if (ok && dock->hasRoute()) {
              report(QObject::tr("剖面已更新。可在“井与分层”设置偏距范围；未对"
                                 "齐或超范围的数据不叠加。"));
            } else if (!ok)
              report(error);
          });
  connect(setup, &SectionSetupDialog::drawRequested, this,
          [this, setup, link, report, drawingFromSetup] {
            if (!link->activeVolume() || !link->gridGeometry().valid) {
              report(tr("请先导入带有效坐标的地震体"));
              return;
            }
            *drawingFromSetup = true;
            showPage("constraint");
            setup->hide();
            link->requestSectionCapture();
            m_impl->m_canvasCtl->canvas()->setFocus();
            report(tr("左键添加节点，右键完成；退格撤回节点，Esc 取消。"));
          });
  connect(link, &SeismicMapLink::sectionCaptureRequested, this,
          [this, workbench, setup, link] {
    QgsMapCanvas *canvas = m_impl->m_canvasCtl ? m_impl->m_canvasCtl->canvas() : nullptr;
    if (!canvas)
      return;
    if (!m_impl->m_sectionCaptureTool)
    {
      m_impl->m_sectionCaptureTool = new SeismicSectionTool(canvas);
      wireCapturedSection(m_impl->m_sectionCaptureTool, m_impl->m_sectionLink, workbench);
      // 吸附成线的井序同步回设置对话框（≥2 口 → 勾选与顺序随吸附序）。
      connect(m_impl->m_sectionCaptureTool, &SeismicSectionTool::sectionPathCaptured,
              setup, [setup](const QVector<QgsPointXY> &, const QStringList &wellIds) {
                if (wellIds.size() >= 2)
                  setup->applyWellOrder(wellIds);
              });
      connect(m_impl->m_sectionCaptureTool, &SeismicSectionTool::captureCancelled,
              m_impl->m_sectionLink, &SeismicMapLink::sectionCaptureCancelled);
      // 画布先死则置空不 delete（工具析构会碰已死场景的橡皮带——
      // tst_sectionlifecycle 既有坑序；正常收尾走 ~PaleoMainWindow）。
      m_impl->m_sectionCaptureConn = connect(canvas, &QObject::destroyed, this, [this]() {
        m_impl->m_sectionCaptureTool = nullptr;
      });
    }
    m_impl->m_sectionCaptureTool->setSnapWells(workbench->wellSnapWells(true),link->sourceCrs()); // 每次激活前刷新分析井集
    canvas->setMapTool(m_impl->m_sectionCaptureTool);
  });
  auto buildOrdered=[link,workbench,open,report,setup](const QStringList &ids) {
    if(!link->activeVolume()||!link->gridGeometry().valid){setup->requestWellOrder(ids);open();}
    buildOrderedSeismicSection(link,workbench,ids,report);
  };
  connect(setup,&SectionSetupDialog::buildRequested,this,buildOrdered);
  if(m_impl->m_wellSectionPanel)
    connect(m_impl->m_wellSectionPanel,&WellSectionPanel::linkedSeismicSectionRequested,this,buildOrdered);
  // 「按空间关系重排」：算法在 workbench（domain 纯函数），结果落回列表。
  connect(setup, &SectionSetupDialog::spatialReorderRequested, this,
          [workbench, setup](const QString &mode, const QStringList &ids) {
            setup->applyWellOrder(workbench->spatiallyOrderedWells(ids, mode));
          });
  connect(
      setup, &SectionSetupDialog::calibrationRequested, this,
      [workbench, report](const QString &id, bool constant,
                                         double velocity, double shift) {
        QString error;
        if (!workbench->setCalibration(id, constant, velocity, shift, &error)) {
          report(error);
          return;
        }
        report(QObject::tr("时深对齐已应用；保存剖面新版本后可在工程中恢复。"));
      });
  connect(setup, &SectionSetupDialog::saveRequested, this,
          [this, dock, route, routeHorizon, workbench, refresh,
           report](const QString &name) {
            if (!dock->hasRoute()) {
              report(tr("请先完成连井或任意折线剖面提取"));
              return;
            }
            QString error;
            const auto path =
                dock->volume() ? paleo::fromFsPath(dock->volume()->Path())
                               : QString();
            if (!workbench->save(name, *route, path, *routeHorizon, &error,dock->selectedWellIds())) {
              report(error);
              return;
            }
            refresh();
            report(tr("路线、逐井时深校正与来源关系已保存为工程新版本。"));
          });
  connect(setup, &SectionSetupDialog::restoreRequested, this,
          [workbench, link, routeHorizon, refresh, report](const QString &id) {
            if (!link->activeVolume()) {
              report(QObject::tr("请先加载剖面使用的地震体"));
              return;
            }
            QString error;
            const auto state = workbench->restore(
                id, &error,
                paleo::fromFsPath(link->activeVolume()->Path()));
            if (state.isEmpty()) {
              report(error);
              return;
            }
            refresh();
            QVector<QPointF> line;
            for (const auto &v : state.value("route").toList()) {
              auto p = v.toMap();
              line << QPointF(p.value("x").toDouble(),
                              p.value("y").toDouble());
            }
            link->triggerSectionFromMapPolyline(line,
                                                QObject::tr("恢复的剖面版本"),state.value("well_ids").toStringList());
            *routeHorizon = state.value("horizon").toString();
          });
  if (link->activeVolume()) {
    dock->setVolume(link->activeVolume());
    refresh();
  }
}
void PaleoMainWindow::teardownSectionCaptureTool()
{
  // R4 信号化（方向 49）：剖面捕获工具壳持有，随壳析构。画布存活时先摘
  // 当前工具再拆（直接 delete 活动工具会把画布 mTool 留成悬空指针）；画布
  // 若先死，destroyed 接线已把指针置空，这里自然跳过。
  if (m_impl->m_sectionCaptureTool)
  {
    if (m_impl->m_canvasCtl && m_impl->m_canvasCtl->canvas())
      m_impl->m_canvasCtl->canvas()->unsetMapTool(m_impl->m_sectionCaptureTool);
    delete m_impl->m_sectionCaptureTool;
    m_impl->m_sectionCaptureTool = nullptr;
  }
}
