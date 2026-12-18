#include "domain/arearules.h"
#include "qgis/qgisruntime.h"
#include "services/commandspec.h"
#include "services/errorhub.h"
#include "ui/notifications/notificationcenter.h"
#include "ui/paleotheme.h"

#include <QFileInfo>
#include <QObject>
#include <QtPlugin>
#include <qgsproject.h>

#include <cstdint>

class SingletonProbePlugin : public QObject {
  Q_OBJECT
  Q_PLUGIN_METADATA(IID "com.paleo.test.SingletonProbePlugin/1.0")

public:
  explicit SingletonProbePlugin(QObject *parent = nullptr) : QObject(parent) {}

  Q_INVOKABLE quintptr errorHubGlobalPtr() const {
    return reinterpret_cast<quintptr>(ErrorHub::global());
  }

  Q_INVOKABLE bool commandRegistryContains(const QString &id) const {
    return paleo::command::CommandRegistry::contains(id);
  }

  Q_INVOKABLE QString areaRulesProjectDir() const {
    return AreaRules::activeProjectDir();
  }

  Q_INVOKABLE quintptr qgsProjectInstancePtr() const {
    return reinterpret_cast<quintptr>(QgsProject::instance());
  }

  Q_INVOKABLE bool qgisRuntimeInitialized() const {
    return QgisRuntime::isInitialized();
  }

  Q_INVOKABLE int paleoThemeCurrent() const {
    return static_cast<int>(PaleoTheme::currentTheme());
  }

  Q_INVOKABLE bool notificationHasPresenter(quintptr hubPtr) const {
    return NotificationCenter::hasPresenter(reinterpret_cast<const ErrorHub *>(hubPtr));
  }

  Q_INVOKABLE bool hasGeologyQrc() const {
    return QFileInfo::exists(QStringLiteral(":/geology/catalog.json"));
  }

  Q_INVOKABLE bool hasFontsQrc() const {
    return QFileInfo::exists(QStringLiteral(":/paleo/fonts/IBMPlexSansSC-Regular.otf"));
  }
};

#include "tst_singleton_probe_plugin.moc"
