// 层：视图
#pragma once

#include "domain/paleoexport.h"
#include "domain/workspace/viewlinkageevent.h"
#include "ui/chrome/workbenchinspector.h"

#include <QHash>
#include <QPointer>
#include <QString>
#include <QWidget>

class QLabel;
class QPushButton;
class QToolButton;
class QVBoxLayout;

// WorkspaceInspectorPanel — unified right-drawer "检查器" panel.
// Follows DESIGN.md (2026-10-23) 3-section hierarchy:
//   1. Identity summary (title + muted guidance)
//   2. High-frequency active view & geological selection properties
//   3. Collapsible "更多详情与核验" section (default collapsed)
class PALEO_DOMAIN_UI_WELLS_EXPORT WorkspaceInspectorPanel : public QWidget,
                                                             public paleo::chrome::IInspectorProvider {
  Q_OBJECT
public:
  explicit WorkspaceInspectorPanel(QWidget *parent = nullptr);

  void setActiveViewContext(const QString &viewTypeId, const QString &viewTitle,
                            const QString &instanceId,
                            paleo::workspace::LinkageChannel channel,
                            int channelPeerCount, bool readOnly);
  void setGeologicalSelection(const QString &horizon, const QString &unitDisplayName,
                              const QString &wellId, const QString &layerId);
  void registerViewExtensionWidget(const QString &viewTypeId, QWidget *widget);
  QString activeViewTypeId() const { return m_activeViewTypeId; }

  bool isMoreExpanded() const;
  QWidget *inspectorWidget() override { return this; }
  QString title() const override { return summaryTitle(); }

  QString summaryTitle() const;
  QString viewValueText() const;
  QString horizonValueText() const;
  QString wellValueText() const;

signals:
  void locateOnMapRequested();
  void openDataGraphRequested();

private:
  void refreshSummary();
  void syncExtensionVisibility();

  QLabel *m_titleLabel = nullptr;
  QLabel *m_subtitleLabel = nullptr;

  QLabel *m_viewValueLabel = nullptr;
  QLabel *m_channelValueLabel = nullptr;
  QLabel *m_horizonValueLabel = nullptr;
  QLabel *m_unitValueLabel = nullptr;
  QLabel *m_wellValueLabel = nullptr;
  QLabel *m_layerValueLabel = nullptr;
  QLabel *m_readOnlyValueLabel = nullptr;

  QWidget *m_extensionHost = nullptr;
  QVBoxLayout *m_extensionLayout = nullptr;
  QHash<QString, QPointer<QWidget>> m_extensions;
  QString m_activeViewTypeId;

  QToolButton *m_moreToggle = nullptr;
  QWidget *m_moreBody = nullptr;
  QLabel *m_instanceIdLabel = nullptr;
  QLabel *m_viewTypeIdLabel = nullptr;
  QLabel *m_channelPeersLabel = nullptr;
  QPushButton *m_locateBtn = nullptr;
  QPushButton *m_graphBtn = nullptr;

  QString m_viewTitle;
  QString m_horizon;
  QString m_unit;
  QString m_wellId;
  QString m_layerId;
};
