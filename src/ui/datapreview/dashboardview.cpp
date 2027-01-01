// 层：视图
#include "ui/datapreview/dashboardview.h"
#include "ui/common/layouthelpers.h"
#include "ui/paleotheme_tokens.h"

#include "linkage/viewlinkagehub.h"
#include "services/previewdoc.h"
#include "ui/datapreview/projectstatisticspage.h"
#include "ui/paleotheme.h"

#include <QCoreApplication>
#include <QHBoxLayout>
#include <QPointer>
#include <QToolButton>
#include <QUuid>
#include <QVBoxLayout>

namespace {

using namespace paleo::workspace;

class DashboardViewFactory final : public IPaleoViewFactory {
public:
  explicit DashboardViewFactory(DashboardViewHooks hooks) : m_hooks(std::move(hooks)) {
    m_desc.viewTypeId = QString::fromLatin1(ViewTypeIds::kDashboard);
    m_desc.displayName = QCoreApplication::translate("BuiltinViewFactories", "工区看板");
    m_desc.iconName = QStringLiteral("mIconLayoutManager.svg");
    m_desc.maxActiveInstances = 1;
    m_desc.capabilities = ViewCapability::None;
  }

  const ViewTypeDescriptor &descriptor() const override { return m_desc; }

  paleo::Result<IPaleoView *> createView(const ViewOpenRequest &request,
                                         QWidget *parent) override {
    const QString instanceId =
        QStringLiteral("dashboard:") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto *view = new DashboardView(instanceId, m_hooks, parent);
    view->setLinkageChannel(request.linkageChannel);
    if (request.primaryItem.isValid())
      (void)view->bindPrimary(request.primaryItem);
    return paleo::Result<IPaleoView *>::ok(view);
  }

private:
  ViewTypeDescriptor m_desc;
  DashboardViewHooks m_hooks;
};

} // namespace

DashboardView::DashboardView(const QString &instanceId,
                             DashboardViewHooks hooks,
                             QWidget *parent)
    : QWidget(parent),
      m_instanceId(instanceId),
      m_hooks(std::move(hooks)) {
  setObjectName(QStringLiteral("dashboardView.") + m_instanceId);
  setProperty("paleo.viewInstanceId", m_instanceId);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  setMinimumSize(0, 0);

  auto *lay = new QVBoxLayout(this);
  lay->setContentsMargins(0, 0, 0, 0);
  lay->setSpacing(0);
  const CatalogQuery catalog = m_hooks.catalogProvider ? m_hooks.catalogProvider() : CatalogQuery();
  m_page = new ProjectStatisticsPage(catalog, m_hooks.docService.data(), this);
  m_page->setMinimumSize(0, 0);
  lay->addWidget(m_page, 1);

  connect(m_page, &ProjectStatisticsPage::surveyMapRequested, this, [this] {
    if (m_hooks.onSurveyMapRequested)
      m_hooks.onSurveyMapRequested();
  });

  // 与数据预览中的 project_dashboard 同等级：接入完整宿主上下文并订阅变更广播。
  bindHostBridge();
  if (!m_hostBridge) m_page->setHostContext(m_hooks.hostContext);

  if (m_hooks.linkageHub) {
    m_hooks.linkageHub->registerView(m_instanceId, m_channel, ViewCapability::None, {});
  }
  m_statusReadout.primaryMetrics = tr("工区看板");
}

DashboardView::~DashboardView() {
  if (m_hooks.linkageHub)
    m_hooks.linkageHub->unregisterView(m_instanceId);
}

QString DashboardView::viewTypeId() const {
  return QString::fromLatin1(ViewTypeIds::kDashboard);
}

QWidget *DashboardView::createContextToolWidget(QWidget *parent) {
  auto *host = new QWidget(parent);
  host->setObjectName(QStringLiteral("dashboardContextTools.") + m_instanceId);
  auto *lay = new QHBoxLayout(host);
  lay->setContentsMargins(0, 0, 0, 0);
  lay->setSpacing(PaleoTheme::tokens().spacingXs);
  auto *btn = new QToolButton(host);
  btn->setObjectName(QStringLiteral("dashboardCtxSurveyMap"));
  btn->setText(tr("测区全景图"));
  btn->setToolTip(tr("打开测区全景地图"));
  btn->setAutoRaise(true);
  btn->setFixedHeight(24);
  btn->setFocusPolicy(Qt::TabFocus);
  QPointer<DashboardView> self(this);
  connect(btn, &QToolButton::clicked, this, [self] {
    if (self && self->m_hooks.onSurveyMapRequested)
      self->m_hooks.onSurveyMapRequested();
  });
  paleo::ui::compactButton(btn);
  lay->addWidget(btn);
  return host;
}

QList<DataItemRef> DashboardView::boundItems() const {
  return m_primaryItem.isValid() ? QList<DataItemRef>{m_primaryItem} : QList<DataItemRef>{};
}

paleo::VoidResult DashboardView::bindPrimary(const DataItemRef &item) {
  m_primaryItem = item;
  emit titleChanged(title());
  return paleo::VoidResult::ok({});
}

QString DashboardView::title() const {
  return tr("工区看板");
}

void DashboardView::bindHostBridge() {
  paleo::dashboard::WorkspaceDashboardHostBridge *bridge = m_hooks.hostBridge.data();
  if (!bridge) bridge = paleo::dashboard::WorkspaceDashboardHostBridge::findFor(this);
  if (!bridge || !m_page) return;
  m_hostBridge = bridge;
  connect(bridge, &paleo::dashboard::WorkspaceDashboardHostBridge::hostContextChanged, this,
          [this] { applyBridgeHostContext(); });
  connect(bridge, &paleo::dashboard::WorkspaceDashboardHostBridge::dataChanged, this, [this] {
    if (!m_page) return;
    syncCatalogFromProvider();
    m_page->notifyDataChanged();
  });
  applyBridgeHostContext();
}

void DashboardView::applyBridgeHostContext(bool refreshNow) {
  if (!m_page || !m_hostBridge) return;
  // 桥尚未发布上下文时保留 hooks 自带的 hostContext，避免用空上下文覆盖。
  if (m_hostBridge->hasHostContext())
    m_page->setHostContext(m_hostBridge->hostContext(), refreshNow);
  else
    m_page->setHostContext(m_hooks.hostContext, refreshNow);
}

void DashboardView::syncCatalogFromProvider(bool refreshNow) {
  // 切工程时目录对象可能被替换：每次通知/激活都按提供者重新取目录。
  if (m_page && m_hooks.catalogProvider) m_page->setCatalog(m_hooks.catalogProvider(), refreshNow);
}

void DashboardView::onViewActivated() {
  if (!m_page) return;
  if (!m_hostBridge) bindHostBridge(); // 构造时尚未挂到窗口下的情况
  if (m_hostBridge) applyBridgeHostContext(false);
  syncCatalogFromProvider(false);
  // 切回即最新：合并宿主上下文与目录同步后仅执行一次强制刷新，避免重复刷新与重复发信号。
  m_page->forceRefresh();
}

void DashboardView::setLinkageChannel(LinkageChannel channel) {
  m_channel = channel;
  if (m_hooks.linkageHub)
    m_hooks.linkageHub->setViewChannel(m_instanceId, channel);
}

std::shared_ptr<IPaleoViewFactory> createDashboardViewFactory(DashboardViewHooks hooks) {
  return std::make_shared<DashboardViewFactory>(std::move(hooks));
}
