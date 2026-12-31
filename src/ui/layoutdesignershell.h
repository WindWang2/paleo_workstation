// 层：视图
#pragma once
#include "domain/paleoexport.h"
#include <QAction>
#include <QCloseEvent>
#include <QDialog>
#include <QSizePolicy>
#include <QList>
#include <QPointer>
#include <QString>
#include <qgslayoutdesignerinterface.h>
#include <qgslayoutaligner.h> // 对齐/分布方法签名（QgsLayoutAligner::Alignment/Distribution）

class QAction;
class QDockWidget;
class QMainWindow;
class PaleoDockManager;
class QLabel;
class QMenu;
class QMenuBar;
class QSpinBox;
class QStatusBar;
class QToolBar;
class QgsFeature;
class QgsLayout;
class QgsLayoutItem;
class QgsLayoutItemMap;
class QgsLayoutRuler;
class QgsLayoutView;
class QgsLayoutViewTool;
class PaleoTaskService;
class QgsMasterLayoutInterface;
class QgsMessageBar;
class PaleoLayoutDesignerShell;
class PaleoLayoutExportActions;
class PaleoLayoutItemPanel;
class PaleoLayoutItemPalette;
class PaleoLayoutItemTree;
class PaleoLayoutTemplates;
class PaleoLayoutUndoStack;

// ui/ — PaleoLayoutDesignerShell: bespoke designer host per ET9 audit.
// QGIS 4.x puts QgsLayoutDesignerInterface in qgis_gui precisely so embedders
// can host the designer widgets without src/app. This shell implements the
// interface surface minimally and hosts the gui-side view/ruler widgets.
//
// Structure mirrors upstream: like QgsAppLayoutDesignerInterface wrapping
// QgsLayoutDesignerDialog, PaleoShellDesignerInterface is a QObject adapter
// implementing QgsLayoutDesignerInterface over the PaleoLayoutDesignerShell
// dialog (two QObject bases on one class is not viable — moc requires a
// single QObject base).
//
// Subtask E composition (menu bar has EXACTLY four top-level menus):
//   &File     export PNG/PDF/SVG, template save/load + built-in page setups,
//             Close
//   &Items    add-element actions sourced from the palette's GUI-registry
//             metadata ids (same interactive path as the palette buttons),
//             plus the page-properties entry
//   &Layout   page navigation, an &Edit submenu (undo/redo via
//             PaleoLayoutUndoStack), a &View submenu (rulers + zoom), and the
//             &Atlas / &Report interface submenus
//   &Settings reserved
// The interface's seven menu accessors return real QMenus: layoutMenu() /
// itemsMenu() / settingsMenu() are the top-level ones, editMenu() / viewMenu()
// / atlasMenu() / reportMenu() are the Layout menu's submenus.

class PALEO_DOMAIN_UI_WORKSPACE_EXPORT PaleoShellDesignerInterface : public QgsLayoutDesignerInterface
{
    Q_OBJECT

  public:
    explicit PaleoShellDesignerInterface( PaleoLayoutDesignerShell *shell );

    QgsLayout *layout() override;
    QgsMasterLayoutInterface *masterLayout() override;
    QWidget *window() override;
    QgsLayoutView *view() override;
    QgsMessageBar *messageBar() override;

    void selectItems( const QList<QgsLayoutItem *> &items ) override;
    void setAtlasPreviewEnabled( bool enabled ) override;
    bool atlasPreviewEnabled() const override;
    void setAtlasFeature( const QgsFeature &feature ) override;
    void showItemOptions( QgsLayoutItem *item, bool bringPanelToFront = true ) override;

    QMenu *layoutMenu() override;
    QMenu *editMenu() override;
    QMenu *viewMenu() override;
    QMenu *itemsMenu() override;
    QMenu *atlasMenu() override;
    QMenu *reportMenu() override;
    QMenu *settingsMenu() override;

    QToolBar *layoutToolbar() override;
    QToolBar *navigationToolbar() override;
    QToolBar *actionsToolbar() override;
    QToolBar *atlasToolbar() override;

    void addDockWidget( Qt::DockWidgetArea area, QDockWidget *dock ) override;
    void removeDockWidget( QDockWidget *dock ) override;
    void activateTool( StandardTool tool ) override;
    QgsLayoutDesignerInterface::ExportResults *lastExportResults() const override;

  public slots:
    void close() override;
    void showRulers( bool visible ) override;

  private:
    PaleoLayoutDesignerShell *m_shell = nullptr;
};

class PALEO_DOMAIN_UI_WORKSPACE_EXPORT PaleoLayoutDesignerShell : public QDialog
{
    Q_OBJECT

  public:
    explicit PaleoLayoutDesignerShell( QgsLayout *layout, QWidget *parent = nullptr );
    ~PaleoLayoutDesignerShell() override;

    //! 切换为可嵌入 DockHost 的 Qt::Widget 模式（关闭改为发 embeddedCloseRequested，Esc 不隐藏）。
    void setEmbeddedMode( bool embedded )
    {
      if ( m_embedded == embedded ) return;
      m_embedded = embedded;
      const Qt::WindowFlags base = windowFlags() & ~Qt::WindowType_Mask;
      setWindowFlags( base | ( m_embedded ? Qt::Widget : Qt::Dialog ) );
      if ( m_embedded ) { setModal( false ); setSizePolicy( QSizePolicy::Expanding, QSizePolicy::Expanding ); }
      if ( m_embedded )
      {
        for ( QAction *action : findChildren<QAction *>() )
        {
          const Qt::ShortcutContext previous = action->shortcutContext();
          if ( previous != Qt::WindowShortcut && previous != Qt::ApplicationShortcut ) continue;
          action->setShortcutContext( Qt::WidgetWithChildrenShortcut );
          m_embeddedShortcutActions.append( action );
          // 撤销/重做等动作原先只挂在工具栏或菜单上；挂到壳上，嵌入后焦点在设计器任意子控件内仍可用。
          if ( !action->shortcuts().isEmpty() && !action->associatedObjects().isEmpty() && !actions().contains( action ) )
          {
            addAction( action );
            m_embeddedAttachedActions.append( action );
          }
        }
      }
      else
      {
        for ( const auto &action : m_embeddedShortcutActions )
          if ( action ) action->setShortcutContext( Qt::WindowShortcut );
        for ( const auto &action : m_embeddedAttachedActions )
          if ( action ) removeAction( action.data() );
        m_embeddedShortcutActions.clear();
        m_embeddedAttachedActions.clear();
      }
    }
    bool isEmbeddedMode() const { return m_embedded; }
    static PaleoLayoutDesignerShell *createEmbedded( QgsLayout *layout, QWidget *parent = nullptr )
    {
      auto *shell = new PaleoLayoutDesignerShell( layout, parent );
      shell->setEmbeddedMode( true );
      return shell;
    }

    // #85：注入任务服务后导出经任务池 worker（版面快照 → 后台重建导出）。
    void setTaskService( PaleoTaskService *service );

    //! The QgsLayoutDesignerInterface view of this shell (adapter, owned).
    QgsLayoutDesignerInterface *designerInterface() { return m_iface; }

    // --- designer host API (what the interface adapter forwards to) ---
    QgsLayout *layout() const { return m_layout; }
    //! #748：版面原生撤销栈包装（主窗口撤销组登记用；可能为空）。
    PaleoLayoutUndoStack *undoStack() const { return m_undoStack; }
    QgsMasterLayoutInterface *masterLayout() const;
    QgsLayoutView *view() const { return m_view; }
    QgsMessageBar *messageBar() const { return m_messageBar; }

    void selectItems( const QList<QgsLayoutItem *> &items );
    void setAtlasPreviewEnabled( bool enabled );
    bool atlasPreviewEnabled() const { return m_atlasPreviewEnabled; }
    void setAtlasFeature( const QgsFeature &feature );
    void showItemOptions( QgsLayoutItem *item, bool bringPanelToFront = true );

    // Menus — lazily created, real QMenu instances hosted in a QMenuBar whose
    // top level is exactly File / Items / Layout / Settings. layoutMenu(),
    // itemsMenu() and settingsMenu() ARE the Layout / Items / Settings top
    // level menus; the other accessors return Layout's submenus.
    QMenu *layoutMenu();
    QMenu *editMenu();
    QMenu *viewMenu();
    QMenu *itemsMenu();
    QMenu *atlasMenu();
    QMenu *reportMenu();
    QMenu *settingsMenu();

    //! The (non-interface) File top-level menu: export + template entries.
    QMenu *fileMenu();

    // Toolbars — lazily created, real QToolBar instances in a toolbar row.
    QToolBar *layoutToolbar();
    QToolBar *navigationToolbar();
    QToolBar *actionsToolbar();
    QToolBar *atlasToolbar();

    // Docks — real QDockWidgets adopted into the shell's side dock area.
    void addDockWidget( Qt::DockWidgetArea area, QDockWidget *dock );
    void removeDockWidget( QDockWidget *dock );

    // Standard tools — backed by real QgsLayoutViewTool instances.
    void activateTool( QgsLayoutDesignerInterface::StandardTool tool );

    // Null until the first successful export through the shell's export
    // actions (the interface contract allows null when nothing was exported).
    QgsLayoutDesignerInterface::ExportResults *lastExportResults() const { return m_lastExportResults; }

  signals:
    void embeddedCloseRequested();

  public slots:
    void showRulers( bool visible );
    void reject() override { if ( !m_embedded ) QDialog::reject(); }

  protected:
    void showEvent( QShowEvent *event ) override;
    void closeEvent( QCloseEvent *event ) override
    {
      if ( m_embedded ) { if ( event ) event->ignore(); emit embeddedCloseRequested(); return; }
      QDialog::closeEvent( event );
    }

  private:
    void buildChrome();
    void buildFileMenu();
    void buildItemsMenu();
    void buildLayoutMenu();
    void connectLayoutSync();
    void updatePageNavigator();
    void gotoPage( int page );       //!< 0-based
    void openPageProperties();
    void refreshPanelAfterUndoRedo();

    // 标准图件元素（方向 25）：目标地图项解析 + 菜单动作落地。
    QgsLayoutItemMap *targetMapItem() const;
    void addStandardElement( const QString &actionObjectName );

    // 对齐/分布（方向 25 M6）：QgsLayoutAligner 静态调用 + 选中数守卫。
    void alignSelected( QgsLayoutAligner::Alignment alignment );
    void distributeSelected( QgsLayoutAligner::Distribution distribution );

    QMenu *menuFor( QPointer<QMenu> &member, const QString &title );
    QMenu *submenuFor( QPointer<QMenu> &member, QMenu *parent, const QString &title );
    QToolBar *toolBarFor( QPointer<QToolBar> &member, const QString &objectName );

    // UIS-08(#279)：QPointer 而非裸指针——版面可能在设计器仍开着时被
    // 版面库删除/工程切换清空 layoutManager 销毁；置空后所有
    // `if (m_layout)` 守卫为真守卫，destroyed 信号驱动关窗（见 cpp）。
    QPointer<QgsLayout> m_layout = nullptr;
    PaleoShellDesignerInterface *m_iface = nullptr;

    // --- subtask A/B/C/D components ----------------------------------------
    PaleoLayoutItemPalette *m_palette = nullptr;      // left element palette
    PaleoLayoutItemPanel *m_itemPanel = nullptr;      // right properties host
    PaleoLayoutItemTree *m_itemTree = nullptr;        // left element tree (M6)
    PaleoLayoutExportActions *m_exportActions = nullptr;
    PaleoLayoutTemplates *m_templates = nullptr;
    PaleoLayoutUndoStack *m_undoStack = nullptr;

    QgsLayoutView *m_view = nullptr;
    bool m_initialZoomDone = false;
    QgsMessageBar *m_messageBar = nullptr;
    QStatusBar *m_statusBar = nullptr;

    QLabel *m_pageLabel = nullptr;
    QSpinBox *m_pageSpin = nullptr;
    QAction *m_prevPageAction = nullptr;
    QAction *m_nextPageAction = nullptr;

    QMenuBar *m_menuBar = nullptr;
    QWidget *m_toolBarRow = nullptr;
    QMainWindow *m_dockArea = nullptr;
    PaleoDockManager *m_dockManager = nullptr;

    QPointer<QMenu> m_fileMenu;
    QPointer<QMenu> m_layoutMenu;
    QPointer<QMenu> m_editMenu;
    QPointer<QMenu> m_viewMenu;
    QPointer<QMenu> m_itemsMenu;
    QPointer<QMenu> m_atlasMenu;
    QPointer<QMenu> m_reportMenu;
    QPointer<QMenu> m_settingsMenu;

    QPointer<QToolBar> m_layoutToolbar;
    QPointer<QToolBar> m_navigationToolbar;
    QPointer<QToolBar> m_actionsToolbar;
    QPointer<QToolBar> m_atlasToolbar;

    QgsLayoutRuler *m_horizontalRuler = nullptr;
    QgsLayoutRuler *m_verticalRuler = nullptr;

    QPointer<QgsLayoutViewTool> m_selectTool;
    QPointer<QgsLayoutViewTool> m_moveItemContentTool;
    QPointer<QgsLayoutViewTool> m_editNodesTool;

    QList<QPointer<QDockWidget>> m_extraDocks;
    bool m_atlasPreviewEnabled = false;
    bool m_embedded = false;
    QList<QPointer<QAction>> m_embeddedShortcutActions;
    QList<QPointer<QAction>> m_embeddedAttachedActions;

    QgsLayoutDesignerInterface::ExportResults *m_lastExportResults = nullptr;
};
