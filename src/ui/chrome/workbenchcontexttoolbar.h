// 层：视图
#pragma once

#include "chromeprimitives.h"
#include "domain/workspace/viewlinkageevent.h"

#include <QHash>
#include <QMetaObject>
#include <QList>
#include <QPointer>
#include <QStringList>
#include <QString>

class QAction;
class QHBoxLayout;
class QMenu;
class QScrollArea;
class QStackedWidget;
class QToolButton;

namespace paleo::workspace {
class ActiveViewTracker;
class IPaleoView;
} // namespace paleo::workspace

namespace paleo::chrome {

// ABI v3 插件扩展点：功能插件实现该接口，把自身的上下文工具控件挂入
// WorkbenchContextToolbar，而无需修改 PaleoMainWindow。
class PALEO_UI_KIT_EXPORT IContextToolbarProvider {
public:
  virtual ~IContextToolbarProvider();
  virtual QWidget *contextToolbarWidget() = 0;
  virtual QString title() const = 0;
};

class PALEO_UI_KIT_EXPORT WorkbenchContextToolbar final : public ChromePanel {
  Q_OBJECT
public:
  explicit WorkbenchContextToolbar(QWidget *parent = nullptr);
  ~WorkbenchContextToolbar() override;

  void rebuildCommands(const WorkbenchCommandBridge &bridge);
  void syncCommandStates(const WorkbenchCommandBridge &bridge);

  void setStratigraphicWidget(QWidget *widget);
  void setWorkspaceControlsWidget(QWidget *widget);
  QWidget *workspaceControlsHost() const { return m_workspaceControlsHost; }
  void setFocusMode(bool focused);
  bool isFocusMode() const { return m_focusMode; }
  void setViewContext(const QString &moduleId, const QString &viewTypeId, bool showSpatial);
  void setActiveViewTools(const QString &viewTypeId, paleo::workspace::IPaleoView *activeView);
  void clearCachedViewTools(const QString &viewInstanceId);
  void bindActiveViewTracker(paleo::workspace::ActiveViewTracker *tracker);
  paleo::workspace::ActiveViewTracker *activeViewTracker() const;
  QString activeViewId() const { return m_activeViewId; }
  void setEditState(bool editing, bool readOnly);
  void setProjectReadOnly(bool readOnly) { m_projectReadOnly = readOnly; applyEditState(); }
  void setLinkageChannel(paleo::workspace::LinkageChannel channel);
  void setLinkagePeerLabels(const QStringList &peerLabels);
  QStringList linkagePeerLabels() const { return m_linkagePeerLabels; }

  bool isSpatialSlotVisible() const;
  bool isEditToolsVisible() const;
  bool isEditing() const { return m_editing; }
  bool isViewToolsVisible() const;
  QString activeViewTypeId() const { return m_viewTypeId; }
  paleo::workspace::LinkageChannel linkageChannel() const { return m_channel; }
  QList<QAction *> surfaceActions() const { return m_actions; }
  QList<QAction *> editModeOnlyActions() const { return m_editOnlyActions; }

  // ABI v3：按稳定 providerId 注册 / 注销插件上下文工具栏提供者。提供者控件按注册
  // 顺序追加到工具栏左侧区域；提供者本身不归工具栏所有，其控件销毁时自动注销。
  bool registerContextToolbarProvider(const QString &providerId, IContextToolbarProvider *provider);
  bool unregisterContextToolbarProvider(const QString &providerId);
  bool unregisterContextToolbarProvider(IContextToolbarProvider *provider, bool widgetAlive = true);
  bool hasContextToolbarProvider(const QString &providerId) const;
  QStringList registeredContextToolbarProviderIds() const;
  QWidget *pluginToolsHost() const { return m_pluginToolsHost; }

signals:
  void linkageChannelSelected(paleo::workspace::LinkageChannel channel);
  void editModeToggleRequested();

protected:
  void resizeEvent(QResizeEvent *event) override;
  void changeEvent(QEvent *event) override;

private:
  void syncLeftHostSize();
  void initWorkspaceControlsSlot(QHBoxLayout *rootLayout);
  void syncWorkspaceControlsCompact();
  void populateWorkspaceOverflowMenu();
  void syncWorkspaceControlsDivider();
  void applyDefaultMenuIcons();
  void syncEditButtonsCompact();
  void syncMapAuxButtonsVisibility();
  void buildSpatialToolGroup(const QVector<paleo::command::CommandPlacement> &items,
                             const WorkbenchCommandBridge &bridge,
                             QHash<QString, bool> &consumed);
  void buildModuleStageGroups(const QVector<paleo::command::CommandPlacement> &items,
                              const WorkbenchCommandBridge &bridge,
                              QHash<QString, bool> &consumed);
  void buildStratigraphyToolGroup(const QVector<paleo::command::CommandPlacement> &items,
                                  const WorkbenchCommandBridge &bridge,
                                  QHash<QString, bool> &consumed);
  void buildOutputMenu(const WorkbenchCommandBridge &bridge);
  QToolButton *addCompactMenuButton(const QString &text,
                                    const QString &objName,
                                    const QList<QAction *> &actions,
                                    QHBoxLayout *lay,
                                    QWidget *parent);
  void syncFromTrackedView(const QString &viewId, paleo::workspace::IPaleoView *activeView);
  void applyEditState();
  void syncEditCapsule();
  void syncChannelChrome();
  int pluginToolbarIndex(const QString &providerId) const;
  bool unregisterContextToolbarProviderByIndex(int idx, bool widgetAlive);

  QScrollArea *m_leftScroll = nullptr;
  QWidget *m_leftHost = nullptr;
  QWidget *m_spatialSlot = nullptr;
  QHBoxLayout *m_spatialLay = nullptr;
  ChromeDivider *m_spatialDivider = nullptr;
  QPointer<QWidget> m_stratWidget;

  QWidget *m_mapToolsHost = nullptr;
  QHBoxLayout *m_mapToolsLay = nullptr;
  QPointer<QWidget> m_dataMaximizeBtn;
  QPointer<QWidget> m_dataStageHost;
  QPointer<QWidget> m_predictStageHost;
  QPointer<QWidget> m_seismicStageHost;
  QPointer<QToolButton> m_composeChainMenuBtn;
  QPointer<QToolButton> m_referenceMenuBtn;
  QPointer<QToolButton> m_editModeBtn;
  QPointer<QToolButton> m_seismicSectionBtn;
  QPointer<QToolButton> m_sourceSinkMenuBtn;
  QPointer<QWidget> m_attrTableBtn;
  QPointer<QWidget> m_mapActionDivider;
  QPointer<QWidget> m_mapMenuDivider;
  QPointer<QWidget> m_constraintMenuBtn;
  QPointer<QWidget> m_historyMenuBtn;
  QWidget *m_editToolsHost = nullptr;
  QHBoxLayout *m_editToolsLay = nullptr;
  QWidget *m_stratToolsHost = nullptr;
  QHBoxLayout *m_stratToolsLay = nullptr;
  QStackedWidget *m_viewToolsStack = nullptr;
  QHash<QString, QPointer<QWidget>> m_cachedViewTools;
  QWidget *m_pluginToolsHost = nullptr;
  QHBoxLayout *m_pluginToolsLay = nullptr;
  struct PluginToolbarEntry {
    QString providerId;
    IContextToolbarProvider *provider = nullptr;
    QPointer<QWidget> widget;
  };
  QList<PluginToolbarEntry> m_pluginToolbars;

  QToolButton *m_moreBtn = nullptr;
  QMenu *m_moreMenu = nullptr;

  ChromeDivider *m_workspaceControlsDivider = nullptr;
  QWidget *m_workspaceControlsHost = nullptr;
  QHBoxLayout *m_workspaceControlsLay = nullptr;
  QToolButton *m_workspaceOverflowBtn = nullptr;
  QMenu *m_workspaceOverflowMenu = nullptr;
  QPointer<QWidget> m_workspaceControlsWidget;
  bool m_workspaceControlsCompact = false;
  bool m_focusMode = false;

  ChromeCapsule *m_editCapsule = nullptr;
  QToolButton *m_channelBtn = nullptr;
  QMenu *m_channelMenu = nullptr;
  QToolButton *m_outputBtn = nullptr;
  QMenu *m_outputMenu = nullptr;

  QList<QAction *> m_actions;
  QList<QAction *> m_editOnlyActions;
  WorkbenchCommandBridge m_bridge;
  QString m_moduleId = QStringLiteral("data");
  QPointer<paleo::workspace::ActiveViewTracker> m_activeViewTracker;
  QMetaObject::Connection m_trackerActiveConn;
  QMetaObject::Connection m_trackerUnregConn;
  QString m_activeViewId;
  QString m_viewTypeId;
  bool m_showSpatial = true;
  bool m_editing = false;
  bool m_readOnly = false;
  bool m_baseEditing = false;
  bool m_projectReadOnly = false;
  bool m_viewSessionActive = false;
  bool m_viewEditing = false;
  bool m_viewReadOnly = false;
  paleo::workspace::LinkageChannel m_channel = paleo::workspace::LinkageChannel::A;
  QStringList m_linkagePeerLabels;
};

} // namespace paleo::chrome
