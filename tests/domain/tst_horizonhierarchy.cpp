// 层：测试壳
#include <QtTest>

#include "../../src/domain/horizonhierarchy.h"

using namespace paleo::horizon;

class HorizonHierarchyTest : public QObject
{
  Q_OBJECT

private slots:
  void parsesCharismaNamesAndResolvesCaseInsensitiveTg()
  {
    const QStringList l1{QStringLiteral("T70"), QStringLiteral("T72"), QStringLiteral("T73"),
                         QStringLiteral("T80"), QStringLiteral("T83"), QStringLiteral("T84"),
                         QStringLiteral("T85"), QStringLiteral("Tg")};

    const auto a = parseSecondaryHorizonName(QStringLiteral("(70-72)7_charisma"), l1);
    QVERIFY(a.matched);
    QCOMPARE(a.sourceIndex, 7);
    QCOMPARE(a.canonicalTop, QStringLiteral("T70"));
    QCOMPARE(a.canonicalBottom, QStringLiteral("T72"));
    QVERIFY(a.resolvedParents());
    QCOMPARE(a.parentIntervalKey(), QStringLiteral("T70–T72"));

    const auto tg = parseSecondaryHorizonName(QStringLiteral("(85-tg)2_charisma"), l1);
    QVERIFY(tg.matched);
    QCOMPARE(tg.sourceIndex, 2);
    QCOMPARE(tg.canonicalTop, QStringLiteral("T85"));
    QCOMPARE(tg.canonicalBottom, QStringLiteral("Tg"));
    QCOMPARE(tg.parentIntervalKey(), QStringLiteral("T85–Tg"));

    // 未在 L1 名单中出现时，保留 token 但不编造 canonical*
    const auto missing = parseSecondaryHorizonName(QStringLiteral("(90-95)1_charisma"), l1);
    QVERIFY(missing.matched);
    QVERIFY(!missing.resolvedParents());
    QCOMPARE(missing.topToken, QStringLiteral("90"));
    QCOMPARE(missing.bottomToken, QStringLiteral("95"));

    // 一级层位不误判为二级
    const auto primary = parseSecondaryHorizonName(QStringLiteral("T70"), l1);
    QVERIFY(!primary.matched);
    QCOMPARE(classifyHorizonLevel(QStringLiteral("T70")), HorizonLevel::Primary);
    QCOMPARE(classifyHorizonLevel(QStringLiteral("(70-72)1_charisma")), HorizonLevel::Secondary);
    QCOMPARE(classifyHorizonLevel(QStringLiteral("sub_a"), QStringLiteral("D:/data/horizon_charisma/sub_a")),
             HorizonLevel::Secondary);
    QCOMPARE(shortHorizonDisplayName(QStringLiteral("(70-72)7_charisma")), QStringLiteral("(70-72)7"));
    QCOMPARE(shortHorizonDisplayName(QStringLiteral("T70")), QStringLiteral("T70"));
    QCOMPARE(horizonLevelLabel(HorizonLevel::Primary), QStringLiteral("一级层位"));
    QCOMPARE(horizonLevelLabel(HorizonLevel::Secondary), QStringLiteral("二级层位"));
  }

  void ordersReal7072And7273ByColocatedTwtNotFilenameIndex()
  {
    // 复现 D:\HY测试数据\...\horizon_charisma 实测顺序（IL=1600, XL=3140）
    auto makeInput = [](const QString &name, int idx, double twt) {
      HorizonOrderInput in;
      in.name = name;
      in.fallbackIndex = idx;
      in.samples = {{1600, 3140, twt}, {1600, 3144, twt + 0.5}, {1600, 3148, twt + 1.0}};
      return in;
    };

    const QVector<HorizonOrderInput> group7072{
        makeInput(QStringLiteral("T70"), 0, 2400.88),
        makeInput(QStringLiteral("(70-72)1_charisma"), 1, 2426.34),
        makeInput(QStringLiteral("(70-72)2_charisma"), 2, 2439.57),
        makeInput(QStringLiteral("(70-72)3_charisma"), 3, 2459.73),
        makeInput(QStringLiteral("(70-72)4_charisma"), 4, 2488.68),
        makeInput(QStringLiteral("(70-72)5_charisma"), 5, 2519.62),
        makeInput(QStringLiteral("(70-72)6_charisma"), 6, 2548.85),
        makeInput(QStringLiteral("(70-72)7_charisma"), 7, 2475.23),
        makeInput(QStringLiteral("(70-72)8_charisma"), 8, 2501.38),
        makeInput(QStringLiteral("(70-72)9_charisma"), 9, 2532.12),
        makeInput(QStringLiteral("T72"), 10, 2568.34),
    };
    const auto res7072 = orderHorizonsByColocatedTwt(group7072, QStringLiteral("T70"), QStringLiteral("T72"));
    QCOMPARE(res7072.orderedNames,
             (QStringList{QStringLiteral("T70"),
                          QStringLiteral("(70-72)1_charisma"),
                          QStringLiteral("(70-72)2_charisma"),
                          QStringLiteral("(70-72)3_charisma"),
                          QStringLiteral("(70-72)7_charisma"),
                          QStringLiteral("(70-72)4_charisma"),
                          QStringLiteral("(70-72)8_charisma"),
                          QStringLiteral("(70-72)5_charisma"),
                          QStringLiteral("(70-72)9_charisma"),
                          QStringLiteral("(70-72)6_charisma"),
                          QStringLiteral("T72")}));
    QVERIFY(!res7072.usedFallbackOrder);
    QVERIFY(res7072.inversions.isEmpty());
    QVERIFY(res7072.warnings.isEmpty());

    // 复现 T72–T73 实测顺序（IL=1600, XL=3172）：4 < 1 < 5 < 2 < 3
    const QVector<HorizonOrderInput> group7273{
        makeInput(QStringLiteral("T72"), 0, 2550.57),
        makeInput(QStringLiteral("(72-73)1_charisma"), 1, 2571.29),
        makeInput(QStringLiteral("(72-73)2_charisma"), 2, 2594.50),
        makeInput(QStringLiteral("(72-73)3_charisma"), 3, 2602.00),
        makeInput(QStringLiteral("(72-73)4_charisma"), 4, 2554.17),
        makeInput(QStringLiteral("(72-73)5_charisma"), 5, 2579.95),
        makeInput(QStringLiteral("T73"), 6, 2633.42),
    };
    const auto res7273 = orderHorizonsByColocatedTwt(group7273, QStringLiteral("T72"), QStringLiteral("T73"));
    QCOMPARE(res7273.orderedNames,
             (QStringList{QStringLiteral("T72"),
                          QStringLiteral("(72-73)4_charisma"),
                          QStringLiteral("(72-73)1_charisma"),
                          QStringLiteral("(72-73)5_charisma"),
                          QStringLiteral("(72-73)2_charisma"),
                          QStringLiteral("(72-73)3_charisma"),
                          QStringLiteral("T73")}));
    QVERIFY(res7273.inversions.isEmpty());

    // 从有序二级层位派生相邻二级层段
    const auto pairs = deriveSecondaryIntervals(
        QStringLiteral("T72"), QStringLiteral("T73"),
        res7273.orderedNames.mid(1, res7273.orderedNames.size() - 2));
    QCOMPARE(pairs.size(), 6);
    QCOMPARE(pairs.first().displayLabel(), QStringLiteral("T72–(72-73)4_charisma"));
    QCOMPARE(pairs.at(1).displayLabel(), QStringLiteral("(72-73)4_charisma–(72-73)1_charisma"));
    QCOMPARE(pairs.last().displayLabel(), QStringLiteral("(72-73)3_charisma–T73"));
  }

  void reportsBoundaryCrossingsHonestlyWithoutMutatingOrder()
  {
    HorizonOrderInput top{QStringLiteral("T80"), 0, 0.0, false,
                          {{1600, 100, 2600.0}, {1600, 104, 2605.0}, {1600, 108, 2650.0}}};
    HorizonOrderInput sub{QStringLiteral("(80-83)1_charisma"), 1, 0.0, false,
                          {{1600, 100, 2620.0}, {1600, 104, 2625.0}, {1600, 108, 2630.0}}};
    HorizonOrderInput bot{QStringLiteral("T83"), 2, 0.0, false,
                          {{1600, 100, 2660.0}, {1600, 104, 2665.0}, {1600, 108, 2670.0}}};
    const auto res = orderHorizonsByColocatedTwt({top, sub, bot},
                                                 QStringLiteral("T80"), QStringLiteral("T83"));
    QCOMPARE(res.orderedNames,
             (QStringList{QStringLiteral("T80"), QStringLiteral("(80-83)1_charisma"), QStringLiteral("T83")}));
    QCOMPARE(res.inversions.size(), 1);
    QCOMPARE(res.inversions.front().upperName, QStringLiteral("T80"));
    QCOMPARE(res.inversions.front().lowerName, QStringLiteral("(80-83)1_charisma"));
    QCOMPARE(res.inversions.front().invertedCount, 1);
    QCOMPARE(res.inversions.front().commonPoints, 3);
    QVERIFY(res.inversions.front().minDeltaMs < -19.0);
    QVERIFY(!res.warnings.isEmpty());
  }

  void handlesEmptyDisjointAndDuplicates()
  {
    QVERIFY(deriveSecondaryIntervals(QStringLiteral("T70"), QStringLiteral("T72"), {}).isEmpty());

    HorizonOrderInput a{QStringLiteral("A"), 2, 2500.0, true, {{10, 10, 2500.0}, {10, 10, 2510.0}}};
    HorizonOrderInput b{QStringLiteral("B"), 1, 2400.0, true, {{20, 20, 2400.0}}};
    const auto res = orderHorizonsByColocatedTwt({a, b});
    QVERIFY(res.usedFallbackOrder);
    QCOMPARE(res.orderedNames, (QStringList{QStringLiteral("B"), QStringLiteral("A")}));
  }

  void classifiesAndParsesCustomSecondaryNamesWithoutCharismaSuffix()
  {
    const QStringList primary{QStringLiteral("T70"), QStringLiteral("T72"),
                              QStringLiteral("T85"), QStringLiteral("Tg")};
    const auto p1 = parseSecondaryHorizonName(QStringLiteral("(70-72)1"), primary);
    QVERIFY(p1.matched);
    QVERIFY(p1.resolvedParents());
    QCOMPARE(p1.canonicalTop, QStringLiteral("T70"));
    QCOMPARE(p1.canonicalBottom, QStringLiteral("T72"));
    QCOMPARE(p1.sourceIndex, 1);
    QCOMPARE(p1.parentIntervalKey(), QStringLiteral("T70–T72"));

    const auto p2 = parseSecondaryHorizonName(QStringLiteral("(85-tg)2"), primary);
    QVERIFY(p2.matched);
    QVERIFY(p2.resolvedParents());
    QCOMPARE(p2.canonicalTop, QStringLiteral("T85"));
    QCOMPARE(p2.canonicalBottom, QStringLiteral("Tg"));

    QCOMPARE(classifyHorizonLevel(QStringLiteral("(70-72)1"),
                                  QStringLiteral("D:/HY测试数据/bj_hxn/horizon_custom/(70-72)1")),
             HorizonLevel::Secondary);
    QCOMPARE(classifyHorizonLevel(QStringLiteral("T70"),
                                  QStringLiteral("D:/HY测试数据/地震层位数据/New_horizom/T70")),
             HorizonLevel::Primary);
    QCOMPARE(classifyHorizonLevel(QStringLiteral("Tg"), {}), HorizonLevel::Primary);
  }
};

#include "../support/paleo_qtest_batch.h"
PALEO_QTEST_MAIN(HorizonHierarchyTest)
#include "tst_horizonhierarchy.moc"
