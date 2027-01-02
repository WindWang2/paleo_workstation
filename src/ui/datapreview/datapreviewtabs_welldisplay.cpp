// 层：视图
#include "datapreviewtabs.h"
#include "../wellcomposite/wellcompositepanel.h"
#include "../../domain/agentnavigationaccess.h" // sanitizeModelText（detail 路径净化）
#include "../../services/welllogset.h" // WellCurveRef（曲线并集来源事实）

#include <QFile>
#include <QHBoxLayout>
#include <QLabel>
#include <QPointer>
#include <QScopeGuard>
#include <QSet>
#include <QTabWidget>
#include <QToolButton>
#include <algorithm>
#include "../paleotheme.h"

// ui/datapreview/datapreviewtabs_welldisplay.cpp — K2：原生单井曲线视图的 typed
// 接缝实现（Agent 显示原子专用；普通 UI 流程不走）。
//
// 三个职责（任务书 W2/W3/W4）：
//   1. 视图登记：真实装配点（受管 LAS 文件路径的 newWellDisplayPanel、current RAW
//      模型支路的注册）登记 page/panel/资产/请求版本/井/来源事实并分配全局单调
//      代次；关闭、重建、切版本即移除——旧句柄随之失效，重开同资产得新代次。
//   2. 窄打开：paleo.open_curve_view 走 openCurveViewAsync——唯一已决井、固定
//      版本、不默认最新；同目标已有页则聚焦复用（不重建、不丢用户状态）；切版本/
//      重建会替换含未保存解释编辑的页时返回需要用户处理；SHA 门与 sidecar 策略按
//      本次只读打开执行（不写 Catalog、不备份/覆盖源旁文件）。
//   3. 页面事实：只读回报 page_open/page_focused 与内容形态，不替调用方判成功。

namespace {

// 把页面上既有的失败/死胡同文案读成有界 detail（只读既有面，不做对象名驱动控制）。
QString pageFailureDetail(QWidget *page)
{
  if (!page)
    return QString();
  if (auto *label = page->findChild<QLabel *>(QStringLiteral("stateText")))
    return paleo::agent::navigation::sanitizeModelText(label->text().section(QLatin1Char('\n'), 0, 0));
  return QString();
}

bool pageHasFailureState(QWidget *page)
{
  return page && page->findChild<QWidget *>(QStringLiteral("retryBtn"));
}

// 页面上仍带未保存解释编辑的曲线面板（重建会丢弃这些编辑）。
bool pageHasUnsavedWellEdits(QWidget *page)
{
  if (!page)
    return false;
  for (auto *panel : page->findChildren<WellComposite::WellCompositePanel *>())
    if (panel->hasUnsavedDerivedEdits())
      return true;
  return false;
}

// typed 打开的事实回执（失败/交还用户/取消等同步可判的结论）。
DataPreviewTabs::WellDisplayOpenFacts openFacts(const QString &assetId, const QString &versionId,
                                                const QString &wellId, const QString &status,
                                                const QString &code = QString(),
                                                const QString &detail = QString())
{
  DataPreviewTabs::WellDisplayOpenFacts facts;
  facts.assetId = assetId;
  facts.versionId = versionId;
  facts.wellId = wellId;
  facts.status = status;
  facts.code = code;
  facts.detail = detail;
  return facts;
}

void attachWellPopOutButton(DataPreviewTabs *owner,
                            WellComposite::WellCompositePanel *panel,
                            const QString &assetId)
{
  if (!owner || !panel || assetId.isEmpty())
    return;
  QWidget *topBar = panel->topBarWidget();
  auto *lay = topBar ? qobject_cast<QHBoxLayout *>(topBar->layout()) : nullptr;
  if (!lay)
    return;
  auto *btn = new QToolButton(topBar);
  btn->setObjectName(QStringLiteral("btnWellPopOutToWorkspace"));
  btn->setText(QObject::tr("独立视口 ↗"));
  btn->setToolTip(QObject::tr("在主工作区独立单井综合柱状图视口中打开，支持自由分屏、多图模板与多视图深度联动"));
  btn->setAutoRaise(true);
  PaleoTheme::styleToolButton(btn);
  const int pos = qMax(0, lay->count() - 1);
  lay->insertWidget(pos, btn);
  QObject::connect(btn, &QToolButton::clicked, panel, [owner, assetId] {
    if (QWidget *win = owner->window())
    {
      QMetaObject::invokeMethod(win, "openAssetWithView", Qt::QueuedConnection,
                                Q_ARG(QString, assetId),
                                Q_ARG(QString, QStringLiteral("well_composite")));
    }
  });
}

} // namespace

void DataPreviewTabs::registerWellDisplayPanel(WellComposite::WellCompositePanel *panel,
                                               const QString &assetId, const QString &versionId,
                                               const QString &wellId, const QString &wellName,
                                               const QString &sourceKind)
{
  WellDisplayPage entry;
  entry.page = m_pageOfAsset.value(assetId);
  entry.panel = panel;
  entry.assetId = assetId;
  entry.requestedVersionId = versionId;
  entry.pageVersionId = entry.page ? entry.page->property("previewVersionId").toString() : QString();
  entry.wellId = wellId;
  entry.wellName = wellName;
  entry.sourceKind = sourceKind;
  entry.generation = ++m_wellDisplayGeneration; // 重开/重建同资产也是新代次
  m_wellDisplayPages.insert(assetId, entry);
  emit wellDisplayChanged(assetId);
}

void DataPreviewTabs::forgetWellDisplay(const QString &assetId)
{
  if (m_wellDisplayPages.remove(assetId))
    emit wellDisplayChanged(assetId);
}

WellComposite::WellCompositePanel *DataPreviewTabs::newWellDisplayPanel(
    QWidget *host, const QString &assetId, const QString &versionId,
    const QVector<QPair<QString, QString>> &wells)
{
  // buildWellLogContent 的面板创建点：与旧实现同一构造，另做 K2 登记；处于 Agent
  // typed 打开调用栈、且本面板属于本次打开的目标资产时带只读 sidecar 策略（同栈里
  // 顺延重建的其他资产不继承）。
  auto *panel = new WellComposite::WellCompositePanel(
      host, WellComposite::WellCompositePanel::PredictionScope::WholeWellPreview);
  panel->setObjectName(QStringLiteral("wellCompositePanel"));
  configureWellCompositePanel(panel);
  attachWellPopOutButton(this, panel, assetId);
  // F7-1：只读工程下预览面板同拍持有只读态（拒绝附属 sidecar 写入/刷新控件）。
  const CatalogQuery catalog = m_doc ? m_doc->catalogQuery() : CatalogQuery();
  if (catalog && catalog->refusesWrites())
    panel->setReadOnly(true, tr("当前工程为只读状态"));
  if (m_wellDisplayOpenDepth > 0 && assetId == m_wellDisplayOpenTarget)
    panel->setAgentSidecarPolicy(WellComposite::WellCompositePanel::AgentSidecarPolicy::ReadOnlyReport);
  registerWellDisplayPanel(panel, assetId, versionId, wells.value(0).first,
                           wells.value(0).second, QStringLiteral("file_las"));
  return panel;
}

void DataPreviewTabs::noteWellCurveSources(WellComposite::WellCompositePanel *panel,
                                           const QVector<WellCurveRef> &wellCurves,
                                           bool compositeFromWell, const QString &indexBasis)
{
  // 装配完成时保留兄弟来源并集事实：每条实际装入的曲线带自己的来源版本/基准；
  // 页面锚定版本不冒充全部曲线的来源，缺证据如实留空（适配器报 unverified）。
  WellDisplayPage *entry = nullptr;
  for (auto it = m_wellDisplayPages.begin(); it != m_wellDisplayPages.end(); ++it)
    if (it.value().panel == panel)
      entry = &it.value();
  if (!entry)
    return;
  const QString versionId = entry->requestedVersionId;
  QSet<QString> loaded;
  const WellComposite::ComprehensiveWellData data = panel->currentData();
  for (const WellComposite::CurveData &curve : data.continuousCurves)
    loaded.insert(curve.name);
  for (const WellComposite::CurveData &curve : data.discreteCurves)
    loaded.insert(curve.name);
  const QVariantMap current{{QStringLiteral("kind"), QStringLiteral("file")},
                            {QStringLiteral("source_version_id"), versionId},
                            {QStringLiteral("role"), QStringLiteral("requested")},
                            {QStringLiteral("index_basis"), indexBasis}};
  if (!compositeFromWell)
  {
    for (const QString &name : loaded)
      entry->sources.insert(name, current);
    return;
  }
  for (const WellCurveRef &ref : wellCurves)
  {
    if (!loaded.contains(ref.mnemonic))
      continue; // 解析失败/非 MD 被跳过的兄弟不登记来源
    if (ref.sourceVersionId.isEmpty())
    {
      entry->sources.insert(ref.mnemonic, QVariantMap{{QStringLiteral("kind"), QStringLiteral("unverified")}});
      continue;
    }
    QVariantMap fact = current;
    fact.insert(QStringLiteral("source_version_id"), ref.sourceVersionId);
    fact.insert(QStringLiteral("index_basis"), ref.indexBasis);
    if (ref.sourceVersionId != versionId)
      fact.insert(QStringLiteral("role"), QStringLiteral("sibling"));
    entry->sources.insert(ref.mnemonic, fact);
  }
}

QVector<DataPreviewTabs::WellDisplayPage> DataPreviewTabs::wellDisplayPages() const
{
  // 按标签顺序输出；focused 为查询时刻的事实。
  QVector<DataPreviewTabs::WellDisplayPage> out;
  for (auto it = m_wellDisplayPages.constBegin(); it != m_wellDisplayPages.constEnd(); ++it) {
    DataPreviewTabs::WellDisplayPage entry = it.value();
    entry.focused = entry.page && currentPageWidget() == entry.page;
    out.append(entry);
  }
  std::stable_sort(out.begin(), out.end(), [this](const auto &a, const auto &b) {
    return pageOrder(a.page) < pageOrder(b.page);
  });
  return out;
}

DataPreviewTabs::WellDisplayOpenFacts DataPreviewTabs::wellDisplayOpenFacts(const QString &assetId) const
{
  WellDisplayOpenFacts facts;
  facts.assetId = assetId;
  QWidget *page = m_pageOfAsset.value(assetId);
  facts.page = page;
  facts.pageOpen = bool(page);
  if (!page)
  {
    facts.status = QStringLiteral("failed");
    facts.detail = tr("预览页面未能创建");
    return facts;
  }
  facts.pageFocused = currentPageWidget() == page;
  facts.versionId = page->property("previewVersionId").toString();
  const auto it = m_wellDisplayPages.constFind(assetId);
  if (it != m_wellDisplayPages.constEnd() && it.value().page == page)
  {
    // 页面正文是受支持的曲线视图；就绪与否由适配器按真实装配状态判定。
    facts.status = QStringLiteral("opened");
    facts.requestedVersionId = it.value().requestedVersionId;
    facts.wellId = it.value().wellId;
    facts.wellName = it.value().wellName;
    facts.sourceKind = it.value().sourceKind;
    return facts;
  }
  // 页面建了但不是受支持的曲线视图正文（辅助资料、综合模板、缺源或 SHA 失配面）。
  facts.status = pageHasFailureState(page) ? QStringLiteral("failed") : QStringLiteral("unsupported");
  facts.detail = pageFailureDetail(page);
  return facts;
}

DataPreviewTabs::WellDisplayOpenFacts DataPreviewTabs::openCurveViewSync(const QString &assetId,
                                                                        const QString &versionId,
                                                                        const QString &wellId)
{
  // 与 I4 openWellViewVersion 同口径的受信打开：固定版本 + 指定井；本调用栈内的
  // SHA 闸门与 sidecar 策略按 Agent 只读打开执行（不是共享全局开关）。
  ++m_navigationPolicyDepth;
  ++m_wellDisplayOpenDepth;
  const QString previousTarget = m_wellDisplayOpenTarget;
  m_wellDisplayOpenTarget = assetId; // 只读 sidecar 策略只属于本次打开的目标资产
  const auto restoreDepth = qScopeGuard([this, previousTarget] {
    --m_navigationPolicyDepth;
    --m_wellDisplayOpenDepth;
    m_wellDisplayOpenTarget = previousTarget;
  });
  Q_UNUSED(restoreDepth);
  CatalogQuery cat = m_doc->catalogQuery();
  if (m_chosenVersionOfAsset.value(assetId) != versionId)
  {
    // 版本切换：取消旧世代并释放旧句柄（openVersion 同口径），旧视图代次作废。
    m_doc->releaseSection(assetId, this);
    m_doc->releaseLas(assetId, this);
    m_pendingSection.remove(assetId);
    m_pendingLas.remove(assetId);
    forgetWellDisplay(assetId);
  }
  m_chosenVersionOfAsset[assetId] = versionId;
  m_wellEntityOfAsset[assetId] = wellId;
  if (cat)
    m_titleSuffixOfAsset[assetId] = cat->entityById(wellId).name;
  setProperty("paleo.versionNavigation", true);
  const bool existing = m_pageOfAsset.contains(assetId);
  openAsset(assetId);
  if (existing)
    rebuildAssetTab(assetId);
  setProperty("paleo.versionNavigation", false);
  emit versionContextChanged(assetId, versionId);
  return wellDisplayOpenFacts(assetId);
}

void DataPreviewTabs::cancelWellDisplayOpen(const QString &assetId)
{
  // 作废该资产在途的 typed 打开：异步 SHA 复验的回调不再动作、不再回执（由更新的
  // 打开或编排层作废持有回执）。
  ++m_wellDisplayOpenSerial[assetId];
}

bool DataPreviewTabs::wellDisplayReuseable(const QString &assetId, const QString &versionId,
                                           const QString &wellId, QWidget **page) const
{
  // 判据取页面实际事实（登记的页面实例/请求版本/井）——选择键只由版本导航写入，
  // 用户经普通打开看到的当前版本页没有它，同样必须复用。面板须仍存活：装配失败后
  // 页面换成失败面而登记残留，那样的页不可复用（走重建 = 重试）。
  QWidget *existing = m_pageOfAsset.value(assetId);
  const auto registered = m_wellDisplayPages.constFind(assetId);
  const bool reuse = existing && registered != m_wellDisplayPages.constEnd() &&
                     registered.value().page == existing && !registered.value().panel.isNull() &&
                     registered.value().requestedVersionId == versionId &&
                     registered.value().wellId == wellId;
  if (page)
    *page = reuse ? existing : nullptr;
  return reuse;
}

void DataPreviewTabs::openCurveViewAsync(
    const QString &assetId, const QString &versionId, const QString &wellId,
    std::function<void(const WellDisplayOpenFacts &)> done)
{
  const auto deliver = [done](const WellDisplayOpenFacts &facts) {
    if (done)
      done(facts);
  };
  if (!m_doc || assetId.isEmpty() || versionId.isEmpty() || wellId.isEmpty())
    return deliver(openFacts(assetId, versionId, wellId, QStringLiteral("failed"), QString(),
                             tr("预览门面未接线或目标不完整")));
  const CatalogVersion v = m_doc->versionForPreview(versionId);
  if (v.id.isEmpty())
    return deliver(openFacts(assetId, versionId, wellId, QStringLiteral("failed"), QString(),
                             tr("所选版本不在目录中")));
  // 每次打开推进该资产的打开代次：更早的在途打开（异步 SHA 复验）回调即作废。
  const quint64 serial = ++m_wellDisplayOpenSerial[assetId];
  // 同目标已有页：聚焦复用其实际实例（不重建、不丢用户状态），回报现状。
  QWidget *reusable = nullptr;
  if (wellDisplayReuseable(assetId, v.id, wellId, &reusable))
  {
    focusPage(assetId, reusable);
    return deliver(wellDisplayOpenFacts(assetId));
  }
  // 切版本/重建会替换现有页：含未保存解释编辑时交还用户处理——不自动保存、丢弃
  // 或触发模态确认来完成 Agent 打开；把该页带到前台，让用户能直接保存或放弃。
  QWidget *existing = m_pageOfAsset.value(assetId);
  if (pageHasUnsavedWellEdits(existing))
  {
    focusPage(assetId, existing);
    WellDisplayOpenFacts needsUser =
        openFacts(assetId, versionId, wellId, QStringLiteral("needs_user"), QString(),
                  tr("该预览有未保存的 TOP 编辑；请先在原生界面保存或放弃，再切换版本"));
    needsUser.page = existing;
    needsUser.pageOpen = true;
    needsUser.pageFocused = currentPageWidget() == existing;
    return deliver(needsUser);
  }
  // 外链版本先过版本精确 SHA 闸：Agent 只读打开失配只回报，不写 Catalog。
  if (!m_doc->externalShaVerified(v.assetId, v))
  {
    const QString abs = m_doc->absolutePathForVersion(v);
    if (abs.isEmpty() || !QFile::exists(abs))
      return deliver(openFacts(assetId, versionId, wellId, QStringLiteral("failed"), QString(),
                               tr("找不到源文件")));
    QPointer<DataPreviewTabs> guard(this);
    m_doc->verifyExternalShaAsync(
        v.assetId, v, abs, this,
        [this, guard, assetId, versionId, wellId, existing, serial, deliver](bool ok, const QString &error) {
          if (!guard)
            return; // 标签宿主已销毁：无人可回执（编排层按截止收口）
          // 复验期间被更新的打开顶替 / 被显式作废：旧回调不动作、不回执。
          if (m_wellDisplayOpenSerial.value(assetId) != serial)
            return;
          if (!ok)
            return deliver(openFacts(assetId, versionId, wellId, QStringLiteral("failed"), QString(), error));
          // 复验期间页面可能已变：重做复用 / 页面存在性 / 未保存编辑判定，再决定
          // 是否重建——不把发起时的判定当成此刻的事实。
          QWidget *nowReusable = nullptr;
          if (wellDisplayReuseable(assetId, versionId, wellId, &nowReusable))
          {
            focusPage(assetId, nowReusable);
            return deliver(wellDisplayOpenFacts(assetId));
          }
          QWidget *current = m_pageOfAsset.value(assetId);
          if (existing && !current)
          {
            // 发起时已有的目标页在复验期间被用户关闭：本次打开不再落到新页上。
            return deliver(openFacts(assetId, versionId, wellId, QStringLiteral("cancelled"),
                                     QStringLiteral("view_closed")));
          }
          if (pageHasUnsavedWellEdits(current))
          {
            focusPage(assetId, current);
            WellDisplayOpenFacts needsUser =
                openFacts(assetId, versionId, wellId, QStringLiteral("needs_user"), QString(),
                          tr("该预览有未保存的 TOP 编辑；请先在原生界面保存或放弃，再切换版本"));
            needsUser.page = current;
            needsUser.pageOpen = true;
            needsUser.pageFocused = currentPageWidget() == current;
            return deliver(needsUser);
          }
          deliver(openCurveViewSync(assetId, versionId, wellId));
        },
        PreviewDocService::ShaGatePolicy::ReportOnly);
    return;
  }
  deliver(openCurveViewSync(assetId, versionId, wellId));
}
