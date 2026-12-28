// 层：测试壳
#include <QtTest>

#include "../../src/ui/chrome/workbenchcontexttoolbar.h"
#include "../../src/ui/chrome/workbenchinspector.h"
#include "../../src/ui/host/ipaleoview.h"
#include "../../src/ui/host/viewregistry.h"
#include "../../src/ui/paleotheme.h"
#include "../../src/ui/workspace/builtinviewfactories.h"
#include "../../src/ui/workspace/viewinteractionbanner.h"
#include "../../src/ui/workspace/workspaceinspectorpanel.h"
#include "../../src/ui/workspacedockdocuments.h"

#include <QLabel>
#include <QSignalSpy>
#include <QStackedWidget>
#include <QTabBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>

using namespace paleo::workspace;

namespace {

class ToolStubView final : public IPaleoView {
public:
  ToolStubView(QString instanceId, QString typeId, QWidget *parent)
      : m_instanceId(std::move(instanceId)),
        m_typeId(std::move(typeId)),
        m_widget(new QWidget(parent)) {}

  QString viewInstanceId() const override { return m_instanceId; }
  QString viewTypeId() const override { return m_typeId; }
  QWidget *widget() const override { return m_widget; }
  DataItemRef primaryItem() const override { return {}; }
  QList<DataItemRef> boundItems() const override { return {}; }
  paleo::VoidResult bindPrimary(const DataItemRef &) override { return paleo::VoidResult::ok({}); }
  QString title() const override { return m_instanceId; }

  QWidget *createContextToolWidget(QWidget *parent) override {
    ++toolCreateCount;
    auto *w = new QToolButton(parent);
    w->setObjectName(QStringLiteral("stubTool.") + m_instanceId);
    w->setText(m_instanceId);
    return w;
  }

  int toolCreateCount = 0;

private:
  QString m_instanceId;
  QString m_typeId;
  QWidget *m_widget = nullptr;
};

} // namespace

class TstWorkspaceContextBar : public QObject {
  Q_OBJECT
private slots:
  void testViewInteractionBannerLifecycle() {
    QWidget host;
    ViewInteractionBanner banner(&host,
                                 QStringLiteral("mapInteractionContext"),
                                 QStringLiteral("mapInteractionHint"),
                                 QStringLiteral("stopMapToolButton"));
    QVERIFY(banner.isHidden());
    QVERIFY(!banner.isOperationActive());
    QVERIFY(!banner.stopButton()->isEnabled());

    QSignalSpy stopped(&banner, &ViewInteractionBanner::stopRequested);
    banner.setOperationState(true,
                             QStringLiteral("标注点"),
                             QStringLiteral("L-01"),
                             QStringLiteral("单击添加特殊点位"),
                             QStringLiteral("结束当前标注操作"));
    QVERIFY(!banner.isHidden());
    QVERIFY(banner.isOperationActive());
    QVERIFY(banner.stopButton()->isEnabled());
    QVERIFY(banner.hintLabel()->text().contains(QStringLiteral("标注点")));
    QVERIFY(banner.hintLabel()->text().contains(QStringLiteral("L-01")));
    QCOMPARE(banner.stopButton()->toolTip(), QStringLiteral("结束当前标注操作"));

    banner.stopButton()->click();
    QCOMPARE(stopped.count(), 1);

    banner.setOperationState(false, QStringLiteral("浏览"), QStringLiteral("L-01"), QString());
    QVERIFY(banner.isHidden());
    QVERIFY(!banner.isOperationActive());
    QVERIFY(!banner.stopButton()->isEnabled());
  }

  void testWorkbenchContextToolbarVisibilityAndToolCaching() {
    QWidget window;
    auto *layout = new QVBoxLayout(&window);
    paleo::chrome::WorkbenchContextToolbar bar(&window);
    layout->addWidget(&bar);

    auto *stratBar = new QWidget(&window);
    stratBar->setObjectName(QStringLiteral("mockStratBar"));
    bar.setStratigraphicWidget(stratBar);

    // 2D map default: spatial slot visible.
    bar.setViewContext(QStringLiteral("compose"), QString::fromLatin1(ViewTypeIds::kMap2D), true);
    QCOMPARE(bar.activeViewTypeId(), QString::fromLatin1(ViewTypeIds::kMap2D));
    QVERIFY(bar.isSpatialSlotVisible());

    // Non-spatial doc view hides spatial slot.
    bar.setViewContext(QStringLiteral("data"), QString::fromLatin1(ViewTypeIds::kOffice), false);
    QCOMPARE(bar.activeViewTypeId(), QString::fromLatin1(ViewTypeIds::kOffice));
    QVERIFY(!bar.isSpatialSlotVisible());

    // Edit & read-only state: read-only keeps the edit tools hidden even while editing.
    bar.setViewContext(QStringLiteral("compose"), QString::fromLatin1(ViewTypeIds::kMap2D), true);
    bar.setEditState(true, true);
    QVERIFY(bar.isEditing());
    QVERIFY(!bar.isEditToolsVisible());
    bar.setEditState(true, false);
    QVERIFY(bar.isEditing());
    QVERIFY(bar.isEditToolsVisible());
    bar.setEditState(false, false);
    QVERIFY(!bar.isEditing());

    // Linkage channel tracking.
    bar.setLinkageChannel(LinkageChannel::B);
    QCOMPARE(bar.linkageChannel(), LinkageChannel::B);
    bar.setLinkageChannel(LinkageChannel::None);
    QCOMPARE(bar.linkageChannel(), LinkageChannel::None);

    // Custom IPaleoView context tool widget is cached per viewInstanceId.
    ToolStubView viewA(QStringLiteral("sec-a"), QString::fromLatin1(ViewTypeIds::kSeismicSection), &window);
    bar.setActiveViewTools(viewA.viewTypeId(), &viewA);
    QCOMPARE(viewA.toolCreateCount, 1);
    QVERIFY(bar.isViewToolsVisible());
    bar.setActiveViewTools(viewA.viewTypeId(), &viewA);
    QCOMPARE(viewA.toolCreateCount, 1);

    bar.clearCachedViewTools(viewA.viewInstanceId());
    QVERIFY(!bar.isViewToolsVisible());
  }

  void testWorkbenchInspectorProviderAdapter() {
    QWidget window;
    paleo::chrome::WorkbenchInspector inspector(&window);
    auto *panel = new WorkspaceInspectorPanel(&window);
    panel->setActiveViewContext(QString::fromLatin1(ViewTypeIds::kMap2D),
                                QStringLiteral("二维地图"),
                                QStringLiteral("m1"),
                                LinkageChannel::A, 1, false);
    inspector.setInspectorProvider(panel);
    QCOMPARE(inspector.inspectorProvider(), static_cast<paleo::chrome::IInspectorProvider *>(panel));
    QCOMPARE(panel->inspectorWidget(), static_cast<QWidget *>(panel));
    QCOMPARE(panel->title(), panel->summaryTitle());
  }

  void testWorkspaceDockDocumentsDirtyAndReadOnly() {
    QWidget window;
    QTabBar tabs(&window);
    QStackedWidget stack(&window);
    WorkspaceDockDocuments::Host host;
    host.currentPage = [] { return QStringLiteral("data"); };
    host.showPage = [](const QString &) {};
    host.showStartup = [] {};
    WorkspaceDockDocuments docs(&tabs, &stack, host);

    auto *content = new QWidget(&window);
    QVERIFY(docs.adoptDocument(QStringLiteral("preview:sec1"), content, QStringLiteral("L-01"), true));
    QCOMPARE(docs.documentTitle(QStringLiteral("preview:sec1")), QStringLiteral("L-01"));

    docs.setDocumentViewType(QStringLiteral("preview:sec1"),
                             QString::fromLatin1(ViewTypeIds::kSeismicSection));
    QCOMPARE(docs.documentViewType(QStringLiteral("preview:sec1")),
             QString::fromLatin1(ViewTypeIds::kSeismicSection));

    docs.setDocumentDirty(QStringLiteral("preview:sec1"), true);
    QVERIFY(docs.isDocumentDirty(QStringLiteral("preview:sec1")));
    QCOMPARE(docs.documentTitle(QStringLiteral("preview:sec1")), QStringLiteral("● L-01"));

    docs.renameDocument(QStringLiteral("preview:sec1"), QStringLiteral("L-01-rev2"));
    QCOMPARE(docs.documentTitle(QStringLiteral("preview:sec1")), QStringLiteral("● L-01-rev2"));

    docs.setDocumentReadOnly(QStringLiteral("preview:sec1"), true);
    QVERIFY(docs.isDocumentReadOnly(QStringLiteral("preview:sec1")));
    QCOMPARE(docs.documentTitle(QStringLiteral("preview:sec1")), QStringLiteral("● L-01-rev2 [只读]"));

    docs.setDocumentDirty(QStringLiteral("preview:sec1"), false);
    docs.setDocumentReadOnly(QStringLiteral("preview:sec1"), false);
    QCOMPARE(docs.documentTitle(QStringLiteral("preview:sec1")), QStringLiteral("L-01-rev2"));
  }

  void testBuiltinViewFactoriesRegistrationAndMatching() {
    ViewRegistry reg;
    registerBuiltinViewFactories(&reg);
    QCOMPARE(reg.count(), 9);
    // Idempotent second call.
    registerBuiltinViewFactories(&reg);
    QCOMPARE(reg.count(), 9);

    const QString kAsset = QString::fromLatin1(DataItemKinds::kCatalogAsset);
    const auto wellPrimary = reg.primaryDescriptorFor(
        {kAsset, QStringLiteral("a1"), {}, {}}, QStringLiteral("well_log"));
    QVERIFY(wellPrimary.has_value());
    QCOMPARE(wellPrimary->viewTypeId, QString::fromLatin1(ViewTypeIds::kWellComposite));

    const auto seismicPrimary = reg.primaryDescriptorFor(
        {kAsset, QStringLiteral("s1"), {}, {}}, QStringLiteral("seismic"));
    QVERIFY(seismicPrimary.has_value());
    QCOMPARE(seismicPrimary->viewTypeId, QString::fromLatin1(ViewTypeIds::kSeismic3D));
    QCOMPARE(seismicPrimary->maxActiveInstances, 2);

    const auto sectionPrimary = reg.primaryDescriptorFor(
        {QString::fromLatin1(DataItemKinds::kSeismicSectionObject), QStringLiteral("sec1"), {}, {}});
    QVERIFY(sectionPrimary.has_value());
    QCOMPARE(sectionPrimary->viewTypeId, QString::fromLatin1(ViewTypeIds::kSeismicSection));

    const auto faciesPrimary = reg.primaryDescriptorFor(
        {kAsset, QStringLiteral("f1"), {}, {}}, QStringLiteral("facies_polygons"));
    QVERIFY(faciesPrimary.has_value());
    QCOMPARE(faciesPrimary->viewTypeId, QString::fromLatin1(ViewTypeIds::kMap2D));

    const auto docPrimary = reg.primaryDescriptorFor(
        {kAsset, QStringLiteral("d1"), {}, {}}, QStringLiteral("document"));
    QVERIFY(docPrimary.has_value());
    QCOMPARE(docPrimary->viewTypeId, QString::fromLatin1(ViewTypeIds::kOffice));
  }
};

#include "../support/paleo_qtest_batch.h"
PALEO_QTEST_MAIN(TstWorkspaceContextBar)
#include "tst_workspacecontextbar.moc"
