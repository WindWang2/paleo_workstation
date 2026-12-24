#include "helpers/visualcapture.h"
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include "ui/wellcomposite/chronostratcolors.h"
#include "ui/wellcomposite/patterncatalog.h"
#include "ui/wellcomposite/wellcompositetrack.h"
#include "ui/wellcomposite/wellcompositecanvas.h"
#include "ui/wellcomposite/wellcompositepanel.h"
#include "ui/wellcomposite/exportengine.h"
#include "ui/wellcomposite/wellcompositestore.h"
#include "ui/paleotheme.h" // initTestCase 钉死渲染环境
#include "domain/wellcompositemodel.h"
#include "qgis/qgisruntime.h"

#include <cmath>

using namespace WellComposite;

namespace {

// 确定性合成井（黄金图与导出共用）
ComprehensiveWellData syntheticWell()
{
  ComprehensiveWellData d;
  d.wellName = QStringLiteral("SYN-1");
  d.minDepth = 1000.0;
  d.maxDepth = 1400.0;

  CurveData gr;
  gr.name = QStringLiteral("GR");
  gr.unit = QStringLiteral("API");
  gr.minScale = 20.0f;
  gr.maxScale = 120.0f;
  gr.color = QColor(QStringLiteral("#2E7D32"));
  for (int i = 0; i <= 400; ++i)
  {
    const double depth = 1000.0 + i;
    gr.depths.append(static_cast<float>(depth));
    gr.values.append(static_cast<float>(60.0 + 40.0 * std::sin(i / 12.0)));
  }
  d.continuousCurves = {gr};

  d.formationIntervals = {
      {1000.0f, 1200.0f, QStringLiteral("珠江组"), QStringLiteral("ZJ"), QColor(QStringLiteral("#FFE082"))},
      {1200.0f, 1400.0f, QStringLiteral("珠海组"), QStringLiteral("ZH"), QColor(QStringLiteral("#FFCC80"))}};
  d.lithologyIntervals = {
      {1000.0f, 1100.0f, QStringLiteral("灰色泥岩")},
      {1100.0f, 1250.0f, QStringLiteral("细砂岩")},
      {1250.0f, 1400.0f, QStringLiteral("生物灰岩")}};
  d.standardHorizons = {{1200.0, QStringLiteral("T35")}};
  d.faciesIntervals = {
      {1000.0f, 1200.0f, QStringLiteral("三角洲相"), QStringLiteral("三角洲前缘"),
       QStringLiteral("河口坝"), QStringLiteral("mouth_bar")}};
  return d;
}

} // namespace

// wave/wellcomposite-deep — D4.x 视觉与输出测试（含 D8.2 黄金图像素抽样）
class TestWellCompositeVisual : public QObject
{
  Q_OBJECT

private slots:
  // 图片道（setCoreImages）：LAS 装配后喂入深度锚照片 → 画布出现图片道且
  // 预览位图对应深度带照片色（红），深度范围扩到盖住锚位。
  void coreImagesRenderImageTrack()
  {
    WellCompositePanel panel;
    panel.setProjectName(QStringLiteral("ImageTrackCase"));
    panel.resize(900, 600);
    panel.show();
    QApplication::processEvents();
    const auto d = syntheticWell();
    QVERIFY(panel.loadLasCurves(QStringLiteral("SYN-1"),
                                d.continuousCurves, d.formationIntervals));
    QCOMPARE(panel.currentData().images.size(), 0);

    QImage red(8, 8, QImage::Format_RGB32);
    red.fill(qRgb(230, 20, 20));
    WellComposite::ImageDepthItem it;
    it.topDepth = it.bottomDepth = 1100.0f;
    it.imagePath = QStringLiteral("synthetic://core_red.png");
    it.caption = QStringLiteral("core_red.png");
    it.pixmap = QPixmap::fromImage(red);
    panel.setCoreImages({it});
    QCOMPARE(panel.currentData().images.size(), 1);
    QCOMPARE(panel.currentData().minDepth, d.minDepth); // 锚在曲线范围内不扩
    QVERIFY(panel.currentData().maxDepth >= d.maxDepth);

    // 画布含图片道（typeId image）且预览渲染非空。
    bool hasImageTrack = false;
    for (const auto &t : panel.canvas()->tracks())
      hasImageTrack |= t->type() == WellComposite::TrackType::Image;
    QVERIFY(hasImageTrack);
    const QImage preview = ExportEngine::renderPreview(*panel.canvas(), panel.currentData(), 320);
    QVERIFY(!preview.isNull());
    QVERIFY(preview.size() != QSize(0, 0));
  }

  void lithologyIntervalsRenderBeforeCurves()
  {
    WellCompositePanel panel;
    panel.setProjectName(QStringLiteral("LithologyTrackCase"));
    panel.resize(900, 600);
    panel.show();
    QApplication::processEvents();
    const auto d = syntheticWell();
    QVERIFY(panel.loadLasCurves(QStringLiteral("SYN-1"), d.continuousCurves, d.formationIntervals));
    WellComposite::LithologyInterval sand;
    sand.topDepth = 1000.0f;
    sand.bottomDepth = 1100.0f;
    sand.lithoName = QStringLiteral("细砂岩");
    WellComposite::LithologyInterval mud;
    mud.topDepth = 1100.0f;
    mud.bottomDepth = 1200.0f;
    mud.lithoName = QStringLiteral("泥岩");
    int dataSignals = 0;
    QObject::connect(&panel, &WellCompositePanel::faciesDataChanged, &panel,
                     [&dataSignals](const WellComposite::ComprehensiveWellData &data) {
                       if (data.lithologyIntervals.size() == 2)
                         ++dataSignals;
                     });
    panel.setLithologyIntervals({sand, mud});
    QCOMPARE(dataSignals, 1);
    QCOMPARE(panel.currentData().lithologyIntervals.size(), 2);
    int lithologyAt = -1;
    int firstCurve = -1;
    const auto tracks = panel.canvas()->tracks();
    for (int i = 0; i < tracks.size(); ++i)
    {
      if (tracks.at(i)->type() == WellComposite::TrackType::Lithology)
      {
        lithologyAt = i;
        QCOMPARE(tracks.at(i)->title(), QStringLiteral("岩性"));
      }
      if (firstCurve < 0 && tracks.at(i)->type() == WellComposite::TrackType::Curve)
        firstCurve = i;
    }
    QVERIFY(lithologyAt >= 0);
    QVERIFY(firstCurve > lithologyAt);
  }

  // 图片道等比渲染：单点锚照片宽度撑满按原图纵横比定高、锚深居中，
  // 不再横向拉伸压成 20px 条（修复前 drawPixmap(rect,pm) 非等比变形）。
  void imageTrackPreservesAspectAtAnchor()
  {
    QImage canvas(200, 400, QImage::Format_ARGB32_Premultiplied);
    canvas.fill(Qt::white);
    ImageTrack track(QStringLiteral("岩心照片"), 110.0);
    QImage photo(100, 50, QImage::Format_RGB32); // 2:1 横图
    photo.fill(qRgb(30, 60, 200));
    ImageDepthItem it;
    it.topDepth = it.bottomDepth = 1000.0f;
    it.pixmap = QPixmap::fromImage(photo);
    track.setItems({it});

    {
      QPainter p(&canvas);
      // 视窗 800~1200m（pxPerMeter=1.0）→ 锚深 1000m 落在画布正中 y=200。
      track.paintBody(p, QRectF(0, 0, 110, 400), 800.0, 1200.0, 1.0);
    }

    const auto isPhoto = [&canvas](int x, int y) {
      const QColor c = canvas.pixelColor(x, y);
      return c.blue() > 150 && c.red() < 100;
    };
    int top = -1, bot = -1;
    for (int y = 0; y < canvas.height(); ++y)
    {
      if (!isPhoto(55, y)) continue;
      if (top < 0) top = y;
      bot = y;
    }
    QVERIFY(top >= 0);
    // tw=106 → 等比高 106*50/100=53px；锚深居中 → 中心 ~y200。
    QVERIFY(std::abs((bot - top + 1) - 53) <= 2);
    QVERIFY(std::abs((top + bot) / 2.0 - 200.0) <= 2.0);
  }

  // 图片道等比渲染：超高（窄长）照片封顶 4 倍道宽并按比缩窄，
  // 防止单张照片吃掉整道；宽度收缩后仍居中于道内。
  void imageTrackCapsTallPhoto()
  {
    QImage canvas(200, 400, QImage::Format_ARGB32_Premultiplied);
    canvas.fill(Qt::white);
    ImageTrack track(QStringLiteral("岩心照片"), 110.0);
    QImage photo(50, 400, QImage::Format_RGB32); // 1:8 竖图
    photo.fill(qRgb(200, 40, 40));
    ImageDepthItem it;
    it.topDepth = it.bottomDepth = 1000.0f;
    it.pixmap = QPixmap::fromImage(photo);
    track.setItems({it});

    {
      QPainter p(&canvas);
      track.paintBody(p, QRectF(0, 0, 110, 400), 800.0, 1200.0, 1.0);
    }

    const auto isPhoto = [&canvas](int x, int y) {
      const QColor c = canvas.pixelColor(x, y);
      return c.red() > 150 && c.blue() < 100;
    };
    // 等比高 848px > 4×106=424 → 高 424（画布外裁切），宽缩到 ~53px：
    // 道左缘 x=10 处锚深行应为白色（宽度收缩后居中），中心 x=55 为照片色。
    QVERIFY(isPhoto(55, 200));
    QVERIFY(!isPhoto(10, 200));
    QVERIFY(!isPhoto(100, 200));
  }


  // 渲染环境钉死（fe7f226 同款）：vendor 字体 + Fusion + 浅色 palette——
  // 黄金图跨机器可复现的前提（本 wave 前缺此钉死，跨机色差 10-66/255
  // 超 22 容差；基线图随本提交在钉死环境重生成）。
  void initTestCase() { PaleoTheme::pinRenderEnvironment(); }

  // ---- D4.1 国际年代色标 ----
  void testChronostratCounts()
  {
    const QStringList systems = ChronostratColors::systems();
    const QStringList series = ChronostratColors::allSeries();
    QVERIFY(systems.size() >= 14);
    QVERIFY(series.size() >= 34);
    // 合计 ≥40 分色单元
    QVERIFY(systems.size() + series.size() >= 40);
    // 每系至少一统且颜色合法
    for (const QString &sys : systems)
    {
      QVERIFY(!ChronostratColors::seriesOfSystem(sys).isEmpty());
      QVERIFY(ChronostratColors::systemColor(sys).isValid());
    }
    for (const QString &ser : series)
      QVERIFY(ChronostratColors::seriesColor(ser).isValid());
    // 未识别 = 中性灰（不臆造）
    QCOMPARE(ChronostratColors::systemColor(QStringLiteral("某某系")), QColor(QStringLiteral("#ECEFF1")));
  }

  void testChronostratFormationLookup()
  {
    QString sys, ser;
    ChronostratColors::lookupByFormation(QStringLiteral("珠江组"), &sys, &ser);
    QCOMPARE(sys, QStringLiteral("新近系"));
    QCOMPARE(ser, QStringLiteral("早中新统"));

    ChronostratColors::lookupByFormation(QStringLiteral("文昌组"), &sys, &ser);
    QCOMPARE(sys, QStringLiteral("古近系"));

    // 未登记名：通用系名后缀回退
    ChronostratColors::lookupByFormation(QStringLiteral("侏罗系XX段"), &sys, &ser);
    QCOMPARE(sys, QStringLiteral("侏罗系"));

    // 完全未识别 → 空（程序不猜）
    ChronostratColors::lookupByFormation(QStringLiteral("A"), &sys, &ser);
    QVERIFY(sys.isEmpty());

    // 系→统反查（指派对话框级联）
    QCOMPARE(ChronostratColors::systemForSeries(QStringLiteral("上新统")), QStringLiteral("新近系"));
    QCOMPARE(ChronostratColors::systemForSeries(QStringLiteral("更新统")), QStringLiteral("第四系"));
    QCOMPARE(ChronostratColors::systemForSeries(QStringLiteral("早中新统")), QStringLiteral("新近系"));
  }

  // ---- D4.2 花纹库 ≥30 ----
  void testPatternCatalogCount()
  {
    QVERIFY(PatternCatalog::lithologyPatternCount() >= 30);
    const auto &defs = PatternCatalog::lithologyPatterns();
    QSet<QString> keys;
    QSet<QString> categories;
    for (const auto &d : defs)
    {
      keys.insert(d.key);
      categories.insert(d.category);
      QVERIFY(d.bg.isValid());
      QVERIFY(d.fg.isValid());
    }
    QCOMPARE(keys.size(), defs.size()); // key 唯一
    QVERIFY(categories.size() >= 6);    // 碎屑/碳酸/蒸发/有机/火成/其他
    QVERIFY(categories.contains(QStringLiteral("蒸发岩")));
    QVERIFY(categories.contains(QStringLiteral("火成岩")));
  }

  void testPatternLookupAndPixmaps()
  {
    struct
    {
      const char *name;
      const char *expectedKey;
    } cases[] = {
        {"细砂岩", "fine_sandstone"}, {"白云质灰岩", "dolomitic_limestone"},
        {"石膏层", "gypsum"}, {"油页岩", "oil_shale"}, {"玄武岩", "basalt"},
        {"鲕粒灰岩", "oolitic_limestone"}, {"礁灰岩", "reef_limestone"}, {"凝灰岩", "tuff"},
        {"硬石膏", "anhydrite"}, {"磷块岩", "phosphorite"}};
    for (const auto &c : cases)
    {
      PatternDef def;
      QVERIFY2(PatternCatalog::lookupLithology(QString::fromUtf8(c.name), &def), c.name);
      QCOMPARE(def.key, QString::fromUtf8(c.expectedKey));
      const QPixmap pm = PatternCatalog::createLithoPattern(def.key, def.bg, def.fg);
      QVERIFY(!pm.isNull());
      QCOMPARE(pm.width(), 16);
    }
    // 最长关键词匹配：泥质砂岩 优先于 砂岩/泥岩
    PatternDef def;
    QVERIFY(PatternCatalog::lookupLithology(QStringLiteral("泥质砂岩"), &def));
    QCOMPARE(def.key, QStringLiteral("argillaceous_sandstone"));
    // 完全未命中
    QVERIFY(!PatternCatalog::lookupLithology(QStringLiteral("???"), nullptr));

    // Factory 集成：30+ 种经 LithologyPatternFactory 出纹理刷
    const QBrush b = LithologyPatternFactory::getBrush(QStringLiteral("油页岩"));
    QCOMPARE(b.style(), Qt::TexturePattern);
    QVERIFY(!b.texture().isNull());
  }

  // ---- D4.3 相名→花纹 JSON 映射 ----
  void testFaciesJsonMap()
  {
    // 内置映射命中
    QCOMPARE(PatternCatalog::faciesPatternKey(QStringLiteral("河口坝")), QStringLiteral("mouth_bar"));
    QCOMPARE(PatternCatalog::faciesPatternKey(QStringLiteral("颗粒滩")), QStringLiteral("shoal_grainstone"));
    // 未映射名 → 空（走 Factory 旧 if-else 兜底）
    QVERIFY(PatternCatalog::faciesPatternKey(QStringLiteral("未知相")).isEmpty());
    // 内置资源文件与代码同源
    QFile res(QStringLiteral(PATTERNS_JSON_PATH));
    QVERIFY(res.exists());
    QVERIFY(res.open(QIODevice::ReadOnly));
    const auto doc = QJsonDocument::fromJson(res.readAll());
    QVERIFY(doc.isObject());
    QVERIFY(doc.object().size() >= 10);
    QCOMPARE(doc.object().value(QStringLiteral("河口坝")).toString(), QStringLiteral("mouth_bar"));
  }

  void testUserFaciesMapOverride()
  {
    // 用户覆盖文件（QStandardPaths 沙箱内）
    const QString path = PatternCatalog::userFaciesMapPath();
    QDir().mkpath(QFileInfo(path).path());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write("{\"自定义微相\": \"basalt\"}");
    f.close();

    PatternCatalog::reloadFaciesMap();
    QCOMPARE(PatternCatalog::faciesPatternKey(QStringLiteral("自定义微相")), QStringLiteral("basalt"));
    // 用户条目不冲掉内置
    QCOMPARE(PatternCatalog::faciesPatternKey(QStringLiteral("河口坝")), QStringLiteral("mouth_bar"));

    // 清理
    QFile::remove(path);
    PatternCatalog::reloadFaciesMap();
    QVERIFY(PatternCatalog::faciesPatternKey(QStringLiteral("自定义微相")).isEmpty());
  }

  // ---- D4.4 自动图例 ----
  void testLegendCollect()
  {
    const ComprehensiveWellData d = syntheticWell();
    WellCompositeCanvas canvas;
    canvas.resize(900, 600);
    auto curveTrack = std::make_shared<CurveTrack>(QStringLiteral("测井"), 180.0);
    curveTrack->addCurve(d.continuousCurves.first());
    canvas.addTrack(curveTrack);

    const auto entries = LegendGenerator::collect(d, canvas.tracks());
    QVERIFY(entries.size() >= 5); // 3 岩性 + 1 微相 + 1 曲线 + 1 标志层
    bool hasCurve = false, hasLitho = false, hasMarker = false;
    for (const auto &e : entries)
    {
      if (e.symbol == QStringLiteral("GR"))
      {
        hasCurve = true;
        QVERIFY(e.isLine);
        QVERIFY(e.detail.contains(QStringLiteral("API")));
      }
      if (e.symbol == QStringLiteral("细砂岩"))
        hasLitho = true;
      if (e.symbol == QStringLiteral("T35"))
        hasMarker = true;
    }
    QVERIFY(hasCurve);
    QVERIFY(hasLitho);
    QVERIFY(hasMarker);

    const QStringList lines = LegendGenerator::textLines(entries);
    QVERIFY(lines.join(QLatin1Char('|')).contains(QStringLiteral("GR\t20~120 API")));
  }

  void testLegendPaintSmoke()
  {
    const ComprehensiveWellData d = syntheticWell();
    const auto entries = LegendGenerator::collect(d, {});
    QImage img(500, 160, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::white);
    QPainter p(&img);
    ExportEngine::applyExportRenderHints(p);
    const qreal used = LegendGenerator::paint(p, QRectF(4, 4, 492, 152), entries);
    p.end();
    QVERIFY(used > 0);
    QVERIFY(!img.isNull());
  }

  // ---- D.10 图例超 2×7 条不再静默 break 丢行 ----
  void testLegendPaintKeepsAllRows()
  {
    QList<LegendGenerator::LegendEntry> entries;
    for (int i = 0; i < 20; ++i)
    {
      LegendGenerator::LegendEntry e;
      e.symbol = QStringLiteral("岩性%1").arg(i);
      e.detail = QStringLiteral("岩性");
      e.swatch = QColor(QStringLiteral("#FFE082"));
      entries << e;
    }
    QImage img(600, 160, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::white);
    QPainter p(&img);
    ExportEngine::applyExportRenderHints(p);
    const qreal used = LegendGenerator::paint(p, QRectF(4, 4, 492, 152), entries);
    p.end();
    QVERIFY(used > 0);

    // 第 15 条起落在第三列（左缘 + 2/3 宽）：旧实现 col>=2 静默 break，该
    // 区域全白；新实现按列数自适应，必须着墨（色块/文字）。
    const int x0 = 4 + 2 * (492 / 3);
    bool ink = false;
    for (int y = 4; y < 156 && !ink; ++y)
      for (int x = x0; x < 496 && !ink; ++x)
        if (img.pixelColor(x, y) != QColor(Qt::white))
          ink = true;
    QVERIFY2(ink, "third legend column blank: entries beyond 2x7 silently dropped");
  }

  // ---- D.7 纹理画刷缓存：同参复用同一 tile，映射重载后失效 ----
  void testPatternBrushCacheReuse()
  {
    // 从干净态开始，键数断言不依赖其它用例的调用史
    clearPatternBrushCache();
    QCOMPARE(patternBrushCacheKeyCount(), 0);

    const QColor unique(QStringLiteral("#123456"));
    const QBrush b1 = LithologyPatternFactory::getBrush(QStringLiteral("细砂岩"), unique);
    QCOMPARE(b1.style(), Qt::TexturePattern);
    QVERIFY(!b1.texture().isNull());
    QCOMPARE(patternBrushCacheKeyCount(), 1);

    // 同参再取：命中缓存，键数不增（重绘不再逐段重造 tile）
    const QBrush b2 = LithologyPatternFactory::getBrush(QStringLiteral("细砂岩"), unique);
    QVERIFY(!b2.texture().isNull());
    QCOMPARE(patternBrushCacheKeyCount(), 1);

    // 换底色 → 另一条缓存键（不复用异色 tile）
    const QBrush b3 = LithologyPatternFactory::getBrush(QStringLiteral("细砂岩"),
                                                        QColor(QStringLiteral("#654321")));
    QVERIFY(!b3.texture().isNull());
    QCOMPARE(patternBrushCacheKeyCount(), 2);

    // 词表未命中的兜底分支同样进缓存
    const QBrush b4 = LithologyPatternFactory::getBrush(QStringLiteral("未知岩性"));
    QVERIFY(!b4.texture().isNull());
    QCOMPARE(patternBrushCacheKeyCount(), 3);

    // 相名→花纹映射重载后缓存显式失效（缓存键不随映射换，防陈旧 tile）
    PatternCatalog::reloadFaciesMap();
    QCOMPARE(patternBrushCacheKeyCount(), 0);
  }

  // ---- D4.5/D4.6/D4.7 导出 ----
  void testExportPng()
  {
    QTemporaryDir dir;
    WellCompositePanel panel;
    panel.setProjectName(QStringLiteral("ExportPngCase"));
    QCOMPARE(panel.projectName(), QStringLiteral("ExportPngCase"));
    panel.resize(900, 600);
    panel.show();
    QApplication::processEvents();
    QVERIFY(panel.loadLasCurves(QStringLiteral("SYN-1"),
                                syntheticWell().continuousCurves,
                                syntheticWell().formationIntervals));

    ExportEngine::Options opt;
    opt.topDepth = 1000.0;
    opt.bottomDepth = 1400.0;
    opt.dpi = 300;
    opt.scaleRatio = QStringLiteral("1:500");
    opt.wellName = QStringLiteral("SYN-1");
    const QString path = dir.path() + QStringLiteral("/export.png");
    QString err;
    const QImage img = ExportEngine::renderToImage(*panel.canvas(), panel.currentData(), opt, &err);
    QVERIFY2(!img.isNull(), qPrintable(err));
    QVERIFY(img.save(path));
    QVERIFY(QFile(path).size() > 10000); // 300dpi 等效位图非平凡
    QVERIFY(img.height() > 1000);        // 400m @ ~23.6px/m ≈ 9400+（封顶前）或封顶值
  }

  void testExportPdf()
  {
    QTemporaryDir dir;
    WellCompositePanel panel;
    panel.setProjectName(QStringLiteral("ExportPdfCase"));
    panel.resize(900, 600);
    panel.show();
    QApplication::processEvents();
    const auto d = syntheticWell();
    QVERIFY(panel.loadLasCurves(QStringLiteral("SYN-1"), d.continuousCurves, d.formationIntervals));

    ExportEngine::Options opt;
    opt.topDepth = 1000.0;
    opt.bottomDepth = 1400.0;
    opt.scaleRatio = QStringLiteral("1:1000");
    opt.dpi = 300;
    opt.metersPerPage = 120.0; // D4.8 分页策略：2 页
    opt.wellName = QStringLiteral("SYN-1");
    opt.projectName = QStringLiteral("黄金图测试");

    const QString path = dir.path() + QStringLiteral("/export.pdf");
    const QString err = ExportEngine::exportCanvas(*panel.canvas(), panel.currentData(),
                                                   ExportEngine::Format::Pdf, path, opt);
    QVERIFY2(err.isEmpty(), qPrintable(err));

    // PDF 头 + 多页（/Type /Page 出现次数 ≥ 2）
    QFile f(path);
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QByteArray bytes = f.readAll();
    QVERIFY(bytes.startsWith("%PDF"));
    const int pageBreaks = bytes.count("/Type /Page");
    QVERIFY(pageBreaks >= 2);
    // 页眉四要素（文本流内）
    QVERIFY(bytes.contains("SYN-1"));
  }

  void testExportSvg()
  {
    QTemporaryDir dir;
    WellCompositePanel panel;
    panel.setProjectName(QStringLiteral("ExportSvgCase"));
    panel.resize(900, 600);
    panel.show();
    QApplication::processEvents();
    const auto d = syntheticWell();
    QVERIFY(panel.loadLasCurves(QStringLiteral("SYN-1"), d.continuousCurves, d.formationIntervals));

    ExportEngine::Options opt;
    opt.topDepth = 1000.0;
    opt.bottomDepth = 1400.0;
    opt.includeLegend = false;
    opt.wellName = QStringLiteral("SYN-1");
    const QString path = dir.path() + QStringLiteral("/export.svg");
    const QString err = ExportEngine::exportCanvas(*panel.canvas(), panel.currentData(),
                                                   ExportEngine::Format::Svg, path, opt);
    QVERIFY2(err.isEmpty(), qPrintable(err));
    QFile f(path);
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QByteArray bytes = f.readAll();
    QVERIFY(bytes.contains("<svg"));
  }

  void testExportSkipsNoPrint()
  {
    WellCompositePanel panel;
    panel.setProjectName(QStringLiteral("SkipNoPrintCase"));
    panel.resize(900, 600);
    panel.show();
    QApplication::processEvents();
    const auto d = syntheticWell();
    QVERIFY(panel.loadLasCurves(QStringLiteral("SYN-1"), d.continuousCurves, d.formationIntervals));

    // 全部道关打印 → 拒绝导出并给原因
    for (const auto &t : panel.canvas()->tracks())
      t->setPrintIncluded(false);
    WellCompositeStore::clearSessionTracks(panel.projectName(), panel.wellName()); // 不污染后续
    ExportEngine::Options opt;
    opt.topDepth = 1000.0;
    opt.bottomDepth = 1400.0;
    const QString err = ExportEngine::exportCanvas(*panel.canvas(), panel.currentData(),
                                                   ExportEngine::Format::Pdf,
                                                   QStringLiteral("/tmp/never.pdf"), opt);
    QVERIFY(!err.isEmpty());
    QVERIFY(err.contains(QStringLiteral("无可导出的道")));
  }

  void testExportHeaderAndPreview()
  {
    ExportEngine::Options opt;
    opt.wellName = QStringLiteral("W-77");
    opt.projectName = QStringLiteral("P");
    opt.scaleRatio = QStringLiteral("1:500");
    const QStringList lines = ExportEngine::headerLines(opt);
    QCOMPARE(lines.size(), 4);
    QVERIFY(lines.at(0).contains(QStringLiteral("W-77")));
    QVERIFY(lines.at(2).contains(QStringLiteral("日期")));
    QVERIFY(lines.at(3).contains(QStringLiteral("1:500")));

    // D4.9 预览（整井快览定高）
    WellCompositePanel panel;
    panel.setProjectName(QStringLiteral("PreviewCase"));
    panel.resize(900, 600);
    panel.show();
    QApplication::processEvents();
    const auto d = syntheticWell();
    QVERIFY(panel.loadLasCurves(QStringLiteral("SYN-1"), d.continuousCurves, d.formationIntervals));
    for (const auto &t : panel.canvas()->tracks())
      qInfo() << "  t:" << t->title() << t->isVisible() << t->isPrintIncluded();
    const QImage preview = ExportEngine::renderPreview(*panel.canvas(), panel.currentData(), 320);
    QVERIFY(!preview.isNull());
    QCOMPARE(preview.height(), 320);
  }

  // UIV-12：超高柱状图折减后的比例尺必须与图头一致，不得仍印用户选定 1:N。
  void testExportScaleRatioMatchesClampedHeight()
  {
    ExportEngine::Options opt;
    opt.scaleRatio = QStringLiteral("1:50");
    opt.dpi = 300;
    opt.topDepth = 0.0;
    opt.bottomDepth = 5000.0; // 1:50 @300dpi 远超 16384px
    const double reserved = 24.0 + 72.0 + 150.0;
    bool clamped = false;
    const QString resolved =
        ExportEngine::resolvedScaleRatio(opt, opt.bottomDepth - opt.topDepth,
                                         reserved, &clamped);
    QVERIFY(clamped);
    QVERIFY(resolved.contains(QStringLiteral("已按高度上限折减")));
    QVERIFY(!resolved.startsWith(QStringLiteral("1:50（")) &&
            resolved != QStringLiteral("1:50"));
    opt.scaleRatio = resolved;
    const QStringList lines = ExportEngine::headerLines(opt);
    QCOMPARE(lines.size(), 4);
    QVERIFY(lines.at(3).contains(resolved));
    QVERIFY(!lines.at(3).contains(QStringLiteral("1:50")));
  }

  // ---- D4.10 导出预设持久化 ----
  void testExportPresets()
  {
    QTemporaryDir dir;
    const QString src = dir.path() + QStringLiteral("/well.xml");
    WellCompositeStore store(src);
    QVERIFY(store.load());

    QList<ExportPreset> presets;
    ExportPreset p;
    p.name = QStringLiteral("汇报版");
    p.format = QStringLiteral("pdf");
    p.scaleRatio = QStringLiteral("1:200");
    p.dpi = 600;
    presets << p;
    store.setExportPresets(presets);
    QVERIFY(store.save());

    WellCompositeStore reread(src);
    QVERIFY(reread.load());
    QCOMPARE(reread.exportPresets().size(), 1);
    QCOMPARE(reread.exportPresets().first().name, QStringLiteral("汇报版"));
    QCOMPARE(reread.exportPresets().first().dpi, 600);
  }

  // ---- D4.11/D4.12 网格与双渲染参数 ----
  void testGridDensityAndExportPens()
  {
    CurveTrack t(QStringLiteral("测井"), 170.0);
    CurveData c;
    c.name = QStringLiteral("GR");
    c.penWidth = 1.0f;
    c.depths = {1000.0f, 1001.0f};
    c.values = {50.0f, 60.0f};
    t.addCurve(c);

    t.setShowGrid(false);
    QVERIFY(!t.showGrid());
    t.setGridDensity(3);
    QCOMPARE(t.gridDensity(), 3);
    t.setGridDensity(9);
    QCOMPARE(t.gridDensity(), 3); // 夹 [0,3]
    t.setGridDensity(-1);
    QCOMPARE(t.gridDensity(), 0);

    // D4.12：导出档抗锯齿 hints
    QImage img(100, 100, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::white);
    QPainter p(&img);
    ExportEngine::applyExportRenderHints(p);
    QVERIFY(p.testRenderHint(QPainter::Antialiasing));
    QVERIFY(p.testRenderHint(QPainter::TextAntialiasing));
    p.end();
  }

  void captureTokenPaperEvidence()
  {
    if (qEnvironmentVariable("PALEO_VISUAL_CAPTURE").isEmpty())
      QSKIP("Optional native geological paper evidence");
    const auto d = syntheticWell();
    WellCompositePanel panel;
    panel.setProjectName("VisualPaper");
    QVERIFY(panel.loadLasCurves(d.wellName, d.continuousCurves, d.formationIntervals));
    auto litho = std::make_shared<LithologyTrack>(QStringLiteral("岩性"), 80.0);
    litho->setIntervals(d.lithologyIntervals);
    panel.canvas()->addTrack(litho);
    auto facies = std::make_shared<FaciesCompoundTrack>(QStringLiteral("沉积相"), 180.0);
    facies->setIntervals(d.faciesIntervals);
    panel.canvas()->addTrack(facies);
    panel.canvas()->setMarkerLines(d.standardHorizons);
    panel.canvas()->setScaleRatio(QStringLiteral("自适应"));
    QVERIFY(paleo::tests::captureVisual(&panel, "well-paper", QSize(1200, 700)));
  }

  // ---- D8.2 黄金图像素抽样 ----
  void testGoldenImageSampling()
  {
    const QString goldenDir = QStringLiteral(WELLGOLDEN_DIR);
    WellCompositePanel panel;
    panel.setProjectName(QStringLiteral("GoldenCase"));
    panel.resize(900, 600);
    panel.show();
    QApplication::processEvents();
    const auto d = syntheticWell();
    QVERIFY(panel.loadLasCurves(QStringLiteral("SYN-1"), d.continuousCurves, d.formationIntervals));
    // 岩性道补充（loadLasCurves 不装岩性）
    auto litho = std::make_shared<LithologyTrack>(QStringLiteral("岩性"), 80.0);
    litho->setIntervals(d.lithologyIntervals);
    panel.canvas()->addTrack(litho);
    panel.canvas()->setMarkerLines(d.standardHorizons);
    panel.canvas()->setScaleRatio(QStringLiteral("自适应"));
    QApplication::processEvents();

    QImage img(900, 600, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::white);
    panel.render(&img);

    // #151：测试绝不写源码树。基线缺失即红；PALEO_UPDATE_GOLDEN=1 时把当前
    // 渲染写到构建目录 golden-out/，由人工审阅后复制进 tests/golden/。
    const QString goldenPath = goldenDir + QStringLiteral("/golden_syn_full.png");
    const QString outDir = QStringLiteral(QT_TESTCASE_BUILDDIR) + QStringLiteral("/golden-out");
    if (qEnvironmentVariableIntValue("PALEO_UPDATE_GOLDEN") == 1)
    {
      QDir().mkpath(outDir);
      const QString outPath = outDir + QStringLiteral("/golden_syn_full.png");
      QVERIFY(img.save(outPath));
      qInfo().noquote() << "PALEO_UPDATE_GOLDEN: 当前渲染已写入" << outPath
                        << "——审阅后复制到" << goldenPath;
    }
    if (!QFile::exists(goldenPath))
      QFAIL(qPrintable(QStringLiteral("golden missing: %1; run with PALEO_UPDATE_GOLDEN=1 "
                                      "to regenerate into %2").arg(goldenPath, outDir)));

    QImage golden(goldenPath);
    QVERIFY(!golden.isNull());
    // 像素抽样：8x6 网格中心色，均值比对抗 AA/字体差异（每点 7x7 均值）
    const auto sampleAt = [](const QImage &image, int x, int y) {
      long r = 0, g = 0, b = 0;
      const int half = 3;
      int n = 0;
      for (int dy = -half; dy <= half; ++dy)
        for (int dx = -half; dx <= half; ++dx)
        {
          const QColor c = image.pixelColor(qBound(0, x + dx, image.width() - 1),
                                            qBound(0, y + dy, image.height() - 1));
          r += c.red();
          g += c.green();
          b += c.blue();
          ++n;
        }
      return QColor(r / n, g / n, b / n);
    };

    int diffs = 0;
    const int total = 8 * 6;
    QStringList diffDetail; // 诊断输出：超容差点的网格坐标与两侧均值色
    for (int gy = 0; gy < 6; ++gy)
    {
      for (int gx = 0; gx < 8; ++gx)
      {
        const int x = gx * golden.width() / 8 + golden.width() / 16;
        const int y = gy * golden.height() / 6 + golden.height() / 16;
        const QColor a = sampleAt(golden, x, y);
        const QColor b = sampleAt(img, x, y);
        // 大色块均值容差：22/255（抗 AA 与光栅化差异）
        if (std::abs(a.red() - b.red()) > 22 || std::abs(a.green() - b.green()) > 22 ||
            std::abs(a.blue() - b.blue()) > 22)
        {
          ++diffs;
          diffDetail << QStringLiteral("gx=%1 gy=%2 golden=%3 cur=%4")
                            .arg(QString::number(gx), QString::number(gy), a.name(), b.name());
        }
      }
    }
    // #475：结构化明细行（无论过否，只要有超差点就打）——CI 红项分诊
    //（tools/ci_triage_reds.py）grep 本行做 golden 预算核数（只缩不涨：
    // over=N 超登记值即分诊红），GOLDEN-DIFF 保留坐标/色值供人工定位。
    if (diffs > 0)
      qInfo().noquote() << QStringLiteral("GOLDEN-SUMMARY over=%1/%2 tolerance=4")
                                .arg(QString::number(diffs), QString::number(total));
    if (diffs > 4)
    {
      qInfo() << "GOLDEN-DIFF" << diffDetail.join(QStringLiteral(", "));
      // 失败现场落到构建目录（CI 作 artifact 上传）：当前渲染 + 逐像素差分图，
      // 便于判断是渲染回归还是有意的视觉变更（后者用 PALEO_UPDATE_GOLDEN 更新基线）。
      QDir().mkpath(outDir);
      img.save(outDir + QStringLiteral("/golden_syn_full.actual.png"));
      const int w = qMin(img.width(), golden.width());
      const int h = qMin(img.height(), golden.height());
      QImage diff(w, h, QImage::Format_RGB32);
      for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
          const QColor a = golden.pixelColor(x, y);
          const QColor b = img.pixelColor(x, y);
          diff.setPixelColor(x, y, QColor(std::abs(a.red() - b.red()),
                                          std::abs(a.green() - b.green()),
                                          std::abs(a.blue() - b.blue())));
        }
      diff.save(outDir + QStringLiteral("/golden_syn_full.diff.png"));
      qInfo().noquote() << "GOLDEN-OUT" << outDir;
    }
    // ≥ 44/48 抽样点稳定一致（允许 4 个网格点跨文字/线条）
    QVERIFY2(diffs <= 4, qPrintable(QStringLiteral("%1/48 抽样点超容差").arg(diffs)));
  }

  // ---- D7.4 高对比 + D6.5 TWT 副列 ----
  void testHighContrastAndTwt()
  {
    WellCompositeCanvas canvas;
    auto ruler = std::make_shared<DepthScaleTrack>(64.0);
    canvas.addTrack(ruler);

    // TWT 副刻度
    QVector<QPair<double, QString>> twt = {{1050.0, QStringLiteral("880ms")}};
    canvas.setTwtLabels(twt);
    QCOMPARE(ruler->twtLabels().size(), 1);

    // 高对比传播
    canvas.setHighContrast(true);
    QVERIFY(ruler->highContrast());
    canvas.setHighContrast(false);
    QVERIFY(!ruler->highContrast());

    // 绘制冒烟
    QImage img(64, 300, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::white);
    QPainter p(&img);
    canvas.setDepthRange(1000.0, 1400.0);
    ruler->paintBody(p, QRectF(0, 0, 64, 300), 1000.0, 1400.0, 0.75);
    p.end();
    QVERIFY(!img.isNull());
  }
};

int main(int argc, char *argv[])
{
  if (!QgisRuntime::initialize(QStringLiteral("/usr")))
  {
    qFatal("QgisRuntime::initialize failed");
    return 1;
  }
  TestWellCompositeVisual tc;
  const int rc = QTest::qExec(&tc, argc, argv);
  QgisRuntime::shutdown();
  return rc;
}

#include "tst_wellcomposite_visual.moc"
