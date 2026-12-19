// 层：功能
#pragma once
#include "domain/paleoexport.h"
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <functional>

class DataCatalog;
class QTimer;

// 宿主访问接口（Access）见 services/agentwelldisplayaccess.h（数据层纯 Qt
// 契约——视图层实现时不反向 include 功能层；命名空间同为
// paleo::agent::welldisplay，本头内直接使用）。
#include "../services/agentwelldisplayaccess.h"

// workflow/agentwelldisplay.h — K2：原生单井曲线视图显示原子的功能层编排器。
//
// 生产实现落 ui/agentwelldisplayadapter（视图侧句柄/回读/临时覆盖），由组装根
// 注入——功能层不出现 QtWidgets/视图符号（层契约）。本层只编排：工具合同
// 校验（ai/chat/welldisplaytools 严格档）、受信 catalog 的目标身份解析
//（open_curve_view 的 asset/version/well 不信实参之外的任何来源）、provider
// 可用性、单在途 open + 有限截止 + 迟到回执按代次丢弃（W4）。同步工具
//（list/get/set_*/clear）直接委托 Access 的回执。
//
// 效果边界：list/get/open 恒 Read；set_*/clear_overrides 恒 Read|Presentation
//——效果门在 runner 用 live context 复核（aichattoolrunner_welldisplay），
// 本层不放宽任何全局规则。

namespace paleo::agent::welldisplay {

// 结果契约：payload 带 ok 与 contract；失败时 code 为稳定机器码。
QJsonObject wellDisplayResult(bool ok, const QString &code, const QJsonObject &facts = {});

class PALEO_DOMAIN_MAPPING_WF_EXPORT AgentWellDisplay : public QObject {
  Q_OBJECT
public:
  explicit AgentWellDisplay(QObject *parent = nullptr);
  ~AgentWellDisplay() override = default;

  // 宿主安装（owner 守卫寿命；成对供给，无 owner 按未安装处理）。
  void setAccess(Access *access, QObject *owner);

  struct Environment {
    DataCatalog *catalog = nullptr; // 受信宿主目录（runner 上下文注入；仅 open 解析目标用）
  };
  using Completion = std::function<void(bool ok, const QJsonObject &payload)>;

  // readiness 共用的存在性/可用性判定：空串 = 可用。catalogRequired 置真表示
  // 该工具需要打开的工程目录（仅 open_curve_view 解析目标时需要）。
  QString unavailabilityReason(const QString &name, bool *catalogRequired = nullptr) const;

  // 执行一个井曲线视图显示原子。done 在 GUI 线程回调恰一次（同步工具在本
  // 调用栈内联回调——最终异步投递由 runner 的 finishActive 承担）；open 同刻
  // 只允许一个在途请求——新 run 作废旧请求（旧 done 不再触发），cancel() 同理。
  void run(const QString &name, const QJsonObject &args, const Environment &env,
           const Completion &done);
  // 宿主/会话失效：丢弃在途 open（不回调——调用方自行回报 stale）。
  void cancel();
  // 打开截止（缺省 kOpenDeadlineMs）；测试用短截止覆盖超时/迟到回执路径。
  void setOpenDeadlineMs(int ms) { m_openDeadlineMs = ms; }

private:
  QString resolveCurveViewTarget(const QJsonObject &args, DataCatalog *catalog,
                                 QString *assetId, QString *versionId, QString *wellId) const;
  void finishOpen(quint64 serial, const QJsonObject &facts);
  void startDeadline(int ms);

  Access *m_access = nullptr;
  QPointer<QObject> m_accessOwner;
  quint64 m_requestSerial = 0;  // 单调；每个在途 open 持有自己的代次
  quint64 m_activeSerial = 0;   // 0 = 无在途 open
  Completion m_activeDone;
  QTimer *m_deadline = nullptr; // 懒建；单发截止（超时=终态，迟到回执丢弃）
  int m_openDeadlineMs = kOpenDeadlineMs;
  int m_generation = 0;         // cancel()/析构 ++：作废迟到回调
};
} // namespace paleo::agent::welldisplay
