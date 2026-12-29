// 层：视图
#include "workbenchcontexttoolbar.h"

#include <QHBoxLayout>
#include <QWidget>

#include <utility>

namespace paleo::chrome {

IContextToolbarProvider::~IContextToolbarProvider() = default;

int WorkbenchContextToolbar::pluginToolbarIndex(const QString &providerId) const {
  for (int i = 0; i < m_pluginToolbars.size(); ++i) {
    if (m_pluginToolbars[i].providerId == providerId)
      return i;
  }
  return -1;
}

bool WorkbenchContextToolbar::registerContextToolbarProvider(const QString &providerId,
                                                             IContextToolbarProvider *provider) {
  if (providerId.isEmpty() || !provider || !m_pluginToolsLay || pluginToolbarIndex(providerId) >= 0)
    return false;
  QWidget *widget = provider->contextToolbarWidget();
  if (!widget)
    return false;
  for (const auto &entry : std::as_const(m_pluginToolbars)) {
    if (entry.provider == provider)
      return false;
  }
  widget->setParent(m_pluginToolsHost);
  m_pluginToolsLay->addWidget(widget);
  widget->show();
  m_pluginToolbars.append({providerId, provider, widget});
  connect(widget, &QObject::destroyed, this, [this, provider] {
    unregisterContextToolbarProvider(provider, false);
  });
  m_pluginToolsHost->setVisible(true);
  syncLeftHostSize();
  return true;
}

bool WorkbenchContextToolbar::unregisterContextToolbarProvider(const QString &providerId) {
  return unregisterContextToolbarProviderByIndex(pluginToolbarIndex(providerId), true);
}

bool WorkbenchContextToolbar::unregisterContextToolbarProviderByIndex(int idx, bool widgetAlive) {
  if (idx < 0 || idx >= m_pluginToolbars.size())
    return false;
  const PluginToolbarEntry entry = m_pluginToolbars.takeAt(idx);
  if (widgetAlive && entry.widget) {
    disconnect(entry.widget.data(), &QObject::destroyed, this, nullptr);
    if (m_pluginToolsLay)
      m_pluginToolsLay->removeWidget(entry.widget.data());
    entry.widget->hide();
    // 控件仍由提供者持有：交还，避免随工具栏一起析构。
    entry.widget->setParent(nullptr);
  }
  if (m_pluginToolsHost)
    m_pluginToolsHost->setVisible(!m_pluginToolbars.isEmpty());
  syncLeftHostSize();
  return true;
}

bool WorkbenchContextToolbar::unregisterContextToolbarProvider(IContextToolbarProvider *provider,
                                                              bool widgetAlive) {
  if (!provider)
    return false;
  for (int i = 0; i < m_pluginToolbars.size(); ++i) {
    if (m_pluginToolbars[i].provider == provider)
      return unregisterContextToolbarProviderByIndex(i, widgetAlive);
  }
  return false;
}

bool WorkbenchContextToolbar::hasContextToolbarProvider(const QString &providerId) const {
  return pluginToolbarIndex(providerId) >= 0;
}

QStringList WorkbenchContextToolbar::registeredContextToolbarProviderIds() const {
  QStringList ids;
  for (const auto &entry : m_pluginToolbars)
    ids.append(entry.providerId);
  return ids;
}

} // namespace paleo::chrome
