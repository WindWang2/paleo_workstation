// 层：测试壳
// tst_m2_wellsection_display_lifecycle — M2 归属接管、耦合视窗、SQLite/QSettings
// 持久化隔离、重载/地震刷新/关闭重开失效、栅状子图不登记与适配器析构安全测试。
#include "../support/paleo_qtest_batch.h"
#include "../m2_wellsection_display_fixture.h"
#include "linkage/selectioncontext.h"
#include "metadata/wellsectionstore.h"
#include "ui/wellsection/wellsectiondialogs.h"
#include "ui/workspacedockdocuments.h"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDockWidget>
#include <QGraphicsView>
#include <QMainWindow>
#include <QJsonDocument>
#include <QMenu>
#include <QScrollBar>
#include <QSettings>
#include <QSignalSpy>
#include <QStackedWidget>
#include <QTabBar>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <cmath>
#include <memory>

using namespace m2_fixture;

namespace {

QVector<metadata::WellSectionLinkOverride> toStoreOverrides(
    const QVector<wellsection::LinkOverride> &in) {
  QVector<metadata::WellSectionLinkOverride> out;
  out.reserve(in.size());
  for (const auto &o : in)
    out.append({o.leftWellId, o.rightWellId, o.topName, o.connected});
  return out;
}

struct SessionHandles {
  QString vref;
  QString cref;
  QString fref;
  QString tok;
  QJsonObject view;
};

SessionHandles snapshotView(ws::AgentWellSectionDisplay &orch, const QString &vref = QString()) {
  SessionHandles h;
  if (vref.isEmpty()) {
    const Outcome l = runDisplay(orch, QLatin1String(ws::kViewListTool), {});
    h.vref = l.payload().value(QStringLiteral("views")).toArray().first().toObject()
                 .value(QStringLiteral("view_ref")).toString();
  } else {
    h.vref = vref;
  }
  const Outcome g = runDisplay(orch, QLatin1String(ws::kViewGetTool),
                               {{QStringLiteral("view_ref"), h.vref}});
  h.view = g.payload().value(QStringLiteral("view")).toObject();
  h.cref = h.view.value(QStringLiteral("content_ref")).toString();
  h.fref = h.view.value(QStringLiteral("frame_ref")).toString();
  h.tok = g.payload().value(QStringLiteral("state_token")).toString();
  return h;
}

} // namespace

class TestM2WellSectionDisplayLifecycle : public QObject {
  Q_OBJECT
private slots:
  void userTakeoverSameValueAndTracksDialogAcceptVsCancel();
  void coupledViewportTakeoverAndAutofitBaseClear();
  void idempotentClearAndStaleToken();
  void persistentStoreAndQSettingsIsolation();
  void contentReloadStripBusyCloseReopenFenceAndDestruction();
  void hiddenHostPromotedPanelKeepsHandlesUntilRelease();
};

void TestM2WellSectionDisplayLifecycle::userTakeoverSameValueAndTracksDialogAcceptVsCancel() {
  SettingsGuard sg;
  SelectionContext ctx;
  WellSectionPanel panel(&ctx);
  panel.resize(1100, 700);
  panel.show();
  QVERIFY(QTest::qWaitForWindowExposed(&panel));
  panel.setSection(alignmentReadyWells());

  AgentWellSectionDisplayAdapter adapter(nullptr, &panel);
  ws::AgentWellSectionDisplay orch;
  orch.setAccess(&adapter, &adapter);

  SessionHandles h = snapshotView(orch);
  const Outcome lay = runDisplay(
      orch, QLatin1String(ws::kSetLayoutTool),
      {{QStringLiteral("view_ref"), h.vref},
       {QStringLiteral("content_ref"), h.cref},
       {QStringLiteral("state_token"), h.tok},
       {QStringLiteral("theme_id"), QStringLiteral("colored")}});
  QVERIFY(lay.ok());
  h.tok = lay.payload().value(QStringLiteral("state_token")).toString();

  // 修改一条可见轨道的道宽
  const QJsonArray tracks =
      h.view.value(QStringLiteral("tracks_page")).toObject().value(QStringLiteral("items")).toArray();
  const QString grRef = tracks.at(1).toObject().value(QStringLiteral("track_ref")).toString();
  const Outcome trk = runDisplay(
      orch, QLatin1String(ws::kSetTracksTool),
      {{QStringLiteral("view_ref"), h.vref},
       {QStringLiteral("content_ref"), h.cref},
       {QStringLiteral("state_token"), h.tok},
       {QStringLiteral("tracks"),
        QJsonArray{QJsonObject{{QStringLiteral("track_ref"), grRef},
                               {QStringLiteral("width_px"), 112}}}}});
  QVERIFY(trk.ok());
  h.tok = trk.payload().value(QStringLiteral("state_token")).toString();
  QCOMPARE(panel.agentDisplay()->ownedGroups(),
           quint32(wellsectionui::WellSectionAgentDisplay::GTheme |
                   wellsectionui::WellSectionAgentDisplay::GTracks));

  // 1. 用户打开轨道设置对话框并点取消：不接管 GTracks，不落 QSettings
  auto *tracksBtn = panel.findChild<QToolButton *>(QStringLiteral("wellSectionTracksButton"));
  QVERIFY(tracksBtn);
  QTimer::singleShot(30, this, [] {
    if (auto *dlg = qobject_cast<WellSectionTracksDialog *>(QApplication::activeModalWidget()))
      dlg->reject();
  });
  tracksBtn->click();
  QVERIFY(panel.agentDisplay()->ownedGroups() &
          wellsectionui::WellSectionAgentDisplay::GTracks);
  QVERIFY(!QSettings(QStringLiteral("paleo"), QStringLiteral("paleo"))
               .contains(QStringLiteral("wellSection/template")));

  // 2. 用户点同值主题菜单（"colored"）：必须视为接管 theme
  auto *coloredAct = panel.findChild<QAction *>(QStringLiteral("wellSectionTheme_colored"));
  QVERIFY(coloredAct);
  coloredAct->trigger();
  QVERIFY(!(panel.agentDisplay()->ownedGroups() &
            wellsectionui::WellSectionAgentDisplay::GTheme));
  QVERIFY(panel.agentDisplay()->takenOverGroups() &
          wellsectionui::WellSectionAgentDisplay::GTheme);

  // 3. 用户打开轨道对话框并点确认：接管 GTracks，不回退到助手基底
  QTimer::singleShot(30, this, [] {
    if (auto *dlg = qobject_cast<WellSectionTracksDialog *>(QApplication::activeModalWidget()))
      dlg->accept();
  });
  tracksBtn->click();
  QVERIFY(!(panel.agentDisplay()->ownedGroups() &
            wellsectionui::WellSectionAgentDisplay::GTracks));
  QVERIFY(panel.agentDisplay()->takenOverGroups() &
          wellsectionui::WellSectionAgentDisplay::GTracks);

  // clear_overrides 必须汇报两项 taken_over 并保持用户的主题/道宽
  const SessionHandles hNow = snapshotView(orch, h.vref);
  const Outcome clr = runDisplay(orch, QLatin1String(ws::kClearOverridesTool),
                                 {{QStringLiteral("view_ref"), h.vref},
                                  {QStringLiteral("content_ref"), hNow.cref},
                                  {QStringLiteral("state_token"), hNow.tok}});
  QVERIFY(clr.ok());
  QCOMPARE(clr.status(), QStringLiteral("no_change"));
  QCOMPARE(clr.payload().value(QStringLiteral("taken_over")).toArray().size(), 2);
  QCOMPARE(panel.themeId(), QStringLiteral("colored"));
  QCOMPARE(panel.effectiveSectionTemplate().tracks.at(1).width, 112);
}

void TestM2WellSectionDisplayLifecycle::coupledViewportTakeoverAndAutofitBaseClear() {
  SettingsGuard sg;
  SelectionContext ctx;
  WellSectionPanel panel(&ctx);
  panel.resize(1000, 650);
  panel.show();
  QVERIFY(QTest::qWaitForWindowExposed(&panel));
  panel.setSection(alignmentReadyWells());
  panel.fitToView();
  QVERIFY(panel.isAutofit());

  AgentWellSectionDisplayAdapter adapter(nullptr, &panel);
  ws::AgentWellSectionDisplay orch;
  orch.setAccess(&adapter, &adapter);

  // 用例 A：datum 改布局时用户接管视窗，clear(datum) 不得用第二次 fitToView 覆盖用户视窗
  SessionHandles h = snapshotView(orch);
  const Outcome flat = runDisplay(
      orch, QLatin1String(ws::kSetDatumTool),
      {{QStringLiteral("view_ref"), h.vref},
       {QStringLiteral("content_ref"), h.cref},
       {QStringLiteral("state_token"), h.tok},
       {QStringLiteral("mode"), QStringLiteral("depth")}});
  QVERIFY(flat.ok());

  QString d61Ref;
  for (const QJsonValue &cv :
       h.view.value(QStringLiteral("datum_candidates_page")).toObject().value(QStringLiteral("items")).toArray()) {
    if (cv.toObject().value(QStringLiteral("name")).toString() == QLatin1String("D61"))
      d61Ref = cv.toObject().value(QStringLiteral("datum_ref")).toString();
  }
  const Outcome flat2 = runDisplay(
      orch, QLatin1String(ws::kSetDatumTool),
      {{QStringLiteral("view_ref"), h.vref},
       {QStringLiteral("content_ref"), h.cref},
       {QStringLiteral("state_token"), flat.payload().value(QStringLiteral("state_token"))},
       {QStringLiteral("mode"), QStringLiteral("flatten")},
       {QStringLiteral("datum_ref"), d61Ref}});
  QVERIFY(flat2.ok());

  // 模拟用户手动滚轮缩放与滚动（触发 View::depthZoomRequested + scroll）
  emit panel.graphicsView()->depthZoomRequested(1.3, 0.0, 200);
  panel.graphicsView()->verticalScrollBar()->setValue(18);
  const int userScrollV = panel.graphicsView()->verticalScrollBar()->value();

  const SessionHandles hMid = snapshotView(orch, h.vref);
  const Outcome clrDatum = runDisplay(
      orch, QLatin1String(ws::kClearOverridesTool),
      {{QStringLiteral("view_ref"), h.vref},
       {QStringLiteral("content_ref"), h.cref},
       {QStringLiteral("state_token"), hMid.tok}});
  QVERIFY(clrDatum.ok());
  QCOMPARE(panel.datum().mode, wellsection::DatumMode::Depth);
  QCOMPARE(panel.graphicsView()->verticalScrollBar()->value(), userScrollV);

  // 用例 B：非 autofit 基底 → 助手 set_window(fit) → clear_overrides(window) 还原基底 pxPerMeter & gapPx
  const Outcome wManual = runDisplay(
      orch, QLatin1String(ws::kSetWindowTool),
      {{QStringLiteral("view_ref"), h.vref},
       {QStringLiteral("content_ref"), h.cref},
       {QStringLiteral("state_token"), clrDatum.payload().value(QStringLiteral("state_token"))},
       {QStringLiteral("mode"), QStringLiteral("window")},
       {QStringLiteral("frame_ref"), clrDatum.payload().value(QStringLiteral("frame_ref"))},
       {QStringLiteral("display_top"), 1020.0},
       {QStringLiteral("display_bottom"), 1380.0}});
  QVERIFY(wManual.ok());
  QVERIFY(!panel.isAutofit());
  // 用户先接管并固定非 autofit + gapPx
  emit panel.graphicsView()->gapZoomRequested(1.2);
  const double basePpm = panel.pxPerMeter();
  const double baseGap = panel.gapWidth();

  const SessionHandles hUser = snapshotView(orch, h.vref);
  const Outcome fitAgent = runDisplay(
      orch, QLatin1String(ws::kSetWindowTool),
      {{QStringLiteral("view_ref"), h.vref},
       {QStringLiteral("content_ref"), h.cref},
       {QStringLiteral("state_token"), hUser.tok},
       {QStringLiteral("mode"), QStringLiteral("fit")}});
  QVERIFY(fitAgent.ok());
  QVERIFY(panel.isAutofit());

  const Outcome clrWin = runDisplay(
      orch, QLatin1String(ws::kClearOverridesTool),
      {{QStringLiteral("view_ref"), h.vref},
       {QStringLiteral("content_ref"), h.cref},
       {QStringLiteral("state_token"), fitAgent.payload().value(QStringLiteral("state_token"))},
       {QStringLiteral("groups"), QJsonArray{QStringLiteral("window")}}});
  QVERIFY(clrWin.ok());
  QVERIFY(!panel.isAutofit());
  QVERIFY(std::abs(panel.pxPerMeter() - basePpm) < 1e-6);
  QVERIFY(std::abs(panel.gapWidth() - baseGap) < 1e-6);

  // 用例 C：跨轮次残余 GWindow 接管位不得毒化下一轮 clear_overrides 恢复 autofit，
  // 且用户原生 setDatum 后旧 frame_ref 必须失效。
  const SessionHandles hCycle = snapshotView(orch, h.vref);
  const Outcome layGap = runDisplay(
      orch, QLatin1String(ws::kSetLayoutTool),
      {{QStringLiteral("view_ref"), h.vref},
       {QStringLiteral("content_ref"), h.cref},
       {QStringLiteral("state_token"), hCycle.tok},
       {QStringLiteral("gap_px"), 130.0}});
  QVERIFY(layGap.ok());
  emit panel.graphicsView()->depthZoomRequested(1.1, 0.0, 100); // 置 GWindow 接管
  const SessionHandles hAfterZoom = snapshotView(orch, h.vref);
  const Outcome clrGap = runDisplay(
      orch, QLatin1String(ws::kClearOverridesTool),
      {{QStringLiteral("view_ref"), h.vref},
       {QStringLiteral("content_ref"), h.cref},
       {QStringLiteral("state_token"), hAfterZoom.tok},
       {QStringLiteral("groups"), QJsonArray{QStringLiteral("gap")}}});
  QVERIFY(clrGap.ok());
  QCOMPARE(panel.agentDisplay()->ownedGroups(), quint32(0));

  panel.fitToView();
  QVERIFY(panel.isAutofit());
  const SessionHandles hCycle2 = snapshotView(orch, h.vref);
  const Outcome flatCycle2 = runDisplay(
      orch, QLatin1String(ws::kSetDatumTool),
      {{QStringLiteral("view_ref"), h.vref},
       {QStringLiteral("content_ref"), h.cref},
       {QStringLiteral("state_token"), hCycle2.tok},
       {QStringLiteral("mode"), QStringLiteral("flatten")},
       {QStringLiteral("datum_ref"), d61Ref}});
  QVERIFY(flatCycle2.ok());
  const Outcome winZoom = runDisplay(
      orch, QLatin1String(ws::kSetWindowTool),
      {{QStringLiteral("view_ref"), h.vref},
       {QStringLiteral("content_ref"), h.cref},
       {QStringLiteral("state_token"), flatCycle2.payload().value(QStringLiteral("state_token"))},
       {QStringLiteral("mode"), QStringLiteral("window")},
       {QStringLiteral("frame_ref"), flatCycle2.payload().value(QStringLiteral("frame_ref"))},
       {QStringLiteral("display_top"), -50.0},
       {QStringLiteral("display_bottom"), 50.0}});
  QVERIFY(winZoom.ok());
  QVERIFY(!panel.isAutofit());
  const Outcome clrCycle2 = runDisplay(
      orch, QLatin1String(ws::kClearOverridesTool),
      {{QStringLiteral("view_ref"), h.vref},
       {QStringLiteral("content_ref"), h.cref},
       {QStringLiteral("state_token"), winZoom.payload().value(QStringLiteral("state_token"))}});
  QVERIFY(clrCycle2.ok());
  QVERIFY(panel.isAutofit());

  // 用户改 datum 必须让旧 frame_ref 立即失效
  const QString oldFrameRef = snapshotView(orch, h.vref).fref;
  panel.setFlattenTop(QStringLiteral("D61"));
  const SessionHandles hPostUserDatum = snapshotView(orch, h.vref);
  QVERIFY(hPostUserDatum.fref != oldFrameRef);
  const Outcome staleFrame = runDisplay(
      orch, QLatin1String(ws::kSetWindowTool),
      {{QStringLiteral("view_ref"), h.vref},
       {QStringLiteral("content_ref"), h.cref},
       {QStringLiteral("state_token"), hPostUserDatum.tok},
       {QStringLiteral("mode"), QStringLiteral("window")},
       {QStringLiteral("frame_ref"), oldFrameRef},
       {QStringLiteral("display_top"), -100.0},
       {QStringLiteral("display_bottom"), 100.0}});
  QVERIFY(!staleFrame.ok());
  QCOMPARE(staleFrame.code(), QStringLiteral("stale_frame_ref"));
}

void TestM2WellSectionDisplayLifecycle::idempotentClearAndStaleToken() {
  SettingsGuard sg;
  SelectionContext ctx;
  WellSectionPanel panel(&ctx);
  panel.resize(900, 600);
  panel.show();
  QVERIFY(QTest::qWaitForWindowExposed(&panel));
  panel.setSection(alignmentReadyWells());

  AgentWellSectionDisplayAdapter adapter(nullptr, &panel);
  ws::AgentWellSectionDisplay orch;
  orch.setAccess(&adapter, &adapter);

  const SessionHandles h = snapshotView(orch);
  const Outcome lay = runDisplay(
      orch, QLatin1String(ws::kSetLayoutTool),
      {{QStringLiteral("view_ref"), h.vref},
       {QStringLiteral("content_ref"), h.cref},
       {QStringLiteral("state_token"), h.tok},
       {QStringLiteral("theme_id"), QStringLiteral("print")}});
  QVERIFY(lay.ok());
  const QString newTok = lay.payload().value(QStringLiteral("state_token")).toString();

  // 用旧 token 调用直接报 state_stale
  const Outcome staleClr = runDisplay(
      orch, QLatin1String(ws::kClearOverridesTool),
      {{QStringLiteral("view_ref"), h.vref},
       {QStringLiteral("content_ref"), h.cref},
       {QStringLiteral("state_token"), h.tok}});
  QVERIFY(!staleClr.ok());
  QCOMPARE(staleClr.code(), QStringLiteral("state_stale"));

  // 一次清除 + 幂等二次清除
  const Outcome clr1 = runDisplay(
      orch, QLatin1String(ws::kClearOverridesTool),
      {{QStringLiteral("view_ref"), h.vref},
       {QStringLiteral("content_ref"), h.cref},
       {QStringLiteral("state_token"), newTok}});
  QVERIFY(clr1.ok());
  QCOMPARE(clr1.status(), QStringLiteral("cleared"));

  const Outcome clr2 = runDisplay(
      orch, QLatin1String(ws::kClearOverridesTool),
      {{QStringLiteral("view_ref"), h.vref},
       {QStringLiteral("content_ref"), h.cref},
       {QStringLiteral("state_token"), clr1.payload().value(QStringLiteral("state_token"))}});
  QVERIFY(clr2.ok());
  QCOMPARE(clr2.status(), QStringLiteral("no_change"));
  QCOMPARE(clr2.payload().value(QStringLiteral("restored")).toArray().size(), 0);

  // 游标偏移篡改防护：把有效游标后缀从 .1 改为 .2 必须拒绝
  const Outcome p1 = runDisplay(
      orch, QLatin1String(ws::kViewGetTool),
      {{QStringLiteral("view_ref"), h.vref},
       {QStringLiteral("section_page"), QStringLiteral("wells")},
       {QStringLiteral("page_size"), 1}});
  QVERIFY(p1.ok());
  const QString cur = p1.payload()
                          .value(QStringLiteral("view"))
                          .toObject()
                          .value(QStringLiteral("page"))
                          .toObject()
                          .value(QStringLiteral("next_cursor"))
                          .toString();
  QVERIFY(cur.endsWith(QLatin1String(".1")));
  const QString tampered = cur.left(cur.size() - 1) + QLatin1Char('2');
  const Outcome pTampered = runDisplay(
      orch, QLatin1String(ws::kViewGetTool),
      {{QStringLiteral("view_ref"), h.vref},
       {QStringLiteral("section_page"), QStringLiteral("wells")},
       {QStringLiteral("page_cursor"), tampered}});
  QVERIFY(!pTampered.ok());
  QCOMPARE(pTampered.code(), QStringLiteral("stale_cursor"));
}

void TestM2WellSectionDisplayLifecycle::persistentStoreAndQSettingsIsolation() {
  SettingsGuard sg;
  QTemporaryDir tmp;
  QVERIFY(tmp.isValid());
  const QString sqlitePath = tmp.filePath(QStringLiteral("project.sqlite"));
  metadata::WellSectionStore store(sqlitePath);
  QString err;
  QVERIFY2(store.open(&err), qPrintable(err));

  SelectionContext ctx;
  WellSectionPanel panel(&ctx);
  panel.resize(1000, 650);
  panel.show();
  QVERIFY(QTest::qWaitForWindowExposed(&panel));
  panel.setSection(alignmentReadyWells());

  // 镜像 paleomainwindow_wellsection.cpp 的 saveSectionEdits（走 persistentSpacingMode()）
  int saveCount = 0;
  const auto saveSectionEdits = [&] {
    QString sErr;
    const auto rec = store.save(
        QStringLiteral("default"), panel.wellIds(), toStoreOverrides(panel.linkOverrides()),
        panel.depthDomain(), panel.persistentSpacingMode(), &sErr);
    QVERIFY2(rec.valid(), qPrintable(sErr));
    ++saveCount;
  };
  connect(&panel, &WellSectionPanel::linkOverridesChanged, this, saveSectionEdits);
  connect(&panel, &WellSectionPanel::spacingModeChanged, this, saveSectionEdits);

  AgentWellSectionDisplayAdapter adapter(nullptr, &panel);
  ws::AgentWellSectionDisplay orch;
  orch.setAccess(&adapter, &adapter);
  const SessionHandles h = snapshotView(orch);

  // 1. 助手临时改 theme + proportional + flatten：不写 QSettings，不触发 store 保存
  const Outcome lay = runDisplay(
      orch, QLatin1String(ws::kSetLayoutTool),
      {{QStringLiteral("view_ref"), h.vref},
       {QStringLiteral("content_ref"), h.cref},
       {QStringLiteral("state_token"), h.tok},
       {QStringLiteral("theme_id"), QStringLiteral("colored")},
       {QStringLiteral("spacing_mode"), QStringLiteral("proportional")}});
  QVERIFY(lay.ok());
  QCOMPARE(saveCount, 0);
  QCOMPARE(panel.spacingMode(), wellsection::SpacingMode::Proportional);
  QCOMPARE(panel.persistentSpacingMode(), wellsection::SpacingMode::Equal);
  QSettings qs(QStringLiteral("paleo"), QStringLiteral("paleo"));
  QVERIFY(!qs.contains(QStringLiteral("wellSection/theme")));
  QVERIFY(!qs.contains(QStringLiteral("wellSection/spacing")));

  // 2. 助手临时 proportional 期间用户断开连线（触发 linkOverridesChanged -> saveSectionEdits）：
  // 落盘 SQLite 仍必须保持用户基底 Equal，不得被临时 spacing 污染
  panel.toggleLink(0, QStringLiteral("D61"), false);
  QCOMPARE(saveCount, 1);
  const metadata::WellSectionRecord rec1 = store.load(QStringLiteral("default"), &err);
  QVERIFY(rec1.valid());
  QVERIFY(rec1.spacing.has_value());
  QCOMPARE(*rec1.spacing, wellsection::SpacingMode::Equal);

  // 3. 用户经间距菜单显式采纳 Proportional：接管 spacing 并正确写入 SQLite
  auto *spacingBtn = panel.findChild<QToolButton *>(QStringLiteral("wellSectionSpacingButton"));
  QVERIFY(spacingBtn && spacingBtn->menu() && spacingBtn->menu()->actions().size() >= 2);
  spacingBtn->menu()->actions().at(1)->trigger();
  QCOMPARE(saveCount, 2);
  QCOMPARE(panel.persistentSpacingMode(), wellsection::SpacingMode::Proportional);
  const metadata::WellSectionRecord rec2 = store.load(QStringLiteral("default"), &err);
  QVERIFY(rec2.spacing.has_value());
  QCOMPARE(*rec2.spacing, wellsection::SpacingMode::Proportional);
}

void TestM2WellSectionDisplayLifecycle::contentReloadStripBusyCloseReopenFenceAndDestruction() {
  SettingsGuard sg;
  SelectionContext ctx;
  WellSectionPanel panel(&ctx);
  panel.resize(1000, 650);
  panel.show();
  QVERIFY(QTest::qWaitForWindowExposed(&panel));
  auto wellsA = alignmentReadyWells();
  panel.setSection(wellsA);

  // 模拟独立栅状图子面板（不得登记入适配器，list 只报出主面板 1 个视图）
  WellSectionPanel fenceSubPanel(&ctx);
  fenceSubPanel.setSection(wellsA);

  auto adapter = std::make_unique<AgentWellSectionDisplayAdapter>(nullptr, &panel);
  ws::AgentWellSectionDisplay orch;
  orch.setAccess(adapter.get(), adapter.get());

  const Outcome l0 = runDisplay(orch, QLatin1String(ws::kViewListTool), {});
  QCOMPARE(l0.payload().value(QStringLiteral("total_count")).toInt(), 1);
  SessionHandles h = snapshotView(orch);

  const Outcome lay = runDisplay(
      orch, QLatin1String(ws::kSetLayoutTool),
      {{QStringLiteral("view_ref"), h.vref},
       {QStringLiteral("content_ref"), h.cref},
       {QStringLiteral("state_token"), h.tok},
       {QStringLiteral("theme_id"), QStringLiteral("print")}});
  QVERIFY(lay.ok());
  QCOMPARE(panel.themeId(), QStringLiteral("print"));

  // 1. 换井/重载（section B）先归还助手持有组、再作废旧 content_ref
  auto wellsB = richSectionWells();
  panel.setSection(wellsB);
  QCOMPARE(panel.themeId(), QStringLiteral("classic"));
  QCOMPARE(panel.agentDisplay()->ownedGroups(), quint32(0));
  const Outcome staleCref = runDisplay(
      orch, QLatin1String(ws::kSetLayoutTool),
      {{QStringLiteral("view_ref"), h.vref},
       {QStringLiteral("content_ref"), h.cref},
       {QStringLiteral("state_token"), lay.payload().value(QStringLiteral("state_token"))},
       {QStringLiteral("theme_id"), QStringLiteral("colored")}});
  QVERIFY(!staleCref.ok());
  QCOMPARE(staleCref.code(), QStringLiteral("invalid_content_ref"));

  // 2. strip 刷新改变有效顶时归还助手组并更新 content_ref
  SessionHandles hB = snapshotView(orch, h.vref);
  const Outcome layB = runDisplay(
      orch, QLatin1String(ws::kSetLayoutTool),
      {{QStringLiteral("view_ref"), h.vref},
       {QStringLiteral("content_ref"), hB.cref},
       {QStringLiteral("state_token"), hB.tok},
       {QStringLiteral("theme_id"), QStringLiteral("colored")}});
  QVERIFY(layB.ok());
  for (auto &w : wellsB)
    w.correlationTops = QVector<wellsection::Top>{{QStringLiteral("S1"), 1100.0}};
  panel.setSection(wellsB);
  panel.setSeismicStrip(makeCorrelationStrip(wellsB));
  QCOMPARE(panel.themeId(), QStringLiteral("classic"));
  SessionHandles hStrip = snapshotView(orch, h.vref);
  QVERIFY(hStrip.cref != hB.cref);

  // 3. busy 态诚实回报并拒绝修改
  panel.setBusy(true);
  const Outcome gBusy = runDisplay(orch, QLatin1String(ws::kViewGetTool),
                                   {{QStringLiteral("view_ref"), h.vref}});
  QCOMPARE(gBusy.payload().value(QStringLiteral("view")).toObject().value(QStringLiteral("state")).toString(),
           QStringLiteral("busy"));
  QCOMPARE(gBusy.payload().value(QStringLiteral("view")).toObject().value(QStringLiteral("presentation")).toString(),
           QStringLiteral("pending"));
  const Outcome busySet = runDisplay(
      orch, QLatin1String(ws::kSetLayoutTool),
      {{QStringLiteral("view_ref"), h.vref},
       {QStringLiteral("content_ref"), hStrip.cref},
       {QStringLiteral("state_token"), gBusy.payload().value(QStringLiteral("state_token"))},
       {QStringLiteral("theme_id"), QStringLiteral("print")}});
  QVERIFY(!busySet.ok());
  QCOMPARE(busySet.code(), QStringLiteral("section_busy"));
  panel.setBusy(false);

  // 4. 关闭并重开后旧 view_ref 失效并签发新句柄
  panel.close();
  panel.show();
  QVERIFY(QTest::qWaitForWindowExposed(&panel));
  const Outcome staleView = runDisplay(orch, QLatin1String(ws::kViewGetTool),
                                       {{QStringLiteral("view_ref"), h.vref}});
  QVERIFY(!staleView.ok());
  QCOMPARE(staleView.code(), QStringLiteral("invalid_view_ref"));
  const SessionHandles hReopen = snapshotView(orch);
  QVERIFY(hReopen.vref != h.vref);

  // 5. 适配器析构后调用干净报不可用，不崩溃
  adapter.reset();
  const Outcome deadRes = runDisplay(orch, QLatin1String(ws::kViewListTool), {});
  QVERIFY(!deadRes.ok());
  QCOMPARE(deadRes.code(), QStringLiteral("wellsection_display_provider_unavailable"));
}

void TestM2WellSectionDisplayLifecycle::hiddenHostPromotedPanelKeepsHandlesUntilRelease()
{
  SettingsGuard sg;
  SelectionContext ctx;
  auto *panel = new WellSectionPanel(&ctx); // dock/window 持有，避免栈对象被 QObject 父对象二次删除
  panel->setSection(alignmentReadyWells());
  QMainWindow window;
  auto *tabs = new QTabBar;
  auto *stack = new QStackedWidget;
  auto *central = new QWidget;
  auto *layout = new QVBoxLayout(central);
  layout->addWidget(tabs);
  layout->addWidget(stack);
  window.setCentralWidget(central);
  tabs->setTabsClosable(true);
  const int surface = tabs->addTab(QStringLiteral("data"));
  tabs->setTabData(surface, QVariantMap{{QStringLiteral("surface"), QStringLiteral("data")},
                                      {QStringLiteral("page"), QStringLiteral("data")}});
  auto *hostDock = new QDockWidget(QStringLiteral("well"), &window);
  hostDock->setObjectName(QStringLiteral("wellSectionDock"));
  hostDock->setWidget(panel);
  window.addDockWidget(Qt::BottomDockWidgetArea, hostDock);
  hostDock->hide();

  AgentWellSectionDisplayAdapter adapter(hostDock, panel);
  ws::AgentWellSectionDisplay orch;
  orch.setAccess(&adapter, &adapter);
  WorkspaceDockDocuments::Host documentsHost;
  documentsHost.currentPage = [] { return QStringLiteral("data"); };
  documentsHost.showPage = [](const QString &) {};
  documentsHost.showStartup = [] {};
  WorkspaceDockDocuments documents(tabs, stack, documentsHost);
  window.show();
  QVERIFY(QTest::qWaitForWindowExposed(&window));

  WorkspaceDockDocuments::open(&window, hostDock);
  QTest::qWait(20);
  QVERIFY(hostDock->widget() == nullptr);
  QVERIFY(hostDock->isHidden());
  SessionHandles first = snapshotView(orch);
  QVERIFY(first.view.value(QStringLiteral("visible")).toBool());
  QCOMPARE(first.view.value(QStringLiteral("presentation")).toString(), QStringLiteral("presented"));

  const Outcome lay = runDisplay(
      orch, QLatin1String(ws::kSetLayoutTool),
      {{QStringLiteral("view_ref"), first.vref},
       {QStringLiteral("content_ref"), first.cref},
       {QStringLiteral("state_token"), first.tok},
       {QStringLiteral("theme_id"), QStringLiteral("print")}});
  QVERIFY2(lay.ok(), qPrintable(QJsonDocument(lay.payload()).toJson(QJsonDocument::Compact)));
  QVERIFY(panel->agentDisplay()->ownedGroups() != 0);

  QCloseEvent hostClose;
  QApplication::sendEvent(hostDock, &hostClose); // host Close 也必须还原 Agent 接管
  QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
  QCOMPARE(panel->agentDisplay()->ownedGroups(), quint32(0));
  first = snapshotView(orch); // host Close 清空旧内容句柄；以新句柄验证标签切换稳定性

  tabs->setCurrentIndex(surface);
  QTest::qWait(20);
  SessionHandles hidden = snapshotView(orch, first.vref);
  QCOMPARE(hidden.vref, first.vref);
  QCOMPARE(hidden.cref, first.cref);
  QVERIFY(!hidden.view.value(QStringLiteral("visible")).toBool());
  QCOMPARE(hidden.view.value(QStringLiteral("presentation")).toString(), QStringLiteral("hidden"));

  tabs->setCurrentIndex(1);
  QTest::qWait(20);
  SessionHandles shown = snapshotView(orch, first.vref);
  QCOMPARE(shown.vref, first.vref);
  QCOMPARE(shown.cref, first.cref);
  QVERIFY(shown.view.value(QStringLiteral("visible")).toBool());
  QCOMPARE(shown.view.value(QStringLiteral("presentation")).toString(), QStringLiteral("presented"));

  documents.release(1, true);
  tabs->removeTab(1);
  QTest::qWait(20);
  const Outcome stale = runDisplay(orch, QLatin1String(ws::kViewGetTool),
                                   {{QStringLiteral("view_ref"), first.vref}});
  QVERIFY(!stale.ok());
  QCOMPARE(stale.code(), QStringLiteral("invalid_view_ref"));
  QVERIFY(hostDock->widget() == panel);

  WorkspaceDockDocuments::open(&window, hostDock);
  QTest::qWait(20);
  SessionHandles reopened = snapshotView(orch);
  QVERIFY(reopened.vref != first.vref);
}

PALEO_QTEST_MAIN( TestM2WellSectionDisplayLifecycle )
#include "tst_m2_wellsection_display_lifecycle.moc"
