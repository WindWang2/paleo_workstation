// 层：视图
#pragma once

// PR-2.4：seismic3dviewpanel.cpp（1607 行）拆 TU 的共享小工具。
// 原匿名 namespace 的 createToolBtn 改为 namespace seismic 内 inline，
// 供 seismic3dviewpanel.cpp（buildUi）与 seismic3dviewpanel_controls.cpp
//（显示控制行各控件族）共用。函数体逐字搬迁。

#include "../paleotheme.h"

#include <QSizePolicy>
#include <QToolButton>

namespace seismic {

inline QToolButton *createToolBtn(const QString &text, const QString &tooltip, bool checkable = false, bool checked = false) {
    auto *btn = new QToolButton();
    btn->setText(text);
    btn->setToolTip(tooltip);
    btn->setCheckable(checkable);
    btn->setChecked(checked);
    // 按内容紧凑占位，避免工具栏按钮无意义拉宽或把同栏其余按钮挤成 0px 不可见。
    btn->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    PaleoTheme::styleToolButton(btn);
    return btn;
}

} // namespace seismic
