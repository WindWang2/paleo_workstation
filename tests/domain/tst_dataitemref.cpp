// 层：测试壳
#include <QtTest>

#include "../../src/domain/workspace/dataitemref.h"
#include "../../src/domain/workspace/viewlayoutnode.h"
#include "../../src/domain/workspace/viewlinkageevent.h"
#include "../../src/services/workspace/viewdescriptor.h"

#include <QHash>

using namespace paleo::workspace;

class TstDataItemRef : public QObject {
  Q_OBJECT
private slots:
  void testDataItemRefCanonicalRoundTrip() {
    DataItemRef simple{QString::fromLatin1(DataItemKinds::kSeismicSectionObject),
                       QStringLiteral("sec-a"),
                       {},
                       {}};
    QVERIFY(simple.isValid());
    const QString key = simple.toCanonicalKey();
    QCOMPARE(key, QStringLiteral("seismic_section_object:sec-a"));
    const auto parsedSimple = DataItemRef::fromCanonicalKey(key);
    QVERIFY2(parsedSimple.hasValue(), qPrintable(parsedSimple.message()));
    QCOMPARE(parsedSimple.value(), simple);

    DataItemRef complex{QString::fromLatin1(DataItemKinds::kCatalogAsset),
                        QStringLiteral("工区:A@1#2%3"),
                        QStringLiteral("rev:2026@1"),
                        QStringLiteral("inline:120#trace")};
    const QString complexKey = complex.toCanonicalKey();
    const auto parsedComplex = DataItemRef::fromCanonicalKey(complexKey);
    QVERIFY2(parsedComplex.hasValue(), qPrintable(parsedComplex.message()));
    QCOMPARE(parsedComplex.value(), complex);

    const auto mapRes = DataItemRef::fromVariantMap(complex.toVariantMap());
    QVERIFY2(mapRes.hasValue(), qPrintable(mapRes.message()));
    QCOMPARE(mapRes.value(), complex);

    QHash<DataItemRef, int> table;
    table.insert(complex, 7);
    QCOMPARE(table.value(parsedComplex.value()), 7);
  }

  void testDataItemRefInvalidKeys() {
    DataItemRef invalid;
    QVERIFY(!invalid.isValid());
    QVERIFY(invalid.toCanonicalKey().isEmpty());

    const auto emptyRes = DataItemRef::fromCanonicalKey(QStringLiteral("   "));
    QVERIFY(!emptyRes);
    QCOMPARE(emptyRes.code(), QStringLiteral("data_item.empty_key"));

    const QStringList badKeys = {
        QStringLiteral("no_colon"),
        QStringLiteral(":missing_kind"),
        QStringLiteral("missing_id:"),
        QStringLiteral("asset:id@"),
        QStringLiteral("asset:id#"),
        QStringLiteral("asset:id@v1@v2"),
        QStringLiteral("asset:id#s1#s2"),
        QStringLiteral("asset:bad%ZZ"),
    };
    for (const QString &bad : badKeys) {
      const auto res = DataItemRef::fromCanonicalKey(bad);
      QVERIFY2(!res, qPrintable(QStringLiteral("Expected failure for key: %1").arg(bad)));
      QCOMPARE(res.code(), QStringLiteral("data_item.invalid_format"));
    }

    const auto badMap = DataItemRef::fromVariantMap({{QStringLiteral("kind"), QStringLiteral("x")}});
    QVERIFY(!badMap);
    QCOMPARE(badMap.code(), QStringLiteral("data_item.invalid_format"));
  }

  void testLinkageChannelRoundTrip() {
    QCOMPARE(linkageChannelId(LinkageChannel::None), QStringLiteral("none"));
    QCOMPARE(linkageChannelId(LinkageChannel::A), QStringLiteral("A"));
    QCOMPARE(linkageChannelId(LinkageChannel::B), QStringLiteral("B"));
    QCOMPARE(linkageChannelId(LinkageChannel::C), QStringLiteral("C"));

    QCOMPARE(linkageChannelFromId(QStringLiteral("a")), LinkageChannel::A);
    QCOMPARE(linkageChannelFromId(QStringLiteral(" B ")), LinkageChannel::B);
    QCOMPARE(linkageChannelFromId(QStringLiteral("c")), LinkageChannel::C);
    QCOMPARE(linkageChannelFromId(QStringLiteral("unknown")), LinkageChannel::None);
  }

  void testViewLayoutNodeTreeAndRoundTrip() {
    const DataItemRef mapRef{QString::fromLatin1(DataItemKinds::kQgisLayer), QStringLiteral("main"), {}, {}};
    const DataItemRef secRef{QString::fromLatin1(DataItemKinds::kSeismicSectionObject), QStringLiteral("sec-1"), {}, {}};
    const DataItemRef wellRef{QString::fromLatin1(DataItemKinds::kModelWell), QStringLiteral("W-1"), {}, {}};

    ViewLayoutNode root = ViewLayoutNode::makeLeaf(
        QStringLiteral("pane-map"), QString::fromLatin1(ViewTypeIds::kMap2D), mapRef, LinkageChannel::A);
    QVERIFY(root.isValid());
    QCOMPARE(root.leafCount(), 1);
    QVERIFY(!root.removeLeaf(QStringLiteral("pane-map")));

    QVERIFY(root.splitLeaf(
        QStringLiteral("pane-map"), Qt::Horizontal, false,
        ViewLayoutNode::makeLeaf(QStringLiteral("pane-sec"),
                                 QString::fromLatin1(ViewTypeIds::kSeismicSection),
                                 secRef, LinkageChannel::A, {wellRef},
                                 {{QStringLiteral("gain"), 2.0}}),
        0.95)); // clamped to 0.9
    QVERIFY(root.isValid());
    QCOMPARE(root.leafCount(), 2);
    QCOMPARE(root.ratio, 0.9);
    QCOMPARE(root.leafInstanceIds(), (QStringList{QStringLiteral("pane-map"), QStringLiteral("pane-sec")}));

    // Reject duplicate leaf id.
    QVERIFY(!root.splitLeaf(
        QStringLiteral("pane-sec"), Qt::Vertical, true,
        ViewLayoutNode::makeLeaf(QStringLiteral("pane-map"), QString::fromLatin1(ViewTypeIds::kMap2D))));

    QVERIFY(root.splitLeaf(
        QStringLiteral("pane-sec"), Qt::Vertical, true,
        ViewLayoutNode::makeLeaf(QStringLiteral("pane-well"),
                                 QString::fromLatin1(ViewTypeIds::kWellComposite),
                                 wellRef, LinkageChannel::B),
        0.02)); // clamped to 0.1
    QCOMPARE(root.leafCount(), 3);

    const QVariantMap serialized = root.toVariantMap();
    const auto restored = ViewLayoutNode::fromVariantMap(serialized);
    QVERIFY2(restored.hasValue(), qPrintable(restored.message()));
    QCOMPARE(restored.value().leafCount(), 3);
    QCOMPARE(restored.value().leafInstanceIds(), root.leafInstanceIds());
    const ViewLayoutNode *secLeaf = restored.value().findLeaf(QStringLiteral("pane-sec"));
    QVERIFY(secLeaf != nullptr);
    QCOMPARE(secLeaf->primaryItem, secRef);
    QCOMPARE(secLeaf->overlayItems, QList<DataItemRef>{wellRef});
    QCOMPARE(secLeaf->linkageChannel, LinkageChannel::A);
    QCOMPARE(secLeaf->viewState.value(QStringLiteral("gain")).toDouble(), 2.0);

    ViewLayoutNode mutableTree = restored.value();
    QVERIFY(mutableTree.swapLeaves(QStringLiteral("pane-map"), QStringLiteral("pane-well")));
    QCOMPARE(mutableTree.leafInstanceIds().first(), QStringLiteral("pane-well"));

    QVERIFY(mutableTree.removeLeaf(QStringLiteral("pane-sec")));
    QCOMPARE(mutableTree.leafCount(), 2);
    QVERIFY(mutableTree.findLeaf(QStringLiteral("pane-sec")) == nullptr);
    QVERIFY(mutableTree.removeLeaf(QStringLiteral("pane-well")));
    QCOMPARE(mutableTree.kind, ViewLayoutNode::NodeKind::Leaf);
    QCOMPARE(mutableTree.viewInstanceId, QStringLiteral("pane-map"));
  }

  void testViewLayoutNodeInvalidSerialization() {
    const auto badKind = ViewLayoutNode::fromVariantMap({{QStringLiteral("kind"), QStringLiteral("grid")}});
    QVERIFY(!badKind);
    QCOMPARE(badKind.code(), QStringLiteral("layout.invalid_kind"));

    const auto badRatio = ViewLayoutNode::fromVariantMap({
        {QStringLiteral("kind"), QStringLiteral("split")},
        {QStringLiteral("orientation"), QStringLiteral("horizontal")},
        {QStringLiteral("ratio"), 0.01},
        {QStringLiteral("first"), ViewLayoutNode::makeLeaf(QStringLiteral("a"), QStringLiteral("v")).toVariantMap()},
        {QStringLiteral("second"), ViewLayoutNode::makeLeaf(QStringLiteral("b"), QStringLiteral("v")).toVariantMap()},
    });
    QVERIFY(!badRatio);
    QCOMPARE(badRatio.code(), QStringLiteral("layout.invalid_ratio"));

    const auto dupIds = ViewLayoutNode::fromVariantMap({
        {QStringLiteral("kind"), QStringLiteral("split")},
        {QStringLiteral("orientation"), QStringLiteral("vertical")},
        {QStringLiteral("ratio"), 0.5},
        {QStringLiteral("first"), ViewLayoutNode::makeLeaf(QStringLiteral("same"), QStringLiteral("v")).toVariantMap()},
        {QStringLiteral("second"), ViewLayoutNode::makeLeaf(QStringLiteral("same"), QStringLiteral("v")).toVariantMap()},
    });
    QVERIFY(!dupIds);
    QCOMPARE(dupIds.code(), QStringLiteral("layout.duplicate_leaf_id"));
  }

  void testViewTypeDescriptorMatching() {
    ViewTypeDescriptor desc;
    desc.viewTypeId = QString::fromLatin1(ViewTypeIds::kMap2D);
    desc.displayName = QStringLiteral("2D Map");
    desc.capabilities = ViewCapability::SupportsOverlayDrop | ViewCapability::Editable;
    desc.bindings = {
        {QStringLiteral("*"), {}, ViewBindingRole::Secondary, 1},
        {QString::fromLatin1(DataItemKinds::kCatalogAsset), QStringLiteral("well_log"), ViewBindingRole::Overlay, 10},
        {QString::fromLatin1(DataItemKinds::kCatalogAsset), QStringLiteral("facies_polygons"), ViewBindingRole::Primary, 5},
    };
    QVERIFY(desc.isValid());

    const DataItemRef facies{QString::fromLatin1(DataItemKinds::kCatalogAsset), QStringLiteral("f1"), {}, {}};
    const auto mFacies = desc.matchDataItem(facies, QStringLiteral("facies_polygons"));
    QVERIFY(mFacies.matched);
    QCOMPARE(mFacies.role, ViewBindingRole::Primary);
    QVERIFY(mFacies.exactAssetType);

    const DataItemRef well{QString::fromLatin1(DataItemKinds::kCatalogAsset), QStringLiteral("w1"), {}, {}};
    QVERIFY(desc.supportsOverlay(well, QStringLiteral("well_log")));
    QVERIFY(!desc.supportsOverlay(well, QStringLiteral("document")));

    desc.capabilities = ViewCapability::None;
    QVERIFY(!desc.supportsOverlay(well, QStringLiteral("well_log")));
  }
};

#include "../support/paleo_qtest_batch.h"
PALEO_QTEST_MAIN(TstDataItemRef)
#include "tst_dataitemref.moc"
