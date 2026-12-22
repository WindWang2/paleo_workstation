// 层：测试壳
// #978 窄依赖直测：MappingAnalysisUnitState 独立实例化验证双代次与旗标语义。
#include "../src/workflow/mappinganalysisunitstate.h"

#include <QFile>
#include <QtTest>
#include "../support/paleo_qtest_batch.h"

class TestMappingAnalysisUnitState : public QObject
{
  Q_OBJECT
  static paleo::strat::UnitSelection unit(const QString &interval)
  {
    paleo::strat::UnitSelection u;
    u.schemeId = QStringLiteral("scheme-A");
    u.intervalId = interval;
    return u;
  }

private slots:
  void componentHeaderKeepsNarrowBoundary()
  {
    QFile f(QString::fromUtf8(PALEO_SOURCE_DIR) + QStringLiteral("/src/workflow/mappinganalysisunitstate.h"));
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QString rawSrc = QString::fromUtf8(f.readAll());
    QString src; // 仅剥除 // 行注释后判定真实代码依赖（避免注释提及头文件名造成误报），#include 仍全量保留
    for (const QString &line : rawSrc.split(QLatin1Char('\n')))
    {
      const int commentPos = line.indexOf(QStringLiteral("//"));
      src += (commentPos >= 0 ? line.left(commentPos) : line) + QLatin1Char('\n');
    }
    QVERIFY(!src.contains(QStringLiteral("mappingworkbench.h")));
    QVERIFY(!src.contains(QStringLiteral("<qgs")));
    QVERIFY(!src.contains(QStringLiteral("QtWidgets")));
    QVERIFY(!src.contains(QStringLiteral("QString *")));
  }

  void initialStateHasZeroCountersAndEmptyUnit()
  {
    const MappingAnalysisUnitState s;
    QCOMPARE(s.generation(), quint64(0));
    QCOMPARE(s.unitRevision(), quint64(0));
    QVERIFY(s.unit().intervalId.isEmpty());
    QVERIFY(!s.syncFlag());
    QVERIFY(!s.consFlag());
  }

  void unitRevisionChangesOnlyOnRealUnitChange()
  {
    MappingAnalysisUnitState s;
    const quint64 r0 = s.unitRevision();
    // 初始默认空 UnitSelection 赋同值 -> no-op 不推进
    QVERIFY(!s.setUnitValue(paleo::strat::UnitSelection()));
    QCOMPARE(s.unitRevision(), r0);
    // 空 -> E1 真变化：推进 1 次
    QVERIFY(s.setUnitValue(unit(QStringLiteral("E1"))));
    QCOMPARE(s.unitRevision(), r0 + 1);
    // 重复 E1 -> no-op
    QVERIFY(!s.setUnitValue(unit(QStringLiteral("E1"))));
    QCOMPARE(s.unitRevision(), r0 + 1);
    // E1 -> E2 真变化：再推进 1 次
    QVERIFY(s.setUnitValue(unit(QStringLiteral("E2"))));
    QCOMPARE(s.unitRevision(), r0 + 2);
    // 重复 E2 -> no-op
    QVERIFY(!s.setUnitValue(unit(QStringLiteral("E2"))));
    QCOMPARE(s.unitRevision(), r0 + 2);
    QCOMPARE(s.unit().intervalId, QStringLiteral("E2"));
    QCOMPARE(s.unit().schemeId, QStringLiteral("scheme-A"));
    QCOMPARE(s.generation(), quint64(0)); // 单元变化不动工程代次
  }

  void projectResetBumpsGenerationAndResetsSyncQueueWithoutChangingUnit()
  {
    MappingAnalysisUnitState s;
    s.unit() = unit(QStringLiteral("E5"));
    s.syncFlag() = true;
    s.consFlag() = true;
    const quint64 g0 = s.generation();
    const quint64 r0 = s.unitRevision();
    s.resetForProject();
    QVERIFY(s.generation() > g0);
    QCOMPARE(s.unitRevision(), r0);
    QVERIFY(!s.syncFlag());
    QVERIFY(s.consFlag()); // resetForProject 只负责目录同步合并旗标
    QCOMPARE(s.unit().intervalId, QStringLiteral("E5"));
  }

  void directFlagReferencesKeepLegacyInlineSemantics()
  {
    MappingAnalysisUnitState s;
    s.consFlag() = true;
    QVERIFY(s.consFlag());
    const MappingAnalysisUnitState &cs = s;
    QVERIFY(cs.consFlag());
  }
};

PALEO_QTEST_MAIN(TestMappingAnalysisUnitState)
#include "tst_mappinganalysisunitstate.moc"
