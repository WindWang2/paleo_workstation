// 层：视图
#pragma once

#include "domain/paleoexport.h"

#include <QPointer>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QPushButton;
class QSpinBox;
class QToolButton;
class QVBoxLayout;
class ViewOutlineHost;
class WorkspaceDockDocuments;
class WorkspaceInspectorPanel;

namespace paleo::workspace
{
class IPaleoView;
}

namespace WellComposite
{

class WellCompositePanel;

// 右侧检查器「属性」页单井综合柱状图配置扩展（模板/图头/当前道填充与折返/岩石物理参数）
class PALEO_DOMAIN_UI_WELLS_EXPORT WellCompositeInspectorWidget : public QWidget
{
  Q_OBJECT
public:
  explicit WellCompositeInspectorWidget(QWidget *parent = nullptr);

  void setTargetPanel(WellCompositePanel *panel);
  WellCompositePanel *targetPanel() const;
  void syncFromPanel();

private:
  void buildUi();
  void buildTemplateSection(QVBoxLayout *root);
  void buildTrackSection(QVBoxLayout *root);
  void buildPetroSection(QVBoxLayout *root);
  void wireSignals();
  void syncTrackControls();
  void applyPetroParams();

  QPointer<WellCompositePanel> m_panel;
  QMetaObject::Connection m_layoutConn;
  QMetaObject::Connection m_templateConn;
  QMetaObject::Connection m_destroyConn;
  bool m_syncing = false;

  QComboBox *m_cboTemplate = nullptr;
  QCheckBox *m_chkHeader = nullptr;
  QCheckBox *m_chkFeet = nullptr;
  QToolButton *m_btnAddTrack = nullptr;

  QComboBox *m_cboTrack = nullptr;
  QCheckBox *m_chkVisible = nullptr;
  QCheckBox *m_chkPrint = nullptr;
  QSpinBox *m_spinWidth = nullptr;
  QWidget *m_curveBox = nullptr;
  QComboBox *m_cboFillMode = nullptr;
  QDoubleSpinBox *m_spinBaseline = nullptr;
  QCheckBox *m_chkWrap = nullptr;
  QComboBox *m_cboGrid = nullptr;
  QPushButton *m_btnDetailCfg = nullptr;

  QDoubleSpinBox *m_spinGrMin = nullptr;
  QDoubleSpinBox *m_spinGrMax = nullptr;
  QDoubleSpinBox *m_spinRw = nullptr;
  QDoubleSpinBox *m_spinM = nullptr;
  QDoubleSpinBox *m_spinN = nullptr;
};

PALEO_DOMAIN_UI_WELLS_EXPORT void wireWellCompositeLiveOutline(
    ViewOutlineHost *host, WorkspaceDockDocuments *docs, QObject *ctx);

PALEO_DOMAIN_UI_WELLS_EXPORT void syncWellCompositeInspector(
    WorkspaceInspectorPanel *inspectorPanel, paleo::workspace::IPaleoView *activeView);

} // namespace WellComposite
