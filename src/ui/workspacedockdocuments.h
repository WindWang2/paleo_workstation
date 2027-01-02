// 层：视图
#pragma once
#include "domain/paleoexport.h"
#include "ui/docking/dockhost.h"

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QRect>
#include <QStringList>
#include <QVariantMap>
#include <QVector>
#include <functional>

class QDockWidget;
class QMenu;
class QStackedWidget;
class QTabBar;
class QWidget;

namespace paleo::workspace {
class ActiveViewTracker;
}

class PALEO_DOMAIN_UI_WELLS_EXPORT WorkspaceDockDocuments final : public QObject
{
  Q_OBJECT
public:
  struct Host {
    std::function<QString()> currentPage;
    std::function<void(const QString &pageId)> showPage;
    std::function<void()> showStartup;
    std::function<bool(const QString &id)> canOpenDocument; // 可选：会话恢复前无副作用校验
    std::function<bool(const QString &id)> openDocument;    // 可选：没有工厂的标识交给宿主开（预览页）
    std::function<bool(const QString &id)> mayClose;        // 可选：关标签前否决（未保存编辑询问）
  };
  void setHost(const Host &host) { m_host = host; }

  WorkspaceDockDocuments(QTabBar *tabs, QStackedWidget *stack, const Host &host);
  ~WorkspaceDockDocuments() override;
  void setDockHost(paleo::docking::DockHost *host);
  paleo::docking::DockHost *dockHost() const { return m_dockHost.data(); }
  void setNativeDockMode(bool enabled);
  bool isNativeDockMode() const { return m_nativeDockMode; }
  void setActiveViewTracker(paleo::workspace::ActiveViewTracker *tracker);
  paleo::workspace::ActiveViewTracker *activeViewTracker() const;
  bool registerSurfaceWidget(const QString &surface, QWidget *widget, const QString &title,
                             bool closable = true, bool openNow = false);
  void updateSurfaceCaption(const QString &surface, const QString &title,
                            const QString &toolTip = {});
  bool splitView(const QString &viewId, paleo::docking::DockSide side,
                 const QString &referenceId = {});
  bool floatView(const QString &viewId, const QRect &globalGeometry = {});
  QString activeViewId() const;
  void cycleOpenView(int step);
  bool floatDocument(const QString &name, const QRect &globalGeometry = {});
  bool splitDocument(const QString &name, paleo::docking::DockSide side);
  bool redockDocument(const QString &name);
  void redockAllDocuments();
  bool hasAnyDockedDocuments() const;
  bool isDocumentFloating(const QString &name) const;
  bool isDocumentInDockHost(const QString &name) const;
  void setTabContextMenuExtender(std::function<void(const QString &id, QMenu *menu)> extender);
  QMenu *buildTabContextMenu(const QString &id, QWidget *parent = nullptr);
  bool handleTabDropAtGlobalPos(const QString &name, const QPoint &globalPos);
  QByteArray saveDockLayout() const;
  bool restoreDockLayout(const QByteArray &state);
  bool restoreDockLayoutWithFallback(const QList<QByteArray> &candidates);
  static void open(QWidget *window, QDockWidget *dock);
  bool openDock(QDockWidget *dock);
  void registerDockDocument(QDockWidget *dock);
  void registerDocument(const QString &name, std::function<QWidget *()> create);
  bool openDocument(const QString &name);
  bool isDocumentOpen(const QString &name) const;
  QVariantList saveSession() const;
  int restoreSession(const QVariantList &session,
                     const std::function<void(const QString &id)> &prepare = {},
                     const std::function<bool()> &cancel = {});
  void showSurface(const QString &surface, const QString &pageId, const QString &title,
                   const QString &mapTitle, bool projectOpen);
  bool activate(int index);
  void release(int index, bool restoreVisibility);
  void closeAll();
  QVariantMap promotedDockVisibility() const;
  void restoreDockVisibility(QWidget *window, const QVariantMap &visibility);
  // 把一个已经建好的控件登记为无原宿主文档（预览页）。owned=false 时关闭只摘标签不销毁。
  bool adoptDocument(const QString &name, QWidget *content, const QString &title, bool owned = true);
  bool detachDocument(const QString &name, QWidget **outContent, QString *outTitle);
  void renameDocument(const QString &name, const QString &title);
  void setDocumentDirty(const QString &name, bool dirty);
  bool isDocumentDirty(const QString &name) const;
  void setDocumentReadOnly(const QString &name, bool readOnly);
  bool isDocumentReadOnly(const QString &name) const;
  void setDocumentViewType(const QString &name, const QString &viewTypeId);
  QString documentViewType(const QString &name) const;
  bool isDocumentVisible(const QString &name) const; // 当前标签就是它
  QString currentSurface() const;                     // 当前标签是面时返回面名，否则空
  int count() const;
  QStringList documentNames() const;      // 标签顺序下的全部文档标识（面不在内）
  QString currentDocumentId() const;      // 当前标签是文档时返回标识，否则空
  QWidget *currentDocumentContent() const;
  QWidget *documentContent(const QString &name) const;
  bool closeDocument(const QString &name, bool askHost); // 关闭指定文档；askHost 时先问宿主
  bool closeView(const QString &viewId, bool askHost);   // 关闭文档或可关闭常驻面（surface:<name>）
  void userActivateCurrent(); // 用户明确激活当前文档（快捷键等），用于大体积按需加载
  QString documentTitle(const QString &name) const;

  struct OpenViewEntry {
    QString id;           // 文档标识（面时为空）
    QString surface;      // 面标识（"compose" / "data"，文档时为空）
    QString title;
    QString viewTypeId;
    bool active = false;
    bool dirty = false;
    bool readOnly = false;
    bool floating = false;
    bool closable = true;
    QWidget *content = nullptr;
  };
  QVector<OpenViewEntry> openViews() const;
  bool activateOpenView(const QString &id, const QString &surface = {});

  struct DocumentState {
    bool open = false;
    bool visible = false;
    quint64 generation = 0;
  };
  static DocumentState stateFor(const QWidget *widget);

signals:
  void openFailed(const QString &name);
  void documentClosed(const QString &name); // 文档被关闭（销毁或退回原宿主）后发出
  void currentChanged(const QString &id);   // 当前标签切换：文档标识，面为空
  void openViewsChanged();                  // 已打开视图集合/标题/激活/浮窗/状态变化
  void documentUserActivated(const QString &id); // 用户明确点击文档标签（含当前标签）
  void documentContextMenuRequested(const QString &id, const QPoint &globalPos);

private:
  void promote(QDockWidget *dock);
  void onCloseRequested(int index);
  void onCurrentChanged(int index);
  void routeCurrent(int index, const QString &forcedPage = {});
  bool selectAndActivate(int index);
  void finishClose(int index, bool restoreVisibility, bool askHost);
  void pruneGenerations();
  void refreshTabDecoration(int index);
  void redockAllFromHost();
  void ensureWorkspaceBaseVisible(const QString &movedId);
  void showTabContextMenu(const QString &id, const QPoint &globalPos);
  void installTabDragHandler();
  void removeTabDragHandler();
  void registerInActiveTracker(const QString &id, QWidget *content);
  void unregisterFromActiveTracker(const QString &id);
  QString decoratedDocumentTitle(const QString &name, QString *outToolTip = nullptr) const;
  QString effectiveNativeFocusedId() const;
  bool ensureSurfaceInDockHost(const QString &surface, const QString &pageId = {},
                               const QString &title = {});
  void removeSurfaceFromDockHost(const QString &viewId);
  void handleNativeFocusedViewChanged(const QString &id);
  void handleNativeViewCloseRequested(const QString &id);
  void handleNativeViewClosed(const QString &id);
  void rehomeClosedSurface(QWidget *taken);
  void handleNativeTabContextMenu(const QString &id, const QPoint &globalPos);
  bool nativeAdoptDocument(const QString &name, QWidget *content, const QString &title,
                           bool owned);
  void nativePromoteDock(QDockWidget *dock);
  bool nativeOpenDocument(const QString &name);
  void nativeShowSurface(const QString &surface, const QString &pageId, const QString &title,
                         const QString &mapTitle, bool projectOpen);
  bool nativeCloseDocument(const QString &name, bool askHost, bool restoreVisibility = true);
  void nativeCloseAll();
  bool nativeDetachDocument(const QString &name, QWidget **outContent, QString *outTitle);
  QVector<OpenViewEntry> nativeOpenViews() const;
  bool nativeActivateOpenView(const QString &id, const QString &surface);
  quint64 nextGeneration(QWidget *content);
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
    bool owned = true;
    QString baseTitle;
    QString viewTypeId;
    bool dirty = false;
    bool readOnly = false;
    bool inDockHost = false;
    QPointer<QWidget> homeParent;
  };
  QTabBar *m_tabs;
  QStackedWidget *m_stack;
  struct SurfaceEntry {
    QString surface;
    QString viewId;
    QPointer<QWidget> content;
    QString title;
    QString toolTip;
    QString defaultTitle;
    QString defaultToolTip;
    QString pageId;
    bool closable = true;
  };
  QPointer<paleo::docking::DockHost> m_dockHost;
  QPointer<paleo::workspace::ActiveViewTracker> m_activeViewTracker;
  QHash<QString, SurfaceEntry> m_surfaces;
  QString m_nativeFocusedViewId;
  bool m_nativeDockMode = false;
  Host m_host;
  QHash<QString, Document> m_documents;
  QHash<QString, QPointer<QDockWidget>> m_registeredDocks;
  QHash<QString, std::function<QWidget *()>> m_factories;
  std::function<void(const QString &, QMenu *)> m_tabMenuExtender;
  QPointer<QObject> m_tabDragFilter;
  QVector<QPair<QPointer<QWidget>, quint64>> m_generations;
  quint64 m_nextDocumentGeneration = 1;
  quint64 m_routeSerial = 0;
  bool m_routing = false;
};
