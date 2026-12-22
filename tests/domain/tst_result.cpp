// 层：测试壳
#include "../support/paleo_qtest_batch.h"
#include <QtTest>
#include <QPromise>
#include <QFuture>
#include <stdexcept>
#include "domain/result.h"
#include "services/jobrunner_types.h"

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

  // #982：worker 异常在边界转成稳定错误码；展示文案（exception what()）变化不改变 code 分类。
  void workerFailureCodeIndependentOfMessage()
  {
    QPromise<int> p1;
    p1.start();
    p1.setException(std::make_exception_ptr(std::runtime_error("worker failure text A")));
    p1.finish();
    const auto r1 = paleo::jobs::takeFutureResult<int>(p1.future());

    QPromise<int> p2;
    p2.start();
    p2.setException(std::make_exception_ptr(std::runtime_error("worker failure text B")));
    p2.finish();
    const auto r2 = paleo::jobs::takeFutureResult<int>(p2.future());

    QVERIFY(!r1.hasValue());
    QVERIFY(!r2.hasValue());
    QCOMPARE(r1.code(), QStringLiteral("job_future_exception"));
    QCOMPARE(r2.code(), r1.code());
    QVERIFY(r1.message() != r2.message());
  }
};

PALEO_QTEST_GUILESS_MAIN( TestResult )
#include "tst_result.moc"
