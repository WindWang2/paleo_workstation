// 层：视图
#pragma once
#include "domain/paleoexport.h"
#include "../../ai/chat/llmclient.h"
#include "../../workflow/llmdiagnosticcontract.h"
#include <QDialog>

class QCheckBox;
class QCloseEvent;
class QDialogButtonBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class LlmDiagnosticsPanel;

// ui/ai/ — 大模型配置对话框（方向62：图形化配置收编「手改 JSON + 环境变量」）。
//
// 层站位：对话框只做表单编辑 + 结构校验提示，**不落盘、不碰钥匙串**——
// 确认时发 applyRequested(表单值, 新密钥意图, 清除意图)，落盘/钥匙串/
// 应用到编排器全在宿主接 AiChatController::applyConfig（功能层编排）。
//
// 安全口径（硬约束）：
//   · 密钥字段 Password 回显；已存密钥**永不回显明文**——状态行只说
//     「已设置 / 未设置」，测试按「明文不出现在任何 label」断言。
//   · 无 QtKeychain 的构建（或 PALEO_LLM_NO_KEYCHAIN=1）密钥区整体禁用，
//     如实说明可经 PALEO_LLM_API_KEY 提供（先例：llmkeystore 降级口径）。
//   · 结构校验失败（地址/模型）不发 apply；密钥缺失允许应用——
//     助手保持禁用态并在状态行如实说明（诚实面，不冒充可用）。
//   · 异步应用期间按钮禁用（busy 态），防止重复提交；结果经
//     onApplyResult 回流，失败停留并提示，成功才关窗。
//   busy 期间 reject()/closeEvent() 一并拦截：Esc、标题栏关闭、Alt+F4
//   都不得在异步写入在途时关窗——关窗即让完成回调随对话框连接作废，
//   落成「磁盘已存、运行时未应用」的静默分叉。
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT LlmConfigDialog : public QDialog {
  Q_OBJECT
public:
  explicit LlmConfigDialog(const LlmConfig &current, QWidget *parent = nullptr);

  // 宿主回灌应用结果（controller->applyConfig 的 done 回调落脚点）。
  void onApplyResult(bool ok, const QString &error);

  // H6 诊断接缝：候选值装配（草稿字段 + 本次凭据来源判定——显式输入 /
  // 端点身份一致才沿用当前内存值 / 端点变更绝不搬运旧 key）与状态回灌。
  // 候选含本次凭据（仅内存）；诊断不落盘、不写钥匙串、不调用 applyConfig。
  paleo::chat::LlmDiagnosticCandidate buildDiagnosticCandidate() const;
  LlmDiagnosticsPanel *diagnosticsPanel() const { return m_diagnostics; }

signals:
  void pythonEnvironmentRequested();
  // 确认并通过结构校验后发出（一次提交至多一次；busy 期间再点无效）。
  // newKey 非空 = 写入新密钥；clearKey 且 newKey 空 = 清除；都空 = 不变。
  void applyRequested(const LlmConfig &formConfig, const QByteArray &newKey,
                      bool clearKey);
  // H6 诊断意图（数值与 workflow 层 LlmDiagnosticsAction 一一对应；4 = 取消）。
  // 装配根（aiconfigurationwiring）把它接到诊断协调器——对话框不做网络。
  void diagnosticsActionRequested(int action);

public slots:
  // 诊断协调器状态回灌（渲染摘要/在途互斥/目录候选——视图只展示）。
  void setDiagnosticsSummary(const QString &summary);
  void setDiagnosticsBusy(bool busy);
  void setModelCandidates(const QStringList &models);
  void setDraftModel(const QString &model);

private:
  void accept() override;
  void reject() override;
  void closeEvent(QCloseEvent *event) override;
  LlmConfig formConfig() const;
  void note(const QString &text);
  void setBusy(bool busy);

  LlmConfig m_current;
  QLineEdit *m_endpoint = nullptr;
  QLineEdit *m_model = nullptr;
  QSpinBox *m_maxTokens = nullptr;
  QSpinBox *m_timeout = nullptr;
  QCheckBox *m_stream = nullptr;
  QCheckBox *m_insecureHttp = nullptr;
  QWidget *m_keyArea = nullptr;
  QLabel *m_keyState = nullptr;
  QLineEdit *m_keyInput = nullptr;   // 新密钥（留空 = 不变）
  QPushButton *m_keyClear = nullptr; // 勾选 = 清除已存密钥
  QPushButton *m_pythonEnvironment = nullptr;
  QDialogButtonBox *m_buttons = nullptr;
  QLabel *m_note = nullptr;
  LlmDiagnosticsPanel *m_diagnostics = nullptr; // H6 诊断面板（显式启动）
  bool m_busy = false;                          // 应用提交在途（原语义不变）
};
