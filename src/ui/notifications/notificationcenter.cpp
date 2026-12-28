// 层：视图
#include "notificationcenter.h"
#include "../paleodialog.h"

#include "../paleotheme_tokens.h"
#include "toastcard.h"

#include <QEvent>
#include <QHash>
#include <QApplication>
#include <QMessageBox>
#include <QStatusBar>
#include <QWidget>
#include <algorithm>

namespace
{
// hub → 存活呈现层计数（主线程访问）。
QHash<const ErrorHub *, int> &presenters()
{
    static QHash<const ErrorHub *, int> map;
    return map;
}
// hub → 最近一个呈现层的宿主（主线程访问）。
QHash<const ErrorHub *, QPointer<QWidget>> &hosts()
{
    static QHash<const ErrorHub *, QPointer<QWidget>> map;
    return map;
}
} // namespace

NotificationCenter::NotificationCenter(QWidget *host, ErrorHub *hub)
    : QObject(host), m_host(host), m_hub(hub)
{
    m_cards.reserve(kMaxCards);
    for (int i = 0; i < kMaxCards; ++i)
    {
        auto *card = new ToastCard(host);
        ++m_allocations;
        card->onDismissed = [this] { relayout(); };
        m_cards.append(card);
    }
    if (host)
        host->installEventFilter(this);
    if (hub)
    {
        ++presenters()[hub];
        hosts()[hub] = host;
        // PW-116：hub 先于本中心销毁时擦除静态表项，防同址新 hub 继承脏计数。
        const ErrorHub *key = hub;
        connect(hub, &QObject::destroyed, this, [key] {
            presenters().remove(key);
            hosts().remove(key);
        });
        connect(hub, &ErrorHub::errorRaised, this, &NotificationCenter::onRaised);
    }
}

NotificationCenter::~NotificationCenter()
{
    if (m_hub)
    {
        auto it = presenters().find(m_hub.data());
        if (it != presenters().end() && --it.value() <= 0)
        {
            presenters().erase(it);
            hosts().remove(m_hub.data());
        }
    }
    for (ToastCard *card : std::as_const(m_cards))
        if (card)
            card->onDismissed = nullptr;
}

bool NotificationCenter::hasPresenter(const ErrorHub *hub)
{
    return hub && presenters().value(hub, 0) > 0;
}

QWidget *NotificationCenter::presenterHost(const ErrorHub *hub)
{
    return hasPresenter(hub) ? hosts().value(hub).data() : nullptr;
}

void NotificationCenter::setStatusBar(QStatusBar *bar)
{
    m_status = bar;
}

void NotificationCenter::setDismissMsForTest(int infoMs, int warningMs, int errorMs)
{
    m_infoMs = infoMs;
    m_warningMs = warningMs;
    m_errorMs = errorMs;
}

int NotificationCenter::dismissMs(ErrorHub::Level level) const
{
    switch (level)
    {
    case ErrorHub::Level::Info: return m_infoMs;
    case ErrorHub::Level::Warning: return m_warningMs;
    case ErrorHub::Level::Error: return m_errorMs;
    }
    return m_warningMs;
}

ToastCard *NotificationCenter::cardForKey(const QString &key) const
{
    for (ToastCard *card : m_cards)
        if (card->isActive() && card->key() == key)
            return card;
    return nullptr;
}

ToastCard *NotificationCenter::takeCard()
{
    ToastCard *oldest = nullptr;
    for (ToastCard *card : std::as_const(m_cards))
    {
        if (!card->isActive())
            return card;
        if (!oldest || card->seq() < oldest->seq())
            oldest = card;
    }
    // 池满：提前收起最旧一张复用（不排队、不溢出）。
    oldest->onDismissed = nullptr;
    oldest->dismiss();
    oldest->onDismissed = [this] { relayout(); };
    return oldest;
}

void NotificationCenter::onRaised(const ErrorHub::Entry &entry, bool firstInWindow)
{
    if (!m_host || entry.historyOnly)
        return;
    if (entry.level == ErrorHub::Level::Info)
    {
        // info 不去重：状态栏是非打扰通道，保持逐次出现的时机。
        if (m_status)
        {
            QString msg = entry.text;
            msg.replace(QLatin1Char('\n'), QLatin1Char(' '));
            m_status->showMessage(msg, m_infoMs);
            ++m_statusShown;
        }
        return;
    }
    auto writeStatus = [this](const ErrorHub::Entry &e) {
        if (!m_status)
            return;
        QString msg = e.text.isEmpty() ? e.title : e.text;
        msg.replace(QLatin1Char('\n'), QLatin1Char(' '));
        m_status->showMessage(msg, m_infoMs > 0 ? m_infoMs : 8000);
        ++m_statusShown;
    };
    if (entry.severe)
    {
        // UIS-11：风暴期内已打开的严重框仍单弹；用户关掉后再试（再次
        // Ctrl+S / 关窗提交失败）必须还能看到真实错误。无可见模态时再弹；
        // 有模态时至少写状态栏，避免静默吞掉。
        int visibleSevere = 0;
        for (QWidget *w : QApplication::topLevelWidgets())
            if (w->objectName() == QLatin1String("paleoSevereErrorBox") && w->isVisible())
                ++visibleSevere;
        if (!firstInWindow)
        {
            writeStatus(entry);
            if (visibleSevere > 0)
                return;
        }
        auto *box = new QMessageBox(QMessageBox::Critical, entry.title, entry.text,
                                    QMessageBox::Ok, m_host);
        box->setTextFormat(Qt::PlainText);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->setObjectName(QStringLiteral("paleoSevereErrorBox"));
        PaleoDialog::alignMessageBox(box);
        box->open();
        ++m_modalShown;
        return;
    }
    const int ms = dismissMs(entry.level);
    if (ToastCard *same = cardForKey(entry.dedupKey))
    {
        same->bump(entry.count, ms);
        return;
    }
    if (!firstInWindow)
    {
        // 卡已收起仍在去重窗内：不重弹卡（既有测试契约），但写状态栏
        // 保留「再次保存失败」这类用户动作的可见反馈。
        writeStatus(entry);
        return;
    }
    ToastCard *card = takeCard();
    card->present(entry, ms, ++m_seq);
    relayout();
}

void NotificationCenter::relayout()
{
    if (!m_host)
        return;
    const auto &t = PaleoTheme::tokens();
    // 新卡在下，旧卡依次向上；按 seq 降序摆放（池恒 4 张，栈上排序无堆分配）。
    ToastCard *order[kMaxCards];
    int n = 0;
    for (ToastCard *card : std::as_const(m_cards))
        if (card->isActive())
            order[n++] = card;
    std::sort(order, order + n,
              [](const ToastCard *a, const ToastCard *b) { return a->seq() > b->seq(); });
    int bottom = m_host->height() - t.spacingMd;
    // #851：卡宽 = min(kCardWidth, host-边距)，与 ToastCard 最大宽对齐。
    const int cardW = std::min(kCardWidth, std::max(200, m_host->width() - 2 * t.spacingMd));
    for (int i = 0; i < n; ++i)
        order[i]->setFixedWidth(cardW);
    const int x = std::max(0, m_host->width() - t.spacingMd - cardW);
    for (int i = 0; i < n; ++i)
    {
        ToastCard *card = order[i];
        const int h = card->height();
        card->move(x, std::max(0, bottom - h));
        card->raise();
        bottom -= h + t.spacingSm;
    }
}

bool NotificationCenter::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_host && event->type() == QEvent::Resize)
        relayout();
    return QObject::eventFilter(watched, event);
}

int NotificationCenter::visibleCardCount() const
{
    int n = 0;
    for (ToastCard *card : m_cards)
        n += card->isActive() && card->isVisible() ? 1 : 0;
    return n;
}

QStringList NotificationCenter::visibleCardTexts() const
{
    QVector<ToastCard *> act;
    for (ToastCard *card : m_cards)
        if (card->isActive())
            act.append(card);
    std::sort(act.begin(), act.end(),
              [](const ToastCard *a, const ToastCard *b) { return a->seq() < b->seq(); });
    QStringList out;
    for (ToastCard *card : act)
        out << card->text();
    return out;
}
