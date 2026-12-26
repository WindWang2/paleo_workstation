// 层：视图
#include "workbenchsidebar.h"

#include "ui/paleoicons.h"
#include "ui/paleotheme.h"

#include <QAction>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QSplitter>
#include <QStackedWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <utility>

namespace paleo::chrome {
namespace {

constexpr int kDefaultWidth = 240;
constexpr int kHeaderHeight = 32;
constexpr int kSectionHeight = 26;
constexpr int kTaskRowHeight = 28;
constexpr int kIconPx = 16;

struct ModuleMeta {
  const char *id;
  const char *title;
};

const ModuleMeta kModuleOrder[] = {
    {"data", QT_TRANSLATE_NOOP("WorkbenchSidebar", "数据")},
    {"correlation", QT_TRANSLATE_NOOP("WorkbenchSidebar", "地层")},
    {"predict", QT_TRANSLATE_NOOP("WorkbenchSidebar", "单井")},
    {"seismic", QT_TRANSLATE_NOOP("WorkbenchSidebar", "地震")},
    {"compose", QT_TRANSLATE_NOOP("WorkbenchSidebar", "编图")},
};

QString moduleTitleFor(const QString &moduleId) {
  for (const auto &m : kModuleOrder) {
    if (moduleId == QLatin1String(m.id))
      return QCoreApplication::translate("WorkbenchSidebar", m.title);
  }
  return moduleId;
}

void clearBox(QLayout *lay) {
  if (!lay)
    return;
  while (QLayoutItem *it = lay->takeAt(0)) {
    delete it->widget();
    delete it;
  }
}

QWidget *makeSectionHeader(const QString &text, QWidget *parent) {
  const auto &t = PaleoTheme::tokens();
  auto *w = new QWidget(parent);
  w->setFixedHeight(kSectionHeight);
  auto *h = new QHBoxLayout(w);
  h->setContentsMargins(t.spacingSm, 0, t.spacingSm, 0);
  auto *lbl = new QLabel(text, w);
  PaleoTheme::styleSectionTitle(lbl);
  h->addWidget(lbl);
  h->addStretch(1);
  return w;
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

  m_titleLabel = new QLabel(moduleTitleFor(m_activeModule), header);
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

  root->addWidget(header);
  root->addWidget(new ChromeDivider(Qt::Horizontal, this));

  auto *split = new QSplitter(Qt::Vertical, this);
  split->setObjectName(QStringLiteral("workbenchSidebarSplitter"));
  split->setChildrenCollapsible(false);
  split->setHandleWidth(t.spacingXs);

  m_moduleStack = new QStackedWidget(split);
  m_moduleStack->setObjectName(QStringLiteral("workbenchSidebarStack"));
  for (const auto &m : kModuleOrder) {
    const QString id = QString::fromLatin1(m.id);
    auto *page = new QWidget(m_moduleStack);
    page->setObjectName(QStringLiteral("workbenchSidebarPage.") + id);
    auto *pv = new QVBoxLayout(page);
    pv->setContentsMargins(0, 0, 0, 0);
    pv->setSpacing(0);
    if (id == QLatin1String("data")) {
      m_dataListSlot = new QWidget(page);
      m_dataListLay = new QVBoxLayout(m_dataListSlot);
      m_dataListLay->setContentsMargins(0, 0, 0, 0);
      m_dataListLay->setSpacing(0);
      pv->addWidget(m_dataListSlot, 1);
    }
    pv->addWidget(makeSectionHeader(tr("任务"), page));
    auto *tasksHost = new QWidget(page);
    auto *tasksLay = new QVBoxLayout(tasksHost);
    tasksLay->setContentsMargins(0, 0, 0, 0);
    tasksLay->setSpacing(0);
    pv->addWidget(tasksHost, id == QLatin1String("data") ? 0 : 1);
    m_pages.insert(id, page);
    m_taskListLays.insert(id, tasksLay);
    m_moduleStack->addWidget(page);
  }
  split->addWidget(m_moduleStack);

  auto *lower = new QWidget(split);
  lower->setObjectName(QStringLiteral("workbenchSidebarOutline"));
  auto *lv = new QVBoxLayout(lower);
  lv->setContentsMargins(0, 0, 0, 0);
  lv->setSpacing(0);
  lv->addWidget(makeSectionHeader(tr("视图内容"), lower));
  lv->addWidget(new ChromeDivider(Qt::Horizontal, lower));
  auto *outlineHost = new QWidget(lower);
  m_outlineLay = new QVBoxLayout(outlineHost);
  m_outlineLay->setContentsMargins(0, 0, 0, 0);
  m_outlineLay->setSpacing(0);
  lv->addWidget(outlineHost, 1);
  split->addWidget(lower);
  split->setStretchFactor(0, 3);
  split->setStretchFactor(1, 2);

  root->addWidget(split, 1);
  setActiveModule(m_activeModule);
}

int WorkbenchSidebar::moduleIndex(const QString &moduleId) const {
  int i = 0;
  for (const auto &m : kModuleOrder) {
    if (moduleId == QLatin1String(m.id))
      return i;
    ++i;
  }
  return 0;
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
  rebuildModulePages(bridge);
  setActiveModule(m_activeModule);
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
    } else if (cp.shellGroup == QLatin1String("data.list")) {
      m_dataListActions.append(act);
      auto *btn = new QToolButton(m_headerActionsHost);
      btn->setDefaultAction(act);
      btn->setAutoRaise(true);
      btn->setFixedSize(PaleoTheme::tokens().spacingLg, PaleoTheme::tokens().spacingLg);
      btn->setIconSize(QSize(kIconPx, kIconPx));
      btn->setToolButtonStyle(Qt::ToolButtonIconOnly);
      m_headerActionsLay->addWidget(btn);
    } else {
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

void WorkbenchSidebar::applyTaskItemState(QListWidgetItem *item) {
  if (!item)
    return;
  const QString cmdId = item->data(Qt::UserRole).toString();
  bool enabled = true;
  QString reason;
  if (m_bridge.queryState && !cmdId.isEmpty()) {
    const auto st = m_bridge.queryState(cmdId);
    enabled = st.enabled;
    reason = st.reason;
  }
  Qt::ItemFlags flags = item->flags();
  if (enabled)
    flags |= Qt::ItemIsEnabled | Qt::ItemIsSelectable;
  else
    flags &= ~(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
  item->setFlags(flags);
  PaleoTheme::setItemTextColor(item, enabled ? PaleoTheme::ItemTextColor::Normal
                                             : PaleoTheme::ItemTextColor::Muted);
  const QString baseTip = item->data(Qt::UserRole + 2).toString();
  item->setToolTip((!enabled && !reason.isEmpty()) ? reason : baseTip);
  if (!enabled && item->listWidget() && item->listWidget()->currentItem() == item)
    item->listWidget()->setCurrentItem(nullptr);
}

void WorkbenchSidebar::rebuildModulePages(const WorkbenchCommandBridge &bridge) {
  m_taskItems.clear();
  for (auto it = m_taskListLays.cbegin(); it != m_taskListLays.cend(); ++it)
    clearBox(it.value());

  const auto items = paleo::command::CommandPlacementRegistry::forShellSurface(
      paleo::command::ShellSidebarTask);
  QHash<QString, QListWidget *> listsByModule;

  for (const auto &cp : items) {
    QString mod = cp.moduleId;
    if (!m_taskListLays.contains(mod))
      mod = QStringLiteral("compose");
    QListWidget *list = listsByModule.value(mod);
    if (!list) {
      list = new QListWidget(m_pages.value(mod));
      list->setObjectName(QStringLiteral("workbenchTaskList.") + mod);
      list->setFrameShape(QFrame::NoFrame);
      list->setIconSize(QSize(kIconPx, kIconPx));
      list->setUniformItemSizes(true);
      connect(list, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        if (!item || !(item->flags() & Qt::ItemIsEnabled))
          return;
        const QString cmdId = item->data(Qt::UserRole).toString();
        if (m_bridge.queryState && !m_bridge.queryState(cmdId).enabled)
          return;
        const bool isPrimary = item->data(Qt::UserRole + 1).toBool();
        if (isPrimary) {
          emit taskSelected(cmdId, item->text(), true);
        } else if (m_bridge.trigger) {
          m_bridge.trigger(cmdId, {});
        }
      });
      m_taskListLays.value(mod)->addWidget(list, 1);
      listsByModule.insert(mod, list);
    }
    QAction *act = makeCommandAction(cp, bridge, list);
    m_actions.append(act);
    auto *it = new QListWidgetItem(act->icon(), act->text(), list);
    it->setData(Qt::UserRole, cp.commandId);
    it->setData(Qt::UserRole + 1, cp.primaryRun);
    it->setData(Qt::UserRole + 2, resolveCommandTooltip(cp));
    it->setSizeHint(QSize(0, kTaskRowHeight));
    m_taskItems.append(it);
    applyTaskItemState(it);
  }
  if (auto *dataList = listsByModule.value(QStringLiteral("data"))) {
    dataList->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    dataList->setFixedHeight(qMax(kTaskRowHeight, dataList->count() * kTaskRowHeight + 4));
  }
}

void WorkbenchSidebar::syncCommandStates(const WorkbenchCommandBridge &bridge) {
  m_bridge = bridge;
  for (QAction *act : m_actions)
    syncCommandActionState(act, bridge);
  for (QListWidgetItem *item : m_taskItems)
    applyTaskItemState(item);
}

void WorkbenchSidebar::setActiveModule(const QString &moduleId) {
  const QString target = moduleId == QLatin1String("constraint") ? QStringLiteral("predict")
                         : moduleId == QLatin1String("validate") ? QStringLiteral("compose")
                                                                 : moduleId;
  m_activeModule = m_pages.contains(target) ? target : QStringLiteral("data");
  if (m_titleLabel)
    m_titleLabel->setText(moduleTitleFor(m_activeModule));
  if (m_moduleStack)
    m_moduleStack->setCurrentIndex(moduleIndex(m_activeModule));
  const bool isData = m_activeModule == QLatin1String("data");
  if (m_importBtn)
    m_importBtn->setVisible(isData);
  if (m_headerActionsHost)
    m_headerActionsHost->setVisible(isData);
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

void WorkbenchSidebar::setOutlineWidget(QWidget *widget) {
  if (m_outlineWidget == widget || !m_outlineLay)
    return;
  if (m_outlineWidget) {
    m_outlineLay->removeWidget(m_outlineWidget);
    m_outlineWidget->hide();
  }
  m_outlineWidget = widget;
  if (m_outlineWidget) {
    m_outlineWidget->setParent(m_outlineLay->parentWidget());
    m_outlineLay->addWidget(m_outlineWidget, 1);
    m_outlineWidget->show();
  }
}

} // namespace paleo::chrome
