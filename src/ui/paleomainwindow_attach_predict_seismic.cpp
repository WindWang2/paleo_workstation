// 层：视图
// 预测页地震相 DS 发布（自 attachPredictPage 拆出，控 file_budget 函数体规模）。
// 本 TU 禁止直连 qgs* / Qgs 符号（qgis-spread / qgs-audit 只缩不涨）；
// MessageLog 仍由 attach_predict.cpp（已在基线）承接。
#include "paleomainwindow.h"
#include "paleomainwindow_impl.h"

#include "../qgis/qgisprojectservice.h"
#include "../workflow/seismicresultpublisher.h"

#include "../workflow/workflows.h"
#include "pages/pagepanels.h"
#include "../linkage/unitselectionbridge.h"

#include <QLabel>
#include <QStatusBar>
#include "../workflow/mamcltool.h"
#include <QVariantMap>
#include "paleonotify.h"

void PaleoMainWindow::publishSeismicMaskAggregate(PredictPage *page, PredictionWorkflow *workflow,
                                                  const QVariantMap &params)
{
  const auto binding = paleo::strat::bindAnalysis(m_impl->m_selection);
  const auto feedback = publishSeismicAggregate(workflow ? workflow->projectDir() : QString(), binding.unit, params);
  if (page)
    page->showStatus(feedback.message);
  if (feedback.ok) paleo::ui::PaleoNotify::statusHint(this, feedback.message, 8000);
}

void PaleoMainWindow::setMamclTool(MamclTool *tool)
{
  m_impl->m_mamclTool = tool;
}

void PaleoMainWindow::attachPredictPageTools(PredictPage *predictPage, PredictionWorkflow *pred)
{
  if (!predictPage)
    return;

  if (m_impl->m_mamclTool) {
    connect(predictPage, &PredictPage::mamclLaunchRequested, m_impl->m_mamclTool, &MamclTool::open);
  } else {
    connect(predictPage, &PredictPage::mamclLaunchRequested, this, [this, predictPage] {
      predictPage->showStatus(tr("MAMCL 服务未注入，无法启动"));
    });
  }
  connect(predictPage, &PredictPage::wellFaciesPanelRequested, this, [this, predictPage] {
    showPage(QStringLiteral("data"));
    const QString hint = tr("已切到「数据管理」：在数据列表中打开一口井的综合显示，"
                            "在测井相面板选择模型、检查输入并运行预测");
    predictPage->showStatus(hint);
    paleo::ui::PaleoNotify::statusHint(this, hint, 10000);
  });
  connect(predictPage, &PredictPage::seismicMaskPublishRequested, this,
          [this, pred, predictPage](const QVariantMap &params) {
            publishSeismicMaskAggregate(predictPage, pred, params);
          });
  if (m_impl->m_mamclTool) {
    connect(m_impl->m_mamclTool, &MamclTool::busyChanged, predictPage, &PredictPage::setMamclBusy);
    connect(m_impl->m_mamclTool, &MamclTool::statusMessage, predictPage, [predictPage](const QString &msg) {
      predictPage->showStatus(msg);
    });
    // QgsMessageLog 接线留在 attach_predict.cpp（基线内 TU），避免本文件新增 Qgs 散布。
    connect(m_impl->m_mamclTool, &MamclTool::launchFinished, predictPage, [predictPage](bool ok, const QString &msg) {
      predictPage->showStatus(msg);
      Q_UNUSED(ok);
    });
  }
}
