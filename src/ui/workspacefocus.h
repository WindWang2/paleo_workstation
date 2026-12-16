// 层：视图
#pragma once

#include <QPointer>
#include <QString>

class QBoxLayout;
class QMainWindow;
class QTabBar;
class WorkspaceFocus;

void installWorkspaceFocus(QMainWindow *window, QTabBar *tabs, QBoxLayout *layout);
void exitWorkspaceFocus(QMainWindow *window);
