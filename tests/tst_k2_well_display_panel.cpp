// 层：测试壳
// tst_k2_well_display_panel — K2：WellCompositePanel 临时显示覆盖层（任务书 W6–W9、
// W11 的面板侧验收行）。
//
// 用真实 WellCompositePanel/Canvas（offscreen，显示到 900×700 使视口几何可信）验证：
//   · 轨道/曲线/测深显示修改先校验后应用、真实 getter 回读；
//   · 临时覆盖不进持久基底：会话道配置（QSettings）、道宽集、sidecar 曲线覆盖与
//     析构保存写出的都是去掉仍归 Agent 所有覆盖后的用户基底；
//   · 用户接管：按值对账（手改宽度/显隐）只移交被改字段；道配置对话框只移交其
//     差量里的键，用户原样确定时仍归 Agent 的键在曲线重注入后补回；
//   · clear 只清仍归 Agent 所有的覆盖，不整份写回旧快照；
//   · 只读 sidecar 策略：坏 sidecar 只报告，不 .corrupt 备份/覆盖/修复。
// 数值数组（depths/values）在全部显示操作前后哈希不变。
#include <QApplication>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDialog>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUuid>

#include <cmath>
#include <functional>
#include <limits>
#include <memory>

#include "k2_well_display_warnspy.h"
#include "qgis/qgisruntime.h"
#include "ui/wellcomposite/wellcompositecanvas.h"
#include "ui/wellcomposite/wellcompositepanel.h"
#include "ui/wellcomposite/wellcompositestore.h"
#include "ui/wellcomposite/wellcompositetrack.h"

using namespace WellComposite;
using k2_fixture::WarningSpy;

namespace {

// 三条单曲线道：MD 100–200 m（101 样点），GR 第 50 行缺测哨兵。
QVector<CurveData> sampleCurves()
{
  const QStringList names{QStringLiteral("GR"), QStringLiteral("RHOB"), QStringLiteral("NPHI")};
  const QStringList units{QStringLiteral("API"), QStringLiteral("G/CC"), QStringLiteral("%")};
  QVector<CurveData> out;
  for (int c = 0; c < names.size(); ++c) {
    CurveData curve;
    curve.name = names.at(c);
    curve.unit = units.at(c);
    for (int i = 0; i < 101; ++i) {
      curve.depths.append(float(100 + i));
      curve.values.append(c == 0 && i == 50 ? -9999.0f : float(20 + c * 30 + (i * 7) % 40));
    }
    out.append(curve);
  }
  return out;
}

QByteArray arraysHash(const QVector<CurveData> &curves)
{
  QCryptographicHash hash(QCryptographicHash::Sha256);
  QByteArray bytes;
  QDataStream stream(&bytes, QIODevice::WriteOnly);
  for (const CurveData &curve : curves)
    stream << curve.depths << curve.values;
  hash.addData(bytes);
  return hash.result().toHex();
}

QByteArray liveArraysHash(const WellCompositePanel &panel)
{
  QVector<CurveData> curves;
  for (const auto &track : panel.canvas()->tracks())
    if (const auto curveTrack = std::dynamic_pointer_cast<CurveTrack>(track))
      curves += curveTrack->curves();
  return arraysHash(curves);
}

QList<std::shared_ptr<CurveTrack>> curveTracks(const WellCompositePanel &panel)
{
  QList<std::shared_ptr<CurveTrack>> out;
  for (const auto &track : panel.canvas()->tracks())
    if (const auto curveTrack = std::dynamic_pointer_cast<CurveTrack>(track))
      out.append(curveTrack);
  return out;
}

int trackIndex(const WellCompositePanel &panel, const WellTrack *track)
{
  const auto tracks = panel.canvas()->tracks();
  for (int i = 0; i < tracks.size(); ++i)
    if (tracks.at(i).get() == track)
      return i;
  return -1;
}

CurveData curveNamed(const CurveTrack &track, const QString &name)
{
  for (const CurveData &curve : track.curves())
    if (curve.name == name)
      return curve;
  return CurveData();
}

// 会话道配置里承载指定曲线的 spec（按曲线名找，不依赖类型 id/下标）。
TrackSpec specOfCurve(const QList<TrackSpec> &specs, const QString &curveName)
{
  for (const TrackSpec &spec : specs)
    if (spec.curveNames().contains(curveName))
      return spec;
  return TrackSpec();
}

// 会话道配置应覆盖的非文档轨道数（深度标尺道 + 曲线道等；文档绑定道不入会话）。
int persistedTrackCount(const WellCompositePanel &panel) {
  int count = 0;
  for (const auto &track : panel.canvas()->tracks())
    if (track && track->documentTrackId().isEmpty())
      ++count;
  return count;
}

// 失败诊断：把会话道配置逐条摊开（类型/标题/宽度/曲线）。
QString describe(const QList<TrackSpec> &specs)
{
  QStringList lines;
  for (const TrackSpec &spec : specs)
    lines << QStringLiteral("%1 | %2 | w=%3 | %4")
                 .arg(spec.typeId, spec.title, QString::number(spec.width),
                      spec.curveNames().join(QLatin1Char(',')));
  return lines.join(QLatin1Char('\n'));
}

QByteArray fileBytes(const QString &path)
{
  QFile file(path);
  return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QJsonObject sidecarJson(const QString &path)
{
  return QJsonDocument::fromJson(fileBytes(path)).object();
}

// 模态驱动器：原生提示/对话框走静态 QMessageBox 与 QDialog::exec() 时，由定时器
// 在嵌套事件循环里找到活动模态框，先让 onModal 改写（模拟用户输入）再关闭。
struct ModalDriver
{
  std::function<void(QWidget *)> onModal;
  QTimer timer;
  int closed = 0;
  ModalDriver() {
    QObject::connect(&timer, &QTimer::timeout, [this] {
      QWidget *modal = QApplication::activeModalWidget();
      if (!modal)
        return;
      if (onModal)
        onModal(modal);
      ++closed;
      if (auto *box = qobject_cast<QMessageBox *>(modal))
        box->accept();
      else if (auto *dialog = qobject_cast<QDialog *>(modal))
        dialog->accept();
      else
        modal->close();
    });
    timer.start(5);
  }
};

ComprehensiveWellData compositeData(const QString &well, const QVector<CurveData> &curves)
{
  ComprehensiveWellData data;
  data.wellName = well;
  data.minDepth = 100.0;
  data.maxDepth = 200.0;
  data.continuousCurves = curves;
  return data;
}

struct Fixture
{
  QTemporaryDir tmp;
  QString project = QStringLiteral("k2-panel-") + QUuid::createUuid().toString(QUuid::Id128).left(12);
  QString well = QStringLiteral("K2-WELL");
  QVector<CurveData> curves = sampleCurves();
  std::unique_ptr<WellCompositePanel> panel;

  ~Fixture() {
    panel.reset(); // 析构保存：会话道配置必须已是不含临时覆盖的基底投影
    WellCompositeStore::clearSessionTracks(project, well);
  }

  // show 到 900×700：画布 body ≥ 80px，视口几何可信（缩放夹取生效）。
  void prepare(WellCompositePanel &target) const {
    target.setProjectName(project);
    target.resize(900, 700);
    target.show();
    QTest::qWait(20);
  }

  bool load(const QString &sourcePath = QString()) {
    panel = std::make_unique<WellCompositePanel>();
    prepare(*panel);
    if (!sourcePath.isEmpty()) {
      if (!panel->loadWellData(compositeData(well, curves), sourcePath, false))
        return false;
    } else if (!panel->loadLasCurves(well, curves, {}))
      return false;
    QTest::qWait(20);
    return panel->agentAssembled();
  }

  // 用户在原生界面的改法：直接改道属性，再发画布的用户动作信号。
  void userSetWidth(const std::shared_ptr<WellTrack> &track, qreal width) {
    track->setWidth(width);
    emit panel->canvas()->trackWidthChanged(trackIndex(*panel, track.get()));
  }
  void userSetVisible(const std::shared_ptr<WellTrack> &track, bool visible) {
    track->setVisible(visible);
    emit panel->canvas()->trackVisibilityChanged(trackIndex(*panel, track.get()));
  }

  QList<TrackSpec> sessionSpecs() const { return WellCompositeStore::loadSessionTracks(project, well); }
};

} // namespace

class TestK2WellDisplayPanel : public QObject
{
  Q_OBJECT

private slots:
  void initTestCase() {
    QVERIFY(qgetenv("QT_QPA_PLATFORM").isEmpty() || qgetenv("QT_QPA_PLATFORM") == "offscreen");
  }

  void trackPatchesApplyReadbackAndUserTakeover();
  void sessionAndDestructorSavesHoldBaseNotOverrides();
  void curveDisplayNeverReachesSession();
  void configDialogTakesOverOnlyEditedFields();
  void untouchedConfigDialogKeepsAgentValuesItsWidgetsCannotRepresent();
  void clearRestoresOwnedFieldsAndKeepsUserTakeover();
  void structuralTrackChangeKeepsAgentOrderOutOfPersistence();
  void scaleLimitsMustHoldOnTheNativeFloatCurve();
  void depthViewClampUnitsAndUserNavigationTakeover();
  void rejectsProtectedTargetsAndInvalidValuesAtomically();
  void reloadDropsOverrides();
  void readOnlySidecarPolicyReportsWithoutRepair();
};

// ---- W7：轨道显示与用户接管 --------------------------------------------------

void TestK2WellDisplayPanel::trackPatchesApplyReadbackAndUserTakeover()
{
  Fixture fixture;
  QVERIFY(fixture.load());
  const QList<std::shared_ptr<CurveTrack>> tracks = curveTracks(*fixture.panel);
  QCOMPARE(tracks.size(), 3);
  const std::shared_ptr<CurveTrack> first = tracks.at(0);
  const std::shared_ptr<CurveTrack> second = tracks.at(1);
  const QByteArray arrays = liveArraysHash(*fixture.panel);
  QCOMPARE(fixture.panel->agentOverrideCount(), 0);
  QVERIFY(fixture.panel->agentMdCoverage().ok);
  QCOMPARE(fixture.panel->agentMdCoverage().dataTop, 100.0);
  QCOMPARE(fixture.panel->agentMdCoverage().dataBottom, 200.0);

  // 两条补丁一次应用：宽度/网格/显隐；回读以真实 getter 为准。
  AgentTrackPatchApply gridPatch;
  gridPatch.track = first.get();
  gridPatch.patch.width = 222.0;
  gridPatch.patch.showGrid = false;
  gridPatch.patch.gridDensity = 1;
  AgentTrackPatchApply hidePatch;
  hidePatch.track = second.get();
  hidePatch.patch.visible = false;
  QVector<AgentTrackPatch> changed;
  QString code, field;
  QVERIFY2(fixture.panel->agentApplyTrackPatches({gridPatch, hidePatch}, &changed, &code, &field),
           qPrintable(code));
  QCOMPARE(changed.size(), 2);
  QVERIFY(changed.at(0).width.has_value() && !changed.at(0).visible.has_value());
  QVERIFY(!changed.at(1).width.has_value() && changed.at(1).visible.has_value());
  QCOMPARE(first->width(), 222.0);
  QCOMPARE(first->showGrid(), false);
  QCOMPARE(first->gridDensity(), 1);
  QCOMPARE(second->isVisible(), false);
  QCOMPARE(liveArraysHash(*fixture.panel), arrays); // 样值数组不动
  QStringList owned = fixture.panel->agentOwnedFields(first.get());
  QVERIFY(owned.contains(QStringLiteral("width")));
  QVERIFY(owned.contains(QStringLiteral("grid")));
  QVERIFY(!owned.contains(QStringLiteral("visible")));
  const quint64 revision = fixture.panel->agentDisplayRevision();

  // 用户手改同一道的宽度：只移交 width，网格覆盖仍在。
  fixture.userSetWidth(first, 300.0);
  owned = fixture.panel->agentOwnedFields(first.get());
  QVERIFY(!owned.contains(QStringLiteral("width")));
  QVERIFY(owned.contains(QStringLiteral("grid")));
  QCOMPARE(first->width(), 300.0);
  QCOMPARE(fixture.panel->agentOverrideCount(), 2); // grid + 另一道 visible
  QVERIFY(fixture.panel->agentDisplayRevision() != revision);

  // 用户从隐藏道条恢复第二道：visible 覆盖移交。
  fixture.userSetVisible(second, true);
  QCOMPARE(fixture.panel->agentOverrideCount(), 1);
  QVERIFY(fixture.panel->agentOwnedFields(second.get()).isEmpty());
}

// ---- W6：持久基底投影 --------------------------------------------------------

void TestK2WellDisplayPanel::sessionAndDestructorSavesHoldBaseNotOverrides()
{
  Fixture fixture;
  QVERIFY(fixture.load());
  const QList<std::shared_ptr<CurveTrack>> tracks = curveTracks(*fixture.panel);
  const std::shared_ptr<CurveTrack> first = tracks.at(0);
  const std::shared_ptr<CurveTrack> third = tracks.at(2);
  // 用户先手改宽度并落盘：这是用户基底。
  fixture.userSetWidth(first, 150.0);
  {
    const TrackSpec spec = specOfCurve(fixture.sessionSpecs(), QStringLiteral("GR"));
    QVERIFY(!spec.isNull());
    QCOMPARE(spec.width, 150.0);
    QCOMPARE(WellCompositeStore::loadWidthSet(fixture.project, fixture.well)
                 .value(spec.title)
                 .toDouble(),
             150.0);
  }
  QVector<AgentTrackPatch> changed;
  QString code, field;
  AgentTrackPatchApply agentFirst;
  agentFirst.track = first.get();
  agentFirst.patch.width = 222.0;
  QVERIFY(fixture.panel->agentApplyTrackPatches({agentFirst}, &changed, &code, &field));
  QCOMPARE(first->width(), 222.0);
  QCOMPARE(fixture.panel->agentOverrideCount(), 1);

  // 用户改另一道宽度触发会话记忆落盘：GR 道写出的仍是用户基底 150。
  fixture.userSetWidth(third, 190.0);
  {
    const QList<TrackSpec> specs = fixture.sessionSpecs();
    // 深度标尺道 + 三条曲线道全部入会话，宽度是用户基底（不含助手的 222）。
    QVERIFY2(specs.size() == persistedTrackCount(*fixture.panel), qPrintable(describe(specs)));
    QCOMPARE(specs.size(), 4);
    QCOMPARE(specOfCurve(specs, QStringLiteral("GR")).width, 150.0);
    QCOMPARE(specOfCurve(specs, QStringLiteral("NPHI")).width, 190.0);
    // 宽度集按标题键控（既有口径）：同标题的曲线道共用一条，落的是用户基底
    //（最后写入的 NPHI 190），不含助手的 222。
    const QVariantMap widths = WellCompositeStore::loadWidthSet(fixture.project, fixture.well);
    QCOMPARE(widths.value(specOfCurve(specs, QStringLiteral("NPHI")).title).toDouble(), 190.0);
    QVERIFY(!widths.values().contains(222.0));
  }
  // Agent 再改 NPHI 道宽度且之后没有任何用户动作：析构保存同样只写基底。
  AgentTrackPatchApply agentThird;
  agentThird.track = third.get();
  agentThird.patch.width = 260.0;
  QVERIFY(fixture.panel->agentApplyTrackPatches({agentThird}, &changed, &code, &field));
  QCOMPARE(fixture.panel->agentOverrideCount(), 2);
  const QString project = fixture.project;
  const QString well = fixture.well;
  const int expectedTracks = persistedTrackCount(*fixture.panel);
  fixture.panel.reset();
  const QList<TrackSpec> specs = WellCompositeStore::loadSessionTracks(project, well);
  QVERIFY2(specs.size() == expectedTracks, qPrintable(describe(specs)));
  QVERIFY2(specOfCurve(specs, QStringLiteral("GR")).width == 150.0, qPrintable(describe(specs)));
  QVERIFY2(specOfCurve(specs, QStringLiteral("NPHI")).width == 190.0, qPrintable(describe(specs)));
}

void TestK2WellDisplayPanel::curveDisplayNeverReachesSession()
{
  Fixture fixture;
  QVERIFY(fixture.load());
  const std::shared_ptr<CurveTrack> track = curveTracks(*fixture.panel).at(0);
  const CurveData base = curveNamed(*track, QStringLiteral("GR"));
  const QByteArray arrays = liveArraysHash(*fixture.panel);
  AgentCurveDisplayPatch patch;
  patch.scaleMin = 10.0;
  patch.scaleMax = 20.0;
  patch.logarithmic = true;
  patch.color = QColor(QStringLiteral("#FF0000"));
  patch.lineStyle = Qt::DashLine;
  patch.lineWidth = 2.5f;
  QStringList changed;
  QString code;
  QVERIFY2(fixture.panel->agentApplyCurveDisplay(track.get(), 0, patch, &changed, &code),
           qPrintable(code));
  QCOMPARE(changed, QStringList({QStringLiteral("scale_min"), QStringLiteral("scale_max"),
                                 QStringLiteral("logarithmic"), QStringLiteral("color"),
                                 QStringLiteral("line_style"), QStringLiteral("line_width")}));
  const CurveData effective = curveNamed(*track, QStringLiteral("GR"));
  QCOMPARE(effective.minScale, 10.0f);
  QCOMPARE(effective.maxScale, 20.0f);
  QVERIFY(effective.isLogarithmic);
  QCOMPARE(effective.color, QColor(QStringLiteral("#FF0000")));
  QCOMPARE(effective.penStyle, Qt::DashLine);
  QCOMPARE(effective.penWidth, 2.5f);
  QCOMPARE(liveArraysHash(*fixture.panel), arrays); // 样值逐点不变
  QCOMPARE(fixture.panel->agentOwnedFields(track.get(), 0),
           QStringList({QStringLiteral("scale_min"), QStringLiteral("scale_max"),
                        QStringLiteral("logarithmic"), QStringLiteral("color"),
                        QStringLiteral("line_style"), QStringLiteral("line_width")}));

  // 用户改另一道的显隐触发会话记忆：GR 的曲线覆盖层仍是用户基底。
  fixture.userSetVisible(curveTracks(*fixture.panel).at(2), false);
  const QVariantMap override = specOfCurve(fixture.sessionSpecs(), QStringLiteral("GR"))
                                    .curveOverrides()
                                    .value(QStringLiteral("GR"))
                                    .toMap();
  QCOMPARE(override.value(QStringLiteral("min")).toFloat(), base.minScale);
  QCOMPARE(override.value(QStringLiteral("max")).toFloat(), base.maxScale);
  QCOMPARE(override.value(QStringLiteral("log")).toBool(), base.isLogarithmic);
  QCOMPARE(override.value(QStringLiteral("color")).toString(), base.color.name());
}

// ---- W8：道配置对话框与覆盖层的接管规则 --------------------------------------

void TestK2WellDisplayPanel::configDialogTakesOverOnlyEditedFields()
{
  Fixture fixture;
  const QString source = fixture.tmp.filePath(QStringLiteral("k2-source.wcd"));
  {
    QFile file(source);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("k2");
  }
  QVERIFY(fixture.load(source));
  const QString sidecar = QFileInfo(source).dir().filePath(QStringLiteral("k2-source.wc.json"));
  QVERIFY(!QFileInfo::exists(sidecar));
  const std::shared_ptr<CurveTrack> track = curveTracks(*fixture.panel).at(0);
  const CurveData base = curveNamed(*track, QStringLiteral("GR"));
  AgentCurveDisplayPatch patch;
  patch.scaleMin = 10.0;
  patch.scaleMax = 20.0;
  patch.color = QColor(QStringLiteral("#FF0000"));
  patch.lineStyle = Qt::DashLine;
  patch.lineWidth = 2.5f;
  QStringList changed;
  QString code;
  QVERIFY(fixture.panel->agentApplyCurveDisplay(track.get(), 0, patch, &changed, &code));
  const int index = trackIndex(*fixture.panel, track.get());

  // 第一轮：打开道配置对话框直接确定（用户没改任何字段）——仍归 Agent 所有的键
  // 不落 sidecar；曲线重注入把线型/线宽重置为池值后立即补回。
  {
    ModalDriver driver;
    QMetaObject::invokeMethod(fixture.panel.get(), "onTrackConfigRequested", Qt::DirectConnection,
                              Q_ARG(int, index));
    QCOMPARE(driver.closed, 1);
  }
  CurveData effective = curveNamed(*track, QStringLiteral("GR"));
  QCOMPARE(effective.penStyle, Qt::DashLine);
  QCOMPARE(effective.penWidth, 2.5f);
  QCOMPARE(fixture.panel->agentOwnedFields(track.get(), 0),
           QStringList({QStringLiteral("scale_min"), QStringLiteral("scale_max"),
                        QStringLiteral("color"), QStringLiteral("line_style"),
                        QStringLiteral("line_width")}));
  QVariantMap stored = sidecarJson(sidecar).value(QStringLiteral("curveOverrides")).toObject()
                           .value(QStringLiteral("GR")).toObject().toVariantMap();
  QVERIFY(!stored.contains(QStringLiteral("min")));
  QVERIFY(!stored.contains(QStringLiteral("max")));
  QVERIFY(!stored.contains(QStringLiteral("color")));

  // 第二轮：用户在对话框里把下限改成 15——下限移交用户并落 sidecar；上限与
  // 颜色/线型/线宽仍归 Agent，不落盘。
  {
    ModalDriver driver;
    driver.onModal = [](QWidget *modal) {
      auto *table = modal->findChild<QTableWidget *>();
      if (!table)
        return;
      for (int row = 0; row < table->rowCount(); ++row) {
        const auto *name = table->item(row, 1);
        if (!name || name->text() != QStringLiteral("GR"))
          continue;
        if (auto *minSpin = qobject_cast<QDoubleSpinBox *>(table->cellWidget(row, 2)))
          minSpin->setValue(15.0);
      }
    };
    QMetaObject::invokeMethod(fixture.panel.get(), "onTrackConfigRequested", Qt::DirectConnection,
                              Q_ARG(int, index));
    QCOMPARE(driver.closed, 1);
  }
  effective = curveNamed(*track, QStringLiteral("GR"));
  QCOMPARE(effective.minScale, 15.0f);
  QCOMPARE(effective.maxScale, 20.0f);
  QCOMPARE(effective.penStyle, Qt::DashLine);
  QCOMPARE(effective.penWidth, 2.5f);
  // 只改了下限：下限移交用户，上限仍归助手（补回 20，不跳回池值 100）。
  QCOMPARE(fixture.panel->agentOwnedFields(track.get(), 0),
           QStringList({QStringLiteral("scale_max"), QStringLiteral("color"),
                        QStringLiteral("line_style"), QStringLiteral("line_width")}));
  stored = sidecarJson(sidecar).value(QStringLiteral("curveOverrides")).toObject()
               .value(QStringLiteral("GR")).toObject().toVariantMap();
  QCOMPARE(stored.value(QStringLiteral("min")).toFloat(), 15.0f);
  QVERIFY(!stored.contains(QStringLiteral("max"))); // 助手的上限不落 sidecar
  QVERIFY(!stored.contains(QStringLiteral("color")));
  // 会话道配置：量程是用户值，颜色仍是用户基底。
  const QVariantMap session = specOfCurve(fixture.sessionSpecs(), QStringLiteral("GR"))
                                  .curveOverrides()
                                  .value(QStringLiteral("GR"))
                                  .toMap();
  QCOMPARE(session.value(QStringLiteral("min")).toFloat(), 15.0f);
  QCOMPARE(session.value(QStringLiteral("max")).toFloat(), base.maxScale);
  QCOMPARE(session.value(QStringLiteral("color")).toString(), base.color.name());
}

// ---- 清除与测深视窗 ----------------------------------------------------------

void TestK2WellDisplayPanel::clearRestoresOwnedFieldsAndKeepsUserTakeover()
{
  Fixture fixture;
  QVERIFY(fixture.load());
  const QList<std::shared_ptr<CurveTrack>> tracks = curveTracks(*fixture.panel);
  const std::shared_ptr<CurveTrack> first = tracks.at(0);
  const std::shared_ptr<CurveTrack> second = tracks.at(1);
  const qreal secondBase = second->width();
  const double baseTop = fixture.panel->canvas()->visibleTopDepth();
  AgentTrackPatchApply a;
  a.track = first.get();
  a.patch.width = 222.0;
  a.patch.order = 2;
  AgentTrackPatchApply b;
  b.track = second.get();
  b.patch.visible = false;
  b.patch.width = 240.0;
  b.patch.order = 1;
  QVector<AgentTrackPatch> changed;
  QString code, field;
  QVERIFY(fixture.panel->agentApplyTrackPatches({a, b}, &changed, &code, &field));
  QVERIFY(changed.at(0).order.has_value() && changed.at(1).order.has_value());
  // 有限顺序：两条目标道互换槽位，深度标尺道等其余轨道不动。
  QVERIFY(trackIndex(*fixture.panel, second.get()) < trackIndex(*fixture.panel, first.get()));
  QCOMPARE(fixture.panel->canvas()->tracks().at(0)->type(), TrackType::DepthScale);
  AgentDepthViewRequest depth;
  depth.top = 120.0;
  depth.bottom = 160.0;
  AgentDepthView actual;
  QVERIFY(fixture.panel->agentApplyDepthView(depth, &actual, &code));
  QVERIFY(!actual.clamped);
  QVERIFY(fixture.panel->agentOwnsDepthView());
  QCOMPARE(fixture.panel->agentOverrideCount(), 5); // width / order / visible+width / depth

  // 用户手改第一道宽度：width 移交，其余仍归 Agent。
  fixture.userSetWidth(first, 300.0);
  QCOMPARE(fixture.panel->agentOverrideCount(), 4);
  AgentClearReport report;
  fixture.panel->agentClearOverrides(&report);
  QCOMPARE(report.takenOver, 1);
  QVERIFY(report.order && report.depthView);
  QCOMPARE(report.trackFields.size(), 2); // visible + width（第二道）
  QCOMPARE(first->width(), 300.0);        // 用户值保留
  QCOMPARE(second->width(), secondBase);  // Agent 值撤除
  QVERIFY(second->isVisible());
  QVERIFY(std::abs(fixture.panel->canvas()->visibleTopDepth() - baseTop) < 1e-6);
  QVERIFY(!fixture.panel->agentOwnsDepthView());
  QCOMPARE(fixture.panel->agentOverrideCount(), 0);
  // 基底顺序恢复：第一道回到第二道之前。
  QVERIFY(trackIndex(*fixture.panel, first.get()) < trackIndex(*fixture.panel, second.get()));
  // 没有覆盖时再清：不写回任何旧值。
  fixture.panel->agentClearOverrides(&report);
  QCOMPARE(first->width(), 300.0);
  QVERIFY(report.trackFields.isEmpty() && !report.order && !report.depthView);
  QCOMPARE(report.takenOver, 0);
}

void TestK2WellDisplayPanel::depthViewClampUnitsAndUserNavigationTakeover()
{
  Fixture fixture;
  QVERIFY(fixture.load());
  WellCompositeCanvas *canvas = fixture.panel->canvas();
  const double baseTop = canvas->visibleTopDepth();
  const double baseBottom = canvas->visibleBottomDepth();
  QString code;
  AgentDepthView actual;
  AgentDepthViewRequest window;
  window.top = 120.0;
  window.bottom = 160.0;
  QVERIFY2(fixture.panel->agentApplyDepthView(window, &actual, &code), qPrintable(code));
  QVERIFY(actual.viewportReady);
  QVERIFY(!actual.clamped);
  QVERIFY(std::abs(canvas->visibleTopDepth() - 120.0) < 1e-6);
  QVERIFY(std::abs(canvas->visibleBottomDepth() - 160.0) < 1e-6);
  QVERIFY(!fixture.panel->depthUnitFeet());

  // 夹取是公开约定：超出数据范围 / 小于原生最小显示段，回执如实报告。
  window.top = 50.0;
  window.bottom = 160.0;
  QVERIFY(fixture.panel->agentApplyDepthView(window, &actual, &code));
  QVERIFY(actual.clamped);
  QCOMPARE(actual.clampReason, QStringLiteral("outside_data_range"));
  QVERIFY(std::abs(canvas->visibleTopDepth() - 100.0) < 1e-6);
  window.top = 150.0;
  window.bottom = 150.005;
  QVERIFY(fixture.panel->agentApplyDepthView(window, &actual, &code));
  QVERIFY(actual.clamped);
  QCOMPARE(actual.clampReason, QStringLiteral("min_visible_span"));
  QVERIFY(std::abs((canvas->visibleBottomDepth() - canvas->visibleTopDepth()) -
                   canvas->minVisibleSpan()) < 1e-6);

  // display_unit 只切换标签；清除时随视窗一起回到用户基底。
  window.top = 120.0;
  window.bottom = 160.0;
  window.displayFeet = true;
  QVERIFY(fixture.panel->agentApplyDepthView(window, &actual, &code));
  QVERIFY(actual.feet);
  QVERIFY(fixture.panel->depthUnitFeet());
  QVERIFY(std::abs(canvas->visibleTopDepth() - 120.0) < 1e-6); // 内部 MD 米不变
  AgentClearReport report;
  fixture.panel->agentClearOverrides(&report);
  QVERIFY(report.depthView);
  QVERIFY(!fixture.panel->depthUnitFeet());
  QVERIFY(std::abs(canvas->visibleTopDepth() - baseTop) < 1e-6);
  QVERIFY(std::abs(canvas->visibleBottomDepth() - baseBottom) < 1e-6);

  // 用户随后滚动/缩放：视窗覆盖移交用户，清除不把用户送回旧深度。
  window.displayFeet.reset();
  QVERIFY(fixture.panel->agentApplyDepthView(window, &actual, &code));
  emit canvas->userViewportNavigated();
  QVERIFY(!fixture.panel->agentOwnsDepthView());
  const double userTop = canvas->visibleTopDepth();
  const double userBottom = canvas->visibleBottomDepth();
  fixture.panel->agentClearOverrides(&report);
  QVERIFY(!report.depthView);
  QCOMPARE(canvas->visibleTopDepth(), userTop);
  QCOMPARE(canvas->visibleBottomDepth(), userBottom);

  // 无真实 MD 曲线（只有分层）时拒绝：不利用 0–1000 兜底。
  WellCompositePanel empty;
  fixture.prepare(empty);
  empty.setProjectName(fixture.project + QStringLiteral("-empty"));
  FormationInterval formation;
  formation.name = QStringLiteral("F1");
  formation.topDepth = 0.0f;
  formation.bottomDepth = 1000.0f;
  QVERIFY(empty.loadLasCurves(fixture.well + QStringLiteral("-empty"), {}, {formation}));
  QVERIFY(empty.agentAssembled());
  QVERIFY(!empty.agentMdCoverage().ok);
  QCOMPARE(empty.agentMdCoverage().reason, QStringLiteral("no_md_curves"));
  QVERIFY(!empty.agentApplyDepthView(window, &actual, &code));
  QCOMPARE(code, QStringLiteral("md_axis_unavailable"));
  WellCompositeStore::clearSessionTracks(fixture.project + QStringLiteral("-empty"),
                                         fixture.well + QStringLiteral("-empty"));
}

// ---- 原子拒绝与失效 ----------------------------------------------------------

void TestK2WellDisplayPanel::rejectsProtectedTargetsAndInvalidValuesAtomically()
{
  Fixture fixture;
  QVERIFY(fixture.load());
  const auto tracks = fixture.panel->canvas()->tracks();
  std::shared_ptr<WellTrack> depthScale;
  for (const auto &track : tracks)
    if (track->type() == TrackType::DepthScale)
      depthScale = track;
  QVERIFY(depthScale);
  QString reason;
  // 深度标尺道不可配置（保留深度标尺、解释/预测与 document-bound 道）。
  QVERIFY(!fixture.panel->agentTrackConfigurable(depthScale.get(), &reason));
  QCOMPARE(reason, QStringLiteral("not_curve_track"));
  QVERIFY(!fixture.panel->agentTrackConfigurable(nullptr, &reason));
  QCOMPARE(reason, QStringLiteral("unknown_track_ref"));
  const QList<std::shared_ptr<CurveTrack>> curves = curveTracks(*fixture.panel);
  const std::shared_ptr<CurveTrack> first = curves.at(0);
  const std::shared_ptr<CurveTrack> second = curves.at(1);
  const qreal baseWidth = first->width();
  const qreal baseSecond = second->width();
  QVector<AgentTrackPatch> changed;
  QString code, field;
  // 后一项落在受保护目标上：整体拒绝，零显示变更。
  AgentTrackPatchApply good;
  good.track = first.get();
  good.patch.width = 205.0;
  AgentTrackPatchApply protectedTarget;
  protectedTarget.track = depthScale.get();
  protectedTarget.patch.width = 210.0;
  QVERIFY(!fixture.panel->agentApplyTrackPatches({good, protectedTarget}, &changed, &code, &field));
  QCOMPARE(code, QStringLiteral("not_curve_track"));
  QCOMPARE(first->width(), baseWidth);
  QCOMPARE(fixture.panel->agentOverrideCount(), 0);
  // 重复引用 / 非法取值 / 无显示字段。
  QVERIFY(!fixture.panel->agentApplyTrackPatches({good, good}, &changed, &code, &field));
  QCOMPARE(code, QStringLiteral("duplicate_track_ref"));
  AgentTrackPatchApply nan;
  nan.track = second.get();
  nan.patch.width = std::numeric_limits<double>::quiet_NaN();
  QVERIFY(!fixture.panel->agentApplyTrackPatches({good, nan}, &changed, &code, &field));
  QCOMPARE(code, QStringLiteral("argument_out_of_range"));
  AgentTrackPatchApply empty;
  empty.track = second.get();
  QVERIFY(!fixture.panel->agentApplyTrackPatches({good, empty}, &changed, &code, &field));
  QCOMPARE(code, QStringLiteral("no_display_field"));
  QCOMPARE(second->width(), baseSecond);
  QCOMPARE(fixture.panel->agentOverrideCount(), 0);
  // 曲线级：量程关系、对数正下限、未知曲线、受保护目标。
  const CurveData gr = curveNamed(*first, QStringLiteral("GR"));
  AgentCurveDisplayPatch invalidRange;
  invalidRange.scaleMin = 30.0;
  invalidRange.scaleMax = 20.0;
  QStringList curveChanged;
  QVERIFY(!fixture.panel->agentApplyCurveDisplay(first.get(), 0, invalidRange, &curveChanged, &code));
  QCOMPARE(code, QStringLiteral("invalid_scale_range"));
  AgentCurveDisplayPatch logZero;
  logZero.logarithmic = true;
  logZero.scaleMin = 0.0;
  QVERIFY(!fixture.panel->agentApplyCurveDisplay(first.get(), 0, logZero, &curveChanged, &code));
  QCOMPARE(code, QStringLiteral("invalid_log_range"));
  QVERIFY(!fixture.panel->agentApplyCurveDisplay(first.get(), 9, invalidRange, &curveChanged, &code));
  QCOMPARE(code, QStringLiteral("unknown_curve_ref"));
  QVERIFY(!fixture.panel->agentApplyCurveDisplay(depthScale.get(), 0, invalidRange, &curveChanged,
                                                 &code));
  QCOMPARE(code, QStringLiteral("not_curve_track"));
  QCOMPARE(curveNamed(*first, QStringLiteral("GR")).minScale, gr.minScale);
  QCOMPARE(curveNamed(*first, QStringLiteral("GR")).maxScale, gr.maxScale);
  QCOMPARE(fixture.panel->agentOverrideCount(), 0);
  // 合法：只给一半量程时另一半取当前值。
  AgentCurveDisplayPatch half;
  half.scaleMin = 5.0;
  QVERIFY(fixture.panel->agentApplyCurveDisplay(first.get(), 0, half, &curveChanged, &code));
  QCOMPARE(curveNamed(*first, QStringLiteral("GR")).minScale, 5.0f);
  QCOMPARE(curveNamed(*first, QStringLiteral("GR")).maxScale, gr.maxScale);
  QCOMPARE(curveChanged, QStringList({QStringLiteral("scale_min")}));
}

void TestK2WellDisplayPanel::reloadDropsOverrides()
{
  Fixture fixture;
  QVERIFY(fixture.load());
  const std::shared_ptr<CurveTrack> track = curveTracks(*fixture.panel).at(0);
  const qreal baseWidth = track->width();
  QVector<AgentTrackPatch> changed;
  QString code, field;
  AgentTrackPatchApply width;
  width.track = track.get();
  width.patch.width = 222.0;
  QVERIFY(fixture.panel->agentApplyTrackPatches({width}, &changed, &code, &field));
  AgentCurveDisplayPatch curve;
  curve.color = QColor(QStringLiteral("#00FF00"));
  QStringList curveChanged;
  QVERIFY(fixture.panel->agentApplyCurveDisplay(track.get(), 0, curve, &curveChanged, &code));
  QCOMPARE(fixture.panel->agentOverrideCount(), 2);
  const quint64 revision = fixture.panel->agentDisplayRevision();

  // 源刷新/换井重装：旧曲线池与道对象作废，覆盖不复活。
  QVERIFY(fixture.panel->loadLasCurves(fixture.well, fixture.curves, {}));
  QCOMPARE(fixture.panel->agentOverrideCount(), 0);
  QCOMPARE(trackIndex(*fixture.panel, track.get()), -1);
  QVERIFY(fixture.panel->agentDisplayRevision() != revision);
  const CurveData reloaded = curveNamed(*curveTracks(*fixture.panel).at(0), QStringLiteral("GR"));
  QCOMPARE(reloaded.color.name(), fixture.curves.at(0).color.name());
  QCOMPARE(curveTracks(*fixture.panel).at(0)->width(), baseWidth);
}

// ---- W3/W6：只读 sidecar 策略 ------------------------------------------------

void TestK2WellDisplayPanel::readOnlySidecarPolicyReportsWithoutRepair()
{
  Fixture fixture;
  QDir().mkpath(fixture.tmp.filePath(QStringLiteral("sc")));
  const QString source = fixture.tmp.filePath(QStringLiteral("sc/k2-ro.wcd"));
  const QString sidecar = fixture.tmp.filePath(QStringLiteral("sc/k2-ro.wc.json"));
  const QString backup = sidecar + QStringLiteral(".corrupt");
  {
    QFile file(source);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("k2");
    QFile broken(sidecar);
    QVERIFY(broken.open(QIODevice::WriteOnly));
    broken.write("{ not json");
  }
  const QByteArray original = fileBytes(sidecar);

  // 助手只读打开的面板：坏 sidecar 只报告——不备份、不覆盖、不修复；随后用户在
  // 本面板的持久化动作如实失败，文件保持原样。
  {
    WellCompositePanel readOnly;
    fixture.prepare(readOnly);
    readOnly.setAgentSidecarPolicy(WellCompositePanel::AgentSidecarPolicy::ReadOnlyReport);
    WarningSpy spy;
    QVERIFY(readOnly.loadWellData(compositeData(fixture.well, fixture.curves), source, false));
    QCOMPARE(spy.count(QStringLiteral("只读打开")), 1); // 原生提示如实报告
    QVERIFY(readOnly.agentAssembled());
    QVERIFY(!QFileInfo::exists(backup));
    QCOMPARE(fileBytes(sidecar), original);
    readOnly.addPinAt(150.0, QStringLiteral("pin"));
    QCOMPARE(spy.count(QStringLiteral("只读打开")), 2); // 持久化被拦：如实提示
    QCOMPARE(fileBytes(sidecar), original);
    QVERIFY(!QFileInfo::exists(backup));
    QCOMPARE(readOnly.pins().size(), 1); // 会话内显示仍生效，只是不持久化
  }

  // 普通用户打开保持既有行为：坏 sidecar 备份为 .corrupt 后如实报告。
  {
    WellCompositePanel normal;
    fixture.prepare(normal);
    WarningSpy spy;
    QVERIFY(normal.loadWellData(compositeData(fixture.well, fixture.curves), source, false));
    QCOMPARE(spy.count(QStringLiteral("无法读取")), 1);
    QVERIFY(QFileInfo::exists(backup));
    QCOMPARE(fileBytes(backup), original);
  }
}

// ---- 审查 B1：对话框控件量化不得把助手临时值变成用户值 ------------------------
//
// 道配置对话框的量程框只有两位小数与 ±999999 的范围，道宽是 24–600 的整数；差量按
// 控件能表示的值来算——原样确定不产生差量，助手的精确值原样保留且不进任何持久面。
void TestK2WellDisplayPanel::untouchedConfigDialogKeepsAgentValuesItsWidgetsCannotRepresent()
{
  Fixture fixture;
  const QString source = fixture.tmp.filePath(QStringLiteral("k2-unrepresentable.wcd"));
  {
    QFile file(source);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("k2");
  }
  QVERIFY(fixture.load(source));
  const QString sidecar = QFileInfo(source).dir().filePath(QStringLiteral("k2-unrepresentable.wc.json"));
  // 用户先做会落盘的修改，得到可逐字节比较的持久基底。
  fixture.panel->addPinAt(150.0, QStringLiteral("pin"));
  QVERIFY(QFileInfo::exists(sidecar));
  fixture.userSetWidth(curveTracks(*fixture.panel).at(2), 190.0);
  const QByteArray sidecarBefore = fileBytes(sidecar);
  const QString sessionBefore = describe(fixture.sessionSpecs());

  const std::shared_ptr<CurveTrack> track = curveTracks(*fixture.panel).at(0);
  const qreal baseWidth = track->width();
  const CurveData base = curveNamed(*track, QStringLiteral("GR"));
  AgentTrackPatchApply width;
  width.track = track.get();
  width.patch.width = 1500.5; // 对话框只能表示 24–600 的整数
  AgentCurveDisplayPatch curve;
  curve.scaleMin = 10.3456789; // 对话框只能表示两位小数
  curve.scaleMax = 150.37;
  QVector<AgentTrackPatch> changed;
  QStringList curveChanged;
  QString code;
  QVERIFY(fixture.panel->agentApplyTrackPatches({width}, &changed, &code, nullptr));
  QVERIFY(fixture.panel->agentApplyCurveDisplay(track.get(), 0, curve, &curveChanged, &code));
  const int index = trackIndex(*fixture.panel, track.get());
  {
    ModalDriver driver;
    QMetaObject::invokeMethod(fixture.panel.get(), "onTrackConfigRequested", Qt::DirectConnection,
                              Q_ARG(int, index));
    QCOMPARE(driver.closed, 1);
  }
  // 显示仍是助手的精确临时值，三个字段仍归助手所有。
  const CurveData effective = curveNamed(*track, QStringLiteral("GR"));
  QCOMPARE(effective.minScale, 10.3456789f);
  QCOMPARE(effective.maxScale, 150.37f);
  QCOMPARE(track->width(), 1500.5);
  QVERIFY(fixture.panel->agentOwnedFields(track.get(), 0).contains(QStringLiteral("scale_min")));
  QVERIFY(fixture.panel->agentOwnedFields(track.get(), 0).contains(QStringLiteral("scale_max")));
  QVERIFY(fixture.panel->agentOwnedFields(track.get(), -1).contains(QStringLiteral("width")));
  // 会话道配置与 sidecar：逐字节不变（助手的值没有变成用户值落盘）。
  QCOMPARE(describe(fixture.sessionSpecs()), sessionBefore);
  const TrackSpec spec = specOfCurve(fixture.sessionSpecs(), QStringLiteral("GR"));
  QCOMPARE(spec.width, baseWidth);
  QCOMPARE(spec.curveOverrides().value(QStringLiteral("GR")).toMap().value(QStringLiteral("min")).toFloat(),
           base.minScale);
  QCOMPARE(spec.curveOverrides().value(QStringLiteral("GR")).toMap().value(QStringLiteral("max")).toFloat(),
           base.maxScale);
  QCOMPARE(fileBytes(sidecar), sidecarBefore);

  // 用户真的改了上限：只有上限落 sidecar，助手的下限仍不落盘。
  {
    ModalDriver driver;
    driver.onModal = [](QWidget *modal) {
      auto *table = modal->findChild<QTableWidget *>();
      if (!table)
        return;
      for (int row = 0; row < table->rowCount(); ++row) {
        const auto *name = table->item(row, 1);
        if (!name || name->text() != QStringLiteral("GR"))
          continue;
        if (auto *maxSpin = qobject_cast<QDoubleSpinBox *>(table->cellWidget(row, 3)))
          maxSpin->setValue(200.0);
      }
    };
    QMetaObject::invokeMethod(fixture.panel.get(), "onTrackConfigRequested", Qt::DirectConnection,
                              Q_ARG(int, index));
    QCOMPARE(driver.closed, 1);
  }
  const QVariantMap stored = sidecarJson(sidecar).value(QStringLiteral("curveOverrides")).toObject()
                                 .value(QStringLiteral("GR")).toObject().toVariantMap();
  QCOMPARE(stored.value(QStringLiteral("max")).toFloat(), 200.0f);
  QVERIFY(!stored.contains(QStringLiteral("min")));
  QVERIFY(!stored.contains(QStringLiteral("color")));
}

// ---- 审查 S4：结构性变化（增删道）不等于用户重排 ---------------------------------
void TestK2WellDisplayPanel::structuralTrackChangeKeepsAgentOrderOutOfPersistence()
{
  Fixture fixture;
  QVERIFY(fixture.load());
  QList<std::shared_ptr<CurveTrack>> tracks = curveTracks(*fixture.panel);
  const std::shared_ptr<CurveTrack> first = tracks.at(0);
  const std::shared_ptr<CurveTrack> second = tracks.at(1);
  const std::shared_ptr<CurveTrack> third = tracks.at(2);
  const auto orderOf = [&] {
    // 会话道配置里曲线道的先后（按首条曲线名）。
    QStringList names;
    for (const TrackSpec &spec : fixture.sessionSpecs())
      if (!spec.curveNames().isEmpty())
        names << spec.curveNames().first();
    return names;
  };
  const auto expectOrder = [&](std::initializer_list<const char *> names) {
    QStringList expected;
    for (const char *name : names)
      expected << QString::fromLatin1(name);
    QCOMPARE(orderOf(), expected);
  };
  AgentTrackPatchApply a;
  a.track = first.get();
  a.patch.order = 2;
  AgentTrackPatchApply b;
  b.track = second.get();
  b.patch.order = 1;
  QVector<AgentTrackPatch> changed;
  QString code, field;
  QVERIFY(fixture.panel->agentApplyTrackPatches({a, b}, &changed, &code, &field));
  QVERIFY(trackIndex(*fixture.panel, second.get()) < trackIndex(*fixture.panel, first.get()));
  fixture.userSetWidth(third, 175.0); // 触发会话记忆落盘
  expectOrder({"GR", "RHOB", "NPHI"}); // 基底顺序：助手的互换没有进会话

  // 用户复制一道（新道进入序列）：助手的排序仍归助手，会话里仍是基底顺序。
  const int thirdIndex = trackIndex(*fixture.panel, third.get());
  QMetaObject::invokeMethod(fixture.panel.get(), "onTrackDuplicateRequested", Qt::DirectConnection,
                            Q_ARG(int, thirdIndex));
  tracks = curveTracks(*fixture.panel);
  QCOMPARE(tracks.size(), 4);
  QVERIFY(trackIndex(*fixture.panel, second.get()) < trackIndex(*fixture.panel, first.get()));
  fixture.userSetWidth(tracks.at(3), 165.0);
  expectOrder({"GR", "RHOB", "NPHI", "NPHI"});
  QVERIFY(fixture.panel->agentOverrideCount() >= 1); // 排序覆盖仍在

  // 用户把一条道拖到助手排过的两条道之间：相对顺序变了 = 用户重排，整体移交。
  const auto canvasTracks = fixture.panel->canvas()->tracks();
  QList<std::shared_ptr<WellTrack>> reordered;
  for (const auto &track : canvasTracks) {
    if (track == third)
      continue;
    reordered << track;
    if (track == second)
      reordered << third;
  }
  fixture.panel->canvas()->setTracks(reordered);
  emit fixture.panel->canvas()->trackOrderChanged(); // 用户重排的原生信号
  QCOMPARE(fixture.panel->agentOverrideCount(), 0);
  expectOrder({"RHOB", "NPHI", "GR", "NPHI"}); // 用户重排后的当前顺序
}

// ---- 审查 S5：量程须能在原生 float 曲线上成立 -----------------------------------
void TestK2WellDisplayPanel::scaleLimitsMustHoldOnTheNativeFloatCurve()
{
  Fixture fixture;
  QVERIFY(fixture.load());
  const std::shared_ptr<CurveTrack> track = curveTracks(*fixture.panel).at(0);
  const CurveData base = curveNamed(*track, QStringLiteral("GR"));
  QStringList changed;
  QString code;
  AgentCurveDisplayPatch underflow; // 非零值落成 float 后下溢为 0：对数轴不成立
  underflow.logarithmic = true;
  underflow.scaleMin = 1e-50;
  underflow.scaleMax = 100.0;
  QVERIFY(!fixture.panel->agentApplyCurveDisplay(track.get(), 0, underflow, &changed, &code));
  QCOMPARE(code, QStringLiteral("argument_out_of_range"));
  AgentCurveDisplayPatch overflow; // 超出 float 范围
  overflow.scaleMax = 1e300;
  QVERIFY(!fixture.panel->agentApplyCurveDisplay(track.get(), 0, overflow, &changed, &code));
  QCOMPARE(code, QStringLiteral("argument_out_of_range"));
  const CurveData live = curveNamed(*track, QStringLiteral("GR"));
  QCOMPARE(live.minScale, base.minScale);
  QCOMPARE(live.maxScale, base.maxScale);
  QCOMPARE(fixture.panel->agentOverrideCount(), 0);
}

int main(int argc, char *argv[])
{
  if (!QgisRuntime::initialize()) {
    qFatal("QgisRuntime::initialize failed");
    return 1;
  }
  TestK2WellDisplayPanel test;
  const int rc = QTest::qExec(&test, argc, argv);
  QgisRuntime::shutdown();
  return rc;
}

#include "tst_k2_well_display_panel.moc"
