#include "ui/seismicsection/seismicsectionobjectdialogs.h"
// 层：组装根
#include "seismicfeatureplugin_wiring.h"

#include "../../domain/fspathutils.h"
#include "../../domain/mappinghorizons.h"
#include "../../services/frameworkservice.h"
#include "../../ui/docking/shellwidgetregistry.h"
#include "../../ui/seismicsection/seismicsectioncanvas.h"
#include "../../ui/seismicsection/seismicsectiondockwidget.h"
#include "../../ui/seismicsection/seismicsectionview.h"
#include "../../ui/workspace/map2dview.h"
#include "../../domain/seismic/sgyvolume.h"
#include "../../linkage/seismicmaplink.h"
#include "../../linkage/viewlinkagehub.h"
#include "../../qgis/seismicsectionmapoverlay.h"
#include "../../services/host/ipaleoappcontext.h"
#include "../../services/workspace/viewdescriptor.h"
#include "../../ui/host/ipaleoshellhost.h"
#include "../../ui/notifications/paleonotify.h"
#include "../../ui/pages/datalist.h"
#include "../../ui/pages/datapage.h"
#include "../../ui/paleoicons.h"
#include "../../ui/seismicsection/seismicsectionobjectdialogs.h"
#include "../../workflow/sectionworkbench.h"
#include "../../workflow/seismicsectionobjectcontroller.h"
#include "../../workflow/workspace/workspacesessionservice.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <QAction>
#include <QApplication>
#include <QChildEvent>
#include <QEvent>
#include <QSet>
#include <QCoreApplication>
#include <QDialog>
#include <QMainWindow>
#include <QPointer>
#include <QStatusBar>
#include <QWidget>

namespace paleo::app::plugins::detail {

namespace {
// 记录当前安装全局 provider 的主窗（裸指针仅作身份比较，不用于解引用）。
QWidget *g_markerUnitProviderOwner = nullptr;
}

// 层位叠加变化 / 格架新版本 → 点位地层格架绑定刷新（Auto 重算，Manual 标待复核）。
QString sectionIdForCanvas(QWidget *mw, seismic::SeismicSectionCanvas *canvas,
                           paleo::seismicobj::SeismicSectionObjectController *ctl) {
  for (auto *view : paleo::docking::ShellWidgetRegistry::findAllIn<seismic::SeismicSectionView>(
           mw, QStringLiteral("seismicSectionView"))) {
    if (view && view->canvas() == canvas) return view->sectionId();
  }
  if (auto *dock = paleo::docking::ShellWidgetRegistry::findIn<seismic::SeismicSectionDockWidget>(
          mw, QStringLiteral("seismicSectionDock"))) {
    if (dock->canvas() == canvas && ctl) return ctl->activeSectionId();
  }
  return QString();
}

QVector<paleo::seismicobj::HorizonProfileSample> horizonProfilesFromCanvas(seismic::SeismicSectionCanvas *canvas) {
  QVector<paleo::seismicobj::HorizonProfileSample> out;
  for (const auto &c : canvas->horizonOverlays().curves) {
    paleo::seismicobj::HorizonProfileSample s;
    s.horizonId = c.id;
    s.name = c.name;
    for (double t : c.timesMs) s.twtMsSamples.append(t);
    out.append(std::move(s));
  }
  return out;
}

paleo::seismicobj::MarkerStratInferInput stratContextFor(QWidget *mw, seismic::SeismicSectionCanvas *canvas) {
  paleo::seismicobj::MarkerStratInferInput ctx;
  ctx.mappingHorizons = mappingHorizons();
  if (canvas) {
    ctx.schemeId = canvas->horizonOverlays().schemeId;
    ctx.revision = canvas->horizonOverlays().revision;
  }
  if (auto *fw = mw->findChild<SequenceFramework::FrameworkService *>()) {
    ctx.framework = fw->framework();
    SequenceFramework::FrameworkStore store(fw->catalog(), fw->projectDir());
    ctx.frameworkAssetId = store.assetId();
    if (fw->catalog() && !ctx.frameworkAssetId.isEmpty())
      ctx.frameworkVersionId = fw->catalog()->currentVersion(ctx.frameworkAssetId).id;
  }
  return ctx;
}

void refreshSectionMarkerStratFromCanvas(QWidget *mw, paleo::seismicobj::SeismicSectionObjectController *ctl,
                                         seismic::SeismicSectionCanvas *canvas) {
  if (!mw || !ctl || !canvas) return;
  const QString sectionId = sectionIdForCanvas(mw, canvas, ctl);
  if (sectionId.isEmpty() || !ctl->sectionById(sectionId)) return;
  const auto profiles = horizonProfilesFromCanvas(canvas);
  if (profiles.isEmpty()) {
    (void)ctl->markMarkersStratigraphyStale(sectionId);
    return;
  }
  (void)ctl->refreshMarkersStratigraphy(sectionId, profiles, stratContextFor(mw, canvas));
}

class MarkerStratCanvasWatcher final : public QObject {
public:
  MarkerStratCanvasWatcher(QWidget *mw, paleo::seismicobj::SeismicSectionObjectController *ctl)
      : QObject(mw), m_mw(mw), m_ctl(ctl) {}

  void watchTree(QObject *obj) {
    if (!obj || obj == this || m_watched.contains(obj)) return;
    m_watched.insert(obj);
    obj->installEventFilter(this);
    QObject::connect(obj, &QObject::destroyed, this, [this](QObject *dead) {
      m_watched.remove(dead);
    });
    if (auto *canvas = qobject_cast<seismic::SeismicSectionCanvas *>(obj)) hookCanvas(canvas);
    for (auto *child : obj->children()) watchTree(child);
  }

protected:
  bool eventFilter(QObject *obj, QEvent *event) override {
    if (event->type() == QEvent::ChildAdded) {
      if (auto *child = static_cast<QChildEvent *>(event)->child()) watchTree(child);
    }
    return QObject::eventFilter(obj, event);
  }

private:
  void hookCanvas(seismic::SeismicSectionCanvas *canvas) {
    QObject::connect(canvas, &seismic::SeismicSectionCanvas::horizonOverlaysChanged, this, [this, canvas] {
      if (m_mw && m_ctl) refreshSectionMarkerStratFromCanvas(m_mw, m_ctl, canvas);
    });
  }
  QPointer<QWidget> m_mw;
  QPointer<paleo::seismicobj::SeismicSectionObjectController> m_ctl;
  QSet<QObject *> m_watched;
};

void wireMarkerStratigraphyAutoRefresh(QWidget *mw,
                                       paleo::seismicobj::SeismicSectionObjectController *controller) {
  if (!mw || !controller) return;
  const QPointer<QWidget> safeMw(mw);
  g_markerUnitProviderOwner = mw;
  paleo::seismicobj::SectionPointMarkerEditDialog::setFrameworkUnitChoiceProvider([safeMw] {
    std::vector<std::pair<QString, QString>> out;
    if (!safeMw) return out;
    // 另一主窗的对话框不返回本窗格架单位（静态 provider 的跨窗串台防线）。
    if (QWidget *active = QApplication::activeWindow();
        active && active != safeMw && !safeMw->isAncestorOf(active))
      return out;
    if (auto *fw = safeMw->findChild<SequenceFramework::FrameworkService *>()) {
      const auto f = fw->framework();
      for (const auto &u : SequenceFramework::leavesOf(f)) out.emplace_back(u.id, SequenceFramework::unitPath(f, u.id));
    }
    return out;
  });
  // 主窗销毁时清理全局 provider（仅当它仍属于本窗，避免误清后附着的新窗）。
  QObject::connect(mw, &QObject::destroyed, [mw] {
    if (g_markerUnitProviderOwner == mw) {
      g_markerUnitProviderOwner = nullptr;
      paleo::seismicobj::SectionPointMarkerEditDialog::setFrameworkUnitChoiceProvider({});
    }
  });
  auto *watcher = new MarkerStratCanvasWatcher(mw, controller);
  watcher->watchTree(mw);
  const QPointer<paleo::seismicobj::SeismicSectionObjectController> safeCtl(controller);
  // 已打开的剖面：登记当前层位曲线，供点位移动后自动重算。
  for (auto *view : paleo::docking::ShellWidgetRegistry::findAllIn<seismic::SeismicSectionView>(
           mw, QStringLiteral("seismicSectionView"))) {
    if (!view || !view->canvas() || view->sectionId().isEmpty()) continue;
    const auto profiles = horizonProfilesFromCanvas(view->canvas());
    controller->setMarkerStratigraphySource(view->sectionId(), profiles, stratContextFor(mw, view->canvas()));
  }
  if (auto *fw = mw->findChild<SequenceFramework::FrameworkService *>()) {
    QObject::connect(fw, &SequenceFramework::FrameworkService::frameworkChanged, mw, [mw, safeCtl] {
      if (!safeCtl) return;
      for (const auto &sec : safeCtl->collection().sections) {
        seismic::SeismicSectionCanvas *canvas = nullptr;
        for (auto *view : paleo::docking::ShellWidgetRegistry::findAllIn<seismic::SeismicSectionView>(
                 mw, QStringLiteral("seismicSectionView"))) {
          if (view && view->sectionId() == sec.id && view->canvas()) {
            canvas = view->canvas();
            break;
          }
        }
        if (!canvas && safeCtl->activeSectionId() == sec.id) {
          if (auto *dock = paleo::docking::ShellWidgetRegistry::findIn<seismic::SeismicSectionDockWidget>(
                  mw, QStringLiteral("seismicSectionDock")))
            canvas = dock->canvas();
        }
        if (!canvas || canvas->horizonOverlays().curves.empty()) {
          (void)safeCtl->markMarkersStratigraphyStale(sec.id);
          continue;
        }
        (void)safeCtl->refreshMarkersStratigraphy(sec.id, horizonProfilesFromCanvas(canvas), stratContextFor(mw, canvas));
      }
    });
  }
}

// 数据列表树中剖面点位叶子的选中/双击/右键信号 → 控制器（从 wireDataListSeismicSections 拆出，函数预算 ≤200 行）。
void wireDataListSeismicSectionMarkers(
    QWidget *mw,
    paleo::host::IPaleoShellHost &shell,
    DataListPanel *dataList,
    paleo::seismicobj::SeismicSectionObjectController *controller) {
  if (!mw || !dataList || !controller) return;
  const QPointer<paleo::seismicobj::SeismicSectionObjectController> safeCtl(controller);
  QObject::connect(dataList, &DataListPanel::seismicSectionMarkerSelected, controller,
                   [safeCtl](const QString &sectionId, const QString &markerId) {
                     if (safeCtl) safeCtl->selectMarker(sectionId, markerId);
                   });
  QObject::connect(dataList, &DataListPanel::seismicSectionMarkerActivated, controller,
                   [safeCtl](const QString &sectionId, const QString &markerId) {
                     if (safeCtl) safeCtl->locateMarker(sectionId, markerId);
                   });
  QObject::connect(dataList, &DataListPanel::seismicSectionMarkerLocateRequested, controller,
                   [safeCtl](const QString &sectionId, const QString &markerId) {
                     if (safeCtl) safeCtl->locateMarker(sectionId, markerId);
                   });
  QObject::connect(dataList, &DataListPanel::seismicSectionMarkerRenameRequested, mw,
                   [mw, safeCtl](const QString &sectionId, const QString &markerId, const QString &newName) {
                     if (!safeCtl) return;
                     const auto *sec = safeCtl->sectionById(sectionId);
                     if (!sec) return;
                     const auto *mk = sec->findMarker(markerId);
                     if (!mk) return;
                     auto next = *mk;
                     next.name = newName;
                     if (const auto res = safeCtl->updateMarker(sectionId, next); !res) {
                       PaleoNotify::warning(mw, QCoreApplication::translate("PaleoMainWindow", "重命名点位失败"),
                                            res.message());
                     }
                   });
  QObject::connect(dataList, &DataListPanel::seismicSectionMarkerEditRequested, mw,
                   [mw, safeCtl](const QString &sectionId, const QString &markerId) {
                     if (!safeCtl) return;
                     const auto *sec = safeCtl->sectionById(sectionId);
                     if (!sec) return;
                     const auto *mk = sec->findMarker(markerId);
                     if (!mk) return;
                     QStringList strata;
                     for (const auto &s : sec->strata) strata << s.name;
                     paleo::seismicobj::SectionPointMarkerEditDialog dlg(*mk, strata, mw);
                     if (dlg.exec() != QDialog::Accepted) return;
                     if (const auto res = safeCtl->updateMarkerFromSection(sectionId, dlg.result()); !res) {
                       PaleoNotify::warning(mw, QCoreApplication::translate("PaleoMainWindow", "编辑点位失败"),
                                            res.message());
                     }
                   });
  QObject::connect(dataList, &DataListPanel::seismicSectionMarkerToggleVisibleRequested, mw,
                   [mw, safeCtl](const QString &sectionId, const QString &markerId, bool visible) {
                     if (!safeCtl) return;
                     const auto *sec = safeCtl->sectionById(sectionId);
                     if (!sec) return;
                     const auto *mk = sec->findMarker(markerId);
                     if (!mk) return;
                     auto next = *mk;
                     next.visible = visible;
                     if (const auto res = safeCtl->updateMarker(sectionId, next); !res) {
                       PaleoNotify::warning(mw, QCoreApplication::translate("PaleoMainWindow", "更新点位显隐失败"),
                                            res.message());
                     }
                   });
  QObject::connect(dataList, &DataListPanel::seismicSectionMarkerReinferStratRequested, mw,
                   [mw, safeCtl](const QString &sectionId, const QString &markerId) {
                     if (!safeCtl) return;
                     const auto *sec = safeCtl->sectionById(sectionId);
                     const auto *mk = sec ? sec->findMarker(markerId) : nullptr;
                     if (!mk) return;
                     seismic::SeismicSectionCanvas *canvas = nullptr;
                     for (auto *view : paleo::docking::ShellWidgetRegistry::findAllIn<seismic::SeismicSectionView>(
                              mw, QStringLiteral("seismicSectionView"))) {
                       if (view && view->sectionId() == sectionId && view->canvas()) {
                         canvas = view->canvas();
                         break;
                       }
                     }
                     if (!canvas && safeCtl->activeSectionId() == sectionId) {
                       if (auto *dock = paleo::docking::ShellWidgetRegistry::findIn<seismic::SeismicSectionDockWidget>(
                               mw, QStringLiteral("seismicSectionDock"))) {
                         canvas = dock->canvas();
                       }
                     }
                     if (!canvas || canvas->horizonOverlays().curves.empty()) {
                       PaleoNotify::information(
                           mw,
                           QCoreApplication::translate("PaleoMainWindow", "重新推断地层位置"),
                           QCoreApplication::translate(
                               "PaleoMainWindow",
                               "请打开该剖面并叠加工程地震层位后，再重新推断点位地层位置。"));
                       return;
                     }
                     const int traceCount = std::max(1, sec->profile.traceCount);
                     const int col = std::clamp(
                         int(std::lround(mk->traceFrac * double(std::max(1, traceCount - 1)))), 0,
                         traceCount - 1);
                     QVector<paleo::seismicobj::MarkerHorizonColumnSample> column;
                     for (const auto &c : canvas->horizonOverlays().curves) {
                       paleo::seismicobj::MarkerHorizonColumnSample sample;
                       sample.horizonName = c.name.isEmpty() ? c.id : c.name;
                       if (col >= 0 && col < static_cast<int>(c.timesMs.size()))
                         sample.twtMs = c.timesMs[static_cast<size_t>(col)];
                       column.push_back(sample);
                     }
                     paleo::seismicobj::MarkerStratInferInput ctx;
                     ctx.mappingHorizons = mappingHorizons();
                     ctx.schemeId = canvas->horizonOverlays().schemeId;
                     ctx.revision = canvas->horizonOverlays().revision;
                     if (auto *fw = mw->findChild<SequenceFramework::FrameworkService *>()) {
                       ctx.framework = fw->framework();
                       SequenceFramework::FrameworkStore store(fw->catalog(), fw->projectDir());
                       ctx.frameworkAssetId = store.assetId();
                       if (fw->catalog() && !ctx.frameworkAssetId.isEmpty())
                         ctx.frameworkVersionId = fw->catalog()->currentVersion(ctx.frameworkAssetId).id;
                     }
                     safeCtl->setMarkerStratigraphySource(sectionId, horizonProfilesFromCanvas(canvas), ctx);
                     const auto res = safeCtl->rebindMarkerStratigraphy(sectionId, markerId, column, ctx);
                     if (!res) {
                       PaleoNotify::warning(mw,
                                            QCoreApplication::translate("PaleoMainWindow", "重新推断地层位置"),
                                            res.message());
                     }
                   });
  QObject::connect(dataList, &DataListPanel::seismicSectionMarkerLinkEvidenceRequested, mw,
                   [&shell](const QString &sectionId, const QString &markerId) {
                     shell.triggerCommand(QStringLiteral("seismic.linkMarkerAsEvidence"),
                                          QVariantMap{{QStringLiteral("sectionId"), sectionId},
                                                      {QStringLiteral("markerId"), markerId}});
                   });
  QObject::connect(dataList, &DataListPanel::seismicSectionMarkerDeleteRequested, mw,
                   [mw, safeCtl](const QString &sectionId, const QString &markerId) {
                     if (!safeCtl) return;
                     if (const auto res = safeCtl->removeMarker(sectionId, markerId); !res) {
                       PaleoNotify::warning(mw, QCoreApplication::translate("PaleoMainWindow", "删除点位失败"),
                                            res.message());
                     }
                   });
}


void wireDataListSeismicSections(
    QWidget *mw,
    paleo::host::IPaleoShellHost &shell,
    paleo::seismicobj::SeismicSectionObjectController *controller,
    SeismicSectionMapOverlay *overlay) {
  if (!mw || !controller) return;
  DataListPanel *dataList = paleo::docking::ShellWidgetRegistry::findIn<DataListPanel>(
      mw, QStringLiteral("dataListPanel"));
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
                   [mw, &shell, safeCtl, safeOverlay](const QString &sectionId) {
                     if (!safeCtl) return;
                     safeCtl->setActiveSection(sectionId);
                     shell.triggerCommand(QStringLiteral("view.openSeismicSectionTab"),
                                          QVariantMap{{QStringLiteral("sectionId"), sectionId}});
                     const auto *sec = safeCtl->sectionById(sectionId);
                     if (!sec || !sec->planar.isValid()) return;
                     auto targetCh = paleo::workspace::LinkageChannel::A;
                     if (auto *hub = shell.linkageHub()) {
                       const auto ch = hub->viewChannel(QStringLiteral("surface.compose"));
                       if (ch != paleo::workspace::LinkageChannel::None) targetCh = ch;
                     }
                     double minX = std::numeric_limits<double>::infinity();
                     double minY = std::numeric_limits<double>::infinity();
                     double maxX = -std::numeric_limits<double>::infinity();
                     double maxY = -std::numeric_limits<double>::infinity();
                     for (const auto &pt : sec->planar.polyline) {
                       if (!std::isfinite(pt.first) || !std::isfinite(pt.second)) continue;
                       minX = std::min(minX, pt.first);
                       minY = std::min(minY, pt.second);
                       maxX = std::max(maxX, pt.first);
                       maxY = std::max(maxY, pt.second);
                     }
                     bool handledByMap2D = false;
                     if (mw && std::isfinite(minX) && std::isfinite(maxX)) {
                       for (Map2DView *mv : mw->findChildren<Map2DView *>()) {
                         if (mv && mv->isVisible() && mv->linkageChannel() == targetCh) {
                           (void)mv->ensureExtentVisible(minX, minY, maxX, maxY, sec->planar.crs);
                           handledByMap2D = true;
                         }
                       }
                     }
                     if (!handledByMap2D && safeOverlay) {
                       (void)safeOverlay->ensureSectionVisible(*sec);
                     }
                   });
  QObject::connect(dataList, &DataListPanel::seismicSectionOpenModeRequested, mw,
                   [&shell, mw, safeCtl](const QString &sectionId, const QString &mode) {
                     if (!safeCtl) return;
                     safeCtl->setActiveSection(sectionId);
                     if (mode == QLatin1String("3d")) {
                       shell.triggerCommand(QStringLiteral("view.projectSectionTo3D"),
                                            QVariantMap{{QStringLiteral("sectionId"), sectionId}});
                       return;
                     }
                     if (mode == QLatin1String("tab_strata")) {
                       shell.triggerCommand(QStringLiteral("view.openSeismicSectionTab"),
                                            QVariantMap{{QStringLiteral("sectionId"), sectionId}});
                       if (mw) {
                         for (auto *sv : mw->findChildren<seismic::SeismicSectionView *>()) {
                           if (sv && sv->sectionId() == sectionId && sv->canvas()) {
                             sv->canvas()->setHorizonOverlaysVisible(true);
                             sv->canvas()->setShowFormationTops(true);
                             sv->canvas()->update();
                           }
                         }
                       }
                       return;
                     }
                     if (mode == QLatin1String("tab")) {
                       shell.triggerCommand(QStringLiteral("view.openSeismicSectionTab"),
                                            QVariantMap{{QStringLiteral("sectionId"), sectionId}});
                       return;
                     }
                     if (mode == QLatin1String("split")) {
                       shell.triggerCommand(QStringLiteral("view.openSeismicSectionSplit"),
                                            QVariantMap{{QStringLiteral("sectionId"), sectionId}});
                       return;
                     }
                     shell.triggerCommand(QStringLiteral("view.openSeismicSectionTab"),
                                          QVariantMap{{QStringLiteral("sectionId"), sectionId}});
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
  wireDataListSeismicSectionMarkers(mw, shell, dataList, controller);
  wireMarkerStratigraphyAutoRefresh(mw, controller);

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

  QObject::connect(overlay, &SeismicSectionMapOverlay::sectionDrawActiveChanged, mw,
                   [safeMainWin](bool active) {
                     if (!safeMainWin) return;
                     if (auto *cornerBtn = safeMainWin->findChild<QToolButton *>(QStringLiteral("mainMapDrawSectionBtn"))) {
                       const QSignalBlocker block(cornerBtn);
                       cornerBtn->setChecked(active);
                       cornerBtn->setText(active
                                              ? QCoreApplication::translate("PaleoMainWindow", "结束绘制")
                                              : QCoreApplication::translate("PaleoMainWindow", "绘制剖面"));
                       if (auto *corner = safeMainWin->findChild<QWidget *>(QStringLiteral("mainMapCornerActions"))) {
                         corner->adjustSize();
                         if (QWidget *host = corner->parentWidget())
                           corner->move(qMax(8, host->width() - corner->width() - 8), 8);
                       }
                     }
                     if (auto *tbBtn = safeMainWin->findChild<QToolButton *>(QStringLiteral("workbenchDrawSectionBtn"))) {
                       const QSignalBlocker block(tbBtn);
                       tbBtn->setChecked(active);
                     }
                   });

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
                   [mw, &app, &shell, safeCtl](const paleo::seismicobj::SectionPlanarGeometry &planar,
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
                     safeCtl->setActiveSection(res.value());
                     if (dlg.openInSplitView()) {
                       shell.triggerCommand(QStringLiteral("view.openSeismicSectionSplit"),
                                            QVariantMap{{QStringLiteral("sectionId"), res.value()}});
                     } else {
                       shell.triggerCommand(QStringLiteral("view.openSeismicSectionTab"),
                                            QVariantMap{{QStringLiteral("sectionId"), res.value()}});
                     }
                   });

  shell.bindCommand(
      QStringLiteral("map.drawSeismicSection"),
      [mw, &app, &shell, safeOverlay](const paleo::command::CommandContext &, const QVariantMap &) {
        if (!safeOverlay) return;
        if (safeOverlay->isDrawingSection()) {
          safeOverlay->cancelSectionLineDraw();
          return;
        }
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
}

} // namespace paleo::app::plugins::detail
