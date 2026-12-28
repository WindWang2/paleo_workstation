// 层：视图
#include "paleonotify.h"

#include "../services/errorhub.h"
#include "notifications/notificationcenter.h"

#include <QApplication>
#include <QDebug>
#include <QEvent>
#include <QFrame>
#include <QLabel>
#include <QMainWindow>
#include <QPalette>
#include <QPointer>
#include <QStatusBar>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

namespace paleo::ui
{
namespace
{
constexpr int kStatusHintMs = 5000;
constexpr int kInfoToastMs = 5000;
constexpr int kWarningToastMs = 8000;
constexpr int kErrorToastMs = 12000;
constexpr int kInfoToastWidth = 360;
constexpr int kInfoToastMargin = 16;

struct HostRegistry
{
    QPointer<QWidget> host;
    QPointer<QStatusBar> statusBar;
};

HostRegistry &registry()
{
    static HostRegistry r;
    return r;
}

PaleoNotify::Sink &sink()
{
    static PaleoNotify::Sink s;
    return s;
}

QMainWindow *mainWindowOf(QWidget *w)
{
    for (QWidget *p = w; p; p = p->parentWidget())
        if (auto *mw = qobject_cast<QMainWindow *>(p))
            return mw;
    if (w)
        if (auto *mw = qobject_cast<QMainWindow *>(w->window()))
            return mw;
    return nullptr;
}

// 解析呈现宿主：显式宿主 → 登记宿主 → NotificationCenter 呈现层宿主 → 活动窗口。
QWidget *resolveHost(QWidget *host)
{
    if (host)
    {
        if (QMainWindow *mw = mainWindowOf(host))
            return mw;
        return host->window();
    }
    if (registry().host)
        return registry().host;
    if (QWidget *presenter = NotificationCenter::presenterHost(ErrorHub::global()))
        return presenter;
    if (QWidget *active = QApplication::activeWindow())
        return mainWindowOf(active) ? static_cast<QWidget *>(mainWindowOf(active)) : active;
    return nullptr;
}

QStatusBar *statusBarOf(QWidget *host)
{
    if (registry().statusBar && (!host || !registry().host || host == registry().host))
        return registry().statusBar;
    if (QMainWindow *mw = mainWindowOf(host))
        return mw->statusBar();
    return nullptr;
}

int defaultTimeout(NotifyLevel level)
{
    switch (level)
    {
    case NotifyLevel::StatusHint: return kStatusHintMs;
    case NotifyLevel::InfoToast: return kInfoToastMs;
    case NotifyLevel::WarningToast: return kWarningToastMs;
    case NotifyLevel::ErrorToast: return kErrorToastMs;
    }
    return kStatusHintMs;
}

QString sourceOf(QWidget *host)
{
    return host ? QString::fromLatin1(host->metaObject()->className())
                : QStringLiteral("PaleoNotify");
}

// InfoToast 提示卡：右下角单张复用，随宿主尺寸变化重新贴靠。
class InfoToastCard : public QFrame
{
public:
    explicit InfoToastCard(QWidget *host) : QFrame(host), m_host(host)
    {
        setObjectName(QStringLiteral("paleoInfoToast"));
        setProperty("paleoInfoToastCard", true);
        setFrameShape(QFrame::StyledPanel);
        setAutoFillBackground(true);
        setFocusPolicy(Qt::NoFocus);
        setAttribute(Qt::WA_ShowWithoutActivating, true);
        auto *layout = new QVBoxLayout(this);
        m_label = new QLabel(this);
        m_label->setObjectName(QStringLiteral("paleoInfoToastText"));
        m_label->setTextFormat(Qt::PlainText);
        m_label->setWordWrap(true);
        layout->addWidget(m_label);
        m_timer.setSingleShot(true);
        QObject::connect(&m_timer, &QTimer::timeout, this, [this] { hide(); });
        if (host)
            host->installEventFilter(this);
        hide();
    }

    void present(const QString &text, int ms)
    {
        m_label->setText(text);
        setFixedWidth(qMin(kInfoToastWidth, qMax(120, m_host ? m_host->width() - 2 * kInfoToastMargin : kInfoToastWidth)));
        adjustSize();
        anchor();
        show();
        raise();
        if (ms > 0)
            m_timer.start(ms);
        else
            m_timer.stop();
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched == m_host && isVisible() &&
            (event->type() == QEvent::Resize || event->type() == QEvent::Show))
            anchor();
        return QFrame::eventFilter(watched, event);
    }

private:
    void anchor()
    {
        if (!m_host)
            return;
        int bottom = m_host->height();
        if (auto *mw = qobject_cast<QMainWindow *>(m_host.data()))
            if (QStatusBar *bar = mw->statusBar(); bar && bar->isVisible())
                bottom -= bar->height();
        move(qMax(0, m_host->width() - width() - kInfoToastMargin),
             qMax(0, bottom - height() - kInfoToastMargin));
    }

    QPointer<QWidget> m_host;
    QLabel *m_label = nullptr;
    QTimer m_timer;
};

InfoToastCard *infoCardFor(QWidget *host)
{
    if (!host)
        return nullptr;
    const auto cards = host->findChildren<QFrame *>(QStringLiteral("paleoInfoToast"),
                                                   Qt::FindDirectChildrenOnly);
    for (QFrame *f : cards)
        if (f->property("paleoInfoToastCard").toBool())
            return static_cast<InfoToastCard *>(f);
    return new InfoToastCard(host);
}

bool writeStatus(QStatusBar *bar, const QString &message, int timeoutMs)
{
    if (!bar)
        return false;
    bar->showMessage(message, timeoutMs);
    return true;
}

PaleoNotify::Channel deliverToast(QWidget *host, NotifyLevel level, const QString &message,
                                  int timeoutMs)
{
    ErrorHub *hub = ErrorHub::global();
    const bool presenter = NotificationCenter::hasPresenter(hub);
    if (level == NotifyLevel::InfoToast)
    {
        QWidget *toastHost = presenter ? NotificationCenter::presenterHost(hub) : host;
        if (InfoToastCard *card = infoCardFor(toastHost ? toastHost : host))
        {
            card->present(message, timeoutMs);
            return PaleoNotify::Channel::Toast;
        }
    }
    else if (presenter)
    {
        hub->raise(level == NotifyLevel::ErrorToast ? ErrorHub::Level::Error
                                                    : ErrorHub::Level::Warning,
                   sourceOf(host), QString(), message);
        return PaleoNotify::Channel::Toast;
    }
    // 干净降级：无呈现层时退回状态栏，再退回日志。
    if (writeStatus(statusBarOf(host), message, timeoutMs))
        return PaleoNotify::Channel::StatusBar;
    if (level == NotifyLevel::ErrorToast)
        qWarning().noquote() << "[PaleoNotify::error]" << message;
    else if (level == NotifyLevel::WarningToast)
        qWarning().noquote() << "[PaleoNotify::warning]" << message;
    else
        qInfo().noquote() << "[PaleoNotify::info]" << message;
    return PaleoNotify::Channel::Log;
}
} // namespace

PaleoNotify::Channel PaleoNotify::notify(QWidget *host, NotifyLevel level, const QString &message,
                                         int timeoutMs)
{
    Channel channel = Channel::Dropped;
    const int timeout = timeoutMs < 0 ? defaultTimeout(level) : timeoutMs;
    if (!message.isEmpty() || level == NotifyLevel::StatusHint)
    {
        QWidget *resolved = resolveHost(host);
        if (level == NotifyLevel::StatusHint)
        {
            // 与迁移前一致：空串即清除状态栏消息。
            channel = writeStatus(statusBarOf(resolved), message, timeout)
                          ? Channel::StatusBar
                          : Channel::Log;
            if (channel == Channel::Log && !message.isEmpty())
                qInfo().noquote() << "[PaleoNotify::status]" << message;
        }
        else
        {
            channel = deliverToast(resolved, level, message, timeout);
        }
    }
    if (sink())
        sink()(Delivery{level, channel, message, timeout});
    return channel;
}

PaleoNotify::Channel PaleoNotify::statusHint(QWidget *host, const QString &message, int timeoutMs)
{
    return notify(host, NotifyLevel::StatusHint, message, timeoutMs);
}

PaleoNotify::Channel PaleoNotify::info(QWidget *host, const QString &message, int timeoutMs)
{
    return notify(host, NotifyLevel::InfoToast, message, timeoutMs);
}

PaleoNotify::Channel PaleoNotify::warning(QWidget *host, const QString &message, int timeoutMs)
{
    return notify(host, NotifyLevel::WarningToast, message, timeoutMs);
}

PaleoNotify::Channel PaleoNotify::error(QWidget *host, const QString &message, int timeoutMs)
{
    return notify(host, NotifyLevel::ErrorToast, message, timeoutMs);
}

void PaleoNotify::setHost(QWidget *host, QStatusBar *statusBar)
{
    registry().host = host;
    registry().statusBar = statusBar;
}

void PaleoNotify::setSinkForTest(Sink s)
{
    sink() = std::move(s);
}

void PaleoNotify::clearSinkForTest()
{
    sink() = nullptr;
}

} // namespace paleo::ui
