// 层：测试壳
// tests/m2_wellsection_display_fixture.h — M2 共享夹具：多井/KB/测斜/重复顶/
// 异名曲线/地震对比层顶/QSettings 还原守卫与编排器观察器。
#pragma once
#include "domain/wellsection.h"
#include "services/agentwellsectiondisplayaccess.h"
#include "ui/agentwellsectiondisplayadapter.h"
#include "ui/wellsection/wellsection_agentdisplay.h"
#include "ui/wellsection/wellsectionpanel.h"
#include "workflow/agentwellsectiondisplay.h"

#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QTest>
#include <QtNumeric>

#include <cmath>
#include <functional>
#include <memory>

namespace ws = paleo::agent::wellsectiondisplay;

namespace m2_fixture {

struct SettingsGuard {
  QStringList keys;
  QHash<QString, QVariant> saved;
  bool hadKey = false;

  SettingsGuard() {
    QSettings s(QStringLiteral("paleo"), QStringLiteral("paleo"));
    keys = {QStringLiteral("wellSection/theme"),
            QStringLiteral("wellSection/highlight"),
            QStringLiteral("wellSection/seismic"),
            QStringLiteral("wellSection/topsSource"),
            QStringLiteral("wellSection/seismicCmap"),
            QStringLiteral("wellSection/seismicCmapInvert"),
            QStringLiteral("wellSection/faults"),
            QStringLiteral("wellSection/datumMode"),
            QStringLiteral("wellSection/datumTop"),
            QStringLiteral("wellSection/spacing"),
            QStringLiteral("wellSection/depthDomain"),
            QStringLiteral("wellSection/template")};
    for (const QString &k : keys) {
      if (s.contains(k))
        saved.insert(k, s.value(k));
    }
  }
  ~SettingsGuard() {
    QSettings s(QStringLiteral("paleo"), QStringLiteral("paleo"));
    for (const QString &k : keys) {
      if (saved.contains(k))
        s.setValue(k, saved.value(k));
      else
        s.remove(k);
    }
    s.sync();
  }
};

struct OutcomeState {
  bool delivered = false;
  bool ok = false;
  int deliveries = 0;
  QJsonObject payload;
};

struct Outcome {
  std::shared_ptr<OutcomeState> state = std::make_shared<OutcomeState>();
  bool delivered() const { return state->delivered; }
  bool ok() const { return state->ok; }
  int deliveries() const { return state->deliveries; }
  const QJsonObject &payload() const { return state->payload; }
  QString code() const { return state->payload.value(QStringLiteral("code")).toString(); }
  QString status() const { return state->payload.value(QStringLiteral("status")).toString(); }
};

inline Outcome runDisplay(ws::AgentWellSectionDisplay &display, const QString &name,
                          const QJsonObject &args) {
  Outcome out;
  const auto st = out.state;
  display.run(name, args, [st](bool ok, const QJsonObject &payload) {
    ++st->deliveries;
    st->delivered = true;
    st->ok = ok;
    st->payload = payload;
  });
  return out;
}

inline wellsection::Curve makeCurve(const QString &mnemonic, const QString &sourceMnemonic,
                                    const QString &unit, double topMd, double step, int count,
                                    double baseVal, double amp) {
  wellsection::Curve c;
  c.mnemonic = mnemonic;
  c.sourceMnemonic = sourceMnemonic;
  c.unit = unit;
  c.depths.reserve(count);
  c.values.reserve(count);
  for (int i = 0; i < count; ++i) {
    c.depths.append(float(topMd + i * step));
    c.values.append(float(baseVal + amp * std::sin(0.15 * i)));
  }
  return c;
}

inline std::optional<paleo::WellDeviationSurvey> makeDeviatedSurvey(double maxMd = 3000.0) {
  QVector<paleo::DeviationStation> st{
      {0.0, 0.0, 0.0},
      {500.0, 0.0, 0.0},
      {1500.0, 20.0, 45.0},
      {maxMd, 20.0, 45.0},
  };
  return paleo::WellDeviationSurvey::fromStations(st);
}

inline wellsection::TimeDepth makeTimeDepth(double shiftMs = 0.0) {
  wellsection::TimeDepth td;
  td.model.setPoints({
      {0.0, 0.0},
      {1000.0, 800.0},
      {2000.0, 1500.0},
      {3000.0, 2100.0},
  });
  td.shiftMs = shiftMs;
  td.status = QStringLiteral("时深表");
  td.timeReference = QStringLiteral("SRD=0");
  return td;
}

// 4 井富夹具：含重复井名、KB=0 与缺 KB、Surveyed/NoSurvey/BrokenSurvey、
// 缺顶、同名多顶、缺曲线、非同名 sourceMnemonic 曲线。
inline QVector<wellsection::Well> richSectionWells() {
  wellsection::Well w1;
  w1.id = QStringLiteral("W1");
  w1.name = QStringLiteral("A-1");
  w1.x = 100.0;
  w1.y = 200.0;
  w1.kb = 0.0; // 真实海平面 0（合法）
  w1.tops = {{QStringLiteral("T1"), 1020.0},
             {QStringLiteral("DUP"), 1120.0},
             {QStringLiteral("T2"), 1180.0},
             {QStringLiteral("DUP"), 1240.0},
             {QStringLiteral("D61"), 1300.0}};
  w1.curves = {makeCurve(QStringLiteral("GR"), QStringLiteral("NGR"), QStringLiteral("API"),
                         1000.0, 1.0, 350, 70.0, 35.0),
               makeCurve(QStringLiteral("RD"), QStringLiteral("LLD"), QStringLiteral("ohm.m"),
                         1000.0, 1.0, 350, 10.0, 6.0),
               makeCurve(QStringLiteral("RS"), QStringLiteral("LLS"), QStringLiteral("ohm.m"),
                         1000.0, 1.0, 350, 8.0, 5.0)};
  w1.survey = makeDeviatedSurvey();
  w1.timeDepth = makeTimeDepth(0.0);

  wellsection::Well w2;
  w2.id = QStringLiteral("W2");
  w2.name = QStringLiteral("A-1"); // 同名不同 ID
  w2.x = 400.0;
  w2.y = 200.0;
  w2.kb = 15.0;
  w2.tops = {{QStringLiteral("T1"), 1060.0},
             {QStringLiteral("D61"), 1340.0}}; // 缺 T2 与 DUP
  w2.curves = {makeCurve(QStringLiteral("GR"), QStringLiteral("GR"), QStringLiteral("API"),
                         1020.0, 1.0, 360, 85.0, 30.0)}; // 缺 RD/RS
  w2.timeDepth = makeTimeDepth(5.0);
  // NoSurvey

  wellsection::Well w3;
  w3.id = QStringLiteral("W3");
  w3.name = QStringLiteral("C-3");
  // 缺坐标 x/y=NaN，缺 KB=NaN
  w3.tops = {{QStringLiteral("T1"), 1090.0},
             {QStringLiteral("T2"), 1210.0},
             {QStringLiteral("D61"), 1380.0}};
  w3.curves = {makeCurve(QStringLiteral("GR"), QStringLiteral("GR_CORR"), QStringLiteral("API"),
                         1050.0, 1.0, 360, 60.0, 25.0),
               makeCurve(QStringLiteral("RD"), QStringLiteral("RD"), QStringLiteral("ohm.m"),
                         1050.0, 1.0, 360, 12.0, 7.0),
               makeCurve(QStringLiteral("RS"), QStringLiteral("RS"), QStringLiteral("ohm.m"),
                         1050.0, 1.0, 360, 9.0, 4.0)};
  w3.survey = makeDeviatedSurvey();
  w3.timeDepth = makeTimeDepth(0.0);

  wellsection::Well w4;
  w4.id = QStringLiteral("W4");
  w4.name = QStringLiteral("D-4");
  w4.x = 1200.0;
  w4.y = 200.0;
  w4.kb = 24.0;
  w4.tops = {{QStringLiteral("T1"), 1040.0},
             {QStringLiteral("D61"), 1310.0}};
  w4.curves = {makeCurve(QStringLiteral("GR"), QStringLiteral("GR"), QStringLiteral("API"),
                         1000.0, 1.0, 360, 95.0, 30.0)};
  w4.surveyError = QStringLiteral("invalid survey table"); // BrokenSurvey
  w4.timeDepth = makeTimeDepth(0.0);

  return {w1, w2, w3, w4};
}

// 全井均具备有限 KB（含 KB=0.0）与有效测斜、共含唯一 D61 顶的三井夹具。
inline QVector<wellsection::Well> alignmentReadyWells() {
  QVector<wellsection::Well> out;
  for (int i = 0; i < 3; ++i) {
    wellsection::Well w;
    w.id = QStringLiteral("EW%1").arg(i + 1);
    w.name = QStringLiteral("EW-%1").arg(i + 1);
    w.x = 100.0 + i * 350.0;
    w.y = 500.0;
    w.kb = (i == 0) ? 0.0 : (12.0 * i);
    w.tops = {{QStringLiteral("T1"), 1000.0 + i * 35.0},
              {QStringLiteral("D61"), 1220.0 + i * 45.0},
              {QStringLiteral("D70"), 1420.0 + i * 25.0}};
    w.curves = {makeCurve(QStringLiteral("GR"), QStringLiteral("NGR"), QStringLiteral("API"),
                          980.0, 1.0, 500, 75.0, 30.0),
                makeCurve(QStringLiteral("RD"), QStringLiteral("LLD"), QStringLiteral("ohm.m"),
                          980.0, 1.0, 500, 10.0, 6.0),
                makeCurve(QStringLiteral("RS"), QStringLiteral("LLS"), QStringLiteral("ohm.m"),
                          980.0, 1.0, 500, 8.0, 5.0)};
    w.survey = makeDeviatedSurvey();
    w.timeDepth = makeTimeDepth(0.0);
    out.append(w);
  }
  return out;
}

inline wellsection::SeismicStrip makeCorrelationStrip(const QVector<wellsection::Well> &wells,
                                                      double tStartMs = 700.0,
                                                      double stepMs = 4.0) {
  wellsection::SeismicStrip strip;
  for (int gi = 0; gi + 1 < wells.size(); ++gi) {
    wellsection::SeismicGap gap;
    gap.columns = 5;
    gap.samples = 100;
    gap.startMs = tStartMs;
    gap.stepMs = stepMs;
    gap.values.assign(size_t(gap.columns * gap.samples), 0.25f);
    seismic::SectionHorizons h;
    h.schemeId = QStringLiteral("scheme-1");
    seismic::SectionHorizonCurve c1;
    c1.name = QStringLiteral("T70_SEIS");
    c1.timesMs = {820.0, 825.0, 830.0, 835.0, 840.0};
    h.curves.push_back(c1);
    seismic::SectionHorizonCurve c2;
    c2.name = QStringLiteral("T80_SEIS");
    c2.timesMs = {1040.0, 1045.0, 1050.0, 1055.0, 1060.0};
    h.curves.push_back(c2);
    gap.horizons = h;
    strip.gaps.append(gap);
  }
  return strip;
}

inline bool waitFor(const std::function<bool()> &pred, int timeoutMs = 10000) {
  QElapsedTimer timer;
  timer.start();
  while (!pred() && timer.elapsed() < timeoutMs)
    QCoreApplication::processEvents(QEventLoop::AllEvents, 15);
  return pred();
}

} // namespace m2_fixture
