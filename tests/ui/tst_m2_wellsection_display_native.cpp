// 层：测试壳
// tst_m2_wellsection_display_native — M2 原生几何、结构化检查、轨道投影、
// 基准面、布局、视窗与预算准入端到端测试（真实 WellSectionPanel + 适配器）。
#include "../support/paleo_qtest_batch.h"
#include "../m2_wellsection_display_fixture.h"
#include "linkage/selectioncontext.h"
#include "services/toolresultprotocol.h"
#include "workflow/chatresultstore.h"

#include <QGraphicsView>
#include <QImage>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTest>
#include <cmath>

using namespace m2_fixture;

class TestM2WellSectionDisplayNative : public QObject {
  Q_OBJECT
private slots:
  void listGetAndInspectHonestyAndPagination();
  void datumElevationAndFlattenBoundaries();
  void tracksProjectionVisualDiffAndZeroDataRequests();
  void layoutProportionalFallbackAndWindowFrameBoundaries();
  void imageTrackAndRenderBudgetAdmission();
};

void TestM2WellSectionDisplayNative::listGetAndInspectHonestyAndPagination() {
  SettingsGuard sg;
  SelectionContext ctx;
  WellSectionPanel panel(&ctx);
  panel.resize(1100, 700);
  panel.show();
  QVERIFY(QTest::qWaitForWindowExposed(&panel));

  AgentWellSectionDisplayAdapter adapter(nullptr, &panel);
  ws::AgentWellSectionDisplay orch;
  orch.setAccess(&adapter, &adapter);

  // 空图件 list/get
  const Outcome emptyList = runDisplay(orch, QLatin1String(ws::kViewListTool), {});
  QVERIFY(emptyList.ok());
  const QJsonArray views0 = emptyList.payload().value(QStringLiteral("views")).toArray();
  QCOMPARE(views0.size(), 1);
  const QString vref = views0.first().toObject().value(QStringLiteral("view_ref")).toString();
  QCOMPARE(views0.first().toObject().value(QStringLiteral("state")).toString(),
           QStringLiteral("empty"));

  // 加载 4 井富夹具并切换到 TVD 域
  auto wells = richSectionWells();
  panel.setDepthDomain(wellsection::DepthDomain::TVD);
  panel.setSection(wells);
  panel.fitToView();

  const Outcome getRes =
      runDisplay(orch, QLatin1String(ws::kViewGetTool), {{QStringLiteral("view_ref"), vref}});
  QVERIFY(getRes.ok());
  const QJsonObject view = getRes.payload().value(QStringLiteral("view")).toObject();
  const QString cref = view.value(QStringLiteral("content_ref")).toString();
  const QString tok = getRes.payload().value(QStringLiteral("state_token")).toString();
  QVERIFY(!cref.isEmpty());
  QCOMPARE(view.value(QStringLiteral("well_count")).toInt(), 4);

  const QJsonArray wellItems =
      view.value(QStringLiteral("wells_page")).toObject().value(QStringLiteral("items")).toArray();
  QCOMPARE(wellItems.size(), 4);
  // 同名井保持独立句柄（W1/W2 均名 A-1）
  const QString w1Ref = wellItems.at(0).toObject().value(QStringLiteral("well_ref")).toString();
  const QString w2Ref = wellItems.at(1).toObject().value(QStringLiteral("well_ref")).toString();
  QVERIFY(w1Ref != w2Ref);
  QCOMPARE(wellItems.at(0).toObject().value(QStringLiteral("kb_m")).toDouble(), 0.0);
  QVERIFY(wellItems.at(2).toObject().value(QStringLiteral("kb_m")).isNull());
  QCOMPARE(wellItems.at(0).toObject().value(QStringLiteral("tvd_status")).toString(),
           QStringLiteral("surveyed"));
  QCOMPARE(wellItems.at(1).toObject().value(QStringLiteral("tvd_status")).toString(),
           QStringLiteral("no_survey"));
  QCOMPARE(wellItems.at(3).toObject().value(QStringLiteral("tvd_status")).toString(),
           QStringLiteral("broken_survey"));

  // inspect effective_tops 分页（page_size=2），核实 TVD 三态与同名多顶保留
  const Outcome topsP1 = runDisplay(
      orch, QLatin1String(ws::kViewInspectTool),
      {{QStringLiteral("view_ref"), vref},
       {QStringLiteral("content_ref"), cref},
       {QStringLiteral("state_token"), tok},
       {QStringLiteral("kind"), QStringLiteral("effective_tops")},
       {QStringLiteral("include_loaded_tops"), true},
       {QStringLiteral("page_size"), 2}});
  QVERIFY(topsP1.ok());
  QVERIFY(topsP1.payload().value(QStringLiteral("has_more")).toBool());
  const QJsonArray p1Items = topsP1.payload().value(QStringLiteral("items")).toArray();
  QCOMPARE(p1Items.size(), 2);
  QVERIFY(p1Items.at(0).toObject().value(QStringLiteral("tvd_m")).isDouble()); // W1 Surveyed

  // W2 (NoSurvey) 和 W4 (BrokenSurvey) 的 tvd_m 必须为 null（不伪造 TVD）
  const Outcome topsW2 = runDisplay(
      orch, QLatin1String(ws::kViewInspectTool),
      {{QStringLiteral("view_ref"), vref},
       {QStringLiteral("content_ref"), cref},
       {QStringLiteral("state_token"), tok},
       {QStringLiteral("kind"), QStringLiteral("effective_tops")},
       {QStringLiteral("well_ref"), w2Ref}});
  QVERIFY(topsW2.ok());
  for (const QJsonValue &v : topsW2.payload().value(QStringLiteral("items")).toArray())
    QVERIFY(v.toObject().value(QStringLiteral("tvd_m")).isNull());

  const QString w4Ref = wellItems.at(3).toObject().value(QStringLiteral("well_ref")).toString();
  const Outcome topsW4 = runDisplay(
      orch, QLatin1String(ws::kViewInspectTool),
      {{QStringLiteral("view_ref"), vref},
       {QStringLiteral("content_ref"), cref},
       {QStringLiteral("state_token"), tok},
       {QStringLiteral("kind"), QStringLiteral("effective_tops")},
       {QStringLiteral("well_ref"), w4Ref}});
  QVERIFY(topsW4.ok());
  for (const QJsonValue &v : topsW4.payload().value(QStringLiteral("items")).toArray()) {
    QVERIFY(v.toObject().value(QStringLiteral("tvd_m")).isNull());
    QCOMPARE(v.toObject().value(QStringLiteral("drawable")).toBool(), false);
  }

  // inspect curve_availability：验证非同名 sourceMnemonic 与缺失曲线
  const Outcome curvesRes = runDisplay(
      orch, QLatin1String(ws::kViewInspectTool),
      {{QStringLiteral("view_ref"), vref},
       {QStringLiteral("content_ref"), cref},
       {QStringLiteral("state_token"), tok},
       {QStringLiteral("kind"), QStringLiteral("curve_availability")},
       {QStringLiteral("page_size"), 32}});
  QVERIFY(curvesRes.ok());
  bool sawNgr = false;
  bool sawMissingRd = false;
  for (const QJsonValue &v : curvesRes.payload().value(QStringLiteral("items")).toArray()) {
    const QJsonObject row = v.toObject();
    if (row.value(QStringLiteral("well_id")).toString() == QLatin1String("W1") &&
        row.value(QStringLiteral("requested_mnemonic")).toString() == QLatin1String("GR")) {
      QCOMPARE(row.value(QStringLiteral("source_mnemonic")).toString(), QStringLiteral("NGR"));
      sawNgr = true;
    }
    if (row.value(QStringLiteral("well_id")).toString() == QLatin1String("W2") &&
        row.value(QStringLiteral("requested_mnemonic")).toString() == QLatin1String("RD")) {
      QCOMPARE(row.value(QStringLiteral("status")).toString(), QStringLiteral("missing"));
      sawMissingRd = true;
    }
  }
  QVERIFY(sawNgr);
  QVERIFY(sawMissingRd);

  // 切换到地震对比模式（correlationTops + SeismicStrip）后，effective_tops 与 gap_links
  // 必须区分有效地震采样层顶与原始 loaded tops
  for (auto &w : wells) {
    w.correlationTops = QVector<wellsection::Top>{{QStringLiteral("T70_SEIS"), 1025.0},
                                                  {QStringLiteral("T80_SEIS"), 1305.0}};
  }
  panel.setSection(wells);
  panel.setSeismicStrip(makeCorrelationStrip(wells));

  const Outcome getCorr =
      runDisplay(orch, QLatin1String(ws::kViewGetTool), {{QStringLiteral("view_ref"), vref}});
  QVERIFY(getCorr.ok());
  const QString corrCref =
      getCorr.payload().value(QStringLiteral("view")).toObject().value(QStringLiteral("content_ref")).toString();
  const QString corrTok = getCorr.payload().value(QStringLiteral("state_token")).toString();
  QVERIFY(corrCref != cref);

  const Outcome corrTops = runDisplay(
      orch, QLatin1String(ws::kViewInspectTool),
      {{QStringLiteral("view_ref"), vref},
       {QStringLiteral("content_ref"), corrCref},
       {QStringLiteral("state_token"), corrTok},
       {QStringLiteral("kind"), QStringLiteral("effective_tops")},
       {QStringLiteral("include_loaded_tops"), true}});
  QVERIFY(corrTops.ok());
  const QJsonArray corrItems = corrTops.payload().value(QStringLiteral("items")).toArray();
  QVERIFY(!corrItems.isEmpty());
  QCOMPARE(corrItems.first().toObject().value(QStringLiteral("source_kind")).toString(),
           QStringLiteral("seismic_sampled_tops"));

  // H7 小回包编码核实：不会超出 8 KiB 单页且结果可正常入库分页读取
  paleo::chat::ChatResultStore store;
  const QJsonObject env = store.encode(
      QString::fromUtf8(QJsonDocument(corrTops.payload()).toJson(QJsonDocument::Compact)), true,
      paleo::chat::kResultPageBytes, true);
  QVERIFY(paleo::chat::isResultEnvelope(env));
  QCOMPARE(env.value(QStringLiteral("data")).toObject().value(QStringLiteral("contract")).toString(),
           QLatin1String(ws::kContract));

  // 4096 扫描预算边界验证
  QVector<wellsection::Well> hugeTops = alignmentReadyWells();
  for (int k = 0; k < 2200; ++k) {
    hugeTops[0].tops.append({QStringLiteral("H_%1").arg(k), 1000.0 + k * 0.2});
    hugeTops[1].tops.append({QStringLiteral("H_%1").arg(k), 1000.0 + k * 0.2});
  }
  wellsection::SectionTemplate allTpl = panel.sectionTemplate();
  allTpl.topFilter = wellsection::TopFilter::All;
  panel.setSectionTemplate(allTpl);
  panel.setSection(hugeTops);
  const Outcome gHuge =
      runDisplay(orch, QLatin1String(ws::kViewGetTool), {{QStringLiteral("view_ref"), vref}});
  const Outcome hugeInspect = runDisplay(
      orch, QLatin1String(ws::kViewInspectTool),
      {{QStringLiteral("view_ref"), vref},
       {QStringLiteral("content_ref"),
        gHuge.payload().value(QStringLiteral("view")).toObject().value(QStringLiteral("content_ref"))},
       {QStringLiteral("state_token"), gHuge.payload().value(QStringLiteral("state_token"))},
       {QStringLiteral("kind"), QStringLiteral("effective_tops")},
       {QStringLiteral("page_size"), 64}});
  QVERIFY(hugeInspect.ok());
  QCOMPARE(hugeInspect.payload()
               .value(QStringLiteral("meta"))
               .toObject()
               .value(QStringLiteral("scanned_count"))
               .toInt(),
           64);
}

void TestM2WellSectionDisplayNative::datumElevationAndFlattenBoundaries() {
  SettingsGuard sg;
  SelectionContext ctx;
  WellSectionPanel panel(&ctx);
  panel.resize(1100, 700);
  panel.show();
  QVERIFY(QTest::qWaitForWindowExposed(&panel));

  AgentWellSectionDisplayAdapter adapter(nullptr, &panel);
  ws::AgentWellSectionDisplay orch;
  orch.setAccess(&adapter, &adapter);

  // 1. 含缺 KB、缺顶、重复顶的 4 井：先验证默认 TopFilter::Mapping 的过滤真实性
  panel.setSection(richSectionWells());
  const Outcome l1 = runDisplay(orch, QLatin1String(ws::kViewListTool), {});
  const QString vref = l1.payload().value(QStringLiteral("views")).toArray().first().toObject()
                           .value(QStringLiteral("view_ref")).toString();
  const Outcome gMap = runDisplay(orch, QLatin1String(ws::kViewGetTool), {{QStringLiteral("view_ref"), vref}});
  QVERIFY(gMap.ok());
  const QJsonObject vMap = gMap.payload().value(QStringLiteral("view")).toObject();
  const QJsonArray mapCands =
      vMap.value(QStringLiteral("datum_candidates_page")).toObject().value(QStringLiteral("items")).toArray();
  QCOMPARE(mapCands.size(), 1);
  QCOMPARE(mapCands.first().toObject().value(QStringLiteral("name")).toString(),
           QStringLiteral("D61"));
  const Outcome mapTops = runDisplay(
      orch, QLatin1String(ws::kViewInspectTool),
      {{QStringLiteral("view_ref"), vref},
       {QStringLiteral("content_ref"), vMap.value(QStringLiteral("content_ref"))},
       {QStringLiteral("state_token"), gMap.payload().value(QStringLiteral("state_token"))},
       {QStringLiteral("kind"), QStringLiteral("effective_tops")},
       {QStringLiteral("include_loaded_tops"), true}});
  QVERIFY(mapTops.ok());
  QCOMPARE(mapTops.payload().value(QStringLiteral("items")).toArray().first().toObject()
               .value(QStringLiteral("source_kind")).toString(),
           QStringLiteral("filtered_well_tops"));

  // 切至 TopFilter::All 后，elevation 拒绝、重复/缺顶暴露完整候选并拒绝拉平
  wellsection::SectionTemplate allTpl = panel.sectionTemplate();
  allTpl.topFilter = wellsection::TopFilter::All;
  panel.setSectionTemplate(allTpl);
  const Outcome g1 = runDisplay(orch, QLatin1String(ws::kViewGetTool), {{QStringLiteral("view_ref"), vref}});
  const QJsonObject v1 = g1.payload().value(QStringLiteral("view")).toObject();
  const QString cref1 = v1.value(QStringLiteral("content_ref")).toString();
  const QString tok1 = g1.payload().value(QStringLiteral("state_token")).toString();

  const Outcome dupTops = runDisplay(
      orch, QLatin1String(ws::kViewInspectTool),
      {{QStringLiteral("view_ref"), vref},
       {QStringLiteral("content_ref"), cref1},
       {QStringLiteral("state_token"), tok1},
       {QStringLiteral("kind"), QStringLiteral("effective_tops")}});
  QVERIFY(dupTops.ok());
  int dupShallowTrue = 0, dupShallowFalse = 0;
  for (const QJsonValue &tv : dupTops.payload().value(QStringLiteral("items")).toArray()) {
    const QJsonObject row = tv.toObject();
    if (row.value(QStringLiteral("well_id")).toString() == QLatin1String("W1") &&
        row.value(QStringLiteral("name")).toString() == QLatin1String("DUP")) {
      QVERIFY(row.value(QStringLiteral("duplicate_name_in_well")).toBool());
      if (row.value(QStringLiteral("occurrence_index")).toInt() == 0 &&
          row.value(QStringLiteral("is_shallowest_for_name")).toBool())
        ++dupShallowTrue;
      if (row.value(QStringLiteral("occurrence_index")).toInt() == 1 &&
          !row.value(QStringLiteral("is_shallowest_for_name")).toBool())
        ++dupShallowFalse;
    }
  }
  QCOMPARE(dupShallowTrue, 1);
  QCOMPARE(dupShallowFalse, 1);

  const Outcome elevFail = runDisplay(
      orch, QLatin1String(ws::kSetDatumTool),
      {{QStringLiteral("view_ref"), vref},
       {QStringLiteral("content_ref"), cref1},
       {QStringLiteral("state_token"), tok1},
       {QStringLiteral("mode"), QStringLiteral("elevation")}});
  QVERIFY(!elevFail.ok());
  QCOMPARE(elevFail.code(), QStringLiteral("missing_kb_elevation"));

  const QJsonArray cands1 =
      v1.value(QStringLiteral("datum_candidates_page")).toObject().value(QStringLiteral("items")).toArray();
  bool t2Ineligible = false, dupIneligible = false;
  for (const QJsonValue &cv : cands1) {
    const QJsonObject co = cv.toObject();
    if (co.value(QStringLiteral("name")).toString() == QLatin1String("T2")) {
      QVERIFY(!co.value(QStringLiteral("eligible")).toBool());
      QVERIFY(co.value(QStringLiteral("datum_ref")).isNull());
      QCOMPARE(co.value(QStringLiteral("ineligible_reason")).toString(),
               QStringLiteral("missing_in_wells"));
      t2Ineligible = true;
    }
    if (co.value(QStringLiteral("name")).toString() == QLatin1String("DUP")) {
      QVERIFY(!co.value(QStringLiteral("eligible")).toBool());
      QVERIFY(co.value(QStringLiteral("datum_ref")).isNull());
      QCOMPARE(co.value(QStringLiteral("ineligible_reason")).toString(),
               QStringLiteral("duplicate_in_well"));
      dupIneligible = true;
    }
  }
  QVERIFY(t2Ineligible);
  QVERIFY(dupIneligible);

  // 2. 合法 3 井（含 KB=0.0 与 Surveyed）：elevation 与 flatten 成功，原生坐标与 MD 不变量成立
  panel.setSection(alignmentReadyWells());
  const QString csvBefore = panel.topsCsv();
  const Outcome g2 = runDisplay(orch, QLatin1String(ws::kViewGetTool), {{QStringLiteral("view_ref"), vref}});
  const QJsonObject v2 = g2.payload().value(QStringLiteral("view")).toObject();
  const QString cref2 = v2.value(QStringLiteral("content_ref")).toString();
  const QString tok2 = g2.payload().value(QStringLiteral("state_token")).toString();
  const QString frameBefore = v2.value(QStringLiteral("frame_ref")).toString();

  const Outcome elevOk = runDisplay(
      orch, QLatin1String(ws::kSetDatumTool),
      {{QStringLiteral("view_ref"), vref},
       {QStringLiteral("content_ref"), cref2},
       {QStringLiteral("state_token"), tok2},
       {QStringLiteral("mode"), QStringLiteral("elevation")}});
  QVERIFY(elevOk.ok());
  const QString tokElev = elevOk.payload().value(QStringLiteral("state_token")).toString();
  const QString frameElev = elevOk.payload().value(QStringLiteral("frame_ref")).toString();
  QVERIFY(frameElev != frameBefore);

  // 切 datum 后重放旧 frame_ref 必须报 stale_frame_ref
  const Outcome staleWin = runDisplay(
      orch, QLatin1String(ws::kSetWindowTool),
      {{QStringLiteral("view_ref"), vref},
       {QStringLiteral("content_ref"), cref2},
       {QStringLiteral("state_token"), tokElev},
       {QStringLiteral("mode"), QStringLiteral("window")},
       {QStringLiteral("frame_ref"), frameBefore},
       {QStringLiteral("display_top"), 900.0},
       {QStringLiteral("display_bottom"), 1500.0}});
  QVERIFY(!staleWin.ok());
  QCOMPARE(staleWin.code(), QStringLiteral("stale_frame_ref"));

  // 找到 D61 的 datum_ref 并执行 flatten
  QString d61Ref;
  for (const QJsonValue &cv :
       v2.value(QStringLiteral("datum_candidates_page")).toObject().value(QStringLiteral("items")).toArray()) {
    if (cv.toObject().value(QStringLiteral("name")).toString() == QLatin1String("D61"))
      d61Ref = cv.toObject().value(QStringLiteral("datum_ref")).toString();
  }
  QVERIFY(!d61Ref.isEmpty());
  const Outcome flatOk = runDisplay(
      orch, QLatin1String(ws::kSetDatumTool),
      {{QStringLiteral("view_ref"), vref},
       {QStringLiteral("content_ref"), cref2},
       {QStringLiteral("state_token"), tokElev},
       {QStringLiteral("mode"), QStringLiteral("flatten")},
       {QStringLiteral("datum_ref"), d61Ref}});
  QVERIFY(flatOk.ok());
  QCOMPARE(flatOk.payload().value(QStringLiteral("anchor_verification")).toArray().size(), 3);
  const double y1 = panel.topLineY(QStringLiteral("EW1"), QStringLiteral("D61"));
  const double y2 = panel.topLineY(QStringLiteral("EW2"), QStringLiteral("D61"));
  const double y3 = panel.topLineY(QStringLiteral("EW3"), QStringLiteral("D61"));
  QVERIFY(std::abs(y1 - y2) <= 0.5);
  QVERIFY(std::abs(y2 - y3) <= 0.5);

  // 源 MD 与 CSV 数据行逐行不变
  const QStringList rowsBefore = csvBefore.split(QLatin1Char('\n'));
  const QStringList rowsAfter = panel.topsCsv().split(QLatin1Char('\n'));
  QCOMPARE(rowsBefore.size(), rowsAfter.size());
  for (int i = 1; i < rowsBefore.size(); ++i)
    QCOMPARE(rowsBefore.at(i), rowsAfter.at(i));
}

void TestM2WellSectionDisplayNative::tracksProjectionVisualDiffAndZeroDataRequests() {
  SettingsGuard sg;
  SelectionContext ctx;
  WellSectionPanel panel(&ctx);
  panel.resize(1100, 700);
  panel.show();
  QVERIFY(QTest::qWaitForWindowExposed(&panel));
  panel.setSection(alignmentReadyWells());

  QSignalSpy dataSpy(&panel, &WellSectionPanel::dataRequested);
  QSignalSpy seisSpy(&panel, &WellSectionPanel::seismicRequested);
  QSignalSpy faultSpy(&panel, &WellSectionPanel::faultsRequested);

  AgentWellSectionDisplayAdapter adapter(nullptr, &panel);
  ws::AgentWellSectionDisplay orch;
  orch.setAccess(&adapter, &adapter);

  const Outcome l = runDisplay(orch, QLatin1String(ws::kViewListTool), {});
  const QString vref = l.payload().value(QStringLiteral("views")).toArray().first().toObject()
                           .value(QStringLiteral("view_ref")).toString();
  const Outcome g = runDisplay(orch, QLatin1String(ws::kViewGetTool), {{QStringLiteral("view_ref"), vref}});
  const QJsonObject view = g.payload().value(QStringLiteral("view")).toObject();
  const QString cref = view.value(QStringLiteral("content_ref")).toString();
  const QString tok = g.payload().value(QStringLiteral("state_token")).toString();
  const QJsonArray tracks =
      view.value(QStringLiteral("tracks_page")).toObject().value(QStringLiteral("items")).toArray();
  QVERIFY(tracks.size() >= 5);

  const QString tZoneRef = tracks.at(0).toObject().value(QStringLiteral("track_ref")).toString();
  const QString tGrRef = tracks.at(1).toObject().value(QStringLiteral("track_ref")).toString();
  const QString cGrRef = tracks.at(1).toObject().value(QStringLiteral("curves")).toArray().first().toObject()
                             .value(QStringLiteral("curve_ref")).toString();

  const QImage imgBefore = panel.renderImage(1.0);
  const QStringList baseMnemonics = panel.sectionTemplate().mnemonics();

  // 重排轨道、隐藏 Zone、改 GR 道宽与对数量程/颜色
  const QJsonObject grCurvePatch{
      {QStringLiteral("curve_ref"), cGrRef},
      {QStringLiteral("min"), 10.0},
      {QStringLiteral("max"), 200.0},
      {QStringLiteral("log_scale"), true},
      {QStringLiteral("color"), QStringLiteral("#B33A3A")}};
  const QJsonArray trackPatches{
      QJsonObject{{QStringLiteral("track_ref"), tZoneRef},
                  {QStringLiteral("visible"), false}},
      QJsonObject{{QStringLiteral("track_ref"), tGrRef},
                  {QStringLiteral("width_px"), 120},
                  {QStringLiteral("order"), 0},
                  {QStringLiteral("curves"), QJsonArray{grCurvePatch}}}};
  const Outcome tRes = runDisplay(
      orch, QLatin1String(ws::kSetTracksTool),
      {{QStringLiteral("view_ref"), vref},
       {QStringLiteral("content_ref"), cref},
       {QStringLiteral("state_token"), tok},
       {QStringLiteral("tracks"), trackPatches}});
  QVERIFY(tRes.ok());
  const QImage imgAfter = panel.renderImage(1.0);
  QVERIFY(imgBefore != imgAfter);
  QCOMPARE(panel.sectionTemplate().mnemonics(), baseMnemonics);
  QVERIFY(dataSpy.isEmpty());
  QVERIFY(seisSpy.isEmpty());
  QVERIFY(faultSpy.isEmpty());
  QCOMPARE(panel.effectiveSectionTemplate().tracks.size(), 4);
  QCOMPARE(panel.effectiveSectionTemplate().tracks.first().width, 120);

  // 全道隐藏必须拒绝，不留空白图件
  QJsonArray hideAll;
  for (const QJsonValue &tv : tracks)
    hideAll.append(QJsonObject{{QStringLiteral("track_ref"), tv.toObject().value(QStringLiteral("track_ref"))},
                               {QStringLiteral("visible"), false}});
  const Outcome hideFail = runDisplay(
      orch, QLatin1String(ws::kSetTracksTool),
      {{QStringLiteral("view_ref"), vref},
       {QStringLiteral("content_ref"), cref},
       {QStringLiteral("state_token"), tRes.payload().value(QStringLiteral("state_token"))},
       {QStringLiteral("tracks"), hideAll}});
  QVERIFY(!hideFail.ok());
  QCOMPARE(hideFail.code(), QStringLiteral("no_visible_tracks"));
}

void TestM2WellSectionDisplayNative::layoutProportionalFallbackAndWindowFrameBoundaries() {
  SettingsGuard sg;
  SelectionContext ctx;
  WellSectionPanel panel(&ctx);
  panel.resize(1100, 700);
  panel.show();
  QVERIFY(QTest::qWaitForWindowExposed(&panel));
  panel.setSection(richSectionWells());

  AgentWellSectionDisplayAdapter adapter(nullptr, &panel);
  ws::AgentWellSectionDisplay orch;
  orch.setAccess(&adapter, &adapter);

  const Outcome l = runDisplay(orch, QLatin1String(ws::kViewListTool), {});
  const QString vref = l.payload().value(QStringLiteral("views")).toArray().first().toObject()
                           .value(QStringLiteral("view_ref")).toString();
  const Outcome g = runDisplay(orch, QLatin1String(ws::kViewGetTool), {{QStringLiteral("view_ref"), vref}});
  const QJsonObject view = g.payload().value(QStringLiteral("view")).toObject();
  const QString cref = view.value(QStringLiteral("content_ref")).toString();
  const QString fref = view.value(QStringLiteral("frame_ref")).toString();
  const QString tok = g.payload().value(QStringLiteral("state_token")).toString();

  // 比例井距遇到缺坐标井 W3：提示 fallback 且标注 well_xy_display_only；改 gap_px 不重建曲线路径
  const quint64 curveVerBefore = panel.renderState().curveVersion;
  const Outcome layRes = runDisplay(
      orch, QLatin1String(ws::kSetLayoutTool),
      {{QStringLiteral("view_ref"), vref},
       {QStringLiteral("content_ref"), cref},
       {QStringLiteral("state_token"), tok},
       {QStringLiteral("theme_id"), QStringLiteral("colored")},
       {QStringLiteral("spacing_mode"), QStringLiteral("proportional")},
       {QStringLiteral("gap_px"), 180.0}});
  QVERIFY(layRes.ok());
  QCOMPARE(panel.renderState().curveVersion, curveVerBefore); // 改井距不重算曲线路径
  const QString warnText =
      QString::fromUtf8(QJsonDocument(layRes.payload().value(QStringLiteral("warnings")).toArray())
                            .toJson(QJsonDocument::Compact));
  QVERIFY(warnText.contains(QStringLiteral("well_xy_display_only")));
  QVERIFY(warnText.contains(QStringLiteral("C-3")));

  // 合法视窗 + 连续井区间滚动（不改井序）
  const QJsonArray wellItems =
      view.value(QStringLiteral("wells_page")).toObject().value(QStringLiteral("items")).toArray();
  const QString tok2 = layRes.payload().value(QStringLiteral("state_token")).toString();
  const Outcome winRes = runDisplay(
      orch, QLatin1String(ws::kSetWindowTool),
      {{QStringLiteral("view_ref"), vref},
       {QStringLiteral("content_ref"), cref},
       {QStringLiteral("state_token"), tok2},
       {QStringLiteral("mode"), QStringLiteral("window")},
       {QStringLiteral("frame_ref"), fref},
       {QStringLiteral("display_top"), 1050.0},
       {QStringLiteral("display_bottom"), 1350.0},
       {QStringLiteral("start_well_ref"), wellItems.at(2).toObject().value(QStringLiteral("well_ref"))},
       {QStringLiteral("end_well_ref"), wellItems.at(3).toObject().value(QStringLiteral("well_ref"))}});
  QVERIFY(winRes.ok());
  QVERIFY(!winRes.payload().value(QStringLiteral("actual")).toObject()
               .value(QStringLiteral("visible_well_refs")).toArray().isEmpty());
  QCOMPARE(panel.wellIds(), (QStringList{QStringLiteral("W1"), QStringLiteral("W2"),
                                         QStringLiteral("W3"), QStringLiteral("W4")}));

  // 不相交窗口拒绝
  const Outcome badWin = runDisplay(
      orch, QLatin1String(ws::kSetWindowTool),
      {{QStringLiteral("view_ref"), vref},
       {QStringLiteral("content_ref"), cref},
       {QStringLiteral("state_token"), winRes.payload().value(QStringLiteral("state_token"))},
       {QStringLiteral("mode"), QStringLiteral("window")},
       {QStringLiteral("frame_ref"), fref},
       {QStringLiteral("display_top"), 5000.0},
       {QStringLiteral("display_bottom"), 5500.0}});
  QVERIFY(!badWin.ok());
  QCOMPARE(badWin.code(), QStringLiteral("window_outside_section"));

  // 隐藏窗口对 set_window 报 viewport_not_ready
  panel.hide();
  const Outcome hiddenWin = runDisplay(
      orch, QLatin1String(ws::kSetWindowTool),
      {{QStringLiteral("view_ref"), vref},
       {QStringLiteral("content_ref"), cref},
       {QStringLiteral("state_token"), winRes.payload().value(QStringLiteral("state_token"))},
       {QStringLiteral("mode"), QStringLiteral("fit")}});
  QVERIFY(!hiddenWin.ok());
  QCOMPARE(hiddenWin.code(), QStringLiteral("viewport_not_ready"));
}

void TestM2WellSectionDisplayNative::imageTrackAndRenderBudgetAdmission() {
  SettingsGuard sg;
  SelectionContext ctx;
  WellSectionPanel panel(&ctx);
  panel.resize(1000, 650);
  panel.show();
  QVERIFY(QTest::qWaitForWindowExposed(&panel));
  panel.setSection(alignmentReadyWells());

  AgentWellSectionDisplayAdapter adapter(nullptr, &panel);
  ws::AgentWellSectionDisplay orch;
  orch.setAccess(&adapter, &adapter);

  // 1. 活动图片道允许只读 list/get/inspect，拒绝变更
  wellsection::SectionTemplate imgTpl = panel.sectionTemplate();
  wellsection::TrackSpec imgTrack;
  imgTrack.kind = wellsection::TrackKind::Image;
  imgTrack.width = 90;
  imgTpl.tracks.append(imgTrack);
  panel.setSectionTemplate(imgTpl);

  const Outcome l = runDisplay(orch, QLatin1String(ws::kViewListTool), {});
  const QString vref = l.payload().value(QStringLiteral("views")).toArray().first().toObject()
                           .value(QStringLiteral("view_ref")).toString();
  const Outcome g = runDisplay(orch, QLatin1String(ws::kViewGetTool), {{QStringLiteral("view_ref"), vref}});
  QVERIFY(g.ok());
  const QString cref =
      g.payload().value(QStringLiteral("view")).toObject().value(QStringLiteral("content_ref")).toString();
  const QString tok = g.payload().value(QStringLiteral("state_token")).toString();

  const Outcome blocked = runDisplay(
      orch, QLatin1String(ws::kSetLayoutTool),
      {{QStringLiteral("view_ref"), vref},
       {QStringLiteral("content_ref"), cref},
       {QStringLiteral("state_token"), tok},
       {QStringLiteral("theme_id"), QStringLiteral("print")}});
  QVERIFY(!blocked.ok());
  QCOMPARE(blocked.code(), QStringLiteral("image_track_requires_native_control"));

  // 2. 超 2,000,000 样点准入拒绝（零变更）
  panel.setSectionTemplate(wellsection::SectionTemplate::defaults());
  auto bigWells = alignmentReadyWells();
  bigWells[0].curves[0].depths.fill(1000.0f, 2000001);
  bigWells[0].curves[0].values.fill(50.0f, 2000001);
  panel.setSection(bigWells);

  const Outcome gBig = runDisplay(orch, QLatin1String(ws::kViewGetTool), {{QStringLiteral("view_ref"), vref}});
  const QString crefBig =
      gBig.payload().value(QStringLiteral("view")).toObject().value(QStringLiteral("content_ref")).toString();
  const QString tokBig = gBig.payload().value(QStringLiteral("state_token")).toString();
  const Outcome budgetFail = runDisplay(
      orch, QLatin1String(ws::kSetLayoutTool),
      {{QStringLiteral("view_ref"), vref},
       {QStringLiteral("content_ref"), crefBig},
       {QStringLiteral("state_token"), tokBig},
       {QStringLiteral("theme_id"), QStringLiteral("print")}});
  QVERIFY(!budgetFail.ok());
  QCOMPARE(budgetFail.code(), QStringLiteral("render_budget_exceeded"));
  QCOMPARE(panel.themeId(), QStringLiteral("classic"));
}

PALEO_QTEST_MAIN( TestM2WellSectionDisplayNative )
#include "tst_m2_wellsection_display_native.moc"
