#pragma once
// 层：视图
// 统一布局与紧凑操作行辅助原语（全量 UI 视觉统一基座）。
// 仅依赖 ui/paleotheme_tokens.h（纯值 token 出口），不引入 paleotheme.h，
// 避免扩大 ui/paleotheme.h 的头文件扇出；不产生任何 QSS 调用。
#include "ui/paleotheme_tokens.h"

#include <QAbstractButton>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLayout>
#include <QPainter>
#include <QSizePolicy>
#include <QWidget>

#include <initializer_list>

namespace paleo::ui
{
// 1px 细分隔线：直接用 PaleoTheme::tokens().border 绘制，替代蚀刻风格 QFrame::HLine。
class FlatDivider final : public QWidget
{
public:
    explicit FlatDivider(QWidget *parent = nullptr) : QWidget(parent)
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

inline QWidget *createDivider(QWidget *parent = nullptr)
{
    return new FlatDivider(parent);
}

// 统一 QFormLayout 几何：零外边距、标准间距（spacingMd 水平 / spacingSm 纵向，紧凑档减半）、
// 字段可随容器伸展、标签右对齐垂直居中。
inline void configureFormLayout(QFormLayout *form, bool compact = false)
{
    if (!form)
        return;
    const auto &t = PaleoTheme::tokens();
    form->setContentsMargins(0, 0, 0, 0);
    form->setHorizontalSpacing(compact ? t.spacingSm : t.spacingMd);
    form->setVerticalSpacing(compact ? t.spacingXs : t.spacingSm);
    form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
}

// 统一面板根布局间距：标准档（边距 spacingSm、项距 spacingSm），紧凑档（spacingXs）。
inline void configurePanelLayout(QLayout *layout, bool compact = false)
{
    if (!layout)
        return;
    const auto &t = PaleoTheme::tokens();
    const int m = compact ? t.spacingXs : t.spacingSm;
    layout->setContentsMargins(m, m, m, m);
    layout->setSpacing(compact ? t.spacingXs : t.spacingSm);
}

// 防止单个按钮被父级 QVBoxLayout/QHBoxLayout 横向拉满整行。
inline void compactButton(QAbstractButton *button)
{
    if (!button)
        return;
    button->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
}

// 紧凑按钮行：1~N 个按钮按自然宽度排布，不拉伸占满整行；按 align 在另一侧补 stretch。
inline QHBoxLayout *makeCompactActionRow(std::initializer_list<QWidget *> widgets,
                                         Qt::Alignment align = Qt::AlignLeft,
                                         bool tight = true)
{
    const auto &t = PaleoTheme::tokens();
    auto *row = new QHBoxLayout;
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(tight ? t.spacingXs : t.spacingSm);
    if (align & Qt::AlignRight)
        row->addStretch(1);
    else if (align & Qt::AlignHCenter)
        row->addStretch(1);
    for (QWidget *w : widgets)
    {
        if (!w)
            continue;
        if (auto *btn = qobject_cast<QAbstractButton *>(w))
            compactButton(btn);
        row->addWidget(w);
    }
    if ((align & Qt::AlignLeft) || (align & Qt::AlignHCenter))
        row->addStretch(1);
    return row;
}

// 左右分栏操作行：左侧放状态文案/复选框/选择器（或标题），右侧放 1~2 个紧凑按钮，
// 消除「1~2 个按钮单独占一整行」的纵向空间浪费。
inline QHBoxLayout *makeSplitActionRow(QWidget *leading,
                                       std::initializer_list<QWidget *> trailingButtons,
                                       bool tight = true)
{
    const auto &t = PaleoTheme::tokens();
    auto *row = new QHBoxLayout;
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(tight ? t.spacingXs : t.spacingSm);
    if (leading)
        row->addWidget(leading, 1);
    else
        row->addStretch(1);
    for (QWidget *w : trailingButtons)
    {
        if (!w)
            continue;
        if (auto *btn = qobject_cast<QAbstractButton *>(w))
            compactButton(btn);
        row->addWidget(w);
    }
    return row;
}

// 行内输入+按钮组合：输入框/下拉框占满剩余宽度，右侧紧贴浏览/选择/清除按钮。
inline QHBoxLayout *makeInlineFieldRow(QWidget *field, QWidget *actionButton)
{
    const auto &t = PaleoTheme::tokens();
    auto *row = new QHBoxLayout;
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(t.spacingXs);
    if (field)
        row->addWidget(field, 1);
    if (actionButton)
    {
        if (auto *btn = qobject_cast<QAbstractButton *>(actionButton))
            compactButton(btn);
        row->addWidget(actionButton);
    }
    return row;
}
} // namespace paleo::ui
