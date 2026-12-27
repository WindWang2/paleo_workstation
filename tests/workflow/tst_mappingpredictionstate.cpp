// 层：测试壳
// #978 窄依赖直测：MappingPredictionState 独立验证会话/代次/取消令牌与就绪键状态。
#include "../src/workflow/mappingpredictionstate.h"

#include <QFile>
#include <QtTest>
#include "../support/paleo_qtest_batch.h"

class TestMappingPredictionState : public QObject
{
  Q_OBJECT

private slots:
  void componentHeaderKeepsNarrowBoundary()
  {
    QFile f(QString::fromUtf8(PALEO_SOURCE_DIR) + QStringLiteral("/src/workflow/mappingpredictionstate.h"));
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

  void sessionStructKeptCompatibleAndBusyByRequestId()
  {
    MappingPredictionState s;
    QVERIFY(!s.session().busy());
    s.session().request.id = QStringLiteral("req-1");
    QVERIFY(s.session().busy());
    QVERIFY(s.session().current(QStringLiteral("req-1")));
    QVERIFY(!s.session().current(QStringLiteral("req-old")));
    QVERIFY(s.session().current(QStringLiteral("req-1")));
    QVERIFY(!s.session().current(QString()));
  }

  void sessionCancelStoresBothCancellationTokensAndResetClears()
  {
    MappingPredictionState s;
    s.session().mockCancelled = std::make_shared<std::atomic_bool>(false);
    s.session().prepareCancelled = std::make_shared<std::atomic_bool>(false);
    s.session().request.id = QStringLiteral("req-x");
    s.session().parameters.insert(QStringLiteral("k"), 1);
    s.session().cancel();
    QVERIFY(s.session().mockCancelled->load());
    QVERIFY(s.session().prepareCancelled->load());
    s.session().reset();
    QVERIFY(!s.session().busy());
    QVERIFY(s.session().parameters.isEmpty());
    QVERIFY(!s.session().mockCancelled && !s.session().prepareCancelled);
  }

  void invalidateSessionEpochBumpsGenerationCancelsTokensAndClearsReadiness()
  {
    MappingPredictionState s;
    s.session().request.id = QStringLiteral("req-live");
    s.session().mockCancelled = std::make_shared<std::atomic_bool>(false);
    s.session().prepareCancelled = std::make_shared<std::atomic_bool>(false);
    // 保留令牌副本：invalidate 内部 cancel()+reset() 会清空 session 指针。
    const auto mockToken = s.session().mockCancelled;
    const auto prepareToken = s.session().prepareCancelled;
    s.readyId() = QStringLiteral("readiness-7");
    s.readyHor() = QStringLiteral("H1");
    s.missing() = QStringList{QStringLiteral("W1")};
    const quint64 g0 = s.generation();
    s.invalidateSessionEpoch();
    QVERIFY(s.generation() > g0);
    QVERIFY(!s.session().busy());
    QVERIFY2(mockToken->load(), "invalidateSessionEpoch 必须置位 mock 取消令牌");
    QVERIFY2(prepareToken->load(), "invalidateSessionEpoch 必须置位 prepare 取消令牌");
    QVERIFY(s.readyId().isEmpty() && s.readyHor().isEmpty() && s.missing().isEmpty());
  }

  void beginAndProjectEpochsBumpIndependentlyWithoutOwningExternalServices()
  {
    MappingPredictionState s;
    s.hint() = QStringLiteral("custom hint");
    s.session().mockCancelled = std::make_shared<std::atomic_bool>(false);
    s.session().prepareCancelled = std::make_shared<std::atomic_bool>(false);
    const auto mockToken = s.session().mockCancelled;
    const auto prepareToken = s.session().prepareCancelled;
    const quint64 g0 = s.generation();
    s.beginSessionEpoch();
    const quint64 g1 = s.generation();
    QVERIFY(g1 > g0);
    // 窄 epoch 方法不销毁外部服务对象指针（指针默认为空时亦安全）
    s.resetForProject();
    QVERIFY(s.generation() > g1);
    QVERIFY2(mockToken->load(), "resetForProject 必须置位 mock 取消令牌");
    QVERIFY2(prepareToken->load(), "resetForProject 必须置位 prepare 取消令牌");
    QVERIFY(!s.cluster() && s.task().isNull());
  }
};

PALEO_QTEST_MAIN(TestMappingPredictionState)
#include "tst_mappingpredictionstate.moc"
