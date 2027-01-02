// 层：测试壳
#include <QtTest>

#include "../../src/services/workspace/viewdescriptor.h"
#include "../../src/workflow/workspace/workspacesessionservice.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

using namespace paleo::workspace;

class TstWorkspaceSession : public QObject {
  Q_OBJECT
private slots:
  void testBuiltinPresetsValidity() {
    const auto presets = WorkspaceSessionService::builtinPresets();
    QCOMPARE(presets.size(), 5);

    const auto triple = WorkspaceSessionService::builtinPreset(
        QString::fromLatin1(CompositePresetIds::kSeismic3DTriple));
    QVERIFY(triple.has_value());
    QVERIFY(triple->builtin);
    QVERIFY(triple->rootLayout.isValid());
    QCOMPARE(triple->rootLayout.leafCount(), 3);

    const auto split = WorkspaceSessionService::builtinPreset(
        QString::fromLatin1(CompositePresetIds::kMapSeismicSplit));
    QVERIFY(split.has_value());
    QVERIFY(split->builtin);
    QVERIFY(split->rootLayout.isValid());
    QCOMPARE(split->rootLayout.leafCount(), 2);

    const auto joint = WorkspaceSessionService::builtinPreset(
        QString::fromLatin1(CompositePresetIds::kWellSeismicJoint));
    QVERIFY(joint.has_value());
    QVERIFY(joint->builtin);
    QVERIFY(joint->rootLayout.isValid());
    QCOMPARE(joint->rootLayout.leafCount(), 4);

    const auto paleo = WorkspaceSessionService::builtinPreset(
        QString::fromLatin1(CompositePresetIds::kPaleoMultiEvidence));
    QVERIFY(paleo.has_value());
    QCOMPARE(paleo->rootLayout.leafCount(), 3);

    const auto corr = WorkspaceSessionService::builtinPreset(
        QString::fromLatin1(CompositePresetIds::kCrosswellStratigraphy));
    QVERIFY(corr.has_value());
    QCOMPARE(corr->rootLayout.leafCount(), 3);
  }

  void testCustomPresetCrudAndProtection() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("presets.json"));

    CompositePreset badOverwrite;
    badOverwrite.id = QString::fromLatin1(CompositePresetIds::kWellSeismicJoint);
    badOverwrite.name = QStringLiteral("Overwrite");
    badOverwrite.rootLayout = ViewLayoutNode::makeLeaf(
        QStringLiteral("p1"), QString::fromLatin1(ViewTypeIds::kMap2D));
    const auto protRes = WorkspaceSessionService::saveCustomPreset(path, badOverwrite);
    QVERIFY(!protRes);
    QCOMPARE(protRes.code(), QStringLiteral("preset.builtin_protected"));

    CompositePreset custom;
    custom.id = QStringLiteral("custom.my_pair");
    custom.name = QStringLiteral("My Pair");
    custom.description = QStringLiteral("Side by side");
    custom.rootLayout = ViewLayoutNode::makeSplit(
        Qt::Horizontal, 0.5,
        ViewLayoutNode::makeLeaf(QStringLiteral("l"), QString::fromLatin1(ViewTypeIds::kMap2D), {}, LinkageChannel::A),
        ViewLayoutNode::makeLeaf(QStringLiteral("r"), QString::fromLatin1(ViewTypeIds::kSeismicSection), {}, LinkageChannel::A));
    QVERIFY2(WorkspaceSessionService::saveCustomPreset(path, custom).hasValue(), "save custom preset");

    const auto loaded = WorkspaceSessionService::loadCustomPresets(path);
    QVERIFY2(loaded.hasValue(), qPrintable(loaded.message()));
    QCOMPARE(loaded.value().size(), 1);
    QCOMPARE(loaded.value().first().id, QStringLiteral("custom.my_pair"));
    QCOMPARE(loaded.value().first().rootLayout.leafCount(), 2);

    const auto rmBuiltin = WorkspaceSessionService::removeCustomPreset(
        path, QString::fromLatin1(CompositePresetIds::kWellSeismicJoint));
    QVERIFY(!rmBuiltin);
    QCOMPARE(rmBuiltin.code(), QStringLiteral("preset.builtin_protected"));

    QVERIFY2(WorkspaceSessionService::removeCustomPreset(path, QStringLiteral("custom.my_pair")).hasValue(),
             "remove custom preset");
    const auto emptyAfter = WorkspaceSessionService::loadCustomPresets(path);
    QVERIFY(emptyAfter.hasValue());
    QVERIFY(emptyAfter.value().isEmpty());
  }

  void testSessionFileRoundTripAndErrors() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("session.json"));

    WorkspaceSessionSnapshot snap;
    snap.projectPath = QStringLiteral("C:/demo/area.qgz");
    WorkspaceTabSnapshot tab;
    tab.tabId = QStringLiteral("composite:preset.well_seismic_joint");
    tab.title = QStringLiteral("井震联合解释");
    tab.isComposite = true;
    tab.active = true;
    tab.focusedPaneId = QStringLiteral("joint-section");
    tab.layout = WorkspaceSessionService::builtinPreset(
                     QString::fromLatin1(CompositePresetIds::kWellSeismicJoint))
                     ->rootLayout;
    snap.tabs.append(tab);

    QVERIFY2(WorkspaceSessionService::saveSessionFile(path, snap).hasValue(), "save session");
    const auto restored = WorkspaceSessionService::loadSessionFile(path);
    QVERIFY2(restored.hasValue(), qPrintable(restored.message()));
    QCOMPARE(restored.value().projectPath, snap.projectPath);
    QCOMPARE(restored.value().tabs.size(), 1);
    QCOMPARE(restored.value().tabs.first().focusedPaneId, QStringLiteral("joint-section"));
    QCOMPARE(restored.value().tabs.first().layout.leafCount(), 4);

    const QString corruptPath = dir.filePath(QStringLiteral("corrupt.json"));
    QFile f(corruptPath);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write("{ not valid json");
    f.close();
    const auto corruptRes = WorkspaceSessionService::loadSessionFile(corruptPath);
    QVERIFY(!corruptRes);
    QCOMPARE(corruptRes.code(), QStringLiteral("workspace.invalid_json"));

    const auto badVer = WorkspaceSessionService::fromVariantMap({{QStringLiteral("version"), 99}});
    QVERIFY(!badVer);
    QCOMPARE(badVer.code(), QStringLiteral("workspace.unsupported_version"));

    const auto negVer = WorkspaceSessionService::fromVariantMap({{QStringLiteral("version"), -1}});
    QVERIFY(!negVer);
    QCOMPARE(negVer.code(), QStringLiteral("workspace.unsupported_version"));
  }

  void testLegacyV0MigrationToV1() {
    // Missing version key upgrades cleanly to v1 with empty tabs list.
    const auto missingVer = WorkspaceSessionService::fromVariantMap(
        {{QStringLiteral("projectPath"), QStringLiteral("C:/legacy/area.qgz")}});
    QVERIFY2(missingVer.hasValue(), qPrintable(missingVer.message()));
    QCOMPARE(missingVer.value().version, 1);
    QCOMPARE(missingVer.value().projectPath, QStringLiteral("C:/legacy/area.qgz"));
    QVERIFY(missingVer.value().tabs.isEmpty());

    // Explicit version 0 with tabs upgrades cleanly to v1.
    QVariantMap v0;
    v0.insert(QStringLiteral("version"), 0);
    v0.insert(QStringLiteral("projectPath"), QStringLiteral("C:/legacy/v0.qgz"));
    const QVariantList tabs{QVariantMap{
        {QStringLiteral("tabId"), QStringLiteral("sec:1")},
        {QStringLiteral("title"), QStringLiteral("Legacy Section")},
        {QStringLiteral("layout"),
         ViewLayoutNode::makeLeaf(QStringLiteral("p1"),
                                  QString::fromLatin1(ViewTypeIds::kSeismicSection))
             .toVariantMap()}}};
    v0.insert(QStringLiteral("tabs"), tabs);
    const auto migrated = WorkspaceSessionService::fromVariantMap(v0);
    QVERIFY2(migrated.hasValue(), qPrintable(migrated.message()));
    QCOMPARE(migrated.value().version, 1);
    QCOMPARE(migrated.value().tabs.size(), 1);
    QCOMPARE(migrated.value().tabs.first().tabId, QStringLiteral("sec:1"));
  }

  void testMultiTabMixedChannelsRoundTrip() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("multi-session.json"));

    WorkspaceSessionSnapshot snap;
    snap.projectPath = QStringLiteral("C:/demo/multi.qgz");

    WorkspaceTabSnapshot comp;
    comp.tabId = QStringLiteral("composite:mixed");
    comp.title = QStringLiteral("多频道联动");
    comp.isComposite = true;
    comp.active = true;
    comp.focusedPaneId = QStringLiteral("p-sec");
    comp.layout = ViewLayoutNode::makeSplit(
        Qt::Horizontal, 0.4,
        ViewLayoutNode::makeLeaf(QStringLiteral("p-map"), QString::fromLatin1(ViewTypeIds::kMap2D), {}, LinkageChannel::A),
        ViewLayoutNode::makeSplit(
            Qt::Vertical, 0.5,
            ViewLayoutNode::makeLeaf(QStringLiteral("p-sec"), QString::fromLatin1(ViewTypeIds::kSeismicSection), {}, LinkageChannel::B),
            ViewLayoutNode::makeLeaf(QStringLiteral("p-well"), QString::fromLatin1(ViewTypeIds::kWellComposite), {}, LinkageChannel::None)));
    snap.tabs.append(comp);

    WorkspaceTabSnapshot standalone;
    standalone.tabId = QStringLiteral("section:sec-1");
    standalone.title = QStringLiteral("测线 1");
    standalone.isComposite = false;
    standalone.active = false;
    standalone.layout = ViewLayoutNode::makeLeaf(
        QStringLiteral("sec-1"), QString::fromLatin1(ViewTypeIds::kSeismicSection), {}, LinkageChannel::C);
    snap.tabs.append(standalone);

    QVERIFY2(WorkspaceSessionService::saveSessionFile(path, snap).hasValue(), "save multi-tab session");
    const auto loaded = WorkspaceSessionService::loadSessionFile(path);
    QVERIFY2(loaded.hasValue(), qPrintable(loaded.message()));
    QCOMPARE(loaded.value().tabs.size(), 2);

    const auto &c = loaded.value().tabs.at(0);
    QVERIFY(c.isComposite && c.active);
    QCOMPARE(c.focusedPaneId, QStringLiteral("p-sec"));
    QCOMPARE(c.layout.findLeaf(QStringLiteral("p-map"))->linkageChannel, LinkageChannel::A);
    QCOMPARE(c.layout.findLeaf(QStringLiteral("p-sec"))->linkageChannel, LinkageChannel::B);
    QCOMPARE(c.layout.findLeaf(QStringLiteral("p-well"))->linkageChannel, LinkageChannel::None);

    const auto &s = loaded.value().tabs.at(1);
    QVERIFY(!s.isComposite && !s.active);
    QCOMPARE(s.layout.findLeaf(QStringLiteral("sec-1"))->linkageChannel, LinkageChannel::C);
  }
};

#include "../support/paleo_qtest_batch.h"
PALEO_QTEST_MAIN(TstWorkspaceSession)
#include "tst_workspacesession.moc"
