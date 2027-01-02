// 层：视图
#include "workbenchactivitybar.h"

#include "ui/paleoicons.h"
#include "ui/paleotheme_tokens.h"

#include <QAction>
#include <QButtonGroup>
#include <QCoreApplication>
#include <QMenu>
#include <QPainter>
#include <QVBoxLayout>

namespace paleo::chrome {
namespace {

constexpr int kBarWidth = 48;
constexpr int kItemHeight = 52;
constexpr int kIconPx = 20;
constexpr int kIndicatorW = 2;

class ActivityButton final : public QAbstractButton {
public:
  ActivityButton(const QString &iconName, const QString &text, QWidget *parent = nullptr)
      : QAbstractButton(parent), m_iconName(iconName), m_text(text) {
    setFixedSize(kBarWidth, kItemHeight);
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setToolTip(text);
    setAccessibleName(text);
  }

  void setIconName(const QString &iconName) {
    if (m_iconName == iconName)
      return;
    m_iconName = iconName;
    update();
  }

protected:
  void paintEvent(QPaintEvent *) override {
    const auto &t = PaleoTheme::tokens();
    QPainter p(this);
    const QColor fg = isChecked() ? t.primaryText : t.textMuted;
    if (isChecked())
      p.fillRect(0, t.spacingXs, kIndicatorW, height() - t.spacingSm, t.primary);
    PaleoIcons::shellIcon(m_iconName, kIconPx, false)
        .paint(&p, QRect((width() - kIconPx) / 2, t.spacingSm, kIconPx, kIconPx),
               Qt::AlignCenter, QIcon::Normal, isChecked() ? QIcon::On : QIcon::Off);
    p.setPen(fg);
    p.setFont(PaleoTheme::bodyFont(t.labelPt));
    p.drawText(QRect(0, height() - t.spacingMd - t.spacingXs - 2, width(), t.spacingMd + 2),
               Qt::AlignCenter, m_text);
  }

private:
  QString m_iconName;
  QString m_text;
};

struct ModuleSpec {
  const char *id;
  const char *iconName;
  const char *label;
};

const ModuleSpec kModules[] = {
    {"data", "misc/library", QT_TRANSLATE_NOOP("WorkbenchActivityBar", "数据")},
    {"correlation", "misc/tracklist", QT_TRANSLATE_NOOP("WorkbenchActivityBar", "地层")},
    {"predict", "misc/function-curve", QT_TRANSLATE_NOOP("WorkbenchActivityBar", "单井")},
    {"seismic", "misc/wave", QT_TRANSLATE_NOOP("WorkbenchActivityBar", "地震")},
    {"compose", "misc/globe", QT_TRANSLATE_NOOP("WorkbenchActivityBar", "编图")},
};

} // namespace

WorkbenchActivityBar::WorkbenchActivityBar(QWidget *parent)
    : ChromePanel(Surface::SurfaceAlt, parent) {
  setObjectName(QStringLiteral("workbenchActivityBar"));
  setBorderEdges(Qt::RightEdge);
  setFixedWidth(kBarWidth);

  const auto &t = PaleoTheme::tokens();
  auto *lay = new QVBoxLayout(this);
  lay->setContentsMargins(0, t.spacingXs, 0, t.spacingXs);
  lay->setSpacing(0);

  m_group = new QButtonGroup(this);
  m_group->setExclusive(true);

  int idx = 0;
  for (const auto &m : kModules) {
    const QString id = QString::fromLatin1(m.id);
    const QString label = QCoreApplication::translate("WorkbenchActivityBar", m.label);
    auto *btn = new ActivityButton(QString::fromLatin1(m.iconName), label, this);
    btn->setObjectName(QStringLiteral("activityBar.") + id);
    connect(btn, &QAbstractButton::clicked, this, [this, id] {
      setActiveModule(id);
      if (auto *act = m_commandActions.value(QStringLiteral("view.stage.") + id)) {
        if (m_bridge.trigger) {
          m_bridge.trigger(commandIdProperty(act), {});
          return;
        }
      }
      emit moduleSelected(id);
    });
    m_group->addButton(btn, idx++);
    m_buttons.insert(id, btn);
    lay->addWidget(btn);
  }
  setActiveModule(m_activeModule);

  lay->addStretch(1);

  m_sidebarToggleBtn = new ActivityButton(QStringLiteral("navigation/chevron-left"), tr("侧栏"), this);
  m_sidebarToggleBtn->setObjectName(QStringLiteral("activityBar.dataToggle"));
  m_sidebarToggleBtn->setToolTip(tr("收起左侧工区数据栏"));
  connect(m_sidebarToggleBtn, &QAbstractButton::clicked, this,
          &WorkbenchActivityBar::sidebarToggleRequested);
  lay->addWidget(m_sidebarToggleBtn);

  auto *settingsBtn = new ActivityButton(QStringLiteral("misc/tool"), tr("设置"), this);
  settingsBtn->setObjectName(QStringLiteral("activityBar.settings"));
  settingsBtn->setCheckable(false);
  connect(settingsBtn, &QAbstractButton::clicked, this, &WorkbenchActivityBar::settingsRequested);
  lay->addWidget(settingsBtn);

  m_helpBtn = new ActivityButton(QStringLiteral("misc/question"), tr("帮助"), this);
  m_helpBtn->setObjectName(QStringLiteral("activityBar.help"));
  m_helpBtn->setCheckable(false);
  connect(m_helpBtn, &QAbstractButton::clicked, this, [this] {
    if (m_helpMenu) {
      m_helpMenu->popup(m_helpBtn->mapToGlobal(QPoint(m_helpBtn->width(), 0)));
      return;
    }
    emit helpRequested();
  });
  lay->addWidget(m_helpBtn);
}

void WorkbenchActivityBar::rebuildCommands(const WorkbenchCommandBridge &bridge) {
  m_bridge = bridge;
  for (QAction *a : m_actions)
    delete a;
  m_actions.clear();
  m_commandActions.clear();

  const auto placements = paleo::command::CommandPlacementRegistry::forShellSurface(
      paleo::command::ShellActivityBar);
  for (const auto &cp : placements) {
    QAction *act = makeCommandAction(cp, bridge, this);
    m_commandActions.insert(cp.commandId, act);
    m_actions.append(act);
    if (auto *btn = m_buttons.value(cp.moduleId)) {
      btn->setProperty("paleoCommandId", cp.commandId);
      const QString tip = resolveCommandTooltip(cp);
      if (!tip.isEmpty())
        btn->setToolTip(tip);
    }
  }
}

void WorkbenchActivityBar::setActiveModule(const QString &moduleId) {
  const QString target = moduleId == QLatin1String("constraint") ? QStringLiteral("predict")
                         : moduleId == QLatin1String("validate") ? QStringLiteral("compose")
                                                                 : moduleId;
  if (!m_buttons.contains(target))
    return;
  m_activeModule = target;
  if (auto *btn = m_buttons.value(target))
    btn->setChecked(true);
  update();
}

void WorkbenchActivityBar::setHelpMenu(QMenu *menu) {
  m_helpMenu = menu;
}

void WorkbenchActivityBar::setSidebarExpanded(bool expanded) {
  if (!m_sidebarToggleBtn)
    return;
  m_sidebarToggleBtn->setChecked(expanded);
  static_cast<ActivityButton *>(m_sidebarToggleBtn)
      ->setIconName(expanded ? QStringLiteral("navigation/chevron-left")
                             : QStringLiteral("navigation/chevron-right"));
  m_sidebarToggleBtn->setToolTip(expanded ? tr("收起左侧工区数据栏") : tr("展开左侧工区数据栏"));
  m_sidebarToggleBtn->update();
}

} // namespace paleo::chrome
