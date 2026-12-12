// 层：视图
#pragma once

class QPushButton;

namespace paleo::vdb {

// VDB 面板各页共用的几件小东西。
// 主操作按钮（“下载并导入”“提交”）：强调色底——#1B73D0 在面板里只落在这一个按钮上（DESIGN.md Colors）。
// 样式随主题活体重算。
void vdbMarkPrimaryButton(QPushButton *button);

} // namespace paleo::vdb
