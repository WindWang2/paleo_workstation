// 层：视图
#pragma once

#include <QPointer>
#include <QString>

class QBoxLayout;
class QMainWindow;
class QTabBar;
class QWidget;
class WorkspaceFocus;

void installWorkspaceFocus(QMainWindow *window, QTabBar *tabs, QBoxLayout *layout);
QWidget *workspaceFocusControls(QMainWindow *window);
void exitWorkspaceFocus(QMainWindow *window);
