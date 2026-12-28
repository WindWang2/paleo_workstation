// 层：数据
#pragma once

#include "../../domain/result.h"
#include "pluginshelldeclaration.h"

#include <QObject>
#include <QString>
#include <QStringList>

namespace paleo::host {

class IPaleoAppContext;
class IPaleoShellHost;

// ABI v3（PR-3.1）：PluginShellDeclaration 新增检查器 / 上下文工具栏提供者声明，
// IPaleoShellHost 新增对应的注册 / 注销扩展点。Qt 接口 IID 保持不变，旧版本插件
// 仍可被 qobject_cast 识别，并由 PaleoPluginHost 以 plugin.abi_mismatch 拒绝。
inline constexpr int kPaleoPluginAbiVersion = 3;

// Qt QPluginLoader / Q_PLUGIN_METADATA entrypoint implemented by every runtime domain plugin.
class IPaleoFeaturePlugin {
public:
  virtual ~IPaleoFeaturePlugin() = default;

  virtual int abiVersion() const { return kPaleoPluginAbiVersion; }
  virtual QString pluginId() const = 0;
  virtual QString displayName() const = 0;
  virtual QStringList dependsOn() const { return {}; }
  virtual PluginShellDeclaration shellDeclaration() const { return {}; }

  virtual paleo::VoidResult initialize(IPaleoAppContext &app) = 0;
  virtual paleo::VoidResult attachWindow(IPaleoShellHost &shell) = 0;
  virtual void detachWindow(IPaleoShellHost &shell) = 0;
  virtual void shutdown() = 0;
};

} // namespace paleo::host

#define PALEO_FEATURE_PLUGIN_IID "com.paleo.IPaleoFeaturePlugin/2.0"
Q_DECLARE_INTERFACE(paleo::host::IPaleoFeaturePlugin, PALEO_FEATURE_PLUGIN_IID)
