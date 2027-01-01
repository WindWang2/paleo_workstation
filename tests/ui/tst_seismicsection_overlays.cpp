// 层：测试壳
#include <QtTest>

#include "domain/seismic/sectionhorizons.h"
#include "domain/seismic/sgyvolume.h"
#include "ui/seismicsection/seismicsectioncanvas.h"
#include "ui/seismicsection/seismicsectionview.h"

#include <QAction>
#include <QDoubleSpinBox>
#include <QImage>
#include <QMenu>
#include <QSettings>
#include <QSlider>
#include <QToolButton>

#include <memory>

using namespace seismic;

namespace {

SgySliceImage makeFlatSlice(int traces = 20, int samples = 40) {
  SgySliceImage img;
  img.width = traces;
  img.height = samples;
  img.values.assign(size_t(traces * samples), 0.1f);
  img.valueMin = -1.0f;
  img.valueMax = 1.0f;
  return img;
}

SectionHorizons makeSampleHorizons(int traces = 20) {
  SectionHorizons h;
  SectionHorizonCurve c1;
  c1.id = QStringLiteral("h_top");
  c1.name = QStringLiteral("T1");
  c1.level = 1;
  c1.timesMs.assign(size_t(traces), 10.0);

  SectionHorizonCurve c2;
  c2.id = QStringLiteral("h_base");
  c2.name = QStringLiteral("T2");
  c2.level = 1;
  c2.timesMs.assign(size_t(traces), 50.0);

  SectionHorizonCurve cSub;
  cSub.id = QStringLiteral("h_sub1");
  cSub.name = QStringLiteral("T1_T2_1");
  cSub.level = 2;
  cSub.parentInterval = QStringLiteral("T1-T2");
  cSub.timesMs.assign(size_t(traces), 30.0);

  h.curves.push_back(c1);
  h.curves.push_back(c2);
  h.curves.push_back(cSub);

  SectionHorizonBand band;
  band.name = QStringLiteral("T1-T2");
  band.topCurveId = c1.id;
  band.bottomCurveId = c2.id;
  h.bands.push_back(band);
  return h;
}

} // namespace

class TstSeismicSectionOverlays : public QObject {
  Q_OBJECT

private slots:
  void init() {
    QSettings s(QStringLiteral("PaleoWorkstation"), QStringLiteral("SeismicSection"));
    s.remove(QStringLiteral("seismicSection/overlays"));
    s.sync();
  }

  void testDefaultOverlayPreferencesAndPersistence() {
    SeismicSectionView view(QStringLiteral("ssv-test-1"), nullptr);
    SeismicSectionCanvas *canvas = view.canvas();
    QVERIFY(canvas != nullptr);

    // 决策 1 & 2 默认值：一级层位+井+分层默认开，二级层位与地层色带按需开，色带透明度默认 0.22。
    QVERIFY(canvas->horizonOverlaysVisible());
    QVERIFY(!canvas->secondaryHorizonsVisible());
    QVERIFY(!canvas->showStrataBands());
    QVERIFY(qAbs(canvas->strataBandAlpha() - 0.22) < 1e-4);
    QVERIFY(canvas->showWells());
    QVERIFY(canvas->showFormationTops());

    std::unique_ptr<QWidget> ctx(view.createContextToolWidget(nullptr));
    QVERIFY(ctx != nullptr);
    auto *btn = ctx->findChild<QToolButton *>(QStringLiteral("ssvCtxOverlays"));
    QVERIFY(btn != nullptr);
    QVERIFY(btn->menu() != nullptr);
    QCOMPARE(btn->menu()->objectName(), QStringLiteral("ssvOverlayMenu"));

    auto *actPrimary = btn->menu()->findChild<QAction *>(QStringLiteral("ssvOvHorizons"));
    auto *actSecondary = btn->menu()->findChild<QAction *>(QStringLiteral("ssvOvSecondary"));
    auto *actBands = btn->menu()->findChild<QAction *>(QStringLiteral("ssvOvStrataBands"));
    auto *alphaSlider = btn->menu()->findChild<QSlider *>(QStringLiteral("ssvOvStrataAlphaSlider"));
    auto *bufSpin = btn->menu()->findChild<QDoubleSpinBox *>(QStringLiteral("ssvOvBufferSpin"));
    QVERIFY(actPrimary && actSecondary && actBands && alphaSlider && bufSpin);

    // 勾选二级层位时自动开启一级层位。
    actPrimary->setChecked(false);
    QVERIFY(!canvas->horizonOverlaysVisible());
    actSecondary->setChecked(true);
    QVERIFY(canvas->secondaryHorizonsVisible());
    QVERIFY(canvas->horizonOverlaysVisible());

    actBands->setChecked(true);
    alphaSlider->setValue(30);
    bufSpin->setValue(850.0);
    QVERIFY(canvas->showStrataBands());
    QVERIFY(qAbs(canvas->strataBandAlpha() - 0.30) < 1e-4);
    QVERIFY(qAbs(canvas->bufferDistanceM() - 850.0) < 1e-4);

    // 新视图记忆上次状态。
    SeismicSectionView view2(QStringLiteral("ssv-test-2"), nullptr);
    QVERIFY(view2.canvas()->secondaryHorizonsVisible());
    QVERIFY(view2.canvas()->showStrataBands());
    QVERIFY(qAbs(view2.canvas()->strataBandAlpha() - 0.30) < 1e-4);
    QVERIFY(qAbs(view2.canvas()->bufferDistanceM() - 850.0) < 1e-4);
  }

  void testEnableStrataPresentation() {
    SeismicSectionView view(QStringLiteral("ssv-test-strata"), nullptr);
    view.canvas()->setHorizonOverlaysVisible(false);
    view.canvas()->setShowStrataBands(false);
    view.canvas()->setShowFormationTops(false);
    view.enableStrataPresentation();
    QVERIFY(view.canvas()->horizonOverlaysVisible());
    QVERIFY(view.canvas()->showStrataBands());
    QVERIFY(view.canvas()->showFormationTops());
  }

  void testStrataBandsRenderAffectsPixels() {
    SeismicSectionCanvas canvas;
    canvas.resize(480, 320);
    canvas.setSectionData(makeFlatSlice(), 2.0f, 0.0);
    canvas.setHorizonOverlays(makeSampleHorizons());
    canvas.setHorizonOverlaysVisible(true);
    canvas.fitToWindow();

    canvas.setShowStrataBands(false);
    const QImage withoutBands = canvas.grab().toImage();

    canvas.setShowStrataBands(true);
    canvas.setStrataBandAlpha(0.25);
    const QImage withBands = canvas.grab().toImage();

    QCOMPARE(withoutBands.size(), withBands.size());
    QVERIFY(withoutBands != withBands);
  }
};

QTEST_MAIN(TstSeismicSectionOverlays)
#include "tst_seismicsection_overlays.moc"
