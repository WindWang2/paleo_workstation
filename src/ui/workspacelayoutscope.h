// 层：视图
#pragma once

#include <QPointer>

class QMainWindow;
class QObject;

// ui_common 与 shell 之间的布局暂停控制接口。接口本身无实现依赖：
// common 只按对象名找控制器并 dynamic_cast 到这个窄接口，不反向链接 shell。
class WorkspaceLayoutControl
{
public:
  virtual ~WorkspaceLayoutControl() = default;
  virtual bool suspendWorkspaceLayout() = 0;
  virtual void resumeWorkspaceLayout() = 0;
};

// Run page policy and layout serialization against the ordinary window layout,
// including when one policy change calls another. The active document stays put.
class WorkspaceLayoutScope final
{
public:
  explicit WorkspaceLayoutScope(QMainWindow *window);
  ~WorkspaceLayoutScope();
  WorkspaceLayoutScope(const WorkspaceLayoutScope &) = delete;
  WorkspaceLayoutScope &operator=(const WorkspaceLayoutScope &) = delete;

private:
  QPointer<QObject> m_focus;
};
