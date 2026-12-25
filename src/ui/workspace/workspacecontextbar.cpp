// 层：视图
#include "ui/workspace/workspacecontextbar.h"
#include "ui/workspace/workspacestatusbar.h"

#include "ui/host/ipaleoview.h"
#include "ui/paleotheme.h"

#include <QDynamicPropertyChangeEvent>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QStackedWidget>

WorkspaceContextBar::WorkspaceContextBar(QWidget *parent) : QWidget(parent) {
  setObjectName(QStringLiteral("workspaceContextBar"));
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);

  m_layout = new QHBoxLayout(this);
  m_layout->setContentsMargins(PaleoTheme::tokens().spacingSm, 0,
                               PaleoTheme::tokens().spacingSm, 0);
  m_layout->setSpacing(PaleoTheme::tokens().spacingXs);

  m_viewBadge = PaleoTheme::capsuleLabel(QString(), PaleoTheme::CapsuleKind::Neutral, this, true);
  m_viewBadge->setObjectName(QStringLiteral("workspaceContextViewBadge"));
  m_viewBadge->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
  m_viewBadge->setVisible(false);

  m_toolsStack = new QStackedWidget(this);
  m_toolsStack->setObjectName(QStringLiteral("workspaceContextToolsStack"));
  m_toolsStack->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
  m_toolsStack->setVisible(false);

  m_modePill = PaleoTheme::capsuleLabel(QString(), PaleoTheme::CapsuleKind::Neutral, this, true);
  m_modePill->setObjectName(QStringLiteral("workspaceEditModePill"));
  m_modePill->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
  m_modePill->setVisible(false);

  m_channelPill = new LinkageChannelPill(this);
  m_channelPill->setObjectName(QStringLiteral("workspaceContextChannelPill"));
  m_channelPill->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
  m_channelPill->setVisible(false);
  connect(m_channelPill, &LinkageChannelPill::channelSelected,
          this, &WorkspaceContextBar::linkageChannelSelected);

  m_spacer = new QWidget(this);
  m_spacer->setObjectName(QStringLiteral("workspaceContextSpacer"));
  m_spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);

  m_layout->addWidget(m_viewBadge, 0, Qt::AlignVCenter);
  m_layout->addWidget(m_toolsStack, 0, Qt::AlignVCenter);
  m_layout->addWidget(m_spacer, 1);
  m_layout->addWidget(m_channelPill, 0, Qt::AlignVCenter);
  m_layout->addWidget(m_modePill, 0, Qt::AlignVCenter);

  applyViewBadgeStyle();
  syncHeightConstraint();
  updateBarVisibility();
}

void WorkspaceContextBar::setStratigraphicBar(QWidget *bar) {
  if (m_stratBar == bar) {
    return;
  }
  if (m_stratBar) {
    m_stratBar->removeEventFilter(this);
    m_layout->removeWidget(m_stratBar);
  }
  m_stratBar = bar;
  if (m_stratBar) {
    m_stratBar->setParent(this);
    m_stratBar->installEventFilter(this);
    m_layout->insertWidget(2, m_stratBar, 1);
  }
  syncHeightConstraint();
  updateBarVisibility();
}

void WorkspaceContextBar::setProjectReadOnly(bool readOnly) {
  if (m_readOnly == readOnly) {
    return;
  }
  m_readOnly = readOnly;
  updateModePill();
  syncHeightConstraint();
  updateBarVisibility();
}

void WorkspaceContextBar::setLinkageChannel(paleo::workspace::LinkageChannel channel) {
  if (m_channelPill) {
    m_channelPill->setChannel(channel);
  }
}

void WorkspaceContextBar::selectLinkageChannel(paleo::workspace::LinkageChannel channel) {
  setLinkageChannel(channel);
  emit linkageChannelSelected(channel);
}

void WorkspaceContextBar::setActiveContext(const QString &viewTypeId,
                                           const QString &viewLabel,
                                           bool showStratigraphicContext,
                                           bool editing,
                                           paleo::workspace::IPaleoView *activeView) {
  m_activeViewTypeId = viewTypeId;
  m_editing = editing;

  const bool showBadge = !viewLabel.trimmed().isEmpty();
  m_viewBadge->setText(viewLabel);
  m_viewBadge->setVisible(showBadge);
  if (m_channelPill) {
    m_channelPill->setVisible(showBadge);
  }

  QWidget *toolWidget = nullptr;
  if (activeView) {
    const QString instanceId = activeView->viewInstanceId();
    toolWidget = m_cachedTools.value(instanceId).data();
    if (!toolWidget && !instanceId.isEmpty()) {
      toolWidget = activeView->createContextToolWidget(m_toolsStack);
      if (toolWidget) {
        m_toolsStack->addWidget(toolWidget);
        m_cachedTools.insert(instanceId, toolWidget);
      }
    }
  }
  if (toolWidget) {
    m_toolsStack->setCurrentWidget(toolWidget);
    m_toolsStack->setVisible(true);
  } else {
    m_toolsStack->setVisible(false);
  }

  if (m_stratBar) {
    m_stratBar->setVisible(showStratigraphicContext);
  }
  if (m_spacer) {
    m_spacer->setVisible(!showStratigraphicContext || !m_stratBar);
  }

  updateModePill();
  syncHeightConstraint();
  updateBarVisibility();
}

void WorkspaceContextBar::clearCachedViewTools(const QString &viewInstanceId) {
  const auto it = m_cachedTools.find(viewInstanceId);
  if (it == m_cachedTools.end()) {
    return;
  }
  QWidget *w = it.value().data();
  m_cachedTools.erase(it);
  if (w) {
    m_toolsStack->removeWidget(w);
    w->deleteLater();
  }
  if (m_toolsStack->count() == 0) {
    m_toolsStack->setVisible(false);
  }
  updateBarVisibility();
}

bool WorkspaceContextBar::isStratigraphicBarVisible() const {
  return m_stratBar && !m_stratBar->isHidden();
}

void WorkspaceContextBar::updateModePill() {
  if (m_readOnly) {
    m_modePill->setText(tr("只读"));
    m_modePill->setToolTip(tr("当前工程为只读状态，视图写入工具已禁用"));
    applyModePillStyle(true, false);
    m_modePill->setVisible(true);
  } else if (m_editing) {
    m_modePill->setText(tr("编辑中"));
    m_modePill->setToolTip(tr("当前视图处于编辑状态，按 Ctrl+S 保存修改"));
    applyModePillStyle(false, true);
    m_modePill->setVisible(true);
  } else {
    m_modePill->setVisible(false);
  }
}

void WorkspaceContextBar::setSuppressedByShell(bool suppressed) {
  if (m_suppressedByShell == suppressed) {
    return;
  }
  m_suppressedByShell = suppressed;
  updateBarVisibility();
}

void WorkspaceContextBar::updateBarVisibility() {
  if (m_suppressedByShell) {
    setVisible(false);
    return;
  }
  const bool anyVisible = !m_viewBadge->isHidden() ||
                          !m_toolsStack->isHidden() ||
                          (m_channelPill && !m_channelPill->isHidden()) ||
                          (m_stratBar && !m_stratBar->isHidden()) ||
                          !m_modePill->isHidden();
  setVisible(anyVisible);
}

bool WorkspaceContextBar::eventFilter(QObject *watched, QEvent *event) {
  if (watched == m_stratBar && event &&
      event->type() == QEvent::DynamicPropertyChange) {
    const auto *propEvent = static_cast<QDynamicPropertyChangeEvent *>(event);
    if (propEvent->propertyName() == QByteArrayLiteral("paleo.wrapped")) {
      syncHeightConstraint();
    }
  }
  return QWidget::eventFilter(watched, event);
}

void WorkspaceContextBar::syncHeightConstraint() {
  const bool allowMultiRow =
      m_stratBar && !m_stratBar->isHidden() &&
      m_stratBar->property("paleo.wrapped").toBool();
  // DESIGN.md §Layout 4: single-row 32px contextual strip; relax only when
  // SubIntervalSelectorBar wraps into two rows on narrow viewports.
  setMaximumHeight(allowMultiRow ? QWIDGETSIZE_MAX : PaleoTheme::tokens().spacingXl);
}

void WorkspaceContextBar::applyViewBadgeStyle() {
  PaleoTheme::applyThemedStyleSheet(m_viewBadge, [] {
    return PaleoTheme::capsuleStyleSheet(PaleoTheme::CapsuleKind::Neutral);
  });
}

void WorkspaceContextBar::applyModePillStyle(bool readOnly, bool editing) {
  const auto kind = readOnly ? PaleoTheme::CapsuleKind::Neutral
                             : (editing ? PaleoTheme::CapsuleKind::Warning
                                        : PaleoTheme::CapsuleKind::Neutral);
  m_modePill->setProperty("capsuleKind", static_cast<int>(kind));
  PaleoTheme::applyThemedStyleSheet(m_modePill, [kind] {
    return PaleoTheme::capsuleStyleSheet(kind);
  });
}
