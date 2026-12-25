#include "shellwindow.h"

#include "dockengine.h"
#include "theme.h"

#include "qgis/nativeattributetablehost.h"
#include "qgsattributetabledialog.h"
#include "ui/paleotheme.h"
#include "ui/seismic3d/seismic3dviewpanel.h"
#include "ui/seismic3d/seismic3dviewportwidget.h"
#include "ui/seismic3d/seismiccameracontroller.h"
#include "ui/wellcomposite/wellcompositepanel.h"

#include <qgsmapcanvas.h>
#include <qgslayertreeview.h>
#include <qgsmaptoolpan.h>
#include <qgsmaptoolzoom.h>
#include <qgsmessagebar.h>
#include <qgspointxy.h>
#include <qgsvectorlayer.h>
#include <qgsvectorlayerproperties.h>
#include <qgssymbolselectordialog.h>
#include <qgsprojectionselectiondialog.h>
#include <qgsstyle.h>
#include <qgsfillsymbol.h>
#include <qgssinglesymbolrenderer.h>
#include <qgscoordinatereferencesystem.h>

#include <QWKWidgets/widgetwindowagent.h>
#include <QWKCore/windowagentbase.h>

#include <cstdio>

#include <QAction>
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QEventLoop>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QShortcut>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWebEngineView>
#include <QWebEnginePage>

#include <functional>

namespace spike {

// ============================================================================
// 镀铬小件（自绘，不用 QSS）
// ============================================================================

// 区域底色填充件
class ChromePanel final : public QWidget {
public:
  enum class Bg { Surface, SurfaceAlt, SurfaceAltRaised };
  explicit ChromePanel(Bg bg, QWidget *parent = nullptr) : QWidget(parent), bg_(bg) {}
  void setBorderOn(bool on) { border_ = on; }
  void setBorderEdge(Qt::Edge e) { edge_ = e; }

protected:
  void paintEvent(QPaintEvent *) override {
    QPainter p(this);
    const auto &t = tokens();
    const QColor bg = bg_ == Bg::Surface          ? t.surface
                      : bg_ == Bg::SurfaceAlt     ? t.surfaceAlt
                                                  : t.surfaceAltRaised;
    p.fillRect(rect(), bg);
    if (border_)
      p.fillRect(edge_ == Qt::TopEdge ? QRect(0, 0, width(), 1)
                                      : QRect(0, height() - 1, width(), 1),
                 t.border);
  }

private:
  Bg bg_;
  bool border_ = false;
  Qt::Edge edge_ = Qt::BottomEdge;
};

// 文字胶囊（浏览/编辑中、频道）：圆角描边 + 语义底色；点击走 onClick。
class Capsule final : public QWidget {
public:
  enum class Kind { Neutral, Warning };
  explicit Capsule(QWidget *parent = nullptr) : QWidget(parent) {
    setFixedHeight(20);
    setCursor(Qt::PointingHandCursor);
  }
  void setKind(Kind k) { kind_ = k; update(); }
  void setText(const QString &s) {
    text_ = s;
    QFontMetrics fm(PaleoTheme::bodyFont(tokens().labelPt));
    setFixedWidth(fm.horizontalAdvance(s) + 20);
    update();
  }
  std::function<void()> onClick;

protected:
  void paintEvent(QPaintEvent *) override {
    const auto &t = tokens();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor bg = kind_ == Kind::Warning ? t.warningBg : t.surfaceAltRaised;
    const QColor fg = kind_ == Kind::Warning ? t.warningText : t.textMuted;
    const QColor bd = kind_ == Kind::Warning ? t.warning : t.border;
    p.setPen(QPen(bd, 1));
    p.setBrush(bg);
    const QRectF r = rect().adjusted(0.5, 0.5, -0.5, -0.5);
    p.drawRoundedRect(r, r.height() / 2, r.height() / 2);
    p.setPen(fg);
    p.setFont(PaleoTheme::bodyFont(t.labelPt));
    p.drawText(rect(), Qt::AlignCenter, text_);
  }
  void mouseReleaseEvent(QMouseEvent *e) override {
    if (onClick)
      onClick();
    QWidget::mouseReleaseEvent(e);
  }

private:
  Kind kind_ = Kind::Neutral;
  QString text_;
};

// 活动栏按钮：48×52，20px 图标在上 + 8pt 文字在下；选中 = 左 2px primary 条。
class ActivityButton final : public QAbstractButton {
public:
  ActivityButton(const QString &iconName, const QString &text, QWidget *parent = nullptr)
      : QAbstractButton(parent), iconName_(iconName), text_(text) {
    setFixedSize(48, 52);
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setToolTip(text);
  }

protected:
  void paintEvent(QPaintEvent *) override {
    const auto &t = tokens();
    QPainter p(this);
    const QColor fg = isChecked() ? t.primaryText : t.textMuted;
    if (isChecked())
      p.fillRect(0, 6, 2, height() - 12, t.primary);
    spike::icon(iconName_, fg, 20).paint(&p, QRect(0, 6, width(), 20));
    p.setPen(fg);
    p.setFont(PaleoTheme::bodyFont(t.labelPt));
    p.drawText(QRect(0, height() - 22, width(), 18), Qt::AlignCenter, text_);
  }

private:
  QString iconName_, text_;
};

// 系统按钮（min/max/close）：46×40 自绘，close 悬停 error 底。
class SysButton final : public QAbstractButton {
public:
  enum class Glyph { Min, Max, Restore, Close };
  SysButton(Glyph g, QWidget *parent = nullptr) : QAbstractButton(parent), glyph_(g) {
    setFixedSize(46, 40);
    setAttribute(Qt::WA_Hover, true);
  }
  void setGlyph(Glyph g) { glyph_ = g; update(); }

protected:
  void paintEvent(QPaintEvent *) override {
    const auto &t = tokens();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const bool hot = underMouse();
    if (hot)
      p.fillRect(rect(), glyph_ == Glyph::Close ? t.error : t.surfaceAltRaised);
    const QColor fg = (hot && glyph_ == Glyph::Close) ? t.onPrimary : t.text;
    p.setPen(QPen(fg, 1.3));
    const int cx = width() / 2, cy = height() / 2;
    switch (glyph_) {
    case Glyph::Min:
      p.drawLine(cx - 5, cy + 1, cx + 5, cy + 1);
      break;
    case Glyph::Max:
      p.drawRect(cx - 5, cy - 5, 10, 10);
      break;
    case Glyph::Restore:
      p.drawRect(cx - 5, cy - 3, 8, 8);
      p.drawPolyline(QPolygonF{QPointF(cx - 3, cy - 5), QPointF(cx + 5, cy - 5),
                               QPointF(cx + 5, cy + 3), QPointF(cx + 3, cy + 3)});
      break;
    case Glyph::Close:
      p.drawLine(cx - 5, cy - 5, cx + 5, cy + 5);
      p.drawLine(cx + 5, cy - 5, cx - 5, cy + 5);
      break;
    }
  }

private:
  Glyph glyph_;
};

namespace {

// 徽记的油漆工（QObject 过滤器，不改控件类型）。
class MarkPainter final : public QObject {
public:
  using QObject::QObject;
  bool eventFilter(QObject *watched, QEvent *e) override {
    if (e->type() == QEvent::Paint) {
      auto *w = qobject_cast<QWidget *>(watched);
      QPainter p(w);
      p.setRenderHint(QPainter::Antialiasing);
      const auto &t = tokens();
      p.setPen(Qt::NoPen);
      p.setBrush(t.primary);
      p.drawRoundedRect(w->rect(), 4, 4);
      p.setPen(t.onPrimary);
      auto f = PaleoTheme::bodyFont(10);
      f.setWeight(QFont::DemiBold);
      p.setFont(f);
      p.drawText(w->rect(), Qt::AlignCenter, QStringLiteral("P"));
      return true;
    }
    return false;
  }
};

QToolButton *toolBtn(const QString &iconName, const QString &tip, QWidget *parent) {
  auto *b = new QToolButton(parent);
  b->setAutoRaise(true);
  b->setFixedSize(24, 24);
  b->setIconSize(QSize(16, 16));
  b->setToolTip(tip);
  b->setIcon(icon(iconName, 16));
  return b;
}

QToolButton *textBtn(const QString &text, const QString &tip, QWidget *parent,
                     const QString &iconName = QString()) {
  auto *b = new QToolButton(parent);
  b->setText(text);
  b->setToolTip(tip);
  b->setFont(PaleoTheme::bodyFont(tokens().bodyPt));
  b->setFixedHeight(28);
  if (!iconName.isEmpty()) {
    b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    b->setIcon(icon(iconName, 16));
    b->setIconSize(QSize(16, 16));
  }
  return b;
}

QLabel *label(const QString &s, QWidget *parent, const QColor &color, int pt = 9,
              int weight = QFont::Normal) {
  auto *l = new QLabel(s, parent);
  QFont f = PaleoTheme::bodyFont(pt);
  f.setWeight(QFont::Weight(weight));
  l->setFont(f);
  auto pal = l->palette();
  pal.setColor(QPalette::WindowText, color);
  l->setPalette(pal);
  return l;
}

QLabel *monoLabel(const QString &s, QWidget *parent) {
  auto *l = new QLabel(s, parent);
  l->setFont(PaleoTheme::monoFont(tokens().monoPt));
  auto pal = l->palette();
  pal.setColor(QPalette::WindowText, tokens().textMuted);
  l->setPalette(pal);
  return l;
}

void spin(int ms) {
  QEventLoop loop;
  QTimer::singleShot(ms, &loop, &QEventLoop::quit);
  loop.exec();
}

} // namespace

// ============================================================================
// ShellWindow
// ============================================================================

ShellWindow::~ShellWindow() = default;

ShellWindow::ShellWindow(const Options &opts, QWidget *parent)
    : QWidget(parent), opts_(opts) {
  setObjectName(QStringLiteral("paleo.shellWindow"));
  setWindowTitle(QStringLiteral("Paleo Workbench — HY 三角洲演示工区"));
  resize(1440, 900);
  move(40, 40);

  // 后台进程抢不到前台锁，窗口会留在其它应用之下——屏幕抓图只能抓到桌面。
  // 批处理模式钉 topmost，保证抓图与探针量到的都是真窗口。
  if (!opts.shotsDir.isEmpty() || !opts.dialogsDir.isEmpty() || !opts.probePath.isEmpty())
    setWindowFlag(Qt::WindowStaysOnTopHint, true);

  views_ = createViews(this);
  for (const auto &w : views_.warnings)
    qWarning().noquote() << "ui-shell spike:" << w;

  auto *root = new QVBoxLayout(this);
  root->setContentsMargins(0, 0, 0, 0);
  root->setSpacing(0);

  titleBar_ = buildTitleBar();
  contextRow_ = buildContextRow();
  root->addWidget(titleBar_);
  root->addWidget(contextRow_);

  // 停靠引擎嵌在「活动栏右侧、情境工具行下方」。
  auto *body = new QHBoxLayout;
  body->setContentsMargins(0, 0, 0, 0);
  body->setSpacing(0);
  activityBar_ = buildActivityBar();
  body->addWidget(activityBar_);
  body->addWidget(vline());
  engine_ = createDockEngine(opts_.engine, this);
  engine_->root()->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  body->addWidget(engine_->root(), 1);
  root->addLayout(body, 1);

  statusBar_ = buildStatusBar();
  root->addWidget(statusBar_);

  // 面板内容建好 → 交给引擎（左栏 240 / 检查器 320）。
  sidebar_ = buildSidebar();
  inspector_ = buildInspector();
  addViewsAndPanels();
  wireBehavior();
  applyTheme();

  // 自定义边框（QWindowKit 只服务这一个顶层窗）
  if (opts_.customFrame) {
    setAttribute(Qt::WA_DontCreateNativeAncestors, true);
    agent_ = new QWK::WidgetWindowAgent(this);
    agent_->setup(this);
    agent_->setTitleBar(titleBar_);
    agent_->setWindowAttribute(QStringLiteral("dark-mode"),
                               currentTheme() == PaleoTheme::Theme::Dark);
    // 标题栏内交互子控件标成 hit-test-visible，其余区域保持拖动。
    const auto interactive = titleBar_->findChildren<QWidget *>();
    for (auto *w : interactive)
      if (qobject_cast<QAbstractButton *>(w) || qobject_cast<QLineEdit *>(w) ||
          dynamic_cast<Capsule *>(w))
        agent_->setHitTestVisible(w, true);
    if (auto *minB = titleBar_->findChild<QAbstractButton *>(QStringLiteral("titlebar.min")))
      agent_->setSystemButton(QWK::WindowAgentBase::Minimize, minB);
    agent_->setSystemButton(QWK::WindowAgentBase::Maximize, maxButton_);
    if (auto *closeB =
            titleBar_->findChild<QAbstractButton *>(QStringLiteral("titlebar.close")))
      agent_->setSystemButton(QWK::WindowAgentBase::Close, closeB);
  }

  // web 加载完成 + GL 就绪 → shots/dialogs/probe 各自续走
  views_.web->setProperty("loaded", false);
  connect(views_.web, &QWebEngineView::loadFinished, this,
          [this] { views_.web->setProperty("loaded", true); });
  auto *readyTimer = new QTimer(this);
  readyTimer->setInterval(150);
  auto *ticks = new int(0);
  connect(readyTimer, &QTimer::timeout, this, [this, readyTimer, ticks] {
    // KDDW 的中央组在 show 后才建好，构造期那次 activate 会被丢掉——
    // 可见前头 ~3 秒每拍重试；其余引擎的 activate 幂等，多调无害。
    if (*ticks <= 20 && views_.seismic && !views_.seismic->isVisible())
      engine_->activate(QStringLiteral("seismic3d"));
    if (viewsReady() && !readySignaled_) {
      readySignaled_ = true;
      readyTimer->stop();
      if (readyCb_)
        readyCb_();
      return;
    }
    if (++*ticks % 40 == 0)
      std::fprintf(
          stderr,
          "ready wait: gl=%d web=%d seismicVis=%d seismicCur=%d rootVis=%d "
          "mapCur=%d\n",
          int(views_.viewport && views_.viewport->isGlReady()),
          int(views_.web && views_.web->property("loaded").toBool()),
          int(views_.seismic && views_.seismic->isVisible()),
          engine_ ? int(engine_->isCurrent(QStringLiteral("seismic3d"))) : -1,
          engine_ ? int(engine_->root()->isVisible()) : -1,
          engine_ ? int(engine_->isCurrent(QStringLiteral("map"))) : -1);
  });
  connect(readyTimer, &QObject::destroyed, this, [ticks] { delete ticks; });
  readyTimer->start();
}

ProbeContext ShellWindow::probeContext() const {
  ProbeContext ctx;
  ctx.window = const_cast<ShellWindow *>(this);
  ctx.engine = engine_.get();
  ctx.map = {"map", views_.map};
  ctx.seismic3d = {"seismic3d", views_.seismic};
  ctx.web = {"web", views_.web};
  ctx.well = {"well", views_.well};
  ctx.leftPanelId = QStringLiteral("sidebar");
  ctx.canvas = views_.canvas;
  ctx.viewport = views_.viewport;
  ctx.webView = views_.web;
  ctx.titleDragArea = titleSpacer_;
  ctx.maximizeButton = maxButton_;
  ctx.customFrame = opts_.customFrame;
  return ctx;
}

bool ShellWindow::viewsReady() const {
  const bool glOk = views_.viewport && views_.viewport->isGlReady();
  const bool webOk = views_.web && views_.web->property("loaded").toBool();
  return glOk && webOk;
}

void ShellWindow::setReadyCallback(std::function<void()> fn) { readyCb_ = std::move(fn); }

void ShellWindow::changeEvent(QEvent *e) {
  QWidget::changeEvent(e);
  if (e->type() == QEvent::WindowStateChange && maxButton_)
    maxButton_->setGlyph(isMaximized() ? SysButton::Glyph::Restore : SysButton::Glyph::Max);
}

// ============================================================================
// 标题栏（40，surfaceAlt 底，下边 1px）
// ============================================================================

QWidget *ShellWindow::buildTitleBar() {
  auto *bar = new ChromePanel(ChromePanel::Bg::SurfaceAlt, this);
  bar->setBorderOn(true);
  bar->setFixedHeight(40);
  auto *h = new QHBoxLayout(bar);
  h->setContentsMargins(10, 0, 0, 0);
  h->setSpacing(4);

  // 应用徽记：primary 底 4px 圆角 + "P"
  auto *mark = new QWidget(bar);
  mark->setFixedSize(20, 20);
  mark->setObjectName(QStringLiteral("titlebar.appMark"));
  auto *markPaint = new MarkPainter(mark);
  mark->installEventFilter(markPaint);
  h->addWidget(mark);
  h->addSpacing(6);

  // 工程名按钮（500 字重 + ▾ + 菜单）
  auto *projectBtn = new QToolButton(bar);
  projectBtn->setText(QStringLiteral("HY 三角洲演示工区"));
  projectBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  projectBtn->setPopupMode(QToolButton::InstantPopup);
  projectBtn->setIcon(icon(QStringLiteral("navigation/chevron-down"), 12));
  projectBtn->setIconSize(QSize(12, 12));
  projectBtn->setFont(PaleoTheme::bodyFont(tokens().bodyPt));
  projectBtn->setFixedHeight(28);
  auto *projectMenu = new QMenu(projectBtn);
  projectMenu->addAction(QStringLiteral("新建工程…"));
  projectMenu->addAction(QStringLiteral("打开工程…"));
  projectMenu->addSeparator();
  projectMenu->addAction(QStringLiteral("坐标与底图…"));
  projectMenu->addAction(QStringLiteral("最近工程"));
  projectBtn->setMenu(projectMenu);
  h->addWidget(projectBtn);

  // 「未保存」文字（平时隐藏；工程菜单动作或保存触发演示）
  auto *unsaved = label(QStringLiteral("未保存"), bar, tokens().warning, tokens().labelPt);
  unsaved->setObjectName(QStringLiteral("titlebar.unsaved"));
  unsaved->setVisible(false);
  h->addWidget(unsaved);
  QObject::connect(projectMenu, &QMenu::triggered, this,
                   [unsaved](QAction *) { unsaved->setVisible(true); });

  // 中空拖动区（probe 的 titleDragArea）——纯空白，保持 caption 拖动。
  titleSpacer_ = new QWidget(bar);
  titleSpacer_->setObjectName(QStringLiteral("titlebar.dragArea"));
  titleSpacer_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  h->addWidget(titleSpacer_, 1);

  // 搜索框 360×28（Ctrl+K）
  search_ = new QLineEdit(bar);
  search_->setObjectName(QStringLiteral("titlebar.search"));
  search_->setPlaceholderText(QStringLiteral("搜索命令、视图、任务…"));
  search_->setFixedSize(360, 28);
  auto *kbd = new QAction(search_);
  kbd->setText(QStringLiteral("Ctrl+K"));
  search_->addAction(kbd, QLineEdit::TrailingPosition);
  h->addWidget(search_);

  auto *spacer2 = new QWidget(bar);
  spacer2->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  h->addWidget(spacer2, 1);

  // 撤销 / 重做 / 保存
  for (const auto &op :
       {QPair<QString, QString>{"action/undo", QStringLiteral("撤销")},
        {"action/redo", QStringLiteral("重做")},
        {"action/save", QStringLiteral("保存工程")}}) {
    auto *b = toolBtn(op.first, op.second, bar);
    if (op.first == QLatin1String("action/save"))
      QObject::connect(b, &QToolButton::clicked, this,
                       [unsaved] { unsaved->setVisible(false); });
    h->addWidget(b);
  }
  h->addSpacing(4);
  h->addWidget(vline());
  h->addSpacing(4);

  // 任务 / Agent / 布局
  auto *tasksBtn = textBtn(QStringLiteral("任务"), QStringLiteral("任务面板"), bar,
                           QStringLiteral("misc/task"));
  QObject::connect(tasksBtn, &QToolButton::clicked, this, [this] {
    engine_->setPanelVisible(QStringLiteral("inspector"), true);
    inspectorTabs_->setCurrentIndex(1);
  });
  h->addWidget(tasksBtn);

  auto *agentBtn = textBtn(QStringLiteral("Agent"), QStringLiteral("Agent 会话"), bar,
                           QStringLiteral("misc/stars"));
  QObject::connect(agentBtn, &QToolButton::clicked, this, [this] {
    engine_->setPanelVisible(QStringLiteral("inspector"), true);
    inspectorTabs_->setCurrentIndex(2);
  });
  h->addWidget(agentBtn);

  auto *layoutBtn = textBtn(QStringLiteral("布局"), QStringLiteral("布局预设"), bar,
                            QStringLiteral("misc/items-grid"));
  layoutBtn->setPopupMode(QToolButton::InstantPopup);
  auto *layoutMenu = new QMenu(layoutBtn);
  for (const auto &preset : {QStringLiteral("编图"), QStringLiteral("井震对照"),
                            QStringLiteral("地震解释"), QStringLiteral("版本对比")})
    QObject::connect(layoutMenu->addAction(preset), &QAction::triggered, this,
                     [this, preset] { applyLayoutPreset(preset); });
  layoutMenu->addSeparator();
  QObject::connect(layoutMenu->addAction(QStringLiteral("记住当前布局")),
                   &QAction::triggered, this,
                   [this] { savedLayout_ = engine_->saveLayout(); });
  QObject::connect(layoutMenu->addAction(QStringLiteral("还原上次布局")),
                   &QAction::triggered, this, [this] {
                     if (!savedLayout_.isEmpty())
                       engine_->restoreLayout(savedLayout_);
                   });
  layoutBtn->setMenu(layoutMenu);
  h->addWidget(layoutBtn);
  h->addSpacing(4);

  // 主题切换（深/浅）
  auto *themeBtn = toolBtn(QStringLiteral("misc/moon"), QStringLiteral("深 / 浅主题"), bar);
  themeBtn->setObjectName(QStringLiteral("titlebar.theme"));
  QObject::connect(themeBtn, &QToolButton::clicked, this, [this, themeBtn] {
    setTheme(currentTheme() == PaleoTheme::Theme::Light ? PaleoTheme::Theme::Dark
                                                      : PaleoTheme::Theme::Light);
    themeBtn->setIcon(icon(QStringLiteral("misc/moon"), 16));
  });
  h->addWidget(themeBtn);
  h->addSpacing(8);

  // 系统按钮 46×40
  auto *minB = new SysButton(SysButton::Glyph::Min, bar);
  minB->setObjectName(QStringLiteral("titlebar.min"));
  minB->setToolTip(QStringLiteral("最小化"));
  maxButton_ = new SysButton(SysButton::Glyph::Max, bar);
  maxButton_->setObjectName(QStringLiteral("titlebar.max"));
  maxButton_->setToolTip(QStringLiteral("最大化"));
  auto *closeB = new SysButton(SysButton::Glyph::Close, bar);
  closeB->setObjectName(QStringLiteral("titlebar.close"));
  closeB->setToolTip(QStringLiteral("关闭"));
  h->addWidget(minB);
  h->addWidget(maxButton_);
  h->addWidget(closeB);
  QObject::connect(minB, &QAbstractButton::clicked, this, &QWidget::showMinimized);
  QObject::connect(maxButton_, &QAbstractButton::clicked, this, [this] {
    isMaximized() ? showNormal() : showMaximized();
  });
  QObject::connect(closeB, &QAbstractButton::clicked, this, &QWidget::close);
  return bar;
}

// ============================================================================
// 情境工具行（32，surface 底，下边 1px）
// ============================================================================

QWidget *ShellWindow::buildContextRow() {
  auto *row = new ChromePanel(ChromePanel::Bg::Surface, this);
  row->setBorderOn(true);
  row->setFixedHeight(32);
  row->setObjectName(QStringLiteral("contextRow"));
  auto *h = new QHBoxLayout(row);
  h->setContentsMargins(8, 0, 8, 0);
  h->setSpacing(4);

  // 空间上下文 chips（非空间视图隐藏）
  auto *ctxBox = new QWidget(row);
  ctxBox->setObjectName(QStringLiteral("contextRow.spatial"));
  auto *ch = new QHBoxLayout(ctxBox);
  ch->setContentsMargins(0, 0, 0, 0);
  ch->setSpacing(4);
  for (const auto &s : {QStringLiteral("界限 D61"), QStringLiteral("层段 C3–C6")}) {
    auto *b = new QToolButton(ctxBox);
    b->setText(s + QStringLiteral(" ▾"));
    b->setFont(PaleoTheme::bodyFont(tokens().bodyPt));
    b->setFixedHeight(24);
    b->setPopupMode(QToolButton::InstantPopup);
    auto *m = new QMenu(b);
    m->addAction(s + QStringLiteral("（当前）"));
    m->addAction(QStringLiteral("切换…"));
    b->setMenu(m);
    ch->addWidget(b);
  }
  h->addWidget(ctxBox);
  h->addWidget(vline());
  h->addSpacing(4);

  // 当前视图工具（24×24 图标按钮；按视图切换显隐）
  viewTools_ = new QWidget(row);
  viewTools_->setObjectName(QStringLiteral("contextRow.tools"));
  viewTools_->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
  auto *th = new QHBoxLayout(viewTools_);
  th->setContentsMargins(0, 0, 0, 0);
  th->setSpacing(2);
  th->setSizeConstraint(QLayout::SetMinimumSize);
  h->addWidget(viewTools_);

  auto addSet = [&](const QString &viewId, bool visible) {
    auto *set = new QWidget(viewTools_);
    auto *sh = new QHBoxLayout(set);
    sh->setContentsMargins(0, 0, 0, 0);
    sh->setSpacing(2);
    th->addWidget(set);
    set->setVisible(visible);
    viewToolSets_[viewId].append(set);
    return sh;
  };

  // ---- map 工具（真实动作接 canvas）----
  {
    auto *sh = addSet(QStringLiteral("map"), true);
    auto *pan = toolBtn(QStringLiteral("action/drag"), QStringLiteral("平移"), viewTools_);
    pan->setCheckable(true);
    pan->setChecked(true);
    connect(pan, &QToolButton::toggled, this, [this](bool on) {
      if (on)
        views_.canvas->setMapTool(new QgsMapToolPan(views_.canvas));
    });
    auto *zin = toolBtn(QStringLiteral("action/zoom-in"), QStringLiteral("放大"), viewTools_);
    auto *zout = toolBtn(QStringLiteral("action/zoom-out"), QStringLiteral("缩小"), viewTools_);
    auto *zfit = toolBtn(QStringLiteral("action/zoom-fit"), QStringLiteral("全图"), viewTools_);
    connect(zin, &QToolButton::clicked, this, [this] { views_.canvas->zoomIn(); });
    connect(zout, &QToolButton::clicked, this, [this] { views_.canvas->zoomOut(); });
    connect(zfit, &QToolButton::clicked, this, [this] {
      views_.canvas->zoomToFullExtent();
      views_.canvas->refresh();
    });
    auto *sel = toolBtn(QStringLiteral("navigation/crosshair"), QStringLiteral("框选缩放"),
                        viewTools_);
    sel->setCheckable(true);
    connect(sel, &QToolButton::toggled, this, [this](bool on) {
      if (on)
        views_.canvas->setMapTool(new QgsMapToolZoom(views_.canvas, false));
    });
    for (auto *b : {pan, zin, zout, zfit, sel})
      sh->addWidget(b);
    // 编辑工具只在编辑态出现
    for (const auto &n : {QStringLiteral("misc/pen"), QStringLiteral("action/crop"),
                          QStringLiteral("misc/magnet")}) {
      auto *b = toolBtn(n, QStringLiteral("编辑工具"), viewTools_);
      b->setVisible(false);
      sh->addWidget(b);
      editTools_.append(b);
    }
  }
  // ---- seismic3d ----
  {
    auto *sh = addSet(QStringLiteral("seismic3d"), false);
    auto *cam = toolBtn(QStringLiteral("action/zoom-original"), QStringLiteral("复位视角"),
                        viewTools_);
    connect(cam, &QToolButton::clicked, this, [this] {
      seismic::SeismicCameraController::CameraState s;
      s.yaw = -31.f;
      s.pitch = 24.f;
      s.distance = 7.5f;
      s.target = {0.f, 0.f, 0.f};
      if (views_.viewport)
        views_.viewport->restoreCamera(s);
    });
    auto *labels = toolBtn(QStringLiteral("misc/tag"), QStringLiteral("井位标签"), viewTools_);
    labels->setCheckable(true);
    labels->setChecked(true);
    connect(labels, &QToolButton::toggled, this,
            [this](bool on) { views_.seismic->setWellLabelsVisible(on); });
    sh->addWidget(cam);
    sh->addWidget(labels);
  }
  // ---- web ----
  {
    auto *sh = addSet(QStringLiteral("web"), false);
    auto *reload = toolBtn(QStringLiteral("action/redo"), QStringLiteral("重新加载"),
                           viewTools_);
    connect(reload, &QToolButton::clicked, this, [this] { views_.web->reload(); });
    sh->addWidget(reload);
  }
  // ---- well ----
  {
    auto *sh = addSet(QStringLiteral("well"), false);
    auto *cfg = toolBtn(QStringLiteral("misc/tool"), QStringLiteral("曲线配置"), viewTools_);
    connect(cfg, &QToolButton::clicked, this,
            [this] { views_.well->openCurveConfigDialog(); });
    auto *bm = toolBtn(QStringLiteral("navigation/bookmark"), QStringLiteral("添加深度书签"),
                       viewTools_);
    connect(bm, &QToolButton::clicked, this, [this] {
      views_.well->addBookmark(QStringLiteral("标记"), 1200.0);
    });
    sh->addWidget(cfg);
    sh->addWidget(bm);
  }

  h->addStretch();
  h->addWidget(vline());
  h->addSpacing(4);

  // 右侧：编辑状态胶囊 + 联动频道 + 输出 ▾
  editCapsule_ = new Capsule(row);
  editCapsule_->setText(QStringLiteral("浏览"));
  editCapsule_->setToolTip(QStringLiteral("点击切换编辑状态"));
  editCapsule_->onClick = [this] { setEditMode(!editMode_); };
  h->addWidget(editCapsule_);

  auto *chanBtn = new QToolButton(row);
  chanBtn->setText(QStringLiteral("联动 A ▾"));
  chanBtn->setFont(PaleoTheme::bodyFont(tokens().bodyPt));
  chanBtn->setFixedHeight(24);
  chanBtn->setPopupMode(QToolButton::InstantPopup);
  auto *chanMenu = new QMenu(chanBtn);
  for (const auto &c : {QStringLiteral("联动 A（当前）"), QStringLiteral("联动 B"),
                        QStringLiteral("联动 C"), QStringLiteral("关闭联动")})
    chanMenu->addAction(c);
  chanBtn->setMenu(chanMenu);
  h->addWidget(chanBtn);

  auto *outBtn = new QToolButton(row);
  outBtn->setText(QStringLiteral("输出 ▾"));
  outBtn->setFont(PaleoTheme::bodyFont(tokens().bodyPt));
  outBtn->setFixedHeight(24);
  outBtn->setPopupMode(QToolButton::InstantPopup);
  auto *outMenu = new QMenu(outBtn);
  for (const auto &o : {QStringLiteral("导出图片…"), QStringLiteral("导出版面…"),
                        QStringLiteral("版本标记…"), QStringLiteral("验证…"),
                        QStringLiteral("发布…")})
    outMenu->addAction(o);
  outBtn->setMenu(outMenu);
  h->addWidget(outBtn);
  return row;
}

// ============================================================================
// 活动栏（48，surfaceAlt）
// ============================================================================

QWidget *ShellWindow::buildActivityBar() {
  auto *bar = new ChromePanel(ChromePanel::Bg::SurfaceAlt, this);
  bar->setFixedWidth(48);
  auto *v = new QVBoxLayout(bar);
  v->setContentsMargins(0, 6, 0, 6);
  v->setSpacing(2);

  activityGroup_ = new QButtonGroup(bar);
  activityGroup_->setExclusive(true);
  static const char *kModules[][2] = {
      {"misc/library", "数据"}, {"misc/tracklist", "地层"},
      {"misc/function-curve", "单井"}, {"misc/wave", "地震"},
      {"misc/globe", "编图"},
  };
  int i = 0;
  for (const auto &m : kModules) {
    auto *b = new ActivityButton(QString::fromLatin1(m[0]), QString::fromUtf8(m[1]), bar);
    connect(b, &QAbstractButton::clicked, this, [this, i] { selectModule(i); });
    activityGroup_->addButton(b, i++);
    v->addWidget(b);
  }
  activityGroup_->button(0)->setChecked(true);

  v->addStretch();
  auto *settings = new ActivityButton(QStringLiteral("misc/tool"), QStringLiteral("设置"), bar);
  auto *help = new ActivityButton(QStringLiteral("misc/question"), QStringLiteral("帮助"), bar);
  settings->setCheckable(false);
  help->setCheckable(false);
  connect(settings, &QAbstractButton::clicked, this,
          [this] { openTask(QStringLiteral("设置"), QStringLiteral("偏好")); });
  v->addWidget(settings);
  v->addWidget(help);
  return bar;
}

// ============================================================================
// 侧栏（240）/ 检查器（320）
// ============================================================================

QWidget *ShellWindow::buildSidebar() {
  auto *box = new QWidget(this);
  auto *v = new QVBoxLayout(box);
  v->setContentsMargins(0, 0, 0, 0);
  v->setSpacing(0);

  // 标题行 32：模块名 9pt 600 + 模块动作（数据 → 导入 ▾）
  auto *titleRow = new QWidget(box);
  titleRow->setFixedHeight(32);
  auto *th = new QHBoxLayout(titleRow);
  th->setContentsMargins(12, 0, 8, 0);
  sidebarTitle_ = label(QStringLiteral("数据"), titleRow, tokens().text, tokens().bodyPt,
                        QFont::DemiBold);
  th->addWidget(sidebarTitle_);
  th->addStretch();
  auto *importBtn = new QToolButton(titleRow);
  importBtn->setObjectName(QStringLiteral("sidebar.import"));
  importBtn->setText(QStringLiteral("导入 ▾"));
  importBtn->setFont(PaleoTheme::bodyFont(tokens().labelPt));
  importBtn->setFixedHeight(22);
  importBtn->setPopupMode(QToolButton::InstantPopup);
  auto *importMenu = new QMenu(importBtn);
  for (const auto &a : {QStringLiteral("导入 SEG-Y…"), QStringLiteral("导入 LAS…"),
                        QStringLiteral("导入矢量…"), QStringLiteral("拖放即导入")})
    importMenu->addAction(a);
  importBtn->setMenu(importMenu);
  th->addWidget(importBtn);
  v->addWidget(titleRow);
  v->addWidget(hline());

  // 上：模块页（资料树 + 任务列表）；下：视图内容（原生层树）
  auto *split = new QSplitter(Qt::Vertical, box);
  split->setChildrenCollapsible(false);
  split->setHandleWidth(4);

  moduleStack_ = new QStackedWidget(box);
  for (int i = 0; i < 5; ++i)
    moduleStack_->addWidget(modulePage(i));
  split->addWidget(moduleStack_);

  auto *lower = new QWidget(box);
  auto *lv = new QVBoxLayout(lower);
  lv->setContentsMargins(0, 0, 0, 0);
  lv->setSpacing(0);
  auto *capRow = new QWidget(lower);
  capRow->setFixedHeight(26);
  auto *crh = new QHBoxLayout(capRow);
  crh->setContentsMargins(12, 0, 8, 0);
  crh->addWidget(label(QStringLiteral("视图内容"), capRow, tokens().textMuted,
                       tokens().labelPt, QFont::DemiBold));
  crh->addStretch();
  lv->addWidget(capRow);
  lv->addWidget(hline());
  lv->addWidget(views_.layerTree, 1);
  split->addWidget(lower);
  split->setSizes({460, 320});
  v->addWidget(split, 1);
  return box;
}

QWidget *ShellWindow::modulePage(int idx) {
  static const char *kNames[] = {"数据", "地层", "单井", "地震", "编图"};
  auto *page = new QWidget;
  auto *v = new QVBoxLayout(page);
  v->setContentsMargins(0, 0, 0, 4);
  v->setSpacing(0);

  auto addSection = [&](const QString &s) {
    auto *cap = new QWidget(page);
    cap->setFixedHeight(26);
    auto *ch = new QHBoxLayout(cap);
    ch->setContentsMargins(12, 0, 8, 0);
    ch->addWidget(label(s, cap, tokens().textMuted, tokens().labelPt, QFont::DemiBold));
    ch->addStretch();
    v->addWidget(cap);
  };

  addSection(QStringLiteral("资料"));
  auto *tree = new QTreeWidget(page);
  tree->setObjectName(QStringLiteral("sidebar.tree.%1").arg(idx));
  tree->setHeaderHidden(true);
  tree->setIndentation(14);
  const auto addItem = [&](QTreeWidgetItem *parent, const QString &text,
                           const QString &viewId = QString()) {
    auto *it = parent ? new QTreeWidgetItem(parent, QStringList{text})
                      : new QTreeWidgetItem(tree, QStringList{text});
    it->setData(0, Qt::UserRole, viewId);
    return it;
  };
  switch (idx) {
  case 0: {
    auto *ws = addItem(nullptr, QStringLiteral("HY 三角洲演示工区"));
    addItem(ws, QStringLiteral("地图视图（相图）"), QStringLiteral("map"));
    addItem(ws, QStringLiteral("三维体 survey_3d.sgy"), QStringLiteral("seismic3d"));
    addItem(ws, QStringLiteral("审阅稿（Office 替身）"), QStringLiteral("web"));
    addItem(ws, QStringLiteral("A1.Las 单井曲线"), QStringLiteral("well"));
    addItem(ws, QStringLiteral("矢量层 ×6（GeoJSON）"), QStringLiteral("map"));
    break;
  }
  case 1: {
    auto *g = addItem(nullptr, QStringLiteral("层序格架"));
    addItem(g, QStringLiteral("D61 界限"), QStringLiteral("map"));
    addItem(g, QStringLiteral("C3–C6 层段"), QStringLiteral("map"));
    addItem(g, QStringLiteral("地层对比表"));
    break;
  }
  case 2: {
    auto *g = addItem(nullptr, QStringLiteral("井列表"));
    addItem(g, QStringLiteral("A1（综合图）"), QStringLiteral("well"));
    addItem(g, QStringLiteral("HY-01"), QStringLiteral("map"));
    addItem(g, QStringLiteral("HY-05"), QStringLiteral("map"));
    break;
  }
  case 3: {
    auto *g = addItem(nullptr, QStringLiteral("三维体"));
    addItem(g, QStringLiteral("survey_3d（4 MB）"), QStringLiteral("seismic3d"));
    addItem(g, QStringLiteral("层位 horizon"));
    addItem(g, QStringLiteral("断层"));
    break;
  }
  default: {
    auto *g = addItem(nullptr, QStringLiteral("图件"));
    addItem(g, QStringLiteral("沉积相图 D61"), QStringLiteral("map"));
    addItem(g, QStringLiteral("等值线图"));
    addItem(g, QStringLiteral("图集"));
    break;
  }
  }
  tree->expandAll();
  connect(tree, &QTreeWidget::itemDoubleClicked, this,
          [this](QTreeWidgetItem *it, int) {
            const QString viewId = it->data(0, Qt::UserRole).toString();
            if (!viewId.isEmpty())
              engine_->activate(viewId);
          });
  v->addWidget(tree, 1);

  addSection(QStringLiteral("任务"));
  auto *tasks = new QListWidget(page);
  tasks->setObjectName(QStringLiteral("sidebar.tasks.%1").arg(idx));
  static const char *kTasks[][4] = {
      {"导入数据", "数据预览", "质量检查", nullptr},
      {"界限标定", "地层对比", "层位追踪", nullptr},
      {"综合图编制", "曲线重采样", "深度校正", nullptr},
      {"层位解释", "属性提取", "体切片", nullptr},
      {"单因素成图", "相图合成", "图件发布", nullptr},
  };
  for (const char *t : kTasks[idx])
    if (t)
      new QListWidgetItem(QString::fromUtf8(t), tasks);
  tasks->setFixedHeight(96);
  connect(tasks, &QListWidget::itemClicked, this, [this, idx](QListWidgetItem *it) {
    openTask(QString::fromUtf8(kNames[idx]), it->text());
  });
  v->addWidget(tasks);
  return page;
}

QWidget *ShellWindow::buildInspector() {
  auto *box = new QWidget(this);
  auto *v = new QVBoxLayout(box);
  v->setContentsMargins(0, 0, 0, 0);
  v->setSpacing(0);

  auto *titleRow = new QWidget(box);
  titleRow->setFixedHeight(32);
  auto *th = new QHBoxLayout(titleRow);
  th->setContentsMargins(12, 0, 8, 0);
  inspectorTitle_ = label(QStringLiteral("地图视图 · QgsMapCanvas"), titleRow,
                          tokens().text, tokens().bodyPt, QFont::DemiBold);
  th->addWidget(inspectorTitle_);
  th->addStretch();
  auto *closeBtn = toolBtn(QStringLiteral("action/close-small"),
                           QStringLiteral("收起检查器"), titleRow);
  connect(closeBtn, &QToolButton::clicked, this,
          [this] { engine_->setPanelVisible(QStringLiteral("inspector"), false); });
  th->addWidget(closeBtn);
  v->addWidget(titleRow);
  v->addWidget(hline());

  inspectorTabs_ = new QTabWidget(box);
  inspectorTabs_->setDocumentMode(true);

  // 属性页：当前视图的键值表
  auto *props = new QWidget;
  auto *pf = new QFormLayout(props);
  pf->setContentsMargins(12, 10, 12, 10);
  pf->setSpacing(8);
  const auto row = [&](const QString &k, const QString &val) {
    pf->addRow(label(k, props, tokens().textMuted, tokens().labelPt),
               label(val, props, tokens().text, tokens().labelPt));
  };
  row(QStringLiteral("类型"), QStringLiteral("视图"));
  row(QStringLiteral("投影"), QStringLiteral("EPSG:32650"));
  row(QStringLiteral("工区"), QStringLiteral("HY 三角洲"));
  inspectorTabs_->addTab(props, QStringLiteral("属性"));

  // 任务页：参数在上，主按钮固定底部
  auto *taskPage = new QWidget;
  auto *tv = new QVBoxLayout(taskPage);
  tv->setContentsMargins(12, 10, 12, 10);
  tv->setSpacing(8);
  taskTitle_ = label(QStringLiteral("选择一个任务"), taskPage, tokens().text,
                     tokens().bodyPt, QFont::DemiBold);
  tv->addWidget(taskTitle_);
  auto *paramsBox = new QWidget(taskPage);
  taskParams_ = new QFormLayout(paramsBox);
  taskParams_->setContentsMargins(0, 4, 0, 0);
  taskParams_->setSpacing(8);
  tv->addWidget(paramsBox);
  tv->addStretch();
  auto *runBtn = new QPushButton(QStringLiteral("运行任务"), taskPage);
  runBtn->setDefault(true);
  runBtn->setFixedHeight(28);
  tv->addWidget(runBtn);
  inspectorTabs_->addTab(taskPage, QStringLiteral("任务"));

  // 证据页：溯源
  auto *evid = new QListWidget;
  for (const auto &e :
       {QStringLiteral("源数据 · survey_3d.sgy"), QStringLiteral("源数据 · A1.Las"),
        QStringLiteral("矢量 · facies.geojson"), QStringLiteral("渲染 · EPSG:32650"),
        QStringLiteral("参数 · D61 / C3–C6")})
    new QListWidgetItem(e, evid);
  inspectorTabs_->addTab(evid, QStringLiteral("证据"));

  v->addWidget(inspectorTabs_, 1);
  return box;
}

// ============================================================================
// 视图与面板接入
// ============================================================================

void ShellWindow::addViewsAndPanels() {
  engine_->addView(QStringLiteral("map"), QStringLiteral("地图"),
                   icon(QStringLiteral("misc/globe")), views_.map);
  engine_->addView(QStringLiteral("seismic3d"), QStringLiteral("三维地震"),
                   icon(QStringLiteral("shape/cube")), views_.seismic);
  engine_->addView(QStringLiteral("well"), QStringLiteral("单井综合图"),
                   icon(QStringLiteral("misc/function-curve")), views_.well);
  engine_->addView(QStringLiteral("web"), QStringLiteral("报告文档"),
                   icon(QStringLiteral("file/file-text")), views_.web);

  engine_->addPanel(QStringLiteral("sidebar"), QStringLiteral("侧栏"), sidebar_,
                    IDockEngine::Side::Left, 240);
  engine_->addPanel(QStringLiteral("inspector"), QStringLiteral("检查器"), inspector_,
                    IDockEngine::Side::Right, 320);
  // 默认收起检查器（计划 §3）
  QTimer::singleShot(0, this, [this] {
    engine_->setPanelVisible(QStringLiteral("inspector"), false);
  });
}

// ============================================================================
// 行为
// ============================================================================

void ShellWindow::wireBehavior() {
  engine_->onCurrentViewChanged = [this](const QString &id) { onCurrentView(id); };

  for (int i = 0; i < 5; ++i)
    new QShortcut(QKeySequence(QStringLiteral("Ctrl+%1").arg(i + 1)), this,
                  [this, i] { selectModule(i); });
  new QShortcut(QKeySequence(QStringLiteral("F8")), this,
                [this] { setFocusMode(!focusMode_); });
  new QShortcut(QKeySequence(QStringLiteral("Ctrl+K")), this,
                [this] { search_->setFocus(); });

  if (views_.canvas)
    connect(views_.canvas, &QgsMapCanvas::xyCoordinates, this,
            &ShellWindow::statusReadout);
}

void ShellWindow::selectModule(int idx) {
  module_ = idx;
  if (activityGroup_)
    activityGroup_->button(idx)->setChecked(true);
  static const char *kNames[] = {"数据", "地层", "单井", "地震", "编图"};
  sidebarTitle_->setText(QString::fromUtf8(kNames[idx]));
  moduleStack_->setCurrentIndex(idx);
  engine_->setPanelVisible(QStringLiteral("sidebar"), true);
}

void ShellWindow::setEditMode(bool on) {
  editMode_ = on;
  editCapsule_->setText(on ? QStringLiteral("编辑中") : QStringLiteral("浏览"));
  editCapsule_->setKind(on ? Capsule::Kind::Warning : Capsule::Kind::Neutral);
  for (auto *b : editTools_)
    b->setVisible(on);
}

void ShellWindow::setFocusMode(bool on) {
  focusMode_ = on;
  if (on) {
    leftWasVisible_ = engine_->isPanelVisible(QStringLiteral("sidebar"));
    rightWasVisible_ = engine_->isPanelVisible(QStringLiteral("inspector"));
    engine_->setPanelVisible(QStringLiteral("sidebar"), false);
    engine_->setPanelVisible(QStringLiteral("inspector"), false);
    activityBar_->hide();
    contextRow_->hide();
  } else {
    activityBar_->show();
    contextRow_->show();
    engine_->setPanelVisible(QStringLiteral("sidebar"), leftWasVisible_);
    engine_->setPanelVisible(QStringLiteral("inspector"), rightWasVisible_);
  }
}

void ShellWindow::applyLayoutPreset(const QString &name) {
  const auto dockAll = [this] {
    for (const auto &id : {QStringLiteral("seismic3d"), QStringLiteral("well"),
                           QStringLiteral("web")})
      engine_->dockToCenter(id);
  };
  if (name == QLatin1String("编图")) {
    dockAll();
    engine_->activate(QStringLiteral("map"));
  } else if (name == QLatin1String("井震对照")) {
    dockAll();
    engine_->splitView(QStringLiteral("well"), QStringLiteral("map"), Qt::RightEdge);
    engine_->splitView(QStringLiteral("seismic3d"), QStringLiteral("well"),
                       Qt::BottomEdge);
    engine_->activate(QStringLiteral("map"));
  } else if (name == QLatin1String("地震解释")) {
    dockAll();
    engine_->splitView(QStringLiteral("seismic3d"), QStringLiteral("map"),
                       Qt::RightEdge);
    engine_->activate(QStringLiteral("seismic3d"));
  } else { // 版本对比
    dockAll();
    engine_->splitView(QStringLiteral("web"), QStringLiteral("map"), Qt::RightEdge);
    engine_->activate(QStringLiteral("web"));
  }
}

void ShellWindow::setTheme(PaleoTheme::Theme t) {
  installStyle(opts_.style, t);
  applyTheme();
}

void ShellWindow::applyTheme() {
  // 自绘镀铬件读 tokens()：全量 update 即可。
  for (auto *w : findChildren<QWidget *>())
    w->update();
  if (opts_.engine == QLatin1String("ads"))
    engine_->root()->setStyleSheet(adsStyleSheet());
  if (agent_)
    agent_->setWindowAttribute(QStringLiteral("dark-mode"),
                               currentTheme() == PaleoTheme::Theme::Dark);
}

void ShellWindow::openTask(const QString &module, const QString &task) {
  taskTitle_->setText(QStringLiteral("%1 · %2").arg(module, task));
  while (QLayoutItem *it = taskParams_->takeAt(0)) {
    delete it->widget();
    delete it;
  }
  const auto &t = tokens();
  auto addRow = [&](const QString &labelText, QWidget *w) {
    taskParams_->addRow(label(labelText, w->parentWidget(), t.text, t.labelPt), w);
  };
  auto *alg = new QComboBox;
  alg->addItems(
      {QStringLiteral("IDW 插值"), QStringLiteral("克里金"), QStringLiteral("最近邻")});
  addRow(QStringLiteral("方法"), alg);
  auto *cells = new QSpinBox;
  cells->setRange(10, 2000);
  cells->setValue(250);
  cells->setSuffix(QStringLiteral(" m"));
  addRow(QStringLiteral("网格间距"), cells);
  auto *smooth = new QDoubleSpinBox;
  smooth->setRange(0.0, 1.0);
  smooth->setSingleStep(0.05);
  smooth->setValue(0.35);
  addRow(QStringLiteral("平滑系数"), smooth);
  auto *constrain = new QCheckBox(QStringLiteral("以井点与等值线约束"));
  constrain->setChecked(true);
  taskParams_->addRow(constrain);
  auto *out = new QLineEdit(QStringLiteral("%1_v1").arg(task));
  addRow(QStringLiteral("输出名"), out);

  engine_->setPanelVisible(QStringLiteral("inspector"), true);
  inspectorTabs_->setCurrentIndex(1);
}

void ShellWindow::onCurrentView(const QString &id) {
  if (id.isEmpty() || !viewToolSets_.contains(id))
    return;
  currentView_ = id;
  for (auto it = viewToolSets_.cbegin(); it != viewToolSets_.cend(); ++it)
    for (auto *w : it.value())
      w->setVisible(it.key() == id);
  if (auto *box = contextRow_->findChild<QWidget *>(QStringLiteral("contextRow.spatial")))
    box->setVisible(id == QLatin1String("map") || id == QLatin1String("seismic3d"));
  static const QHash<QString, QString> titles{
      {QStringLiteral("map"), QStringLiteral("地图视图 · QgsMapCanvas")},
      {QStringLiteral("seismic3d"), QStringLiteral("三维地震 · Seismic3DViewPanel")},
      {QStringLiteral("well"), QStringLiteral("单井综合图 · WellCompositePanel")},
      {QStringLiteral("web"), QStringLiteral("报告文档 · QWebEngineView")}};
  inspectorTitle_->setText(titles.value(id, id));
}

void ShellWindow::statusReadout(const QgsPointXY &p) {
  if (xyLabel_)
    xyLabel_->setText(QStringLiteral("X %1  Y %2")
                          .arg(p.x(), 0, 'f', 1)
                          .arg(p.y(), 0, 'f', 1));
}

// ============================================================================
// 状态栏（24）
// ============================================================================

QWidget *ShellWindow::buildStatusBar() {
  auto *bar = new ChromePanel(ChromePanel::Bg::SurfaceAlt, this);
  bar->setBorderOn(true);
  bar->setBorderEdge(Qt::TopEdge);
  bar->setFixedHeight(24);
  auto *h = new QHBoxLayout(bar);
  h->setContentsMargins(10, 0, 10, 0);
  h->addSpacing(8);

  h->addWidget(monoLabel(QStringLiteral("EPSG:32650"), bar));
  xyLabel_ = monoLabel(QString(), bar);
  xyLabel_->setObjectName(QStringLiteral("statusbar.xy"));
  h->addWidget(xyLabel_);
  h->addWidget(monoLabel(QStringLiteral("比例 1:5000"), bar));
  h->addStretch();
  h->addWidget(monoLabel(QStringLiteral("后台任务 0"), bar));
  h->addSpacing(8);
  h->addWidget(vline());
  h->addSpacing(8);
  h->addWidget(monoLabel(QStringLiteral("撤销对象 3"), bar));
  h->addSpacing(8);
  h->addWidget(vline());
  h->addSpacing(8);
  h->addWidget(monoLabel(QStringLiteral("只读"), bar));
  return bar;
}

// ============================================================================
// 场景驱动（--shots / --dialogs）
// ============================================================================

bool ShellWindow::grabWindowTo(const QString &path) {
  raise();
  activateWindow();
  spin(60);
  // QWidget::grab 离屏重绘，不受窗口遮挡与前台锁影响；QOpenGLWidget 与
  // WebEngine 的软件位图也会合成进来。
  const bool ok = grab().save(path);
  if (!ok)
    qWarning().noquote() << "shot 失败" << path;
  return ok;
}

void ShellWindow::grabWidgetTo(QWidget *w, const QString &path) {
  // 只抓本窗口自身像素的离屏重绘，不含桌面与其他窗口；非原生标题栏由
  // QWK 绘制，grab 已覆盖。
  if (!w->grab().save(path))
    qWarning().noquote() << "dialog shot 失败" << path;
}

void ShellWindow::runShots() {
  const QString dir = opts_.shotsDir;
  const auto allToCenter = [this] {
    for (const auto &id : {QStringLiteral("seismic3d"), QStringLiteral("well"),
                           QStringLiteral("web")})
      engine_->dockToCenter(id);
  };
  const auto base = [this, &allToCenter] {
    setFocusMode(false);
    setEditMode(false);
    engine_->setPanelVisible(QStringLiteral("sidebar"), true);
    engine_->setPanelVisible(QStringLiteral("inspector"), false);
    selectModule(0);
    allToCenter();
    engine_->activate(QStringLiteral("map"));
  };

  QVector<QPair<QString, std::function<void()>>> steps{
      {QStringLiteral("01-map-browse-light"), [this, base] {
         setTheme(PaleoTheme::Theme::Light);
         base();
       }},
      {QStringLiteral("02-map-edit-inspector"), [this, base] {
         base();
         setEditMode(true);
         openTask(QStringLiteral("编图"), QStringLiteral("单因素成图"));
       }},
      {QStringLiteral("03-split-map-3d"), [this, base] {
         base();
         engine_->splitView(QStringLiteral("seismic3d"), QStringLiteral("map"),
                            Qt::RightEdge);
       }},
      {QStringLiteral("04-quad"), [this, base] {
         base();
         engine_->splitView(QStringLiteral("seismic3d"), QStringLiteral("map"),
                            Qt::RightEdge);
         engine_->splitView(QStringLiteral("web"), QStringLiteral("map"),
                            Qt::BottomEdge);
         engine_->splitView(QStringLiteral("well"), QStringLiteral("seismic3d"),
                            Qt::BottomEdge);
       }},
      {QStringLiteral("05-well-module"), [this, base] {
         base();
         selectModule(2); // 单井
         engine_->activate(QStringLiteral("well"));
       }},
      {QStringLiteral("06-focus-mode"), [this, base] {
         base();
         setFocusMode(true);
       }},
      {QStringLiteral("07-map-browse-dark"), [this, base] {
         base();
         setTheme(PaleoTheme::Theme::Dark);
       }},
      {QStringLiteral("08-quad-dark"), [this, base] {
         base();
         setTheme(PaleoTheme::Theme::Dark);
         engine_->splitView(QStringLiteral("seismic3d"), QStringLiteral("map"),
                            Qt::RightEdge);
         engine_->splitView(QStringLiteral("web"), QStringLiteral("map"),
                            Qt::BottomEdge);
         engine_->splitView(QStringLiteral("well"), QStringLiteral("seismic3d"),
                            Qt::BottomEdge);
       }},
  };

  for (const auto &step : steps) {
    step.second();
    QCoreApplication::processEvents();
    spin(800); // 停靠/GL/画布落地
    grabWindowTo(dir + QStringLiteral("/%1.png").arg(step.first));
  }
  QCoreApplication::quit();
}

void ShellWindow::runDialogs() {
  const QString dir = opts_.dialogsDir;
  auto *msgBar = new QgsMessageBar(this);
  msgBar->setVisible(false);

  QVector<QPair<QString, QDialog *>> dialogs;
  dialogs.append({QStringLiteral("01-vector-layer-props"),
                  new QgsVectorLayerProperties(views_.canvas, msgBar,
                                               views_.faciesLayer, this)});
  {
    auto *ssr = views_.faciesLayer
                    ? dynamic_cast<QgsSingleSymbolRenderer *>(
                          views_.faciesLayer->renderer())
                    : nullptr;
    auto *sym = ssr ? ssr->symbol() : nullptr;
    std::unique_ptr<QgsSymbol> own;
    if (!sym)
      own.reset(new QgsFillSymbol);
    dialogs.append({QStringLiteral("02-symbol-selector"),
                    new QgsSymbolSelectorDialog(
                        sym ? sym->clone() : own.release(), QgsStyle::defaultStyle(),
                        views_.faciesLayer, this)});
  }
  auto *projDlg = new QgsProjectionSelectionDialog(this);
  projDlg->setCrs(QgsCoordinateReferenceSystem(QStringLiteral("EPSG:32650")));
  dialogs.append({QStringLiteral("03-projection-selector"), projDlg});
  {
    auto *host = new PaleoAttributeTableHost(views_.canvas, this);
    dialogs.append({QStringLiteral("04-attribute-table"),
                    new QgsAttributeTableDialog(views_.faciesLayer, host, this)});
  }
  {
    auto *fd = new QFileDialog(this, QStringLiteral("导入矢量数据"), QString(),
                               QStringLiteral("GeoJSON (*.geojson *.json);;所有文件 (*)"));
    fd->setOption(QFileDialog::DontUseNativeDialog, true);
    fd->setFileMode(QFileDialog::ExistingFile);
    dialogs.append({QStringLiteral("05-file-dialog"), fd});
  }
  dialogs.append(
      {QStringLiteral("06-message-box"),
       new QMessageBox(QMessageBox::Information, QStringLiteral("验证结果"),
                       QStringLiteral("图件检查完成：3 项通过，1 项提醒。"),
                       QMessageBox::Ok | QMessageBox::Cancel, this)});

  raise();
  activateWindow();
  for (const auto &[name, dlg] : dialogs) {
    dlg->setWindowModality(Qt::NonModal);
    dlg->setWindowFlag(Qt::WindowStaysOnTopHint, true);
    dlg->show();
    dlg->raise();
    dlg->activateWindow();
    QCoreApplication::processEvents();
    spin(500);
    grabWidgetTo(dlg, dir + QStringLiteral("/%1.png").arg(name));
    dlg->close();
    spin(120);
    dlg->deleteLater();
  }
  QCoreApplication::quit();
}

} // namespace spike
