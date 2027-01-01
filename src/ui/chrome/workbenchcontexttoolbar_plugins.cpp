// 层：视图
#include "workbenchcontexttoolbar.h"
#include "ui/paleoicons.h"
#include "ui/paleotheme.h"

#include <QHBoxLayout>
#include <QMenu>
#include <QScrollArea>
#include <QStackedWidget>
#include <QToolButton>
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

void WorkbenchContextToolbar::initWorkspaceControlsSlot(QHBoxLayout *rootLayout) {
  if (!rootLayout)
    return;
  m_workspaceControlsDivider = new ChromeDivider(Qt::Vertical, this);
  m_workspaceControlsDivider->setVisible(false);
  m_workspaceControlsHost = new QWidget(this);
  m_workspaceControlsHost->setObjectName(QStringLiteral("workbenchWorkspaceControlsHost"));
  m_workspaceControlsHost->setAutoFillBackground(false);
  m_workspaceControlsHost->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
  m_workspaceControlsHost->setFixedHeight(m_leftScroll ? m_leftScroll->height() : 31);
  m_workspaceControlsHost->setVisible(false);
  m_workspaceControlsLay = new QHBoxLayout(m_workspaceControlsHost);
  m_workspaceControlsLay->setContentsMargins(0, 0, 0, 0);
  m_workspaceControlsLay->setSpacing(PaleoTheme::tokens().spacingXs);
  rootLayout->addWidget(m_workspaceControlsDivider);
  rootLayout->addWidget(m_workspaceControlsHost);

  m_workspaceOverflowBtn = new QToolButton(this);
  m_workspaceOverflowBtn->setObjectName(QStringLiteral("workbenchWorkspaceOverflowButton"));
  m_workspaceOverflowBtn->setAutoRaise(true);
  m_workspaceOverflowBtn->setFocusPolicy(Qt::TabFocus);
  m_workspaceOverflowBtn->setToolButtonStyle(Qt::ToolButtonIconOnly);
  m_workspaceOverflowBtn->setIcon(PaleoIcons::qgisTheme(QStringLiteral("grid.svg")));
  m_workspaceOverflowBtn->setIconSize(QSize(16, 16));
  m_workspaceOverflowBtn->setFixedSize(24, 24);
  m_workspaceOverflowBtn->setPopupMode(QToolButton::InstantPopup);
  m_workspaceOverflowBtn->setToolTip(tr("工作区控制（组合、导航、选中、专注）"));
  m_workspaceOverflowBtn->setAccessibleName(tr("工作区控制"));
  m_workspaceOverflowBtn->setVisible(false);
  m_workspaceOverflowMenu = new QMenu(m_workspaceOverflowBtn);
  m_workspaceOverflowMenu->setObjectName(QStringLiteral("workbenchWorkspaceOverflowMenu"));
  connect(m_workspaceOverflowMenu, &QMenu::aboutToShow, this, [this] {
    populateWorkspaceOverflowMenu();
  });
  m_workspaceOverflowBtn->setMenu(m_workspaceOverflowMenu);
  rootLayout->addWidget(m_workspaceOverflowBtn);
}

void WorkbenchContextToolbar::setWorkspaceControlsWidget(QWidget *widget) {
  if (m_workspaceControlsWidget == widget)
    return;
  if (m_workspaceControlsWidget && m_workspaceControlsLay) {
    m_workspaceControlsLay->removeWidget(m_workspaceControlsWidget.data());
    m_workspaceControlsWidget->hide();
  }
  m_workspaceControlsWidget = widget;
  m_workspaceControlsCompact = false;
  if (widget && m_workspaceControlsHost && m_workspaceControlsLay) {
    if (QWidget *oldParent = widget->parentWidget()) {
      if (QLayout *oldLay = oldParent->layout())
        oldLay->removeWidget(widget);
    }
    widget->setParent(m_workspaceControlsHost);
    m_workspaceControlsLay->addWidget(widget);
    widget->show();
    connect(widget, &QObject::destroyed, this, [this] {
      m_workspaceControlsCompact = false;
      if (m_workspaceControlsHost)
        m_workspaceControlsHost->setVisible(false);
      if (m_workspaceOverflowBtn)
        m_workspaceOverflowBtn->setVisible(false);
      syncWorkspaceControlsDivider();
    });
  }
  if (m_workspaceControlsHost)
    m_workspaceControlsHost->setVisible(widget != nullptr);
  if (m_workspaceOverflowBtn)
    m_workspaceOverflowBtn->setVisible(false);
  syncWorkspaceControlsCompact();
  syncWorkspaceControlsDivider();
  syncLeftHostSize();
}

void WorkbenchContextToolbar::setFocusMode(bool focused) {
  if (m_focusMode == focused)
    return;
  m_focusMode = focused;
  if (m_leftHost)
    m_leftHost->setVisible(!focused);
  syncWorkspaceControlsCompact();
  syncWorkspaceControlsDivider();
  if (!focused)
    syncLeftHostSize();
}

void WorkbenchContextToolbar::populateWorkspaceOverflowMenu() {
  if (!m_workspaceOverflowMenu)
    return;
  m_workspaceOverflowMenu->clear();
  if (!m_workspaceControlsWidget)
    return;
  QLayout *lay = m_workspaceControlsWidget->layout();
  if (!lay)
    return;
  for (int i = 0; i < lay->count(); ++i) {
    auto *b = qobject_cast<QToolButton *>(lay->itemAt(i)->widget());
    if (!b)
      continue;
    if (QMenu *sub = b->menu()) {
      QAction *subAct = m_workspaceOverflowMenu->addMenu(sub);
      subAct->setIcon(b->icon());
      subAct->setText(b->text());
    } else {
      QAction *act = m_workspaceOverflowMenu->addAction(b->icon(), b->text());
      act->setCheckable(b->isCheckable());
      act->setChecked(b->isChecked());
      act->setEnabled(b->isEnabled());
      act->setToolTip(b->toolTip());
      connect(act, &QAction::triggered, b, &QToolButton::click);
    }
  }
}

void WorkbenchContextToolbar::syncWorkspaceControlsCompact() {
  if (!m_workspaceControlsHost || !m_workspaceOverflowBtn || !m_leftScroll)
    return;
  if (!m_workspaceControlsWidget) {
    m_workspaceControlsCompact = false;
    m_workspaceControlsHost->setVisible(false);
    m_workspaceOverflowBtn->setVisible(false);
    return;
  }
  const int vpW = m_leftScroll->viewport()->width();
  const int fullW = m_workspaceControlsWidget->sizeHint().width();
  const int compactW = m_workspaceOverflowBtn->sizeHint().width();
  const int leftHintW = (!m_focusMode && m_leftHost && !m_leftHost->isHidden())
                            ? m_leftHost->sizeHint().width()
                            : 0;
  const int vpIfFull = m_workspaceControlsCompact ? (vpW - qMax(0, fullW - compactW)) : vpW;
  const bool needCompact = !m_focusMode && leftHintW > 0 && vpIfFull > 0 && leftHintW > vpIfFull;
  if (needCompact != m_workspaceControlsCompact ||
      m_workspaceControlsHost->isHidden() == !needCompact ||
      m_workspaceOverflowBtn->isHidden() == needCompact) {
    m_workspaceControlsCompact = needCompact;
    m_workspaceControlsHost->setVisible(!needCompact);
    m_workspaceOverflowBtn->setVisible(needCompact);
    if (QLayout *outer = layout()) {
      outer->invalidate();
      outer->activate();
    }
  }
}

void WorkbenchContextToolbar::syncWorkspaceControlsDivider() {
  if (!m_workspaceControlsDivider)
    return;
  const bool hasControls = (m_workspaceControlsHost && !m_workspaceControlsHost->isHidden()) ||
                           (m_workspaceOverflowBtn && !m_workspaceOverflowBtn->isHidden());
  const bool hasLeftTools =
      (m_spatialSlot && !m_spatialSlot->isHidden()) ||
      (m_mapToolsHost && !m_mapToolsHost->isHidden()) ||
      (m_editToolsHost && !m_editToolsHost->isHidden()) ||
      (m_stratToolsHost && !m_stratToolsHost->isHidden()) ||
      (m_viewToolsStack && !m_viewToolsStack->isHidden()) ||
      (m_pluginToolsHost && !m_pluginToolsHost->isHidden()) ||
      (m_moreBtn && !m_moreBtn->isHidden());
  m_workspaceControlsDivider->setVisible(!m_focusMode && hasControls && hasLeftTools);
}

QToolButton *WorkbenchContextToolbar::addCompactMenuButton(const QString &text,
                                                           const QString &objName,
                                                           const QList<QAction *> &actions,
                                                           QHBoxLayout *lay,
                                                           QWidget *parent) {
  if (actions.isEmpty())
    return nullptr;
  auto *btn = new QToolButton(parent);
  btn->setObjectName(objName);
  btn->setAutoRaise(true);
  btn->setText(text);
  btn->setToolTip(text);
  btn->setFont(PaleoTheme::bodyFont(PaleoTheme::tokens().labelPt));
  btn->setFixedHeight(24);
  btn->setPopupMode(QToolButton::InstantPopup);
  QIcon firstIcon;
  for (QAction *a : actions) {
    if (a && !a->icon().isNull()) {
      firstIcon = a->icon();
      break;
    }
  }
  if (!firstIcon.isNull()) {
    btn->setIcon(firstIcon);
    btn->setIconSize(QSize(16, 16));
    btn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  }
  auto *menu = new QMenu(btn);
  menu->setToolTipsVisible(true);
  for (QAction *a : actions)
    menu->addAction(a);
  btn->setMenu(menu);
  lay->addWidget(btn);
  return btn;
}

void WorkbenchContextToolbar::applyDefaultMenuIcons() {
  const auto setMenuIcon = [](QToolButton *btn, const char *svgName) {
    if (!btn)
      return;
    const QIcon icon = PaleoIcons::qgisTheme(QString::fromLatin1(svgName));
    if (icon.isNull())
      return;
    btn->setIcon(icon);
    btn->setIconSize(QSize(16, 16));
    btn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  };
  setMenuIcon(qobject_cast<QToolButton *>(m_historyMenuBtn.data()), "mActionHistory.svg");
  setMenuIcon(m_composeChainMenuBtn.data(), "processingModel.svg");
  setMenuIcon(findChild<QToolButton *>(QStringLiteral("workbenchSingleFactorMenuBtn")), "processingModel.svg");
  setMenuIcon(findChild<QToolButton *>(QStringLiteral("workbenchStratViewBtn")), "mActionSettings.svg");
  setMenuIcon(findChild<QToolButton *>(QStringLiteral("workbenchGeometryMenuBtn")), "mActionReshape.svg");
  setMenuIcon(findChild<QToolButton *>(QStringLiteral("workbenchClipboardMenuBtn")), "mActionEditCopy.svg");
}

void WorkbenchContextToolbar::syncEditButtonsCompact() {
  if (!m_editToolsHost || m_editToolsHost->isHidden() || !m_leftScroll || !m_leftHost)
    return;
  const int vpW = m_leftScroll->viewport()->width();
  if (vpW <= 0)
    return;
  static const char *const kCompactOrder[] = {
      "workbenchClipboardMenuBtn",
      "workbenchDeleteMenuBtn",
      "workbenchMoveMenuBtn",
      "workbenchMergeMenuBtn",
      "workbenchSplitMenuBtn",
      "workbenchGeometryMenuBtn",
      "workbenchVertexMenuBtn",
      "workbenchFaciesMenuBtn",
      "workbenchAddFeatureMenuBtn",
  };
  const auto relayoutLeft = [this] {
    if (m_editToolsLay) {
      m_editToolsLay->invalidate();
      m_editToolsLay->activate();
    }
    if (QLayout *lay = m_leftHost->layout()) {
      lay->invalidate();
      lay->activate();
    }
  };
  for (const char *name : kCompactOrder) {
    if (auto *b = m_editToolsHost->findChild<QToolButton *>(QLatin1String(name));
        b && !b->icon().isNull()) {
      b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    }
  }
  relayoutLeft();
  for (const char *name : kCompactOrder) {
    if (m_leftHost->sizeHint().width() <= vpW)
      break;
    if (auto *b = m_editToolsHost->findChild<QToolButton *>(QLatin1String(name));
        b && !b->icon().isNull()) {
      b->setToolButtonStyle(Qt::ToolButtonIconOnly);
      relayoutLeft();
    }
  }
}

} // namespace paleo::chrome
