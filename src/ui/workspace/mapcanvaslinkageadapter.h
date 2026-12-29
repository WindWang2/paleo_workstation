// 层：视图
#pragma once

#include "domain/paleoexport.h"
#include "domain/workspace/viewlinkageevent.h"

#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <functional>

namespace paleo::workspace {
class ViewLinkageHub;
}

// 统一主平面图（surface.compose）联动适配器（不直连 qgs*，通过纯回调接入主窗口）。
// 负责将 LocationFocus（高亮/越界居中）、SelectionSync（井选中）、StratigraphicContext（当前层位）
// 与 ViewportSync 双向桥接到主平面图与 ViewLinkageHub，并内置回环抑制。
class PALEO_DOMAIN_UI_WELLS_EXPORT MapCanvasLinkageAdapter final : public QObject {
  Q_OBJECT
public:
  struct Hooks {
    std::function<void(double x, double y, const QString &crs, bool panOnlyIfOutside)> onHighlightPoint;
    std::function<void(const QStringList &wellIds)> onSelectWells;
    std::function<void(const QString &horizon)> onActiveHorizonChanged;
    std::function<void(double minX, double minY, double maxX, double maxY, const QString &crs)> onSyncExtent;
  };

  explicit MapCanvasLinkageAdapter(paleo::workspace::ViewLinkageHub *hub,
                                   const QString &endpointId,
                                   paleo::workspace::LinkageChannel defaultChannel,
                                   Hooks hooks,
                                   QObject *parent = nullptr);
  ~MapCanvasLinkageAdapter() override;

  QString endpointId() const { return m_endpointId; }
  void handleEvent(const paleo::workspace::ViewLinkageEvent &event);
  void publishPointFocus(double worldX, double worldY, const QString &crs = {});
  void publishWellSelection(const QStringList &wellIds);
  void publishActiveHorizon(const QString &horizon);

private:
  QPointer<paleo::workspace::ViewLinkageHub> m_hub;
  QString m_endpointId;
  Hooks m_hooks;
  bool m_applyingRemote = false;
};
