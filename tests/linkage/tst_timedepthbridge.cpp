// 层：测试壳
#include <QtTest>

#include "linkage/timedepthbridge.h"

#include <cmath>

using namespace paleo::workspace;

class TstTimeDepthBridge : public QObject {
  Q_OBJECT

private slots:
  void testPiecewiseInterpolationAndRoundTrip() {
    TimeDepthBridge bridge;
    bridge.setWellTable(QStringLiteral("W1"), {
        {1000.0, 1000.0, 800.0},
        {0.0, 0.0, 0.0},
        {2000.0, 2000.0, 1400.0},
    });

    const auto tMid = bridge.mdToTwtMs(QStringLiteral("W1"), 500.0);
    QVERIFY(tMid.ok);
    QVERIFY(!tMid.approximate);
    QVERIFY(std::abs(tMid.value - 400.0) < 1e-6);

    const auto mMid = bridge.twtMsToMd(QStringLiteral("W1"), tMid.value);
    QVERIFY(mMid.ok);
    QVERIFY(!mMid.approximate);
    QVERIFY(std::abs(mMid.value - 500.0) < 1e-6);

    // 段间不同斜率
    const auto tDeep = bridge.mdToTwtMs(QStringLiteral("W1"), 1500.0);
    QVERIFY(tDeep.ok);
    QVERIFY(std::abs(tDeep.value - 1100.0) < 1e-6);

    // 端点外推
    const auto tExtrap = bridge.mdToTwtMs(QStringLiteral("W1"), 2500.0);
    QVERIFY(tExtrap.ok);
    QVERIFY(std::abs(tExtrap.value - 1700.0) < 1e-6);
  }

  void testMissingTableAndFallbackVelocity() {
    TimeDepthBridge bridge;
    QVERIFY(!bridge.mdToTwtMs(QStringLiteral("W_MISSING"), 1000.0).ok);

    bridge.setFallbackVelocityMps(2500.0);
    const auto tApprox = bridge.mdToTwtMs(QStringLiteral("W_MISSING"), 1250.0);
    QVERIFY(tApprox.ok);
    QVERIFY(tApprox.approximate);
    QVERIFY(std::abs(tApprox.value - 1000.0) < 1e-6);

    const auto mApprox = bridge.twtMsToMd(QStringLiteral("W_MISSING"), 1000.0);
    QVERIFY(mApprox.ok);
    QVERIFY(mApprox.approximate);
    QVERIFY(std::abs(mApprox.value - 1250.0) < 1e-6);
  }

  void testEnrichEventBothDirections() {
    TimeDepthBridge bridge;
    bridge.setWellTable(QStringLiteral("W2"), {
        {0.0, 0.0, 0.0},
        {2000.0, 2000.0, 1000.0},
    });

    ViewLinkageEvent fromMd;
    fromMd.wellId = QStringLiteral("W2");
    fromMd.mdMeters = 1000.0;
    fromMd.hasMdMeters = true;
    QVERIFY(bridge.enrichEvent(fromMd));
    QVERIFY(fromMd.hasTwtMs);
    QVERIFY(std::abs(fromMd.twtMs - 500.0) < 1e-6);

    ViewLinkageEvent fromTwt;
    fromTwt.wellId = QStringLiteral("W2");
    fromTwt.twtMs = 500.0;
    fromTwt.hasTwtMs = true;
    QVERIFY(bridge.enrichEvent(fromTwt));
    QVERIFY(fromTwt.hasMdMeters);
    QVERIFY(std::abs(fromTwt.mdMeters - 1000.0) < 1e-6);
  }
};

QTEST_MAIN(TstTimeDepthBridge)
#include "tst_timedepthbridge.moc"
