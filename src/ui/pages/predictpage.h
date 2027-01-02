// 层：视图
#pragma once
#include "domain/paleoexport.h"
#include "domain/result.h"
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QWidget>

class PredictionWorkflow;
class QgisLayerService;
class QShowEvent;
class QVBoxLayout;

// ui/pages/predictpage.h — ①智能预测页（自 pagepanels 拆出，公共形状不变：
// objectName/信号签名/ctor 签名全保留）。
// 层：视图
// ①智能预测 — predict type + horizon + algorithm selection, schema-driven
// parameter form, task-shaped run (busy/cancel/progress) and a per-horizon
// history list of declared prediction results.
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT PredictPage : public QWidget
{
  Q_OBJECT
  public:
    PredictPage(PredictionWorkflow *wf, QgisLayerService *layers, QWidget *parent = nullptr);
    void setHorizons(const QStringList &horizons);
    void setAlgorithms(const QStringList &algIds);
    // 壳在 activeUnitChanged 时刷新（层段与历史层位下拉独立）。
    void refreshHistory();                             // historyList ← manifest 当前分析键声明
    // 预测专项 P0：准备检查（predictReadinessLabel + runButton 可用性/原因）。
    // 只判页面真实掌握的事实（层段选择/算法/类型/运行库/输入映射），数据级校验
    // 仍由 workflow 在运行时做——不另立一套与推理不一致的规则。
    void updateReadiness();
    void showStatus(const QString &message);
    void setOnnxGridCaption(const QString &message);
    // 按英文 stable id 选择预测类型（sedimentary_facies/seismic_facies/well_log_facies）；
    // 未知 id 返回 false 且不改当前选择。
    bool selectPredictionType(const QString &typeId);

  public slots:
    // m2(A) 任务化运行：busy=true → 运行禁用（带 reason tooltip）+ 取消按钮
    // + 进度条；updateProgress 收任务池回传的百分比（无进度回调的算法停在 0，
    // 不伪造进度）。
    void setRunBusy(bool busy);
    void updateProgress(int percent);
    // MAMCL 外部工具：busy=环境准备中（按钮置灰 + reason tooltip），启动结果
    // 文案由壳写 statusLabel。
    void setMamclBusy(bool busy);

  signals:
    void runRequested(const QString &horizon, const QString &algorithmId, const QVariantMap &params);
    // 取消按钮（协作式：worker 无法中断的部分由壳如实呈现）。
    void runCancelRequested();
    // 历史结果行「显示」→ 壳 instantiate + 图层树勾选 + zoomToLayer。
    void showResultRequested(const QString &layerId);
    // 外部工具「地震多属性智能分析 (MAMCL)」→ 壳走 MamclTool 编排启动。
    void mamclLaunchRequested();
    // 预测专项：测井相预测在测井相面板执行；主入口的「前往测井相面板」。
    void wellFaciesPanelRequested();
    // 地震相：切片投票 → 层段综合发布（Slice≠Interval；Interval 强制策略+覆盖率）。
    void seismicMaskPublishRequested(const QVariantMap &params);

  protected:
    void showEvent(QShowEvent *event) override;

  private:
    bool m_historyPending = false;
    bool m_replacingHorizons = false;
    QVBoxLayout *buildOnnxAdvanced(QWidget *parent, QVBoxLayout *into, QWidget **body);
    void buildReadinessRow(QVBoxLayout *lay);
    void buildMamclRow(QVBoxLayout *lay);
    QVariantMap parseInputParams();                    // onnx:* 三控件（行为不变）
    void rebuildSchemaForm();                          // paramsFormArea 按算法 schema 重建
    bool collectSchemaParams(QVariantMap *out);        // schema 控件 → QVariantMap
    void setOnnxAdvancedExpanded(bool expanded);
    void setupSeismicMaskChrome(QVBoxLayout *lay);
    void syncSeismicMaskChrome();
    paleo::VoidResult collectSeismicMaskParams(QVariantMap *params);
};
