// 层：视图
#pragma once

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QVariantMap>
#include <functional>

class QDockWidget;
class QStackedWidget;
class QTabBar;
class QWidget;

class WorkspaceDockDocuments final : public QObject
{
  Q_OBJECT
public:
  struct Host {
    std::function<QString()> currentPage;
    std::function<void(const QString &pageId)> showPage;
    std::function<void()> showStartup;
  };

  WorkspaceDockDocuments(QTabBar *tabs, QStackedWidget *stack, const Host &host);
  static void open(QWidget *window, QDockWidget *dock);
  bool openDock(QDockWidget *dock);
  void registerDocument(const QString &name, std::function<QWidget *()> create);
  bool openDocument(const QString &name);
  bool isDocumentOpen(const QString &name) const;
  QVariantList saveSession() const;
  int restoreSession(const QVariantList &session,
                     const std::function<void(const QString &id)> &prepare = {});
  void showSurface(const QString &surface, const QString &pageId, const QString &title,
                   const QString &mapTitle, bool projectOpen);
  bool activate(int index);
  void release(int index, bool restoreVisibility);
  void closeAll();
  QVariantMap promotedDockVisibility() const;
  void restoreDockVisibility(QWidget *window, const QVariantMap &visibility);

signals:
  void openFailed(const QString &name);

private:
  void promote(QDockWidget *dock);
  void onCloseRequested(int index);
  void onCurrentChanged(int index);
  void clear();
  QString key(int index) const;
  int indexOf(const QString &name) const;
  struct Document {
    QPointer<QDockWidget> dock;
    QPointer<QWidget> content;
    QPointer<QWidget> lastFocus;
    bool wasShown = false;
    QMetaObject::Connection requestedDock;
    QMetaObject::Connection visibility;
  };
  QTabBar *m_tabs;
  QStackedWidget *m_stack;
  Host m_host;
  QHash<QString, Document> m_documents;
  QHash<QString, std::function<QWidget *()>> m_factories;
};
