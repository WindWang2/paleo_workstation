// 层：视图
#pragma once

#include <QString>

#include <functional>

class QWidget;

namespace paleo::vdb {

// “要不要继续”的确认：决定后续分支的那一种，走模态（DESIGN.md「错误呈现」的模态保留清单）。
// 返回 true = 继续。页面不直接弹框，经这个函数问；默认实现是 vdbModalConfirm，测试换成自己的应答。
using VdbConfirm = std::function<bool(const QString &title, const QString &text)>;

// 默认的确认：模态询问，默认键落在“取消”上（上传不可撤回，回车不该直接把它发出去）。
VdbConfirm vdbModalConfirm(QWidget *parent);

} // namespace paleo::vdb
