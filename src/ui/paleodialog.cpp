// 层：视图
#include "paleodialog.h"

#include "paleotheme.h"

#include <QAbstractButton>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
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
    m_titleLabel = new QLabel(header);
    m_titleLabel->setObjectName(QStringLiteral("paleoDialogTitle"));
    m_titleLabel->setWordWrap(true);
    PaleoTheme::styleSectionTitle(m_titleLabel);
    m_subtitleLabel = new QLabel(header);
    m_subtitleLabel->setObjectName(QStringLiteral("paleoDialogSubtitle"));
    m_subtitleLabel->setWordWrap(true);
    PaleoTheme::styleMutedCaption(m_subtitleLabel);
    headerLayout->addWidget(m_titleLabel);
    headerLayout->addWidget(m_subtitleLabel);
    root->addWidget(header);

    m_headerDivider = new TokenDivider(this);
    root->addWidget(m_headerDivider);

    auto *content = new QWidget(this);
    content->setObjectName(QStringLiteral("paleoDialogContent"));
    m_contentLayout = new QVBoxLayout(content);
    m_contentLayout->setContentsMargins(t.spacingLg, t.spacingMd, t.spacingLg, t.spacingMd);
    m_contentLayout->setSpacing(t.spacingSm);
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
    m_titleLabel->setVisible(!m_titleLabel->text().isEmpty());
    m_subtitleLabel->setVisible(!m_subtitleLabel->text().isEmpty());
    const bool any = !m_titleLabel->text().isEmpty() || !m_subtitleLabel->text().isEmpty();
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
