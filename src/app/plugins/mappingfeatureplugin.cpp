// 层：组装根
#include "mappingfeatureplugin.h"

#include "../../qgis/qgiscanvascontroller.h"
#include "../../qgis/qgislayerservice.h"
#include "../../services/host/ipaleoappcontext.h"
#include "../../ui/host/ipaleoshellhost.h"
#include "../../ui/pages/datalist.h"
#include "../../ui/sourcesinkdrawcontroller.h"
#include "../../workflow/mappingworkbench.h"
#include "../../workflow/sourcesinkworkflow.h"

#include <QMainWindow>
#include <QMetaObject>
#include <QStatusBar>
#include <QWidget>

namespace paleo::app::plugins {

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

paleo::VoidResult MappingFeaturePlugin::initialize(paleo::host::IPaleoAppContext &app) {
  m_app = &app;
  (void)app.findService<MappingWorkbench>(
      QString::fromLatin1(paleo::host::ServiceIds::kMappingWorkbench));
  if (!m_sourceSinkWf) {
    m_sourceSinkWf = new SourceSink::SourceSinkWorkflow(this);
  }
  return paleo::VoidResult::ok({});
}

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
    m_sourceSinkCtl->bindProject(m_app->catalog(), m_app->currentProjectDir(), canvasCtl, layerSvc);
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
    connect(m_sourceSinkCtl.data(), &SourceSink::SourceSinkDrawController::statusMessage,
            mainWin, [mainWin](const QString &msg) {
              if (mainWin->statusBar()) mainWin->statusBar()->showMessage(msg, 8000);
            });
  }

  const auto mwPtr = QPointer<QWidget>(mw);
  shell.bindCommand(QStringLiteral("compose.sourcesink.new"),
                    [this, mwPtr](const paleo::command::CommandContext &, const QVariantMap &) {
                      if (m_sourceSinkCtl) m_sourceSinkCtl->promptNewOrOpen(mwPtr.data());
                    });
  shell.bindCommand(QStringLiteral("compose.sourcesink.drawSource"),
                    [this, mwPtr](const paleo::command::CommandContext &, const QVariantMap &) {
                      if (!m_sourceSinkCtl || !m_sourceSinkWf) return;
                      if (!m_sourceSinkWf->hasActiveDocument() &&
                          !m_sourceSinkCtl->promptNewOrOpen(mwPtr.data())) {
                        return;
                      }
                      (void)m_sourceSinkCtl->startDrawSource();
                    });
  shell.bindCommand(QStringLiteral("compose.sourcesink.drawSink"),
                    [this, mwPtr](const paleo::command::CommandContext &, const QVariantMap &) {
                      if (!m_sourceSinkCtl || !m_sourceSinkWf) return;
                      if (!m_sourceSinkWf->hasActiveDocument() &&
                          !m_sourceSinkCtl->promptNewOrOpen(mwPtr.data())) {
                        return;
                      }
                      (void)m_sourceSinkCtl->startDrawSink();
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
                      if (!m_sourceSinkCtl) return;
                      const QString destPath = params.value(QStringLiteral("path")).toString();
                      if (!destPath.isEmpty()) {
                        const QString fmt = params.value(QStringLiteral("format"), QStringLiteral("gpkg")).toString();
                        (void)m_sourceSinkCtl->exportVector(destPath, fmt);
                        return;
                      }
                      m_sourceSinkCtl->promptExportVector(mwPtr.data());
                    });

  if (auto *listPanel = mw->findChild<DataListPanel *>()) {
    connect(listPanel, &DataListPanel::sourceSinkActivated, this,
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
            });
  }

  return paleo::VoidResult::ok({});
}

void MappingFeaturePlugin::detachWindow(paleo::host::IPaleoShellHost &shell) {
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
