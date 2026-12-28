// 层：视图
#pragma once

#include "domain/paleoexport.h"

#include <QString>
#include <QVector>
#include <functional>

class QAction;
class QObject;
class QWidget;

// PR-2.3：ActionGuard —— 声明式前置校验与工程只读锁存。
// - requireAll：在弹窗或命令执行前统一拦截，首个失败的前置条件经
//   paleo::ui::PaleoNotify 以 WarningToast 呈现并短路返回 false；
// - bindReadOnlyLatch：把 QAction / QWidget 锁存到只读态——只读时禁用并记住
//   锁存前的启用态，解除只读时恢复（不会把业务上本就禁用的控件误启用）。
namespace paleo::ui
{

struct Precondition
{
    std::function<bool()> check;
    QString failureMessage; // 例如 tr("请先在左侧井列表选中一口井")
};

class PALEO_UI_KIT_EXPORT ActionGuard
{
public:
    // 全部满足返回 true；否则对首个失败项发出 WarningToast 并返回 false。
    // 空 check 视为满足。
    static bool requireAll(QWidget *host, const QVector<Precondition> &rules);

    // 立即按 isReadOnly() 应用一次锁存；isReadOnly 为空视为非只读。
    static void bindReadOnlyLatch(QAction *action, const std::function<bool()> &isReadOnly);
    static void bindReadOnlyLatch(QWidget *widget, const std::function<bool()> &isReadOnly);

    // 只读态变化时重新应用（配合 projectReadOnlyChanged 等信号）。
    static void refreshReadOnlyLatch(QAction *action, bool readOnly);
    static void refreshReadOnlyLatch(QWidget *widget, bool readOnly);

    // 当前是否处于只读锁存。
    static bool isReadOnlyLatched(const QObject *target);
};

} // namespace paleo::ui
