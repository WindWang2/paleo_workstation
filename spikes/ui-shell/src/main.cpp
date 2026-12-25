// P0 spike 入口：外壳原型 + 三引擎对比探针/截图驱动。
// 启动顺序镜相 src/app/main.cpp ~133-265（Chromium flags / RHI / GL 3.3
// Core / ShareOpenGLContexts），再加 AA_DontCreateNativeWidgetSiblings
//（QWindowKit 需要）。QApplication 由 QgisRuntime::initialize 产生。
#include "dockengine.h"
#include "shellwindow.h"
#include "theme.h"
#include "probe.h"

#include "qgis/qgisruntime.h"
#include "ui/paleotheme.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QSurfaceFormat>
#include <QTemporaryDir>
#include <QTimer>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

struct Args {
  QString engine = QStringLiteral("ads");
  spike::UiStyle style = spike::UiStyle::Qlementine;
  PaleoTheme::Theme theme = PaleoTheme::Theme::Light;
  bool customFrame = true;
  QString shotsDir, dialogsDir, probePath;
  bool ok = true;
};

Args parseArgs(int argc, char **argv) {
  Args a;
  for (int i = 1; i < argc; ++i) {
    const QString s = QString::fromLocal8Bit(argv[i]);
    const auto next = [&]() -> QString {
      return i + 1 < argc ? QString::fromLocal8Bit(argv[++i]) : QString();
    };
    if (s == QLatin1String("--engine"))
      a.engine = next();
    else if (s == QLatin1String("--theme"))
      a.theme = next() == QLatin1String("dark") ? PaleoTheme::Theme::Dark
                                                : PaleoTheme::Theme::Light;
    else if (s == QLatin1String("--style"))
      a.style = next() == QLatin1String("fusion") ? spike::UiStyle::Fusion
                                                  : spike::UiStyle::Qlementine;
    else if (s == QLatin1String("--frame"))
      a.customFrame = next() != QLatin1String("native");
    else if (s == QLatin1String("--shots"))
      a.shotsDir = next();
    else if (s == QLatin1String("--dialogs"))
      a.dialogsDir = next();
    else if (s == QLatin1String("--probe"))
      a.probePath = next();
    else if (s == QLatin1String("--help") || s == QLatin1String("-h")) {
      std::printf(
          "ui_shell_spike [options]\n"
          "  --engine ads|kddw|tabs    停靠引擎（默认 ads）\n"
          "  --theme light|dark        主题（默认 light）\n"
          "  --style qlementine|fusion 控件风格（默认 qlementine）\n"
          "  --frame qwk|native        边框（默认 qwk）\n"
          "  --shots <dir>             跑 01-08 场景并抓整窗 PNG 后退出\n"
          "  --dialogs <dir>           打开 QGIS 原生对话框逐一抓图后退出\n"
          "  --probe <file.json>       跑停靠探针写 JSON 后退出\n");
      a.ok = false;
      return a;
    } else {
      std::fprintf(stderr, "ui_shell_spike: unknown arg %s\n", qPrintable(s));
      a.ok = false;
      return a;
    }
  }
  if (a.engine != QLatin1String("ads") && a.engine != QLatin1String("kddw") &&
      a.engine != QLatin1String("tabs")) {
    std::fprintf(stderr, "ui_shell_spike: --engine 只认 ads|kddw|tabs\n");
    a.ok = false;
  }
  return a;
}

// 独立 profile：不碰用户 QGIS 配置目录（成员保活到进程结束）。
QTemporaryDir &profileDir() {
  static QTemporaryDir d(
      QDir::temp().filePath(QStringLiteral("paleo-uishell-profile-XXXXXX")));
  return d;
}

} // namespace

int main(int argc, char **argv) {
  // 同 src/app/main.cpp：WebEngine 直连 + RHI opengl（先于任何 Qt 对象）。
  if (qEnvironmentVariableIsEmpty("QTWEBENGINE_CHROMIUM_FLAGS"))
    qputenv("QTWEBENGINE_CHROMIUM_FLAGS",
            "--proxy-server=direct:// --no-sandbox --disable-gpu");
  if (qEnvironmentVariableIsEmpty("QSG_RHI_BACKEND"))
    qputenv("QSG_RHI_BACKEND", "opengl");

  const Args args = parseArgs(argc, argv);
  if (!args.ok)
    return 2;

  // 隔离：QSettings org/app + QGIS profile 都不落到用户的真实键。
  QCoreApplication::setOrganizationName(QStringLiteral("paleo_uishell_p0"));
  QCoreApplication::setApplicationName(QStringLiteral("ui_shell_spike"));
  if (profileDir().isValid())
    qputenv("QGIS_CUSTOM_CONFIG_PATH", QFile::encodeName(profileDir().path()));

  // OpenGL 3.3 Core 默认格式必须早于 QApplication（QgsApplication 的构造在
  // QgisRuntime::initialize 里）。
  QSurfaceFormat glFormat;
  glFormat.setVersion(3, 3);
  glFormat.setProfile(QSurfaceFormat::CoreProfile);
  glFormat.setDepthBufferSize(24);
  glFormat.setStencilBufferSize(8);
  glFormat.setSwapBehavior(QSurfaceFormat::DoubleBuffer);
  QSurfaceFormat::setDefaultFormat(glFormat);

  Q_INIT_RESOURCE(seismic_shaders);

  // WebEngine + QOpenGLWidget 共存必需；QWindowKit 需要无原生同级窗口。
  QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
  QCoreApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);

  if (!QgisRuntime::initialize(QString(), [&args] {
        // 等同主程序的 applicationCreated 钩子：此时 QApplication 已存在、
        // provider 尚未加载——这里装风格与主题。
        spike::installStyle(args.style, args.theme);
      })) {
    std::fprintf(stderr, "ui_shell_spike: QgisRuntime::initialize failed\n");
    return 1;
  }
  // QgsApplication 会改写 org/app 名；换回 spike 隔离名。
  QCoreApplication::setOrganizationName(QStringLiteral("paleo_uishell_p0"));
  QCoreApplication::setApplicationName(QStringLiteral("ui_shell_spike"));

  spike::ShellWindow::Options opts;
  opts.engine = args.engine;
  opts.style = args.style;
  opts.theme = args.theme;
  opts.customFrame = args.customFrame;
  opts.shotsDir = args.shotsDir;
  opts.dialogsDir = args.dialogsDir;
  opts.probePath = args.probePath;

  spike::ShellWindow window(opts);
  for (const auto &d : {args.shotsDir, args.dialogsDir})
    if (!d.isEmpty())
      QDir().mkpath(d);
  if (!args.probePath.isEmpty())
    QDir().mkpath(QFileInfo(args.probePath).absolutePath());
  window.show();

  const bool batch = !args.shotsDir.isEmpty() || !args.dialogsDir.isEmpty() ||
                     !args.probePath.isEmpty();
  int rc = 0;
  if (batch) {
    // GL 只在 viewport 可见时初始化；隐藏标签里的三维体永远不就绪。
    // 先把三维页推到前台，就绪回调自会等 GL + 网页加载完。
    window.probeContext().engine->activate(QStringLiteral("seismic3d"));
    // 前置条件：GL 就绪 + 网页加载完。
    auto *startupLimit = new QTimer(&window);
    startupLimit->setSingleShot(true);
    QObject::connect(startupLimit, &QTimer::timeout, &window, [] { QCoreApplication::exit(3); });
    window.setReadyCallback([&args, &window, &rc, startupLimit] {
      startupLimit->stop();  // 只限启动；跑起来以后不能再触发，否则嵌套事件循环全部失效
      if (!args.probePath.isEmpty()) {
        rc = runProbe(window.probeContext(), args.probePath);
        // JSON 已落盘。正常退出会被某个视图的关闭询问拦住，这里直接结束进程。
        std::fflush(nullptr);
        ::_exit(rc);
      } else if (!args.shotsDir.isEmpty()) {
        window.runShots(); // 内部 quit
      } else {
        window.runDialogs();
      }
    });
    startupLimit->start(60000);
  }

  const int execRc = QCoreApplication::exec();
  return rc ? rc : execRc;
}
