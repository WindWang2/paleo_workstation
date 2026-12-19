// 层：视图
#pragma once
#include "domain/paleoexport.h"
#include <QByteArray>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QVariantMap>

#include "../services/agentwelldisplayaccess.h" // 访问契约（数据层）

class DataPreviewTabs;
namespace WellComposite
{
class WellTrack;
class CurveTrack;
struct CurveData;
}

// ui/agentwelldisplayadapter.h — K2：原生单井曲线视图显示原子的视图侧适配器。
//
// 实现 services/agentwelldisplayaccess.h 的 Access：以 DataPreviewTabs 的真实
// 登记（page/panel/代次）为唯一事实源维护视图表，签发随机临时句柄
//（view_ref/track_ref/curve_ref，不含对象地址/路径/数组下标）与绑定显示代次的
// state_token，把 JSON 合同解码为 WellCompositePanel 的 typed 调用并把真实
// getter 回读拼成回执。只接有限语义接口，不做对象名驱动的通用控件自动化，
// 不打开/聚焦/滚动任何页面来回答查询。
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT AgentWellDisplayAdapter : public QObject,
                                public paleo::agent::welldisplay::Access
{
  Q_OBJECT
public:
  explicit AgentWellDisplayAdapter(DataPreviewTabs *preview, QObject *parent = nullptr);
  ~AgentWellDisplayAdapter() override;

  QString unavailabilityReason(const QString &name, bool *catalogRequired = nullptr) const override;
  QJsonObject list(const QJsonObject &request) override;
  QJsonObject get(const QString &viewRef) override;
  QJsonObject open(const QString &assetId, const QString &versionId, const QString &wellId,
                   const Completion &done) override;
  QJsonObject setTracks(const QString &viewRef, const QString &stateToken,
                        const QJsonArray &patches) override;
  QJsonObject setCurveDisplay(const QString &viewRef, const QString &trackRef,
                              const QString &curveRef, const QString &stateToken,
                              const QJsonObject &display) override;
  QJsonObject setDepthView(const QString &viewRef, const QString &stateToken,
                           const QJsonObject &request) override;
  QJsonObject clearOverrides(const QString &viewRef, const QString &stateToken) override;
  void cancelOpen() override;

  // 回执文本净化（测试可直接断言）：路径 token 一律折叠为 [path]（POSIX 绝对路径、
  // Windows 盘符路径与 UNC 路径）。宿主绝对路径不进模型回执。
  static QString sanitizeText(const QString &text);

private:
  struct View;
  struct PendingOpen;

  void syncViews();
  View *viewByRef(const QString &viewRef);
  View *viewByAsset(const QString &assetId);
  void wire(View &view);
  void resolvePending(const QString &assetId);
  void settle(const QString &viewRef);
  QString tokenFor(View &view) const;
  QString trackRefFor(View &view, const std::shared_ptr<WellComposite::WellTrack> &track);
  QString curveRefFor(View &view, const QString &trackRef, const WellComposite::CurveData &curve);
  QString stateOf(View &view) const;
  // 定位视图并复核前置条件；失败时返回完整拒绝回执，成功返回空对象。
  QJsonObject locate(const QString &viewRef, View *&view, bool requireReady);
  // curveBudget = 全视图剩余曲线额度（null = 不计）；curvesTruncated 置真表示本道有曲线
  // 因上限未返回。
  QJsonObject trackJson(View &view, const std::shared_ptr<WellComposite::WellTrack> &track,
                        int index, const QHash<QString, QVariantMap> &sources, bool withCurves,
                        int *curveBudget, bool *curvesTruncated);
  QJsonObject curveJson(View &view, const QString &trackRef, WellComposite::CurveTrack *track,
                        int curveIndex, const QHash<QString, QVariantMap> &sources);

  QPointer<DataPreviewTabs> m_preview;
  // 登记表（本类独占所有权；View/PendingOpen 的完整定义只在 .cpp）。
  QHash<QString, View *> m_views;                         // view_ref → 视图
  QHash<QString, PendingOpen *> m_pendingOpens;           // assetId → 挂起的打开观察
  quint64 m_openSerial = 0;                               // 每次打开一个代次（迟到回调不串收）
  QByteArray m_pepper;                                    // state_token 的进程内盐
};
