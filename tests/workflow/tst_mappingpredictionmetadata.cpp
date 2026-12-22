// 层：测试壳
#include <QtTest>

#include "../../src/workflow/mappingpredictionmetadata.h"
#include "../../src/workflow/mappingworkbench.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

class TstMappingPredictionMetadata : public QObject {
  Q_OBJECT
private slots:
  void testWellPredictionEvidencePartitionAndModels() {
    const QVariantList requested{
        QVariantMap{{"id", "W1"}, {"name", "Well-A"}, {"log_version_id", "lv1"}, {"parents", QStringList{"p1"}}},
        QVariantMap{{"id", "W2"}, {"name", "Well-B"}, {"log_version_id", "lv2"}, {"parents", QStringList{"p2"}}},
    };
    const QVariantList points{
        QVariantMap{
            {"id", "W1"},
            {"facies_code", 2},
            {"prediction_model", QStringLiteral("ModelX；ModelY")},
            {"prediction_status", QStringLiteral("已预测")},
        },
        QVariantMap{
            {"id", "W2"},
            {"facies_code", QVariant()},
            {"prediction_model", QStringLiteral("ModelY")},
            {"prediction_status", QStringLiteral("未预测")},
            {"prediction_reason", QStringLiteral("缺测井段")},
        },
    };

    const auto summary = paleo::mapping::buildWellPredictionEvidence(requested, points, QStringLiteral("H1"));
    QCOMPARE(summary.predictedWellCount, 1);
    QCOMPARE(summary.skippedCount, 1);
    QCOMPARE(summary.supportingWells.size(), 1);
    QCOMPARE(summary.skippedWells.size(), 1);
    QCOMPARE(summary.supportingWells.first().toMap().value("name").toString(), QStringLiteral("Well-A"));
    QCOMPARE(summary.skippedWells.first().toMap().value("reason").toString(), QStringLiteral("缺测井段"));
    QCOMPARE(summary.modelNames, QStringList({QStringLiteral("ModelX"), QStringLiteral("ModelY")}));

    const QString allSkippedErr = paleo::mapping::formatAllWellsSkippedError(points);
    QVERIFY(allSkippedErr.contains(QStringLiteral("缺测井段")));
  }

  void testCommonParametersAndIntervalValidation() {
    RemotePredictionRequest req;
    req.id = QStringLiteral("req-1");
    req.horizon = QStringLiteral("T40");
    req.kind = QStringLiteral("wells");
    req.columns = 32;
    req.rows = 16;
    req.extent = QRectF(10.0, 20.0, 100.0, 200.0);
    req.wells = {QVariantMap{{"id", "W1"}, {"depth_top", 100.0}, {"depth_bottom", 120.0}, {"log_version_id", "lv1"}, {"depth_mock", false}}};

    RemotePredictionResult res;
    res.mock = false;
    res.method = QStringLiteral("remote-well-facies-api-v2");
    const QVariantList schema{
        QVariantMap{{"code", 1}, {"name", QStringLiteral("砂岩")}, {"color", QStringLiteral("#ffaa00")}},
    };

    const QVariantMap common = paleo::mapping::buildPredictionCommonParameters(req, res, schema);
    QCOMPARE(common.value("request_id").toString(), QStringLiteral("req-1"));
    QCOMPARE(common.value("columns").toInt(), 32);
    QCOMPARE(common.value("extent").toList().size(), 4);

    QVariantList points{
        QVariantMap{
            {"id", "W1"},
            {"facies_code", 1},
            {"facies_intervals", QString::fromUtf8(QJsonDocument(QJsonArray{
                                     QJsonObject::fromVariantMap(QVariantMap{{"top", 100.0}, {"bottom", 120.0}, {"code", 1}})}).toJson(QJsonDocument::Compact))},
        },
    };
    const auto resInvalidCheck = paleo::mapping::validateWellPredictionIntervals(
        req, res, schema, QSet<int>{1},
        [](const QVariantMap &) { return false; },
        points);
    QVERIFY2(resInvalidCheck.hasValue(), qPrintable(resInvalidCheck.message()));
    QCOMPARE(points.first().toMap().value("horizon").toString(), QStringLiteral("T40"));
  }

  void testPredictionSessionCancelAndReset() {
    MappingPredictionSession session;
    QVERIFY(!session.busy());
    session.request.id = QStringLiteral("r-42");
    session.mockCancelled = std::make_shared<std::atomic_bool>(false);
    session.prepareCancelled = std::make_shared<std::atomic_bool>(false);
    QVERIFY(session.busy());
    QVERIFY(session.current(QStringLiteral("r-42")));
    QVERIFY(!session.current(QStringLiteral("other")));
    session.cancel();
    QVERIFY(session.mockCancelled->load());
    QVERIFY(session.prepareCancelled->load());
    session.reset();
    QVERIFY(!session.busy());
    QVERIFY(!session.mockCancelled);
  }
};

#include "../support/paleo_qtest_batch.h"
PALEO_QTEST_MAIN(TstMappingPredictionMetadata)
#include "tst_mappingpredictionmetadata.moc"
