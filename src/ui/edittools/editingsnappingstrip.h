// 层：视图
#pragma once

#include "domain/paleoexport.h"
#include "../../qgis/qgistopologyguard.h"

#include <QList>
#include <QPointer>
#include <QString>
#include <QWidget>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QMenu;
class QToolButton;
class QgisSnappingService;

// 32px 上下文磁吸与拓扑条：挂在主地图画布上方，只通过封装服务读写状态。
class PALEO_DOMAIN_UI_WELLS_EXPORT EditingSnappingStrip final : public QWidget
{
  Q_OBJECT
public:
  explicit EditingSnappingStrip(QWidget *parent = nullptr);
  ~EditingSnappingStrip() override;

  void bindServices(QgisSnappingService *snappingSvc, QgisTopologyGuard *topologyGuard);
  void setActiveLayerId(const QString &layerId);
  void setUserInputWidget(QWidget *widget);
  void refreshFromServices();

  QString activeLayerId() const { return m_activeLayerId; }

signals:
  void topologicalToggled(bool enabled);
  void topologyIssuesFound(const QString &layerId,
                           const QList<paleo::editing::TopologyIssue> &issues);

protected:
  void paintEvent(QPaintEvent *event) override;

private:
  void buildUi();
  void rebuildSnapLayersMenu();
  void rebuildAvoidLayersMenu();
  void syncTypesMenu();
  void syncFromSnappingService();
  void syncFromTopologyGuard();
  void updateIssueBadge(int count, bool checked);
  void syncInspectButton();

  QPointer<QgisSnappingService> m_snappingSvc;
  QPointer<QgisTopologyGuard> m_topologyGuard;
  QString m_activeLayerId;

  QToolButton *m_snapBtn = nullptr;
  QComboBox *m_scopeCombo = nullptr;
  QToolButton *m_layersBtn = nullptr;
  QMenu *m_layersMenu = nullptr;
  QToolButton *m_typesBtn = nullptr;
  QMenu *m_typesMenu = nullptr;
  QDoubleSpinBox *m_tolSpin = nullptr;
  QComboBox *m_unitCombo = nullptr;
  QToolButton *m_tracingBtn = nullptr;
  QToolButton *m_topoBtn = nullptr;
  QComboBox *m_avoidCombo = nullptr;
  QToolButton *m_avoidLayersBtn = nullptr;
  QMenu *m_avoidLayersMenu = nullptr;
  QToolButton *m_inspectBtn = nullptr;
  QLabel *m_issueBadge = nullptr;
  QPointer<QWidget> m_userInputWidget;
};
