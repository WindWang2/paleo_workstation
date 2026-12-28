// 层：视图
#include "paleoconfirm.h"

#include "paleodialog.h"
#include "paleotheme.h"

#include <QCoreApplication>
#include <QEvent>
#include <QLabel>
#include <QPalette>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

namespace PaleoConfirm
{
namespace
{
enum class Tone
{
    Question,
    Info,
    Warning,
    Error,
};

QString trc(const char *text)
{
    return QCoreApplication::translate("PaleoConfirm", text);
}

QLabel *makeBody(PaleoDialog &dlg, const QString &text, Tone tone)
{
    auto *body = new QLabel(text, &dlg);
    body->setObjectName(QStringLiteral("paleoConfirmText"));
    body->setWordWrap(true);
    body->setTextFormat(Qt::PlainText);
    body->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    if (tone == Tone::Warning)
        PaleoTheme::styleTextRole(body, PaleoTheme::TextRole::Warning);
    else if (tone == Tone::Error)
        PaleoTheme::styleTextRole(body, PaleoTheme::TextRole::Error);
    dlg.contentLayout()->addWidget(body);
    dlg.contentLayout()->addStretch(1);
    return body;
}

void setRole(QPushButton *button, const char *role)
{
    if (button)
        button->setProperty("paleoButtonRole", QLatin1String(role));
}

// 破坏性样式：error token 前景 + 属性标记，不新增 QSS。
void markDestructive(QPushButton *button)
{
    if (!button)
        return;
    button->setProperty("paleoDestructive", true);
    setRole(button, "destructive");
    QPalette pal = button->palette();
    const QColor error = PaleoTheme::tokens().errorText;
    pal.setColor(QPalette::ButtonText, error);
    pal.setColor(QPalette::WindowText, error);
    button->setPalette(pal);
    QFont f = button->font();
    f.setBold(true);
    button->setFont(f);
}

// PaleoDialog::showEvent 会把主按钮重新设为默认键；高风险确认需要默认键停在取消，
// 因此在 Show 之后再把默认键与焦点移回取消。
class CancelDefaultFilter final : public QObject
{
public:
    CancelDefaultFilter(QPushButton *accept, QPushButton *cancel, QObject *parent)
        : QObject(parent), m_accept(accept), m_cancel(cancel)
    {
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::Show && m_accept && m_cancel)
        {
            // 排队到 PaleoDialog::showEvent 之后执行。
            QTimer::singleShot(0, m_cancel, [this] {
                m_accept->setDefault(false);
                m_accept->setAutoDefault(false);
                m_cancel->setDefault(true);
                m_cancel->setFocus();
            });
        }
        return QObject::eventFilter(watched, event);
    }

private:
    QPushButton *m_accept = nullptr;
    QPushButton *m_cancel = nullptr;
};

void keepCancelDefault(PaleoDialog &dlg, QPushButton *accept, QPushButton *cancel)
{
    if (accept && cancel)
        dlg.installEventFilter(new CancelDefaultFilter(accept, cancel, &dlg));
}

void prepare(PaleoDialog &dlg, const QString &title, const QString &detail)
{
    dlg.setObjectName(QStringLiteral("paleoConfirm"));
    dlg.setHeaderTitle(title);
    dlg.setSubtitle(detail);
    dlg.setAccessibleName(title);
}

void showNotice(QWidget *parent, const QString &title, const QString &text, Tone tone, const char *objectName)
{
    PaleoDialog dlg(parent);
    prepare(dlg, title, QString());
    dlg.setObjectName(QLatin1String(objectName));
    makeBody(dlg, text, tone);
    dlg.setRejectButton(QString());
    QPushButton *ok = dlg.setAcceptButton(trc("确定"));
    setRole(ok, "accept");
    dlg.exec();
}
} // namespace

bool confirm(QWidget *parent, const QString &title, const QString &text, const ConfirmOptions &options)
{
    PaleoDialog dlg(parent);
    prepare(dlg, title, options.detail);
    makeBody(dlg, text, Tone::Question);
    QPushButton *accept = dlg.setAcceptButton(options.acceptText.isEmpty() ? trc("确定") : options.acceptText);
    QPushButton *reject = dlg.setRejectButton(options.rejectText.isEmpty() ? trc("取消") : options.rejectText);
    setRole(accept, "accept");
    setRole(reject, "reject");
    if (options.defaultReject)
        keepCancelDefault(dlg, accept, reject);
    return dlg.exec() == QDialog::Accepted;
}

bool confirmDestructive(QWidget *parent, const QString &title, const QString &text,
                        const QString &destructiveText, const QString &cancelText)
{
    PaleoDialog dlg(parent);
    prepare(dlg, title, QString());
    dlg.setObjectName(QStringLiteral("paleoConfirmDestructive"));
    makeBody(dlg, text, Tone::Warning);
    QPushButton *accept = dlg.setAcceptButton(destructiveText.isEmpty() ? trc("删除") : destructiveText);
    QPushButton *reject = dlg.setRejectButton(cancelText.isEmpty() ? trc("取消") : cancelText);
    markDestructive(accept);
    setRole(reject, "reject");
    // 高风险操作：默认键与初始焦点落在取消，避免回车误触。
    keepCancelDefault(dlg, accept, reject);
    return dlg.exec() == QDialog::Accepted;
}

SaveChoice confirmSaveDiscardCancel(QWidget *parent, const QString &title, const QString &text,
                                    const QString &saveText, const QString &discardText,
                                    const QString &cancelText)
{
    PaleoDialog dlg(parent);
    prepare(dlg, title, QString());
    dlg.setObjectName(QStringLiteral("paleoConfirmSaveDiscard"));
    makeBody(dlg, text, Tone::Question);
    QPushButton *save = dlg.setAcceptButton(saveText.isEmpty() ? trc("保存") : saveText);
    QPushButton *cancel = dlg.setRejectButton(cancelText.isEmpty() ? trc("取消") : cancelText);
    setRole(save, "accept");
    setRole(cancel, "reject");

    auto *discard = new QPushButton(discardText.isEmpty() ? trc("放弃") : discardText, &dlg);
    discard->setObjectName(QStringLiteral("paleoConfirmDiscard"));
    discard->setAutoDefault(false);
    discard->setMinimumWidth(88);
    markDestructive(discard);
    dlg.addFooterWidget(discard);

    SaveChoice choice = SaveChoice::Cancel;
    QObject::connect(discard, &QPushButton::clicked, &dlg, [&dlg, &choice] {
        choice = SaveChoice::Discard;
        dlg.done(QDialog::Accepted + 1);
    });
    const int rc = dlg.exec();
    if (choice == SaveChoice::Discard)
        return SaveChoice::Discard;
    return rc == QDialog::Accepted ? SaveChoice::Save : SaveChoice::Cancel;
}

void info(QWidget *parent, const QString &title, const QString &text)
{
    showNotice(parent, title, text, Tone::Info, "paleoConfirmInfo");
}

void warning(QWidget *parent, const QString &title, const QString &text)
{
    showNotice(parent, title, text, Tone::Warning, "paleoConfirmWarning");
}

void error(QWidget *parent, const QString &title, const QString &text)
{
    showNotice(parent, title, text, Tone::Error, "paleoConfirmError");
}

} // namespace PaleoConfirm
