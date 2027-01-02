// 层：视图
#pragma once

#include "domain/paleoexport.h"
#include "domain/workspace/spatialcompanionfootprint.h"
#include "ui/host/ipaleoview.h"

#include <QPointer>
#include <QString>
#include <QWidget>

#include <functional>
#include <memory>

class SelectionContext;
class WellSectionPanel;

namespace paleo::workspace {
class ViewLinkageHub;
}

struct WellSectionViewHooks {
  QPointer<SelectionContext> selection;
  QPointer<paleo::workspace::ViewLinkageHub> linkageHub;
  std::function<void(class WellSectionView *)> onViewCreated;
  std::function<bool(WellSectionPanel *, const QString &sectionId)> loadSection;
  // 模型井（数据模型数值井号）→ catalog 实体井 id；空 = 未解析到（叠加报错）。
  std::function<QString(qlonglong modelWellId)> resolveModelWellId;
};

// 多实例连井剖面视图（实现 IPaleoView，可嵌入原生 DockHost 分屏与主标签页）。
// 直接复用既有 WellSectionPanel，接入 hover 读数广播、井选择联动与视图状态持久化。
class PALEO_DOMAIN_UI_WELLS_EXPORT WellSectionView final
    : public QWidget,
      public paleo::workspace::IPaleoView {
  Q_OBJECT
public:
  explicit WellSectionView(const QString &instanceId,
                           WellSectionViewHooks hooks = {},
                           QWidget *parent = nullptr);
  ~WellSectionView() override;

  WellSectionPanel *panel() const { return m_panel; }
  void setEmbeddedToolbarVisible(bool visible);
  bool isEmbeddedToolbarVisible() const;
  void publishCompanionFootprint();
  QString boundSectionId() const { return m_sectionId; }
  void setCompanionVisualState(paleo::workspace::CompanionVisualState state);
  paleo::workspace::CompanionVisualState companionVisualState() const { return m_visualState; }

  // IPaleoView contract
  QString viewInstanceId() const override { return m_instanceId; }
  QString viewTypeId() const override;
  QWidget *widget() const override { return const_cast<WellSectionView *>(this); }
  QWidget *createContextToolWidget(QWidget *parent) override;
  paleo::workspace::DataItemRef primaryItem() const override { return m_primaryItem; }
  QList<paleo::workspace::DataItemRef> boundItems() const override;
  paleo::VoidResult bindPrimary(const paleo::workspace::DataItemRef &item) override;
  paleo::VoidResult addOverlayItem(const paleo::workspace::DataItemRef &item) override;
  bool removeOverlayItem(const paleo::workspace::DataItemRef &item) override;
  QString title() const override;
  // #1650：编辑即时落库，仅当保存失败时置脏——脏视图关闭前由壳层询问
  // 重试/放弃，不再固定 false/true 放行静默丢失。
  bool isDirty() const override { return m_editsDirty; }
  bool mayClose() override { return !m_editsDirty; }
  void setEditsDirty(bool dirty) { m_editsDirty = dirty; }
  paleo::workspace::ViewStatusReadout statusReadout() const override { return m_statusReadout; }
  paleo::workspace::LinkageChannel linkageChannel() const override { return m_channel; }
  void setLinkageChannel(paleo::workspace::LinkageChannel channel) override;
  void onLinkageEvent(const paleo::workspace::ViewLinkageEvent &event) override;
  QVariantMap saveViewState() const override;
  paleo::VoidResult restoreViewState(const QVariantMap &state) override;

signals:
  void statusReadoutChanged(const paleo::workspace::ViewStatusReadout &readout);
  void titleChanged(const QString &title);

private:
  void wirePanelSignals();
  void refreshMetricsReadout();

  QString m_instanceId;
  WellSectionViewHooks m_hooks;
  paleo::workspace::DataItemRef m_primaryItem;
  QList<paleo::workspace::DataItemRef> m_overlayItems;
  QString m_sectionId;
  paleo::workspace::CompanionVisualState m_visualState = paleo::workspace::CompanionVisualState::Active;
  WellSectionPanel *m_panel = nullptr;
  bool m_editsDirty = false;
  paleo::workspace::LinkageChannel m_channel = paleo::workspace::LinkageChannel::A;
  paleo::workspace::ViewStatusReadout m_statusReadout;
};

PALEO_DOMAIN_UI_WELLS_EXPORT std::shared_ptr<paleo::workspace::IPaleoViewFactory>
createWellSectionViewFactory(WellSectionViewHooks hooks = {});
