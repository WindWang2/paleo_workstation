// 层：视图
#pragma once

#include "domain/paleoexport.h"

#include <QString>
#include <functional>

class QStatusBar;
class QWidget;

// PR-2.3：统一提示出口 paleo::ui::PaleoNotify（分级路由）。
//
// 与既有自由命名空间 ::PaleoNotify（src/ui/notifications/paleonotify.h，
// 模态/ErrorHub 出口）并存、互不遮蔽：本类位于 paleo::ui，调用方以
// paleo::ui::PaleoNotify::… 限定调用。
//
// 分级路由（OPTIMIZATION_PLAN「用户提示渠道」）：
// - StatusHint   → 宿主窗口状态栏 showMessage（轻提示；保持迁移前行为）；
// - InfoToast    → 宿主右下角非模态提示卡（操作完成反馈）；
// - WarningToast → ErrorHub Warning → NotificationCenter 通知卡（校验失败等）；
// - ErrorToast   → ErrorHub Error（非 severe）→ NotificationCenter 通知卡。
// 无宿主/无呈现层时干净降级：Toast 退回可用的状态栏，再退回日志，绝不模态、绝不崩溃。
namespace paleo::ui
{

enum class NotifyLevel
{
    StatusHint,
    InfoToast,
    WarningToast,
    ErrorToast,
};

class PALEO_UI_KIT_EXPORT PaleoNotify
{
public:
    // 实际呈现通道（测试观测用）。
    enum class Channel
    {
        StatusBar, // 写入了状态栏
        Toast,     // 通知卡 / 提示卡
        Log,       // 无任何呈现面，仅写日志
        Dropped,   // 空消息，忽略
    };

    struct Delivery
    {
        NotifyLevel level = NotifyLevel::StatusHint;
        Channel channel = Channel::Log;
        QString message;
        int timeoutMs = 0;
    };

    // 统一入口。timeoutMs < 0 取该级别默认时长；StatusHint 的 0 表示常驻（同 QStatusBar）。
    static Channel notify(QWidget *host, NotifyLevel level, const QString &message,
                          int timeoutMs = -1);

    // 状态栏轻提示：等价迁移前 host 所在主窗口的 statusBar()->showMessage(message, timeoutMs)。
    static Channel statusHint(QWidget *host, const QString &message, int timeoutMs = 0);
    static Channel info(QWidget *host, const QString &message, int timeoutMs = -1);
    static Channel warning(QWidget *host, const QString &message, int timeoutMs = -1);
    static Channel error(QWidget *host, const QString &message, int timeoutMs = -1);

    // 可选：显式登记宿主窗口与其状态栏（宿主不是 QMainWindow 时使用）。
    static void setHost(QWidget *host, QStatusBar *statusBar = nullptr);

    // 测试钩子：安装后每次 notify 解析出通道即回调（不影响实际呈现）。
    using Sink = std::function<void(const Delivery &)>;
    static void setSinkForTest(Sink sink);
    static void clearSinkForTest();
};

} // namespace paleo::ui
