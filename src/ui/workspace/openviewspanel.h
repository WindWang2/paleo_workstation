// 层：视图
#pragma once

#include "domain/paleoexport.h"

#include <QPointer>
#include <QWidget>

class QLabel;
class QListWidget;
class QListWidgetItem;
class QToolButton;
class WorkspaceDockDocuments;

namespace paleo::workspace {
class ViewLinkageHub;
}

// OpenViewsPanel — 左侧栏「视图」区域，管理目前打开的所有视图。
// 列出主地图面与所有已打开文档/视图标签，支持单击切换聚焦、关闭、分屏、
// 浮窗/停回、关闭其他、收回全部浮窗，并显示脏/只读/浮窗/联动频道状态。
class PALEO_DOMAIN_UI_WELLS_EXPORT OpenViewsPanel final : public QWidget {
  Q_OBJECT
public:
  explicit OpenViewsPanel(WorkspaceDockDocuments *documents = nullptr,
                          paleo::workspace::ViewLinkageHub *linkageHub = nullptr,
                          QWidget *parent = nullptr);

  void setDocuments(WorkspaceDockDocuments *documents);
  void setLinkageHub(paleo::workspace::ViewLinkageHub *hub);
  int viewCount() const;
  QListWidget *viewsList() const { return m_list; }

public slots:
  void refresh();

signals:
  void viewActivated(const QString &id, const QString &surface);

private:
  void updateHeaderActions(int totalCount, int closableCount, int floatingCount);
  void showContextMenu(const QPoint &pos);
  QIcon iconForViewType(const QString &viewTypeId, const QString &surface) const;
  QString channelBadgeFor(const QString &id, const QString &surface, QWidget *content) const;

  QPointer<WorkspaceDockDocuments> m_docs;
  QPointer<paleo::workspace::ViewLinkageHub> m_linkageHub;
  QLabel *m_countLabel = nullptr;
  QToolButton *m_redockAllBtn = nullptr;
  QToolButton *m_closeOthersBtn = nullptr;
  QListWidget *m_list = nullptr;
  QMetaObject::Connection m_docsConn;
  QMetaObject::Connection m_docClosedConn;
  QMetaObject::Connection m_curConn;
  QMetaObject::Connection m_hubConn;
};
