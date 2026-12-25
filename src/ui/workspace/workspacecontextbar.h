// 层：视图
#pragma once

#include "domain/paleoexport.h"
#include "domain/workspace/viewlinkageevent.h"

#include <QHash>
#include <QPointer>
#include <QString>
#include <QWidget>

class QHBoxLayout;
class QLabel;
class QStackedWidget;
class LinkageChannelPill;

namespace paleo::workspace {
class IPaleoView;
} // namespace paleo::workspace

// Single global Row 3 contextual toolbar strip sitting directly beneath workspaceDocumentStrip.
// Hosts the focused view's badge, optional cached view tool widget, shared stratigraphic selector,
// and read-only / editing mode pill without duplicating toolbars across split panes.
class PALEO_DOMAIN_UI_WELLS_EXPORT WorkspaceContextBar final : public QWidget {
  Q_OBJECT
public:
  explicit WorkspaceContextBar(QWidget *parent = nullptr);

  void setStratigraphicBar(QWidget *bar);
  void setProjectReadOnly(bool readOnly);
  void setLinkageChannel(paleo::workspace::LinkageChannel channel);
  void selectLinkageChannel(paleo::workspace::LinkageChannel channel);
  void setActiveContext(const QString &viewTypeId,
                        const QString &viewLabel,
                        bool showStratigraphicContext,
                        bool editing = false,
                        paleo::workspace::IPaleoView *activeView = nullptr);
  void clearCachedViewTools(const QString &viewInstanceId);
  void setSuppressedByShell(bool suppressed);

  bool isStratigraphicBarVisible() const;
  QString activeViewTypeId() const { return m_activeViewTypeId; }

signals:
  void linkageChannelSelected(paleo::workspace::LinkageChannel channel);

protected:
  bool eventFilter(QObject *watched, QEvent *event) override;

private:
  void updateModePill();
  void updateBarVisibility();
  void syncHeightConstraint();
  void applyViewBadgeStyle();
  void applyModePillStyle(bool readOnly, bool editing);

  QHBoxLayout *m_layout = nullptr;
  QLabel *m_viewBadge = nullptr;
  QStackedWidget *m_toolsStack = nullptr;
  QPointer<QWidget> m_stratBar;
  QWidget *m_spacer = nullptr;
  QLabel *m_modePill = nullptr;
  LinkageChannelPill *m_channelPill = nullptr;
  QHash<QString, QPointer<QWidget>> m_cachedTools;
  QString m_activeViewTypeId;
  bool m_readOnly = false;
  bool m_editing = false;
  bool m_suppressedByShell = false;
};
