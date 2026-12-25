#include "probe.h"

#include "dockengine.h"
#include "probe_screen.h"
#include "ui/seismic3d/seismic3dviewportwidget.h"

#include <qgsmapcanvas.h>

#include <QApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QOpenGLContext>
#include <QScreen>
#include <QStyle>
#include <QTimer>
#include <QWebEnginePage>
#include <QWebEngineView>
#include <QWidget>

#include <functional>

#include <psapi.h>

namespace {

using namespace probe;

constexpr double kNoise = 2.0;       // 低于它视为同一画面
constexpr int kTransitionMs = 1200;  // 每次切换后继续观察的时长
constexpr int kCycles = 8;
constexpr int kMoves = 5;

using CameraState = seismic::SeismicCameraController::CameraState;

bool same(const CameraState &a, const CameraState &b) {
  return a.yaw == b.yaw && a.pitch == b.pitch && a.distance == b.distance && a.target == b.target;
}

// 应用收到退出请求后，嵌套事件循环会立即返回，后面的观测全部无效。记下来并中止。
bool g_loopBroken = false;

void spin(int ms) {
  QElapsedTimer t;
  t.start();
  QEventLoop loop;
  QTimer::singleShot(ms, &loop, &QEventLoop::quit);
  loop.exec();
  if (ms >= 50 && t.elapsed() < ms * 8 / 10) g_loopBroken = true;
}

// 抓屏区域的中心和四角必须都属于 top，否则抓到的是别人的窗口。
bool ownsRect(const RECT &r, HWND top) {
  const LONG xs[] = {r.left + 2, (r.left + r.right) / 2, r.right - 3};
  const LONG ys[] = {r.top + 2, (r.top + r.bottom) / 2, r.bottom - 3};
  for (const LONG x : xs)
    for (const LONG y : ys)
      if (GetAncestor(WindowFromPoint(POINT{x, y}), GA_ROOT) != top) return false;
  return true;
}

class EventCounter final : public QObject {
public:
  void watch(QWidget *w, const QString &key) {
    m_keys.insert(w, key);
    w->installEventFilter(this);
  }
  QJsonObject take() {
    QJsonObject out;
    for (auto it = m_counts.cbegin(); it != m_counts.cend(); ++it) out.insert(it.key(), it.value());
    m_counts.clear();
    return out;
  }
  bool eventFilter(QObject *o, QEvent *e) override {
    const char *n = nullptr;
    switch (e->type()) {
    case QEvent::ParentChange: n = "parentChange"; break;
    case QEvent::WinIdChange: n = "winIdChange"; break;
    case QEvent::Resize: n = "resize"; break;
    case QEvent::Show: n = "show"; break;
    case QEvent::Hide: n = "hide"; break;
    default: break;
    }
    if (n) ++m_counts[m_keys.value(o) + QLatin1Char('.') + QLatin1String(n)];
    return false;
  }

private:
  QHash<QObject *, QString> m_keys;
  QHash<QString, int> m_counts;
};

class Probe {
public:
  explicit Probe(const ProbeContext &c) : ctx(c) {}

  int run(const QString &path) {
    prepare();
    if (healthy()) switches();
    if (healthy()) splits();
    if (healthy()) floats();
    if (healthy()) layoutRoundTrip();
    healthy();
    report["hitTestEnd"] = hitTests();
    report["privateBytesEnd"] = privateBytes();
    report["mainHwndEnd"] = QString::number(quint64(hwnd()), 16);
    report["transitions"] = transitions;
    if (!abortReason.isEmpty()) report["aborted"] = abortReason;
    SetWindowPos(hwnd(), HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    QFile f(path);
    const QByteArray bytes = QJsonDocument(report).toJson();
    const bool written = f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
    return written && abortReason.isEmpty() ? 0 : 1;
  }

private:
  ProbeContext ctx;
  QJsonObject report;
  QJsonArray transitions;
  QString abortReason;
  EventCounter events;
  QHash<QString, Frame> steady;
  CameraState camera;
  int mapRenders = 0, webCrashes = 0;

  HWND hwnd() const { return HWND(ctx.window->winId()); }
  // 任何一条不成立，后续数据都不可信。
  bool healthy() {
    if (abortReason.isEmpty() && g_loopBroken) abortReason = "event loop returned early";
    return abortReason.isEmpty();
  }

  QVector<ProbeContext::View> views() const { return {ctx.map, ctx.seismic3d, ctx.web, ctx.well}; }

  static double privateBytes() {
    PROCESS_MEMORY_COUNTERS_EX m{};
    m.cb = sizeof(m);
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&m), sizeof(m));
    return double(m.PrivateUsage);
  }

  QString webState() {
    struct Reply {
      QString value = QStringLiteral("timeout");
      QEventLoop loop;
    };
    const auto reply = std::make_shared<Reply>();
    QTimer::singleShot(3000, &reply->loop, &QEventLoop::quit);
    ctx.webView->page()->runJavaScript(
        QStringLiteral("window.__t = window.__t || String(Math.random());"
                       "window.__t + '|' + Math.round(window.scrollY)"),
        [reply](const QVariant &v) {
          reply->value = v.toString();
          reply->loop.quit();
        });
    reply->loop.exec();
    return reply->value;
  }

  QJsonObject state() {
    const auto r = ctx.viewport->agentBridge().receipt();
    return {{"glGeneration", qint64(r.contextGeneration)},
            {"glContext", QString::number(quintptr(ctx.viewport->context()), 16)},
            {"glReady", ctx.viewport->isGlReady()},
            {"cameraKept", same(ctx.viewport->camera().state(), camera)},
            {"mapExtent", ctx.canvas->extent().toString(3)},
            {"mapRenders", mapRenders},
            {"webState", webState()},
            {"webCrashes", webCrashes},
            {"mainHwnd", QString::number(quint64(hwnd()), 16)}};
  }

  // 相机丢了先记账再还原，后面的观测互不牵连。
  void resetCamera() {
    if (!same(ctx.viewport->camera().state(), camera)) ctx.viewport->restoreCamera(camera);
  }

  QJsonObject hitTests() {
    const auto hit = [this](LONG x, LONG y) {
      return int(SendMessageW(hwnd(), WM_NCHITTEST, 0, MAKELPARAM(x, y)));
    };
    const auto center = [this](QWidget *w) {
      POINT o{0, 0};
      ClientToScreen(hwnd(), &o);
      const QPointF p = QPointF(w->mapTo(ctx.window, w->rect().center())) * ctx.window->devicePixelRatioF();
      return POINT{o.x + LONG(p.x()), o.y + LONG(p.y())};
    };
    RECT r{};
    GetWindowRect(hwnd(), &r);
    const LONG midX = (r.left + r.right) / 2, midY = (r.top + r.bottom) / 2;
    QJsonObject o{{"customFrame", ctx.customFrame},
                  {"left", hit(r.left + 2, midY)},
                  {"right", hit(r.right - 3, midY)},
                  {"top", hit(midX, r.top + 2)},
                  {"bottom", hit(midX, r.bottom - 3)},
                  {"bottomRight", hit(r.right - 3, r.bottom - 3)},
                  {"style", QString::number(quint32(GetWindowLongPtrW(hwnd(), GWL_STYLE)), 16)}};
    if (ctx.titleDragArea) {
      const POINT p = center(ctx.titleDragArea);
      o["caption"] = hit(p.x, p.y);
    }
    if (ctx.maximizeButton) {
      const POINT p = center(ctx.maximizeButton);
      o["maximize"] = hit(p.x, p.y);
    }
    return o;
  }

  // 连续 8 帧几乎不变才算稳定。
  bool captureSteady(const ProbeContext::View &v, Frame *out) {
    QElapsedTimer limit;
    limit.start();
    while (limit.elapsed() < 8000) {
      if (ctx.canvas->isDrawing()) {
        spin(50);
        continue;
      }
      const RECT region = physicalRect(v.content);
      if (!ownsRect(region, hwnd())) {
        spin(100);
        continue;
      }
      ScreenSampler s(region);
      s.start();
      spin(400);
      s.finish();
      if (s.failed || s.frames.size() < 8) {
        spin(100);
        continue;
      }
      const Frame &last = s.frames.back();
      double worst = 0;
      for (size_t i = s.frames.size() - 8; i < s.frames.size(); ++i) worst = std::max(worst, diff(s.frames[i], last));
      if (worst < kNoise / 4) {
        *out = last;
        return true;
      }
    }
    return false;
  }

  void prepare() {
    for (const auto &v : views()) events.watch(v.content, v.id);
    events.watch(ctx.window, QStringLiteral("window"));
    QObject::connect(ctx.canvas, &QgsMapCanvas::renderStarting, &events, [this] { ++mapRenders; });
    QObject::connect(ctx.webView, &QWebEngineView::renderProcessTerminated, &events, [this] { ++webCrashes; });
    SetWindowPos(hwnd(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

    ctx.engine->activate(ctx.seismic3d.id);
    spin(600);
    CameraState c;
    c.yaw = -31.f;
    c.pitch = 24.f;
    c.distance = 7.5f;
    c.target = {0.2f, 0.3f, 0.4f};
    ctx.viewport->restoreCamera(c);
    camera = ctx.viewport->camera().state();
    ctx.webView->page()->runJavaScript(QStringLiteral("window.scrollTo(0, 400)"));

    report["engine"] = ctx.engine->name();
    report["qt"] = QString::fromLatin1(qVersion());
    report["style"] = QApplication::style()->metaObject()->className();
    report["shareGlContexts"] = QCoreApplication::testAttribute(Qt::AA_ShareOpenGLContexts);
    report["noNativeSiblings"] = QCoreApplication::testAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
    report["dpr"] = ctx.window->devicePixelRatioF();
    report["windowLogical"] = QJsonArray{ctx.window->width(), ctx.window->height()};
    report["screen"] = ctx.window->screen()->name();
    if (QOpenGLContext *gl = ctx.viewport->context())
      report["glShared"] = QOpenGLContext::globalShareContext() &&
                           QOpenGLContext::areSharing(gl, QOpenGLContext::globalShareContext());

    for (const auto &v : views()) {
      ctx.engine->activate(v.id);
      spin(300);
      if (!ctx.engine->isCurrent(v.id)) {
        abortReason = "activate failed: " + v.id;
        return;
      }
      Frame f;
      if (!captureSteady(v, &f)) {
        abortReason = "no steady frame: " + v.id;
        return;
      }
      steady.insert(v.id, f);
    }

    // 参考画面必须两两可分，否则切换耗时没有意义。
    QJsonObject separation;
    const auto vs = views();
    for (int i = 0; i < vs.size(); ++i)
      for (int j = i + 1; j < vs.size(); ++j) {
        const double d = diff(steady[vs[i].id], steady[vs[j].id]);
        separation[vs[i].id + "~" + vs[j].id] = d;
        if (d < 4 * kNoise) abortReason = "views look alike: " + vs[i].id + " / " + vs[j].id;
      }
    report["separation"] = separation;

    // 隐藏标签里的控件还能不能从主窗口找到（现有代码大量依赖 findChild）。
    ctx.engine->activate(ctx.map.id);
    spin(300);
    QJsonObject hidden;
    for (const auto &v : {ctx.seismic3d, ctx.web, ctx.well})
      hidden[v.id] = QJsonObject{
          {"findChild", ctx.window->findChild<QWidget *>(v.content->objectName()) == v.content},
          {"sameWindow", v.content->window() == ctx.window},
          {"visible", v.content->isVisible()}};
    report["hiddenTabs"] = hidden;
    report["hitTestStart"] = hitTests();
    report["mainHwndStart"] = QString::number(quint64(hwnd()), 16);
    report["privateBytesStart"] = privateBytes();
    events.take();
  }

  static QJsonObject analyse(const std::vector<Frame> &frames, qint64 t0, const Frame &from, const Frame &to) {
    qint64 firstMatch = -1, settled = -1, prev = -1, maxGap = 0;
    int seen = 0, foreign = 0, blank = 0;
    double blankMs = 0, finalDiff = -1;
    QJsonArray blankColors;
    std::array<int, 3> lastColor{-1, -1, -1};
    for (const Frame &f : frames) {
      const qint64 gap = prev >= 0 ? f.us - prev : 0;
      prev = f.us;
      if (f.us < t0) continue;
      ++seen;
      maxGap = std::max(maxGap, gap);
      const double dTo = diff(f, to);
      finalDiff = dTo;
      if (dTo <= kNoise) {
        if (firstMatch < 0) firstMatch = f.us;
        if (settled < 0) settled = f.us;
        continue;
      }
      settled = -1;
      if (diff(f, from) <= kNoise) continue;
      ++foreign;  // 既不是旧画面也不是新画面
      std::array<int, 3> color{};
      if (uniformity(f, &color) < 0.97) continue;
      ++blank;    // 而且是一片纯色
      blankMs += double(gap) / 1000;
      if (color != lastColor) blankColors.append(QJsonArray{color[0], color[1], color[2]});
      lastColor = color;
    }
    const auto ms = [t0](qint64 us) { return us < 0 ? -1.0 : double(us - t0) / 1000; };
    return {{"frames", seen},
            {"maxSampleGapMs", double(maxGap) / 1000},
            {"firstMatchMs", ms(firstMatch)},
            {"settledMs", ms(settled)},
            {"foreignFrames", foreign},
            {"blankFrames", blank},
            {"blankMs", blankMs},
            {"blankColors", blankColors},
            {"finalDiff", finalDiff}};
  }

  // 在 region 当前所占的屏幕区域里观察一次切换。
  void observe(const QString &phase, const QString &fromId, const ProbeContext::View &to, const QWidget *region,
               const std::function<void()> &op) {
    resetCamera();
    const QJsonObject before = state();
    events.take();
    const RECT area = physicalRect(region);
    if (!ownsRect(area, hwnd())) {
      abortReason = "main window is covered";
      return;
    }
    ScreenSampler s(area);
    s.start();
    while (s.captured < 4 && !s.failed) spin(5);
    const qint64 t0 = nowUs();
    op();
    const double opMs = double(nowUs() - t0) / 1000;
    spin(kTransitionMs);
    s.finish();
    if (s.failed || !ownsRect(area, hwnd())) {
      abortReason = s.failed ? "screen capture failed" : "main window was covered during a transition";
      return;
    }
    QJsonObject row = analyse(s.frames, t0, steady[fromId], steady[to.id]);
    row["phase"] = phase;
    row["from"] = fromId;
    row["to"] = to.id;
    row["opMs"] = opMs;
    row["current"] = ctx.engine->isCurrent(to.id);
    row["events"] = events.take();
    row["before"] = before;
    row["after"] = state();
    transitions.append(row);
  }

  // 只看状态，不看画面：这一步控件的位置和尺寸会变。
  void moveOnly(const QString &phase, const ProbeContext::View &v, const std::function<void()> &op) {
    resetCamera();
    const QJsonObject before = state();
    events.take();
    const qint64 t0 = nowUs();
    op();
    const double opMs = double(nowUs() - t0) / 1000;
    spin(700);
    const QJsonObject seen = events.take();
    transitions.append(QJsonObject{{"phase", phase},
                                   {"to", v.id},
                                   {"opMs", opMs},
                                   {"floating", ctx.engine->isFloating(v.id)},
                                   {"visible", v.content->isVisible()},
                                   {"size", QJsonArray{v.content->width(), v.content->height()}},
                                   {"events", seen},
                                   {"before", before},
                                   {"after", state()}});
  }

  void switches() {
    const QVector<ProbeContext::View> route{ctx.seismic3d, ctx.web, ctx.well,      ctx.seismic3d,
                                            ctx.map,       ctx.web, ctx.seismic3d, ctx.map};
    ProbeContext::View at = ctx.map;
    for (int c = 0; c < kCycles && healthy(); ++c)
      for (const auto &next : route) {
        observe(QStringLiteral("switch"), at.id, next, at.content, [&] { ctx.engine->activate(next.id); });
        at = next;
      }
  }

  void splits() {
    for (const auto &v : {ctx.seismic3d, ctx.web})
      for (int i = 0; i < kMoves && healthy(); ++i) {
        ctx.engine->activate(ctx.map.id);
        spin(300);
        moveOnly(QStringLiteral("split"), v, [&] { ctx.engine->splitView(v.id, ctx.map.id, Qt::RightEdge); });
        if (!v.content->isVisible() || !ctx.canvas->isVisible()) {
          abortReason = "split not side by side: " + v.id;
          return;
        }
        moveOnly(QStringLiteral("unsplit"), v, [&] { ctx.engine->dockToCenter(v.id); });
      }
  }

  void floats() {
    const QRect home = ctx.window->geometry();
    const QRect screen = ctx.window->screen()->availableGeometry();
    const int x = home.right() + 24;
    const QRect target(x, home.top() + 40, std::min(900, screen.right() - x - 24), 640);
    if (target.width() < 500) {
      abortReason = "no room for a floating window beside the main window";
      return;
    }
    for (const auto &v : {ctx.seismic3d, ctx.web, ctx.map}) {
      const auto neighbour = v.id == ctx.map.id ? ctx.well : ctx.map;
      for (int i = 0; i < kMoves && healthy(); ++i) {
        ctx.engine->activate(neighbour.id);
        spin(200);
        ctx.engine->activate(v.id);
        spin(300);
        moveOnly(QStringLiteral("float"), v, [&] { ctx.engine->floatView(v.id, target); });
        if (!ctx.engine->isFloating(v.id)) {
          abortReason = "float failed: " + v.id;
          return;
        }
        ctx.engine->activate(neighbour.id);
        spin(500);
        observe(QStringLiteral("redock"), neighbour.id, v, neighbour.content,
                [&] { ctx.engine->dockToCenter(v.id); });
      }
    }
  }

  QJsonObject arrangement() const {
    QJsonObject o;
    for (const auto &v : views()) {
      const bool floating = ctx.engine->isFloating(v.id);
      const bool shown = v.content->isVisible();
      QPoint p;
      if (shown) p = floating ? v.content->mapToGlobal(QPoint()) : v.content->mapTo(ctx.window, QPoint());
      o[v.id] = QJsonObject{{"floating", floating},
                            {"visible", shown},
                            {"rect", shown ? QJsonArray{p.x(), p.y(), v.content->width(), v.content->height()}
                                           : QJsonArray{}}};
    }
    o["leftPanel"] = ctx.engine->isPanelVisible(ctx.leftPanelId);
    return o;
  }

  void layoutRoundTrip() {
    const QRect home = ctx.window->geometry();
    ctx.engine->activate(ctx.map.id);
    ctx.engine->splitView(ctx.seismic3d.id, ctx.map.id, Qt::RightEdge);
    ctx.engine->floatView(ctx.web.id, QRect(home.right() + 24, home.top() + 40, 620, 480));
    spin(800);
    const QJsonObject saved = arrangement();
    const QByteArray blob = ctx.engine->saveLayout();

    ctx.engine->dockToCenter(ctx.web.id);
    ctx.engine->dockToCenter(ctx.seismic3d.id);
    ctx.engine->setPanelVisible(ctx.leftPanelId, false);
    ctx.engine->activate(ctx.well.id);
    spin(800);
    const QJsonObject changed = arrangement();

    resetCamera();
    const QJsonObject before = state();
    const qint64 t0 = nowUs();
    const bool ok = ctx.engine->restoreLayout(blob);
    const double ms = double(nowUs() - t0) / 1000;
    spin(1000);
    report["layout"] = QJsonObject{{"ok", ok},
                                   {"restoreMs", ms},
                                   {"bytes", int(blob.size())},
                                   {"saved", saved},
                                   {"changed", changed},
                                   {"restored", arrangement()},
                                   {"before", before},
                                   {"after", state()}};
  }
};

} // namespace

int runProbe(const ProbeContext &ctx, const QString &jsonPath) { return Probe(ctx).run(jsonPath); }
