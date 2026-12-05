// 层：测试壳
#include <QtTest/QtTest>

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "algorithms/stratigraphy/sequence_engine.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace {

QJsonObject sequenceGolden() {
  QFile file(QStringLiteral(PALEO_STRATIGRAPHY_WEB_GOLDEN_DIR "/numeric_golden.json"));
  if (!file.open(QIODevice::ReadOnly))
    qFatal("Cannot open stratigraphy Web golden");
  const auto root = QJsonDocument::fromJson(file.readAll()).object();
  for (const auto &value : root.value("cases").toArray()) {
    const auto object = value.toObject();
    if (object.value("name").toString() == "internal_sequence_default")
      return object;
  }
  qFatal("Missing internal_sequence_default golden");
  return {};
}

std::vector<double> array(const QJsonValue &value) {
  std::vector<double> result;
  for (const auto &item : value.toArray())
    result.push_back(item.toDouble());
  return result;
}

} // namespace

class TestStratigraphyWebSequence : public QObject {
  Q_OBJECT
private slots:
  void defaultGolden();
  void observedLimitKeepsTerminal();
  void invalidInputsRejected();
};

void TestStratigraphyWebSequence::defaultGolden() {
  const auto test = sequenceGolden();
  const auto input = test.value("inputs").toObject();
  paleo::stratigraphy_web::SequenceInput request;
  request.target.depth = array(input.value("targetDepth"));
  request.target.channels["GR"] = array(input.value("targetValues"));
  request.reference.curve.depth = array(input.value("referenceDepth"));
  request.reference.curve.channels["GR"] = array(input.value("referenceValues"));
  request.reference.formationTop = 200.0;
  request.reference.formationBottom = 800.0;
  for (const auto &value : input.value("cycles").toArray()) {
    const auto cycle = value.toObject();
    request.reference.cycles.push_back({cycle.value("sequenceId").toString().toStdString(),
                                        cycle.value("top").toDouble(),
                                        cycle.value("bottom").toDouble(),
                                        cycle.value("sign").toInt()});
  }
  request.topMd = input.value("top").toDouble();
  request.bottomMd = input.value("bottom").toDouble();
  const auto actual = paleo::stratigraphy_web::predictInternalSequence(request);
  const auto expected = test.value("expected").toObject();
  const auto boundaries = expected.value("boundaries").toArray();
  QCOMPARE(actual.boundaries.size(), static_cast<std::size_t>(boundaries.size()));
  for (std::size_t i = 0; i < boundaries.size(); ++i)
    QVERIFY(std::abs(actual.boundaries[i].depth - boundaries.at(static_cast<qsizetype>(i)).toDouble()) <=
            test.value("tolerance").toDouble());
  const auto ids = expected.value("sequenceIds").toArray();
  QCOMPARE(actual.sequences.size(), static_cast<std::size_t>(ids.size()));
  for (std::size_t i = 0; i < ids.size(); ++i)
    QCOMPARE(actual.sequences[i].sequenceId, ids.at(static_cast<qsizetype>(i)).toString());
  QVERIFY(std::abs(actual.confidence - expected.value("confidence").toDouble()) <= 1e-8);
  QCOMPARE(actual.method, expected.value("method").toString());
}

void TestStratigraphyWebSequence::observedLimitKeepsTerminal() {
  const auto test = sequenceGolden();
  const auto input = test.value("inputs").toObject();
  paleo::stratigraphy_web::SequenceInput request;
  request.target.depth = array(input.value("targetDepth"));
  request.target.channels["GR"] = array(input.value("targetValues"));
  request.reference.curve.depth = array(input.value("referenceDepth"));
  request.reference.curve.channels["GR"] = array(input.value("referenceValues"));
  request.reference.formationTop = 200.0;
  request.reference.formationBottom = 800.0;
  for (const auto &value : input.value("cycles").toArray()) {
    const auto cycle = value.toObject();
    request.reference.cycles.push_back({cycle.value("sequenceId").toString().toStdString(),
                                        cycle.value("top").toDouble(),
                                        cycle.value("bottom").toDouble(),
                                        cycle.value("sign").toInt()});
  }
  request.topMd = 270.0;
  request.bottomMd = 800.0;
  request.bottomIsObservedLimit = true;
  request.target.depth.erase(std::remove_if(request.target.depth.begin(), request.target.depth.end(),
      [](double depth) { return depth > 800.0; }), request.target.depth.end());
  request.target.channels["GR"].resize(request.target.depth.size());
  const auto actual = paleo::stratigraphy_web::predictInternalSequence(request);
  QVERIFY(!actual.boundaries.empty());
  QVERIFY(std::abs(actual.boundaries.back().depth - 800.0) <= 1e-9);
  QVERIFY(std::all_of(actual.boundaries.begin(), actual.boundaries.end(),
      [](const auto &boundary) { return boundary.depth <= 800.0 + 1e-9; }));
  QVERIFY(!actual.sequences.empty());
  QVERIFY(std::abs(actual.sequences.back().bottom - 800.0) <= 1e-9);
}

void TestStratigraphyWebSequence::invalidInputsRejected() {
  paleo::stratigraphy_web::SequenceInput input;
  bool threw = false;
  try {
    paleo::stratigraphy_web::predictInternalSequence(input);
  } catch (const std::invalid_argument &) {
    threw = true;
  }
  QVERIFY(threw);
}

QTEST_GUILESS_MAIN(TestStratigraphyWebSequence)
#include "tst_stratigraphy_web_sequence.moc"
