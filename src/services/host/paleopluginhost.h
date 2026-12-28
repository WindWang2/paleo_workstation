// 层：数据
#pragma once

#include "../../domain/paleoexport.h"
#include "../../domain/result.h"
#include "ipaleofeatureplugin.h"

#include <QPluginLoader>
#include <QString>
#include <QStringList>
#include <QVector>

#include <memory>
#include <type_traits>
#include <vector>

class ErrorHub;

namespace paleo::host {

class IPaleoAppContext;
class IPaleoShellHost;

struct PluginLoadRecord {
  QString filePath;
  QString pluginId;
  QString displayName;
  int abiVersion = 0;
  QStringList dependsOn;
  QString status;
  QString errorCode;
  QString errorMessage;
};

// Runtime plugin host: discovers, ABI-checks, topologically orders, initializes,
// attaches to shell hosts, and shuts down IPaleoFeaturePlugin libraries.
class PALEO_RUNTIME_HOST_EXPORT PaleoPluginHost {
public:
  PaleoPluginHost();
  ~PaleoPluginHost();
  PaleoPluginHost(const PaleoPluginHost &) = delete;
  PaleoPluginHost &operator=(const PaleoPluginHost &) = delete;
  PaleoPluginHost(PaleoPluginHost &&) noexcept;
  PaleoPluginHost &operator=(PaleoPluginHost &&) noexcept;

  static QStringList defaultPluginSearchDirs(const QString &appDir);

  void setFileNamePrefix(const QString &prefix);
  QString fileNamePrefix() const { return m_prefix; }

  void setUnloadOnShutdown(bool unload);
  bool unloadOnShutdown() const { return m_unloadOnShutdown; }

  paleo::VoidResult loadDirectory(const QString &dirPath, ErrorHub *errorHub = nullptr);
  paleo::VoidResult loadFromDirectories(const QStringList &dirs, ErrorHub *errorHub = nullptr);

  paleo::VoidResult initializeAll(IPaleoAppContext &app);
  paleo::VoidResult attachWindowAll(IPaleoShellHost &shell, IPaleoShellDeclarationHost &declHost);
  void detachWindowAll(IPaleoShellHost &shell, IPaleoShellDeclarationHost &declHost);

  template <typename ShellT>
    requires(!std::is_same_v<std::remove_cvref_t<ShellT>, IPaleoShellDeclarationHost>)
  paleo::VoidResult attachWindowAll(ShellT &shell) {
    return attachWindowAll(shell, static_cast<IPaleoShellDeclarationHost &>(shell));
  }

  template <typename ShellT>
    requires(!std::is_same_v<std::remove_cvref_t<ShellT>, IPaleoShellDeclarationHost>)
  void detachWindowAll(ShellT &shell) {
    detachWindowAll(shell, static_cast<IPaleoShellDeclarationHost &>(shell));
  }

  void shutdownAll();

  QVector<PluginLoadRecord> records() const { return m_records; }
  QStringList loadedPluginIds() const;
  IPaleoFeaturePlugin *pluginById(const QString &id) const;

private:
  struct LoadedPlugin {
    std::unique_ptr<QPluginLoader> loader;
    IPaleoFeaturePlugin *instance = nullptr;
    int recordIndex = -1;
    bool initialized = false;
    bool attached = false;
  };

  QString m_prefix = QStringLiteral("paleo_plugin_");
  bool m_unloadOnShutdown = false;
  QVector<PluginLoadRecord> m_records;
  std::vector<std::unique_ptr<LoadedPlugin>> m_orderedPlugins;
};

} // namespace paleo::host
