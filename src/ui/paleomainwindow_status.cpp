// 层：视图
// paleomainwindow_status — 状态栏域（方向 83 拆 TU）：层位/坐标/比例尺/CRS/
// 底图来源读数 + 工程打开进度与取消钮。原 buildShell 的状态栏段按原文行序
// 移入（错误胶囊段在 paleomainwindow_errorhub.cpp 的 wireErrorHubStatus）。
#include "paleomainwindow.h"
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
#include <QLabel>
#include <QLocale>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QStatusBar>
#include <QToolButton>

namespace {
// 保存确认后直到工程接管结束，阻止旧工程收到新的编辑输入。
// 绘制、计时器、关闭事件和仍可用的取消按钮保持响应。
class ProjectOpenInputGuard final : public QObject {
public:
  ProjectOpenInputGuard(QWidget *window, QWidget *cancel)
    : QObject(window), m_window(window), m_cancel(cancel) {}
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
      if (owner == m_cancel.data() && m_cancel->isEnabled())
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
  QPointer<QWidget> m_cancel;
  bool m_active = false;
};
}

// 状态栏族（原行序 883-1011；错误胶囊/ErrorHub 同步两段由 wireErrorHubStatus
// 在 horizon/coords 段之后、工程打开进度段之前接入——见该函数注记）。
void PaleoMainWindow::buildStatusBar()
{
  auto *tasks = new QToolButton(this);
  tasks->setObjectName(QStringLiteral("workspaceTaskStatus"));
  tasks->setAutoRaise(true);
  tasks->setFocusPolicy(Qt::TabFocus);
  connect(tasks, &QToolButton::clicked, this, &PaleoMainWindow::openTaskCenter);
  statusBar()->addPermanentWidget(tasks);
  syncTaskStatus();
  // ---- status bar: active horizon ----
  //（「数据提供器：N」常驻诊断标签已移除——provider 计数是启动期自检信息，
  // 不属于用户态状态栏；诊断仍可从日志/QgisRuntime 读。）
  auto *horizonLabel = new QLabel(this);
  horizonLabel->setObjectName(QStringLiteral("statusHorizon"));
  const auto horizonText = [](const QString &h) {
    return tr("层位：%1").arg(h.isEmpty() ? QStringLiteral("—") : h);
  };
  horizonLabel->setText(horizonText(m_selection ? m_selection->activeHorizon() : QString()));
  horizonLabel->setToolTip(tr("界面编辑模式的当前层位（上方层位条）。"));
  statusBar()->addPermanentWidget(horizonLabel);

  auto *unitLabel = new QLabel(this);
  unitLabel->setObjectName(QStringLiteral("statusUnit"));
  const auto unitText = [](const paleo::strat::UnitSelection &u) {
    return tr("分析层段：%1").arg(u.isValid() ? u.displayName : QStringLiteral("—"));
  };
  unitLabel->setText(unitText(m_selection ? m_selection->activeUnit() : paleo::strat::UnitSelection{}));
  unitLabel->setToolTip(tr("显示当前分析层段。切换层段时保留地图视角和当前编辑层位。"));
  statusBar()->addPermanentWidget(unitLabel);

  // Canvas-fed status readouts (the dedicated QGIS statusbar coordinate/scale
  // widgets are app-only in 4.2 — plain labels fed by canvas signals instead).
  if (m_canvasCtl)
  {
    auto *coordLabel = new QLabel(this);
    coordLabel->setObjectName(QStringLiteral("statusCoords"));
    coordLabel->setFont(PaleoTheme::monoFont()); // T32：坐标读数是数字面
    auto *scaleLabel = new QLabel(this);
    scaleLabel->setObjectName(QStringLiteral("statusScale"));
    scaleLabel->setFont(PaleoTheme::monoFont()); // T32：比例尺读数是数字面
    statusBar()->addPermanentWidget(coordLabel);
    buildCoordinateTools(coordLabel);
    statusBar()->addPermanentWidget(scaleLabel);

    auto *crsLabel = new QLabel(this);
    crsLabel->setObjectName(QStringLiteral("statusCrs"));
    PaleoTheme::applyThemedStyleSheet(
        crsLabel, [] { return PaleoTheme::mutedCaptionStyleSheet(); });
    statusBar()->addPermanentWidget(crsLabel);
    auto *sources = new QLabel(this);
    sources->setObjectName(QStringLiteral("basemapAttribution"));
    PaleoTheme::applyThemedStyleSheet(sources, [] { return PaleoTheme::mutedCaptionStyleSheet(); });
    statusBar()->addWidget(sources, 1);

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
      crsLabel->setText(text);
      crsLabel->setToolTip(tooltip);
    };
    handlers.sources = [sources](const QString &attr) {
      sources->setText(attr);
      sources->setVisible(!attr.isEmpty());
    };
    paleo::qgis::connectCanvasStatus(m_canvasCtl, m_projectSvc, this,
                                     tr("工程坐标 · 米 · 未投影"), std::move(handlers));
  }
  if (m_selection)
  {
    connect(m_selection, &SelectionContext::activeHorizonChanged, horizonLabel,
            [horizonLabel, horizonText](const QString &h) { horizonLabel->setText(horizonText(h)); });
    connect(m_selection, &SelectionContext::activeUnitChanged, unitLabel,
            [unitLabel, unitText](const paleo::strat::UnitSelection &u) {
              unitLabel->setText(unitText(u));
            });
  }

  // ---- 错误历史状态栏胶囊 + ErrorHub 计数同步（方向 64 呈现域 TU）----
  wireErrorHubStatus();

  m_statusController = new WorkspaceStatusBarController(statusBar(), this);
  m_statusController->registerMap2DReadoutWidgets(
      statusBar()->findChild<QWidget *>(QStringLiteral("statusCoords")),
      statusBar()->findChild<QWidget *>(QStringLiteral("statusScale")),
      statusBar()->findChild<QWidget *>(QStringLiteral("statusCrs")));
  if (auto *hub = linkageHub()) {
    connect(hub, &paleo::workspace::ViewLinkageHub::eventBroadcast,
            m_statusController, &WorkspaceStatusBarController::updateFromLinkageEvent);
  }

  if (m_projectSvc) {
    auto *openStatus = new QLabel(this);
    openStatus->setObjectName(QStringLiteral("projectOpenStatus"));
    auto *openProgress = new QProgressBar(this);
    openProgress->setObjectName(QStringLiteral("projectOpenProgress"));
    openProgress->setRange(0, 100);
    openProgress->setMaximumWidth(paleo::ui_detail::charColumns(openProgress, 22)); // R6 #845
    auto *cancelOpen = new QToolButton(this);
    cancelOpen->setObjectName(QStringLiteral("cancelProjectOpenButton"));
    cancelOpen->setText(tr("取消打开"));
    cancelOpen->setAutoRaise(true);
    statusBar()->addPermanentWidget(openStatus);
    statusBar()->addPermanentWidget(openProgress);
    statusBar()->addPermanentWidget(cancelOpen);
    openStatus->hide(); openProgress->hide(); cancelOpen->hide();
    auto *inputGuard = new ProjectOpenInputGuard(this, cancelOpen);
    qApp->installEventFilter(inputGuard);
    connect(cancelOpen, &QToolButton::clicked, m_projectSvc, &QgisProjectService::cancelOpen);
    connect(m_projectSvc, &QgisProjectService::openActiveChanged, this,
            [this, openStatus, openProgress, cancelOpen, inputGuard](bool active) {
      inputGuard->setActive(active);
      openStatus->setVisible(active); openProgress->setVisible(active); cancelOpen->setVisible(active);
      if (active) {
        openProgress->setValue(0);
        cancelOpen->setEnabled(true);
        cancelOpen->setFocus(Qt::OtherFocusReason);
      }
      for (auto *button : {m_openProjectButton.data(), m_newProjectButton.data(), m_importFromFolderButton.data()})
        if (button)
          button->setEnabled(!active);
    });
    connect(m_projectSvc, &QgisProjectService::openProgress, this,
            [openStatus, openProgress, cancelOpen](int percent, const QString &status) {
      openProgress->setValue(percent);
      openStatus->setText(status);
      openStatus->setToolTip(status);
      cancelOpen->setEnabled(percent < 85);
    });
    connect(m_projectSvc, &QgisProjectService::openFinished, this, [this](bool success) {
      statusBar()->showMessage(success ? tr("工程打开完成") : m_projectSvc->lastOpenCancelled()
          ? tr("已取消打开工程") : tr("工程打开失败"), 5000);
    });
  }
}
