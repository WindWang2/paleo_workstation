// 层：视图
#pragma once

#include "domain/paleoexport.h"
#include "domain/workspace/dataitemref.h"
#include "domain/workspace/viewlayoutnode.h"
#include "domain/workspace/viewlinkageevent.h"

#include <QHash>
#include <QPointer>
#include <QString>
#include <QWidget>
#include <Qt>

#include <functional>

namespace paleo::docking {
class DockHost;
}

class DragSplitOverlay;
class LinkageChannelPill;
class QLabel;
class QStackedWidget;
class QTabBar;
class QToolButton;
class QVBoxLayout;

// Composite multi-view tab rendered from a serializable ViewLayoutNode binary split tree.
// Features 24px pane headers with 2px focus top-bar, maximize/restore, lossless narrow-width
// degradation (<780px), and zero-animation drag-overlay / edge-split drop zones.
class PALEO_DOMAIN_UI_WELLS_EXPORT CompositeViewTab final : public QWidget {
  Q_OBJECT
public:
  static constexpr int kNarrowCollapseWidth = 780;
  static constexpr int kPaneHeaderHeight = 24;
  static constexpr const char *kDataItemMimeType = "application/x-paleo-dataitem";

  using PaneWidgetFactory =
      std::function<QWidget *(const paleo::workspace::ViewLayoutNode &leaf, QWidget *parent)>;
  using OverlayCompatibilityChecker = std::function<bool(
      const QString &viewTypeId, const paleo::workspace::DataItemRef &item, const QString &assetType)>;
  using PaneCloseGuard = std::function<bool(const QString &instanceId, QWidget *content)>;

  explicit CompositeViewTab(QWidget *parent = nullptr);
  ~CompositeViewTab() override = default;

  void loadLayout(const paleo::workspace::ViewLayoutNode &root, PaneWidgetFactory factory);
  bool splitPane(const QString &targetInstanceId,
                 Qt::Orientation orientation,
                 bool insertBefore,
                 const paleo::workspace::ViewLayoutNode &newLeaf,
                 PaneWidgetFactory factory,
                 double ratio = 0.5);
  bool removePane(const QString &instanceId);
  bool swapPanes(const QString &instanceA, const QString &instanceB);

  void focusPane(const QString &instanceId);
  void toggleMaximizePane(const QString &instanceId);
  void setPaneDirty(const QString &instanceId, bool dirty);
  void setPaneChannel(const QString &instanceId, paleo::workspace::LinkageChannel channel);
  void setOverlayCompatibilityChecker(OverlayCompatibilityChecker checker);
  void setPaneCloseGuard(PaneCloseGuard guard);
  bool canClosePane(const QString &instanceId) const;
  bool canCloseAllPanes() const;

  QString focusedPaneId() const { return m_focusedPaneId; }
  bool isMaximized() const { return !m_maximizedPaneId.isEmpty(); }
  bool isNarrowDegraded() const { return m_narrowMode; }
  paleo::workspace::ViewLayoutNode currentLayout() const { return m_layout; }
  QWidget *paneContent(const QString &instanceId) const;
  QString paneTitle(const QString &instanceId) const;

  struct ExtractedPane {
    QString instanceId;
    QString viewTypeId;
    QString title;
    paleo::workspace::LinkageChannel channel = paleo::workspace::LinkageChannel::A;
    QWidget *content = nullptr;
  };
  // 剥离全部子视图控件以便迁移为原生 DockHost 一等公民分屏组（不销毁子视图控件）。
  QList<ExtractedPane> takePanesForNativeDock();

signals:
  void focusedPaneChanged(const QString &instanceId,
                          const QString &viewTypeId,
                          const QString &title,
                          paleo::workspace::LinkageChannel channel);
  void paneChannelChanged(const QString &instanceId, paleo::workspace::LinkageChannel channel);
  void paneClosed(const QString &instanceId);
  void layoutChanged();
  void dataItemOverlayDropped(const QString &paneId, const paleo::workspace::DataItemRef &item);
  void dataItemSplitDropped(const QString &paneId,
                            Qt::Orientation orientation,
                            bool insertBefore,
                            const paleo::workspace::DataItemRef &item);

protected:
  void resizeEvent(QResizeEvent *event) override;
  bool eventFilter(QObject *watched, QEvent *event) override;

private:
  struct PaneFrame {
    QString instanceId;
    QString viewTypeId;
    QString baseTitle;
    bool dirty = false;
    paleo::workspace::LinkageChannel channel = paleo::workspace::LinkageChannel::A;
    QPointer<QWidget> container;
    QPointer<QWidget> header;
    QPointer<QLabel> titleLabel;
    QPointer<LinkageChannelPill> channelPill;
    QPointer<QToolButton> maxButton;
    QPointer<QToolButton> closeButton;
    QPointer<QWidget> content;
    QPointer<DragSplitOverlay> overlay;
  };

  PaneFrame createPaneFrame(const paleo::workspace::ViewLayoutNode &leaf,
                            const PaneWidgetFactory &factory);
  void rebuildPresentation();
  void detachAllPaneContainers();
  QString populateDockHost(const paleo::workspace::ViewLayoutNode &node,
                           const QString &refId,
                           int sideValue);
  void syncHeaderDecorations();
  void updateNarrowState();
  void clearPaneEntry(const QString &instanceId);
  void handlePaneDropMove(PaneFrame *pane, const QPoint &pos, const QByteArray &mimePayload);
  void handlePaneDrop(PaneFrame *pane, const QPoint &pos, const QByteArray &mimePayload);

  paleo::workspace::ViewLayoutNode m_layout;
  bool m_hasLayout = false;
  QHash<QString, PaneFrame> m_panes;
  QString m_focusedPaneId;
  QString m_maximizedPaneId;
  bool m_narrowMode = false;

  QStackedWidget *m_modeStack = nullptr;
  QWidget *m_splitPage = nullptr;
  QVBoxLayout *m_splitPageLayout = nullptr;
  paleo::docking::DockHost *m_splitHost = nullptr;
  QWidget *m_maxPage = nullptr;
  QVBoxLayout *m_maxPageLayout = nullptr;
  QWidget *m_narrowPage = nullptr;
  QTabBar *m_narrowTabs = nullptr;
  QStackedWidget *m_narrowStack = nullptr;
  OverlayCompatibilityChecker m_overlayChecker;
  PaneCloseGuard m_paneCloseGuard;
};
