// 层：视图
#pragma once

#include "domain/paleoexport.h"

#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>

class QTreeWidget;
class ViewOutlineHost;

namespace paleo::seismicobj {
class SeismicSectionObjectController;
}

namespace seismic {

class SeismicSectionCanvas;

// 驱动左侧「视图内容」大纲树显示地震剖面的 7 组真实可勾选图元：
// 振幅底图 / 地层交线 / 投影井道 / 断层棒 / 点位标注 / 区间标注 / 相交剖面。
class PALEO_DOMAIN_UI_SEISMIC_EXPORT SeismicSectionOutlineController final : public QObject {
  Q_OBJECT
public:
  using CanvasResolver = std::function<SeismicSectionCanvas *()>;
  using SectionIdResolver = std::function<QString()>;

  SeismicSectionOutlineController(ViewOutlineHost *host,
                                  paleo::seismicobj::SeismicSectionObjectController *controller,
                                  CanvasResolver activeCanvasResolver,
                                  SectionIdResolver activeSectionIdResolver,
                                  QObject *parent = nullptr);
  ~SeismicSectionOutlineController() override;

  void populateTree(QTreeWidget *tree) const;

signals:
  void intersectionJumpRequested(const QString &otherSectionId);

private:
  void scheduleRefresh();
  void onItemCheckedChanged(const QString &viewTypeId, const QString &itemKey, bool checked);
  void onItemClicked(const QString &viewTypeId, const QString &itemKey);
  void onItemDoubleClicked(const QString &viewTypeId, const QString &itemKey);
  QString resolveSectionId() const;

  QPointer<ViewOutlineHost> m_host;
  QPointer<paleo::seismicobj::SeismicSectionObjectController> m_controller;
  CanvasResolver m_canvasResolver;
  SectionIdResolver m_sectionIdResolver;
  bool m_refreshQueued = false;
};

} // namespace seismic
