// 层：视图
// 剖面路径橡皮筋描边走主题 primary（interactionhighlight.h）。
#include "linkage/seismicmaplink.h"
#include "../services/previewdoc.h"
#include "paleomainwindow_internal.h" // setSectionLinkVolume 定义
#include "linkage/selectioncontext.h"
#include "paleoicons.h"
#include "paleomainwindow.h"
#include "interactionhighlight.h" // #1001：路径橡皮筋取主题 primary
#include "qgis/qgiscanvascontroller.h"
#include "qgis/seismicsectiontool.h"
#include "catalog/datacatalog.h"
#include "seismicsection/sectionsetupdialog.h"
#include "seismicsection/seismicsectiondockwidget.h"
#include "domain/fspathutils.h" // #291 QString↔filesystem::path 走 UTF-16（MSVC 窄构造按 ANSI 解码）

#include "services/paleotaskservice.h"
#include "workflow/sectionworkbench.h"
#include "wellcomposite/derivedsink.h"
#include "wellcomposite/wellcompositepanel.h"
#include "wellsection/wellsectionpanel.h"
#include "wellsection/wellsectionview.h"
#include "workspacedockdocuments.h"
#include "qgis/qgisprojectservice.h"
#include "../qgis/qgisuiutils.h"
#include "metadata/wellsectionstore.h"
#include "notifications/paleonotify.h"
#include "workflow/wellsectionworkflow.h"
#include <QSet>
#include <QAction>
#include <QFileInfo>
#include <QPointer>
#include <QStatusBar>
#include <qgsmapcanvas.h>
#include <qgsmaptool.h>
#include <qgsrubberband.h>
#include <qgsgeometry.h>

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
  m_sectionLink = link;
  auto *dock = m_seismicSectionDock;
  if (dock && m_seismicTaskSvc)
    dock->setTaskService(m_seismicTaskSvc);
  return (link && dock && m_previewDoc) ? dock : nullptr;
}

void PaleoMainWindow::attachSections(SeismicMapLink *link) {
  auto *dock = attachSectionDockService(link); // A-W1：注入先于早退
  if (!dock) return;
  auto *workbench = new SectionWorkbench(m_previewDoc->catalog(), this);
  workbench->setTaskService(m_taskSvc);
  m_sectionWorkbench = workbench; // 连井剖面共享逐井时深校正
  wireWellCompositeAlignmentSink(m_wellCompositeDerivedSink, m_previewDoc->catalog(), workbench);
  auto *setup = createSectionSetup(this,[this](const QStringList &ids){showTimeDepthAlignment(ids);});
  connect(workbench,&SectionWorkbench::alignmentsChanged,dock,&seismic::SeismicSectionDockWidget::invalidateInterpretation);
  auto route = std::make_shared<std::vector<glm::dvec2>>();
  auto routeHorizon = std::make_shared<QString>();
  auto refresh = [workbench, setup, dock, link] {
    refreshSectionCandidates(workbench,setup,dock,link);
  };
  auto report = [this, setup](const QString &message) {
    setup->setMessage(message);
    statusBar()->showMessage(message, 10000);
  };
  auto open = wireSectionSetup(setup,link,workbench,refresh,[this]{
      if(!m_seismicOpenTask||!m_seismicOpenTask->running())m_seismicAutoLoadedPaths.clear();
      syncSeismicVolumeToDocks(true);
      return m_seismicOpenTask.data();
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
      std::make_shared<QString>(m_previewDoc->catalog()->catalogPath());
  connect(m_previewDoc->catalog(), &DataCatalog::changed, this,
          [this, catalogPath, link, refresh, setup] {
            const auto path = m_previewDoc->catalog()->catalogPath();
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
  if (QgsMapCanvas *canvas = m_canvasCtl->canvas())
    connect(canvas, &QgsMapCanvas::mapToolSet, this,
            [this, setup, drawingFromSetup](QgsMapTool *now, QgsMapTool *old) {
              if (*drawingFromSetup && old == m_sectionCaptureTool && now != old)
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
                m_selection ? m_selection->activeHorizon() : QString();
            dock->show();
            dock->raise();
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
            m_canvasCtl->canvas()->setFocus();
            report(tr("左键添加节点，右键完成；退格撤回节点，Esc 取消。"));
          });
  connect(link, &SeismicMapLink::sectionCaptureRequested, this,
          [this, workbench, setup, link] {
    QgsMapCanvas *canvas = m_canvasCtl ? m_canvasCtl->canvas() : nullptr;
    if (!canvas)
      return;
    if (!m_sectionCaptureTool)
    {
      m_sectionCaptureTool = new SeismicSectionTool(canvas);
      wireCapturedSection(m_sectionCaptureTool, m_sectionLink, workbench);
      // 吸附成线的井序同步回设置对话框（≥2 口 → 勾选与顺序随吸附序）。
      connect(m_sectionCaptureTool, &SeismicSectionTool::sectionPathCaptured,
              setup, [setup](const QVector<QgsPointXY> &, const QStringList &wellIds) {
                if (wellIds.size() >= 2)
                  setup->applyWellOrder(wellIds);
              });
      connect(m_sectionCaptureTool, &SeismicSectionTool::captureCancelled,
              m_sectionLink, &SeismicMapLink::sectionCaptureCancelled);
      // 画布先死则置空不 delete（工具析构会碰已死场景的橡皮带——
      // tst_sectionlifecycle 既有坑序；正常收尾走 ~PaleoMainWindow）。
      m_sectionCaptureConn = connect(canvas, &QObject::destroyed, this, [this]() {
        m_sectionCaptureTool = nullptr;
      });
    }
    m_sectionCaptureTool->setSnapWells(workbench->wellSnapWells(true),link->sourceCrs()); // 每次激活前刷新分析井集
    canvas->setMapTool(m_sectionCaptureTool);
  });
  auto buildOrdered=[link,workbench,open,report,setup](const QStringList &ids) {
    if(!link->activeVolume()||!link->gridGeometry().valid){setup->requestWellOrder(ids);open();}
    buildOrderedSeismicSection(link,workbench,ids,report);
  };
  connect(setup,&SectionSetupDialog::buildRequested,this,buildOrdered);
  if(m_wellSectionPanel)
    connect(m_wellSectionPanel,&WellSectionPanel::linkedSeismicSectionRequested,this,buildOrdered);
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
  if (m_sectionCaptureTool)
  {
    if (m_canvasCtl && m_canvasCtl->canvas())
      m_canvasCtl->canvas()->unsetMapTool(m_sectionCaptureTool);
    delete m_sectionCaptureTool;
    m_sectionCaptureTool = nullptr;
  }
}

// 独立连井剖面标签域（#1650/#1660）：按 sectionId 的编辑落库核心、
// 标签装配/恢复、脏标签关闭否决与会话宿主接线。归并入已有 TU 以遵守
// 巨库源冻结与 file-budget 约束。
namespace {
QVector<WellSectionPanel::WellChoice>
toWellSectionChoices(const QVector<WellSectionWorkflow::WellChoice> &choices)
{
  QVector<WellSectionPanel::WellChoice> out;
  out.reserve(choices.size());
  for (const auto &choice : choices)
    out.push_back({choice.id, choice.name, choice.hasCoordinates, choice.x, choice.y, choice.alignmentStatus});
  return out;
}

QVector<metadata::WellSectionLinkOverride>
toStoreOverrides(const QVector<wellsection::LinkOverride> &in) {
  QVector<metadata::WellSectionLinkOverride> out;
  out.reserve(in.size());
  for (const wellsection::LinkOverride &o : in)
    out.push_back({o.leftWellId, o.rightWellId, o.topName, o.connected});
  return out;
}

QVector<wellsection::LinkOverride>
fromStoreOverrides(const QVector<metadata::WellSectionLinkOverride> &in) {
  QVector<wellsection::LinkOverride> out;
  out.reserve(in.size());
  for (const metadata::WellSectionLinkOverride &o : in)
    out.push_back({o.leftWellId, o.rightWellId, o.topName, o.connected});
  return out;
}
} // namespace

void PaleoMainWindow::wireWellSectionDocumentHost(WorkspaceDockDocuments::Host &host)
{
  // #1660：动态 well_section:<id> 标签进会话清单但无固定工厂——恢复校验节
  // 档案后走 openWellSectionTab 重开；#1650：保存失败的脏标签关闭前三选一。
  const auto isWellSectionDoc = [](const QString &id) {
    return id.startsWith(QLatin1String("well_section:"));
  };
  const auto canOpen0 = host.canOpenDocument;
  const auto open0 = host.openDocument;
  const auto close0 = host.mayClose;
  host.canOpenDocument = [this, isWellSectionDoc, canOpen0](const QString &id) {
    if (isWellSectionDoc(id))
      return canRestoreWellSectionTab(id.mid(QStringLiteral("well_section:").size()));
    return canOpen0 ? canOpen0(id) : false;
  };
  host.openDocument = [this, isWellSectionDoc, open0](const QString &id) {
    if (isWellSectionDoc(id))
      return openWellSectionTabDocument(id);
    return open0 ? open0(id) : false;
  };
  host.mayClose = [this, isWellSectionDoc, close0](const QString &id) {
    if (isWellSectionDoc(id))
      return resolveWellSectionTabClose(id);
    return close0 ? close0(id) : true;
  };
}

// #1650：落库核心按 panel + sectionId 泛化——独立命名剖面标签与默认 dock
// 共用同一写入路径；脏标管理归各调用方（dock 用 m_wellSectionEditsDirty，
// 标签用视图自身 dirty）。失败一律日志 + 通知，不静默。
paleo::VoidResult PaleoMainWindow::writeWellSectionEdits(WellSectionPanel *panel,
                                                         const QString &sectionId)
{
  auto fail = [this](const QString &code, const QString &why) {
    paleo::qgis::logMessage(tr("连井剖面编辑保存失败：%1").arg(why),
                            QStringLiteral("Paleo"));
    PaleoNotify::warning(this, tr("连井剖面保存失败"),
                         why.isEmpty() ? tr("井序或连线改接未能写入。") : why);
    return paleo::VoidResult::error(code, why);
  };
  if (!m_wellSectionStore)
    return fail(QStringLiteral("well_section.store_unbound"), tr("连井剖面存储未绑定"));
  if (!panel)
    return fail(QStringLiteral("well_section.panel_unavailable"), tr("连井剖面面板不可用"));
  QString err;
  const metadata::WellSectionRecord rec = m_wellSectionStore->save(
      sectionId, panel->wellIds(),
      toStoreOverrides(panel->linkOverrides()),
      panel->depthDomain(), panel->spacingMode(),
      &err);
  if (!rec.valid())
    return fail(QStringLiteral("well_section.save_failed"), err);
  refreshWellSectionDataTreeAndFootprints();
  return paleo::VoidResult::ok({});
}

bool PaleoMainWindow::resolveWellSectionTabClose(const QString &docId)
{
  const QString prefix = QStringLiteral("well_section:");
  if (!docId.startsWith(prefix))
    return true;
  const QString sid = docId.mid(prefix.size());
  WellSectionView *view = nullptr;
  for (WellSectionView *v : findChildren<WellSectionView *>())
    if (v && v->boundSectionId() == sid) { view = v; break; }
  if (!view || !view->isDirty())
    return true;
  // 编辑即时落库，脏标只在保存失败后出现——关闭前三选一：重试写回、
  // 放弃或取消（取消 = 保留标签）。与 dock 链 #1388 同口径：放弃不再
  // 追问，失败重试仍失败则继续留脏。
  const auto choice =
      m_wellSectionSaveAsk
          ? m_wellSectionSaveAsk(tr("连井剖面尚未保存"),
                                 tr("剖面「%1」的井序、连线改接或深度域未能写入磁盘。关闭标签前是否重试保存？").arg(sid))
          : PaleoNotify::askSaveDiscard(
                this, PaleoNotify::AskIcon::Warning, tr("连井剖面尚未保存"),
                tr("剖面「%1」的井序、连线改接或深度域未能写入磁盘。关闭标签前是否重试保存？").arg(sid),
                tr("保存"), tr("放弃"), tr("取消"));
  if (choice == PaleoNotify::SaveChoice::Cancel)
    return false;
  if (choice == PaleoNotify::SaveChoice::Save)
  {
    if (!writeWellSectionEdits(view->panel(), sid))
      return false;
    view->setEditsDirty(false);
    if (m_workspaceDocuments)
      m_workspaceDocuments->setDocumentDirty(docId, false);
  }
  return true;
}

bool PaleoMainWindow::canRestoreWellSectionTab(const QString &sectionId) const
{
  const QString sid = sectionId.trimmed();
  if (sid.isEmpty() || !m_wellSectionStore)
    return false;
  const metadata::WellSectionRecord rec = m_wellSectionStore->load(sid);
  return rec.valid() && !rec.wellIds.isEmpty();
}

bool PaleoMainWindow::openWellSectionTabDocument(const QString &docId)
{
  const QString prefix = QStringLiteral("well_section:");
  if (!docId.startsWith(prefix) || !m_workspaceDocuments)
    return false;
  const QString sid = docId.mid(prefix.size());
  if (!canRestoreWellSectionTab(sid))
    return false;
  openWellSectionTab(sid);
  return m_workspaceDocuments->isDocumentOpen(docId);
}

bool PaleoMainWindow::loadWellSectionIntoPanel(WellSectionPanel *panel, const QString &sectionId)
{
  if (!panel || sectionId.trimmed().isEmpty() || !m_previewDoc || !m_previewDoc->catalog() || !m_wellSectionWorkflowFactory)
    return false;
  auto *wf = panel->findChild<WellSectionWorkflow *>(QStringLiteral("tabWellSectionWorkflow"));
  if (!wf) {
    wf = m_wellSectionWorkflowFactory(m_previewDoc->catalog(), panel);
    wf->setObjectName(QStringLiteral("tabWellSectionWorkflow"));
    wf->setTaskService(m_taskSvc); wf->setSeismicTaskService(m_seismicTaskSvc);
    wf->setSectionWorkbench(m_sectionWorkbench); wf->setFaultSetStore(m_wellSectionFaultStore);
  }
  if (!panel->property("paleo.wellSectionWfWired").toBool()) {
    panel->setProperty("paleo.wellSectionWfWired", true);
    const QPointer<WellSectionPanel> sp(panel); const QPointer<WellSectionWorkflow> sw(wf);
    // #1650：独立标签的用户编辑（井序/改接/深度域/井距）按绑定 sectionId
    // 即时写回——此前只接取数链，编辑看似生效却永不落库，关闭即静默丢失。
    // 程序化恢复不发这四个信号（与主 dock 同一面板类同一契约），不会回写。
    const QString sid = sectionId.trimmed();
    const auto saveTabEdits = [this, sp, sid] {
      if (!sp)
        return;
      if (!m_wellSectionStore)
        return; // 无工程库：编辑仅驻内存（与主面板同口径）
      // 触发时取当前绑定 id：接线只在首次装配发生一次，若视图之后重绑定
      // 另一节，写回目标必须跟随新 id，否则静默写进旧节档案。
      auto *wsView = qobject_cast<WellSectionView *>(sp->parentWidget());
      const QString targetId = (wsView && !wsView->boundSectionId().isEmpty())
                                   ? wsView->boundSectionId() : sid;
      const bool ok = static_cast<bool>(writeWellSectionEdits(sp, targetId));
      if (wsView)
        wsView->setEditsDirty(!ok);
      if (m_workspaceDocuments)
        m_workspaceDocuments->setDocumentDirty(QStringLiteral("well_section:") + targetId, !ok);
    };
    connect(panel, &WellSectionPanel::wellIdsChanged, this,
            [saveTabEdits](const QStringList &) { saveTabEdits(); });
    connect(panel, &WellSectionPanel::linkOverridesChanged, this,
            [saveTabEdits](const QVector<wellsection::LinkOverride> &) { saveTabEdits(); });
    connect(panel, &WellSectionPanel::depthDomainChanged, this,
            [saveTabEdits](wellsection::DepthDomain) { saveTabEdits(); });
    connect(panel, &WellSectionPanel::spacingModeChanged, this,
            [saveTabEdits](wellsection::SpacingMode) { saveTabEdits(); });
    connect(panel, &WellSectionPanel::dataRequested, wf, [sp, sw](const QStringList &ids, const QStringList &mn) {
      if (sp && sw) { sp->setBusy(true); sw->request(ids, mn); }
    });
    connect(panel, &WellSectionPanel::faultsRequested, wf, [sp, sw] {
      if (!sp || !sw) return;
      const auto fp = sw->faultProjection(sp->wells()); sp->setFaultTraces(fp.traces, fp.status);
    });
    connect(wf, &WellSectionWorkflow::sectionReady, panel, [sp, sw](int gen, const QVector<wellsection::Well> &wells, const QStringList &w) {
      if (!sp || !sw || gen != sw->currentGeneration()) return;
      sp->setBusy(false); sp->setWarnings(w); sp->setSection(wells);
      if (auto *wsView = qobject_cast<WellSectionView *>(sp->parentWidget())) wsView->publishCompanionFootprint();
    });
  }
  panel->setProjectScope((m_projectSvc && !m_projectSvc->projectPath().isEmpty())
                             ? m_projectSvc->projectPath() : m_previewDoc->catalog()->catalogPath());
  const auto choices = toWellSectionChoices(wf->wellChoices());
  panel->setWellChoices(choices);
  QVector<WellSectionPanel::TopsSourceChoice> topsChoices;
  for (const auto &tc : wf->topsSourceChoices({})) topsChoices.push_back({tc.assetId, tc.label});
  panel->setTopsSourceChoices(topsChoices); wf->setTopsSource(panel->topsSource());
  if (!m_wellSectionStore) return false;
  QString err;
  const metadata::WellSectionRecord rec = m_wellSectionStore->load(sectionId.trimmed(), &err);
  if (!rec.valid() || rec.wellIds.isEmpty()) return false;
  panel->setDepthDomain(rec.depthDomain);
  if (rec.spacing.has_value()) panel->setSpacingMode(*rec.spacing);
  panel->setLinkOverrides(fromStoreOverrides(rec.linkOverrides));
  QSet<QString> existing;
  for (const auto &c : choices) existing.insert(c.id);
  QStringList ids;
  for (const QString &id : rec.wellIds) if (existing.contains(id)) ids << id;
  if (ids.isEmpty()) return false;
  panel->setWellIds(ids);
  return true;
}
