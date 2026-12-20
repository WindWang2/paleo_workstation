// 层：组装根
#include "seismicfeatureplugin_wiring.h"

#include "../../catalog/datacatalog.h"
#include "../../domain/seismic/seismicsectionexport.h"
#include "../../domain/seismic/sgycoordinatemapper.h"
#include "../../qgis/qgislayerservice.h"
#include "../../qgis/seismicsectiongispublisher.h"
#include "../../qgis/seismicsectionmapoverlay.h"
#include "../../services/host/ipaleoappcontext.h"
#include "../../services/workspace/viewdescriptor.h"
#include "../../ui/host/ipaleoshellhost.h"
#include "../../ui/notifications/paleonotify.h"
#include "../../ui/seismic3d/seismic3dviewpanel.h"
#include "../../ui/seismicsection/seismicsectioncanvas.h"
#include "../../ui/seismicsection/seismicsectiondockwidget.h"
#include "../../ui/seismicsection/seismicsectioninspectorwidget.h"
#include "../../ui/seismicsection/seismicsectionoutlinecontroller.h"
#include "../../ui/seismicsection/seismicsectionpresentationexport.h"
#include "../../ui/seismicsection/seismicsectionview.h"
#include "../../ui/workspace/viewoutlinehost.h"
#include "../../ui/workspace/workspaceinspectorpanel.h"
#include "../../workflow/seismicsectionobjectcontroller.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFileDialog>
#include <QPointer>
#include <QUuid>
#include <QWidget>

#include <algorithm>
#include <cmath>

namespace paleo::app::plugins::detail {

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

} // namespace paleo::app::plugins::detail
