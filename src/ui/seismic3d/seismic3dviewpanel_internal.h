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
    // 允许横向压缩：9 个文字按钮的最小宽曾是 dock 宽度下限（688px）的来源；
    // 用户主动收窄时文字裁切、tooltip 仍在，总比调不动强。
    btn->setMinimumWidth(0);
    // Ignored 保留窄 dock 的可压缩性；分配剩余宽度，避免文字按钮归零。
    QSizePolicy sizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    sizePolicy.setHorizontalStretch(1);
    btn->setSizePolicy(sizePolicy);
    PaleoTheme::styleToolButton(btn);
    return btn;
}

} // namespace seismic
