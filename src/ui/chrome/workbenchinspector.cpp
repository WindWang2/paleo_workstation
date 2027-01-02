// 层：视图
#include "workbenchinspector.h"
#include "../common/layouthelpers.h"

#include "ui/paleoicons.h"
#include "ui/paleotheme.h"

#include <QAction>
#include <QCoreApplication>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>

namespace paleo::chrome {
namespace {

constexpr int kMinWidth = 240;
constexpr int kHeaderHeight = 32;
constexpr int kTaskRowHeight = 28;
constexpr int kIconPx = 16;

constexpr const char *kTaskModules[] = {"data", "correlation", "predict", "seismic", "compose"};

void clearBox(QLayout *lay) {
  if (!lay)
    return;
  while (QLayoutItem *it = lay->takeAt(0)) {
    delete it->widget();
    delete it;
  }
}

void replaceSingleChild(QVBoxLayout *lay, QPointer<QWidget> &slot, QWidget *next, QWidget *host) {
  if (slot == next)
    return;
  if (slot) {
    lay->removeWidget(slot);
    slot->hide();
  }
  slot = next;
  if (slot) {
    slot->setParent(host);
    lay->addWidget(slot, 1);
    slot->show();
  }
}

} // namespace

WorkbenchInspector::WorkbenchInspector(QWidget *parent) : ChromePanel(Surface::Surface, parent) {
  setObjectName(QStringLiteral("workbenchInspector"));
  setBorderEdges(Qt::LeftEdge);
  setMinimumWidth(kMinWidth);

  const auto &t = PaleoTheme::tokens();
  auto *root = new QVBoxLayout(this);
  root->setContentsMargins(0, 0, 0, 0);
  root->setSpacing(0);

  auto *header = new QWidget(this);
  header->setObjectName(QStringLiteral("workbenchInspectorHeader"));
  header->setFixedHeight(kHeaderHeight);
  auto *hl = new QHBoxLayout(header);
  hl->setContentsMargins(t.spacingSm, 0, t.spacingXs, 0);
  hl->setSpacing(t.spacingXs);

  m_titleLabel = new QLabel(tr("检查器"), header);
  m_titleLabel->setObjectName(QStringLiteral("workbenchInspectorTitle"));
  QFont tf = PaleoTheme::bodyFont(t.bodyPt);
  tf.setWeight(QFont::DemiBold);
  m_titleLabel->setFont(tf);
  hl->addWidget(m_titleLabel, 1);

  auto *closeBtn = new QToolButton(header);
  closeBtn->setObjectName(QStringLiteral("workbenchInspectorCloseButton"));
  closeBtn->setAutoRaise(true);
  closeBtn->setFixedSize(t.spacingLg, t.spacingLg);
  closeBtn->setIconSize(QSize(kIconPx, kIconPx));
  closeBtn->setIcon(PaleoIcons::shellIcon(QStringLiteral("action/close-small"), kIconPx));
  closeBtn->setToolTip(tr("收起检查器"));
  closeBtn->setAccessibleName(tr("收起检查器"));
  connect(closeBtn, &QToolButton::clicked, this, &WorkbenchInspector::closeRequested);
  hl->addWidget(closeBtn);

  root->addWidget(header);
  root->addWidget(new ChromeDivider(Qt::Horizontal, this));

  m_tabs = new QTabWidget(this);
  m_tabs->setObjectName(QStringLiteral("workbenchInspectorTabs"));
  m_tabs->setDocumentMode(true);

  auto *viewsPage = new QWidget(m_tabs);
  m_viewsLay = new QVBoxLayout(viewsPage);
  m_viewsLay->setContentsMargins(0, 0, 0, 0);
  m_viewsLay->setSpacing(0);
  m_tabs->addTab(viewsPage, tr("视图"));

  auto *taskPage = new QWidget(m_tabs);
  auto *taskPageLay = new QVBoxLayout(taskPage);
  taskPageLay->setContentsMargins(0, 0, 0, 0);
  taskPageLay->setSpacing(0);
  auto *taskSplit = new QSplitter(Qt::Vertical, taskPage);
  taskSplit->setObjectName(QStringLiteral("workbenchInspectorTaskSplitter"));
  taskSplit->setChildrenCollapsible(false);
  taskSplit->setHandleWidth(t.spacingXs);

  m_taskStack = new QStackedWidget(taskSplit);
  m_taskStack->setObjectName(QStringLiteral("workbenchInspectorTaskStack"));
  m_taskStack->setMinimumHeight(0);
  for (const char *rawMod : kTaskModules) {
    const QString mod = QString::fromLatin1(rawMod);
    auto *mp = new QWidget(m_taskStack);
    auto *ml = new QVBoxLayout(mp);
    ml->setContentsMargins(0, 0, 0, 0);
    ml->setSpacing(0);
    m_taskPages.insert(mod, mp);
    m_taskListLays.insert(mod, ml);
    m_taskStack->addWidget(mp);
  }
  taskSplit->addWidget(m_taskStack);

  auto *taskParamBox = new QWidget(taskSplit);
  taskParamBox->setMinimumHeight(0);
  auto *taskLay = new QVBoxLayout(taskParamBox);
  taskLay->setContentsMargins(t.spacingSm, t.spacingSm, t.spacingSm, t.spacingSm);
  taskLay->setSpacing(t.spacingSm);
  m_taskTitleLabel = new QLabel(tr("选择任务以配置参数"), taskParamBox);
  m_taskTitleLabel->setObjectName(QStringLiteral("workbenchInspectorTaskTitle"));
  m_taskTitleLabel->setWordWrap(true);
  PaleoTheme::styleSectionTitle(m_taskTitleLabel);
  taskLay->addWidget(m_taskTitleLabel);

  struct BoundedScrollArea final : QScrollArea {
    using QScrollArea::QScrollArea;
    QSize minimumSizeHint() const override { return QSize(120, 80); }
    bool hasHeightForWidth() const override { return false; }
  };
  auto *taskScroll = new BoundedScrollArea(taskParamBox);
  taskScroll->setWidgetResizable(true);
  taskScroll->setFrameShape(QFrame::NoFrame);
  taskScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  taskScroll->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);

  m_taskHost = new QWidget(taskScroll);
  m_taskHost->setObjectName(QStringLiteral("workbenchInspectorTaskHost"));
  m_taskHost->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
  m_taskHost->installEventFilter(this);
  m_taskLay = new QVBoxLayout(m_taskHost);
  m_taskLay->setContentsMargins(0, 0, 0, 0);
  m_taskLay->setSpacing(0);
  taskScroll->setWidget(m_taskHost);
  taskLay->addWidget(taskScroll, 1);

  m_runBtn = new QPushButton(tr("运行任务"), taskParamBox);
  m_runBtn->setObjectName(QStringLiteral("workbenchInspectorRunButton"));
  m_runBtn->setDefault(true);
  m_runBtn->setEnabled(false);
  m_runBtn->setToolTip(tr("先在上方选择可执行任务"));
  connect(m_runBtn, &QPushButton::clicked, this, [this] {
    if (m_activeTaskCommandId.isEmpty())
      return;
    emit taskRunRequested(m_activeTaskCommandId);
    if (m_bridge.trigger)
      m_bridge.trigger(m_activeTaskCommandId, {});
  });
  taskLay->addLayout(paleo::ui::makeCompactActionRow({m_runBtn}));
  taskSplit->addWidget(taskParamBox);
  taskSplit->setStretchFactor(0, 2);
  taskSplit->setStretchFactor(1, 3);
  taskSplit->setSizes({200, 320});
  taskPageLay->addWidget(taskSplit, 1);
  m_tabs->addTab(taskPage, tr("任务"));

  auto *propsPage = new QWidget(m_tabs);
  m_propsLay = new QVBoxLayout(propsPage);
  m_propsLay->setContentsMargins(0, 0, 0, 0);
  m_propsLay->setSpacing(0);
  m_tabs->addTab(propsPage, tr("属性"));

  auto *evidPage = new QWidget(m_tabs);
  m_evidenceLay = new QVBoxLayout(evidPage);
  m_evidenceLay->setContentsMargins(0, 0, 0, 0);
  m_evidenceLay->setSpacing(0);
  m_tabs->addTab(evidPage, tr("证据"));

  auto *outlinePage = new QWidget(m_tabs);
  m_outlineLay = new QVBoxLayout(outlinePage);
  m_outlineLay->setContentsMargins(0, 0, 0, 0);
  m_outlineLay->setSpacing(0);
  m_tabs->addTab(outlinePage, tr("大纲"));
  m_tabs->setTabVisible(OutlineTab, false);
  m_tabs->setCurrentIndex(TaskTab);

  root->addWidget(m_tabs, 1);
}

void WorkbenchInspector::setTitleText(const QString &title) {
  if (m_titleLabel)
    m_titleLabel->setText(title.isEmpty() ? tr("检查器") : title);
}

void WorkbenchInspector::setCurrentTab(TabIndex tab) {
  if (m_tabs)
    m_tabs->setCurrentIndex(static_cast<int>(tab));
  if (tab == TaskTab)
    syncTaskParamsGeometry();
}

WorkbenchInspector::TabIndex WorkbenchInspector::currentTab() const {
  return m_tabs ? static_cast<TabIndex>(m_tabs->currentIndex()) : PropertiesTab;
}

void WorkbenchInspector::setViewsWidget(QWidget *widget) {
  if (m_viewsLay && m_tabs)
    replaceSingleChild(m_viewsLay, m_viewsWidget, widget, m_tabs->widget(ViewsTab));
}

IInspectorProvider::~IInspectorProvider() = default;

void WorkbenchInspector::setPropertiesWidget(QWidget *widget) {
  if (m_propsLay && m_tabs)
    replaceSingleChild(m_propsLay, m_propsWidget, widget, m_tabs->widget(PropertiesTab));
}

void WorkbenchInspector::setInspectorProvider(IInspectorProvider *provider) {
  m_defaultInspectorProvider = provider;
  // 插件提供者处于激活状态时只记录默认提供者，待其全部注销后再恢复。
  if (!m_pluginInspectors.isEmpty()) return;
  m_inspectorProvider = provider;
  setPropertiesWidget(provider ? provider->inspectorWidget() : nullptr);
  if (provider && !provider->title().isEmpty())
    setTitleText(provider->title());
}

int WorkbenchInspector::pluginInspectorIndex(const QString &providerId) const {
  for (int i = 0; i < m_pluginInspectors.size(); ++i) {
    if (m_pluginInspectors[i].providerId == providerId) return i;
  }
  return -1;
}

void WorkbenchInspector::applyActiveInspectorProvider() {
  IInspectorProvider *active = m_pluginInspectors.isEmpty()
                                  ? m_defaultInspectorProvider
                                  : m_pluginInspectors.last().provider;
  m_inspectorProvider = active;
  setPropertiesWidget(active ? active->inspectorWidget() : nullptr);
  if (active && !active->title().isEmpty())
    setTitleText(active->title());
}

bool WorkbenchInspector::registerInspectorProvider(const QString &providerId,
                                                  IInspectorProvider *provider) {
  if (providerId.isEmpty() || !provider || pluginInspectorIndex(providerId) >= 0)
    return false;
  QWidget *widget = provider->inspectorWidget();
  if (!widget) return false;
  for (const auto &entry : std::as_const(m_pluginInspectors)) {
    if (entry.provider == provider) return false;
  }
  m_pluginInspectors.append({providerId, provider, widget});
  connect(widget, &QObject::destroyed, this, [this, provider] {
    unregisterInspectorProvider(provider, false);
  });
  applyActiveInspectorProvider();
  return true;
}

bool WorkbenchInspector::unregisterInspectorProvider(const QString &providerId) {
  return unregisterInspectorProviderByIndex(pluginInspectorIndex(providerId), true);
}

bool WorkbenchInspector::unregisterInspectorProviderByIndex(int idx, bool widgetAlive) {
  if (idx < 0 || idx >= m_pluginInspectors.size()) return false;
  const PluginInspectorEntry entry = m_pluginInspectors.takeAt(idx);
  if (widgetAlive && entry.widget) {
    disconnect(entry.widget.data(), &QObject::destroyed, this, nullptr);
    // 控件仍由提供者持有：从属性页摘下并交还，避免随检查器一起析构。
    if (m_propsLay) m_propsLay->removeWidget(entry.widget.data());
    if (m_propsWidget == entry.widget) m_propsWidget = nullptr;
    entry.widget->hide();
    entry.widget->setParent(nullptr);
  }
  applyActiveInspectorProvider();
  return true;
}

bool WorkbenchInspector::unregisterInspectorProvider(IInspectorProvider *provider, bool widgetAlive) {
  if (!provider) return false;
  for (int i = 0; i < m_pluginInspectors.size(); ++i) {
    if (m_pluginInspectors[i].provider == provider)
      return unregisterInspectorProviderByIndex(i, widgetAlive);
  }
  return false;
}

bool WorkbenchInspector::hasInspectorProvider(const QString &providerId) const {
  return pluginInspectorIndex(providerId) >= 0;
}

QStringList WorkbenchInspector::registeredInspectorProviderIds() const {
  QStringList ids;
  for (const auto &entry : m_pluginInspectors) ids.append(entry.providerId);
  return ids;
}

void WorkbenchInspector::setTaskParamsWidget(QWidget *widget) {
  if (!m_taskLay || !m_taskHost || m_taskParamsWidget == widget)
    return;
  if (m_taskParamsWidget) {
    m_taskLay->removeWidget(m_taskParamsWidget);
    if (!widget || !widget->isAncestorOf(m_taskParamsWidget))
      m_taskParamsWidget->hide();
  }
  m_taskParamsWidget = widget;
  if (m_taskParamsWidget) {
    m_taskParamsWidget->setParent(m_taskHost);
    m_taskParamsWidget->setMinimumSize(0, 0);
    m_taskParamsWidget->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    m_taskLay->addWidget(m_taskParamsWidget, 1);
    m_taskParamsWidget->show();
    syncTaskParamsGeometry();
  }
  syncTaskButtonState();
}

bool WorkbenchInspector::eventFilter(QObject *watched, QEvent *event) {
  if (watched == m_taskHost && event &&
      (event->type() == QEvent::Resize || event->type() == QEvent::Show)) {
    syncTaskParamsGeometry();
  }
  return ChromePanel::eventFilter(watched, event);
}

void WorkbenchInspector::syncTaskParamsGeometry() {
  if (!m_taskHost || !m_taskParamsWidget)
    return;
  const QRect r = m_taskHost->rect();
  if (r.width() > 0 && r.height() > 0 && m_taskParamsWidget->geometry() != r) {
    m_taskParamsWidget->setGeometry(r);
    if (QLayout *pl = m_taskParamsWidget->layout()) {
      pl->invalidate();
      pl->activate();
    }
  }
}

void WorkbenchInspector::setEvidenceWidget(QWidget *widget) {
  if (m_evidenceLay && m_tabs)
    replaceSingleChild(m_evidenceLay, m_evidenceWidget, widget, m_tabs->widget(EvidenceTab));
}

void WorkbenchInspector::setOutlineWidget(QWidget *widget) {
  if (m_outlineLay && m_tabs)
    replaceSingleChild(m_outlineLay, m_outlineWidget, widget, m_tabs->widget(OutlineTab));
}

void WorkbenchInspector::setOutlineTabVisible(bool visible) {
  if (!m_tabs)
    return;
  m_tabs->setTabVisible(OutlineTab, visible);
  if (!visible && m_tabs->currentIndex() == OutlineTab)
    m_tabs->setCurrentIndex(ViewsTab);
}

int WorkbenchInspector::moduleIndex(const QString &moduleId) const {
  int i = 0;
  for (const char *rawMod : kTaskModules) {
    if (moduleId == QLatin1String(rawMod))
      return i;
    ++i;
  }
  return 0;
}

void WorkbenchInspector::setActiveModule(const QString &moduleId) {
  const QString target = moduleId == QLatin1String("constraint") ? QStringLiteral("predict")
                         : moduleId == QLatin1String("validate") ? QStringLiteral("compose")
                                                                 : moduleId;
  m_activeModule = m_taskPages.contains(target) ? target : QStringLiteral("data");
  if (m_taskStack)
    m_taskStack->setCurrentIndex(moduleIndex(m_activeModule));
  if (m_titleLabel) {
    QString prefix = tr("数据");
    if (m_activeModule == QLatin1String("correlation")) prefix = tr("地层");
    else if (m_activeModule == QLatin1String("predict")) prefix = tr("单井");
    else if (m_activeModule == QLatin1String("seismic")) prefix = tr("地震");
    else if (m_activeModule == QLatin1String("compose")) prefix = tr("编图");
    m_titleLabel->setText(tr("%1 · 检查器").arg(prefix));
  }
}

void WorkbenchInspector::applyTaskItemState(QListWidgetItem *item) {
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

void WorkbenchInspector::rebuildCommands(const WorkbenchCommandBridge &bridge) {
  m_bridge = bridge;
  m_actions.clear();
  rebuildTaskLists(bridge);
  setActiveModule(m_activeModule);
  syncTaskButtonState();
}

void WorkbenchInspector::rebuildTaskLists(const WorkbenchCommandBridge &bridge) {
  m_taskItems.clear();
  for (auto it = m_taskListLays.cbegin(); it != m_taskListLays.cend(); ++it)
    clearBox(it.value());
  const auto items = paleo::command::CommandPlacementRegistry::forShellSurface(
      paleo::command::ShellSidebarTask);
  QHash<QString, QListWidget *> listsByModule;
  for (const auto &cp : items) {
    QString mod = m_taskListLays.contains(cp.moduleId) ? cp.moduleId : QStringLiteral("compose");
    QListWidget *list = listsByModule.value(mod);
    if (!list) {
      list = new QListWidget(m_taskPages.value(mod));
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
        if (item->data(Qt::UserRole + 1).toBool())
          emit taskSelected(cmdId, item->text(), true);
        else if (m_bridge.trigger)
          m_bridge.trigger(cmdId, {});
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
}

void WorkbenchInspector::syncCommandStates(const WorkbenchCommandBridge &bridge) {
  m_bridge = bridge;
  for (QAction *act : m_actions)
    syncCommandActionState(act, bridge);
  for (QListWidgetItem *item : m_taskItems)
    applyTaskItemState(item);
  syncTaskButtonState();
}

void WorkbenchInspector::setActiveTask(const QString &commandId, const QString &title) {
  m_activeTaskCommandId = commandId;
  m_taskTitleLabel->setText(title.isEmpty() ? tr("选择上方任务以配置参数") : title);
  syncTaskButtonState();
}

void WorkbenchInspector::setCommandBridge(const WorkbenchCommandBridge &bridge) {
  m_bridge = bridge;
  syncTaskButtonState();
}

void WorkbenchInspector::syncTaskButtonState() {
  if (!m_runBtn)
    return;
  const bool hostedTaskPanel =
      m_taskParamsWidget && m_taskParamsWidget->objectName() == QLatin1String("rightPanelHost");
  m_runBtn->setVisible(!hostedTaskPanel);
  if (m_activeTaskCommandId.isEmpty()) {
    m_runBtn->setEnabled(false);
    m_runBtn->setText(tr("运行任务"));
    m_runBtn->setToolTip(tr("先在上方选择可执行任务"));
    return;
  }
  const auto cp = paleo::command::CommandPlacementRegistry::placement(m_activeTaskCommandId);
  const QString label = cp.isValid() ? resolveCommandText(cp) : m_activeTaskCommandId;
  m_runBtn->setText(label);
  if (m_bridge.queryState) {
    const auto st = m_bridge.queryState(m_activeTaskCommandId);
    m_runBtn->setEnabled(st.enabled);
    m_runBtn->setToolTip(st.enabled ? resolveCommandTooltip(cp) : st.reason);
  } else {
    m_runBtn->setEnabled(true);
    m_runBtn->setToolTip(resolveCommandTooltip(cp));
  }
}

} // namespace paleo::chrome
