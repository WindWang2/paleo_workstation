// 层：视图
// paleomainwindow_status — 状态栏域（方向 83 拆 TU）：层位/坐标/比例尺/CRS/
// 底图来源读数 + 工程打开进度与取消钮。原 buildShell 的状态栏段按原文行序
// 移入（错误胶囊段在 paleomainwindow_errorhub.cpp 的 wireErrorHubStatus）。
#include "paleomainwindow.h"
#include "paleomainwindow_impl.h"
#include "windowsizing_internal.h"

#include "paleotheme.h" // T32：坐标/比例尺读数的 mono 数字面 token
#include "workspace/workspacestatusbar.h"
#include "linkage/viewlinkagehub.h"

#include "../qgis/qgiscanvascontroller.h"
#include "../qgis/qgisprojectservice.h"
#include "../linkage/selectioncontext.h"
#include "../qgis/qgisuiutils.h"

#include <QApplication>
#include <QEvent>
#include <QFrame>
#include <QLabel>
#include <QLocale>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QStatusBar>
#include <QToolButton>
#include "paleonotify.h"

namespace {
// 保存确认后直到工程接管结束，阻止旧工程收到新的编辑输入。
// 绘制、计时器、关闭，以及 WA_AlwaysShowToolTips 按钮保持响应（置灰也要能看原因）。
class ProjectOpenInputGuard final : public QObject {
public:
  explicit ProjectOpenInputGuard(QWidget *window) : QObject(window), m_window(window) {}
  void setActive(bool active) { m_active = active; }
protected:
  bool eventFilter(QObject *receiver, QEvent *event) override {
    if (!m_active || !m_window) return false;
    switch (event->type()) {
    case QEvent::KeyPress: case QEvent::KeyRelease: case QEvent::ShortcutOverride:
    case QEvent::Shortcut:
    case QEvent::MouseButtonPress: case QEvent::MouseButtonRelease:
    case QEvent::MouseButtonDblClick: case QEvent::MouseMove: case QEvent::Wheel:
    case QEvent::TouchBegin: case QEvent::TouchUpdate: case QEvent::TouchEnd:
    case QEvent::TabletPress: case QEvent::TabletMove: case QEvent::TabletRelease:
    case QEvent::DragEnter: case QEvent::DragMove: case QEvent::Drop:
      break;
    default: return false;
    }
    // QObject ownership also reaches modeless project dialogs and their shortcuts.
    QObject *owner = receiver;
    while (owner && owner != m_window.data()) {
      if (const auto *widget = qobject_cast<QWidget *>(owner);
          widget && widget->testAttribute(Qt::WA_AlwaysShowToolTips))
        return false;
      owner = owner->parent();
    }
    if (owner || (event->type() == QEvent::Shortcut && QApplication::activeWindow() == m_window)) {
      event->accept();
      return true;
    }
    return false;
  }
private:
  QPointer<QWidget> m_window;
  bool m_active = false;
};

QString startupButtonUsage(const QWidget *button)
{
  const QString name = button ? button->objectName() : QString();
  if (name == QLatin1String("newProjectButton"))
    return QCoreApplication::translate("PaleoCommands", "新建空白工程并设置资料来源");
  if (name == QLatin1String("openProjectButton"))
    return QCoreApplication::translate("PaleoCommands", "打开 .paleo / QGIS 工程");
  return QCoreApplication::translate(
      "PaleoCommands", "选择工区目录：已有工程直接打开，否则在目录内建工程并导入");
}

QFrame *makeStatusSeparator(QWidget *parent, const QString &name)
{
  auto *sep = new QFrame(parent);
  sep->setObjectName(name);
  sep->setProperty("statusSeparator", true);
  sep->setFixedSize(1, 12);
  return sep;
}

QString compactCrsDisplayText(QString text)
{
  text.replace(QStringLiteral("工程基准: "), QStringLiteral("基准 "));
  text.replace(QStringLiteral("显示投影: "), QStringLiteral("投影 "));
  return text;
}

QLabel *makeStatusLabel(QWidget *parent, const QString &name, bool muted = false, bool mono = false)
{
  auto *label = new QLabel(parent);
  label->setObjectName(name);
  if (mono)
    label->setFont(PaleoTheme::monoFont());
  if (muted)
    label->setProperty("statusRole", QStringLiteral("muted"));
  label->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
  label->setFixedHeight(20);
  return label;
}
}

// 状态栏族（原行序 883-1011；错误胶囊/ErrorHub 同步两段由 wireErrorHubStatus
// 在 horizon/coords 段之后、工程打开进度段之前接入——见该函数注记）。
void PaleoMainWindow::buildStatusBar()
{
  auto *bar = statusBar();
  PaleoTheme::styleStatusBar(bar);

  // ---- 中左区：地质上下文（层位 · 层段）----
  auto *horizonLabel = makeStatusLabel(this, QStringLiteral("statusHorizon"));
  const auto horizonText = [](const QString &h) {
    return tr("层位：%1").arg(h.isEmpty() ? QStringLiteral("—") : h);
  };
  horizonLabel->setText(horizonText(m_impl->m_selection ? m_impl->m_selection->activeHorizon() : QString()));
  horizonLabel->setToolTip(tr("界面编辑模式的当前层位（上方层位条）。"));
  bar->addPermanentWidget(horizonLabel);

  auto *unitLabel = makeStatusLabel(this, QStringLiteral("statusUnit"));
  const auto unitText = [](const paleo::strat::UnitSelection &u) {
    return tr("层段：%1").arg(u.isValid() ? u.displayName : QStringLiteral("—"));
  };
  unitLabel->setText(unitText(m_impl->m_selection ? m_impl->m_selection->activeUnit() : paleo::strat::UnitSelection{}));
  unitLabel->setToolTip(tr("显示当前分析层段。切换层段时保留地图视角和当前编辑层位。"));
  bar->addPermanentWidget(unitLabel);

  auto *readoutSep = makeStatusSeparator(this, QStringLiteral("statusReadoutSeparator"));
  bar->addPermanentWidget(readoutSep);

  // ---- 中右区：活动视图 / 地图读数 ----
  if (m_impl->m_canvasCtl)
  {
    auto *coordLabel = makeStatusLabel(this, QStringLiteral("statusCoords"), false, true);
    auto *scaleLabel = makeStatusLabel(this, QStringLiteral("statusScale"), false, true);
    bar->addPermanentWidget(coordLabel);
    buildCoordinateTools(coordLabel);
    bar->addPermanentWidget(scaleLabel);

    auto *crsLabel = makeStatusLabel(this, QStringLiteral("statusCrs"), true);
    bar->addPermanentWidget(crsLabel);

    // 左区：底图来源归属（弹性伸缩，与 showMessage 共享左侧消息槽，避免撑挤右侧）
    auto *sources = makeStatusLabel(this, QStringLiteral("basemapAttribution"), true);
    sources->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    bar->addWidget(sources, 1);

    paleo::qgis::CanvasStatusHandlers handlers;
    handlers.coords = [coordLabel](const QString &text, double mapX, double mapY) {
      coordLabel->setText(text);
      coordLabel->setProperty("mapX", mapX);
      coordLabel->setProperty("mapY", mapY);
    };
    handlers.scale = [scaleLabel](double scale) {
      scaleLabel->setText(QStringLiteral("1:%1").arg(static_cast<qlonglong>(scale)));
    };
    handlers.crs = [crsLabel](const QString &text, const QString &tooltip) {
      crsLabel->setText(compactCrsDisplayText(text));
      crsLabel->setToolTip(tooltip.isEmpty() ? text : tooltip);
    };
    handlers.sources = [sources](const QString &attr) {
      sources->setText(attr);
      sources->setToolTip(attr);
      sources->setVisible(!attr.isEmpty());
    };
    paleo::qgis::connectCanvasStatus(m_impl->m_canvasCtl, m_impl->m_projectSvc, this,
                                     tr("工程坐标 · 米 · 未投影"), std::move(handlers));
  }
  if (m_impl->m_selection)
  {
    connect(m_impl->m_selection, &SelectionContext::activeHorizonChanged, horizonLabel,
            [horizonLabel, horizonText](const QString &h) { horizonLabel->setText(horizonText(h)); });
    connect(m_impl->m_selection, &SelectionContext::activeUnitChanged, unitLabel,
            [unitLabel, unitText](const paleo::strat::UnitSelection &u) {
              unitLabel->setText(unitText(u));
            });
  }

  m_impl->m_statusController = new WorkspaceStatusBarController(bar, this, true);
  m_impl->m_statusController->registerMap2DReadoutWidgets(
      bar->findChild<QWidget *>(QStringLiteral("statusCoords")),
      bar->findChild<QWidget *>(QStringLiteral("statusScale")),
      bar->findChild<QWidget *>(QStringLiteral("statusCrs")));
  m_impl->m_statusController->registerMap2DExtraWidget(
      bar->findChild<QWidget *>(QStringLiteral("statusCoordinateToolsButton")));
  m_impl->m_statusController->setReadoutLeadingSeparator(readoutSep);
  if (auto *hub = linkageHub()) {
    connect(hub, &paleo::workspace::ViewLinkageHub::eventBroadcast,
            m_impl->m_statusController, &WorkspaceStatusBarController::updateFromLinkageEvent);
  }

  // ---- 右区 1：工程打开进度组（空闲时完全隐藏不占位）----
  if (m_impl->m_projectSvc) {
    auto *openSep = makeStatusSeparator(this, QStringLiteral("projectOpenSeparator"));
    auto *openStatus = makeStatusLabel(this, QStringLiteral("projectOpenStatus"), true);
    openStatus->setMaximumWidth(paleo::ui_detail::charColumns(openStatus, 20));
    auto *openProgress = new QProgressBar(this);
    openProgress->setObjectName(QStringLiteral("projectOpenProgress"));
    openProgress->setRange(0, 100);
    openProgress->setTextVisible(false);
    openProgress->setFixedSize(paleo::ui_detail::charColumns(openProgress, 12), 6);
    auto *openPercent = makeStatusLabel(this, QStringLiteral("projectOpenPercent"), true, true);
    openPercent->setAlignment(Qt::AlignVCenter | Qt::AlignRight);
    auto *cancelOpen = new QToolButton(this);
    cancelOpen->setObjectName(QStringLiteral("cancelProjectOpenButton"));
    cancelOpen->setText(tr("取消"));
    cancelOpen->setFixedHeight(20);
    cancelOpen->setAutoRaise(true);
    cancelOpen->setCursor(Qt::PointingHandCursor);
    cancelOpen->setAttribute(Qt::WA_AlwaysShowToolTips);
    const QString cancelTip = tr("取消正在进行的工程打开");
    const QString cancelLateTip = tr("正在接管图层与恢复视图，此阶段不能再取消");
    cancelOpen->setToolTip(cancelTip);
    bar->addPermanentWidget(openSep);
    bar->addPermanentWidget(openStatus);
    bar->addPermanentWidget(openProgress);
    bar->addPermanentWidget(openPercent);
    bar->addPermanentWidget(cancelOpen);
    openSep->hide(); openStatus->hide(); openProgress->hide(); openPercent->hide(); cancelOpen->hide();
    auto *inputGuard = new ProjectOpenInputGuard(this);
    qApp->installEventFilter(inputGuard);
    const auto applyStartupButtons = [this](bool opening) {
      for (auto *button : {m_impl->m_openProjectButton.data(), m_impl->m_newProjectButton.data(),
                           m_impl->m_importFromFolderButton.data()}) {
        if (!button)
          continue;
        button->setAttribute(Qt::WA_AlwaysShowToolTips);
        if (!button->property("paleoUsageTip").isValid())
          button->setProperty("paleoUsageTip", startupButtonUsage(button));
        button->setEnabled(!opening);
        button->setToolTip(opening ? tr("工程正在打开，请稍候")
                                   : button->property("paleoUsageTip").toString());
      }
    };
    applyStartupButtons(m_impl->m_projectSvc->isOpening());
    connect(cancelOpen, &QToolButton::clicked, m_impl->m_projectSvc, &QgisProjectService::cancelOpen);
    connect(m_impl->m_projectSvc, &QgisProjectService::openActiveChanged, this,
            [this, openSep, openStatus, openProgress, openPercent, cancelOpen, inputGuard, cancelTip,
             applyStartupButtons](bool active) {
      inputGuard->setActive(active);
      openSep->setVisible(active);
      openStatus->setVisible(active);
      openProgress->setVisible(active);
      openPercent->setVisible(active);
      cancelOpen->setVisible(active);
      if (active) {
        openProgress->setValue(0);
        openPercent->setText(QStringLiteral("0%"));
        cancelOpen->setEnabled(true);
        cancelOpen->setToolTip(cancelTip);
        cancelOpen->setFocus(Qt::OtherFocusReason);
      }
      applyStartupButtons(active);
    });
    connect(m_impl->m_projectSvc, &QgisProjectService::openProgress, this,
            [openStatus, openProgress, openPercent, cancelOpen, cancelTip, cancelLateTip](
                int percent, const QString &status) {
      openProgress->setValue(percent);
      openPercent->setText(QStringLiteral("%1%").arg(percent));
      openStatus->setText(openStatus->fontMetrics().elidedText(
          status, Qt::ElideRight, qMax(40, openStatus->maximumWidth() - 8)));
      openStatus->setToolTip(status);
      const bool canCancel = percent < 85;
      cancelOpen->setEnabled(canCancel);
      cancelOpen->setToolTip(canCancel ? cancelTip : cancelLateTip);
    });
    connect(m_impl->m_projectSvc, &QgisProjectService::openFinished, this, [this](bool success) {
      paleo::ui::PaleoNotify::statusHint(this, success ? tr("工程打开完成") : m_impl->m_projectSvc->lastOpenCancelled()
          ? tr("已取消打开工程") : tr("工程打开失败"), 5000);
    });
  }

  // ---- 右区 2：后台任务状态 ----
  bar->addPermanentWidget(makeStatusSeparator(this, QStringLiteral("statusTaskSeparator")));
  auto *tasks = new QToolButton(this);
  tasks->setObjectName(QStringLiteral("workspaceTaskStatus"));
  tasks->setFixedHeight(20);
  tasks->setAutoRaise(true);
  tasks->setCursor(Qt::PointingHandCursor);
  tasks->setFocusPolicy(Qt::TabFocus);
  connect(tasks, &QToolButton::clicked, this, &PaleoMainWindow::openTaskCenter);
  bar->addPermanentWidget(tasks);
  syncTaskStatus();

  // ---- 右区 3：错误历史诊断胶囊（0 条时连同分隔线隐藏）----
  wireErrorHubStatus();

  // ---- 右区 4：视图联动频道胶囊（最右侧锚点）----
  m_impl->m_statusController->appendChannelPill();
}
