// 层：功能
// workflow/petrophysatomoperation.h — J1 曲线原子的 CapabilityExecutionAdapter。
//
// 复用既有 Host/Recovery/TaskService 缝（registerExecutionAdapter；与 I1/I2 同款
// capture 形态），不另建任务系统、不覆盖全局 restorer：
//   · capture（owner）：严格解码 → 井实体映射与来源解析（catalog + 宿主 source
//     resolver，逐项核对 source/version/指纹/模型目录）→ 交出只携纯值的准备 worker；
//   · compute-only：只从持久 prepare 记录继承，立项前在工作线程核对私有快照；
//   · preparation.worker（TaskService worker）：SDK 有界读窗 → 对齐归一化 → 内容
//     寻址快照 → 冻结计划；preparation.validate（owner）：绑定代次、井映射与父版本
//     仍成立；
//   · worker（数值）：从冻结快照调已有核，写 OUTPUT.las + QC.json 到 attempt 私有目录；
//   · restoreWorker / restoreInputValidator / validateFrozen：进程重启后仅凭持久
//     计划与快照重连；父版本缺失或身份不再成立时如实拒绝（compute 与 publish 同口径）。
#pragma once

#include "capabilityhost.h"
#include "services/petrophysatomcontract.h"
#include "services/petrophysatomresult.h"

#include <QJsonObject>
#include <QString>

#include <functional>

class DataCatalog;
namespace paleo::document
{
struct SourceRef;
struct SourceRecord;
} // namespace paleo::document

namespace paleo::petrophys_atom
{

// 组装根注入的受控 provider（owner 线程访问；capture/validate 在 owner 跑）。
struct PetrophysAtomProviders
{
  std::function<bool()> alive;            // 绑定代次仍有效（组装根复核）
  std::function<DataCatalog *()> catalog; // 当前 catalog（可空）
  // 当前文档的来源解析：SourceRef → 实际对象/精确版本/模型目录（不接受工具路径）。
  std::function<document::SourceRecord( const document::SourceRef & )> sourceResolver;
};

paleo::capability::CapabilityExecutionAdapter petrophysCurveExecutionAdapter(
    const PetrophysAtomProviders &providers );

// 聊天回包上的有界冻结计划事实。prepare 阶段不运行数值 worker、记录没有摘要，
// 物化成本/单位/有效参数只在持久计划里——按 Recovery 同款授权口径（同文档、同
// 调用方作用域的 schema-v2 本能力记录）读回并投影为 payload.frozen（不含路径）。
// 不可读或非本能力记录时原样返回；追加后重新过 reply 预算。
QJsonObject petrophysCurveToolResponse( QJsonObject payload, const paleo::capability::ExecuteResult &result,
                                        const QString &operationDir, const QString &projectDir,
                                        const QString &documentId, const QString &callerScope );

// 记录准入（工具回包事实与 typed 读取共用）：仅同文档、同调用方作用域的
// schema-v2 本能力记录。安全 operationId 形态本身不是许可。
struct PetrophysRecordAccess
{
  bool ok = false;
  QString code;
  paleo::capability::OperationLog::Record record;
};
PetrophysRecordAccess lookupPetrophysRecord( const QString &operationDir, const QString &projectDir,
                                             const QString &documentId, const QString &callerScope,
                                             const QString &operationId );

// publish 前置核对：宿主为一个 compute 记录只预留一组发布目标，同一成果不能被
// 第二个请求号再发布一次。若已被其它请求号发布过，返回那次发布记录（found=true），
// 调用方直接指回它，不让宿主走到"目标已存在"的失败立项。
struct PetrophysPriorPublication
{
  bool found = false;
  paleo::capability::OperationLog::Record record;
};
PetrophysPriorPublication priorPetrophysPublication( const QString &operationDir, const QString &projectDir,
                                                     const QString &documentId, const QString &callerScope,
                                                     const QString &sourceOperationId,
                                                     const QString &clientRequestId );

} // namespace paleo::petrophys_atom
