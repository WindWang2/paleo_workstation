// 层：视图
#include "workspacelayoutscope.h"

#include <QMainWindow>

namespace {
QObject *controller(QMainWindow *window)
{
  return window ? window->findChild<QObject *>(
      QStringLiteral("workspaceFocusController"), Qt::FindDirectChildrenOnly) : nullptr;
}
}

WorkspaceLayoutScope::WorkspaceLayoutScope(QMainWindow *window)
{
  QObject *object = controller(window);
  auto *control = dynamic_cast<WorkspaceLayoutControl *>(object);
  if (control && control->suspendWorkspaceLayout())
    m_focus = object;
}

WorkspaceLayoutScope::~WorkspaceLayoutScope()
{
  if (!m_focus)
    return;
  if (auto *control = dynamic_cast<WorkspaceLayoutControl *>(m_focus.data()))
    control->resumeWorkspaceLayout();
}
