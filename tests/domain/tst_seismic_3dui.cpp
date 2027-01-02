// 层：测试壳
// P5 Phase 3 三维测试（D3.1–D3.12）：colormap 预设/自定义/重着色、体渲染
// 堆叠层、切片透明度、切片面拖动联动、井位/多体轮廓、相机书签、
// GL 回退件、fps/惯性开关、内存提示路径不崩。
#include <QtTest>
#include <QApplication>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QPainter>
#include <QSlider>
#include <QThread>
#include <QtEndian>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions_3_3_Core>
#include <QSignalSpy>
#include <QSettings>
#include <QTemporaryDir>
#include <QComboBox>
#include <QHBoxLayout>
#include "../../src/ui/datapreview/timeslicereadcontrols.h"

#include <cmath>
#include <cstring>
#include <functional>
#include <limits>

#include "../../src/domain/seismic/sgyvolume.h"
#include "../../src/services/paleotaskservice.h"
#include "../../src/services/seismictaskservice.h"
#include "../../src/domain/fspathutils.h"
#include "Engine/QuickOpen.h"
#include "Data/Sgy/SgyIndexCache.h"
#include "../../src/ui/seismic3d/seismic3dcolormap.h"
#include "../../src/ui/seismic3d/seismic3dfallback.h"
#include "../../src/ui/seismic3d/seismiccameracontroller.h"
#include "../../src/ui/seismic3d/seismicslicerenderer.h"
#include "../../src/ui/seismic3d/volumeframerenderer.h"
#include "../../src/ui/seismic3d/seismic3dviewpanel.h"

using namespace seismic;

namespace {

// wave/deepen-perf A2：按标题前缀统计任务数（拖动链路请求数对照的量尺）。
int countTasksByTitle(const PaleoTaskService &svc, const QString &prefix)
{
  int n = 0;
  for (const PaleoTask *t : svc.tasks())
    if (t->title().startsWith(prefix))
      ++n;
  return n;
}

// 事件循环等待（面板任务异步收尾）。
bool waitForQuiet(std::function<bool()> done, int timeoutMs = 8000)
{
  QElapsedTimer clock;
  clock.start();
  while (!done())
  {
    if (clock.elapsed() > timeoutMs)
      return false;
    QApplication::processEvents(QEventLoop::AllEvents, 20);
    QThread::msleep(5);
  }
  return true;
}

} // namespace

namespace {

SgySliceImage makeSlice(int w, int h)
{
  SgySliceImage img;
  img.width = w;
  img.height = h;
  img.valueMin = -1.0f;
  img.valueMax = 1.0f;
  img.values.assign(std::size_t(w) * h, 0.0f);
  img.rgba.assign(std::size_t(w) * h * 4, 255);
  for (std::size_t i = 0; i < img.values.size(); ++i)
    img.values[i] = std::sin(float(i) * 0.13f);
  return img;
}

// 合成 SEG-Y（标准 INLINE@189/CROSSLINE@193）
bool writeTestSegy(const QString &filePath, int inlines, int xlines, int ns)
{
  QFile file(filePath);
  if (!file.open(QIODevice::WriteOnly))
    return false;
  file.write(QByteArray(3200, ' '));
  QByteArray binHdr(400, 0);
  const auto put16 = [&](QByteArray &buf, int at, qint16 v) {
    buf[at] = char(quint8(v >> 8));
    buf[at + 1] = char(quint8(v));
  };
  const auto put32 = [&](QByteArray &buf, int at, qint32 v) {
    buf[at] = char(quint8(v >> 24));
    buf[at + 1] = char(quint8(v >> 16));
    buf[at + 2] = char(quint8(v >> 8));
    buf[at + 3] = char(quint8(v));
  };
  put16(binHdr, 12, qint16(xlines));
  put16(binHdr, 16, 2000);
  put16(binHdr, 20, qint16(ns));
  put16(binHdr, 24, 5);
  file.write(binHdr);
  for (int i = 0; i < inlines; ++i)
    for (int j = 0; j < xlines; ++j)
    {
      QByteArray trHdr(240, 0);
      put32(trHdr, 0, i * xlines + j + 1);
      put32(trHdr, 188, 1000 + i);
      put32(trHdr, 192, 2000 + j);
      put16(trHdr, 114, qint16(ns));
      file.write(trHdr);
      QByteArray samples(ns * 4, 0);
      for (int k = 0; k < ns; ++k)
      {
        const float val = float((i + 1) * 100 + j) + k * 0.25f;
        quint32 bits;
        std::memcpy(&bits, &val, 4);
        bits = qToBigEndian(bits);
        std::memcpy(samples.data() + k * 4, &bits, 4);
      }
      file.write(samples);
    }
  file.close();
  return QFileInfo(filePath).size() > 3600;
}

} // namespace

class TestSeismic3DUi : public QObject
{
  Q_OBJECT
  QTemporaryDir m_settingsDir; // initTestCase 前构造：settings 沙箱路径

private slots:
  void timeSliceWorkerControlPersistsSupportedChoices() {
    QTemporaryDir temp;QSettings settings(temp.filePath("preferences.ini"),QSettings::IniFormat);
    QWidget first;QHBoxLayout layout(&first);
    const auto controls=paleo::ui::makeTimeSliceReadControls(&first,&layout,&settings);
    QCOMPARE(controls.workers->currentData().toInt(),4);QCOMPARE(controls.workers->count(),3);
    for(int workers:{1,2,4}) {
      controls.workers->setCurrentIndex(controls.workers->findData(workers));
      QCOMPARE(settings.value("seismic/timeSliceWorkers").toInt(),workers);
      QWidget reopened;QHBoxLayout next(&reopened);
      QCOMPARE(paleo::ui::makeTimeSliceReadControls(&reopened,&next,&settings).workers->currentData().toInt(),workers);
    }
    settings.setValue("seismic/timeSliceWorkers",3);
    QWidget invalid;QHBoxLayout fallback(&invalid);
    QCOMPARE(paleo::ui::makeTimeSliceReadControls(&invalid,&fallback,&settings).workers->currentData().toInt(),4);
  }
  void indexedPromotionKeepsCameraAndSelection()
  {
    QTemporaryDir dir;const auto file=dir.filePath("promote.sgy");QVERIFY(writeTestSegy(file,4,8,32));
    auto quick=engine::QuickOpenSegyPreview(paleo::toFsPath(file),4);QVERIFY(quick.ruleVerified&&quick.previewIndex);
    auto coarse=std::make_shared<SgyVolume>();coarse->AdoptIndex(quick.previewIndex);
    auto full=std::make_shared<SgyVolume>();std::string error;QVERIFY2(full->Load(paleo::toFsPath(file),error),error.c_str());
    PaleoTaskService tasks;SeismicTaskService service(&tasks);Seismic3DViewPanel panel;panel.setTaskService(&service);
    panel.setVolume(coarse);panel.setInline(1001);panel.setCrossline(2003);panel.setTimeSample(7);
    auto state=panel.viewport()->camera().state();state.yaw=17;state.pitch=21;state.distance=12;
    panel.viewport()->restoreCamera(state);
    QVERIFY(panel.promoteIndexedVolume(full));QVERIFY(!panel.volume()->IsRuleBased());
    // Promotion must dispatch before the old generation has drained.
    QVERIFY(countTasksByTitle(tasks,QStringLiteral("提取地震切片")) >= 6);
    QCOMPARE(panel.currentInline(),1001);QCOMPARE(panel.currentCrossline(),2003);QCOMPARE(panel.currentTimeSample(),7);
    QCOMPARE(panel.viewport()->camera().state().yaw,17.f);QCOMPARE(panel.viewport()->camera().state().distance,12.f);
    QVERIFY(waitForQuiet([&]{for(auto* task:tasks.tasks())if(task->running())return false;return true;}));
    QCOMPARE(panel.currentInline(),1001);QVERIFY(!panel.volume()->IsRuleBased());
    QVERIFY(!panel.promoteIndexedVolume(coarse));
  }

  void realLargeVolumeOverview()
  {
    const auto path=qEnvironmentVariable("PALEO_SEISMIC_READ_BENCH_PATH");
    if(path.isEmpty())QSKIP("[data] Optional user-supplied external SEG-Y path");
    QElapsedTimer clock;clock.start();auto vol=std::make_shared<SgyVolume>();std::string error;
    const auto index=SgyIndexCache::Load(paleo::toFsPath(path),error);
    QVERIFY2(index,error.c_str());vol->AdoptIndex(index);const auto loadMs=clock.elapsed();
    PaleoTaskService tasks;SeismicTaskService service(&tasks);int completed=0;QStringList errors;
    clock.restart();
    for(auto type:{SgySliceType::Inline,SgySliceType::Xline,SgySliceType::Time}){
      const int index=type==SgySliceType::Inline?vol->FindNearestInlineValue((vol->InlineMin()+vol->InlineMax())/2.):
        type==SgySliceType::Xline?vol->FindNearestXlineValue((vol->XlineMin()+vol->XlineMax())/2.):1500;
      service.startSliceExtraction(vol,type,index,[&,type](bool ok,auto image,const auto &why){
        if(!ok||!image)errors.append(why);else{
          qInfo()<<"real 3D slot"<<int(type)<<image->width<<"x"<<image->height<<"ready_ms"<<clock.elapsed();
          QVERIFY(type==SgySliceType::Time?image->width<=64&&image->height<=48:image->width<=128);
        }++completed;
      },{},true);
    }
    QTRY_COMPARE_WITH_TIMEOUT(completed,3,60000);QVERIFY2(errors.isEmpty(),qPrintable(errors.join('\n')));
    qInfo()<<"real 3D index_ms"<<loadMs<<"all_slices_ms"<<clock.elapsed();
  }

  void initTestCase()
  {
    // 相机书签走 QSettings() 默认构造：测试进程没设组织名时，Windows
    // NativeFormat（注册表）读写落空（AccessError）——跨面板恢复恒为 0 条
    // （cameraBookmarkRoundTripPersistence 在 windows job 恒红）。与
    // tst_seismic_sectionui 同口径钉死为沙箱内 IniFormat，两平台同一语义。
    QVERIFY(m_settingsDir.isValid());
    QCoreApplication::setOrganizationName(QStringLiteral("paleo-tests"));
    QCoreApplication::setApplicationName(QStringLiteral("tst_seismic_3dui"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope,
                       m_settingsDir.path());
  }

  void leftDragRotatesAtEveryViewportPosition()
  {
    Seismic3DViewportWidget viewport;
    viewport.resize(640, 480);
    viewport.setInertiaEnabled(false);
    QSignalSpy cameraChanged(&viewport, &Seismic3DViewportWidget::cameraChanged);
    QSignalSpy slicesChanged(&viewport, &Seismic3DViewportWidget::sliceDragged);
    const auto mouse = [&](QEvent::Type type, QPointF point, Qt::MouseButton button,
                           Qt::MouseButtons buttons, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
      QMouseEvent event(type, point, point, button, buttons, modifiers);
      QApplication::sendEvent(&viewport, &event);
    };
    for (const QPointF start : {QPointF(20, 20), QPointF(320, 240), QPointF(620, 460)})
    {
      viewport.camera().Reset();
      const auto before = viewport.camera().state();
      mouse(QEvent::MouseButtonPress, start, Qt::LeftButton, Qt::LeftButton);
      mouse(QEvent::MouseMove, start + QPointF(-24, 0), Qt::NoButton, Qt::LeftButton);
      mouse(QEvent::MouseButtonRelease, start + QPointF(-24, 0), Qt::LeftButton, Qt::NoButton);
      QCOMPARE(viewport.camera().Yaw(), before.yaw + 6.0f);
      QCOMPARE(viewport.camera().Pitch(), before.pitch);
      QVERIFY(viewport.camera().Target() == before.target);
    }
    QCOMPARE(cameraChanged.size(), 3);
    QCOMPARE(slicesChanged.size(), 0);
    const float beforeKey = viewport.camera().Yaw();
    QTest::keyClick(&viewport, Qt::Key_Left);
    QVERIFY(viewport.camera().Yaw() > beforeKey);
  }

  // ---- D3.5 colormap：8 预设 + 自定义 + 重着色 + 反转 ----
  void colormapPresetsAndCustom()
  {
    const QStringList names = Seismic3DColorMap::presetNames();
    QCOMPARE(names.size(), 8);
    std::vector<std::vector<QRgb>> luts;
    for (const QString &name : names)
    {
      Seismic3DColorMap cmap = Seismic3DColorMap::preset(name);
      const std::vector<QRgb> lut = cmap.buildLut();
      QCOMPARE(lut.size(), std::size_t(256));
      luts.push_back(lut);
    }
    // 预设互异（含中点检查：彩虹谱与红白蓝首尾同为蓝→红，但中点分别为绿与白）
    for (std::size_t i = 0; i < luts.size(); ++i)
      for (std::size_t j = i + 1; j < luts.size(); ++j)
        QVERIFY(luts[i] != luts[j]);

    // 自定义控制点 + 反转
    Seismic3DColorMap custom;
    custom.setName(QStringLiteral("自定义"));
    custom.setStops({{0.0f, QColor(10, 20, 30).rgba()},
                     {0.5f, QColor(255, 255, 255).rgba()},
                     {1.0f, QColor(240, 30, 30).rgba()}});
    const std::vector<QRgb> lut = custom.buildLut();
    QCOMPARE(QColor(lut[0]), QColor(10, 20, 30));
    QCOMPARE(QColor(lut[255]), QColor(240, 30, 30));
    custom.setInverted(true);
    const std::vector<QRgb> lutInv = custom.buildLut();
    QCOMPARE(lutInv[0], lut[255]);
    QCOMPARE(lutInv[255], lut[0]);

    // colorizeSlice：NaN 灰 + 值→色单调可用
    SgySliceImage img = makeSlice(16, 32);
    img.values[0] = std::numeric_limits<float>::quiet_NaN();
    custom.setInverted(false);
    custom.colorizeSlice(img, 1.0f, 1.45f);
    QCOMPARE(img.rgba.size(), std::size_t(16) * 32 * 4);
    QCOMPARE(QColor(img.rgba[0], img.rgba[1], img.rgba[2], img.rgba[3]), QColor(48, 49, 49)); // NaN 深灰
    custom.colorizeSlice(img, 8.0f, 1.45f); // 增益放大 → 饱和端点
    // #421：真断言——正值饱和到 lut[255]、负值到 lut[0]，NaN 保持深灰。
    QCOMPARE(QColor(img.rgba[4], img.rgba[5], img.rgba[6]), QColor(240, 30, 30));
    QCOMPARE(QColor(img.rgba[100], img.rgba[101], img.rgba[102]), QColor(10, 20, 30));
    QCOMPARE(QColor(img.rgba[0], img.rgba[1], img.rgba[2]), QColor(48, 49, 49));
  }

  // ---- D3.6 相机状态 + 书签 ----
  void cameraStateAndBookmarks()
  {
    SeismicCameraController cam;
    cam.SetYaw(-30.0f);
    cam.SetPitch(50.0f);
    cam.SetDistance(12.0f);
    cam.SetTarget(glm::vec3(1.0f, 2.0f, 3.0f));
    const auto st = cam.state();
    QCOMPARE(st.yaw, -30.0f);
    QCOMPARE(st.pitch, 50.0f);
    QCOMPARE(st.distance, 12.0f);
    QCOMPARE(st.target, glm::vec3(1.0f, 2.0f, 3.0f));

    SeismicCameraController cam2;
    cam2.setState(st);
    QCOMPARE(cam2.state().yaw, st.yaw);
    QCOMPARE(cam2.state().pitch, st.pitch);
    QCOMPARE(cam2.state().distance, st.distance);

    // 面板书签（QSettings 沙箱内）
    QSettings().remove(QStringLiteral("seismic/3dCamBookmarks"));
    QTemporaryDir dir;
    const QString sgy = dir.filePath("cam.sgy");
    QVERIFY(writeTestSegy(sgy, 4, 4, 32));
    SgyVolume volume;
    std::string err;
    QVERIFY(volume.Load(paleo::toFsPath(sgy), err));
    Seismic3DViewPanel panel;
    panel.resize(800, 600);
    panel.setVolume(std::make_shared<SgyVolume>(std::move(volume)));
    panel.saveCameraBookmark(QStringLiteral("俯瞰角"));
    panel.saveCameraBookmark(QStringLiteral("斜侧"));
    const QStringList expectedNames{QStringLiteral("俯瞰角"), QStringLiteral("斜侧")};
    QCOMPARE(panel.cameraBookmarkNames(), expectedNames);
    panel.applyCameraBookmark(0); // 不崩 + 视角生效
    panel.applyCameraBookmark(1);
  }

  // ---- #463 相机书签跨会话 round-trip：保存（6 数字段对称序列化）→
  // 新面板恢复 → 相机参数逐项相等；旧格式（5 数字段，无 target.z）恢复
  // 不丢书签——缺失字段按默认补齐并计 warning；未知多余字段忽略；无法解析
  // 的条目单独跳过，其余书签照常恢复。
  void cameraBookmarkRoundTripPersistence()
  {
    QTemporaryDir dir;
    const QString sgy = dir.filePath("camrt.sgy");
    QVERIFY(writeTestSegy(sgy, 4, 4, 32));
    auto volume = std::make_shared<SgyVolume>();
    std::string err;
    QVERIFY(volume->Load(paleo::toFsPath(sgy), err));

    QSettings settings;
    settings.remove(QStringLiteral("seismic/3dCamBookmarks"));

    const std::vector<SeismicCameraController::CameraState> saved = [&] {
      Seismic3DViewPanel panel;
      panel.resize(800, 600);
      panel.setVolume(volume);
      std::vector<SeismicCameraController::CameraState> states;
      const std::vector<glm::vec3> targets{
          glm::vec3(1.0f, 2.0f, 3.0f), glm::vec3(-4.5f, 0.25f, 7.75f)};
      for (std::size_t i = 0; i < targets.size(); ++i) {
        panel.viewport()->camera().SetYaw(-37.0f + 12.5f * float(i));
        panel.viewport()->camera().SetPitch(21.0f + 9.5f * float(i));
        panel.viewport()->camera().SetDistance(6.5f + 3.25f * float(i));
        panel.viewport()->camera().SetTarget(targets[i]);
        panel.saveCameraBookmark(QStringLiteral("视角%1|主测线").arg(i));
        states.push_back(panel.viewport()->camera().state());
      }
      return states;
    }();

    // 新面板（同 QSettings 沙箱）：跨会话恢复，参数逐项相等
    {
      Seismic3DViewPanel restored;
      restored.resize(800, 600);
      restored.setVolume(volume);
      const QStringList expected{QStringLiteral("视角0|主测线"), QStringLiteral("视角1|主测线")};
      QCOMPARE(restored.cameraBookmarkNames(), expected);
      for (int i = 0; i < int(saved.size()); ++i) {
        restored.applyCameraBookmark(i);
        const auto st = restored.viewport()->camera().state();
        QCOMPARE(st.yaw, saved[std::size_t(i)].yaw);
        QCOMPARE(st.pitch, saved[std::size_t(i)].pitch);
        QCOMPARE(st.distance, saved[std::size_t(i)].distance);
        QCOMPARE(st.target.x, saved[std::size_t(i)].target.x);
        QCOMPARE(st.target.y, saved[std::size_t(i)].target.y);
        QCOMPARE(st.target.z, saved[std::size_t(i)].target.z);
      }
    }

    // 旧格式（#463 修复前的 5 数字段，无 target.z）：书签不丢——前 5 个字段
    // 逐项相等、target.z 补 CameraState 默认 0，且计 warning
    {
      settings.setValue(QStringLiteral("seismic/3dCamBookmarks"),
                        QStringList{QStringLiteral("旧1|-30.5,48.25,12.75,1.5,2.5"),
                                    QStringLiteral("旧2|主测线|10,-20.75,7.5,-1.25,0.75")});
      static int warnings = 0;
      warnings = 0;
      const auto oldHandler = qInstallMessageHandler(
          [](QtMsgType type, const QMessageLogContext &, const QString &msg) {
            if (type == QtMsgType::QtWarningMsg && msg.contains(QStringLiteral("3dCamBookmarks")))
              ++warnings;
          });
      Seismic3DViewPanel legacy;
      qInstallMessageHandler(oldHandler);
      const QStringList legacyNames{QStringLiteral("旧1"), QStringLiteral("旧2|主测线")};
      QCOMPARE(legacy.cameraBookmarkNames(), legacyNames);
      QCOMPARE(warnings, 1);
      legacy.applyCameraBookmark(0);
      const auto st = legacy.viewport()->camera().state();
      QCOMPARE(st.yaw, -30.5f);
      QCOMPARE(st.pitch, 48.25f);
      QCOMPARE(st.distance, 12.75f);
      QCOMPARE(st.target.x, 1.5f);
      QCOMPARE(st.target.y, 2.5f);
      QCOMPARE(st.target.z, 0.0f); // 缺失字段默认
      legacy.applyCameraBookmark(1);
      const auto st2 = legacy.viewport()->camera().state();
      QCOMPARE(st2.yaw, 10.0f);
      QCOMPARE(st2.pitch, -20.75f);
      QCOMPARE(st2.distance, 7.5f);
      QCOMPARE(st2.target.x, -1.25f);
      QCOMPARE(st2.target.y, 0.75f);
      QCOMPARE(st2.target.z, 0.0f);
    }

    // 混合包：未知多余字段忽略（降级读未来格式）；结构坏/字段数过少的条目
    // 单独跳过，其余书签照常恢复，不再整包丢弃
    {
      settings.setValue(QStringLiteral("seismic/3dCamBookmarks"),
                        QStringList{QStringLiteral("好|1,2,3,4,5,6,7,8"),
                                    QStringLiteral("坏|1,2"),
                                    QStringLiteral("没竖线"),
                                    QStringLiteral("没参数|"),
                                    QStringLiteral("|1,2,3,4,5,6")});
      static int warnings = 0;
      warnings = 0;
      const auto oldHandler = qInstallMessageHandler(
          [](QtMsgType type, const QMessageLogContext &, const QString &msg) {
            if (type == QtMsgType::QtWarningMsg && msg.contains(QStringLiteral("3dCamBookmarks")))
              ++warnings;
          });
      Seismic3DViewPanel mixed;
      qInstallMessageHandler(oldHandler);
      QCOMPARE(mixed.cameraBookmarkNames(), QStringList{QStringLiteral("好")});
      QCOMPARE(warnings, 1);
      mixed.applyCameraBookmark(0);
      const auto st = mixed.viewport()->camera().state();
      QCOMPARE(st.yaw, 1.0f);
      QCOMPARE(st.pitch, 2.0f);
      QCOMPARE(st.distance, 3.0f);
      QCOMPARE(st.target, glm::vec3(4.0f, 5.0f, 6.0f)); // 未知尾部 7,8 被忽略
    }
    settings.remove(QStringLiteral("seismic/3dCamBookmarks"));
  }

  // ---- goal/attr-volume：属性体 3D 体视（无头 GL）----
  // 全链：合成体扫描 → SATV → 服务层预览加载器 → 属性砖块三槽切片 +
  // 16 层堆叠（体渲染）真实 Render；PALEO_UI_CAPTURE 指定时落 PNG
  // （ledger 渲染证据，tst_ui 同约定）。
  void attrVolumePropertyBrickHeadless()
  {
    QTemporaryDir dir;
    const QString sgy = dir.filePath("attrvol.sgy");
    QVERIFY(writeTestSegy(sgy, 5, 6, 96));
    auto volume = std::make_shared<SgyVolume>();
    std::string err;
    QVERIFY(volume->Load(paleo::toFsPath(sgy), err));

    PaleoTaskService tasks;
    SeismicTaskService svc(&tasks);
    const QString outDir = dir.filePath(QStringLiteral("attrs"));
    bool scanOk = false;
    QString scanErr;
    SeismicTaskService::SeismicAttrVolumeResult scanResult;
    PaleoTask *task = svc.startAttributeVolume(
        volume, SeismicTaskService::SeismicAttrKind::Envelope,
        SeismicTaskService::SeismicAttrParams{}, outDir,
        [&](bool ok, const SeismicTaskService::SeismicAttrVolumeResult &r) {
          scanOk = ok;
          scanResult = r;
          if (!ok)
            scanErr = r.error;
        });
    QVERIFY(task);
    QVERIFY(waitForQuiet([&scanOk]() { return scanOk; }, 60000));
    QVERIFY2(scanOk, qPrintable(scanErr));

    const SeismicTaskService::AttributeVolumePreview preview =
        SeismicTaskService::loadAttributeVolumePreview(scanResult.path);
    QVERIFY2(preview.ok, qPrintable(preview.error));
    QCOMPARE(preview.nIl, 5);
    QCOMPARE(preview.nXl, 6);
    QCOMPARE(preview.nS, 96);
    QCOMPARE(preview.inlineSlice.width, 6);
    QCOMPARE(preview.inlineSlice.height, 96);
    QCOMPARE(preview.xlineSlice.width, 5);
    QCOMPARE(preview.timeSlice.width, 6);
    QCOMPARE(preview.timeSlice.height, 5);
    QCOMPARE(preview.stackLayerCount, SeismicTaskService::kMaxPropertyStackLayers);

    QSurfaceFormat format;
    format.setVersion(3, 3);
    format.setProfile(QSurfaceFormat::CoreProfile);
    QOffscreenSurface surface;
    surface.setFormat(format);
    surface.create();
    if (!surface.isValid())
      QSKIP("[gl] offscreen surface unavailable");
    QOpenGLContext context;
    context.setFormat(format);
    if (!context.create() || !context.makeCurrent(&surface))
      QSKIP("[gl] OpenGL context could not be created in this environment");
    QOpenGLFunctions_3_3_Core gl;
    if (!gl.initializeOpenGLFunctions())
      QSKIP("[gl] OpenGL 3.3 Core functions not available");

    PropertyBrickAxes axes;
    axes.iMin = 0;
    axes.iMax = preview.nXl - 1;
    axes.jMin = 0;
    axes.jMax = preview.nIl - 1;
    axes.kMin = 0;
    axes.kMax = preview.nS - 1;

    SeismicSliceRenderer renderer;
    QVERIFY(renderer.Initialize(&gl));
    // 生产路径经视口 bakePropertyRgba（values → 灰度渐变 rgba，NaN→alpha0）
    // 后进渲染器；无头直调渲染器同语义预烘焙。
    auto bake = [](const SgySliceImage &image) {
      SgySliceImage baked = image;
      const std::size_t n =
          std::size_t(std::max(0, image.width) * std::max(0, image.height));
      float lo = 0.f, hi = 1.f;
      bool any = false;
      for (float v : baked.values)
      {
        if (!std::isfinite(v))
          continue;
        if (!any)
        {
          lo = hi = v;
          any = true;
        }
        else
        {
          lo = std::min(lo, v);
          hi = std::max(hi, v);
        }
      }
      const float span = hi > lo ? hi - lo : 1.f;
      baked.rgba.resize(n * 4);
      for (std::size_t i = 0; i < n; ++i)
      {
        const float v = baked.values[i];
        unsigned char *px = baked.rgba.data() + i * 4;
        if (!std::isfinite(v))
        {
          px[0] = px[1] = px[2] = px[3] = 0;
          continue;
        }
        const float t = std::clamp((v - lo) / span, 0.f, 1.f);
        px[0] = static_cast<unsigned char>(40 + t * 200);
        px[1] = static_cast<unsigned char>(80 + (1.f - std::fabs(t - 0.5f) * 2.f) * 80);
        px[2] = static_cast<unsigned char>(180 - t * 150);
        px[3] = 255;
      }
      return baked;
    };
    QVERIFY(renderer.UpdatePropertySlice(
        &gl, SeismicSliceSlot::Crossline, axes, SgySliceType::Xline,
        preview.xlineIdx, bake(preview.xlineSlice)));
    QVERIFY(renderer.UpdatePropertySlice(
        &gl, SeismicSliceSlot::Inline, axes, SgySliceType::Inline,
        preview.inlineIdx, bake(preview.inlineSlice)));
    QVERIFY(renderer.UpdatePropertySlice(
        &gl, SeismicSliceSlot::Time, axes, SgySliceType::Time,
        preview.sampleIdx, bake(preview.timeSlice)));
    for (int k = 0; k < preview.stackLayerCount; ++k)
      QVERIFY(renderer.UpdatePropertyStackLayer(
          &gl, k, axes, preview.stackKIndexes[std::size_t(k)],
          bake(preview.stackLayers[std::size_t(k)])));
    renderer.SetStackVisible(true);
    QVERIFY(renderer.IsSlotReady(SeismicSliceSlot::Inline));
    QVERIFY(renderer.IsSlotReady(SeismicSliceSlot::Crossline));
    QVERIFY(renderer.IsSlotReady(SeismicSliceSlot::Time));

    // 真实渲染到 FBO 并读回（证据帧）：三切片 + 堆叠层路径不崩且非空帧。
    QOpenGLFramebufferObject fbo(480, 360);
    QVERIFY(fbo.bind());
    gl.glViewport(0, 0, 480, 360);
    gl.glClearColor(0.05f, 0.06f, 0.08f, 1.f);
    gl.glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    SeismicCameraController cam;
    cam.SetTarget(glm::vec3(0.5f, 0.5f, 0.5f));
    cam.SetDistance(3.2f);
    cam.SetYaw(0.6f);
    cam.SetPitch(-0.5f);
    renderer.Render(&gl, cam.BuildViewMatrix(), cam.BuildProjectionMatrix(480.f / 360.f));
    gl.glFinish();
    const QImage frame = fbo.toImage();
    fbo.release();
    QVERIFY(!frame.isNull());
    qint64 lit = 0;
    for (int y = 0; y < frame.height(); ++y)
      for (int x = 0; x < frame.width(); ++x)
        if (qGray(frame.pixel(x, y)) > 24) // 高于清屏底色 = 有属性面/堆叠着色
          ++lit;
    QVERIFY2(lit > 500, qPrintable(QStringLiteral("渲染像素过少：%1").arg(lit)));
    const QString capture = qEnvironmentVariable("PALEO_UI_CAPTURE");
    if (!capture.isEmpty())
      QVERIFY(frame.save(capture));
    renderer.Cleanup(&gl);
  }

  // ---- D3.9 GL 回退件：无 GL 渲染 2D 拼接 ----
  void fallbackWidgetPaints()
  {
    Seismic3DFallbackWidget fallback;
    fallback.resize(600, 300);
    QImage img(fallback.size(), QImage::Format_ARGB32);
    QPainter painter(&img);
    fallback.render(&painter);
    painter.end();
    QVERIFY(!img.isNull());
    // 馈入切片后渲染差异（不再只是占位）
    QImage slice(64, 64, QImage::Format_RGBA8888);
    slice.fill(Qt::red);
    fallback.setSlice(0, slice, QStringLiteral("IL 1002"));
    QImage img2(fallback.size(), QImage::Format_ARGB32);
    QPainter painter2(&img2);
    fallback.render(&painter2);
    painter2.end();
    QVERIFY(img2 != img);
  }

  // ---- D3.1/D3.3/D3.10/D3.11：视口头less GL 能力 ----
  void viewportHeadlessCapabilities()
  {
    QSurfaceFormat format;
    format.setVersion(3, 3);
    format.setProfile(QSurfaceFormat::CoreProfile);
    QOffscreenSurface surface;
    surface.setFormat(format);
    surface.create();
    if (!surface.isValid())
      QSKIP("[gl] offscreen surface unavailable");
    QOpenGLContext context;
    context.setFormat(format);
    if (!context.create() || !context.makeCurrent(&surface))
      QSKIP("[gl] OpenGL context could not be created in this environment");
    QOpenGLFunctions_3_3_Core gl;
    if (!gl.initializeOpenGLFunctions())
      QSKIP("[gl] OpenGL 3.3 Core functions not available");

    auto volume = std::make_shared<SgyVolume>();
    QTemporaryDir dir;
    const QString sgy = dir.filePath("vp.sgy");
    QVERIFY(writeTestSegy(sgy, 4, 4, 64));
    std::string err;
    QVERIFY(volume->Load(paleo::toFsPath(sgy), err));

    // 渲染器：alpha + 堆叠层
    SeismicSliceRenderer renderer;
    QVERIFY(renderer.Initialize(&gl));
    renderer.SetSliceAlpha(0.4f);
    QCOMPARE(renderer.sliceAlpha(), 0.4f);
    SgySliceImage img = makeSlice(4, 64);
    // 补 rgba 编码（vendor 色彩）
    img.rgba.assign(img.values.size() * 4, 255);
    QVERIFY(renderer.UpdateSlice(&gl, SeismicSliceSlot::Time, *volume, SgySliceType::Time, 30, img));
    for (int layer = 0; layer < SeismicSliceRenderer::kMaxStackLayers; ++layer)
      QVERIFY(renderer.UpdateStackLayer(&gl, layer, *volume, layer * 4, img));
    renderer.SetStackVisible(true);
    QVERIFY(renderer.IsStackVisible());
    // 渲染不崩（含堆叠路径 + alpha 混合）
    SeismicCameraController cam;
    renderer.Render(&gl, cam.BuildViewMatrix(), cam.BuildProjectionMatrix(1.0));
    renderer.SetStackVisible(false);
    renderer.Cleanup(&gl);

    // VolumeFrameRenderer：井 + 第二体
    VolumeFrameRenderer frame;
    QVERIFY(frame.Initialize(&gl));
    frame.UpdateFromVolume(&gl, *volume);
    const GLsizei baseCount = frame.VertexCount();
    std::vector<Seismic3DWell> wells;
    Seismic3DWell well;
    well.name = QStringLiteral("W1");
    well.inlineNo = 1001;
    well.xlineNo = 2001;
    well.bottomFrac = 0.8f;
    well.tops.push_back({QStringLiteral("T1"), 0.4f, QColor(0x43A047)});
    wells.push_back(well);
    frame.UpdateWells(&gl, *volume, wells);
    QVERIFY(frame.VertexCount() >= baseCount + 8); // 井轨迹+标志层十字（=2线×2 + 十字2线×2）
    const GLsizei wellCount = frame.VertexCount();
    auto volume2 = std::make_shared<SgyVolume>();
    QVERIFY(writeTestSegy(dir.filePath("vp2.sgy"), 2, 2, 32));
    QVERIFY(volume2->Load(paleo::toFsPath(dir.filePath("vp2.sgy")), err));
    frame.SetSecondaryVolume(&gl, *volume, volume2);
    QVERIFY(frame.VertexCount() >= wellCount + 8); // 第二体轮廓 4 线段 = 8 顶点
    frame.Render(&gl, cam.BuildViewMatrix(), cam.BuildProjectionMatrix(1.0));
    frame.Cleanup(&gl);
  }

  // ---- D3.2 面板：切片拖动联动滑杆（真实 GL 视口 + 合成鼠标事件）----
  // #158：切到无地震的工程（壳层 setVolume(nullptr)）——体清空、切片控件
  // 禁用；重新装体后恢复可用。
  void panelClearVolumeDisablesSliceControls()
  {
    QTemporaryDir dir;
    const QString sgy = dir.filePath("clear.sgy");
    QVERIFY(writeTestSegy(sgy, 6, 6, 64));
    auto volume = std::make_shared<SgyVolume>();
    std::string err;
    QVERIFY(volume->Load(paleo::toFsPath(sgy), err));

    Seismic3DViewPanel panel;
    panel.resize(800, 600);
    panel.show();
    panel.setVolume(volume);
    auto *slider = panel.findChild<QSlider *>(QStringLiteral("inlineSlider"));
    QVERIFY(slider);
    QVERIFY(slider->isEnabled());
    QVERIFY(panel.volume());

    panel.setVolume(nullptr);
    QVERIFY(!panel.volume());
    QVERIFY(!slider->isEnabled());
    for (const char *name : {"xlineSlider", "timeSlider", "inlineSpin", "xlineSpin", "timeSpin"})
    {
      auto *w = panel.findChild<QWidget *>(QLatin1String(name));
      QVERIFY2(w && !w->isEnabled(), name);
    }

    panel.setVolume(volume);
    QVERIFY(slider->isEnabled());
  }

  void panelSliceDragLinkage()
  {
    QTemporaryDir dir;
    const QString sgy = dir.filePath("drag.sgy");
    QVERIFY(writeTestSegy(sgy, 6, 6, 64));
    auto volume = std::make_shared<SgyVolume>();
    std::string err;
    QVERIFY(volume->Load(paleo::toFsPath(sgy), err));

    Seismic3DViewPanel panel;
    panel.resize(800, 600);
    panel.show();
    panel.setVolume(volume); // 无任务服务 → 同步提取
    QVERIFY(QTest::qWaitFor([&]() { return !panel.isFallbackActive(); }, 4000));

    // 显式 Alt+左键移动切片，普通左键已改为任意点旋转。
    QWidget *vp = panel.viewport();
    // 面板接线（不依赖 GL）：视口 sliceDragged → 滑杆值 + inlineChanged 广播。
    auto *inlineSlider = panel.findChild<QSlider *>(QStringLiteral("inlineSlider"));
    QVERIFY(inlineSlider);
    const int probeInline = inlineSlider->value() == inlineSlider->maximum()
                                ? inlineSlider->minimum()
                                : inlineSlider->value() + 1;
    QSignalSpy probeSpy(&panel, &Seismic3DViewPanel::inlineChanged);
    panel.viewport()->sliceDragged(SeismicSliceSlot::Inline, probeInline);
    QCOMPARE(panel.currentInline(), probeInline);
    QVERIFY(probeSpy.count() >= 1);

    // 真实鼠标拖动（仅原生 GL 平台；offscreen 无 GL 表面，不能伪造命中）。
    const QString platform = QGuiApplication::platformName();
    if (platform != QLatin1String("offscreen") && platform != QLatin1String("minimal"))
    {
      QVERIFY(QTest::qWaitFor([&]() { return panel.viewport()->isGlReady() && !panel.isFallbackActive(); }, 5000));
      const QPoint center = vp->rect().center();
      const int beforeInline = panel.currentInline();
      const int beforeCrossline = panel.currentCrossline();
      QSignalSpy ilSpy(&panel, &Seismic3DViewPanel::inlineChanged);
      QSignalSpy xlSpy(&panel, &Seismic3DViewPanel::crosslineChanged);
      QTest::mousePress(vp, Qt::LeftButton, Qt::AltModifier, center);
      for (int step = 1; step <= 8; ++step)
      {
        QTest::mouseMove(vp, center + QPoint(step * 14, step * 4));
        QTest::qWait(10);
      }
      QTest::mouseRelease(vp, Qt::LeftButton, Qt::AltModifier, center + QPoint(112, 32));
      QTest::qWait(200);
      // D3.2：Alt+左键命中切片面必须发信号并改变对应滑杆值（无条件断言）。
      const bool dragged = ilSpy.count() + xlSpy.count() > 0;
      QVERIFY2(dragged, "Alt+左键拖动切片面必须发出切片变化信号");
      QVERIFY2(panel.currentInline() != beforeInline || panel.currentCrossline() != beforeCrossline,
               "切片拖动后滑杆值必须变化");
    }
  }

  // ---- D3.5 面板接线：colormap/透明度/值域/体渲染开关 ----
  void panelDisplayControls()
  {
    QTemporaryDir dir;
    const QString sgy = dir.filePath("disp.sgy");
    QVERIFY(writeTestSegy(sgy, 4, 4, 32));
    auto volume = std::make_shared<SgyVolume>();
    std::string err;
    QVERIFY(volume->Load(paleo::toFsPath(sgy), err));

    Seismic3DViewPanel panel;
    panel.resize(800, 600);
    panel.show();
    panel.setVolume(volume);
    QVERIFY(QTest::qWaitFor([&]() { return !panel.isFallbackActive(); }, 4000));

    // D3.5：切换预设 colormap（缓存重着色路径）
    panel.setColorMap(Seismic3DColorMap::preset(QStringLiteral("彩虹谱")));
    // D3.3：透明度 + 值域
    panel.setSliceAlpha(0.5f);
    panel.setValueRange(0.1f, 0.9f);
    // D3.1：体渲染开关
    panel.setStackModeEnabled(true);
    QVERIFY(panel.isStackModeEnabled());
    QTest::qWait(100);
    panel.setStackModeEnabled(false);
    QVERIFY(!panel.isStackModeEnabled());

    // D-05（full-audit-20261020）：换体弃置面板侧派生内容缓存——
    // 旧体任意剖面不得经 TF 重喂回到新体，换体后 isLineSectionReady 归零。
    auto staleA = std::make_shared<SgyVolume>();
    QVERIFY(writeTestSegy(dir.filePath("stale_a.sgy"), 4, 4, 32));
    QVERIFY(staleA->Load(paleo::toFsPath(dir.filePath("stale_a.sgy")), err));
    auto staleB = std::make_shared<SgyVolume>();
    QVERIFY(writeTestSegy(dir.filePath("stale_b.sgy"), 4, 4, 20)); // 不同采样数
    QVERIFY(staleB->Load(paleo::toFsPath(dir.filePath("stale_b.sgy")), err));
    Seismic3DViewPanel stalePanel;
    stalePanel.resize(800, 600);
    stalePanel.setVolume(staleA);
    const std::vector<glm::ivec2> linePath{{1001, 2001}, {1002, 2002}};
    stalePanel.requestLineSection(linePath); // 无任务服务 → 同步回落贴 A 剖面
    QVERIFY(stalePanel.isLineSectionReady());
    stalePanel.setVolume(staleB);            // 换体：旧体剖面整体弃置
    QVERIFY(!stalePanel.isLineSectionReady());
    stalePanel.setTransferFunctionEnabled(true);  // TF 重喂不得回灌旧体
    stalePanel.setTransferFunctionEnabled(false);
    QVERIFY(!stalePanel.isLineSectionReady());
    stalePanel.requestLineSection(linePath); // 新体剖面照常可贴
    QVERIFY(stalePanel.isLineSectionReady());

    // D-07（full-audit-20261020）：无体不可入拾取——enter 返回 false（按钮处理器据此弹回）
    Seismic3DViewPanel emptyPanel;
    QVERIFY(!emptyPanel.enterObliqueSectionPick());
    QVERIFY(!emptyPanel.enterFenceSectionPick());
    QVERIFY(stalePanel.enterObliqueSectionPick()); // 有体（B）可入
    stalePanel.viewport()->setSectionPickMode(false);

    // D3.4/D3.12 面板 API
    std::vector<Seismic3DWell> wells;
    Seismic3DWell w;
    w.inlineNo = 1001;
    w.xlineNo = 2001;
    w.bottomFrac = 1.0f;
    wells.push_back(w);
    panel.setWells(wells); // 不崩
    auto second = std::make_shared<SgyVolume>();
    QVERIFY(writeTestSegy(dir.filePath("sec.sgy"), 2, 2, 16));
    QVERIFY(second->Load(paleo::toFsPath(dir.filePath("sec.sgy")), err));
    panel.setSecondaryVolume(second);
    QVERIFY(panel.hasSecondaryVolume());
    panel.setSecondaryVolume(nullptr);
    QVERIFY(!panel.hasSecondaryVolume());

    // D3.10/D3.11 开关
    panel.viewport()->setFpsVisible(true);
    QVERIFY(panel.viewport()->isFpsVisible());
    panel.viewport()->setInertiaEnabled(false);
    QVERIFY(!panel.viewport()->isInertiaEnabled());
  }

  // ---- wave/deepen-perf A2：拖动链路取数合并 ----
  // 契约：paged 通道拖动期 = 粗层 + 仅被拖槽位重取；松手 350ms 精化只补
  // 「内容取自粗层」的槽位（未被拖的两个槽位保留 L0 内容，不再整组重取）。
  // 量化口径：一次拖放手势期间（press → 8 次 setValue → release → 精化收尾）
  // 新增的切片任务数与 LOD 切换任务数。
  void panelDragCoalescesAndRefinesOnlyStale()
  {
    QTemporaryDir dir;
    const QString sgy = dir.filePath("dragmerge.sgy");
    QVERIFY(writeTestSegy(sgy, 24, 24, 128));
    const QString l0 = sgy + QStringLiteral(".sf3p");

    PaleoTaskService tasks;
    SeismicTaskService svc(&tasks, 16);
    bool transcoded = false;
    svc.startPagedTranscode(sgy, l0, /*buildLod=*/true,
                            [&](bool ok, const QString &, const QString &) { transcoded = ok; });
    QVERIFY(waitForQuiet([&] { return transcoded; }, 30000));

    auto volume = std::make_shared<SgyVolume>();
    std::string err;
    QVERIFY(volume->Load(paleo::toFsPath(sgy), err));

    Seismic3DViewPanel panel;
    QSignalSpy lodSpy(&panel, &Seismic3DViewPanel::lodChanged);
    panel.resize(800, 600);
    panel.setTaskService(&svc);
    panel.setPagedWorkspace(l0); // progressive 打开：粗层起步
    panel.setVolume(volume);
    // 初始装载 + 自动精化收尾（A2：粗层首见后静止 350ms 升 L0）
    QVERIFY(waitForQuiet([&] {
      return svc.activeTaskCount() == 0 && panel.activeLodLevel() == 0 &&
             lodSpy.count() >= 2; // 粗层标签 + L0 标签
    }, 10000));

    const int sliceBase = countTasksByTitle(tasks, QStringLiteral("提取地震切片"));
    const int lodBase = countTasksByTitle(tasks, QStringLiteral("切换 LOD 层级"));

    auto *slider = panel.findChild<QSlider *>(QStringLiteral("inlineSlider"));
    QVERIFY(slider != nullptr);
    // 直接发 slider 信号：offscreen 下 groove 点击不产生 sliderPressed/Released
    // （handle 命中才有），元调用保持手势语义确定性。
    QMetaObject::invokeMethod(slider, "sliderPressed");
    const int target = slider->maximum();
    for (int step = 1; step <= 8; ++step) // 拖动 8 步（不回事件循环——真实拖动同帧连发）
      slider->setValue(slider->minimum() + (target - slider->minimum()) * step / 8);
    QMetaObject::invokeMethod(slider, "sliderReleased");
    QTest::qWait(600); // 松手 350ms 精化定时器触发 + 任务收尾
    QVERIFY(waitForQuiet([&] { return svc.activeTaskCount() == 0; }, 10000));

    const int sliceTasks = countTasksByTitle(tasks, QStringLiteral("提取地震切片")) - sliceBase;
    const int lodTasks = countTasksByTitle(tasks, QStringLiteral("切换 LOD 层级")) - lodBase;
    qInfo("drag gesture: %d slice tasks (was 5 pre-merge), %d lod switches", sliceTasks, lodTasks);
    QCOMPARE(lodTasks, 2);           // 按下切粗层 + 松手升 L0
    // 两种合法交错（改前恒 5）：典型 = 被顶替取消 1 + 粗层终值 1 + 松手精化 1；
    // 若终值读派发晚于松手精化（activeLod 已回 0），则该读直接产出 L0 终态，
    // 精化重取按 onlyStale 判定跳过 → 2。未拖的两个槽位两种交错下都不重取。
    QVERIFY2(sliceTasks >= 2 && sliceTasks <= 3,
             qPrintable(QStringLiteral("slice tasks %1 outside [2,3]").arg(sliceTasks)));
    QVERIFY(panel.activeLodLevel() == 0);
  }

  // ---- wave/deepen-perf A1：体渲染堆叠层体窗合并通道 ----
  // paged 通道预算内：1 次 ReadVoxelWindow 取全 16 层（替代 16 次逐层切片请求）。
  void panelStackFetchVoxelMerge()
  {
    QTemporaryDir dir;
    const QString sgy = dir.filePath("stackvoxel.sgy");
    QVERIFY(writeTestSegy(sgy, 16, 16, 64));
    const QString l0 = sgy + QStringLiteral(".sf3p");

    PaleoTaskService tasks;
    SeismicTaskService svc(&tasks, 16);
    bool transcoded = false;
    svc.startPagedTranscode(sgy, l0, /*buildLod=*/true,
                            [&](bool ok, const QString &, const QString &) { transcoded = ok; });
    QVERIFY(waitForQuiet([&] { return transcoded; }, 30000));

    auto volume = std::make_shared<SgyVolume>();
    std::string err;
    QVERIFY(volume->Load(paleo::toFsPath(sgy), err));

    Seismic3DViewPanel panel;
    panel.resize(800, 600);
    panel.setTaskService(&svc);
    panel.setPagedWorkspace(l0);
    panel.setVolume(volume);
    QVERIFY(waitForQuiet([&] { return svc.activeTaskCount() == 0 && panel.activeLodLevel() == 0; }, 10000));

    const int sliceBase = countTasksByTitle(tasks, QStringLiteral("提取地震切片"));
    QElapsedTimer fetchClock;
    fetchClock.start();
    panel.setStackModeEnabled(true);
    QVERIFY(panel.isStackModeEnabled());
    QVERIFY(waitForQuiet([&] { return svc.activeTaskCount() == 0; }, 10000));
    const double fetchMs = double(fetchClock.elapsed());

    const int voxelTasks = countTasksByTitle(tasks, QStringLiteral("读取三维体素窗口"));
    const int sliceTasks = countTasksByTitle(tasks, QStringLiteral("提取地震切片")) - sliceBase;
    qInfo("stack fetch: %.1f ms, %d voxel tasks, %d per-layer slice tasks (was 16 pre-merge)",
          fetchMs, voxelTasks, sliceTasks);
    QCOMPARE(voxelTasks, 1); // 16 层合并为单次体窗请求
    QCOMPARE(sliceTasks, 0);

    panel.setStackModeEnabled(false);
  }

  // ---- wave/deepen-perf A2：粗层首见后静止自动精化（不等用户拖动）----
  void panelPagedAutoRefineAfterCoarseOpen()
  {
    QTemporaryDir dir;
    const QString sgy = dir.filePath("autorefine.sgy");
    QVERIFY(writeTestSegy(sgy, 12, 12, 96));
    const QString l0 = sgy + QStringLiteral(".sf3p");

    PaleoTaskService tasks;
    SeismicTaskService svc(&tasks, 16);
    bool transcoded = false;
    svc.startPagedTranscode(sgy, l0, /*buildLod=*/true,
                            [&](bool ok, const QString &, const QString &) { transcoded = ok; });
    QVERIFY(waitForQuiet([&] { return transcoded; }, 30000));

    auto volume = std::make_shared<SgyVolume>();
    std::string err;
    QVERIFY(volume->Load(paleo::toFsPath(sgy), err));

    Seismic3DViewPanel panel;
    panel.resize(800, 600);
    panel.setTaskService(&svc);
    panel.setPagedWorkspace(l0);
    // progressive 打开后 activeLod 应为最粗层（本夹具 L1+L2 → 2）
    QVERIFY(waitForQuiet([&] { return panel.activeLodLevel() > 0; }, 10000));
    panel.setVolume(volume);
    // 初始三槽切片走粗层；静止 350ms 后自动升 L0（A2 前需要用户拖一次才精化）
    QVERIFY(waitForQuiet([&] { return panel.activeLodLevel() == 0; }, 10000));
    QVERIFY(countTasksByTitle(tasks, QStringLiteral("切换 LOD 层级 0")) >= 1);
  }

  void petrelGlobalP99ResistsOutlierSpikeAndUnifiesSlices()
  {
    SgySliceImage sliceA = makeSlice(32, 32);
    SgySliceImage sliceB = makeSlice(32, 32);
    sliceA.values[0] = 20.0f; // 模拟单点采集尖峰噪点
    sliceA.valueMin = -1.0f;
    sliceA.valueMax = 20.0f;
    sliceB.valueMin = -1.0f;
    sliceB.valueMax = 1.0f;
    sliceA.values[5] = 0.6f;
    sliceB.values[5] = 0.6f;

    const auto stats = SeismicAmplitudeStats::compute({&sliceA.values, &sliceB.values}, true);
    QVERIFY(stats.valid);
    QVERIFY2(stats.absP99 < 1.5f, qPrintable(QStringLiteral("absP99=%1").arg(stats.absP99)));
    const auto [lo, hi] = stats.rangeForMode(AmplitudeClipMode::P99);

    const auto petrelRwb = Seismic3DColorMap::preset(QStringLiteral("红白蓝"));
    const auto lut = petrelRwb.buildLut();
    QVERIFY2(qRed(lut[255]) < 120, "Petrel dark-shoulder peak must be deep burgundy, not neon 255");

    petrelRwb.colorizeSlicePhysical(sliceA, lo, hi, 1.0f, false);
    petrelRwb.colorizeSlicePhysical(sliceB, lo, hi, 1.0f, false);
    const QColor colA(sliceA.rgba[5 * 4], sliceA.rgba[5 * 4 + 1], sliceA.rgba[5 * 4 + 2]);
    const QColor colB(sliceB.rgba[5 * 4], sliceB.rgba[5 * 4 + 1], sliceB.rgba[5 * 4 + 2]);
    QCOMPARE(colA, colB);

    // 对比单片最大值归一：尖峰噪点会把 sliceA 洗白（接近白色中点）
    SgySliceImage legacyA = sliceA;
    petrelRwb.colorizeSlicePhysical(legacyA, -20.0f, 20.0f, 1.0f, false);
    QVERIFY(legacyA.rgba[5 * 4 + 1] > sliceA.rgba[5 * 4 + 1] + 40);
  }

  void adaptiveBottomSliceBarAndPayloadChrome()
  {
    QTemporaryDir dir;
    const QString sgy = dir.filePath("adaptive.sgy");
    QVERIFY(writeTestSegy(sgy, 8, 8, 32));
    auto volume = std::make_shared<SgyVolume>();
    std::string err;
    QVERIFY(volume->Load(paleo::toFsPath(sgy), err));

    Seismic3DViewPanel panel;
    auto *bottomBar = panel.findChild<QWidget *>(QStringLiteral("seismic3DBottomSliceBar"));
    auto *compactRow = panel.findChild<QWidget *>(QStringLiteral("compactSliceRow"));
    auto *inlineSlider = panel.findChild<QSlider *>(QStringLiteral("inlineSlider"));
    auto *compactSlider = panel.findChild<QSlider *>(QStringLiteral("compactSliceSlider"));
    QVERIFY(bottomBar && compactRow && inlineSlider && compactSlider);

    // 空态隐藏底栏且禁用滑杆
    panel.setVolume(nullptr);
    QVERIFY(bottomBar->isHidden());
    QVERIFY(!inlineSlider->isEnabled());

    // 仅独立断层曲面时隐藏底部地震切片栏
    FaultSceneMesh fault;
    fault.positions = {0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f};
    fault.triangleIndices = {0, 1, 2};
    panel.showWorldFaultSurface(fault);
    QVERIFY(bottomBar->isHidden());

    // 载入地震体：显示底栏，窄分屏 (<540px) 自动切换单轴胶囊滑杆并双向同步
    panel.setVolume(volume);
    panel.show();
    panel.resize(720, 480);
    QCoreApplication::processEvents();
    QVERIFY(!bottomBar->isHidden());
    QVERIFY(inlineSlider->isEnabled());
    QVERIFY(compactRow->isHidden());

    panel.resize(420, 360);
    QCoreApplication::processEvents();
    QVERIFY(!compactRow->isHidden());
    const int target = inlineSlider->maximum();
    compactSlider->setValue(target);
    QCOMPARE(inlineSlider->value(), target);
  }
};

#include "../support/paleo_qtest_batch.h"
PALEO_QTEST_MAIN(TestSeismic3DUi)
#include "tst_seismic_3dui.moc"
