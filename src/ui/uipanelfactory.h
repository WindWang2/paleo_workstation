// 层：视图
#pragma once

// P5：UI 面板工厂/注册入口。子库在静态初始化或显式 wiring 中登记创建工厂，
// 壳（PaleoMainWindow / paleomainwindow_* 粘合）只依赖本头与接口，避免
// 子库回链 paleo_ui 造成 LINK_GROUP:RESCAN。

#include <QString>
#include <functional>

class QWidget;

namespace paleo::ui {

using PanelFactory = std::function<QWidget*()>;

void registerPanelFactory(const QString &id, PanelFactory factory);
PanelFactory panelFactory(const QString &id);
bool hasPanelFactory(const QString &id);

} // namespace paleo::ui
