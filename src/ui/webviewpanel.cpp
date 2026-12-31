// 层：视图
#include "webviewpanel.h"
#include "common/layouthelpers.h"
#include "paleotheme.h"

#include <QCoreApplication>
#include <QEvent>
#include <QAction>
#include <QDesktopServices>
#include <QDockWidget>
#include <QGuiApplication>
#include <QDir>
#include "paleofiledialog.h"
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QStackedLayout>
#include <QTimer>
#include <QVBoxLayout>

#if PALEO_HAVE_WEBENGINE
#include <QWebEnginePage>
#include <QWebEngineProfile>
#include <QWebEngineDownloadRequest>
#include <QWebEngineScript>
#include <QWebEngineScriptCollection>
#include <QWebEngineView>
#endif

#if PALEO_HAVE_WEBENGINE
namespace {

// #237：setUrl 入口的 scheme 白名单只挡地址栏式加载；已加载页里的链接
// 点击/表单提交/302 走 acceptNavigationRequest，不拦则页面可导航到
// file:// 或任意外域。用同一白名单（WebViewPanel::isAllowedUrl）过滤
// 全部导航请求；about:blank 放行——JS 的 iframe/window.open 常规目标，
// 挡了会破页内交互。createWindow 不重写：默认返回 nullptr 即拒绝新窗口。
class GuardedWebEnginePage final : public QWebEnginePage
{
public:
  explicit GuardedWebEnginePage(QWebEngineProfile *profile, QObject *parent = nullptr)
    : QWebEnginePage(profile, parent)
  {
  }

  bool acceptNavigationRequest(const QUrl &url, NavigationType /*type*/,
                               bool /*isMainFrame*/) override
  {
    return WebViewPanel::isNavigationAllowed(url);
  }
};

// 下载保存对话框：无痕共享 profile 与具名 profile 同一处理。宿主 widget 按
// 下载发起页定位（page 的 parent 是所属 QWebEngineView），共享无痕 profile
// 被多面板复用时保存框仍挂在发起下载的那个面板上。
void handleDownloadRequest(QWebEngineDownloadRequest *download)
{
  if (!download)
    return;
  QWidget *host = nullptr;
  if (download->page())
    host = qobject_cast<QWidget *>(download->page()->parent());
  const QString path = PaleoFileDialog::getSaveFileName(host,
      WebViewPanel::tr("保存 Web 工作台成果"),
      QDir(download->downloadDirectory()).filePath(download->downloadFileName()));
  if (path.isEmpty())
  {
    download->cancel();
    return;
  }
  download->setDownloadDirectory(QFileInfo(path).absolutePath());
  download->setDownloadFileName(QFileInfo(path).fileName());
  download->accept();
}

} // namespace
#endif

// DESIGN.md tokens: status/fallback text uses text-muted #5D6E80.
// 状态文字次级色（DESIGN.md text-muted）——从 PaleoTheme 现取（随主题翻转），
// 活体注册：切主题自动重算。
static void applyMutedStyle(QLabel *w)
{
  PaleoTheme::styleMutedCaption(w);
}

WebViewPanel::WebViewPanel(QWidget *parent)
  : QWidget(parent)
{
  auto *root = new QVBoxLayout(this);
  root->setContentsMargins(0, 0, 0, 0);
  root->setSpacing(0);

  m_stack = new QStackedLayout;
  m_stack->setContentsMargins(0, 0, 0, 0);
  root->addLayout(m_stack, 1);

  // 加载进度条：大页面加载超过 1s 时的唯一反馈。极薄一条，常驻布局、
  // 闲时隐藏，避免显隐引起内容区跳动。
  m_progress = new QProgressBar(this);
  m_progress->setObjectName(QStringLiteral("webLoadProgress"));
  m_progress->setRange(0, 100);
  m_progress->setValue(0);
  m_progress->setTextVisible(false);
  m_progress->setFixedHeight(3);
  m_progress->setVisible(false);
  root->addWidget(m_progress);

  // Page 0 — status/fallback surface (placeholder or error + external open).
  auto *statusPage = new QWidget(this);
  auto *lay = new QVBoxLayout(statusPage);
  lay->setContentsMargins(PaleoTheme::tokens().spacingMd, PaleoTheme::tokens().spacingMd, PaleoTheme::tokens().spacingMd, PaleoTheme::tokens().spacingMd);
  lay->addStretch(1);
  m_statusLabel = new QLabel(tr("还没有打开的 web 服务"), statusPage);
  m_statusLabel->setObjectName(QStringLiteral("webStatus"));
  m_statusLabel->setAlignment(Qt::AlignCenter);
  m_statusLabel->setWordWrap(true);
  applyMutedStyle(m_statusLabel);
  lay->addWidget(m_statusLabel);
  m_recoveryButton = new QPushButton(statusPage);
  m_recoveryButton->setObjectName(QStringLiteral("webRecoveryButton"));
  m_recoveryButton->hide();
  m_externalButton = new QPushButton(tr("用系统浏览器打开"), statusPage);
  m_externalButton->setObjectName(QStringLiteral("webExternalButton"));
  m_externalButton->setVisible(false);
  connect(m_externalButton, &QPushButton::clicked, this, [this] {
    if (isAllowedUrl(m_url)) // 外部打开前用同一份白名单再校验一次（#82）
      QDesktopServices::openUrl(m_url);
  });
  lay->addLayout(paleo::ui::makeCompactActionRow({m_recoveryButton, m_externalButton}, Qt::AlignHCenter));
  lay->addStretch(1);
  m_stack->addWidget(statusPage);
  watchAncestors();
}

void WebViewPanel::setRecoveryAction(QAction *action)
{
  if (!action) return;
  const auto sync = [this, action] {
    m_recoveryButton->setText(tr("重试连接"));
    m_recoveryButton->setToolTip(action->toolTip());
    m_recoveryButton->setEnabled(action->isEnabled());
  };
  connect(m_recoveryButton, &QPushButton::clicked, action, &QAction::trigger);
  connect(action, &QAction::changed, m_recoveryButton, sync);
  sync();
  m_recoveryButton->show();
}

bool WebViewPanel::isAllowedUrl(const QUrl &url)
{
  if (!url.isValid() || url.isEmpty() || url.host().isEmpty())
    return false;
  const QString scheme = url.scheme().toLower();
  return scheme == QLatin1String("http") || scheme == QLatin1String("https");
}

// #237：页内导航（acceptNavigationRequest）与地址栏（setUrl/isAllowedUrl）
// 同一张白名单；about: 例外——JS iframe/window.open 的常规目标，挡了会破
// 页内交互（about:blank 无文件/外域可达性）。
bool WebViewPanel::isNavigationAllowed(const QUrl &url)
{
  if (url.scheme().toLower() == QLatin1String("about"))
    return true;
  return isAllowedUrl(url);
}

WebViewPanel::~WebViewPanel()
{
  unwatchAncestors();
#if PALEO_HAVE_WEBENGINE
  // 页面先于配置销毁。共享的离线配置不归本视图所有，不能在这里删。
  delete m_engine;
  m_engine = nullptr;
  if (m_ownsProfile)
    delete m_profile;
  m_profile = nullptr;
#endif
}

void WebViewPanel::setOffTheRecord(bool off)
{
  if (!m_engine)
    m_offTheRecord = off;
}

void WebViewPanel::setPageStyleSheet(const QString &css)
{
  m_pageCss = css;
  installPageStyleSheet();
}

void WebViewPanel::installPageStyleSheet()
{
#if PALEO_HAVE_WEBENGINE
  if (!m_engine)
    return;
  const QString name = QStringLiteral("paleoHostTheme");
  auto &scripts = m_engine->page()->scripts();
  for (const auto &previous : scripts.find(name))
    scripts.remove(previous);
  QWebEngineScript script;
  script.setName(name);
  script.setInjectionPoint(QWebEngineScript::DocumentReady);
  script.setWorldId(QWebEngineScript::ApplicationWorld);
  script.setRunsOnSubFrames(false);
  const QString css = QString::fromUtf8(QJsonDocument(QJsonArray{m_pageCss}).toJson(QJsonDocument::Compact));
  script.setSourceCode(QStringLiteral(
      "(() => { let s=document.getElementById('paleo-host-theme'); "
      "if(!s){s=document.createElement('style');s.id='paleo-host-theme';"
      "(document.head||document.documentElement).appendChild(s);}s.textContent=%1[0]; })();").arg(css));
  scripts.insert(script);
  m_engine->page()->runJavaScript(script.sourceCode(), QWebEngineScript::ApplicationWorld);
#endif
}

bool WebViewPanel::setUrl(const QUrl &url)
{
  m_url = url;
  if (!url.isValid() || url.isEmpty())
  {
    m_lastError = tr("无效的 URL");
    showFallback(m_lastError); // visible feedback, not a silent no-op
    emit loadFailed(m_lastError);
    return false;
  }
  if (!isAllowedUrl(url))
  {
    // #82：本面板只嵌「已运行的 web 服务」——非 http/https 不加载，降级面
    // 也不提供外部打开（m_url 清空 → showFallback 隐藏外部按钮）。
    m_url = QUrl();
    m_lastError = tr("仅支持 http:// 或 https:// 服务地址（已拒绝 %1:）").arg(url.scheme());
    showFallback(m_lastError);
    emit loadFailed(m_lastError);
    return false;
  }

  QString err;
  if (!ensureEngine(&err))
  {
    m_lastError = err;
    showFallback(err);
    emit loadFailed(err);
    return false;
  }

#if PALEO_HAVE_WEBENGINE
  m_lastError.clear();
  m_engine->setUrl(url);
  if (m_stack)
    m_stack->setCurrentWidget(m_engine);
#endif
  return true;
}

bool WebViewPanel::ensureEngine(QString *error)
{
  if (m_engine)
    return true;

#if !PALEO_HAVE_WEBENGINE
  // D14：构建期就没有 Qt WebEngine —— 走既有降级面（外部浏览器兜底），
  // 不碰任何 QtWebEngine 类。首查先于平台检查：错因如实说构建形态。
  if (error)
    *error = tr("本构建未启用内嵌浏览器（缺少 Qt WebEngine 组件）");
  return false;
#else
  // Headless/offscreen (ctest, CI) cannot host a Chromium compositor — fail
  // deterministically before touching QtWebEngine classes.
  const QString platform = QGuiApplication::platformName();
  if (platform == QLatin1String("offscreen") || platform == QLatin1String("minimal"))
  {
    if (error)
      *error = tr("无屏平台（%1）不支持内嵌浏览器").arg(platform);
    return false;
  }

  m_engine = new QWebEngineView(this);
  m_engine->setObjectName(QStringLiteral("embeddedWebEngine"));
  if (m_offTheRecord)
  {
    // 进程内只留一份无痕配置。具名持久配置在第二个 Office 视图创建时
    // 会和尚未析构的上一份撞名，页面停在加载。
    static QWebEngineProfile *shared = [] {
      auto *profile = new QWebEngineProfile(QCoreApplication::instance());
      // #1660：共享无痕 profile 只接一次下载信号——每个面板各接一次会让一次
      // 下载弹出一串保存框；不接则用户在 Office 预览里点下载静默无响应。
      QObject::connect(profile, &QWebEngineProfile::downloadRequested,
                       QCoreApplication::instance(), &handleDownloadRequest);
      return profile;
    }();
    m_profile = shared;
    m_ownsProfile = false;
  }
  else
  {
    // 命名 profile 将 IndexedDB 恢复草稿留在 Qt 用户数据目录；各宿主页
    // 隔离页面存储/下载信号，切页保留同一 profile。
    m_profile = new QWebEngineProfile(QStringLiteral("paleoWebView.") + objectName(), this);
    m_ownsProfile = true;
  }
  // #237：用带导航白名单的 page 子类——初始 setUrl 之外，页内链接/302
  // 同样过不了 http/https 白名单。
  m_engine->setPage(new GuardedWebEnginePage(m_profile, m_engine));
  installPageStyleSheet();
  if (m_ownsProfile)
    connect(m_profile, &QWebEngineProfile::downloadRequested, this,
            &handleDownloadRequest);
  if (m_stack)
    m_stack->addWidget(m_engine);

  // 加载反馈：开始时亮出进度条，结束（成败都算）收起。
  connect(m_engine, &QWebEngineView::loadStarted, this, [this] {
    if (m_progress)
    {
      m_progress->setValue(0);
      m_progress->setVisible(true);
    }
  });
  connect(m_engine, &QWebEngineView::loadProgress, this, [this](int p) {
    if (m_progress)
      m_progress->setValue(p);
  });
  connect(m_engine, &QWebEngineView::loadFinished, this, [this](bool ok) {
    if (m_progress)
      m_progress->setVisible(false);
    if (ok)
    {
      m_lastError.clear();
      m_stack->setCurrentWidget(m_engine);
    }
    else
    {
      m_lastError = tr("页面加载失败；请检查服务是否已启动，然后重新连接");
      showFallback(m_lastError);
      emit loadFailed(m_lastError);
    }
  });
  connect(m_engine, &QWebEngineView::loadFinished, this,
          &WebViewPanel::loadFinished);
  // Render-process death is recoverable for the host: swap to the fallback
  // surface and report — the panel must never take the app down with it.
  connect(m_engine->page(), &QWebEnginePage::renderProcessTerminated, this,
          [this](QWebEnginePage::RenderProcessTerminationStatus status, int code) {
            const QString reason =
                tr("渲染进程异常终止（status=%1, code=%2）").arg(status).arg(code);
            m_lastError = reason;
            showFallback(reason);
            emit loadFailed(reason);
          });
  return true;
#endif // PALEO_HAVE_WEBENGINE
}

void WebViewPanel::showFallback(const QString &reason)
{
  if (m_progress)
    m_progress->setVisible(false);
  if (m_statusLabel)
    m_statusLabel->setText(tr("内嵌页面不可用：%1").arg(reason));
  if (m_externalButton)
    m_externalButton->setVisible(isAllowedUrl(m_url));
  if (m_stack)
    m_stack->setCurrentIndex(0);
}

void WebViewPanel::unwatchAncestors()
{
  for (const auto &ancestor : m_watchedAncestors)
    if (ancestor)
      ancestor->removeEventFilter(this);
  m_watchedAncestors.clear();
  for (const auto &connection : m_dockConnections)
    disconnect(connection);
  m_dockConnections.clear();
}

void WebViewPanel::watchAncestors()
{
  unwatchAncestors();
  // 祖先容器换父级或浮动时本面板不一定收到通知，需监听当前祖先链。
  for (QWidget *p = parentWidget(); p; p = p->parentWidget())
  {
    p->installEventFilter(this);
    m_watchedAncestors.append(p);
    if (auto *dock = qobject_cast<QDockWidget *>(p))
    {
      // QDockWidget 浮动/回停只改窗口标志、不换父级，以此信号兜底。
      m_dockConnections.append(connect(dock, &QDockWidget::topLevelChanged, this, [this](bool) {
        beginObservedReparent();
      }));
    }
  }
}

void WebViewPanel::beginObservedReparent()
{
  if (m_reparenting)
    return;
  prepareForReparent(false);
  // 同一次迁移会触发多个通知，合并为一次，并保证成对恢复绘制。
  QTimer::singleShot(0, this, [this] {
    if (!m_reparenting)
      return;
    watchAncestors();
    finishReparent(window() != this);
  });
}

void WebViewPanel::handleReparentEvent(QObject *watched, QEvent *e)
{
  if (!e)
    return;
  switch (e->type())
  {
    case QEvent::ParentAboutToChange:
    case QEvent::WindowAboutToChangeInternal:
    case QEvent::WindowChangeInternal:
      beginObservedReparent();
      break;
    case QEvent::ParentChange:
      watchAncestors();
      beginObservedReparent();
      break;
    case QEvent::WinIdChange:
    {
      // 原生窗口销毁发生在浮动/回停重建之前；忽略初次创建窗口。
      auto *dock = qobject_cast<QDockWidget *>(watched);
      if (dock && !dock->internalWinId())
        beginObservedReparent();
      break;
    }
    default:
      break;
  }
}

bool WebViewPanel::event(QEvent *e)
{
  handleReparentEvent(this, e);
  return QWidget::event(e);
}

bool WebViewPanel::eventFilter(QObject *watched, QEvent *e)
{
  if (watched != this && e)
  {
    switch (e->type())
    {
      case QEvent::ParentAboutToChange:
      case QEvent::ParentChange:
      case QEvent::WindowAboutToChangeInternal:
      case QEvent::WindowChangeInternal:
      case QEvent::WinIdChange:
        handleReparentEvent(watched, e);
        break;
      default:
        break;
    }
  }
  return QWidget::eventFilter(watched, e);
}

void WebViewPanel::prepareForReparent(bool toFloating)
{
  Q_UNUSED(toFloating);
  m_reparenting = true;
  setUpdatesEnabled(false);
}

void WebViewPanel::finishReparent(bool isFloating)
{
  Q_UNUSED(isFloating);
  m_reparenting = false;
  setUpdatesEnabled(true);
#if PALEO_HAVE_WEBENGINE
  if (m_engine)
  {
    if (m_stack && m_lastError.isEmpty() && m_url.isValid())
      m_stack->setCurrentWidget(m_engine);
    if (!m_pageCss.isEmpty())
      installPageStyleSheet();
    m_engine->update();
    return;
  }
#endif
  update();
}

void WebViewPanel::showError(const QUrl &url, const QString &reason)
{
  m_url = isAllowedUrl(url) ? url : QUrl();
  m_lastError = reason;
  showFallback(reason);
}
