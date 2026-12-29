// 层：数据
#include "paleopluginhost.h"

#include "../errorhub.h"
#include "ipaleoappcontext.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QSet>

#include <algorithm>

namespace paleo::host {
namespace {

bool matchesPluginFilename(const QString &fileName, const QString &prefix) {
#if defined(Q_OS_WIN)
  return fileName.endsWith(QLatin1String(".dll"), Qt::CaseInsensitive) &&
         fileName.startsWith(prefix, Qt::CaseInsensitive);
#elif defined(Q_OS_MACOS)
  return (fileName.endsWith(QLatin1String(".dylib")) || fileName.endsWith(QLatin1String(".so"))) &&
         (fileName.startsWith(prefix) || fileName.startsWith(QStringLiteral("lib") + prefix));
#else
  return fileName.endsWith(QLatin1String(".so")) &&
         (fileName.startsWith(prefix) || fileName.startsWith(QStringLiteral("lib") + prefix));
#endif
}

void reportHostIssue(ErrorHub *hub, ErrorHub::Level level, const QString &title, const QString &text) {
  if (hub) {
    hub->raise(level, QStringLiteral("plugin-host"), title, text, QString(), false, true);
  }
}

} // namespace

PaleoPluginHost::PaleoPluginHost() = default;
PaleoPluginHost::~PaleoPluginHost() = default;
PaleoPluginHost::PaleoPluginHost(PaleoPluginHost &&) noexcept = default;
PaleoPluginHost &PaleoPluginHost::operator=(PaleoPluginHost &&) noexcept = default;

QStringList PaleoPluginHost::defaultPluginSearchDirs(const QString &appDir) {
  QStringList dirs;
  auto appendUnique = [&dirs](const QString &raw) {
    if (raw.isEmpty()) return;
    const QString clean = QDir::cleanPath(raw);
    if (!dirs.contains(clean)) {
      dirs << clean;
    }
  };

  const QString envDirs = qEnvironmentVariable("PALEO_PLUGIN_DIR");
  if (!envDirs.isEmpty()) {
    for (const QString &part : envDirs.split(QDir::listSeparator(), Qt::SkipEmptyParts)) {
      appendUnique(part);
    }
  }
  if (!appDir.isEmpty()) {
    const QDir base(appDir);
    appendUnique(base.filePath(QStringLiteral("plugins")));
    appendUnique(base.filePath(QStringLiteral("../plugins")));
  }
  return dirs;
}

void PaleoPluginHost::setFileNamePrefix(const QString &prefix) {
  m_prefix = prefix;
}

void PaleoPluginHost::setUnloadOnShutdown(bool unload) {
  m_unloadOnShutdown = unload;
}

paleo::VoidResult PaleoPluginHost::loadDirectory(const QString &dirPath, ErrorHub *errorHub) {
  return loadFromDirectories({dirPath}, errorHub);
}

paleo::VoidResult PaleoPluginHost::loadFromDirectories(const QStringList &dirs, ErrorHub *errorHub) {
  QStringList candidateFiles;
  QSet<QString> seenFiles;
  for (const QString &dirPath : dirs) {
    if (dirPath.isEmpty()) continue;
    const QDir dir(dirPath);
    if (!dir.exists()) continue;
    const QFileInfoList entries = dir.entryInfoList(QDir::Files | QDir::NoDotAndDotDot, QDir::Name);
    for (const QFileInfo &fi : entries) {
      if (!matchesPluginFilename(fi.fileName(), m_prefix)) continue;
      const QString canonical = fi.canonicalFilePath().isEmpty() ? fi.absoluteFilePath() : fi.canonicalFilePath();
      if (!seenFiles.contains(canonical)) {
        seenFiles.insert(canonical);
        candidateFiles << fi.absoluteFilePath();
      }
    }
  }

  std::vector<std::unique_ptr<LoadedPlugin>> staged;
  QHash<QString, int> idToStagedIdx;
  QStringList errors;

  for (const QString &filePath : candidateFiles) {
    PluginLoadRecord rec;
    rec.filePath = filePath;

    auto loader = std::make_unique<QPluginLoader>(filePath);
    if (!loader->load()) {
      rec.status = QStringLiteral("failed_load");
      rec.errorCode = QStringLiteral("plugin.load_failed");
      rec.errorMessage = loader->errorString();
      errors << QStringLiteral("%1: %2").arg(QFileInfo(filePath).fileName(), rec.errorMessage);
      reportHostIssue(errorHub, ErrorHub::Level::Error,
                      QStringLiteral("插件加载失败"), errors.last());
      m_records.append(rec);
      continue;
    }

    QObject *rootObj = loader->instance();
    auto *plugin = qobject_cast<IPaleoFeaturePlugin *>(rootObj);
    if (!plugin) {
      rec.status = QStringLiteral("failed_load");
      rec.errorCode = QStringLiteral("plugin.invalid_interface");
      rec.errorMessage = QStringLiteral("Root object does not implement IPaleoFeaturePlugin");
      errors << QStringLiteral("%1: %2").arg(QFileInfo(filePath).fileName(), rec.errorMessage);
      reportHostIssue(errorHub, ErrorHub::Level::Error,
                      QStringLiteral("插件接口无效"), errors.last());
      loader->unload();
      m_records.append(rec);
      continue;
    }

    rec.abiVersion = plugin->abiVersion();
    rec.pluginId = plugin->pluginId();
    rec.displayName = plugin->displayName();
    rec.dependsOn = plugin->dependsOn();

    if (rec.abiVersion != kPaleoPluginAbiVersion) {
      rec.status = QStringLiteral("failed_abi");
      rec.errorCode = QStringLiteral("plugin.abi_mismatch");
      rec.errorMessage = QStringLiteral("Expected ABI v%1, got v%2").arg(kPaleoPluginAbiVersion).arg(rec.abiVersion);
      errors << QStringLiteral("%1: %2").arg(rec.pluginId.isEmpty() ? filePath : rec.pluginId, rec.errorMessage);
      reportHostIssue(errorHub, ErrorHub::Level::Error,
                      QStringLiteral("插件 ABI 不兼容"), errors.last());
      loader->unload();
      m_records.append(rec);
      continue;
    }

    if (rec.pluginId.isEmpty() || idToStagedIdx.contains(rec.pluginId) || pluginById(rec.pluginId)) {
      rec.status = QStringLiteral("failed_duplicate");
      rec.errorCode = QStringLiteral("plugin.duplicate_id");
      rec.errorMessage = rec.pluginId.isEmpty()
          ? QStringLiteral("Empty pluginId")
          : QStringLiteral("Duplicate pluginId '%1'").arg(rec.pluginId);
      errors << rec.errorMessage;
      reportHostIssue(errorHub, ErrorHub::Level::Warning,
                      QStringLiteral("插件标识重复或为空"), rec.errorMessage);
      loader->unload();
      m_records.append(rec);
      continue;
    }

    rec.status = QStringLiteral("loaded");
    const int recordIndex = m_records.size();
    m_records.append(rec);

    auto lp = std::make_unique<LoadedPlugin>();
    lp->loader = std::move(loader);
    lp->instance = plugin;
    lp->recordIndex = recordIndex;
    idToStagedIdx.insert(rec.pluginId, static_cast<int>(staged.size()));
    staged.push_back(std::move(lp));
  }

  // Kahn's topological sort on staged plugins (deterministic tie-break by pluginId).
  const int n = static_cast<int>(staged.size());
  QVector<int> indegree(n, 0);
  QVector<QVector<int>> dependents(n);
  QVector<bool> validDep(n, true);

  for (int i = 0; i < n; ++i) {
    const auto &rec = m_records[staged[i]->recordIndex];
    for (const QString &dep : rec.dependsOn) {
      if (dep == rec.pluginId) {
        validDep[i] = false;
        m_records[staged[i]->recordIndex].errorMessage = QStringLiteral("Self dependency");
        break;
      }
      if (pluginById(dep)) {
        continue; // Already loaded earlier.
      }
      if (!idToStagedIdx.contains(dep)) {
        validDep[i] = false;
        m_records[staged[i]->recordIndex].errorMessage = QStringLiteral("Missing dependency '%1'").arg(dep);
        break;
      }
      const int depIdx = idToStagedIdx.value(dep);
      dependents[depIdx].append(i);
      indegree[i]++;
    }
  }

  QVector<int> ready;
  for (int i = 0; i < n; ++i) {
    if (!validDep[i]) {
      auto &rec = m_records[staged[i]->recordIndex];
      rec.status = QStringLiteral("failed_dependency");
      rec.errorCode = QStringLiteral("plugin.missing_dependency");
      errors << QStringLiteral("%1: %2").arg(rec.pluginId, rec.errorMessage);
      reportHostIssue(errorHub, ErrorHub::Level::Error, QStringLiteral("插件依赖缺失"), errors.last());
      staged[i]->loader->unload();
      staged[i].reset();
    } else if (indegree[i] == 0) {
      ready.append(i);
    }
  }

  QVector<bool> placed(n, false);
  while (!ready.isEmpty()) {
    std::sort(ready.begin(), ready.end(), [&](int a, int b) {
      return m_records[staged[a]->recordIndex].pluginId < m_records[staged[b]->recordIndex].pluginId;
    });
    const int cur = ready.takeFirst();
    if (!staged[cur]) continue;
    placed[cur] = true;
    m_orderedPlugins.push_back(std::move(staged[cur]));
    for (int nxt : dependents[cur]) {
      if (!staged[nxt]) continue;
      if (--indegree[nxt] == 0) {
        ready.append(nxt);
      }
    }
  }

  for (int i = 0; i < n; ++i) {
    if (staged[i] && !placed[i]) {
      auto &rec = m_records[staged[i]->recordIndex];
      rec.status = QStringLiteral("failed_dependency");
      rec.errorCode = QStringLiteral("plugin.dependency_cycle");
      rec.errorMessage = QStringLiteral("Dependency cycle or blocked dependency");
      errors << QStringLiteral("%1: %2").arg(rec.pluginId, rec.errorMessage);
      reportHostIssue(errorHub, ErrorHub::Level::Error, QStringLiteral("插件依赖成环"), errors.last());
      staged[i]->loader->unload();
      staged[i].reset();
    }
  }

  if (!errors.isEmpty()) {
    return paleo::VoidResult::error(QStringLiteral("plugin.load_partial_or_failed"), errors.join(QStringLiteral("; ")));
  }
  return paleo::VoidResult::ok({});
}

paleo::VoidResult PaleoPluginHost::initializeAll(IPaleoAppContext &app) {
  QStringList errors;
  QSet<QString> initializedIds;
  for (const auto &lp : m_orderedPlugins) {
    if (!lp || !lp->instance) continue;
    auto &rec = m_records[lp->recordIndex];
    if (lp->initialized) {
      initializedIds.insert(rec.pluginId);
      continue;
    }
    QString failedDep;
    for (const QString &dep : std::as_const(rec.dependsOn)) {
      if (!initializedIds.contains(dep)) {
        failedDep = dep;
        break;
      }
    }
    if (!failedDep.isEmpty()) {
      rec.status = QStringLiteral("failed_dependency");
      rec.errorCode = QStringLiteral("plugin.dependency_failed");
      rec.errorMessage = QStringLiteral("依赖插件未成功初始化：%1").arg(failedDep);
      errors << QStringLiteral("%1: %2").arg(rec.pluginId, rec.errorMessage);
      reportHostIssue(app.errorHub(), ErrorHub::Level::Error, QStringLiteral("插件依赖初始化失败"), errors.last());
      continue;
    }
    const auto res = lp->instance->initialize(app);
    if (!res) {
      // M3（#1717）：清理初始化失败前可能已完成的部分注册。
      lp->instance->shutdown();
      rec.status = QStringLiteral("failed_init");
      rec.errorCode = res.code().isEmpty() ? QStringLiteral("plugin.init_failed") : res.code();
      rec.errorMessage = res.message();
      errors << QStringLiteral("%1: %2").arg(rec.pluginId, rec.errorMessage);
      reportHostIssue(app.errorHub(), ErrorHub::Level::Error, QStringLiteral("插件初始化失败"), errors.last());
      continue;
    }
    lp->initialized = true;
    rec.status = QStringLiteral("initialized");
    initializedIds.insert(rec.pluginId);
  }
  if (!errors.isEmpty()) {
    return paleo::VoidResult::error(QStringLiteral("plugin.init_failed"), errors.join(QStringLiteral("; ")));
  }
  return paleo::VoidResult::ok({});
}

paleo::VoidResult PaleoPluginHost::attachWindowAll(IPaleoShellHost &shell,
                                                    IPaleoShellDeclarationHost &declHost) {
  QStringList errors;
  QSet<QString> attachedIds;
  for (const auto &lp : m_orderedPlugins) {
    if (!lp || !lp->instance || !lp->initialized) continue;
    auto &rec = m_records[lp->recordIndex];
    if (lp->attached) {
      attachedIds.insert(rec.pluginId);
      continue;
    }
    QString failedDep;
    for (const QString &dep : std::as_const(rec.dependsOn)) {
      if (!attachedIds.contains(dep)) {
        failedDep = dep;
        break;
      }
    }
    if (!failedDep.isEmpty()) {
      rec.status = QStringLiteral("failed_dependency");
      rec.errorCode = QStringLiteral("plugin.dependency_failed");
      rec.errorMessage = QStringLiteral("依赖插件未成功挂载：%1").arg(failedDep);
      errors << QStringLiteral("%1: %2").arg(rec.pluginId, rec.errorMessage);
      continue;
    }
    const auto declRes = declHost.applyPluginDeclaration(rec.pluginId, lp->instance->shellDeclaration());
    if (!declRes) {
      rec.status = QStringLiteral("failed_attach");
      rec.errorCode = declRes.code().isEmpty() ? QStringLiteral("plugin.declaration_failed") : declRes.code();
      rec.errorMessage = declRes.message();
      errors << QStringLiteral("%1: %2").arg(rec.pluginId, rec.errorMessage);
      continue;
    }
    const auto res = lp->instance->attachWindow(shell);
    if (!res) {
      declHost.removePluginDeclaration(rec.pluginId);
      rec.status = QStringLiteral("failed_attach");
      rec.errorCode = res.code().isEmpty() ? QStringLiteral("plugin.attach_failed") : res.code();
      rec.errorMessage = res.message();
      errors << QStringLiteral("%1: %2").arg(rec.pluginId, rec.errorMessage);
      continue;
    }
    lp->attached = true;
    rec.status = QStringLiteral("attached");
    attachedIds.insert(rec.pluginId);
  }
  if (!errors.isEmpty()) {
    return paleo::VoidResult::error(QStringLiteral("plugin.attach_failed"), errors.join(QStringLiteral("; ")));
  }
  return paleo::VoidResult::ok({});
}

void PaleoPluginHost::detachWindowAll(IPaleoShellHost &shell,
                                      IPaleoShellDeclarationHost &declHost) {
  for (int i = static_cast<int>(m_orderedPlugins.size()) - 1; i >= 0; --i) {
    const auto &lp = m_orderedPlugins[static_cast<size_t>(i)];
    if (lp && lp->instance && lp->attached) {
      auto &rec = m_records[lp->recordIndex];
      lp->instance->detachWindow(shell);
      declHost.removePluginDeclaration(rec.pluginId);
      lp->attached = false;
      rec.status = lp->initialized ? QStringLiteral("initialized") : QStringLiteral("loaded");
    }
  }
}

void PaleoPluginHost::shutdownAll() {
  for (int i = static_cast<int>(m_orderedPlugins.size()) - 1; i >= 0; --i) {
    const auto &lp = m_orderedPlugins[static_cast<size_t>(i)];
    if (lp && lp->instance && lp->initialized) {
      lp->instance->shutdown();
      lp->initialized = false;
      m_records[lp->recordIndex].status = QStringLiteral("loaded");
    }
  }
  if (m_unloadOnShutdown) {
    for (int i = static_cast<int>(m_orderedPlugins.size()) - 1; i >= 0; --i) {
      const auto &lp = m_orderedPlugins[static_cast<size_t>(i)];
      if (lp && lp->loader) {
        lp->loader->unload();
      }
    }
  }
  m_orderedPlugins.clear();
}

QStringList PaleoPluginHost::loadedPluginIds() const {
  QStringList ids;
  for (const auto &lp : m_orderedPlugins) {
    if (lp && lp->recordIndex >= 0 && lp->recordIndex < m_records.size()) {
      ids << m_records[lp->recordIndex].pluginId;
    }
  }
  return ids;
}

IPaleoFeaturePlugin *PaleoPluginHost::pluginById(const QString &id) const {
  for (const auto &lp : m_orderedPlugins) {
    if (lp && lp->recordIndex >= 0 && lp->recordIndex < m_records.size() &&
        m_records[lp->recordIndex].pluginId == id) {
      return lp->instance;
    }
  }
  return nullptr;
}

} // namespace paleo::host
