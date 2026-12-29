// 层：组装根
#include "pluginhostwiring.h"

#include "appcontext.h"
#include "appcontexthostadapter.h"
#include "../services/host/paleopluginhost.h"
#include "../ui/host/paleoshellhostadapter.h"
#include "../ui/paleomainwindow.h"

#include <QCoreApplication>
#include <QDebug>
#include <QObject>
#include <QPointer>
#include <QSet>

namespace paleo::app {
namespace {

class RuntimePluginHostHolder final : public QObject {
public:
  explicit RuntimePluginHostHolder(AppContext *ctx) : QObject(ctx) {
    setObjectName(QStringLiteral("paleoRuntimePluginHost"));
  }

  ~RuntimePluginHostHolder() override {
    host.shutdownAll();
  }

  paleo::host::PaleoPluginHost host;
  bool loaded = false;
  bool initialized = false;
  QSet<QObject *> attachedWindows;
};

RuntimePluginHostHolder *ensureHolder(AppContext *ctx, bool create) {
  if (!ctx) return nullptr;
  if (auto *existing = static_cast<RuntimePluginHostHolder *>(
          ctx->findChild<QObject *>(QStringLiteral("paleoRuntimePluginHost"), Qt::FindDirectChildrenOnly))) {
    return existing;
  }
  return create ? new RuntimePluginHostHolder(ctx) : nullptr;
}

} // namespace

void installRuntimePlugins(AppContext *ctx, PaleoMainWindow *window) {
  if (!ctx) return;
  auto *appHost = AppContextHostAdapter::ensureForContext(ctx);
  if (!appHost) return;
  auto *holder = ensureHolder(ctx, true);

  if (!holder->loaded) {
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList dirs = paleo::host::PaleoPluginHost::defaultPluginSearchDirs(appDir);
    const paleo::VoidResult loadRes = holder->host.loadFromDirectories(dirs, ctx->errorHub());
    if (!loadRes) {
      qWarning() << "Plugin host load issues:" << loadRes.message();
    }
    holder->loaded = true;
  }

  if (!holder->initialized) {
    const paleo::VoidResult initRes = holder->host.initializeAll(*appHost);
    if (!initRes) {
      qWarning() << "Plugin host initializeAll failed:" << initRes.message();
    }
    holder->initialized = true;
  }

  if (!window || holder->attachedWindows.contains(window)) {
    return;
  }

  auto *shellHost = paleo::host::PaleoShellHostAdapter::ensureForWindow(window);
  if (!shellHost) return;

  const paleo::VoidResult attachRes = holder->host.attachWindowAll(*shellHost);
  if (!attachRes) {
    qWarning() << "Plugin host attachWindowAll issues:" << attachRes.message();
  }
  holder->attachedWindows.insert(window);

  QPointer<RuntimePluginHostHolder> safeHolder(holder);
  QPointer<paleo::host::PaleoShellHostAdapter> safeShell(shellHost);
  // M1（#1717）：在 ~PaleoMainWindow 开头、m_impl 仍有效时分离插件，避免等到 ~QObject::destroyed。
  window->setBeforeDestroyCallback([safeHolder, safeShell, window] {
    if (!safeHolder) return;
    if (safeHolder->attachedWindows.remove(window) && safeShell) {
      safeHolder->host.detachWindowAll(*safeShell);
    }
  });
  QObject::connect(window, &QObject::destroyed, holder, [safeHolder, window] {
    if (safeHolder) safeHolder->attachedWindows.remove(window);
  });
}

void shutdownRuntimePlugins(AppContext *ctx, PaleoMainWindow *window) {
  auto *holder = ensureHolder(ctx, false);
  if (!holder) return;
  if (window && holder->attachedWindows.remove(window)) {
    if (auto *shellHost = paleo::host::PaleoShellHostAdapter::ensureForWindow(window)) {
      holder->host.detachWindowAll(*shellHost);
    }
  }
  holder->host.shutdownAll();
  holder->initialized = false;
  holder->loaded = false;
}

paleo::host::PaleoPluginHost *runtimePluginHost(AppContext *ctx) {
  auto *holder = ensureHolder(ctx, false);
  return holder ? &holder->host : nullptr;
}

} // namespace paleo::app
