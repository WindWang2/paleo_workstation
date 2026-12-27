// 层：视图
#include "workbenchsidebar.h"

#include "ui/paleoicons.h"
#include "ui/paleotheme.h"

#include <QAction>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QToolButton>
#include <QVBoxLayout>

#include <utility>

namespace paleo::chrome {
namespace {

constexpr int kDefaultWidth = 240;
constexpr int kHeaderHeight = 32;
constexpr int kIconPx = 16;

void clearBox(QLayout *lay) {
  if (!lay)
    return;
  while (QLayoutItem *it = lay->takeAt(0)) {
    delete it->widget();
    delete it;
  }
}

} // namespace

WorkbenchSidebar::WorkbenchSidebar(QWidget *parent) : ChromePanel(Surface::Surface, parent) {
  setObjectName(QStringLiteral("workbenchSidebar"));
  setBorderEdges(Qt::RightEdge);
  setMinimumWidth(kDefaultWidth);

  const auto &t = PaleoTheme::tokens();
  auto *root = new QVBoxLayout(this);
  root->setContentsMargins(0, 0, 0, 0);
  root->setSpacing(0);

  auto *header = new QWidget(this);
  header->setObjectName(QStringLiteral("workbenchSidebarHeader"));
  header->setFixedHeight(kHeaderHeight);
  auto *hl = new QHBoxLayout(header);
  hl->setContentsMargins(t.spacingSm, 0, t.spacingXs, 0);
  hl->setSpacing(t.spacingXs);

  m_titleLabel = new QLabel(tr("工区数据"), header);
  m_titleLabel->setObjectName(QStringLiteral("workbenchSidebarTitle"));
  QFont tf = PaleoTheme::bodyFont(t.bodyPt);
  tf.setWeight(QFont::DemiBold);
  m_titleLabel->setFont(tf);
  hl->addWidget(m_titleLabel, 1);

  m_headerActionsHost = new QWidget(header);
  m_headerActionsLay = new QHBoxLayout(m_headerActionsHost);
  m_headerActionsLay->setContentsMargins(0, 0, 0, 0);
  m_headerActionsLay->setSpacing(t.spacingXs);
  hl->addWidget(m_headerActionsHost);

  m_importBtn = new QToolButton(header);
  m_importBtn->setObjectName(QStringLiteral("workbenchImportButton"));
  m_importBtn->setAutoRaise(true);
  m_importBtn->setText(tr("导入"));
  m_importBtn->setAccessibleName(tr("导入数据菜单"));
  m_importBtn->setFont(PaleoTheme::bodyFont(t.labelPt));
  m_importBtn->setFixedHeight(t.spacingLg);
  m_importBtn->setPopupMode(QToolButton::InstantPopup);
  m_importMenu = new QMenu(m_importBtn);
  m_importMenu->setObjectName(QStringLiteral("workbenchImportMenu"));
  m_importMenu->setToolTipsVisible(true);
  connect(m_importMenu, &QMenu::aboutToShow, this, [this] { syncCommandStates(m_bridge); });
  m_importBtn->setMenu(m_importMenu);
  hl->addWidget(m_importBtn);

  m_collapseBtn = new QToolButton(header);
  m_collapseBtn->setObjectName(QStringLiteral("workbenchSidebarCollapseButton"));
  m_collapseBtn->setAutoRaise(true);
  m_collapseBtn->setFixedSize(t.spacingLg, t.spacingLg);
  m_collapseBtn->setIconSize(QSize(kIconPx, kIconPx));
  m_collapseBtn->setIcon(PaleoIcons::shellIcon(QStringLiteral("navigation/chevron-left"), kIconPx));
  m_collapseBtn->setToolTip(tr("收起工区数据栏"));
  m_collapseBtn->setAccessibleName(tr("收起工区数据栏"));
  connect(m_collapseBtn, &QToolButton::clicked, this, &WorkbenchSidebar::collapseRequested);
  hl->addWidget(m_collapseBtn);

  root->addWidget(header);
  root->addWidget(new ChromeDivider(Qt::Horizontal, this));

  m_dataListSlot = new QWidget(this);
  m_dataListSlot->setObjectName(QStringLiteral("workbenchDataListSlot"));
  m_dataListLay = new QVBoxLayout(m_dataListSlot);
  m_dataListLay->setContentsMargins(0, 0, 0, 0);
  m_dataListLay->setSpacing(0);
  root->addWidget(m_dataListSlot, 1);
}

void WorkbenchSidebar::rebuildCommands(const WorkbenchCommandBridge &bridge) {
  m_bridge = bridge;
  if (m_importMenu)
    m_importMenu->clear();
  clearBox(m_headerActionsLay);
  for (QAction *act : std::as_const(m_actions))
    if (act && act->parent() == this) delete act;
  m_actions.clear();
  m_dataListActions.clear();
  rebuildHeaderActions(bridge);
}

void WorkbenchSidebar::rebuildHeaderActions(const WorkbenchCommandBridge &bridge) {
  m_importMenu->clear();
  clearBox(m_headerActionsLay);

  const auto items = paleo::command::CommandPlacementRegistry::forShellSurface(
      paleo::command::ShellSidebarAction);
  for (const auto &cp : items) {
    QAction *act = makeCommandAction(cp, bridge, this);
    m_actions.append(act);
    if (cp.shellGroup.startsWith(QLatin1String("data.import"))) {
      m_importMenu->addAction(act);
    } else {
      if (cp.shellGroup == QLatin1String("data.list"))
        m_dataListActions.append(act);
      auto *btn = new QToolButton(m_headerActionsHost);
      btn->setDefaultAction(act);
      btn->setAutoRaise(true);
      btn->setFixedSize(PaleoTheme::tokens().spacingLg, PaleoTheme::tokens().spacingLg);
      btn->setIconSize(QSize(kIconPx, kIconPx));
      btn->setToolButtonStyle(Qt::ToolButtonIconOnly);
      m_headerActionsLay->addWidget(btn);
    }
  }
}

void WorkbenchSidebar::syncCommandStates(const WorkbenchCommandBridge &bridge) {
  m_bridge = bridge;
  for (QAction *act : m_actions)
    syncCommandActionState(act, bridge);
}

void WorkbenchSidebar::setActiveModule(const QString &moduleId) {
  m_activeModule = moduleId == QLatin1String("constraint") ? QStringLiteral("predict")
                   : moduleId == QLatin1String("validate") ? QStringLiteral("compose")
                   : moduleId.isEmpty()                    ? QStringLiteral("data")
                                                           : moduleId;
}

void WorkbenchSidebar::setDataListWidget(QWidget *widget) {
  if (m_dataListWidget == widget || !m_dataListLay)
    return;
  if (m_dataListWidget) {
    m_dataListLay->removeWidget(m_dataListWidget);
    m_dataListWidget->hide();
  }
  m_dataListWidget = widget;
  if (m_dataListWidget) {
    m_dataListWidget->setParent(m_dataListSlot);
    m_dataListLay->addWidget(m_dataListWidget, 1);
    m_dataListWidget->show();
  }
}

} // namespace paleo::chrome
