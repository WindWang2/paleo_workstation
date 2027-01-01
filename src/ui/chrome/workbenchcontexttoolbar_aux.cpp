// 层：视图
// workbenchcontexttoolbar_aux — 工具栏辅助按钮可见性同步（拆分自 workbenchcontexttoolbar.cpp）。
#include "workbenchcontexttoolbar.h"

#include <QToolButton>

namespace paleo::chrome {
namespace {
constexpr int kToolBtnSize = 24;
}

void WorkbenchContextToolbar::syncMapAuxButtonsVisibility() {
  const QString mod = (m_moduleId == QLatin1String("constraint")) ? QStringLiteral("predict")
                      : (m_moduleId == QLatin1String("validate")) ? QStringLiteral("compose")
                      : m_moduleId.isEmpty()                      ? QStringLiteral("data")
                                                                  : m_moduleId;
  const bool isData = mod == QLatin1String("data");
  const bool isPredict = mod == QLatin1String("predict");
  const bool isSeismic = mod == QLatin1String("seismic");
  const bool isCompose = mod == QLatin1String("compose");
  const bool showEdit = !m_readOnly && m_editing && mod != QLatin1String("correlation");
  if (m_dataStageHost) m_dataStageHost->setVisible(!showEdit && isData);
  if (m_dataMaximizeBtn) m_dataMaximizeBtn->setVisible(!showEdit && isData);
  if (m_predictStageHost) m_predictStageHost->setVisible(!showEdit && isPredict);
  if (m_constraintMenuBtn) m_constraintMenuBtn->setVisible(!showEdit && isPredict);
  if (m_seismicStageHost) m_seismicStageHost->setVisible(!showEdit && isSeismic);
  if (m_seismicSectionBtn) m_seismicSectionBtn->setVisible(!showEdit && (isSeismic || isCompose));
  if (m_sourceSinkMenuBtn) m_sourceSinkMenuBtn->setVisible(isCompose);
  if (m_composeChainMenuBtn) m_composeChainMenuBtn->setVisible(!showEdit && isCompose);
  if (m_referenceMenuBtn) m_referenceMenuBtn->setVisible(isCompose);
  if (m_historyMenuBtn) m_historyMenuBtn->setVisible(!showEdit && isCompose);
  if (m_mapActionDivider) m_mapActionDivider->setVisible(true);
  if (m_mapMenuDivider)
    m_mapMenuDivider->setVisible(!showEdit && ((isCompose && (m_composeChainMenuBtn || m_historyMenuBtn)) ||
                                               (isPredict && m_constraintMenuBtn)));
  if (m_attrTableBtn) m_attrTableBtn->setVisible(!showEdit);
  if (m_editModeBtn) {
    m_editModeBtn->setVisible(isCompose || showEdit);
    if (!m_editModeBtn->icon().isNull()) {
      if (showEdit) {
        m_editModeBtn->setToolButtonStyle(Qt::ToolButtonIconOnly);
        m_editModeBtn->setFixedSize(kToolBtnSize, kToolBtnSize);
      } else {
        m_editModeBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        m_editModeBtn->setMinimumWidth(0); m_editModeBtn->setMaximumWidth(QWIDGETSIZE_MAX);
        m_editModeBtn->setFixedHeight(kToolBtnSize);
      }
    }
  }
}

} // namespace paleo::chrome
