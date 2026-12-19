// 层：视图
#pragma once
#include "domain/paleoexport.h"
#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QString>

#include "../services/agentseismicdisplayaccess.h" // 访问契约（数据层）

namespace seismic {
class SeismicSectionDockWidget;
}

// ui/agentseismicdisplayadapter.h — L2：原生地震剖面导航与显示原子的视图侧适配器。
//
// 实现 services/agentseismicdisplayaccess.h 的 Access：以 SeismicSectionDockWidget
// 的真实状态（画布内容/修订、dock 的 Agent 显示层）为唯一事实源维护视图表；
// 内容提升进中央文档区后按内容控件判断可见性，仍以停靠面板判断普通显隐，
// 签发随机临时句柄（view_ref/content_ref，不含对象地址/路径/数组下标）与绑定
// 内容代次 + 显示修订的 state_token，把 JSON 合同解码为主剖面 typed 调用并把
// 真实读回拼成回执。只接有限语义接口，不做对象名驱动的通用控件自动化，
// 不打开/聚焦/滚动任何窗口来回答查询，不加载任何体。
class PALEO_DOMAIN_UI_SEISMIC_EXPORT AgentSeismicDisplayAdapter : public QObject,
                                   public paleo::agent::seismicdisplay::Access
{
  Q_OBJECT
public:
  explicit AgentSeismicDisplayAdapter(seismic::SeismicSectionDockWidget *dock,
                                       QObject *parent = nullptr);
  ~AgentSeismicDisplayAdapter() override;

protected:
  // 主剖面及其内容控件的 Hide/Show 事件：关闭期间旧句柄仍可观察，重新显示的瞬间即重签
  // ——不依赖下一次工具调用恰好撞见隐藏态（用户在两次调用之间关闭重开也不会漏）。
  bool eventFilter(QObject *watched, QEvent *event) override;

public:
  // 追加登记一个主剖面实例（上限 kMaxViews；宿主级测试自建 dock 用）。
  void registerDock(seismic::SeismicSectionDockWidget *dock);

  QString unavailabilityReason(const QString &name) const override;
  QJsonObject list(const QJsonObject &request) override;
  QJsonObject get(const QString &viewRef, const QJsonObject &axisPage) override;
  QJsonObject selectSlice(const QString &viewRef, const QString &stateToken,
                          const QString &axis, int lineNumber, const Completion &done) override;
  QJsonObject setRender(const QString &viewRef, const QString &contentRef,
                        const QString &stateToken, const QJsonObject &patch) override;
  QJsonObject setGain(const QString &viewRef, const QString &contentRef,
                      const QString &stateToken, const QJsonObject &patch) override;
  QJsonObject setViewport(const QString &viewRef, const QString &contentRef,
                          const QString &stateToken, const QJsonObject &request) override;
  QJsonObject clearOverrides(const QString &viewRef, const QString &contentRef,
                             const QString &stateToken) override;
  void cancelPending() override;

  // 回执文本净化（测试可直接断言）：路径 token 一律折叠为 [path]。
  static QString sanitizeText(const QString &text);

private:
  struct View;

  void syncViews();
  View *viewByRef(const QString &viewRef);
  bool viewVisible(const View &view) const;
  // 关闭重开即新视图实例（旧 view_ref 失效）
  void observeVisibility(View &view);
  QString contentRefFor(View &view);
  QString tokenFor(View &view) const;
  QString presentationOf(View &view) const;
  // 定位视图并复核前置条件；失败时返回完整拒绝回执，成功返回空对象。
  // checkContent=false 供 select_slice（无 content_ref 入参）。
  // requireToken=false 仅供 seismic_view_get：合同不接受 state_token（只读、零变更），
  // 不比较；其余工具 token 必须与当前显示修订一致，不因空串短路（第二道防线）。
  QJsonObject precheck(const QString &viewRef, const QString &contentRef,
                       const QString &stateToken, View *&view, bool checkContent,
                       bool requireToken = true);
  QJsonObject selectOutcome(const QString &viewRef, bool ok, const QString &code,
                            const QString &detail);

  QList<View *> m_views; // 登记表（本类独占所有权；View 完整定义只在 .cpp）
  QByteArray m_pepper;    // state_token 的进程内盐
};
