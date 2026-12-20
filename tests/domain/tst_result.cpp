// 层：测试壳
#include "../support/paleo_qtest_batch.h"
#include <QtTest>
#include "domain/result.h"

class TestResult : public QObject
{
  Q_OBJECT
private slots:
  void okCarriesValueAndNoError()
  {
    const auto result = paleo::Result<int>::ok(42);
    QVERIFY(result);
    QCOMPARE(result.value(), 42);
    QVERIFY(result.code().isEmpty());
    QVERIFY(result.message().isEmpty());
    QVERIFY(result.context().isEmpty());
  }

  void errorKeepsStableCodeMessageAndContext()
  {
    const auto result = paleo::Result<int>::error(
        QStringLiteral("sample_write_failed"), QStringLiteral("write refused"),
        {{"versionId", QStringLiteral("v1")}});
    QVERIFY(!result);
    QCOMPARE(result.code(), QStringLiteral("sample_write_failed"));
    QCOMPARE(result.message(), QStringLiteral("write refused"));
    QCOMPARE(result.context().value("versionId").toString(), QStringLiteral("v1"));
    QCOMPARE(result.valueOr(7), 7);
  }

  void voidResultSharesTheSameContract()
  {
    const auto ok = paleo::VoidResult::ok(paleo::Unit{});
    const auto failed = paleo::VoidResult::error(
        QStringLiteral("worker_rejected"), QStringLiteral("cancelled"));
    QVERIFY(ok);
    QVERIFY(!failed);
    QCOMPARE(failed.code(), QStringLiteral("worker_rejected"));
  }
};

PALEO_QTEST_GUILESS_MAIN( TestResult )
#include "tst_result.moc"
