// 层：测试壳
#include <QtTest>

#include "services/areainventory.h"

using namespace paleo::inventory;
using paleo::horizon::HorizonLevel;

class AreaInventoryTest : public QObject
{
  Q_OBJECT

private slots:
  void groupsPrimaryAndSecondaryByParentAndTwtOrder()
  {
    Horizon t70{1, {}, QStringLiteral("T70"), 100, HorizonLevel::Primary, {}, {}, 0, -1};
    Horizon t72{2, {}, QStringLiteral("T72"), 100, HorizonLevel::Primary, {}, {}, 0, -1};
    Horizon s1{3, {}, QStringLiteral("(70-72)1_charisma"), 100, HorizonLevel::Secondary, QStringLiteral("T70–T72"), {}, 1, 0};
    Horizon s4{4, {}, QStringLiteral("(70-72)4_charisma"), 100, HorizonLevel::Secondary, QStringLiteral("T70–T72"), {}, 4, 2};
    Horizon s7{5, {}, QStringLiteral("(70-72)7_charisma"), 100, HorizonLevel::Secondary, QStringLiteral("T70–T72"), {}, 7, 1};
    Horizon orphan{6, {}, QStringLiteral("(90-95)1_charisma"), 10, HorizonLevel::Secondary, {}, {}, 1, -1};

    const auto grouped = groupHorizonsByLevel({t70, s4, orphan, t72, s7, s1});
    QCOMPARE(grouped.primary.size(), 2);
    QCOMPARE(grouped.secondaryGroups.size(), 1);
    QCOMPARE(grouped.secondaryGroups.first().parentInterval, QStringLiteral("T70–T72"));
    QCOMPARE(grouped.secondaryGroups.first().horizons.size(), 3);
    // 按 twtOrder 排序（1 -> 7 -> 4），而非文件名尾号（1 -> 4 -> 7）
    QCOMPARE(grouped.secondaryGroups.first().horizons.at(0).name, QStringLiteral("(70-72)1_charisma"));
    QCOMPARE(grouped.secondaryGroups.first().horizons.at(1).name, QStringLiteral("(70-72)7_charisma"));
    QCOMPARE(grouped.secondaryGroups.first().horizons.at(2).name, QStringLiteral("(70-72)4_charisma"));
    QCOMPARE(grouped.secondaryGroups.first().horizons.at(1).displayName(), QStringLiteral("(70-72)7"));
    QCOMPARE(grouped.unresolvedSecondary.size(), 1);
    QCOMPARE(grouped.unresolvedSecondary.first().name, QStringLiteral("(90-95)1_charisma"));
  }
};

QTEST_MAIN(AreaInventoryTest)
#include "tst_areainventory.moc"
