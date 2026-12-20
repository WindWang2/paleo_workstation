// 层：组装根
#include "seismicfeatureplugin.h"

#include "../../catalog/datacatalog.h"
#include "../../domain/seismic/seismicsectionexport.h"
#include "../../domain/seismic/sgycoordinatemapper.h"
#include "../../linkage/seismicmaplink.h"
#include "../../linkage/viewlinkagehub.h"
#include "../../metadata/seismicsectionobjectstore.h"
#include "../../qgis/qgiscanvascontroller.h"
#include "../../qgis/qgislayerservice.h"
#include "../../qgis/seismicsectiongispublisher.h"
#include "../../qgis/seismicsectionmapoverlay.h"
#include "../../services/fspathutils.h"
#include "../../services/host/ipaleoappcontext.h"
#include "../../services/workspace/viewdescriptor.h"
#include "../../ui/host/ipaleoshellhost.h"
#include "../../ui/host/viewregistry.h"
#include "../../ui/notifications/paleonotify.h"
#include "../../ui/pages/datalist.h"
#include "../../ui/pages/datapage.h"
#include "../../ui/paleoicons.h"
#include "../../ui/seismic3d/seismic3dviewpanel.h"
#include "../../ui/seismicsection/seismicsectioncanvas.h"
#include "../../ui/seismicsection/seismicsectiondockwidget.h"
#include "../../ui/seismicsection/seismicsectioninspectorwidget.h"
#include "../../ui/seismicsection/seismicsectionobjectdialogs.h"
#include "../../ui/seismicsection/seismicsectionobjectdockwiring.h"
#include "../../ui/seismicsection/seismicsectionobjectpanel.h"
#include "../../ui/seismicsection/seismicsectionoutlinecontroller.h"
#include "../../ui/seismicsection/seismicsectionpresentationexport.h"
#include "../../ui/seismicsection/seismicsectionview.h"
#include "../../ui/workspace/viewoutlinehost.h"
#include "../../ui/workspace/workspaceinspectorpanel.h"
#include "../../workflow/sectionworkbench.h"
#include "../../workflow/seismicsectionobjectcontroller.h"
#include "../../workflow/workspace/workspacesessionservice.h"

#include <QAction>
#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QDialog>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QMainWindow>
#include <QPointer>
#include <QSet>
#include <QStatusBar>
#include <QUuid>
#include <QWidget>

#include <algorithm>
#include <cmath>

namespace paleo::app::plugins {
namespace {

class SectionObjectWiringHost final : public QObject {
public:
  SectionObjectWiringHost(::metadata::SeismicSectionObjectStore &&s,
                          paleo::seismicobj::SeismicSectionObjectController *c,
                          QObject *parent)
      : QObject(parent), store(std::move(s)), controller(c) {
    if (controller) controller->setStore(&store);
  }

  ::metadata::SeismicSectionObjectStore store;
  paleo::seismicobj::SeismicSectionObjectController *controller = nullptr;
};

void bindToProject(paleo::host::IPaleoAppContext &app,
                   SectionObjectWiringHost *host,
                   const QString &qgzPath) {
  if (!host || !host->controller) return;
  if (qgzPath.isEmpty()) {
    host->controller->clear();
    host->store.rebind(QString(), nullptr);
    return;
  }
  const QString metaPath = qgzPath + QStringLiteral(".project.sqlite");
  host->store.rebind(metaPath, app.projectStore());
  host->store.setReadOnly(app.isProjectReadOnly());
  if (const auto opened = host->store.open(); !opened) {
    qWarning() << "SeismicFeaturePlugin: seismic section object store open failed" << metaPath
               << opened.code() << opened.message();
    return;
  }
  if (const auto loaded = host->controller->loadFromStore(); !loaded) {
    qWarning() << "SeismicFeaturePlugin: seismic section object load failed" << metaPath
               << loaded.code() << loaded.message();
  }
}

void wireDataListSeismicSections(
    QWidget *mw,
    paleo::host::IPaleoShellHost &shell,
    paleo::seismicobj::SeismicSectionObjectController *controller,
    SeismicSectionMapOverlay *overlay) {
  if (!mw || !controller) return;
  DataListPanel *dataList = mw->findChild<DataListPanel *>();
  if (!dataList) {
    if (auto *dp = mw->findChild<DataPage *>()) dataList = dp->listPanel();
  }
  if (!dataList) return;

  const QPointer<DataListPanel> safeList(dataList);
  const QPointer<paleo::seismicobj::SeismicSectionObjectController> safeCtl(controller);
  const QPointer<SeismicSectionMapOverlay> safeOverlay(overlay);
  const auto syncList = [safeList, safeCtl] {
    if (!safeList || !safeCtl) return;
    safeList->setSeismicSections(safeCtl->collection().sections);
  };
  syncList();
  QObject::connect(controller, &paleo::seismicobj::SeismicSectionObjectController::collectionChanged,
                   dataList, syncList);
  QObject::connect(controller, &paleo::seismicobj::SeismicSectionObjectController::sectionUpdated,
                   dataList, syncList);

  QObject::connect(dataList, &DataListPanel::seismicSectionSelected, controller,
                   &paleo::seismicobj::SeismicSectionObjectController::setActiveSection);
  QObject::connect(dataList, &DataListPanel::seismicSectionActivated, mw,
                   [&shell, safeCtl](const QString &sectionId) {
                     if (!safeCtl) return;
                     safeCtl->activateSectionView(sectionId);
                     shell.triggerCommand(QStringLiteral("view.openSeismicSectionTab"),
                                          QVariantMap{{QStringLiteral("sectionId"), sectionId}});
                   });
  QObject::connect(dataList, &DataListPanel::seismicSectionOpenModeRequested, mw,
                   [mw, &shell, safeCtl](const QString &sectionId, const QString &mode) {
                     if (!safeCtl) return;
                     if (mode == QLatin1String("3d")) {
                       safeCtl->setActiveSection(sectionId);
                       shell.triggerCommand(QStringLiteral("view.projectSectionTo3D"),
                                            QVariantMap{{QStringLiteral("sectionId"), sectionId}});
                       return;
                     }
                     if (mode == QLatin1String("tab")) {
                       safeCtl->setActiveSection(sectionId);
                       shell.triggerCommand(QStringLiteral("view.openSeismicSectionTab"),
                                            QVariantMap{{QStringLiteral("sectionId"), sectionId}});
                       return;
                     }
                     safeCtl->activateSectionView(sectionId);
                     if (mode == QLatin1String("split")) {
                       const QString actName = QStringLiteral("openCompositePreset.") +
                           QString::fromLatin1(paleo::workspace::CompositePresetIds::kWellSeismicJoint);
                       if (auto *act = mw->findChild<QAction *>(actName)) act->trigger();
                     }
                   });
  QObject::connect(dataList, &DataListPanel::seismicSectionLocateRequested, mw,
                   [safeCtl, safeOverlay](const QString &sectionId) {
                     if (!safeCtl) return;
                     safeCtl->setActiveSection(sectionId);
                     if (safeOverlay) {
                       if (const auto *sec = safeCtl->sectionById(sectionId)) {
                         safeOverlay->focusSectionExtent(*sec);
                       }
                     }
                   });
  QObject::connect(dataList, &DataListPanel::seismicSectionToggleMapVisibleRequested, controller,
                   &paleo::seismicobj::SeismicSectionObjectController::setSectionMapVisible);
  QObject::connect(dataList, &DataListPanel::seismicSectionRenameRequested, mw,
                   [mw, safeCtl](const QString &sectionId, const QString &newName) {
                     if (!safeCtl) return;
                     const auto *sec = safeCtl->sectionById(sectionId);
                     if (!sec) return;
                     auto copy = *sec;
                     copy.name = newName;
                     if (const auto res = safeCtl->updateSection(copy); !res) {
                       PaleoNotify::warning(mw, QCoreApplication::translate("PaleoMainWindow", "重命名剖面失败"),
                                            res.message());
                     }
                   });
  QObject::connect(dataList, &DataListPanel::seismicSectionDuplicateRequested, mw,
                   [mw, safeCtl](const QString &sectionId) {
                     if (!safeCtl) return;
                     const auto *sec = safeCtl->sectionById(sectionId);
                     if (!sec) return;
                     auto copy = *sec;
                     copy.id.clear();
                     copy.lineCode.clear();
                     copy.planar.startLabel = QStringLiteral("A");
                     copy.planar.endLabel = QStringLiteral("A'");
                     copy.name = QCoreApplication::translate("PaleoMainWindow", "%1（副本）").arg(sec->name);
                     if (const auto res = safeCtl->createSection(copy); !res) {
                       PaleoNotify::warning(mw, QCoreApplication::translate("PaleoMainWindow", "复制剖面失败"),
                                            res.message());
                     }
                   });
  QObject::connect(dataList, &DataListPanel::seismicSectionDeleteRequested, mw,
                   [mw, safeCtl](const QString &sectionId) {
                     if (!safeCtl) return;
                     if (const auto res = safeCtl->deleteSection(sectionId); !res) {
                       PaleoNotify::warning(mw, QCoreApplication::translate("PaleoMainWindow", "删除剖面失败"),
                                            res.message());
                     }
                   });
  QObject::connect(dataList, &DataListPanel::seismicSectionDrawNewRequested, mw,
                   [&shell] { shell.triggerCommand(QStringLiteral("map.drawSeismicSection")); });
}

void wireOneStepSectionDraw(
    paleo::host::IPaleoAppContext &app,
    paleo::host::IPaleoShellHost &shell,
    paleo::seismicobj::SeismicSectionObjectController *controller,
    SeismicSectionMapOverlay *overlay) {
  QWidget *mw = shell.mainWindowWidget();
  if (!mw || !controller || !overlay) return;

  const QPointer<paleo::seismicobj::SeismicSectionObjectController> safeCtl(controller);
  const QPointer<SeismicSectionMapOverlay> safeOverlay(overlay);
  auto *mainWin = qobject_cast<QMainWindow *>(mw);
  const QPointer<QMainWindow> safeMainWin(mainWin);

  QObject::connect(overlay, &SeismicSectionMapOverlay::sectionDrawMetricsChanged, mw,
                   [safeMainWin](int vertexCount, double totalLengthM, double azimuthDeg) {
                     if (!safeMainWin || !safeMainWin->statusBar()) return;
                     if (vertexCount <= 0) {
                       safeMainWin->statusBar()->clearMessage();
                       return;
                     }
                     const QString msg =
                         QCoreApplication::translate("PaleoMainWindow",
                                                     "绘制剖面：已绘 %1 点 · 长 %2 km · 方位 %3°")
                             .arg(vertexCount)
                             .arg(QString::number(totalLengthM / 1000.0, 'f', 2))
                             .arg(QString::number(azimuthDeg, 'f', 0));
                     safeMainWin->statusBar()->showMessage(msg);
                   });

  QObject::connect(overlay, &SeismicSectionMapOverlay::sectionLineDrawn, mw,
                   [mw, &app, safeCtl](const paleo::seismicobj::SectionPlanarGeometry &planar,
                                       const QStringList &wellIds) {
                     if (!safeCtl) return;
                     paleo::seismicobj::SeismicSectionObject seed;
                     seed.planar = planar;
                     seed.profile.kind = wellIds.size() >= 2
                                             ? paleo::seismicobj::SectionKind::WellLine
                                             : paleo::seismicobj::SectionKind::ArbitraryLine;
                     seed.profile.wellIds = wellIds;
                     const int nextIdx = safeCtl->collection().sections.size() + 1;
                     seed.name = QCoreApplication::translate("PaleoMainWindow", "剖面 %1").arg(nextIdx);

                     if (QObject *appObj = app.asQObject()) {
                       if (auto *link = appObj->findChild<SeismicMapLink *>()) {
                         if (auto vol = link->activeVolume()) {
                           seed.profile.sourceVolumePath = paleo::fromFsPath(vol->Path());
                         }
                         const auto grid = link->gridGeometry();
                         if (grid.valid) {
                           for (const auto &pt : planar.polyline) {
                             int il = 0, xl = 0;
                             if (grid.xyToInlineXline(pt.first, pt.second, &il, &xl)) {
                               seed.profile.gridPath.append({il, xl});
                             }
                           }
                         }
                       }
                     }

                     paleo::seismicobj::SectionQuickCreateDialog dlg(seed, mw);
                     if (dlg.exec() != QDialog::Accepted) return;
                     const auto res = safeCtl->createSection(dlg.result());
                     if (!res) {
                       PaleoNotify::warning(mw, QCoreApplication::translate("PaleoMainWindow", "保存剖面对象失败"),
                                            res.message());
                       return;
                     }
                     safeCtl->activateSectionView(res.value());
                     if (dlg.openInSplitView()) {
                       const QString actName = QStringLiteral("openCompositePreset.") +
                           QString::fromLatin1(paleo::workspace::CompositePresetIds::kWellSeismicJoint);
                       if (auto *act = mw->findChild<QAction *>(actName)) act->trigger();
                     }
                   });

  shell.bindCommand(
      QStringLiteral("map.drawSeismicSection"),
      [mw, &app, &shell, safeOverlay](const paleo::command::CommandContext &, const QVariantMap &) {
        if (!safeOverlay) return;
        shell.showPage(QStringLiteral("constraint"));
        QVector<wellsection::Well> snapWells;
        QString srcCrs;
        if (auto *wb = mw->findChild<SectionWorkbench *>()) {
          snapWells = wb->wellSnapWells(true);
        }
        if (QObject *appObj = app.asQObject()) {
          if (auto *link = appObj->findChild<SeismicMapLink *>()) {
            srcCrs = link->sourceCrs();
          }
        }
        safeOverlay->startSectionLineDraw(snapWells, srcCrs);
      },
      [safeOverlay](const paleo::command::CommandContext &) {
        paleo::command::CommandState st;
        st.enabled = !safeOverlay.isNull();
        if (!st.enabled) {
          st.reason = QCoreApplication::translate("PaleoMainWindow", "地图画布不可用");
        }
        return st;
      });

  shell.addRibbonLargeAction(
      QStringLiteral("ribbonPanel.predict.compare"),
      QStringLiteral("ribbonPredictDrawSeismicSection"),
      PaleoIcons::qgisTheme(QLatin1String("mActionAddPolyline.svg")),
      QCoreApplication::translate("PaleoMainWindow", "绘制剖面"),
      QCoreApplication::translate("PaleoMainWindow",
                                  "在平面图上一步绘制折线或吸附连井线并创建地震剖面数据对象"),
      QStringLiteral("map.drawSeismicSection"));
}

void wireMapOverlayLinkage(
    paleo::host::IPaleoShellHost &shell,
    paleo::seismicobj::SeismicSectionObjectController *controller,
    SeismicSectionMapOverlay *overlay) {
  auto *hub = shell.linkageHub();
  if (!hub || !overlay) return;
  const QString mapEndpointId = QStringLiteral("seismic.map_overlay");
  const QPointer<SeismicSectionMapOverlay> safeOverlay(overlay);
  const QPointer<paleo::seismicobj::SeismicSectionObjectController> safeCtl(controller);
  const QPointer<paleo::workspace::ViewLinkageHub> safeHub(hub);
  hub->registerView(
      mapEndpointId, paleo::workspace::LinkageChannel::A,
      paleo::workspace::ViewCapability::SupportsCursorSync |
          paleo::workspace::ViewCapability::SupportsStratigraphicContext,
      [safeOverlay, safeCtl](const paleo::workspace::ViewLinkageEvent &ev) {
        if (!safeOverlay || ev.originViewId == QLatin1String("seismic.map_overlay")) return;
        const QString crs = (safeCtl && safeCtl->activeSection()) ? safeCtl->activeSection()->planar.crs : QString();
        if (ev.kind == paleo::workspace::LinkageEventKind::SpatialCursor &&
            std::isfinite(ev.worldX) && std::isfinite(ev.worldY)) {
          safeOverlay->setSectionCursor(ev.cursorVisible, ev.worldX, ev.worldY, crs);
        } else if (ev.kind == paleo::workspace::LinkageEventKind::SpatialCursor && !ev.cursorVisible) {
          safeOverlay->setSectionCursor(false, 0.0, 0.0, crs);
        } else if (ev.kind == paleo::workspace::LinkageEventKind::LocationFocus &&
                   std::isfinite(ev.worldX) && std::isfinite(ev.worldY)) {
          safeOverlay->focusMapPoint(ev.worldX, ev.worldY, crs);
        }
      });
  QObject::connect(hub, &paleo::workspace::ViewLinkageHub::viewChannelChanged, overlay,
                   [safeHub, mapEndpointId](const QString &viewId, paleo::workspace::LinkageChannel ch) {
                     if (safeHub && viewId == QLatin1String("surface.compose")) {
                       safeHub->setViewChannel(mapEndpointId, ch);
                     }
                   });
  QObject::connect(overlay, &SeismicSectionMapOverlay::mapPointHovered, overlay,
                   [safeHub](double mapX, double mapY, double) {
                     if (!safeHub) return;
                     const auto ch = safeHub->viewChannel(QStringLiteral("surface.compose"));
                     if (ch == paleo::workspace::LinkageChannel::None) return;
                     paleo::workspace::ViewLinkageEvent ev;
                     ev.kind = paleo::workspace::LinkageEventKind::SpatialCursor;
                     ev.channel = ch;
                     ev.originViewId = QStringLiteral("seismic.map_overlay");
                     ev.cursorVisible = true;
                     ev.worldX = mapX;
                     ev.worldY = mapY;
                     safeHub->publish(ev);
                   });
  QObject::connect(overlay, &SeismicSectionMapOverlay::mapHoverLeft, overlay, [safeHub] {
    if (!safeHub) return;
    const auto ch = safeHub->viewChannel(QStringLiteral("surface.compose"));
    if (ch == paleo::workspace::LinkageChannel::None) return;
    paleo::workspace::ViewLinkageEvent ev;
    ev.kind = paleo::workspace::LinkageEventKind::SpatialCursor;
    ev.channel = ch;
    ev.originViewId = QStringLiteral("seismic.map_overlay");
    ev.cursorVisible = false;
    safeHub->publish(ev);
  });
  QObject::connect(overlay, &QObject::destroyed, overlay, [safeHub, mapEndpointId] {
    if (safeHub) safeHub->unregisterView(mapEndpointId);
  });
}

void bindProjectSectionTo3DCommand(
    QWidget *mw,
    paleo::host::IPaleoShellHost &shell,
    paleo::seismicobj::SeismicSectionObjectController *controller) {
  const QPointer<QWidget> safeMw(mw);
  const QPointer<paleo::seismicobj::SeismicSectionObjectController> safeCtl(controller);
  shell.bindCommand(
      QStringLiteral("view.projectSectionTo3D"),
      [safeMw, &shell, safeCtl](const paleo::command::CommandContext &, const QVariantMap &params) {
        if (!safeMw || !safeCtl) return;
        const QString secId = params.value(QStringLiteral("sectionId")).toString().trimmed().isEmpty()
                                  ? safeCtl->activeSectionId()
                                  : params.value(QStringLiteral("sectionId")).toString().trimmed();
        const auto *sec = safeCtl->sectionById(secId);
        auto *panel3d = safeMw->findChild<seismic::Seismic3DViewPanel *>();
        if (!sec || !sec->planar.isValid() || !panel3d || !panel3d->volume() ||
            !panel3d->volume()->IsLoaded() || !panel3d->volume()->Index()) {
          PaleoNotify::warning(safeMw,
                               QCoreApplication::translate("SeismicSectionS3", "剖面对象"),
                               QCoreApplication::translate("SeismicSectionS3", "请先载入三维地震体并选择含平面几何的剖面对象"));
          return;
        }
        const auto &idx = *panel3d->volume()->Index();
        const auto mapper = seismic::SgyCoordinateMapper::Fit(idx);
        if (!mapper.valid()) {
          PaleoNotify::warning(safeMw,
                               QCoreApplication::translate("SeismicSectionS3", "剖面对象"),
                               QCoreApplication::translate("SeismicSectionS3", "当前地震体缺少有效道头坐标仿射关系，无法投影剖面"));
          return;
        }
        std::vector<glm::ivec2> path;
        for (const auto &pt : sec->planar.polyline) {
          double il = 0.0, xl = 0.0;
          if (!mapper.MapXY(pt.first, pt.second, il, xl)) continue;
          const int cIl = std::clamp(static_cast<int>(std::lround(il)), idx.inlineMin, idx.inlineMax);
          const int cXl = std::clamp(static_cast<int>(std::lround(xl)), idx.xlineMin, idx.xlineMax);
          if (path.empty() || path.back().x != cIl || path.back().y != cXl) {
            path.emplace_back(cIl, cXl);
          }
        }
        if (path.size() < 2) {
          PaleoNotify::warning(safeMw,
                               QCoreApplication::translate("SeismicSectionS3", "剖面对象"),
                               QCoreApplication::translate("SeismicSectionS3", "剖面测线在当前地震体范围内有效点数不足"));
          return;
        }
        panel3d->requestLineSection(path);
        shell.triggerCommand(QStringLiteral("view.seismic3d"));
        PaleoNotify::information(safeMw,
                                 QCoreApplication::translate("SeismicSectionS3", "剖面对象"),
                                 QCoreApplication::translate("SeismicSectionS3", "已将剖面「%1」投影为 3D 幕帘切片").arg(sec->name));
      });
}

void bindSectionExportAndEvidenceCommands(
    paleo::host::IPaleoAppContext &app,
    QWidget *mw,
    paleo::host::IPaleoShellHost &shell,
    paleo::seismicobj::SeismicSectionObjectController *controller,
    std::function<seismic::SeismicSectionCanvas *()> resolveActiveCanvas) {
  const QPointer<QWidget> safeMw(mw);
  const QPointer<paleo::seismicobj::SeismicSectionObjectController> safeCtl(controller);
  auto *layerSvc = app.findService<QgisLayerService>(
      QString::fromLatin1(paleo::host::ServiceIds::kQgisLayerService));
  const QPointer<QgisLayerService> safeLayers(layerSvc);
  const QPointer<DataCatalog> safeCatalog(app.catalog());

  shell.bindCommand(
      QStringLiteral("seismic.publishGisLayer"),
      [&app, &shell, safeMw, safeCtl, safeLayers](const paleo::command::CommandContext &,
                                                  const QVariantMap &) {
        if (!safeMw || !safeCtl) return;
        const QString title = QCoreApplication::translate("SeismicSectionS4", "发布 GIS 图层");
        if (shell.isProjectReadOnly()) {
          PaleoNotify::warning(safeMw, title, QCoreApplication::translate("SeismicSectionS4", "只读工程不允许发布受管 GIS 图层"));
          return;
        }
        const auto res = paleo::seismicobj::publishSectionsAsProjectLayer(
            safeCtl->collection(), app.currentProjectDir(), QString(), safeLayers.data());
        if (!res) {
          PaleoNotify::warning(safeMw, title, res.message());
          return;
        }
        const auto &v = res.value();
        PaleoNotify::information(
            safeMw, title,
            QCoreApplication::translate("SeismicSectionS4", "已发布 %1 条剖面测线、%2 个标注点到「06_Reference」")
                .arg(v.lineFeatureCount)
                .arg(v.markerFeatureCount));
      });

  shell.bindCommand(
      QStringLiteral("seismic.exportGeoJsonCsv"),
      [safeMw, safeCtl](const paleo::command::CommandContext &, const QVariantMap &) {
        if (!safeMw || !safeCtl) return;
        const QString title = QCoreApplication::translate("SeismicSectionS4", "导出 GeoJSON/CSV");
        QString selectedFilter;
        const QString path = QFileDialog::getSaveFileName(
            safeMw, title, QStringLiteral("seismic_sections.geojson"),
            QCoreApplication::translate("SeismicSectionS4",
                                        "GeoJSON (*.geojson);;点位标注 CSV (*.csv);;地层属性 CSV (*.csv);;区间标注 CSV (*.csv)"),
            &selectedFilter);
        if (path.isEmpty()) return;
        QByteArray bytes;
        if (selectedFilter.contains(QStringLiteral("点位"))) {
          bytes = paleo::seismicobj::exportMarkersToCsv(safeCtl->collection());
        } else if (selectedFilter.contains(QStringLiteral("地层"))) {
          bytes = paleo::seismicobj::exportStrataToCsv(safeCtl->collection());
        } else if (selectedFilter.contains(QStringLiteral("区间"))) {
          bytes = paleo::seismicobj::exportZonesToCsv(safeCtl->collection());
        } else {
          bytes = paleo::seismicobj::exportCollectionToGeoJson(safeCtl->collection(), false);
        }
        const auto res = paleo::seismicobj::writeExportBytes(path, bytes);
        if (!res) PaleoNotify::warning(safeMw, title, res.message());
        else PaleoNotify::information(safeMw, title, QCoreApplication::translate("SeismicSectionS4", "已导出：%1").arg(path));
      });

  shell.bindCommand(
      QStringLiteral("seismic.exportPresentation"),
      [safeMw, safeCtl, resolveActiveCanvas](const paleo::command::CommandContext &, const QVariantMap &params) {
        if (!safeMw || !safeCtl) return;
        const QString title = QCoreApplication::translate("SeismicSectionS4", "汇报导出");
        const QString secId = params.value(QStringLiteral("sectionId")).toString().trimmed().isEmpty()
                                  ? safeCtl->activeSectionId()
                                  : params.value(QStringLiteral("sectionId")).toString().trimmed();
        const auto *sec = safeCtl->sectionById(secId);
        if (!sec) {
          PaleoNotify::warning(safeMw, title, QCoreApplication::translate("SeismicSectionS4", "请先选择要导出的地震剖面对象"));
          return;
        }
        const QString path = QFileDialog::getSaveFileName(
            safeMw, title, sec->name + QStringLiteral(".png"),
            QCoreApplication::translate("SeismicSectionS4", "PNG 汇报图 (*.png);;SVG 矢量图 (*.svg);;PDF 汇报稿 (*.pdf)"));
        if (path.isEmpty()) return;
        auto *canvas = resolveActiveCanvas ? resolveActiveCanvas() : nullptr;
        const QImage img = (canvas && canvas->hasData()) ? canvas->grabCanvasImage(2.0) : QImage();
        const auto res = seismic::exportSectionPresentation(*sec, safeCtl->collection(), img, path);
        if (!res) PaleoNotify::warning(safeMw, title, res.message());
        else PaleoNotify::information(safeMw, title, QCoreApplication::translate("SeismicSectionS4", "已导出汇报图件：%1").arg(path));
      });

  shell.bindCommand(
      QStringLiteral("seismic.linkMarkerAsEvidence"),
      [&shell, safeMw, safeCtl, safeCatalog](const paleo::command::CommandContext &, const QVariantMap &params) {
        if (!safeMw || !safeCtl) return;
        const QString title = QCoreApplication::translate("SeismicSectionS4", "记为解释证据");
        if (shell.isProjectReadOnly()) {
          PaleoNotify::warning(safeMw, title, QCoreApplication::translate("SeismicSectionS4", "只读工程不允许修改证据挂接"));
          return;
        }
        const QString secId = params.value(QStringLiteral("sectionId")).toString().trimmed();
        const QString mkId = params.value(QStringLiteral("markerId")).toString().trimmed();
        const auto *existing = safeCtl->sectionById(secId);
        if (!existing || !existing->findMarker(mkId)) return;
        paleo::seismicobj::SeismicSectionObject next = *existing;
        auto *mk = next.findMarker(mkId);
        if (mk->evidenceId.isEmpty()) {
          mk->evidenceId = QStringLiteral("ev_seismic_") + QUuid::createUuid().toString(QUuid::WithoutBraces).left(12);
          mk->updatedUtc = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
        }
        const QString evId = mk->evidenceId;
        (void)safeCtl->applySectionSnapshot(next, title);
        if (safeCatalog && !existing->profile.sourceAssetId.isEmpty()) {
          const CatalogVersion curVer = safeCatalog->currentVersion(existing->profile.sourceAssetId);
          QVariantList evList = curVer.extra.value(QStringLiteral("seismic_evidence")).toList();
          bool alreadyLinked = false;
          for (const auto &item : std::as_const(evList)) {
            if (item.toMap().value(QStringLiteral("evidence_id")).toString() == evId) {
              alreadyLinked = true;
              break;
            }
          }
          if (!alreadyLinked) {
            evList.append(QVariantMap{
                {QStringLiteral("evidence_id"), evId},
                {QStringLiteral("section_id"), secId},
                {QStringLiteral("marker_id"), mkId},
                {QStringLiteral("name"), mk->name},
                {QStringLiteral("twt_ms"), mk->twtMs}});
            QVariantMap extra;
            extra.insert(QStringLiteral("seismic_evidence"), evList);
            QString err;
            (void)safeCatalog->updateAssetExtra(existing->profile.sourceAssetId, extra, &err);
          }
        }
        PaleoNotify::information(
            safeMw, title,
            QCoreApplication::translate("SeismicSectionS4", "已为点位「%1」挂接解释证据：%2").arg(mk->name, evId));
      });
}

void wireSeismicOutlineAndInspector(
    QWidget *mw,
    paleo::host::IPaleoShellHost &shell,
    paleo::seismicobj::SeismicSectionObjectController *controller,
    seismic::SeismicSectionDockWidget *secDock,
    SeismicSectionMapOverlay *overlay) {
  const QPointer<QWidget> safeMwForResolvers(mw);
  const QPointer<seismic::SeismicSectionDockWidget> safeDockForResolvers(secDock);
  const QPointer<paleo::seismicobj::SeismicSectionObjectController> safeCtlForOutline(controller);
  auto resolveActiveCanvas = [safeMwForResolvers, safeDockForResolvers]() -> seismic::SeismicSectionCanvas * {
    if (safeMwForResolvers) {
      for (auto *v : safeMwForResolvers->findChildren<seismic::SeismicSectionView *>()) {
        if (v && v->isVisible() && v->canvas()) return v->canvas();
      }
    }
    return safeDockForResolvers ? safeDockForResolvers->canvas() : nullptr;
  };
  auto resolveActiveSecId = [safeMwForResolvers, safeCtlForOutline]() -> QString {
    if (safeMwForResolvers) {
      for (auto *v : safeMwForResolvers->findChildren<seismic::SeismicSectionView *>()) {
        if (v && v->isVisible() && !v->sectionId().isEmpty()) return v->sectionId();
      }
    }
    return safeCtlForOutline ? safeCtlForOutline->activeSectionId() : QString();
  };
  auto *outlineHost = mw->findChild<ViewOutlineHost *>(QStringLiteral("viewOutlineHost"));
  if (outlineHost) {
    auto *outlineCtl = new seismic::SeismicSectionOutlineController(
        outlineHost, controller, resolveActiveCanvas, resolveActiveSecId, mw);
    QObject::connect(outlineCtl, &seismic::SeismicSectionOutlineController::intersectionJumpRequested,
                     mw, [&shell](const QString &otherId) {
                       shell.triggerCommand(QStringLiteral("view.openSeismicSectionTab"),
                                            QVariantMap{{QStringLiteral("sectionId"), otherId}});
                     });
  }
  if (auto *inspector = mw->findChild<WorkspaceInspectorPanel *>(QStringLiteral("workspaceInspectorPanel"))) {
    auto *secInspector = new seismic::SeismicSectionInspectorWidget(controller, inspector);
    secInspector->setReadOnly(shell.isProjectReadOnly());
    inspector->registerViewExtensionWidget(
        QString::fromLatin1(paleo::workspace::ViewTypeIds::kSeismicSection), secInspector);
    const QPointer<seismic::SeismicSectionInspectorWidget> safeInsp(secInspector);
    shell.registerReadOnlyHook([safeInsp](bool readOnly) {
      if (safeInsp) safeInsp->setReadOnly(readOnly);
    });
    if (outlineHost) {
      QObject::connect(outlineHost, &ViewOutlineHost::activeViewChanged,
                       secInspector, [safeInsp, resolveActiveSecId](const QString &viewTypeId, const QString &, bool) {
                         if (safeInsp && viewTypeId == QLatin1String(paleo::workspace::ViewTypeIds::kSeismicSection)) {
                           safeInsp->setSectionId(resolveActiveSecId());
                         }
                       });
    }
    const QPointer<SeismicSectionMapOverlay> safeOvl(overlay);
    QObject::connect(secInspector, &seismic::SeismicSectionInspectorWidget::focusSectionOnMapRequested,
                     mw, [&shell, safeCtlForOutline, safeOvl](const QString &sectionId) {
                       shell.showPage(QStringLiteral("compose"));
                       if (safeCtlForOutline && safeOvl) {
                         if (const auto *sec = safeCtlForOutline->sectionById(sectionId)) {
                           safeOvl->focusSectionExtent(*sec);
                         }
                       }
                     });
    QObject::connect(secInspector, &seismic::SeismicSectionInspectorWidget::projectTo3DRequested,
                     mw, [&shell](const QString &sectionId) {
                       shell.triggerCommand(QStringLiteral("view.projectSectionTo3D"),
                                            QVariantMap{{QStringLiteral("sectionId"), sectionId}});
                     });
    QObject::connect(secInspector, &seismic::SeismicSectionInspectorWidget::publishGisLayerRequested,
                     mw, [&shell] { shell.triggerCommand(QStringLiteral("seismic.publishGisLayer")); });
    QObject::connect(secInspector, &seismic::SeismicSectionInspectorWidget::exportGeoJsonCsvRequested,
                     mw, [&shell](const QString &sectionId) {
                       shell.triggerCommand(QStringLiteral("seismic.exportGeoJsonCsv"),
                                            QVariantMap{{QStringLiteral("sectionId"), sectionId}});
                     });
    QObject::connect(secInspector, &seismic::SeismicSectionInspectorWidget::exportPresentationRequested,
                     mw, [&shell](const QString &sectionId) {
                       shell.triggerCommand(QStringLiteral("seismic.exportPresentation"),
                                            QVariantMap{{QStringLiteral("sectionId"), sectionId}});
                     });
    QObject::connect(secInspector, &seismic::SeismicSectionInspectorWidget::markAsEvidenceRequested,
                     mw, [&shell](const QString &sectionId, const QString &markerId) {
                       shell.triggerCommand(QStringLiteral("seismic.linkMarkerAsEvidence"),
                                            QVariantMap{{QStringLiteral("sectionId"), sectionId},
                                                        {QStringLiteral("markerId"), markerId}});
                     });
    QObject::connect(secInspector, &seismic::SeismicSectionInspectorWidget::refreshStrataFromHorizonsRequested,
                     mw, [safeMwForResolvers, safeCtlForOutline, resolveActiveCanvas](const QString &sectionId) {
                       auto *canvas = resolveActiveCanvas();
                       if (!safeCtlForOutline || !canvas || canvas->horizonOverlays().curves.empty()) {
                         PaleoNotify::information(safeMwForResolvers,
                                                  QCoreApplication::translate("SeismicSectionS3", "剖面对象"),
                                                  QCoreApplication::translate("SeismicSectionS3", "当前剖面尚未叠加工程地震层位，无法刷新"));
                         return;
                       }
                       QVector<paleo::seismicobj::HorizonProfileSample> samples;
                       for (const auto &c : canvas->horizonOverlays().curves) {
                         paleo::seismicobj::HorizonProfileSample s;
                         s.horizonId = c.id;
                         s.name = c.name;
                         s.twtMsSamples.reserve(static_cast<qsizetype>(c.timesMs.size()));
                         for (double t : c.timesMs) s.twtMsSamples.append(t);
                         samples.append(std::move(s));
                       }
                       const auto res = safeCtlForOutline->refreshStrataFromHorizons(sectionId, samples);
                       if (res) {
                         PaleoNotify::information(safeMwForResolvers,
                                                  QCoreApplication::translate("SeismicSectionS3", "剖面对象"),
                                                  QCoreApplication::translate("SeismicSectionS3", "已从 %1 条层位刷新地层属性").arg(samples.size()));
                       }
                     });
  }
}

void attachWindowSeismicSectionObjects(
    paleo::host::IPaleoAppContext &app,
    paleo::host::IPaleoShellHost &shell,
    paleo::seismicobj::SeismicSectionObjectController *controller) {
  QWidget *mw = shell.mainWindowWidget();
  if (!mw || !controller) return;
  if (shell.findDockWidget(QStringLiteral("seismicSectionObjectsDock"))) return;

  auto *panel = new paleo::seismicobj::SeismicSectionObjectPanel(controller, mw);
  panel->setReadOnly(shell.isProjectReadOnly());

  QDockWidget *dock = shell.addDomainDock(
      QStringLiteral("seismicSectionObjectsDock"),
      QCoreApplication::translate("PaleoMainWindow", "地震剖面对象"),
      Qt::RightDockWidgetArea,
      panel,
      QStringLiteral("pagePanelDock"),
      true);

  const QPointer<paleo::seismicobj::SeismicSectionObjectPanel> safePanel(panel);
  shell.registerReadOnlyHook([safePanel](bool readOnly) {
    if (safePanel) safePanel->setReadOnly(readOnly);
  });

  SeismicSectionMapOverlay *overlay = nullptr;
  auto *canvasCtl = app.findService<QgisCanvasController>(
      QString::fromLatin1(paleo::host::ServiceIds::kQgisCanvasController));
  if (canvasCtl && canvasCtl->canvas()) {
    overlay = new SeismicSectionMapOverlay(canvasCtl->canvas(), mw);
    overlay->setObjectName(QStringLiteral("seismicSectionMapOverlay"));
    overlay->setSections(controller->collection(), controller->activeSectionId(), controller->activeMarkerId());

    const QPointer<SeismicSectionMapOverlay> safeOverlay(overlay);
    const QPointer<paleo::seismicobj::SeismicSectionObjectController> safeCtl(controller);
    const auto syncOverlay = [safeCtl, safeOverlay] {
      if (!safeCtl || !safeOverlay) return;
      safeOverlay->setSections(safeCtl->collection(), safeCtl->activeSectionId(),
                               safeCtl->activeMarkerId(), safeCtl->activeZoneId());
    };
    QObject::connect(controller, &paleo::seismicobj::SeismicSectionObjectController::collectionChanged,
                     overlay, syncOverlay);
    QObject::connect(controller, &paleo::seismicobj::SeismicSectionObjectController::activeSectionChanged,
                     overlay, syncOverlay);
    QObject::connect(controller, &paleo::seismicobj::SeismicSectionObjectController::sectionUpdated,
                     overlay, syncOverlay);
    QObject::connect(controller, &paleo::seismicobj::SeismicSectionObjectController::activeMarkerChanged,
                     overlay, syncOverlay);
    QObject::connect(controller, &paleo::seismicobj::SeismicSectionObjectController::activeZoneChanged,
                     overlay, syncOverlay);
    QObject::connect(overlay, &SeismicSectionMapOverlay::mapPointHovered, controller,
                     &paleo::seismicobj::SeismicSectionObjectController::onMapPointHovered);
    QObject::connect(overlay, &SeismicSectionMapOverlay::mapHoverLeft, controller,
                     [safeCtl] {
                       if (safeCtl) safeCtl->sectionCursorHighlightChanged(false, 0.0, 0.0);
                     });
    QObject::connect(overlay, &SeismicSectionMapOverlay::mapPointClicked, controller,
                     &paleo::seismicobj::SeismicSectionObjectController::onMapPointClicked);
    QObject::connect(controller, &paleo::seismicobj::SeismicSectionObjectController::mapCursorPositionChanged,
                     overlay, &SeismicSectionMapOverlay::setSectionCursor);
    QObject::connect(controller, &paleo::seismicobj::SeismicSectionObjectController::mapFocusRequested,
                     overlay, &SeismicSectionMapOverlay::focusMapPoint);
    QObject::connect(panel, &paleo::seismicobj::SeismicSectionObjectPanel::mapOverlayVisibleToggled,
                     overlay, &SeismicSectionMapOverlay::setOverlayVisible);
    QObject::connect(panel, &paleo::seismicobj::SeismicSectionObjectPanel::mapFocusSectionRequested,
                     overlay, [safeCtl, safeOverlay](const QString &sectionId) {
                       if (!safeCtl || !safeOverlay) return;
                       if (const auto *sec = safeCtl->sectionById(sectionId)) {
                         safeOverlay->focusSectionExtent(*sec);
                       }
                     });
    wireMapOverlayLinkage(shell, controller, overlay);
  }

  wireDataListSeismicSections(mw, shell, controller, overlay);
  wireOneStepSectionDraw(app, shell, controller, overlay);
  bindProjectSectionTo3DCommand(mw, shell, controller);

  auto *secDock = mw->findChild<seismic::SeismicSectionDockWidget *>(QStringLiteral("seismicSectionDock"));
  const QPointer<QWidget> safeMwRes(mw);
  const QPointer<seismic::SeismicSectionDockWidget> safeDockRes(secDock);
  auto resolveCanvas = [safeMwRes, safeDockRes]() -> seismic::SeismicSectionCanvas * {
    if (safeMwRes) {
      for (auto *v : safeMwRes->findChildren<seismic::SeismicSectionView *>()) {
        if (v && v->isVisible() && v->canvas()) return v->canvas();
      }
    }
    return safeDockRes ? safeDockRes->canvas() : nullptr;
  };
  bindSectionExportAndEvidenceCommands(app, mw, shell, controller, resolveCanvas);
  if (auto *registry = shell.viewRegistry()) {
    const QString viewTypeId = QString::fromLatin1(paleo::workspace::ViewTypeIds::kSeismicSection);
    registry->unregisterFactory(viewTypeId);
    seismic::SeismicSectionViewFactoryHooks hooks;
    const QPointer<seismic::SeismicSectionDockWidget> safeSecDock(secDock);
    hooks.linkageHub = shell.linkageHub();
    hooks.loadSectionData = [safeSecDock](seismic::SeismicSectionView *view,
                                          const paleo::seismicobj::SeismicSectionObject &sec) {
      if (!view || !view->canvas() || !safeSecDock || !safeSecDock->canvas()) return;
      if (safeSecDock->currentSectionTitle() == sec.name && safeSecDock->canvas()->hasData()) {
        // Mirror current dock display state until dedicated per-view extraction is triggered.
        view->canvas()->setNoDataReason(QString());
      } else {
        view->canvas()->setNoDataReason(
            QCoreApplication::translate("SeismicSectionView",
                                        "双击「工区数据」中的剖面或载入地震体以提取「%1」").arg(sec.name));
      }
    };
    hooks.jumpToIntersection = [&shell](const QString &otherId, double) {
      shell.triggerCommand(QStringLiteral("view.openSeismicSectionTab"),
                           QVariantMap{{QStringLiteral("sectionId"), otherId}});
    };
    hooks.projectTo3D = [&shell](const QString &sectionId) {
      shell.triggerCommand(QStringLiteral("view.projectSectionTo3D"),
                           QVariantMap{{QStringLiteral("sectionId"), sectionId}});
    };
    hooks.exportPresentation = [&shell](const QString &sectionId) {
      shell.triggerCommand(QStringLiteral("seismic.exportPresentation"),
                           QVariantMap{{QStringLiteral("sectionId"), sectionId}});
    };
    hooks.markAsEvidence = [&shell](const QString &sectionId, const QString &markerId) {
      shell.triggerCommand(QStringLiteral("seismic.linkMarkerAsEvidence"),
                           QVariantMap{{QStringLiteral("sectionId"), sectionId},
                                       {QStringLiteral("markerId"), markerId}});
    };
    (void)registry->registerFactory(seismic::createSeismicSectionViewFactory(controller, hooks));
  }
  wireSeismicOutlineAndInspector(mw, shell, controller, secDock, overlay);
  const QPointer<SeismicSectionMapOverlay> safeOverlayForDock(overlay);
  paleo::seismicobj::wireSeismicSectionObjectDock(
      mw, controller, secDock, panel,
      [safeOverlayForDock](const paleo::seismicobj::SeismicSectionObject &sec) {
        if (safeOverlayForDock) safeOverlayForDock->focusSectionExtent(sec);
      });

  const QPointer<QDockWidget> safeDock(dock);
  shell.bindCommand(
      QStringLiteral("view.seismicSectionObjects"),
      [safeDock](const paleo::command::CommandContext &, const QVariantMap &) {
        if (!safeDock) return;
        safeDock->show();
        safeDock->raise();
      },
      [safeDock](const paleo::command::CommandContext &) {
        paleo::command::CommandState st;
        st.enabled = !safeDock.isNull();
        if (!st.enabled) {
          st.reason = QCoreApplication::translate("PaleoMainWindow", "地震剖面对象面板不可用");
        }
        return st;
      });

  shell.addRibbonLargeAction(
      QStringLiteral("ribbonPanel.predict.compare"),
      QStringLiteral("ribbonPredictSeismicSectionObjects"),
      PaleoIcons::qgisTheme(QLatin1String("mActionAddPolyline.svg")),
      QCoreApplication::translate("PaleoMainWindow", "剖面对象"),
      QCoreApplication::translate("PaleoMainWindow",
                                  "管理地震剖面数据对象、地层属性、平面测线与点位标注联动"),
      QStringLiteral("view.seismicSectionObjects"));
}

} // namespace

SeismicFeaturePlugin::SeismicFeaturePlugin(QObject *parent) : QObject(parent) {}

SeismicFeaturePlugin::~SeismicFeaturePlugin() {
  shutdown();
}

QString SeismicFeaturePlugin::pluginId() const {
  return QStringLiteral("paleo.seismic");
}

QString SeismicFeaturePlugin::displayName() const {
  return QStringLiteral("Seismic Section & 3D Workspace");
}

QStringList SeismicFeaturePlugin::dependsOn() const {
  return {QStringLiteral("paleo.data_preview")};
}

paleo::VoidResult SeismicFeaturePlugin::initialize(paleo::host::IPaleoAppContext &app) {
  QObject *appObj = app.asQObject();
  if (!appObj) {
    return paleo::VoidResult::error(QStringLiteral("plugin.seismic.init"),
                                    QStringLiteral("Host app context QObject is null"));
  }
  m_app = &app;

  auto *controller = appObj->findChild<paleo::seismicobj::SeismicSectionObjectController *>(
      QStringLiteral("seismicSectionObjectController"));
  auto *host = static_cast<SectionObjectWiringHost *>(
      appObj->findChild<QObject *>(QStringLiteral("seismicSectionObjectWiringHost")));

  if (!controller || !host) {
    controller = new paleo::seismicobj::SeismicSectionObjectController(appObj);
    controller->setObjectName(QStringLiteral("seismicSectionObjectController"));
    app.registerService(
        QString::fromLatin1(paleo::host::ServiceIds::kSeismicSectionObjectController),
        controller);

    ::metadata::SeismicSectionObjectStore store;
    host = new SectionObjectWiringHost(std::move(store), controller, appObj);
    host->setObjectName(QStringLiteral("seismicSectionObjectWiringHost"));

    const QPointer<SectionObjectWiringHost> safeHost(host);
    m_projectOpenedHandle = app.registerProjectOpenedHook([&app, safeHost](const QString &qgzPath) {
      if (safeHost) bindToProject(app, safeHost.data(), qgzPath);
    });
    m_projectClosingHandle = app.registerProjectClosingHook([safeHost] {
      if (!safeHost) return;
      if (safeHost->controller) safeHost->controller->clear();
      safeHost->store.rebind(QString(), nullptr);
    });
    m_readOnlyHandle = app.registerReadOnlyChangedHook([safeHost](bool readOnly) {
      if (safeHost) safeHost->store.setReadOnly(readOnly);
    });

    const QString openPath = app.currentProjectPath();
    if (!openPath.isEmpty()) {
      bindToProject(app, host, openPath);
    }
  }

  m_controller = controller;
  m_hostObject = host;
  return paleo::VoidResult::ok({});
}

paleo::VoidResult SeismicFeaturePlugin::attachWindow(paleo::host::IPaleoShellHost &shell) {
  if (!m_app || !m_controller) {
    return paleo::VoidResult::error(QStringLiteral("plugin.seismic.attach"),
                                    QStringLiteral("Seismic plugin not initialized"));
  }
  attachWindowSeismicSectionObjects(*m_app, shell, m_controller.data());
  return paleo::VoidResult::ok({});
}

void SeismicFeaturePlugin::detachWindow(paleo::host::IPaleoShellHost &shell) {
  QWidget *mw = shell.mainWindowWidget();
  if (!mw) return;
  if (QDockWidget *dock = shell.findDockWidget(QStringLiteral("seismicSectionObjectsDock"))) {
    dock->close();
    dock->deleteLater();
  }
  if (auto *overlay = mw->findChild<SeismicSectionMapOverlay *>(QStringLiteral("seismicSectionMapOverlay"))) {
    overlay->deleteLater();
  }
}

void SeismicFeaturePlugin::shutdown() {
  if (m_app) {
    if (m_projectOpenedHandle > 0) {
      m_app->unregisterLifecycleHook(m_projectOpenedHandle);
      m_projectOpenedHandle = 0;
    }
    if (m_projectClosingHandle > 0) {
      m_app->unregisterLifecycleHook(m_projectClosingHandle);
      m_projectClosingHandle = 0;
    }
    if (m_readOnlyHandle > 0) {
      m_app->unregisterLifecycleHook(m_readOnlyHandle);
      m_readOnlyHandle = 0;
    }
    m_app->unregisterService(
        QString::fromLatin1(paleo::host::ServiceIds::kSeismicSectionObjectController));
    m_app = nullptr;
  }
  if (m_hostObject) {
    if (auto *host = static_cast<SectionObjectWiringHost *>(m_hostObject.data())) {
      if (host->controller) host->controller->setStore(nullptr);
    }
    m_hostObject->deleteLater();
    m_hostObject.clear();
  }
  if (m_controller) {
    m_controller->deleteLater();
    m_controller.clear();
  }
}

} // namespace paleo::app::plugins
