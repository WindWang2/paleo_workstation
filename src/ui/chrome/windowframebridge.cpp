// 层：视图
#include "windowframebridge.h"

#include "chromeprimitives.h"

#include <QAbstractButton>
#include <QComboBox>
#include <QGuiApplication>
#include <QLineEdit>
#include <QPointer>
#include <QWidget>

#ifdef PALEO_ENABLE_QWINDOWKIT
#include <QWKCore/windowagentbase.h>
#include <QWKWidgets/widgetwindowagent.h>
#endif

namespace paleo::chrome {

struct WindowFrameBridge::Impl {
  QPointer<QWidget> host;
  QPointer<QWidget> titleBar;
  bool active = false;
#ifdef PALEO_ENABLE_QWINDOWKIT
  QWK::WidgetWindowAgent *agent = nullptr;
#endif
};

WindowFrameBridge::WindowFrameBridge(QWidget *hostWindow, QObject *parent)
    : QObject(parent), d(std::make_unique<Impl>()) {
  d->host = hostWindow;
}

WindowFrameBridge::~WindowFrameBridge() = default;

bool WindowFrameBridge::isPlatformSupported() {
#ifdef PALEO_ENABLE_QWINDOWKIT
  return QGuiApplication::platformName().compare(QStringLiteral("windows"),
                                                 Qt::CaseInsensitive) == 0;
#else
  return false;
#endif
}

bool WindowFrameBridge::attachTitleBar(QWidget *titleBar,
                                       QAbstractButton *minBtn,
                                       QAbstractButton *maxBtn,
                                       QAbstractButton *closeBtn) {
  d->titleBar = titleBar;
  if (!d->host || !titleBar || !isPlatformSupported())
    return false;
#ifdef PALEO_ENABLE_QWINDOWKIT
  if (d->active)
    return true;
  // Per P0 verification: never apply Qt::FramelessWindowHint on Windows —
  // QWindowKit preserves WS_THICKFRAME / Aero Snap / resize hit-testing.
  d->host->setAttribute(Qt::WA_DontCreateNativeAncestors, true);
  d->agent = new QWK::WidgetWindowAgent(d->host);
  if (!d->agent->setup(d->host)) {
    delete d->agent;
    d->agent = nullptr;
    return false;
  }
  d->agent->setTitleBar(titleBar);
  if (minBtn)
    d->agent->setSystemButton(QWK::WindowAgentBase::Minimize, minBtn);
  if (maxBtn)
    d->agent->setSystemButton(QWK::WindowAgentBase::Maximize, maxBtn);
  if (closeBtn)
    d->agent->setSystemButton(QWK::WindowAgentBase::Close, closeBtn);
  d->active = true;
  refreshInteractiveWidgets();
  return true;
#else
  Q_UNUSED(minBtn);
  Q_UNUSED(maxBtn);
  Q_UNUSED(closeBtn);
  return false;
#endif
}

void WindowFrameBridge::setHitTestVisible(QWidget *widget, bool visible) {
#ifdef PALEO_ENABLE_QWINDOWKIT
  if (d->active && d->agent && widget)
    d->agent->setHitTestVisible(widget, visible);
#else
  Q_UNUSED(widget);
  Q_UNUSED(visible);
#endif
}

void WindowFrameBridge::refreshInteractiveWidgets() {
#ifdef PALEO_ENABLE_QWINDOWKIT
  if (!d->active || !d->agent || !d->titleBar)
    return;
  const auto children = d->titleBar->findChildren<QWidget *>();
  for (QWidget *w : children) {
    if (qobject_cast<QAbstractButton *>(w) || qobject_cast<QLineEdit *>(w) ||
        qobject_cast<QComboBox *>(w) || qobject_cast<ChromeCapsule *>(w) ||
        w->inherits("QgsLocatorWidget")) {
      d->agent->setHitTestVisible(w, true);
    }
  }
#endif
}

void WindowFrameBridge::setDarkMode(bool dark) {
#ifdef PALEO_ENABLE_QWINDOWKIT
  if (d->active && d->agent)
    d->agent->setWindowAttribute(QStringLiteral("dark-mode"), dark);
#else
  Q_UNUSED(dark);
#endif
}

bool WindowFrameBridge::isCustomFrameActive() const {
  return d->active;
}

} // namespace paleo::chrome
