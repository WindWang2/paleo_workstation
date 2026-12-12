// 层：组装根
#pragma once

class AppContext;
class PaleoMainWindow;

// app/vdbwiring.h — VDB 数据交换的组装根（设计 §4.7）。引擎、传输记录存储、编排都在这里
// 创建，挂在 AppContext 下、与它同寿命；主窗只拿引用注入面板。幂等（objectName 钉死）。
namespace paleo::app {
void installVdbExchange(AppContext *ctx, PaleoMainWindow *window);
}
