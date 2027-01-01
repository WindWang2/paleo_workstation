// 层：视图
#include "paleodialog.h"

#include "common/screenfit.h"
#include "paleotheme.h"

#include <QAbstractButton>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QShowEvent>
#include <QSizePolicy>
#include <QVBoxLayout>

namespace
{
// 1px 分隔线：直接用 border token 绘制，不走 QSS，也不用蚀刻风格的 QFrame::HLine。
class TokenDivider final : public QWidget
{
public:
    explicit TokenDivider(QWidget *parent) : QWidget(parent)
    {
        setFixedHeight(1);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.fillRect(rect(), PaleoTheme::tokens().border);
    }
};

struct NoticePalette
{
    QColor bg;
    QColor border;
    QColor text;
};

NoticePalette resolveNoticePalette(PaleoDialog::NoticeKind kind)
{
    const auto &t = PaleoTheme::tokens();
    switch (kind)
    {
    case PaleoDialog::NoticeKind::Success:
        return {t.successBg, t.success, t.successText};
    case PaleoDialog::NoticeKind::Warning:
        return {t.warningBg, t.warning, t.warningText};
    case PaleoDialog::NoticeKind::Error:
        return {t.errorBg, t.error, t.errorText};
    case PaleoDialog::NoticeKind::Info:
    {
        QColor bg = t.primary;
        bg.setAlpha(PaleoTheme::currentTheme() == PaleoTheme::Theme::Dark ? 38 : 22);
        return {bg, t.primary, t.primaryText};
    }
    case PaleoDialog::NoticeKind::Neutral:
    default:
        return {t.surfaceAlt, t.border, t.textMuted};
    }
}

// 零 QSS 模式胶囊徽章：直接按 PaleoTheme::tokens() 绘制，切主题自动重绘。
class ModeBadgeWidget final : public QWidget
{
public:
    explicit ModeBadgeWidget(QWidget *parent) : QWidget(parent)
    {
        setObjectName(QStringLiteral("paleoDialogModeBadge"));
        setFont(PaleoTheme::bodyFont(PaleoTheme::kLabelPt));
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        hide();
    }

    void setContent(const QString &text, PaleoDialog::NoticeKind kind)
    {
        m_text = text;
        m_kind = kind;
        setProperty("noticeKind", static_cast<int>(kind));
        setVisible(!text.isEmpty());
        updateGeometry();
        update();
    }

    QString text() const { return m_text; }

    QSize sizeHint() const override
    {
        const auto &t = PaleoTheme::tokens();
        const QFontMetrics fm(font());
        const int w = fm.horizontalAdvance(m_text) + t.spacingSm * 2;
        const int h = fm.height() + t.spacingXs * 2;
        return QSize(w, h);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        if (m_text.isEmpty())
            return;
        const auto pal = resolveNoticePalette(m_kind);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        const qreal radius = r.height() * 0.5;
        p.setBrush(pal.bg);
        p.setPen(QPen(pal.border, 1.0));
        p.drawRoundedRect(r, radius, radius);
        p.setPen(pal.text);
        p.drawText(rect(), Qt::AlignCenter, m_text);
    }

private:
    QString m_text;
    PaleoDialog::NoticeKind m_kind = PaleoDialog::NoticeKind::Neutral;
};

// 零 QSS 内联提示横幅：圆角底 + 细边框 + 自动换行文本，切主题自动更新。
class NoticeBannerWidget final : public QWidget
{
public:
    explicit NoticeBannerWidget(QWidget *parent) : QWidget(parent)
    {
        setObjectName(QStringLiteral("paleoDialogNoticeBanner"));
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        const auto &t = PaleoTheme::tokens();
        auto *lay = new QHBoxLayout(this);
        lay->setContentsMargins(t.spacingSm + t.spacingXs, t.spacingSm,
                                t.spacingSm + t.spacingXs, t.spacingSm);
        lay->setSpacing(t.spacingSm);
        m_label = new QLabel(this);
        m_label->setObjectName(QStringLiteral("paleoDialogNoticeText"));
        m_label->setWordWrap(true);
        m_label->setTextFormat(Qt::PlainText);
        lay->addWidget(m_label, 1);
        hide();
    }

    void setContent(const QString &message, PaleoDialog::NoticeKind kind)
    {
        m_kind = kind;
        m_label->setText(message);
        setProperty("noticeKind", static_cast<int>(kind));
        syncTextPalette();
        setVisible(!message.isEmpty());
        update();
    }

    QString text() const { return isHidden() ? QString() : m_label->text(); }

protected:
    void paintEvent(QPaintEvent *) override
    {
        const auto &t = PaleoTheme::tokens();
        const auto pal = resolveNoticePalette(m_kind);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        p.setBrush(pal.bg);
        p.setPen(QPen(pal.border, 1.0));
        p.drawRoundedRect(r, t.radiusSm, t.radiusSm);
    }

    void changeEvent(QEvent *event) override
    {
        QWidget::changeEvent(event);
        if (event->type() == QEvent::ApplicationPaletteChange ||
            event->type() == QEvent::PaletteChange)
        {
            syncTextPalette();
            update();
        }
    }

private:
    void syncTextPalette()
    {
        const auto pal = resolveNoticePalette(m_kind);
        QPalette p = m_label->palette();
        p.setColor(QPalette::WindowText, pal.text);
        m_label->setPalette(p);
    }

    QLabel *m_label = nullptr;
    PaleoDialog::NoticeKind m_kind = PaleoDialog::NoticeKind::Neutral;
};

constexpr int kDialogMinWidth = 420;
constexpr int kButtonMinWidth = 88;
} // namespace

namespace PaleoTheme
{
void markPrimaryButton(QPushButton *button)
{
    if (!button)
        return;
    button->setDefault(true);
    button->setAutoDefault(true);
    // 默认按钮由 SafeQlementineStyle 画成 primary 底；清掉局部样式，避免旧 QSS 覆盖。
    if (!button->styleSheet().isEmpty())
        button->setStyleSheet(QString());
}
} // namespace PaleoTheme

PaleoDialog::PaleoDialog(QWidget *parent) : QDialog(parent)
{
    setObjectName(QStringLiteral("paleoDialog"));
    setModal(true);
    setSizeGripEnabled(false);

    const auto &t = PaleoTheme::tokens();
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto *header = new QWidget(this);
    header->setObjectName(QStringLiteral("paleoDialogHeader"));
    auto *headerLayout = new QVBoxLayout(header);
    headerLayout->setContentsMargins(t.spacingLg, t.spacingMd, t.spacingLg, t.spacingMd);
    headerLayout->setSpacing(t.spacingXs);

    m_headerTitleRow = new QHBoxLayout;
    m_headerTitleRow->setContentsMargins(0, 0, 0, 0);
    m_headerTitleRow->setSpacing(t.spacingSm);

    m_titleLabel = new QLabel(header);
    m_titleLabel->setObjectName(QStringLiteral("paleoDialogTitle"));
    m_titleLabel->setWordWrap(true);
    PaleoTheme::styleSectionTitle(m_titleLabel);
    m_headerTitleRow->addWidget(m_titleLabel, 1);

    auto *badge = new ModeBadgeWidget(header);
    m_modeBadge = badge;
    m_headerTitleRow->addWidget(badge, 0, Qt::AlignVCenter);
    headerLayout->addLayout(m_headerTitleRow);

    m_subtitleLabel = new QLabel(header);
    m_subtitleLabel->setObjectName(QStringLiteral("paleoDialogSubtitle"));
    m_subtitleLabel->setWordWrap(true);
    PaleoTheme::styleMutedCaption(m_subtitleLabel);
    headerLayout->addWidget(m_subtitleLabel);
    root->addWidget(header);

    m_headerDivider = new TokenDivider(this);
    root->addWidget(m_headerDivider);

    auto *content = new QWidget(this);
    content->setObjectName(QStringLiteral("paleoDialogContent"));
    m_contentLayout = new QVBoxLayout(content);
    m_contentLayout->setContentsMargins(t.spacingLg, t.spacingMd, t.spacingLg, t.spacingMd);
    m_contentLayout->setSpacing(t.spacingSm);

    auto *banner = new NoticeBannerWidget(content);
    m_noticeBanner = banner;
    m_contentLayout->addWidget(banner);

    root->addWidget(content, 1);

    root->addWidget(new TokenDivider(this));

    auto *footer = new QWidget(this);
    footer->setObjectName(QStringLiteral("paleoDialogFooter"));
    auto *footerOuter = new QVBoxLayout(footer);
    footerOuter->setContentsMargins(t.spacingLg, t.spacingSm, t.spacingLg, t.spacingMd);
    footerOuter->setSpacing(t.spacingSm);
    m_validationLabel = new QLabel(footer);
    m_validationLabel->setObjectName(QStringLiteral("paleoDialogValidation"));
    m_validationLabel->setWordWrap(true);
    PaleoTheme::styleTextRole(m_validationLabel, PaleoTheme::TextRole::Error);
    m_validationLabel->hide();
    footerOuter->addWidget(m_validationLabel);

    m_footerLayout = new QHBoxLayout;
    m_footerLayout->setContentsMargins(0, 0, 0, 0);
    m_footerLayout->setSpacing(t.spacingSm);
    m_footerLayout->addStretch(1);
    m_footerLeadingIndex = 0;
    m_footerInsertIndex = 1;
    footerOuter->addLayout(m_footerLayout);
    root->addWidget(footer);

    setAcceptButton(tr("确定"));
    setRejectButton(tr("取消"));
    setMinimumWidth(kDialogMinWidth);
    syncHeader();
}

PaleoDialog::~PaleoDialog() = default;

void PaleoDialog::syncHeader()
{
    const bool hasTitle = !m_titleLabel->text().isEmpty();
    const bool hasSubtitle = !m_subtitleLabel->text().isEmpty();
    const bool hasBadge = !modeBadgeText().isEmpty();
    m_titleLabel->setVisible(hasTitle);
    m_subtitleLabel->setVisible(hasSubtitle);
    const bool any = hasTitle || hasSubtitle || hasBadge || m_headerExtraCount > 0;
    m_headerDivider->setVisible(any);
    if (auto *header = m_titleLabel->parentWidget())
        header->setVisible(any);
}

void PaleoDialog::setHeaderTitle(const QString &title)
{
    m_titleLabel->setText(title);
    setWindowTitle(title);
    syncHeader();
}

void PaleoDialog::setSubtitle(const QString &subtitle)
{
    m_subtitleLabel->setText(subtitle);
    syncHeader();
}

QString PaleoDialog::headerTitle() const { return m_titleLabel->text(); }
QString PaleoDialog::subtitle() const { return m_subtitleLabel->text(); }

void PaleoDialog::setModeBadge(const QString &text, NoticeKind kind)
{
    static_cast<ModeBadgeWidget *>(m_modeBadge)->setContent(text, kind);
    syncHeader();
}

QString PaleoDialog::modeBadgeText() const
{
    return static_cast<const ModeBadgeWidget *>(m_modeBadge)->text();
}

void PaleoDialog::addHeaderWidget(QWidget *widget)
{
    if (!widget)
        return;
    if (auto *header = m_titleLabel->parentWidget())
        widget->setParent(header);
    m_headerTitleRow->addWidget(widget, 0, Qt::AlignVCenter);
    ++m_headerExtraCount;
    syncHeader();
}

void PaleoDialog::setNoticeBanner(const QString &message, NoticeKind kind)
{
    static_cast<NoticeBannerWidget *>(m_noticeBanner)->setContent(message, kind);
}

QString PaleoDialog::noticeBannerText() const
{
    return static_cast<const NoticeBannerWidget *>(m_noticeBanner)->text();
}

void PaleoDialog::setPreferredSize(int width, int height)
{
    m_hasPreferredSize = true;
    paleo::ui::resizeWithinScreen(this, width, height);
}

QPushButton *PaleoDialog::setAcceptButton(const QString &text)
{
    if (text.isEmpty())
    {
        if (m_acceptButton)
            m_acceptButton->hide();
        return m_acceptButton;
    }
    if (!m_acceptButton)
    {
        m_acceptButton = new QPushButton(this);
        m_acceptButton->setObjectName(QStringLiteral("paleoDialogAccept"));
        m_acceptButton->setMinimumWidth(kButtonMinWidth);
        m_footerLayout->addWidget(m_acceptButton);
        connect(m_acceptButton, &QPushButton::clicked, this, &QDialog::accept);
    }
    m_acceptButton->setText(text);
    m_acceptButton->show();
    PaleoTheme::markPrimaryButton(m_acceptButton);
    if (m_rejectButton)
        m_rejectButton->setAutoDefault(false);
    return m_acceptButton;
}

QPushButton *PaleoDialog::setRejectButton(const QString &text)
{
    if (text.isEmpty())
    {
        if (m_rejectButton)
            m_rejectButton->hide();
        return m_rejectButton;
    }
    if (!m_rejectButton)
    {
        m_rejectButton = new QPushButton(this);
        m_rejectButton->setObjectName(QStringLiteral("paleoDialogReject"));
        m_rejectButton->setMinimumWidth(kButtonMinWidth);
        m_rejectButton->setAutoDefault(false);
        // 取消始终在主按钮左侧。
        const int index = m_acceptButton ? m_footerLayout->indexOf(m_acceptButton) : -1;
        if (index >= 0)
            m_footerLayout->insertWidget(index, m_rejectButton);
        else
            m_footerLayout->addWidget(m_rejectButton);
        connect(m_rejectButton, &QPushButton::clicked, this, &QDialog::reject);
    }
    m_rejectButton->setText(text);
    m_rejectButton->show();
    return m_rejectButton;
}

void PaleoDialog::addFooterLeadingWidget(QWidget *widget)
{
    if (!widget)
        return;
    widget->setParent(this);
    m_footerLayout->insertWidget(m_footerLeadingIndex, widget);
    ++m_footerLeadingIndex;
    ++m_footerInsertIndex;
}

void PaleoDialog::addFooterWidget(QWidget *widget)
{
    if (!widget)
        return;
    widget->setParent(this);
    m_footerLayout->insertWidget(m_footerInsertIndex, widget);
    ++m_footerInsertIndex;
}

void PaleoDialog::setPrimaryEnabled(bool enabled)
{
    if (m_acceptButton)
        m_acceptButton->setEnabled(enabled);
}

bool PaleoDialog::isPrimaryEnabled() const
{
    return m_acceptButton && m_acceptButton->isEnabled();
}

void PaleoDialog::setValidationMessage(const QString &message)
{
    m_validationLabel->setText(message);
    m_validationLabel->setVisible(!message.isEmpty());
}

QString PaleoDialog::validationMessage() const
{
    return m_validationLabel->isHidden() ? QString() : m_validationLabel->text();
}

void PaleoDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    if (m_acceptButton && m_acceptButton->isVisible())
        PaleoTheme::markPrimaryButton(m_acceptButton);
    if (!m_hasPreferredSize && !testAttribute(Qt::WA_Resized))
        adjustSize();
    if (width() < kDialogMinWidth)
        resize(kDialogMinWidth, height());
}

void PaleoDialog::alignMessageBox(QMessageBox *box)
{
    if (!box)
        return;
    const auto &t = PaleoTheme::tokens();
    if (auto *buttons = box->findChild<QDialogButtonBox *>())
    {
        buttons->setCenterButtons(false);
        if (auto *lay = buttons->layout())
            lay->setSpacing(t.spacingSm);
        const auto list = buttons->buttons();
        for (QAbstractButton *b : list)
        {
            if (auto *pb = qobject_cast<QPushButton *>(b))
                pb->setMinimumWidth(kButtonMinWidth);
        }
    }
    if (QPushButton *def = box->defaultButton())
        PaleoTheme::markPrimaryButton(def);
    else if (QAbstractButton *ok = box->button(QMessageBox::Ok))
        PaleoTheme::markPrimaryButton(qobject_cast<QPushButton *>(ok));
}
