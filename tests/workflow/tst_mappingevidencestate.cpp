// 层：测试壳
// #978 窄依赖直测：MappingEvidenceState 独立验证依据/缓存双代次与缓存所有权清理。
#include "../src/workflow/mappingevidencestate.h"

#include <QFile>
#include <QPointer>
#include <QtTest>
#include "../support/paleo_qtest_batch.h"

namespace {
struct TrackDestroy : QObject {
  explicit TrackDestroy(int *counter, QObject *parent = nullptr) : QObject(parent), m_c(counter) {}
  ~TrackDestroy() override { ++(*m_c); }
  int *m_c;
};
} // namespace

class TestMappingEvidenceState : public QObject
{
  Q_OBJECT

private slots:
  void componentHeaderKeepsNarrowBoundary()
  {
    QFile f(QString::fromUtf8(PALEO_SOURCE_DIR) + QStringLiteral("/src/workflow/mappingevidencestate.h"));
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

  void clearBasisBumpsOnlyBasisRevisionWhenNonEmpty()
  {
    MappingEvidenceState s;
    s.draft()[QStringLiteral("L")] = QVariantMap{{QStringLiteral("k"), 1}};
    s.edit() = QVariantMap{{QStringLiteral("session"), true}};
    const quint64 g0 = s.generation();
    const quint64 b0 = s.basisRevision();
    s.clearBasis();
    QVERIFY(s.basisRevision() > b0);
    QCOMPARE(s.generation(), g0);
    QVERIFY(s.draft().isEmpty() && s.edit().isEmpty());
    const quint64 b1 = s.basisRevision();
    s.clearBasis(); // 已空不再空转推进 basisRevision
    QCOMPARE(s.basisRevision(), b1);
  }

  void adaptersDeletedExactlyOnceOnClearCachesAndReset()
  {
    MappingEvidenceState s;
    int destroyed = 0;
    QObject *o1 = new TrackDestroy(&destroyed);
    QObject *o2 = new TrackDestroy(&destroyed);
    s.adapters().insert(QStringLiteral("a"), o1);
    s.adapters().insert(QStringLiteral("b"), o2);
    auto keep = std::make_shared<QObject>();
    s.layers().insert(QStringLiteral("k"), keep);
    s.lru() << QStringLiteral("k");
    QCOMPARE(s.layers().size(), 1);

    s.clearCaches();
    QCOMPARE(destroyed, 2);
    QVERIFY(s.adapters().isEmpty());
    QVERIFY(s.layers().isEmpty());
    QVERIFY(s.lru().isEmpty());
    s.clearCaches(); // 幂等不二次释放
    QCOMPARE(destroyed, 2);
  }

  void projectResetClearsBasisAndManualFlagAndAdvancesBothCounters()
  {
    MappingEvidenceState s;
    s.draft().insert(QStringLiteral("x"), QVariantMap());
    s.edit() = QVariantMap{{QStringLiteral("a"), 1}};
    s.manual() = true;
    s.layers().insert(QStringLiteral("k"), std::make_shared<QObject>());
    const quint64 g0 = s.generation();
    const quint64 b0 = s.basisRevision();
    s.resetForProject();
    QVERIFY(s.generation() > g0 && s.basisRevision() > b0);
    QVERIFY(s.draft().isEmpty() && s.edit().isEmpty() && !s.manual());
    QVERIFY(s.layers().isEmpty());
  }

  void constCacheAccessMatchesLegacyMutableCacheUsage()
  {
    const MappingEvidenceState s;
    s.lru() << QStringLiteral("L1");
    s.layers().insert(QStringLiteral("L1"), std::make_shared<QObject>());
    QCOMPARE(s.lru().size(), 1);
    QCOMPARE(s.layers().size(), 1);
  }
};

PALEO_QTEST_MAIN(TestMappingEvidenceState)
#include "tst_mappingevidencestate.moc"
