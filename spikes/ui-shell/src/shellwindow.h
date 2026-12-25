// P0 spike：工作台外壳原型窗口（计划 §3：标题栏/情境行/活动栏/侧栏/停靠区/检查器/状态栏）。
#pragma once

#include "theme.h"
#include "views.h"
#include "probe.h"

#include <QByteArray>
#include <QHash>
#include <QString>
#include <QWidget>

class QAbstractButton;
class QButtonGroup;
class IDockEngine;
class QLabel;
class QLineEdit;
class QStackedWidget;
class QTabWidget;
class QToolButton;
class QFormLayout;
class QTimer;
class QgsPointXY;

namespace QWK {
class WidgetWindowAgent;
}

namespace spike {

class SysButton;
class Capsule;

class ShellWindow final : public QWidget {
  Q_OBJECT
public:
  struct Options {
    QString engine = QStringLiteral("ads");
    UiStyle style = UiStyle::Qlementine;
    PaleoTheme::Theme theme = PaleoTheme::Theme::Light;
    bool customFrame = true;          // --frame qwk
    QString shotsDir;                 // --shots <dir>
    QString dialogsDir;               // --dialogs <dir>
    QString probePath;                // --probe <file.json>
  };

  explicit ShellWindow(const Options &opts, QWidget *parent = nullptr);
  ~ShellWindow() override;

  ProbeContext probeContext() const;
  // 三维 GL + 网页加载两者就绪（probe 的前置条件）。shots/dialogs 也先等它。
  bool viewsReady() const;
  void setReadyCallback(std::function<void()> fn);

  // --shots / --dialogs 的场景驱动：各自跑完后由 main 决定退出。
  void runShots();
  void runDialogs();

protected:
  void changeEvent(QEvent *e) override;

private:
  QWidget *buildTitleBar();
  QWidget *buildContextRow();
  QWidget *buildActivityBar();
  QWidget *buildStatusBar();
  QWidget *buildSidebar();            // 引擎左面板内容（240）
  QWidget *buildInspector();          // 引擎右面板内容（320）
  QWidget *modulePage(int idx);       // 五个模块页
  void addViewsAndPanels();
  void wireBehavior();
  void applyTheme();

  void selectModule(int idx);         // Ctrl+1..5 / 点击活动栏
  void setEditMode(bool on);
  void setFocusMode(bool on);         // F8：隐藏活动栏+侧栏+检查器+情境行
  void applyLayoutPreset(const QString &name);
  void setTheme(PaleoTheme::Theme t);
  void openTask(const QString &module, const QString &task);
  void onCurrentView(const QString &id);
  void statusReadout(const QgsPointXY &p);

  bool grabWindowTo(const QString &path); // 整窗离屏重绘
  void grabWidgetTo(QWidget *w, const QString &path);

  Options opts_;
  std::unique_ptr<IDockEngine> engine_;
  SpikeViews views_;

  // 镀铬
  QWK::WidgetWindowAgent *agent_ = nullptr;
  QWidget *titleBar_ = nullptr;
  QWidget *titleSpacer_ = nullptr;    // probe 的 titleDragArea
  QLineEdit *search_ = nullptr;
  QWidget *contextRow_ = nullptr;
  QWidget *activityBar_ = nullptr;
  QWidget *statusBar_ = nullptr;
  SysButton *maxButton_ = nullptr;
  Capsule *editCapsule_ = nullptr;
  QLabel *sidebarTitle_ = nullptr;
  QLabel *inspectorTitle_ = nullptr;
  QLabel *taskTitle_ = nullptr;
  QLabel *xyLabel_ = nullptr;
  QTabWidget *inspectorTabs_ = nullptr;
  QFormLayout *taskParams_ = nullptr;
  QWidget *viewTools_ = nullptr;
  QHash<QString, QList<QWidget *>> viewToolSets_;
  QList<QWidget *> editTools_;
  QButtonGroup *activityGroup_ = nullptr;
  QStackedWidget *moduleStack_ = nullptr;

  QWidget *sidebar_ = nullptr;
  QWidget *inspector_ = nullptr;

  bool editMode_ = false;
  bool focusMode_ = false;
  bool leftWasVisible_ = true, rightWasVisible_ = false;
  int module_ = 0;
  QString currentView_ = QStringLiteral("map");
  QByteArray savedLayout_;
  std::function<void()> readyCb_;
  bool readySignaled_ = false;
};

} // namespace spike
