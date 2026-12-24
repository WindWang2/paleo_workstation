// 层：测试壳
#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSettings>
#include <QTest>

#include <memory>

#include "domain/seismic/sgyvolume.h"
#include "domain/fspathutils.h"
#include "services/paleotaskservice.h"
#include "services/seismictaskservice.h"
#include "ui/agentseismic3ddisplayadapter.h"
#include "ui/seismic3d/seismic3dviewpanel.h"
#include "ui/seismic3d/seismic3dviewportwidget.h"

using namespace seismic;

namespace {

QJsonObject refsFrom(const QJsonObject &get)
{
    const QJsonObject view = get.value(QStringLiteral("view")).toObject();
    return {{QStringLiteral("view_ref"), view.value(QStringLiteral("view_ref"))},
            {QStringLiteral("content_ref"), view.value(QStringLiteral("content_ref"))},
            {QStringLiteral("state_token"), get.value(QStringLiteral("state_token"))}};
}

QJsonObject mutation(AgentSeismic3DDisplayAdapter &adapter,
                     QJsonObject (AgentSeismic3DDisplayAdapter::*method)(
                         const QString &, const QString &, const QString &, const QJsonObject &,
                         const paleo::agent::seismic3ddisplay::Access::Completion &),
                     const QJsonObject &refs, const QJsonObject &patch)
{
    bool done = false;
    QJsonObject response;
    const QJsonObject synchronous = (adapter.*method)(
        refs.value(QStringLiteral("view_ref")).toString(),
        refs.value(QStringLiteral("content_ref")).toString(),
        refs.value(QStringLiteral("state_token")).toString(), patch,
        [&](QJsonObject payload) {
            response = payload;
            done = true;
        });
    if (!synchronous.isEmpty())
        return synchronous;
    for (int i = 0; i < 500 && !done; ++i)
        QTest::qWait(10);
    if (!done)
        return {{QStringLiteral("ok"), false}, {QStringLiteral("code"), QStringLiteral("test_timeout")}};
    return response;
}

QJsonObject clearMutation(AgentSeismic3DDisplayAdapter &adapter, const QJsonObject &refs)
{
    bool done = false;
    QJsonObject response;
    const QJsonObject synchronous = adapter.clearOverrides(
        refs.value(QStringLiteral("view_ref")).toString(),
        refs.value(QStringLiteral("content_ref")).toString(),
        refs.value(QStringLiteral("state_token")).toString(),
        [&](QJsonObject payload) {
            response = payload;
            done = true;
        });
    if (!synchronous.isEmpty())
        return synchronous;
    for (int i = 0; i < 500 && !done; ++i)
        QTest::qWait(10);
    if (!done)
        return {{QStringLiteral("ok"), false}, {QStringLiteral("code"), QStringLiteral("test_timeout")}};
    return response;
}

} // namespace

class TestM5Seismic3DRender : public QObject
{
    Q_OBJECT
    QTemporaryDir m_settings;

private slots:
    void initTestCase()
    {
        QVERIFY(m_settings.isValid());
        QCoreApplication::setOrganizationName(QStringLiteral("paleo-tests"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_m5_seismic3d_render"));
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settings.path());
    }

    // 无显示/offscreen 也能跑：CPU 回退（切片拼接）与 agent bridge 契约。
    void fallbackLifecycleWorksWithoutGl()
    {
        auto volume = std::make_shared<SgyVolume>();
        std::string error;
        const QString path = QStringLiteral(PROJECT_FIXTURE_DIR "/mini_seismic.sgy");
        QVERIFY2(volume->Load(paleo::toFsPath(path), error), error.c_str());
        PaleoTaskService tasks;
        SeismicTaskService service(&tasks);
        Seismic3DViewPanel panel;
        panel.resize(720, 520);
        panel.setTaskService(&service);
        panel.setVolume(volume);
        AgentSeismic3DSourceBinding binding;
        binding.hostLoadGeneration = 1;
        binding.assetId = QStringLiteral("gui-asset");
        binding.versionId = QStringLiteral("gui-version");
        binding.volumeIdentity = volume.get();
        panel.agentBridge().bindSource(binding);
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        QTRY_VERIFY_WITH_TIMEOUT(([&] {
            const auto state = panel.agentBridge().state();
            return state.planes[0].ready && state.planes[1].ready && state.planes[2].ready;
        })(), 15000);
        AgentSeismic3DDisplayAdapter adapter(&panel);
        const QString viewRef = adapter.list({}).value(QStringLiteral("views")).toArray()
                                    .first().toObject().value(QStringLiteral("view_ref")).toString();
        QVERIFY(!viewRef.isEmpty());
        exerciseFallback(adapter, panel, viewRef);
    }

    void visibleFrameAndTakeoverLifecycle()
    {
        const QString platform = QGuiApplication::platformName();
        if (platform == QLatin1String("offscreen") || platform == QLatin1String("minimal"))
            QSKIP("[platform] real Qt-visible GL frame receipt requires xcb/windows platform");
        auto volume = std::make_shared<SgyVolume>();
        std::string error;
        const QString path = QStringLiteral(PROJECT_FIXTURE_DIR "/mini_seismic.sgy");
        QVERIFY2(volume->Load(paleo::toFsPath(path), error), error.c_str());
        PaleoTaskService tasks;
        SeismicTaskService service(&tasks);
        Seismic3DViewPanel panel;
        panel.resize(720, 520);
        panel.setTaskService(&service);
        panel.setVolume(volume);
        AgentSeismic3DSourceBinding binding;
        binding.hostLoadGeneration = 1;
        binding.assetId = QStringLiteral("gui-asset");
        binding.versionId = QStringLiteral("gui-version");
        binding.volumeIdentity = volume.get();
        panel.agentBridge().bindSource(binding);
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        QTRY_VERIFY_WITH_TIMEOUT(panel.viewport()->isGlReady(), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(([&] {
            const auto state = panel.agentBridge().state();
            return state.planes[0].ready && state.planes[1].ready && state.planes[2].ready;
        })(), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(panel.viewport()->agentBridge().receipt().contextGeneration > 0, 5000);

        AgentSeismic3DDisplayAdapter adapter(&panel);
        const QString viewRef = adapter.list({}).value(QStringLiteral("views")).toArray()
                                    .first().toObject().value(QStringLiteral("view_ref")).toString();
        QJsonObject get = adapter.get(viewRef, {});
        QJsonObject refs = refsFrom(get);
        QCOMPARE(get.value(QStringLiteral("view")).toObject()
                     .value(QStringLiteral("backend")).toString(),
                 QStringLiteral("gl"));

        const QJsonObject baseCamera = get.value(QStringLiteral("view")).toObject()
                                           .value(QStringLiteral("camera")).toObject();
        QJsonObject top = mutation(adapter, &AgentSeismic3DDisplayAdapter::setCamera, refs,
                                   {{QStringLiteral("preset"), QStringLiteral("top")}});
        QVERIFY2(top.value(QStringLiteral("ok")).toBool(),
                 qPrintable(QJsonDocument(top).toJson(QJsonDocument::Compact)));
        QVERIFY(top.value(QStringLiteral("applied")).toBool());
        QVERIFY2(top.value(QStringLiteral("presented")).toBool(),
                 qPrintable(QJsonDocument(top).toJson(QJsonDocument::Compact)));
        get = adapter.get(viewRef, {});
        QVERIFY(std::abs(get.value(QStringLiteral("view")).toObject()
                             .value(QStringLiteral("camera")).toObject()
                             .value(QStringLiteral("pitch")).toDouble() - 89.9) < 1e-4);

        panel.viewport()->setPresetView(SeismicCameraController::PresetView::Front);
        get = adapter.get(viewRef, {});
        refs = refsFrom(get);
        const QJsonObject cleared = clearMutation(adapter, refs);
        QVERIFY(cleared.value(QStringLiteral("ok")).toBool());
        const QJsonArray taken = cleared.value(QStringLiteral("taken_over")).toArray();
        QVERIFY(taken.contains(QJsonValue(QStringLiteral("camera"))));
        get = adapter.get(viewRef, {});
        const double frontYaw = get.value(QStringLiteral("view")).toObject()
                                    .value(QStringLiteral("camera")).toObject()
                                    .value(QStringLiteral("yaw")).toDouble();
        QCOMPARE(frontYaw, 0.0);
        QVERIFY(panel.viewport()->camera().Pitch() !=
                float(baseCamera.value(QStringLiteral("pitch")).toDouble()));

        refs = refsFrom(get);
        QJsonObject planePatch = mutation(
            adapter, &AgentSeismic3DDisplayAdapter::setRender, refs,
            {{QStringLiteral("planes"),
              QJsonArray{QJsonObject{{QStringLiteral("slot"), QStringLiteral("inline")},
                                     {QStringLiteral("visible"), false}}}},
             {QStringLiteral("slice_alpha"), 0.5}});
        QVERIFY(planePatch.value(QStringLiteral("ok")).toBool());
        QVERIFY(!panel.viewport()->isSlotVisible(SeismicSliceSlot::Inline));
        get = adapter.get(viewRef, {});
        refs = refsFrom(get);
        QVERIFY(clearMutation(adapter, refs).value(QStringLiteral("ok")).toBool());
        QVERIFY(panel.viewport()->isSlotVisible(SeismicSliceSlot::Inline));

        get = adapter.get(viewRef, {});
        refs = refsFrom(get);
        const QJsonObject color = mutation(
            adapter, &AgentSeismic3DDisplayAdapter::setRender, refs,
            {{QStringLiteral("colormap"),
              QJsonObject{{QStringLiteral("preset"), QStringLiteral("cmap:0")},
                          {QStringLiteral("invert"), true}}},
             {QStringLiteral("value_range"),
              QJsonObject{{QStringLiteral("minimum"), 0.1},
                          {QStringLiteral("maximum"), 0.9}}}});
        QVERIFY(color.value(QStringLiteral("ok")).toBool());
        panel.setColorMap(Seismic3DColorMap::preset(QStringLiteral("灰度")));
        get = adapter.get(viewRef, {});
        refs = refsFrom(get);
        QVERIFY(panel.colorMap().name() == QStringLiteral("灰度"));
        QVERIFY(clearMutation(adapter, refs).value(QStringLiteral("ok")).toBool());
        QCOMPARE(panel.colorMap().name(), QStringLiteral("灰度"));

        SeismicHorizonGrid grid;
        grid.inlineMin = volume->InlineMin();
        grid.inlineCount = volume->InlineCount();
        grid.inlineStep = 1;
        grid.xlineMin = volume->XlineMin();
        grid.xlineCount = volume->XlineCount();
        grid.xlineStep = 1;
        grid.twtMs.assign(std::size_t(grid.inlineCount) * std::size_t(grid.xlineCount), 10.0);
        panel.setHorizons({QStringLiteral("重复层位"), QStringLiteral("重复层位")}, {grid, grid});
        get = adapter.get(viewRef, {{QStringLiteral("sections"),
                                     QJsonArray{QStringLiteral("horizons")}}});
        refs = refsFrom(get);
        const QJsonArray rows = get.value(QStringLiteral("sections")).toObject()
                                    .value(QStringLiteral("horizons")).toObject()
                                    .value(QStringLiteral("items")).toArray();
        QCOMPARE(rows.size(), 2);
        QJsonObject overlay = mutation(
            adapter, &AgentSeismic3DDisplayAdapter::setOverlays, refs,
            {{QStringLiteral("horizons"),
              QJsonArray{QJsonObject{{QStringLiteral("row_ref"),
                                      rows.at(1).toObject().value(QStringLiteral("row_ref"))},
                                     {QStringLiteral("visible"), false}}}}});
        QVERIFY(overlay.value(QStringLiteral("ok")).toBool());
        QVERIFY(panel.viewport()->isHorizonVisible(0));
        QVERIFY(!panel.viewport()->isHorizonVisible(1));
        get = adapter.get(viewRef, {});
        refs = refsFrom(get);
        QVERIFY(clearMutation(adapter, refs).value(QStringLiteral("ok")).toBool());
        QVERIFY(panel.viewport()->isHorizonVisible(1));

        exerciseFallback(adapter, panel, viewRef);
    }

private:
    void exerciseFallback(AgentSeismic3DDisplayAdapter &adapter, Seismic3DViewPanel &panel,
                          const QString &viewRef)
    {
        panel.activateFallback();
        QVERIFY(panel.isFallbackActive());
        QVERIFY(panel.fallbackWidget());
        QJsonObject get = adapter.get(viewRef, {});
        QJsonObject refs = refsFrom(get);
        const QJsonObject fallbackColor = mutation(
            adapter, &AgentSeismic3DDisplayAdapter::setRender, refs,
            {{QStringLiteral("colormap"),
              QJsonObject{{QStringLiteral("preset"), QStringLiteral("cmap:1")}}}});
        QVERIFY2(fallbackColor.value(QStringLiteral("ok")).toBool(),
                 qPrintable(QJsonDocument(fallbackColor).toJson(QJsonDocument::Compact)));
        QCOMPARE(fallbackColor.value(QStringLiteral("backend")).toString(),
                 QStringLiteral("cpu_fallback"));
        QTRY_VERIFY_WITH_TIMEOUT(fallbackColor.value(QStringLiteral("presented")).toBool() ||
                                     panel.fallbackWidget()->receipt().sliceReceipts[0].presented,
                                 5000);
        get = adapter.get(viewRef, {});
        const QJsonObject fallbackInline = [&] {
            for (const QJsonValue &value : get.value(QStringLiteral("view")).toObject()
                                              .value(QStringLiteral("planes")).toArray())
                if (value.toObject().value(QStringLiteral("slot")).toString() ==
                    QLatin1String("inline"))
                    return value.toObject();
            return QJsonObject{};
        }();
        QCOMPARE(fallbackInline.value(QStringLiteral("payload_kind")).toString(),
                 QStringLiteral("seismic"));
        QVERIFY2(fallbackInline.value(QStringLiteral("upload")).toObject()
                     .value(QStringLiteral("uploaded")).toBool(),
                 qPrintable(QJsonDocument(fallbackInline).toJson(QJsonDocument::Compact)));
        QVERIFY(fallbackInline.value(QStringLiteral("paint_used")).toBool());
        const QJsonArray supported = get.value(QStringLiteral("view")).toObject()
                                         .value(QStringLiteral("capabilities")).toObject()
                                         .value(QStringLiteral("supported_mutations")).toArray();
        QVERIFY(supported.contains(QJsonValue(QStringLiteral("colormap"))));
        QVERIFY(!supported.contains(QJsonValue(QStringLiteral("camera"))));
        refs = refsFrom(get);
        const QJsonObject cameraInFallback = mutation(
            adapter, &AgentSeismic3DDisplayAdapter::setCamera, refs,
            {{QStringLiteral("preset"), QStringLiteral("top")}});
        QCOMPARE(cameraInFallback.value(QStringLiteral("code")).toString(),
                 QStringLiteral("unsupported_fallback_effect"));
        const QString evidence = qEnvironmentVariable("PALEO_M5_GUI_EVIDENCE_DIR");
        if (!evidence.isEmpty() && QDir().mkpath(evidence))
            panel.grab().save(QDir(evidence).filePath(QStringLiteral("m5-fallback.png")));
    }
};

QTEST_MAIN(TestM5Seismic3DRender)
#include "tst_m5_seismic3d_render.moc"
