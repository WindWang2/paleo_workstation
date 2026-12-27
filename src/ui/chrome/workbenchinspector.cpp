// 层：视图
#include "workbenchinspector.h"

#include "ui/paleoicons.h"
#include "ui/paleotheme.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>

namespace paleo::chrome {
namespace {

constexpr int kDefaultWidth = 320;
constexpr int kHeaderHeight = 32;
constexpr int kIconPx = 16;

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
  setMinimumWidth(kDefaultWidth);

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

  auto *propsPage = new QWidget(m_tabs);
  m_propsLay = new QVBoxLayout(propsPage);
  m_propsLay->setContentsMargins(0, 0, 0, 0);
  m_propsLay->setSpacing(0);
  m_tabs->addTab(propsPage, tr("属性"));

  auto *taskPage = new QWidget(m_tabs);
  auto *taskLay = new QVBoxLayout(taskPage);
  taskLay->setContentsMargins(t.spacingSm, t.spacingSm, t.spacingSm, t.spacingSm);
  taskLay->setSpacing(t.spacingSm);
  m_taskTitleLabel = new QLabel(tr("选择左侧任务以配置参数"), taskPage);
  m_taskTitleLabel->setObjectName(QStringLiteral("workbenchInspectorTaskTitle"));
  m_taskTitleLabel->setWordWrap(true);
  PaleoTheme::styleSectionTitle(m_taskTitleLabel);
  taskLay->addWidget(m_taskTitleLabel);

  m_taskHost = new QWidget(taskPage);
  m_taskHost->setObjectName(QStringLiteral("workbenchInspectorTaskHost"));
  m_taskHost->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
  m_taskHost->installEventFilter(this);
  m_taskLay = new QVBoxLayout(m_taskHost);
  m_taskLay->setContentsMargins(0, 0, 0, 0);
  m_taskLay->setSpacing(0);
  taskLay->addWidget(m_taskHost, 1);

  m_runBtn = new QPushButton(tr("运行任务"), taskPage);
  m_runBtn->setObjectName(QStringLiteral("workbenchInspectorRunButton"));
  m_runBtn->setDefault(true);
  m_runBtn->setEnabled(false);
  m_runBtn->setToolTip(tr("先在左侧选择可执行任务"));
  connect(m_runBtn, &QPushButton::clicked, this, [this] {
    if (m_activeTaskCommandId.isEmpty())
      return;
    emit taskRunRequested(m_activeTaskCommandId);
    if (m_bridge.trigger)
      m_bridge.trigger(m_activeTaskCommandId, {});
  });
  taskLay->addWidget(m_runBtn);
  m_tabs->addTab(taskPage, tr("任务"));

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

void WorkbenchInspector::setPropertiesWidget(QWidget *widget) {
  if (m_propsLay && m_tabs)
    replaceSingleChild(m_propsLay, m_propsWidget, widget, m_tabs->widget(PropertiesTab));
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
    m_tabs->setCurrentIndex(PropertiesTab);
}

void WorkbenchInspector::setActiveTask(const QString &commandId, const QString &title) {
  m_activeTaskCommandId = commandId;
  m_taskTitleLabel->setText(title.isEmpty() ? tr("选择左侧任务以配置参数") : title);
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
    m_runBtn->setToolTip(tr("先在左侧选择可执行任务"));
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
