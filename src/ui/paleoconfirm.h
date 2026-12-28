// 层：视图
#pragma once

#include "domain/paleoexport.h"

#include <QString>

class QWidget;

// ui/paleoconfirm — 取代原生 QMessageBox 的统一确认/提示弹窗（UI 优化 P2）。
// 全部基于 PaleoDialog：主题 token、可读标题 + 正文、统一按钮顺序与角色。
// 按钮角色写入动态属性 paleoButtonRole（accept / reject / destructive / action），
// 破坏性按钮（删除、放弃等）以 error token 着色并标记 paleoDestructive=true。
namespace PaleoConfirm
{

enum class SaveChoice
{
    Save,
    Discard,
    Cancel,
};

struct ConfirmOptions
{
    QString acceptText;   // 空 = 「确定」
    QString rejectText;   // 空 = 「取消」
    QString detail;       // 可选副标题/补充说明
    bool defaultReject = false; // true 时默认键落在取消（高风险确认）
};

// 普通确认：返回 true = 用户点了确认键。Esc / 关窗 = false。
PALEO_UI_KIT_EXPORT bool confirm(QWidget *parent, const QString &title, const QString &text,
                                const ConfirmOptions &options = {});

// 破坏性确认（删除、覆盖、清空等）：确认键按破坏性样式呈现，默认键为取消。
PALEO_UI_KIT_EXPORT bool confirmDestructive(QWidget *parent, const QString &title, const QString &text,
                                           const QString &destructiveText = QString(),
                                           const QString &cancelText = QString());

// 三键「保存 / 放弃 / 取消」。默认键 = 保存；Esc / 关窗 = Cancel。
PALEO_UI_KIT_EXPORT SaveChoice confirmSaveDiscardCancel(QWidget *parent, const QString &title,
                                                       const QString &text,
                                                       const QString &saveText = QString(),
                                                       const QString &discardText = QString(),
                                                       const QString &cancelText = QString());

// 单按钮提示。
PALEO_UI_KIT_EXPORT void info(QWidget *parent, const QString &title, const QString &text);
PALEO_UI_KIT_EXPORT void warning(QWidget *parent, const QString &title, const QString &text);
PALEO_UI_KIT_EXPORT void error(QWidget *parent, const QString &title, const QString &text);

} // namespace PaleoConfirm
