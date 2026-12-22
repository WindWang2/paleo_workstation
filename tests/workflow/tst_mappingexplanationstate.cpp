// 层：测试壳
// #978 窄依赖直测：MappingExplanationState 独立验证队列/缓存代次与两阶段物化辅助。
#include "../src/workflow/mappingexplanationstate.h"

#include <QFile>
#include <QtTest>
#include "../support/paleo_qtest_batch.h"

class TestMappingExplanationState : public QObject
{
  Q_OBJECT

private slots:
  void componentHeaderKeepsNarrowBoundary()
  {
    QFile f(QString::fromUtf8(PALEO_SOURCE_DIR) + QStringLiteral("/src/workflow/mappingexplanationstate.h"));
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

  void initialStateEmptyAndWorkerPointerHeldWithoutOwnership()
  {
    MappingExplanationState s;
    QCOMPARE(s.service(), static_cast<MappingExplanationService *>(nullptr));
    QVERIFY(s.pending().isEmpty() && !s.flushFlag());
    QVERIFY(s.generated().isEmpty() && s.loaded().isEmpty() && s.lastAuto().isEmpty());
    // 类型层指针不依赖任何 MappingExplanationService 实例即可读写测试（不实例化重服务）
    s.flushFlag() = true;
    QVERIFY(s.flushFlag());
  }

  void pendingQueueAndGeneratedCacheShareExactTypes()
  {
    MappingExplanationState s;
    MappingPendingExplainItem item;
    item.layerId = QStringLiteral("L1");
    item.featureUid = QStringLiteral("U1");
    item.kind = QStringLiteral("auto");
    item.beforeCode = 3;
    s.pending().append(item);
    QCOMPARE(s.pending().size(), 1);
    QCOMPARE(s.pending().first().featureUid, QStringLiteral("U1"));
    QCOMPARE(s.pending().first().beforeCode, 3);

    s.generated()[QStringLiteral("L1")].insert(QStringLiteral("U1"), QVariantMap{{QStringLiteral("code"), 7}});
    QCOMPARE(s.generated().value(QStringLiteral("L1")).value(QStringLiteral("U1")).value(QStringLiteral("code")).toInt(), 7);
    s.loaded().insert(QStringLiteral("L1"));
    QVERIFY(s.loaded().contains(QStringLiteral("L1")));
  }

  void twoPhaseMaterializedStageTakeAndAbort()
  {
    MappingExplanationState s;
    const QStringList uids{QStringLiteral("u1"), QStringLiteral("u2")};
    s.stagePendingMaterialized(QStringLiteral("L"), uids);
    QCOMPARE(s.pendingUids().value(QStringLiteral("L")), uids);

    // 提交未确认前已暂存但未取走；确认后 take 一次取回并清空
    QCOMPARE(s.takePendingMaterialized(QStringLiteral("L")), uids);
    QVERIFY(s.pendingUids().isEmpty());
    QVERIFY(s.takePendingMaterialized(QStringLiteral("L")).isEmpty());

    s.stagePendingMaterialized(QStringLiteral("L2"), uids);
    s.abortPendingMaterialized(QStringLiteral("L2"));
    QVERIFY(s.takePendingMaterialized(QStringLiteral("L2")).isEmpty());
  }

  void resetForProjectClearsProjectCachesAndAdvancesGeneration()
  {
    MappingExplanationState s;
    s.generated().insert(QStringLiteral("L"), QHash<QString, QVariantMap>());
    s.loaded().insert(QStringLiteral("L"));
    s.lastAuto()[QStringLiteral("h")] = QVariantMap{{QStringLiteral("c"), 1}};
    s.pending().append(MappingPendingExplainItem{});
    const quint64 g0 = s.generation();
    s.resetForProject();
    QVERIFY(s.generation() > g0);
    QVERIFY(s.generated().isEmpty() && s.loaded().isEmpty() && s.lastAuto().isEmpty());
    // pending 队列由门面 cancelBackgroundExplanation 在 bind 流程显式清理，组件 resetForProject 不越权重写队列语义
    QCOMPARE(s.pending().size(), 1);
  }
};

PALEO_QTEST_MAIN(TestMappingExplanationState)
#include "tst_mappingexplanationstate.moc"
