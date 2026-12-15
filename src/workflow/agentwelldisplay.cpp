// 层：功能
#include "agentwelldisplay.h"
#include "../ai/chat/welldisplaytools.h"
#include "../catalog/datacatalog_api.h"

#include <QFileInfo>
#include <QJsonArray>
#include <QPointer>
#include <QStringList>
#include <QTimer>

// workflow/agentwelldisplay.cpp — K2：井曲线视图显示原子编排实现。
//
// 本层只编排：工具合同走 ai/chat/welldisplaytools 的严格档，目标身份用受信
// catalog 解析（W3：唯一已决井、版本归属资产、受管 LAS 或模型来源），动作经
// 宿主访问接口委托；open 有有限截止（超时=终态 pending，迟到回执按请求代次
// 丢弃，不产生第二终态——W4）。回执统一带 contract=paleo.well-display.v1；
// 错误用稳定 code，不把模型文本/业务名当可执行内容。

namespace paleo::agent::welldisplay {

QJsonObject wellDisplayResult(bool ok, const QString &code, const QJsonObject &facts) {
  QJsonObject payload;
  payload.insert(QStringLiteral("ok"), ok);
  payload.insert(QStringLiteral("contract"), QLatin1String(kContract));
  if (!code.isEmpty())
    payload.insert(QStringLiteral("code"), code);
  for (auto it = facts.constBegin(); it != facts.constEnd(); ++it)
    payload.insert(it.key(), it.value());
  return payload;
}

AgentWellDisplay::AgentWellDisplay(QObject *parent) : QObject(parent) {}

void AgentWellDisplay::setAccess(Access *access, QObject *owner) {
  if (access && !owner)
    access = nullptr; // 无 owner 无法守卫寿命：诚实缺位优于悬垂可用性
  if (m_access && (m_access != access || m_accessOwner != owner))
    cancel(); // 旧供给的在途 open 作废（不回调）
  m_access = access;
  m_accessOwner = owner;
}

QString AgentWellDisplay::unavailabilityReason(const QString &name, bool *catalogRequired) const {
  if (catalogRequired)
    *catalogRequired = false;
  if (!isWellDisplayTool(name))
    return QStringLiteral("tool_not_found");
  if (!m_access || m_accessOwner.isNull())
    return QStringLiteral("well_display_provider_unavailable");
  if (catalogRequired)
    *catalogRequired = name == QLatin1String(kOpenCurveViewTool);
  return m_access->unavailabilityReason(name);
}

QString AgentWellDisplay::resolveCurveViewTarget(const QJsonObject &args, DataCatalog *catalog,
                                                 QString *assetId, QString *versionId,
                                                 QString *wellId) const {
  *wellId = args.value(QStringLiteral("well_id")).toString();
  *assetId = args.value(QStringLiteral("asset_id")).toString();
  *versionId = args.value(QStringLiteral("version_id")).toString();
  const CatalogAsset asset = catalog->assetById(*assetId);
  if (asset.id.isEmpty())
    return QStringLiteral("unknown_asset");
  if (asset.type != QLatin1String("well_log"))
    return QStringLiteral("unsupported_well_log_type");
  const CatalogVersion version = catalog->versionById(*versionId);
  if (version.id.isEmpty() || version.assetId != *assetId)
    return QStringLiteral("version_not_in_asset");
  // 受管 LAS 曲线视图的来源边界：综合模板资料（logCompositeTemplate）不是原生
  // 曲线井道图；非 LAS 文件且无模型来源的 well_log 不在首版支持范围。
  if (version.extra.value(QStringLiteral("logCompositeTemplate")).toBool())
    return QStringLiteral("unsupported_well_log_source");
  const bool lasFile = QFileInfo(version.fileName).suffix().compare(
                           QLatin1String("las"), Qt::CaseInsensitive) == 0;
  const bool modelBacked =
      version.extra.value(QStringLiteral("areaModelSourceId")).toLongLong() > 0;
  if (!lasFile && !modelBacked)
    return QStringLiteral("unsupported_well_log_format");
  // 井关联必须恰好一条已决井且即请求井（不取首个链接、不默认任何井）。
  QStringList resolvedWells;
  for (const EntityAssetLink &link : catalog->linksForAsset(*assetId))
    if (link.entityType == QLatin1String("well") && !link.unresolved && !link.entityId.isEmpty())
      resolvedWells.append(link.entityId);
  if (resolvedWells.size() != 1)
    return resolvedWells.isEmpty() ? QStringLiteral("well_not_linked_to_asset")
                                   : QStringLiteral("well_link_not_unique");
  if (resolvedWells.first() != *wellId)
    return QStringLiteral("well_not_linked_to_asset");
  const CatalogEntity well = catalog->entityById(*wellId);
  if (well.id.isEmpty() || well.entityType != QLatin1String("well"))
    return QStringLiteral("unknown_well");
  return {};
}

void AgentWellDisplay::cancel() {
  ++m_generation;
  m_activeSerial = 0;
  m_activeDone = {};
  if (m_deadline)
    m_deadline->stop();
  // 页面侧的在途打开（异步 SHA 复验）一并作废：作废的不只是回执，页面也不该再被打开。
  if (m_access && !m_accessOwner.isNull())
    m_access->cancelOpen();
}

void AgentWellDisplay::startDeadline(int ms) {
  if (ms <= 0)
    return;
  if (!m_deadline) {
    m_deadline = new QTimer(this);
    m_deadline->setSingleShot(true);
    connect(m_deadline, &QTimer::timeout, this, [this]() {
      if (!m_activeSerial || !m_activeDone)
        return;
      // 超时=终态：此后迟到的装配回执按代次丢弃（页面可能仍在后台完成，那是
      // 用户可见事实，不是工具终态；当前事实由后续显式 list/get 获取）。
      const Completion done = m_activeDone;
      m_activeSerial = 0;
      m_activeDone = {};
      if (!done)
        return;
      QJsonObject timeoutFacts;
      timeoutFacts.insert(QStringLiteral("status"), QStringLiteral("pending"));
      timeoutFacts.insert(
          QStringLiteral("detail"),
          tr("视图未在期限内就绪；页面可能仍在后台加载，稍后用 paleo.well_view_list 查询实际状态"));
      done(false, wellDisplayResult(false, QStringLiteral("open_timeout"), timeoutFacts));
    });
  }
  m_deadline->start(ms);
}

void AgentWellDisplay::finishOpen(quint64 serial, const QJsonObject &facts) {
  if (serial != m_activeSerial || !m_activeDone)
    return; // 已超时/被作废/被顶替：迟到或重复回执不产生第二终态
  const Completion done = m_activeDone;
  m_activeSerial = 0;
  m_activeDone = {};
  if (m_deadline)
    m_deadline->stop();
  const QString status = facts.value(QStringLiteral("status")).toString();
  const bool ok = status == QLatin1String("ready");
  QString code = facts.value(QStringLiteral("code")).toString();
  if (!ok && code.isEmpty())
    code = QStringLiteral("view_not_ready");
  done(ok, wellDisplayResult(ok, ok ? QString() : code, facts));
}

void AgentWellDisplay::run(const QString &name, const QJsonObject &args,
                           const Environment &env, const Completion &done) {
  if (!isWellDisplayTool(name) || !done) {
    if (done)
      done(false, wellDisplayResult(false, QStringLiteral("tool_not_found")));
    return;
  }
  {
    QString field;
    const QString code = validateWellDisplayArguments(name, args, &field);
    if (!code.isEmpty()) {
      QJsonObject facts;
      if (!field.isEmpty())
        facts.insert(QStringLiteral("field"), field);
      done(false, wellDisplayResult(false, code, facts));
      return;
    }
  }
  if (!m_access || m_accessOwner.isNull()) {
    done(false, wellDisplayResult(false, QStringLiteral("well_display_provider_unavailable")));
    return;
  }
  const bool isOpen = name == QLatin1String(kOpenCurveViewTool);
  if (isOpen && (!env.catalog || !env.catalog->isOpen())) {
    done(false, wellDisplayResult(false, QStringLiteral("catalog_unavailable")));
    return;
  }
  if (const QString reason = m_access->unavailabilityReason(name); !reason.isEmpty()) {
    done(false, wellDisplayResult(false, reason));
    return;
  }

  if (!isOpen) {
    // 同步工具：Access 的回执即终态（runner 的 finishActive 统一异步投递）。
    QJsonObject payload;
    const QString viewRef = args.value(QStringLiteral("view_ref")).toString();
    const QString stateToken = args.value(QStringLiteral("state_token")).toString();
    if (name == QLatin1String(kViewListTool))
      payload = m_access->list(args);
    else if (name == QLatin1String(kViewGetTool))
      payload = m_access->get(viewRef);
    else if (name == QLatin1String(kSetTracksTool))
      payload = m_access->setTracks(viewRef, stateToken, args.value(QStringLiteral("tracks")).toArray());
    else if (name == QLatin1String(kSetCurveDisplayTool))
      payload = m_access->setCurveDisplay(viewRef, args.value(QStringLiteral("track_ref")).toString(),
                                          args.value(QStringLiteral("curve_ref")).toString(),
                                          stateToken, args);
    else if (name == QLatin1String(kSetDepthViewTool))
      payload = m_access->setDepthView(viewRef, stateToken, args);
    else
      payload = m_access->clearOverrides(viewRef, stateToken);
    if (!payload.contains(QStringLiteral("contract")))
      payload.insert(QStringLiteral("contract"), QLatin1String(kContract));
    done(payload.value(QStringLiteral("ok")).toBool(false), payload);
    return;
  }

  // ---- open_curve_view：受信 catalog 解析目标 → 异步打开（有限截止）----
  QString assetId, versionId, wellId;
  const QString rejected = resolveCurveViewTarget(args, env.catalog, &assetId, &versionId, &wellId);
  if (!rejected.isEmpty()) {
    QJsonObject rejectedFacts;
    rejectedFacts.insert(QStringLiteral("status"), QStringLiteral("failed"));
    rejectedFacts.insert(QStringLiteral("asset_id"), assetId);
    rejectedFacts.insert(QStringLiteral("version_id"), versionId);
    rejectedFacts.insert(QStringLiteral("well_id"), wellId);
    rejectedFacts.insert(QStringLiteral("page_open"), false);
    done(false, wellDisplayResult(false, rejected, rejectedFacts));
    return;
  }
  ++m_requestSerial; // 同刻单在途：新请求顶替旧请求（旧 done 不再触发）
  const quint64 serial = m_requestSerial;
  m_activeSerial = serial;
  m_activeDone = done;
  const int generation = m_generation;
  // 回执闭包会被视图侧挂起表持有到晚回执——QPointer 守卫编排器寿命，防止其
  // 先于预览页析构时晚回执触达悬垂 this。
  const QPointer<AgentWellDisplay> guard(this);
  startDeadline(m_openDeadlineMs);
  QJsonObject sync = m_access->open(
      assetId, versionId, wellId,
      [this, guard, serial, generation](const QJsonObject &facts) {
        if (!guard || generation != m_generation)
          return; // 编排器已销毁 / 已被 cancel 作废
        finishOpen(serial, facts);
      });
  if (sync.isEmpty())
    return; // 已受理异步（终态经回调恰一次）
  if (m_deadline)
    m_deadline->stop(); // 同步拒绝：无异步在途，立即终态并停表
  m_activeSerial = 0;
  m_activeDone = {};
  if (!sync.contains(QStringLiteral("contract")))
    sync.insert(QStringLiteral("contract"), QLatin1String(kContract));
  done(false, sync);
}

} // namespace paleo::agent::welldisplay
