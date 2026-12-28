// 层：视图
#pragma once

#include "chromeprimitives.h"
#include "domain/workspace/viewlinkageevent.h"

#include <QHash>
#include <QList>
#include <QPointer>
#include <QString>

class QAction;
class QHBoxLayout;
class QMenu;
class QScrollArea;
class QStackedWidget;
class QToolButton;

namespace paleo::workspace {
class IPaleoView;
} // namespace paleo::workspace

namespace paleo::chrome {

class PALEO_UI_KIT_EXPORT WorkbenchContextToolbar final : public ChromePanel {
  Q_OBJECT
public:
  explicit WorkbenchContextToolbar(QWidget *parent = nullptr);

  void rebuildCommands(const WorkbenchCommandBridge &bridge);
  void syncCommandStates(const WorkbenchCommandBridge &bridge);

  void setStratigraphicWidget(QWidget *widget);
  void setViewContext(const QString &moduleId, const QString &viewTypeId, bool showSpatial);
  void setActiveViewTools(const QString &viewTypeId, paleo::workspace::IPaleoView *activeView);
  void clearCachedViewTools(const QString &viewInstanceId);
  void setEditState(bool editing, bool readOnly);
  void setLinkageChannel(paleo::workspace::LinkageChannel channel);

  bool isSpatialSlotVisible() const;
  bool isEditToolsVisible() const;
  bool isEditing() const { return m_editing; }
  bool isViewToolsVisible() const;
  QList<QAction *> surfaceActions() const { return m_actions; }
  QList<QAction *> editModeOnlyActions() const { return m_editOnlyActions; }

signals:
  void linkageChannelSelected(paleo::workspace::LinkageChannel channel);
  void editModeToggleRequested();

protected:
  void resizeEvent(QResizeEvent *event) override;
  void changeEvent(QEvent *event) override;

private:
  void syncLeftHostSize();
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
  void syncEditCapsule();
  void syncChannelChrome();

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
  QToolButton *m_moreBtn = nullptr;
  QMenu *m_moreMenu = nullptr;

  ChromeCapsule *m_editCapsule = nullptr;
  QToolButton *m_channelBtn = nullptr;
  QMenu *m_channelMenu = nullptr;
  QToolButton *m_outputBtn = nullptr;
  QMenu *m_outputMenu = nullptr;

  QList<QAction *> m_actions;
  QList<QAction *> m_editOnlyActions;
  WorkbenchCommandBridge m_bridge;
  QString m_moduleId = QStringLiteral("data");
  QString m_viewTypeId;
  bool m_showSpatial = true;
  bool m_editing = false;
  bool m_readOnly = false;
  paleo::workspace::LinkageChannel m_channel = paleo::workspace::LinkageChannel::A;
};

} // namespace paleo::chrome
