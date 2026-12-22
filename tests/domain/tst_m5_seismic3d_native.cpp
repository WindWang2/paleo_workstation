// 层：测试壳
#include <QtEndian>
#include <QFile>
#include <QDockWidget>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMainWindow>
#include <QSettings>
#include <QStackedWidget>
#include <QTabBar>
#include <QTemporaryDir>
#include <QTest>
#include <QVBoxLayout>

#include <cmath>
#include <cstring>
#include <limits>
#include <memory>

#include "../../src/domain/seismic/sgyvolume.h"
#include "../../src/services/paleotaskservice.h"
#include "../../src/services/seismictaskservice.h"
#include "../../src/domain/fspathutils.h"
#include "../../src/ui/agentseismic3ddisplayadapter.h"
#include "../../src/ui/seismic3d/seismic3dcolormap.h"
#include "../../src/ui/seismic3d/seismic3dviewpanel.h"
#include "../../src/ui/seismic3d/seismic3dviewportwidget.h"
#include "../../src/ui/workspacedockdocuments.h"

using namespace seismic;

namespace {

bool writeM5Segy(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(QByteArray(3200, ' '));
    QByteArray binary(400, 0);
    const auto put16 = [](QByteArray &buffer, int at, qint16 value) {
        buffer[at] = char(quint8(value >> 8));
        buffer[at + 1] = char(quint8(value));
    };
    const auto put32 = [](QByteArray &buffer, int at, qint32 value) {
        buffer[at] = char(quint8(value >> 24));
        buffer[at + 1] = char(quint8(value >> 16));
        buffer[at + 2] = char(quint8(value >> 8));
        buffer[at + 3] = char(quint8(value));
    };
    constexpr int ilCount = 4;
    constexpr int xlCount = 4;
    constexpr int samples = 32;
    put16(binary, 12, xlCount);
    put16(binary, 16, 2000);
    put16(binary, 20, samples);
    put16(binary, 24, 5);
    file.write(binary);
    for (int i = 0; i < ilCount; ++i) {
        for (int j = 0; j < xlCount; ++j) {
            QByteArray trace(240, 0);
            put32(trace, 0, i * xlCount + j + 1);
            put32(trace, 188, 1000 + i);
            put32(trace, 192, 2000 + j);
            put16(trace, 114, samples);
            file.write(trace);
            QByteArray data(samples * 4, 0);
            for (int k = 0; k < samples; ++k) {
                float value = float((i + 1) * 100 + j) + k * 0.25f;
                if (i == 1 && j == 0)
                    value = k == 0 ? -100.0f : (k == 1 ? 0.0f : (k == 2 ? 100.0f : value));
                else if (i == 1 && j == 1 && k == 0)
                    value = std::numeric_limits<float>::quiet_NaN();
                quint32 bits = 0;
                std::memcpy(&bits, &value, sizeof(bits));
                bits = qToBigEndian(bits);
                std::memcpy(data.data() + k * 4, &bits, 4);
            }
            file.write(data);
        }
    }
    file.close();
    return QFileInfo(path).size() > 4000;
}

std::shared_ptr<SgyVolume> loadVolume(const QString &path)
{
    auto volume = std::make_shared<SgyVolume>();
    std::string error;
    if (!volume->Load(paleo::toFsPath(path), error))
        return {};
    return volume;
}

QJsonObject references(const QJsonObject &getResult)
{
    const QJsonObject view = getResult.value(QStringLiteral("view")).toObject();
    return {{QStringLiteral("view_ref"), view.value(QStringLiteral("view_ref")).toString()},
            {QStringLiteral("content_ref"), view.value(QStringLiteral("content_ref")).toString()},
            {QStringLiteral("state_token"), getResult.value(QStringLiteral("state_token")).toString()}};
}

QJsonObject planeAt(const QJsonObject &getResult, const QString &slot)
{
    for (const QJsonValue &value : getResult.value(QStringLiteral("view")).toObject()
                                      .value(QStringLiteral("planes")).toArray()) {
        const QJsonObject plane = value.toObject();
        if (plane.value(QStringLiteral("slot")).toString() == slot)
            return plane;
    }
    return {};
}

} // namespace

class TestM5Seismic3DNative : public QObject
{
    Q_OBJECT
    QTemporaryDir m_settings;

private slots:
    void initTestCase()
    {
        QVERIFY(m_settings.isValid());
        QCoreApplication::setOrganizationName(QStringLiteral("paleo-tests"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_m5_seismic3d_native"));
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settings.path());
    }

    void realCacheInspectUsesSourceOracle()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("m5.sgy"));
        QVERIFY(writeM5Segy(path));
        auto volume = loadVolume(path);
        QVERIFY(volume);
        PaleoTaskService tasks;
        SeismicTaskService service(&tasks);
        Seismic3DViewPanel panel;
        panel.setTaskService(&service);
        panel.setVolume(volume);
        panel.setInline(1001);
        panel.setCrossline(2002);
        panel.setTimeSample(16);
        AgentSeismic3DSourceBinding binding;
        binding.projectSession = 7;
        binding.hostLoadGeneration = 3;
        binding.assetId = QStringLiteral("asset-m5");
        binding.versionId = QStringLiteral("version-m5");
        binding.volumeIdentity = volume.get();
        panel.agentBridge().bindSource(binding);
        QTRY_VERIFY_WITH_TIMEOUT(([&] {
            const auto state = panel.agentBridge().state();
            return state.planes[0].ready && state.planes[0].cachedIndex == 1001 &&
                   state.planes[1].ready && state.planes[1].cachedIndex == 2002 &&
                   state.planes[2].ready && state.planes[2].cachedIndex == 16;
        })(), 15000);
        const int taskCount = tasks.tasks().size();

        AgentSeismic3DDisplayAdapter adapter(&panel);
        const QJsonObject list = adapter.list({});
        QVERIFY(list.value(QStringLiteral("ok")).toBool());
        QCOMPARE(list.value(QStringLiteral("views")).toArray().size(), 1);
        const QString viewRef = list.value(QStringLiteral("views")).toArray().first()
                                    .toObject().value(QStringLiteral("view_ref")).toString();
        const QJsonObject get = adapter.get(viewRef, {});
        QVERIFY2(get.value(QStringLiteral("ok")).toBool(),
                 qPrintable(QJsonDocument(get).toJson(QJsonDocument::Compact)));
        const QJsonObject refs = references(get);
        QVERIFY(!refs.value(QStringLiteral("content_ref")).toString().isEmpty());
        const QJsonObject plane = planeAt(get, QStringLiteral("inline"));
        QVERIFY(plane.value(QStringLiteral("cache")).toObject().value(QStringLiteral("ready")).toBool());
        const QString planeRef = plane.value(QStringLiteral("plane_ref")).toString();
        QVERIFY(!planeRef.isEmpty());

        SgySliceImage expected;
        std::string error;
        QVERIFY2(volume->ExtractSlice(SgySliceType::Inline, 1001, expected, error), error.c_str());
        QCOMPARE(int(expected.width), plane.value(QStringLiteral("cache")).toObject()
                                         .value(QStringLiteral("width")).toInt());
        QCOMPARE(int(expected.height), plane.value(QStringLiteral("cache")).toObject()
                                          .value(QStringLiteral("height")).toInt());
        QVector<int> selected;
        const auto findValue = [&](float wanted) {
            for (int i = 0; i < expected.values.size(); ++i)
                if (std::isfinite(expected.values.at(i)) &&
                    std::abs(expected.values.at(i) - wanted) < 1e-6f)
                    return i;
            return -1;
        };
        selected << findValue(-100.0f) << findValue(0.0f) << findValue(100.0f);
        for (int &index : selected)
            QVERIFY(index >= 0);
        QJsonArray pointArray;
        for (int index : selected)
            pointArray.append(QJsonObject{{QStringLiteral("row"), index / expected.width},
                                          {QStringLiteral("column"), index % expected.width}});
        int nanIndex = -1;
        for (int i = 0; i < expected.values.size(); ++i)
            if (!std::isfinite(expected.values.at(i))) {
                nanIndex = i;
                break;
            }
        if (nanIndex >= 0)
            pointArray.append(QJsonObject{{QStringLiteral("row"), nanIndex / expected.width},
                                          {QStringLiteral("column"), nanIndex % expected.width}});

        const QJsonObject request{
            {QStringLiteral("view_ref"), refs.value(QStringLiteral("view_ref"))},
            {QStringLiteral("content_ref"), refs.value(QStringLiteral("content_ref"))},
            {QStringLiteral("plane_ref"), planeRef},
            {QStringLiteral("points"), pointArray}};
        const QJsonObject inspected = adapter.inspect(request);
        QVERIFY2(inspected.value(QStringLiteral("ok")).toBool(),
                 qPrintable(QJsonDocument(inspected).toJson(QJsonDocument::Compact)));
        const QJsonArray points = inspected.value(QStringLiteral("points")).toArray();
        QCOMPARE(points.size(), pointArray.size());
        for (int i = 0; i < selected.size(); ++i) {
            QCOMPARE(points.at(i).toObject().value(QStringLiteral("value")).toDouble(),
                     double(expected.values.at(selected.at(i))));
            QVERIFY(points.at(i).toObject().value(QStringLiteral("data_valid")).toBool());
        }
        if (nanIndex >= 0) {
            const QJsonObject nanPoint = points.last().toObject();
            QVERIFY(nanPoint.value(QStringLiteral("value")).isNull());
            QVERIFY(!nanPoint.value(QStringLiteral("data_valid")).toBool());
        }

        QJsonObject outside = request;
        outside.insert(QStringLiteral("points"),
                       QJsonArray{QJsonObject{{QStringLiteral("row"), 9007199254740991.0},
                                              {QStringLiteral("column"), 0}}});
        QCOMPARE(adapter.inspect(outside).value(QStringLiteral("code")).toString(),
                 QStringLiteral("point_out_of_bounds"));

        QJsonArray manyPoints;
        for (int i = 0; i < 64; ++i)
            manyPoints.append(QJsonObject{{QStringLiteral("row"), i % expected.height},
                                          {QStringLiteral("column"), i % expected.width}});
        QJsonObject many = request;
        many.insert(QStringLiteral("points"), manyPoints);
        const QJsonObject firstPage = adapter.inspect(many);
        QVERIFY(firstPage.value(QStringLiteral("ok")).toBool());
        QVERIFY(QJsonDocument(firstPage).toJson(QJsonDocument::Compact).size() <=
                paleo::agent::seismic3ddisplay::kMaxResultJsonBytes);
        if (firstPage.value(QStringLiteral("has_more")).toBool()) {
            const int firstPageCount = firstPage.value(QStringLiteral("points")).toArray().size();
            QVERIFY(firstPageCount > 0);
            QJsonObject continuation = many;
            continuation.insert(QStringLiteral("cursor"),
                                firstPage.value(QStringLiteral("next_cursor")));
            const QJsonObject secondPage = adapter.inspect(continuation);
            QVERIFY(secondPage.value(QStringLiteral("ok")).toBool());
            const QJsonArray secondPoints = secondPage.value(QStringLiteral("points")).toArray();
            QVERIFY(!secondPoints.isEmpty());
            const QJsonObject firstExpected = manyPoints.at(firstPageCount).toObject();
            QCOMPARE(secondPoints.first().toObject().value(QStringLiteral("row")).toInt(),
                     firstExpected.value(QStringLiteral("row")).toInt());
            QCOMPARE(secondPoints.first().toObject().value(QStringLiteral("column")).toInt(),
                     firstExpected.value(QStringLiteral("column")).toInt());
        }
        QCOMPARE(tasks.tasks().size(), taskCount);
    }

    void stalePlaneAndContentHandles()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("m5-stale.sgy"));
        QVERIFY(writeM5Segy(path));
        auto first = loadVolume(path);
        QVERIFY(first);
        PaleoTaskService tasks;
        SeismicTaskService service(&tasks);
        Seismic3DViewPanel panel;
        panel.setTaskService(&service);
        panel.setVolume(first);
        panel.setInline(1001);
        panel.setCrossline(2002);
        panel.setTimeSample(16);
        AgentSeismic3DSourceBinding binding;
        binding.hostLoadGeneration = 1;
        binding.assetId = QStringLiteral("asset-a");
        binding.versionId = QStringLiteral("version-a");
        binding.volumeIdentity = first.get();
        panel.agentBridge().bindSource(binding);
        QTRY_VERIFY_WITH_TIMEOUT(panel.agentBridge().state().planes[0].ready &&
                                     panel.agentBridge().state().planes[1].ready &&
                                     panel.agentBridge().state().planes[2].ready,
                                 15000);
        AgentSeismic3DDisplayAdapter adapter(&panel);
        const QString viewRef = adapter.list({}).value(QStringLiteral("views")).toArray()
                                    .first().toObject().value(QStringLiteral("view_ref")).toString();
        QJsonObject get = adapter.get(viewRef, {});
        QJsonObject refs = references(get);
        const QString oldContent = refs.value(QStringLiteral("content_ref")).toString();
        const QString oldPlane = planeAt(get, QStringLiteral("inline")).value(
            QStringLiteral("plane_ref")).toString();

        panel.setInline(1002);
        QTRY_VERIFY_WITH_TIMEOUT(panel.agentBridge().state().planes[0].cachedIndex == 1002, 15000);
        QJsonObject inspect{
            {QStringLiteral("view_ref"), refs.value(QStringLiteral("view_ref"))},
            {QStringLiteral("content_ref"), oldContent},
            {QStringLiteral("plane_ref"), oldPlane},
            {QStringLiteral("points"),
             QJsonArray{QJsonObject{{QStringLiteral("row"), 0}, {QStringLiteral("column"), 0}}}}};
        QCOMPARE(adapter.inspect(inspect).value(QStringLiteral("code")).toString(),
                 QStringLiteral("stale_plane_ref"));

        auto second = loadVolume(path);
        QVERIFY(second);
        panel.setVolume(second);
        QCOMPARE(adapter.get(viewRef, {}).value(QStringLiteral("ok")).toBool(), true);
        inspect.insert(QStringLiteral("content_ref"), oldContent);
        QCOMPARE(adapter.inspect(inspect).value(QStringLiteral("code")).toString(),
                 QStringLiteral("invalid_content_ref"));
    }

    void noContentViewIsQueryable()
    {
        Seismic3DViewPanel panel;
        AgentSeismic3DDisplayAdapter adapter(&panel);
        const QJsonObject list = adapter.list({});
        QVERIFY(list.value(QStringLiteral("ok")).toBool());
        QCOMPARE(list.value(QStringLiteral("views")).toArray().size(), 1);
        const QString viewRef = list.value(QStringLiteral("views")).toArray().first()
                                    .toObject().value(QStringLiteral("view_ref")).toString();
        const QJsonObject get = adapter.get(viewRef, {});
        QVERIFY2(get.value(QStringLiteral("ok")).toBool(),
                 qPrintable(QJsonDocument(get).toJson(QJsonDocument::Compact)));
        QCOMPARE(get.value(QStringLiteral("view")).toObject()
                     .value(QStringLiteral("state")).toString(),
                 QStringLiteral("empty"));
        QVERIFY(get.value(QStringLiteral("view")).toObject()
                    .value(QStringLiteral("content_ref")).isNull());
        const QJsonObject rejected = adapter.setCamera(
            viewRef, QStringLiteral("missing"), QStringLiteral("missing"),
            QJsonObject{{QStringLiteral("preset"), QStringLiteral("top")}},
            [](QJsonObject) {});
        QVERIFY(!rejected.value(QStringLiteral("ok")).toBool());
        QCOMPARE(rejected.value(QStringLiteral("code")).toString(),
                 QStringLiteral("no_content"));
    }

    void duplicateHorizonRefsAndReorder()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("m5-horizons.sgy"));
        QVERIFY(writeM5Segy(path));
        auto volume = loadVolume(path);
        QVERIFY(volume);
        PaleoTaskService tasks;
        SeismicTaskService service(&tasks);
        Seismic3DViewPanel panel;
        panel.setTaskService(&service);
        panel.setVolume(volume);
        AgentSeismic3DSourceBinding binding;
        binding.volumeIdentity = volume.get();
        panel.agentBridge().bindSource(binding);
        QTRY_VERIFY_WITH_TIMEOUT(panel.agentBridge().state().planes[2].ready, 15000);
        SeismicHorizonGrid grid;
        grid.inlineMin = 1000;
        grid.inlineCount = 4;
        grid.inlineStep = 1;
        grid.xlineMin = 2000;
        grid.xlineCount = 4;
        grid.xlineStep = 1;
        grid.twtMs.assign(16, 10.0);
        panel.setHorizons({QStringLiteral("A"), QStringLiteral("A")}, {grid, grid});
        AgentSeismic3DDisplayAdapter adapter(&panel);
        const QString viewRef = adapter.list({}).value(QStringLiteral("views")).toArray()
                                    .first().toObject().value(QStringLiteral("view_ref")).toString();
        QJsonObject page{{QStringLiteral("sections"), QJsonArray{QStringLiteral("horizons")}},
                         {QStringLiteral("limit"), 32}};
        QJsonObject get = adapter.get(viewRef, page);
        const QJsonObject refs = references(get);
        const QJsonArray items = get.value(QStringLiteral("sections")).toObject()
                                     .value(QStringLiteral("horizons")).toObject()
                                     .value(QStringLiteral("items")).toArray();
        QCOMPARE(items.size(), 2);
        QVERIFY(items.at(0).toObject().value(QStringLiteral("row_ref")).toString() !=
                items.at(1).toObject().value(QStringLiteral("row_ref")).toString());
        const QString oldRow = items.at(0).toObject().value(QStringLiteral("row_ref")).toString();

        panel.setHorizons({QStringLiteral("A"), QStringLiteral("A")}, {grid, grid});
        QJsonObject overlay{
            {QStringLiteral("view_ref"), refs.value(QStringLiteral("view_ref"))},
            {QStringLiteral("content_ref"), refs.value(QStringLiteral("content_ref"))},
            {QStringLiteral("state_token"), adapter.get(viewRef, {}).value(QStringLiteral("state_token"))},
            {QStringLiteral("horizons"),
             QJsonArray{QJsonObject{{QStringLiteral("row_ref"), oldRow},
                                    {QStringLiteral("visible"), false}}}}};
        const QJsonObject stale = adapter.setOverlays(
            overlay.value(QStringLiteral("view_ref")).toString(),
            overlay.value(QStringLiteral("content_ref")).toString(),
            overlay.value(QStringLiteral("state_token")).toString(),
            QJsonObject{{QStringLiteral("horizons"), overlay.value(QStringLiteral("horizons"))}},
            [](QJsonObject) {});
        QCOMPARE(stale.value(QStringLiteral("code")).toString(), QStringLiteral("stale_row_ref"));
        Q_UNUSED(service);
    }

    void centralDocumentLifetimeKeepsHandlesUntilRelease()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("m5-central.sgy"));
        QVERIFY(writeM5Segy(path));
        auto volume = loadVolume(path);
        QVERIFY(volume);
        PaleoTaskService tasks;
        SeismicTaskService service(&tasks);
        auto *panel = new Seismic3DViewPanel; // dock/window 持有，避免栈对象被二次删除
        panel->setTaskService(&service);
        panel->setVolume(volume);
        panel->setInline(1001);
        panel->setCrossline(2002);
        panel->setTimeSample(16);
        AgentSeismic3DSourceBinding binding;
        binding.hostLoadGeneration = 1;
        binding.assetId = QStringLiteral("asset-central");
        binding.versionId = QStringLiteral("version-central");
        binding.volumeIdentity = volume.get();
        panel->agentBridge().bindSource(binding);
        QTRY_VERIFY_WITH_TIMEOUT(panel->agentBridge().state().planes[0].ready &&
                                     panel->agentBridge().state().planes[1].ready &&
                                     panel->agentBridge().state().planes[2].ready,
                                 15000);
        const QString baseColor = panel->agentBridge().state().colorMap.name();
        QString targetColor = Seismic3DColorMap::presetNames().first();
        if (targetColor == baseColor)
            targetColor = Seismic3DColorMap::presetNames().last();

        QMainWindow window;
        auto *tabs = new QTabBar;
        auto *stack = new QStackedWidget;
        auto *central = new QWidget;
        auto *layout = new QVBoxLayout(central);
        layout->addWidget(tabs);
        layout->addWidget(stack);
        window.setCentralWidget(central);
        tabs->setTabsClosable(true);
        const int surface = tabs->addTab(QStringLiteral("data"));
        tabs->setTabData(surface, QVariantMap{{QStringLiteral("surface"), QStringLiteral("data")},
                                             {QStringLiteral("page"), QStringLiteral("data")}});
        auto *dock = new QDockWidget(QStringLiteral("3D"), &window);
        dock->setObjectName(QStringLiteral("seismic3dDock"));
        dock->setWidget(panel);
        window.addDockWidget(Qt::RightDockWidgetArea, dock);
        dock->hide();
        AgentSeismic3DDisplayAdapter adapter(panel); // 声明在 window 后，先于 window 析构
        WorkspaceDockDocuments::Host host;
        host.currentPage = [] { return QStringLiteral("data"); };
        host.showPage = [](const QString &) {};
        host.showStartup = [] {};
        WorkspaceDockDocuments documents(tabs, stack, host);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        WorkspaceDockDocuments::open(&window, dock);
        QTRY_VERIFY_WITH_TIMEOUT(([&] {
            const auto state = panel->agentBridge().state();
            return state.glReady || state.fallbackActive;
        })(), 15000);

        const QString viewRef = adapter.list({}).value(QStringLiteral("views")).toArray()
                                    .first().toObject().value(QStringLiteral("view_ref")).toString();
        QJsonObject get = adapter.get(viewRef, {});
        QVERIFY(get.value(QStringLiteral("ok")).toBool());
        const QString contentRef = references(get).value(QStringLiteral("content_ref")).toString();
        QVERIFY(adapter.get(viewRef, {}).value(QStringLiteral("view")).toObject()
                    .value(QStringLiteral("visible")).toBool());
        bool done = false;
        QJsonObject receipt;
        const QJsonObject accepted = adapter.setRender(
            viewRef, contentRef, get.value(QStringLiteral("state_token")).toString(),
            QJsonObject{{QStringLiteral("colormap"), QJsonObject{{QStringLiteral("preset"), targetColor}}}},
            [&done, &receipt](QJsonObject value) { receipt = value; done = true; });
        if (accepted.value(QStringLiteral("status")).toString() == QLatin1String("unchanged")) {
            receipt = accepted;
            done = true;
        } else {
            QVERIFY2(accepted.isEmpty() || accepted.value(QStringLiteral("ok")).toBool(),
                     qPrintable(QJsonDocument(accepted).toJson(QJsonDocument::Compact)));
        }
        QTRY_VERIFY_WITH_TIMEOUT(done, 5000);
        QVERIFY2(receipt.value(QStringLiteral("ok")).toBool(),
                 qPrintable(QJsonDocument(receipt).toJson(QJsonDocument::Compact)));
        QCOMPARE(adapter.get(viewRef, {}).value(QStringLiteral("view")).toObject()
                     .value(QStringLiteral("overrides")).toObject()
                     .value(QStringLiteral("owned")).toArray().size(), 1);

        tabs->setCurrentIndex(surface);
        QTest::qWait(20);
        QJsonObject hidden = adapter.get(viewRef, {});
        QVERIFY(hidden.value(QStringLiteral("ok")).toBool());
        QCOMPARE(hidden.value(QStringLiteral("view")).toObject().value(QStringLiteral("view_ref")).toString(),
                 viewRef);
        QCOMPARE(hidden.value(QStringLiteral("view")).toObject().value(QStringLiteral("content_ref")).toString(),
                 contentRef);
        QCOMPARE(hidden.value(QStringLiteral("view")).toObject().value(QStringLiteral("visible")).toBool(), false);
        QCOMPARE(hidden.value(QStringLiteral("view")).toObject()
                     .value(QStringLiteral("overrides")).toObject()
                     .value(QStringLiteral("owned")).toArray().size(), 1);

        tabs->setCurrentIndex(1);
        QTest::qWait(20);
        QJsonObject shown = adapter.get(viewRef, {});
        QVERIFY(shown.value(QStringLiteral("ok")).toBool());
        QCOMPARE(shown.value(QStringLiteral("view")).toObject().value(QStringLiteral("view_ref")).toString(), viewRef);
        QCOMPARE(shown.value(QStringLiteral("view")).toObject().value(QStringLiteral("content_ref")).toString(), contentRef);
        QCOMPARE(shown.value(QStringLiteral("view")).toObject().value(QStringLiteral("visible")).toBool(), true);

        tabs->setCurrentIndex(surface); // 隐藏的非当前文档关闭：不依赖 Show/Hide 也要失效
        QTest::qWait(20);
        documents.release(1, true);
        tabs->removeTab(1);
        QTest::qWait(20);
        QVERIFY(!adapter.get(viewRef, {}).value(QStringLiteral("ok")).toBool());
        QCOMPARE(adapter.get(viewRef, {}).value(QStringLiteral("code")).toString(),
                 QStringLiteral("invalid_view_ref"));
        QCOMPARE(panel->agentBridge().state().colorMap.name(), baseColor);
    }

    void propertyPayloadRejectsDisplayMutation()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("m5-property.sgy"));
        QVERIFY(writeM5Segy(path));
        auto volume = loadVolume(path);
        QVERIFY(volume);
        PaleoTaskService tasks;
        SeismicTaskService service(&tasks);
        Seismic3DViewPanel panel;
        panel.setTaskService(&service);
        panel.setVolume(volume);
        AgentSeismic3DSourceBinding binding;
        binding.volumeIdentity = volume.get();
        panel.agentBridge().bindSource(binding);
        QTRY_VERIFY_WITH_TIMEOUT(panel.agentBridge().state().planes[0].ready &&
                                     panel.agentBridge().state().planes[1].ready &&
                                     panel.agentBridge().state().planes[2].ready,
                                 15000);
        PropertyBrickAxes axes;
        axes.iMax = 1;
        axes.jMax = 1;
        axes.kMax = 1;
        SgySliceImage property;
        property.width = 2;
        property.height = 2;
        property.values = {-1.0f, 0.0f, 1.0f, std::numeric_limits<float>::quiet_NaN()};
        property.valueMin = -1.0f;
        property.valueMax = 1.0f;
        panel.viewport()->updatePropertySlice(SeismicSliceSlot::Inline, SgySliceType::Inline, 1001,
                                              axes, property);
        AgentSeismic3DDisplayAdapter adapter(&panel);
        const QString viewRef = adapter.list({}).value(QStringLiteral("views")).toArray()
                                    .first().toObject().value(QStringLiteral("view_ref")).toString();
        const QJsonObject get = adapter.get(viewRef, {});
        const QJsonObject refs = references(get);
        QCOMPARE(planeAt(get, QStringLiteral("inline"))
                     .value(QStringLiteral("payload_kind")).toString(),
                 QStringLiteral("property"));
        const QJsonObject rejected = adapter.setRender(
            refs.value(QStringLiteral("view_ref")).toString(),
            refs.value(QStringLiteral("content_ref")).toString(),
            refs.value(QStringLiteral("state_token")).toString(),
            QJsonObject{{QStringLiteral("slice_alpha"), 0.5}}, [](QJsonObject) {});
        QVERIFY(!rejected.value(QStringLiteral("ok")).toBool());
        QVERIFY(rejected.value(QStringLiteral("code")).toString().startsWith(
            QStringLiteral("unsupported_")) ||
            rejected.value(QStringLiteral("code")).toString() == QLatin1String("cache_not_ready"));
    }
};

#include "../support/paleo_qtest_batch.h"
PALEO_QTEST_MAIN(TestM5Seismic3DNative)
#include "tst_m5_seismic3d_native.moc"
