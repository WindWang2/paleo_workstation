// 层：测试壳
// goal/fault-surface — 3D 场景网格、相机包络、剖面交线显示挂钩。
#include <QtTest>
#include <QApplication>
#include <QtMath>

#include "../src/domain/faultset.h"
#include "../src/ui/seismic3d/faultsurfacerenderer.h"
#include "../src/ui/seismic3d/seismic3dviewportwidget.h"
#include "../src/ui/seismicsection/seismicsectioncanvas.h"
#include "../src/ui/seismicsection/seismicsectiondockwidget.h"

using namespace paleo::fault;

namespace {

FaultSurfaceMesh sampleMesh()
{
    FaultSurfaceMesh mesh;
    FaultSurfaceVertex a;
    a.x = 0;
    a.y = 0;
    a.z = 0;
    a.stickId = QStringLiteral("s-a");
    a.pointIndex = 0;
    FaultSurfaceVertex b;
    b.x = 1000;
    b.y = 0;
    b.z = 577;
    b.stickId = QStringLiteral("s-a");
    b.pointIndex = 1;
    FaultSurfaceVertex c;
    c.x = 0;
    c.y = 200;
    c.z = 0;
    c.stickId = QStringLiteral("s-b");
    c.pointIndex = 0;
    mesh.vertices = {a, b, c};
    mesh.triangles = {{0, 1, 2}};
    mesh.stickOrder = {QStringLiteral("s-a"), QStringLiteral("s-b")};
    return mesh;
}

} // namespace

class TestFaultSurfaceView : public QObject
{
    Q_OBJECT
private slots:
    void sceneFrameAndFrustumContainBounds();
    void normalizedDepthColoredFaultMesh();
    void crossSeaLevelAndPositiveDepthOrientation();
    void viewportTriangleCountBeforeGl();
    void setVolumeClearsFaultAndFitToBoundsUsesFault();
    void canvasAndDockStoreSectionCut();
};

void TestFaultSurfaceView::sceneFrameAndFrustumContainBounds()
{
    const seismic::FaultSceneMesh scene = seismic::makeFaultSceneMesh(sampleMesh());
    QCOMPARE(scene.triangleIndices.size(), 3u);
    QCOMPARE(scene.stickLineIndices.size(), 2u);
    // 地质 Z 向下 → 场景 Y 向上。
    QCOMPARE(scene.positions.at(0), 0.f);
    QCOMPARE(scene.positions.at(1), 0.f);
    QCOMPARE(scene.positions.at(2), 0.f);
    QVERIFY(qAbs(scene.positions.at(3) - 1000.f) < 0.1f);
    QVERIFY(qAbs(scene.positions.at(4) - (-577.f)) < 0.1f);
    QVERIFY(qAbs(scene.positions.at(5) - 0.f) < 0.1f);

    seismic::SeismicCameraController camera;
    const seismic::FaultSceneFit fit = seismic::fitFaultSceneCamera(camera, scene, 1.f);
    QVERIFY(fit.valid);
    QVERIFY(fit.zFar > 1000.f);
    QVERIFY(seismic::faultSceneBoundsInsideFrustum(camera, fit, 1.f));
}

void TestFaultSurfaceView::normalizedDepthColoredFaultMesh()
{
    FaultSurfaceMesh raw;
    raw.vertices = {
        {634000.0, 1282000.0, -2500.0, QStringLiteral("1"), 0},
        {634000.0, 1282000.0, -500.0,  QStringLiteral("1"), 1},
        {640000.0, 1288000.0, -2500.0, QStringLiteral("2"), 0},
        {640000.0, 1288000.0, -500.0,  QStringLiteral("2"), 1},
    };
    raw.triangles = {{0, 2, 1}, {1, 2, 3}};
    raw.stickOrder = {QStringLiteral("1"), QStringLiteral("2")};

    seismic::FaultSceneBuildOptions opts;
    opts.normalizeForScene = true;
    opts.useDepthColormap = true;
    opts.showBoundsBox = true;
    opts.title = QStringLiteral("FL14");
    const seismic::FaultSceneMesh scene = seismic::makeFaultSceneMesh(raw, opts);

    QCOMPARE(scene.triangleIndices.size(), 6u);
    QCOMPARE(scene.normals.size(), scene.positions.size());
    QCOMPARE(scene.colors.size(), scene.positions.size());
    QVERIFY(scene.hasWorldBounds);
    QCOMPARE(scene.worldZMin, -2500.0);
    QCOMPARE(scene.worldZMax, -500.0);
    QCOMPARE(scene.stickCount, 2);
    // 归一化后最大跨度为 10，围绕原点居中。
    for (float coord : scene.positions)
        QVERIFY(qAbs(coord) <= 5.01f);
}

void TestFaultSurfaceView::crossSeaLevelAndPositiveDepthOrientation()
{
    // 跨海平面高程（zLo < 0 < zHi）：仍应视为向上为正（zUp == true），较高高程位于 +Y。
    FaultSurfaceMesh seaLevel;
    seaLevel.vertices = {
        {0.0, 0.0, -500.0, QStringLiteral("s1"), 0},
        {100.0, 0.0, 200.0, QStringLiteral("s1"), 1},
        {0.0, 100.0, -100.0, QStringLiteral("s2"), 0},
    };
    seaLevel.triangles = {{0, 1, 2}};
    seismic::FaultSceneBuildOptions opts;
    opts.normalizeForScene = true;
    opts.useDepthColormap = true;
    const seismic::FaultSceneMesh elevScene = seismic::makeFaultSceneMesh(seaLevel, opts);
    QVERIFY(elevScene.zUp);
    QVERIFY(elevScene.positions.at(4) > elevScene.positions.at(1)); // +200m 在 -500m 之上

    // 全非负正深度（zLo >= 0）：向下为正（zUp == false），浅层位于 +Y，深层位于 -Y。
    const seismic::FaultSceneMesh depthScene = seismic::makeFaultSceneMesh(sampleMesh(), opts);
    QVERIFY(!depthScene.zUp);
    QVERIFY(depthScene.positions.at(1) > depthScene.positions.at(4)); // 0m 在 577m 之上
}

void TestFaultSurfaceView::viewportTriangleCountBeforeGl()
{
    seismic::Seismic3DViewportWidget widget;
    QVERIFY(!widget.isGlReady());
    widget.setFaultSceneMesh(seismic::makeFaultSceneMesh(sampleMesh()));
    QCOMPARE(widget.faultSceneTriangleCount(), 1);
    widget.fitFaultSurfaces(1.f);
    QVERIFY(widget.faultSceneFit().valid);
    QVERIFY(widget.faultSceneContainsBounds(1.f));
    widget.clearFaultSceneMesh();
    QCOMPARE(widget.faultSceneTriangleCount(), 0);
    QVERIFY(!widget.faultSceneFit().valid);
}

void TestFaultSurfaceView::setVolumeClearsFaultAndFitToBoundsUsesFault()
{
    seismic::Seismic3DViewportWidget widget;
    widget.resize(400, 400);
    widget.setFaultSceneMesh(seismic::makeFaultSceneMesh(sampleMesh()));
    // 独立三维断层模式下 fitToBounds() 应按断层包围盒复位相机。
    widget.fitToBounds();
    QVERIFY(widget.faultSceneFit().valid);
    QVERIFY(widget.faultSceneContainsBounds(1.f));

    // 切换工程或清空地震体（setVolume(nullptr)）必须清掉旧断层与 faultFit_。
    widget.setVolume(nullptr);
    QCOMPARE(widget.faultSceneTriangleCount(), 0);
    QVERIFY(!widget.faultSceneFit().valid);
}

void TestFaultSurfaceView::canvasAndDockStoreSectionCut()
{
    seismic::SeismicSectionCanvas canvas;
    seismic::SeismicSectionCanvas::FaultSurfaceCutDisplay cut;
    cut.points = {{0.25, 400.0}, {0.5, 500.0 * std::tan(qDegreesToRadians(30.0))}, {0.75, 900.0}};
    canvas.setFaultSurfaceCut(cut);
    QCOMPARE(canvas.faultSurfaceCut().points.size(), 3);
    QCOMPARE(canvas.faultSurfaceCut().points.at(0).first, 0.25);
    QCOMPARE(canvas.faultSurfaceCut().points.at(0).second, 400.0);
    QVERIFY(canvas.faultSurfaceCut().visible);

    seismic::SeismicSectionDockWidget dock;
    dock.setFaultSurfaceCut(cut);
    QCOMPARE(dock.canvas()->faultSurfaceCut().points.size(), 3);
    QCOMPARE(dock.canvas()->faultSurfaceCut().points.at(1).first, 0.5);
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    TestFaultSurfaceView tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "tst_faultsurfaceview.moc"
