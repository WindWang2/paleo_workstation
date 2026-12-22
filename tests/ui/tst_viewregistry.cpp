// 层：测试壳
#include <QtTest>

#include "../../src/ui/host/ipaleoview.h"
#include "../../src/ui/host/viewregistry.h"
#include "../../src/ui/workspace/builtinviewfactories.h"

#include <QSignalSpy>
#include <QWidget>

using namespace paleo::workspace;

namespace {

class StubView final : public IPaleoView {
public:
  StubView(QString instanceId, QString typeId, DataItemRef item, QWidget *parent)
      : m_instanceId(std::move(instanceId)),
        m_typeId(std::move(typeId)),
        m_item(std::move(item)),
        m_widget(new QWidget(parent)) {}
  ~StubView() override {
    if (!m_widget->parentWidget()) {
      delete m_widget;
    }
  }

  QString viewInstanceId() const override { return m_instanceId; }
  QString viewTypeId() const override { return m_typeId; }
  QWidget *widget() const override { return m_widget; }
  DataItemRef primaryItem() const override { return m_item; }
  QList<DataItemRef> boundItems() const override { return {m_item}; }
  paleo::VoidResult bindPrimary(const DataItemRef &item) override {
    m_item = item;
    return paleo::VoidResult::ok({});
  }
  QString title() const override { return m_instanceId; }

private:
  QString m_instanceId;
  QString m_typeId;
  DataItemRef m_item;
  QWidget *m_widget = nullptr;
};

class StubFactory final : public IPaleoViewFactory {
public:
  explicit StubFactory(ViewTypeDescriptor desc, bool failCreate = false, bool returnNull = false)
      : m_desc(std::move(desc)), m_failCreate(failCreate), m_returnNull(returnNull) {}

  const ViewTypeDescriptor &descriptor() const override { return m_desc; }

  paleo::Result<IPaleoView *> createView(const ViewOpenRequest &request, QWidget *parent) override {
    if (m_failCreate) {
      return paleo::Result<IPaleoView *>::error(
          QStringLiteral("stub.failed"), QStringLiteral("Intentional failure"));
    }
    if (m_returnNull) {
      return paleo::Result<IPaleoView *>::ok(nullptr);
    }
    return paleo::Result<IPaleoView *>::ok(
        new StubView(QStringLiteral("inst-") + m_desc.viewTypeId,
                     m_desc.viewTypeId, request.primaryItem, parent));
  }

private:
  ViewTypeDescriptor m_desc;
  bool m_failCreate = false;
  bool m_returnNull = false;
};

ViewTypeDescriptor makeDesc(const QString &id,
                            const QString &name,
                            QList<ViewBindingRule> bindings,
                            ViewCapabilities caps = ViewCapability::None) {
  ViewTypeDescriptor d;
  d.viewTypeId = id;
  d.displayName = name;
  d.bindings = std::move(bindings);
  d.capabilities = caps;
  return d;
}

} // namespace

class TstViewRegistry : public QObject {
  Q_OBJECT
private slots:
  void testRegisterUnregisterAndValidation() {
    ViewRegistry reg;
    QSignalSpy added(&reg, &ViewRegistry::factoryRegistered);
    QSignalSpy removed(&reg, &ViewRegistry::factoryUnregistered);

    const auto nullRes = reg.registerFactory(nullptr);
    QVERIFY(!nullRes);
    QCOMPARE(nullRes.code(), QStringLiteral("view.null_factory"));

    ViewTypeDescriptor invalidDesc;
    invalidDesc.viewTypeId = QString();
    invalidDesc.displayName = QStringLiteral("Bad");
    const auto invalidRes = reg.registerFactory(std::make_shared<StubFactory>(invalidDesc));
    QVERIFY(!invalidRes);
    QCOMPARE(invalidRes.code(), QStringLiteral("view.invalid_descriptor"));

    auto f1 = std::make_shared<StubFactory>(
        makeDesc(QString::fromLatin1(ViewTypeIds::kMap2D), QStringLiteral("Map"), {}));
    QVERIFY2(reg.registerFactory(f1).hasValue(), "first registration should succeed");
    QCOMPARE(reg.count(), 1);
    QVERIFY(reg.contains(QString::fromLatin1(ViewTypeIds::kMap2D)));
    QCOMPARE(added.count(), 1);

    const auto dupRes = reg.registerFactory(f1);
    QVERIFY(!dupRes);
    QCOMPARE(dupRes.code(), QStringLiteral("view.duplicate"));

    QVERIFY(reg.unregisterFactory(QString::fromLatin1(ViewTypeIds::kMap2D)));
    QCOMPARE(reg.count(), 0);
    QCOMPARE(removed.count(), 1);
    QVERIFY(!reg.unregisterFactory(QString::fromLatin1(ViewTypeIds::kMap2D)));
  }

  void testDeterministicMatchingAndOverlayFiltering() {
    ViewRegistry reg;
    const QString kAsset = QString::fromLatin1(DataItemKinds::kCatalogAsset);

    reg.registerFactory(std::make_shared<StubFactory>(makeDesc(
        QStringLiteral("view.generic"), QStringLiteral("Generic"),
        {{kAsset, {}, ViewBindingRole::Primary, 1}},
        ViewCapability::None)));
    reg.registerFactory(std::make_shared<StubFactory>(makeDesc(
        QStringLiteral("view.exact"), QStringLiteral("Exact"),
        {{kAsset, QStringLiteral("seismic"), ViewBindingRole::Primary, 0}},
        ViewCapability::SupportsOverlayDrop)));
    reg.registerFactory(std::make_shared<StubFactory>(makeDesc(
        QStringLiteral("view.overlay_yes"), QStringLiteral("OverlayYes"),
        {{kAsset, QStringLiteral("seismic"), ViewBindingRole::Overlay, 2}},
        ViewCapability::SupportsOverlayDrop)));
    reg.registerFactory(std::make_shared<StubFactory>(makeDesc(
        QStringLiteral("view.overlay_nocap"), QStringLiteral("OverlayNoCap"),
        {{kAsset, QStringLiteral("seismic"), ViewBindingRole::Overlay, 99}},
        ViewCapability::None)));

    const DataItemRef seis{kAsset, QStringLiteral("vol-1"), {}, {}};
    const auto primary = reg.primaryDescriptorFor(seis, QStringLiteral("seismic"));
    QVERIFY(primary.has_value());
    QCOMPARE(primary->viewTypeId, QStringLiteral("view.exact"));

    const auto overlays = reg.overlayDescriptorsFor(seis, QStringLiteral("seismic"));
    QCOMPARE(overlays.size(), 1);
    QCOMPARE(overlays.first().viewTypeId, QStringLiteral("view.overlay_yes"));

    const auto all = reg.allDescriptors();
    QCOMPARE(all.size(), 4);
    QCOMPARE(all.first().viewTypeId, QStringLiteral("view.exact"));
    QCOMPARE(all.last().viewTypeId, QStringLiteral("view.overlay_yes"));
  }

  void testCreateViewPathsAndErrorPropagation() {
    ViewRegistry reg;
    const QString kSection = QString::fromLatin1(DataItemKinds::kSeismicSectionObject);
    const DataItemRef secItem{kSection, QStringLiteral("sec-42"), {}, {}};

    ViewOpenRequest req;
    req.primaryItem = secItem;
    const auto noMatch = reg.createView(req);
    QVERIFY(!noMatch);
    QCOMPARE(noMatch.code(), QStringLiteral("view.no_match"));

    reg.registerFactory(std::make_shared<StubFactory>(makeDesc(
        QString::fromLatin1(ViewTypeIds::kSeismicSection),
        QStringLiteral("Seismic Section"),
        {{kSection, {}, ViewBindingRole::Primary, 10}})));
    reg.registerFactory(std::make_shared<StubFactory>(
        makeDesc(QStringLiteral("view.fail"), QStringLiteral("Fail"), {}), true, false));
    reg.registerFactory(std::make_shared<StubFactory>(
        makeDesc(QStringLiteral("view.null"), QStringLiteral("Null"), {}), false, true));

    QWidget parent;
    const auto okRes = reg.createView(req, &parent);
    QVERIFY2(okRes.hasValue(), qPrintable(okRes.message()));
    std::unique_ptr<IPaleoView> view(okRes.value());
    QCOMPARE(view->viewTypeId(), QString::fromLatin1(ViewTypeIds::kSeismicSection));
    QCOMPARE(view->primaryItem(), secItem);
    QVERIFY(view->widget() != nullptr);
    QCOMPARE(view->widget()->parentWidget(), &parent);
    QVERIFY(!view->isDirty());
    QVERIFY(view->mayClose());
    QVERIFY(!view->addOverlayItem(secItem));
    QCOMPARE(view->addOverlayItem(secItem).code(), QStringLiteral("view.overlay_unsupported"));

    ViewOpenRequest missingReq;
    missingReq.preferredViewTypeId = QStringLiteral("view.missing");
    const auto notFound = reg.createView(missingReq, &parent);
    QVERIFY(!notFound);
    QCOMPARE(notFound.code(), QStringLiteral("view.not_found"));

    ViewOpenRequest failReq;
    failReq.preferredViewTypeId = QStringLiteral("view.fail");
    const auto failRes = reg.createView(failReq, &parent);
    QVERIFY(!failRes);
    QCOMPARE(failRes.code(), QStringLiteral("stub.failed"));

    ViewOpenRequest nullReq;
    nullReq.preferredViewTypeId = QStringLiteral("view.null");
    const auto nullRes = reg.createView(nullReq, &parent);
    QVERIFY(!nullRes);
    QCOMPARE(nullRes.code(), QStringLiteral("view.create_failed"));
  }

  void testPlaceholderHostViewAndOpenInHostContract() {
    ViewRegistry reg;
    QString lastPreferred;
    bool allowOpen = true;
    BuiltinViewCallbacks cb;
    cb.openInHost = [&](const ViewOpenRequest &req) {
      lastPreferred = req.preferredViewTypeId;
      return allowOpen;
    };

    registerBuiltinViewFactories(&reg, cb);
    const int initialCount = reg.count();
    QVERIFY(initialCount >= 9);
    // Idempotent re-registration must not duplicate factories.
    registerBuiltinViewFactories(&reg, cb);
    QCOMPARE(reg.count(), initialCount);

    const DataItemRef secItem{QString::fromLatin1(DataItemKinds::kSeismicSectionObject),
                              QStringLiteral("sec-99"), {}, {}};
    ViewOpenRequest req;
    req.primaryItem = secItem;
    req.preferredViewTypeId = QString::fromLatin1(ViewTypeIds::kSeismicSection);

    QWidget parent;
    const auto okRes = reg.createView(req, &parent);
    QVERIFY2(okRes.hasValue(), qPrintable(okRes.message()));
    QCOMPARE(lastPreferred, QString::fromLatin1(ViewTypeIds::kSeismicSection));
    std::unique_ptr<IPaleoView> view(okRes.value());
    QCOMPARE(view->widget()->objectName(),
             QStringLiteral("viewHostPlaceholder.") + QString::fromLatin1(ViewTypeIds::kSeismicSection));
    QCOMPARE(view->primaryItem(), secItem);

    const DataItemRef rebound{QString::fromLatin1(DataItemKinds::kSeismicSectionObject),
                              QStringLiteral("sec-100"), {}, {}};
    QVERIFY(view->bindPrimary(rebound).hasValue());
    QCOMPARE(view->primaryItem(), rebound);

    allowOpen = false;
    const auto declined = reg.createView(req, &parent);
    QVERIFY(!declined);
    QCOMPARE(declined.code(), QStringLiteral("view.host_open_failed"));
  }
};

#include "../support/paleo_qtest_batch.h"
PALEO_QTEST_MAIN(TstViewRegistry)
#include "tst_viewregistry.moc"
