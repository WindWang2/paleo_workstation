// 层：组装根
#include "mappingfeatureplugin.h"

#include "../../domain/workspace/viewlinkageevent.h"
#include "../../linkage/selectioncontext.h"
#include "../../linkage/viewlinkagehub.h"
#include "../../qgis/qgiscanvascontroller.h"
#include "../../qgis/qgiseditingservice.h"
#include "../../qgis/qgislayerservice.h"
#include "../../qgis/qgistopologyguard.h"
#include "../../qgis/sourcesinkbridge.h"
#include "../../services/host/ipaleoappcontext.h"
#include "../../services/workspace/viewdescriptor.h"
#include "../../ui/docking/shellwidgetregistry.h"
#include "../../ui/host/ipaleoshellhost.h"
#include "../../ui/pages/datalist.h"
#include "../../ui/edittools/editingtoolbar.h"
#include "../../ui/sourcesinkdrawcontroller.h"
#include "../../ui/sourcesinkinspectorwidget.h"
#include "../../ui/workspace/workspaceinspectorpanel.h"
#include "../../workflow/mappingworkbench.h"
#include "../../workflow/seismicsectionobjectcontroller.h"
#include "../../workflow/sourcesinkworkflow.h"

#include <QCoreApplication>
#include <QMainWindow>
#include <QMetaMethod>
#include <QMetaObject>
#include <QStatusBar>
#include <QWidget>
#include <cmath>
#include <limits>

// File scope is required by moc. Each window gets its own receiver, owned by the controller.
class PaleoMappingLayerTreeRelay final : public QObject {
  Q_OBJECT
public:
  PaleoMappingLayerTreeRelay(SourceSink::SourceSinkDrawController *ctl, QWidget *mw,
                             paleo::host::IPaleoShellHost &shell)
      : QObject(ctl), m_ctl(ctl), m_window(mw), m_shell(&shell) {}

public slots:
  void onLayerRequested(const QString &kind) {
    const auto safeCtl = m_ctl;
    const auto mwPtr = m_window;
    auto *shellPtr = m_shell;
    if (!safeCtl) return;
    shellPtr->showPage(QStringLiteral("compose"));
    (void)safeCtl->createOrOpenLayersFromTree(mwPtr.data(), kind);
  }

private:
  QPointer<SourceSink::SourceSinkDrawController> m_ctl;
  QPointer<QWidget> m_window;
  paleo::host::IPaleoShellHost *m_shell;
};

namespace paleo::app::plugins {

namespace {

QVector<SourceSink::SeismicMarkerSeed> collectSeismicMarkerSeeds(
    const paleo::seismicobj::SeismicSectionObjectController *ctl )
{
  QVector<SourceSink::SeismicMarkerSeed> out;
  if ( !ctl )
    return out;
  for ( const auto &sec : ctl->collection().sections )
  {
    const QString secTitle = sec.lineCode.isEmpty()
                                 ? sec.name
                                 : QStringLiteral( "%1 (%2)" ).arg( sec.name, sec.lineCode );
    for ( const auto &mk : sec.markers )
    {
      double mx = mk.mapX;
      double my = mk.mapY;
      if ( !( std::isfinite( mx ) && std::isfinite( my ) ) && sec.planar.isValid() )
        (void)sec.planar.pointAtFraction( mk.traceFrac, &mx, &my );
      SourceSink::SeismicMarkerSeed seed;
      seed.sectionId = sec.id;
      seed.sectionTitle = secTitle;
      seed.markerId = mk.id;
      seed.markerLabel = mk.name;
      seed.category = mk.category;
      seed.mapPoint = ( std::isfinite( mx ) && std::isfinite( my ) )
                            ? QPointF( mx, my )
                            : QPointF( std::numeric_limits<double>::quiet_NaN(),
                                       std::numeric_limits<double>::quiet_NaN() );
      seed.crsWkt = sec.planar.crs;
      seed.twtMs = mk.twtMs;
      seed.depthM = mk.depthM;
      seed.horizonName = mk.stratumName;
      seed.unitId = mk.strat.unitId;
      seed.unitPath = mk.strat.unitPath;
      out.append( std::move( seed ) );
    }
  }
  return out;
}

void exportSourceSinkVectorWithParams(SourceSink::SourceSinkDrawController *ctl, QWidget *mw,
                                      const QVariantMap &params)
{
  const QString destPath = params.value(QStringLiteral("path")).toString();
  if (destPath.isEmpty()) {
    ctl->promptExportVector(mw);
    return;
  }
  const QString fmt = params.value(QStringLiteral("format"), QStringLiteral("gpkg")).toString();
  const auto res = ctl->exportVector(destPath, fmt);
  const QString notice =
      res ? QCoreApplication::translate("SourceSink::SourceSinkDrawController",
                                        "已导出源汇矢量：%1")
                .arg(res.value().join(QStringLiteral(", ")))
          : res.message();
  if (!notice.isEmpty()) {
    if (auto *mainWin = qobject_cast<QMainWindow *>(mw)) {
      if (mainWin->statusBar()) mainWin->statusBar()->showMessage(notice, 8000);
    }
  }
}

void wireSeismicOriginLinkage(
    paleo::host::IPaleoAppContext *app,
    paleo::host::IPaleoShellHost &shell,
    SourceSink::SourceSinkDrawController *sourceSinkCtl )
{
  if ( !app || !sourceSinkCtl )
    return;
  auto *seismicCtl = app->findService<paleo::seismicobj::SeismicSectionObjectController>(
      QString::fromLatin1( paleo::host::ServiceIds::kSeismicSectionObjectController ) );
  const auto safeSeismicCtl = QPointer<paleo::seismicobj::SeismicSectionObjectController>( seismicCtl );
  sourceSinkCtl->setSeismicMarkerProvider( [safeSeismicCtl]() {
    return collectSeismicMarkerSeeds( safeSeismicCtl.data() );
  } );
  if ( seismicCtl )
  {
    QObject::connect( seismicCtl, &paleo::seismicobj::SeismicSectionObjectController::sectionUpdated,
                      sourceSinkCtl, [sourceSinkCtl]( const QString & ) {
                        (void)sourceSinkCtl->refreshOriginStaleStates();
                      } );
    QObject::connect( seismicCtl, &paleo::seismicobj::SeismicSectionObjectController::collectionChanged,
                      sourceSinkCtl, [sourceSinkCtl]() {
                        (void)sourceSinkCtl->refreshOriginStaleStates();
                      } );
  }
  sourceSinkCtl->setOriginJumpHandler(
      [safeSeismicCtl, shellPtr = &shell]( const QString &sectionId, const QString &markerId,
                                           const QPointF &localPoint, double twtMs ) {
        shellPtr->triggerCommand( QStringLiteral( "view.openSeismicSectionTab" ),
                                  QVariantMap{ { QStringLiteral( "sectionId" ), sectionId } } );
        double traceFrac = -1.0;
        double worldX = localPoint.x();
        double worldY = localPoint.y();
        double useTwt = twtMs;
        if ( safeSeismicCtl )
        {
          if ( const auto *sec = safeSeismicCtl->sectionById( sectionId ) )
          {
            if ( const auto *mk = sec->findMarker( markerId ) )
            {
              traceFrac = mk->traceFrac;
              if ( std::isfinite( mk->mapX ) && std::isfinite( mk->mapY ) )
              {
                worldX = mk->mapX;
                worldY = mk->mapY;
              }
              if ( std::isfinite( mk->twtMs ) ) useTwt = mk->twtMs;
            }
          }
          safeSeismicCtl->locateMarker( sectionId, markerId );
        }
        if ( auto *hub = shellPtr->linkageHub() )
        {
          auto ch = hub->viewChannel( QStringLiteral( "surface.compose" ) );
          if ( ch == paleo::workspace::LinkageChannel::None )
            ch = paleo::workspace::LinkageChannel::A;
          paleo::workspace::ViewLinkageEvent ev;
          ev.kind = paleo::workspace::LinkageEventKind::LocationFocus;
          ev.channel = ch;
          ev.originViewId = QStringLiteral( "sourcesink.origin_jump" );
          ev.sectionId = sectionId;
          ev.markerId = markerId;
          ev.traceFraction = traceFrac;
          if ( std::isfinite( useTwt ) )
          {
            ev.twtMs = useTwt;
            ev.hasTwtMs = true;
          }
          ev.worldX = worldX;
          ev.worldY = worldY;
          hub->publish( ev );
        }
      } );
}

int attachSourceSinkInspector(
    paleo::host::IPaleoAppContext *app,
    paleo::host::IPaleoShellHost &shell,
    QWidget *mw,
    SourceSink::SourceSinkDrawController *sourceSinkCtl )
{
  if ( !app || !mw || !sourceSinkCtl )
    return 0;
  auto *inspector = paleo::docking::ShellWidgetRegistry::findIn<WorkspaceInspectorPanel>(
      mw, QStringLiteral("workspaceInspectorPanel"));
  if ( !inspector )
    return 0;
  auto *ssInsp = new SourceSink::SourceSinkInspectorWidget( sourceSinkCtl, inspector );
  QgisTopologyGuard *guard = app->asQObject() ? app->asQObject()->findChild<QgisTopologyGuard *>() : nullptr;
  if ( !guard )
    guard = mw->findChild<QgisTopologyGuard *>();
  ssInsp->setTopologyGuard( guard );
  ssInsp->setReadOnly( shell.isProjectReadOnly() );
  const QPointer<SourceSink::SourceSinkInspectorWidget> safeInsp( ssInsp );
  const int roHandle = shell.registerReadOnlyHook( [safeInsp]( bool ro ) {
    if ( safeInsp ) safeInsp->setReadOnly( ro );
  } );
  inspector->registerViewExtensionWidget(
      QString::fromLatin1( paleo::workspace::ViewTypeIds::kMap2D ), ssInsp );
  QObject::connect( ssInsp, &SourceSink::SourceSinkInspectorWidget::locateMapPointRequested,
                    ssInsp, [app]( double x, double y ) {
                      if ( auto *ctl = app->findService<QgisCanvasController>(
                               QString::fromLatin1( paleo::host::ServiceIds::kQgisCanvasController ) ) )
                        ctl->zoomToPoint( x, y );
                    } );
  return roHandle;
}

} // namespace

MappingFeaturePlugin::MappingFeaturePlugin(QObject *parent) : QObject(parent) {}

QString MappingFeaturePlugin::pluginId() const {
  return QStringLiteral("paleo.mapping");
}

QString MappingFeaturePlugin::displayName() const {
  return QStringLiteral("Mapping & Layout Workspace");
}

QStringList MappingFeaturePlugin::dependsOn() const {
  return {QStringLiteral("paleo.data_preview"),
          QStringLiteral("paleo.stratigraphy"),
          QStringLiteral("paleo.seismic")};
}

paleo::host::PluginShellDeclaration MappingFeaturePlugin::shellDeclaration() const {
  paleo::host::PluginShellDeclaration decl;
  decl.modules.append({QStringLiteral("predict"), "单井", QStringLiteral("analytics"),
                       QStringLiteral("view.stage.predict"), 30});
  decl.modules.append({QStringLiteral("compose"), "编图", QStringLiteral("map"),
                       QStringLiteral("view.stage.compose"), 50});
  return decl;
}

paleo::VoidResult MappingFeaturePlugin::initialize(paleo::host::IPaleoAppContext &app) {
  m_app = &app;
  (void)app.findService<MappingWorkbench>(
      QString::fromLatin1(paleo::host::ServiceIds::kMappingWorkbench));
  if (!m_sourceSinkWf) {
    m_sourceSinkWf = new SourceSink::SourceSinkWorkflow(this);
  }
  return paleo::VoidResult::ok({});
}

namespace {
void wireSourceSinkEditingAndTree(QWidget *mw, paleo::host::IPaleoShellHost &shell,
                                  SourceSink::SourceSinkDrawController *ctl,
                                  QList<QMetaObject::Connection> &conns) {
  if (!mw || !ctl) return;
  const QPointer<SourceSink::SourceSinkDrawController> safeCtl(ctl);
  const QPointer<QWidget> mwPtr(mw);
  if (auto *editTb = mw->findChild<PaleoEditingToolbar *>(QStringLiteral("editingToolbar"))) {
    const QPointer<PaleoEditingToolbar> safeTb(editTb);
    ctl->setManagedEditStarter([safeTb](const QString &layerId) {
      return safeTb ? safeTb->startEditingLayerById(layerId) : false;
    });
    ctl->setLayerSelector([safeTb](const QString &paleoKey) {
      if (safeTb) (void)safeTb->selectLayerByPaleoKey(paleoKey);
    });
    editTb->setCustomAddPointHandler([safeCtl](const QString &paleoLayerId) {
      if (!safeCtl || !paleoLayerId.startsWith(QLatin1String("source_sink.")) ||
          !paleoLayerId.endsWith(QLatin1String(".sources")))
        return false;
      return safeCtl->startDrawSource().hasValue();
    });
    conns.append(QObject::connect(editTb, &PaleoEditingToolbar::editingStopped, ctl,
        [safeCtl](const QString &layerId, bool) {
          if (!safeCtl) return;
          auto *wf = safeCtl->workflow();
          auto *sess = wf ? wf->nativeSession() : nullptr;
          if (!sess || !sess->isAttached()) return;
          if (layerId == sess->sourcesLayerId() || layerId == sess->sinksLayerId())
            safeCtl->stopDrawing();
        }));
  }
  // The layer tree belongs to the host shell, which runtime plugins cannot link against.
  for (auto *ltp : mw->findChildren<QWidget *>()) {
    if (!ltp || !ltp->inherits("LayerTreePanel")) continue;
    const QMetaObject *meta = ltp->metaObject();
    const int index = meta->indexOfSignal("newSourceSinkLayerRequested(QString)");
    if (index >= 0) {
      auto *relay = new PaleoMappingLayerTreeRelay(ctl, mw, shell);
      const QMetaObject &relayMeta = PaleoMappingLayerTreeRelay::staticMetaObject;
      const auto connection = QObject::connect(
          ltp, meta->method(index), relay,
          relayMeta.method(relayMeta.indexOfSlot("onLayerRequested(QString)")));
      if (connection) {
        conns.append(connection);
      } else {
        delete relay;
      }
    }
    break;
  }
}
} // namespace

paleo::VoidResult MappingFeaturePlugin::attachWindow(paleo::host::IPaleoShellHost &shell) {
  if (!m_app || !m_sourceSinkWf) {
    return paleo::VoidResult::error(QStringLiteral("plugin.mapping.attach"),
                                    QStringLiteral("Mapping plugin not initialized"));
  }
  QWidget *mw = shell.mainWindowWidget();
  if (!mw) {
    return paleo::VoidResult::ok({});
  }
  if (!m_sourceSinkCtl) {
    m_sourceSinkCtl = new SourceSink::SourceSinkDrawController(m_sourceSinkWf.data(), this);
  }

  const auto rebind = [this]() {
    if (!m_app || !m_sourceSinkCtl) return;
    auto *canvasCtl = m_app->findService<QgisCanvasController>(
        QString::fromLatin1(paleo::host::ServiceIds::kQgisCanvasController));
    auto *layerSvc = m_app->findService<QgisLayerService>(
        QString::fromLatin1(paleo::host::ServiceIds::kQgisLayerService));
    auto *editSvc = m_app->findService<QgisEditingService>(
        QString::fromLatin1(paleo::host::ServiceIds::kQgisEditingService));
    m_sourceSinkCtl->bindProject(m_app->catalog(), m_app->currentProjectDir(), canvasCtl, layerSvc, editSvc);
    m_sourceSinkCtl->setReadOnly(m_app->isProjectReadOnly());
  };
  rebind();

  if (m_projectOpenedHandle == 0) {
    m_projectOpenedHandle = m_app->registerProjectOpenedHook([rebind](const QString &) {
      rebind();
    });
  }
  if (m_readOnlyHandle == 0) {
    m_readOnlyHandle = m_app->registerReadOnlyChangedHook([this](bool ro) {
      if (m_sourceSinkCtl) m_sourceSinkCtl->setReadOnly(ro);
    });
  }
  if (m_shellReadOnlyHandle == 0) {
    m_shellReadOnlyHandle = shell.registerReadOnlyHook([this](bool ro) {
      if (m_sourceSinkCtl) m_sourceSinkCtl->setReadOnly(ro);
    });
  }
  if (m_shellProjectResetHandle == 0) {
    m_shellProjectResetHandle = shell.registerProjectResetHook([this]() {
      if (m_sourceSinkCtl) m_sourceSinkCtl->stopDrawing();
    });
  }

  if (auto *selCtx = m_app->findService<SelectionContext>(
          QString::fromLatin1(paleo::host::ServiceIds::kSelectionContext))) {
    const QPointer<SelectionContext> safeSel(selCtx);
    m_sourceSinkCtl->setStratigraphicUnitProvider([safeSel]() {
      return safeSel ? safeSel->activeUnit() : paleo::strat::UnitSelection{};
    });
    connect(selCtx, &SelectionContext::activeUnitChanged,
            m_sourceSinkCtl.data(), &SourceSink::SourceSinkDrawController::onActiveStratigraphicUnitChanged);
  }

  m_sourceSinkCtl->setFrameworkUnitProvider([mwPtr = QPointer<QWidget>(mw)]() {
    if (!mwPtr) return QString();
    const auto widgets = mwPtr->findChildren<QWidget *>();
    for (QWidget *w : widgets) {
      if (w && w->inherits("SequenceFrameworkPanel")) {
        QString unitId;
        if (QMetaObject::invokeMethod(w, "currentUnitId", Qt::DirectConnection,
                                      Q_RETURN_ARG(QString, unitId))) {
          return unitId;
        }
      }
    }
    return QString();
  });

  if (auto *mainWin = qobject_cast<QMainWindow *>(mw)) {
    m_windowConnections.append(connect(m_sourceSinkCtl.data(), &SourceSink::SourceSinkDrawController::statusMessage,
            mainWin, [mainWin](const QString &msg) {
              if (mainWin->statusBar()) mainWin->statusBar()->showMessage(msg, 8000);
            }));
  }

  const auto mwPtr = QPointer<QWidget>(mw);
  wireSeismicOriginLinkage(m_app, shell, m_sourceSinkCtl.data());
  m_sourceSinkInspectorReadOnlyHandle = attachSourceSinkInspector(m_app, shell, mw, m_sourceSinkCtl.data());

  wireSourceSinkEditingAndTree(mw, shell, m_sourceSinkCtl.data(), m_windowConnections);

  shell.bindCommand(QStringLiteral("compose.sourcesink.new"),
                    [this, mwPtr, shellPtr = &shell](const paleo::command::CommandContext &, const QVariantMap &args) {
                      if (!m_sourceSinkCtl) return;
                      const QString kind = args.value(QStringLiteral("kind")).toString();
                      if (!kind.isEmpty()) {
                        shellPtr->showPage(QStringLiteral("compose"));
                        (void)m_sourceSinkCtl->createOrOpenLayersFromTree(mwPtr.data(), kind);
                      } else {
                        (void)m_sourceSinkCtl->promptNewOrOpen(mwPtr.data());
                      }
                    });
  shell.bindCommand(QStringLiteral("compose.sourcesink.drawSource"),
                    [this, mwPtr, shellPtr = &shell](const paleo::command::CommandContext &, const QVariantMap &) {
                      if (!m_sourceSinkCtl || !m_sourceSinkWf) return;
                      shellPtr->showPage(QStringLiteral("compose"));
                      if (!m_sourceSinkWf->hasActiveDocument() &&
                          !m_sourceSinkCtl->promptNewOrOpen(mwPtr.data())) {
                        return;
                      }
                      (void)m_sourceSinkCtl->startDrawSource();
                    });
  shell.bindCommand(QStringLiteral("compose.sourcesink.drawSink"),
                    [this, mwPtr, shellPtr = &shell](const paleo::command::CommandContext &, const QVariantMap &) {
                      if (!m_sourceSinkCtl || !m_sourceSinkWf) return;
                      shellPtr->showPage(QStringLiteral("compose"));
                      if (!m_sourceSinkWf->hasActiveDocument() &&
                          !m_sourceSinkCtl->promptNewOrOpen(mwPtr.data())) {
                        return;
                      }
                      (void)m_sourceSinkCtl->startDrawSink();
                    });
  shell.bindCommand(QStringLiteral("compose.sourcesink.importSinkFromFacies"),
                    [this, mwPtr](const paleo::command::CommandContext &, const QVariantMap &) {
                      if (m_sourceSinkCtl) (void)m_sourceSinkCtl->importSinksFromSelectedFacies(mwPtr.data());
                    });
  shell.bindCommand(QStringLiteral("compose.sourcesink.importFromSeismic"),
                    [this, mwPtr](const paleo::command::CommandContext &, const QVariantMap &) {
                      if (m_sourceSinkCtl) m_sourceSinkCtl->promptImportFromSeismicMarkers(mwPtr.data());
                    });
  shell.bindCommand(QStringLiteral("compose.sourcesink.addFromSeismicMarker"),
                    [this, mwPtr, shellPtr = &shell](const paleo::command::CommandContext &,
                                                     const QVariantMap &params) {
                      if (!m_sourceSinkCtl) return;
                      const QString secId = params.value(QStringLiteral("sectionId")).toString();
                      const QString mkId = params.value(QStringLiteral("markerId")).toString();
                      const auto res = m_sourceSinkCtl->addSourceFromSeismicMarker(secId, mkId, mwPtr.data());
                      if (res) shellPtr->showPage(QStringLiteral("compose"));
                    });
  shell.bindCommand(QStringLiteral("compose.sourcesink.jumpToOrigin"),
                    [this](const paleo::command::CommandContext &, const QVariantMap &params) {
                      if (!m_sourceSinkCtl) return;
                      (void)m_sourceSinkCtl->jumpToSourceOrigin(
                          params.value(QStringLiteral("sourceId")).toString());
                    });
  shell.bindCommand(QStringLiteral("compose.sourcesink.realignOrigin"),
                    [this](const paleo::command::CommandContext &, const QVariantMap &params) {
                      if (!m_sourceSinkCtl) return;
                      (void)m_sourceSinkCtl->realignSourceToOrigin(
                          params.value(QStringLiteral("sourceId")).toString());
                    });
  shell.bindCommand(QStringLiteral("compose.sourcesink.open"),
                    [this, mwPtr](const paleo::command::CommandContext &, const QVariantMap &) {
                      if (m_sourceSinkCtl) m_sourceSinkCtl->promptOpenExisting(mwPtr.data());
                    });
  shell.bindCommand(QStringLiteral("compose.sourcesink.editAzimuth"),
                    [this, mwPtr](const paleo::command::CommandContext &, const QVariantMap &params) {
                      if (!m_sourceSinkCtl) return;
                      if (params.contains(QStringLiteral("sourceId")) &&
                          params.contains(QStringLiteral("azimuthDeg"))) {
                        (void)m_sourceSinkCtl->editSourceAzimuth(
                            params.value(QStringLiteral("sourceId")).toString(),
                            params.value(QStringLiteral("azimuthDeg")).toDouble());
                        return;
                      }
                      m_sourceSinkCtl->promptEditSourceAzimuth(mwPtr.data());
                    });
  shell.bindCommand(QStringLiteral("compose.sourcesink.saveVersion"),
                    [this, mwPtr](const paleo::command::CommandContext &, const QVariantMap &) {
                      if (m_sourceSinkCtl) m_sourceSinkCtl->promptCommitVersion(mwPtr.data());
                    });
  shell.bindCommand(QStringLiteral("compose.sourcesink.publish"),
                    [this, mwPtr](const paleo::command::CommandContext &, const QVariantMap &) {
                      if (m_sourceSinkCtl) m_sourceSinkCtl->promptPublishVersion(mwPtr.data());
                    });
  shell.bindCommand(QStringLiteral("compose.sourcesink.exportVector"),
                    [this, mwPtr](const paleo::command::CommandContext &, const QVariantMap &params) {
                      if (m_sourceSinkCtl)
                        exportSourceSinkVectorWithParams(m_sourceSinkCtl.data(), mwPtr.data(), params);
                    });

  if (auto *listPanel = paleo::docking::ShellWidgetRegistry::findIn<DataListPanel>(
          mw, QStringLiteral("dataListPanel"))) {
    m_windowConnections.append(connect(listPanel, &DataListPanel::sourceSinkActivated, this,
            [this, mwPtr, shellPtr = &shell](const QString &assetId) {
              if (!m_sourceSinkCtl) return;
              const paleo::VoidResult res = m_sourceSinkCtl->openAsset(assetId);
              if (res) {
                shellPtr->showPage(QStringLiteral("compose"));
              } else if (!res.message().isEmpty()) {
                if (auto *mainWin = qobject_cast<QMainWindow *>(mwPtr.data())) {
                  if (mainWin->statusBar()) mainWin->statusBar()->showMessage(res.message(), 8000);
                }
              }
            }));
  }

  return paleo::VoidResult::ok({});
}

void MappingFeaturePlugin::detachWindow(paleo::host::IPaleoShellHost &shell) {
  for (const auto &conn : m_windowConnections) {
    QObject::disconnect(conn);
  }
  m_windowConnections.clear();
  if (m_shellProjectResetHandle > 0) {
    shell.unregisterShellHook(m_shellProjectResetHandle);
    m_shellProjectResetHandle = 0;
  }
  if (m_sourceSinkInspectorReadOnlyHandle > 0) {
    shell.unregisterShellHook(m_sourceSinkInspectorReadOnlyHandle);
    m_sourceSinkInspectorReadOnlyHandle = 0;
  }
  if (m_shellReadOnlyHandle > 0) {
    shell.unregisterShellHook(m_shellReadOnlyHandle);
    m_shellReadOnlyHandle = 0;
  }
  if (m_sourceSinkCtl) {
    m_sourceSinkCtl->stopDrawing();
    m_sourceSinkCtl->deleteLater();
    m_sourceSinkCtl.clear();
  }
}

void MappingFeaturePlugin::shutdown() {
  if (m_app) {
    if (m_projectOpenedHandle > 0) {
      m_app->unregisterLifecycleHook(m_projectOpenedHandle);
      m_projectOpenedHandle = 0;
    }
    if (m_readOnlyHandle > 0) {
      m_app->unregisterLifecycleHook(m_readOnlyHandle);
      m_readOnlyHandle = 0;
    }
    m_app = nullptr;
  }
  if (m_sourceSinkCtl) {
    m_sourceSinkCtl->deleteLater();
    m_sourceSinkCtl.clear();
  }
  if (m_sourceSinkWf) {
    m_sourceSinkWf->deleteLater();
    m_sourceSinkWf.clear();
  }
}

} // namespace paleo::app::plugins

#include "mappingfeatureplugin.moc"
