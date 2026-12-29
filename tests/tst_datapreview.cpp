#include <QtTest>
#ifdef _WIN32 // 编译器原生宏（Q_OS_WIN 要等 QtTest 引入 qglobal 后才有）
#include <windows.h>
#endif
#include <QSignalSpy>
#include <QCryptographicHash>
#include <QPointer>
#include <QUuid>
#include <QTemporaryDir>

#include "helpers/previewfixture.h"
#include "helpers/visualcapture.h"
#include "../src/catalog/datacatalog.h"
#include "../src/io/dataimportservice.h"
#include "../src/metadata/layermanifest.h"
#include "../src/metadata/paleoprojectstore.h"
#include "../src/qgis/qgislayerservice.h"
#include "../src/qgis/qgisprojectservice.h"
#include "../src/qgis/qgisruntime.h"
#include "../src/services/paleotaskservice.h"
#include "../src/services/synctaskexecutor.h"
#include "../src/workflow/wellfaciesworkflow.h"
#include "../src/ui/datapreview/datapreviewtabs.h"
#include "../src/ui/datapreview/previewsectionpanel.h"
#include "../src/ui/paleotheme.h"
#include "../src/ui/wellcomposite/wellcompositepanel.h"
#include "../src/ui/wellcomposite/editsession.h"
#include <QMessageBox>
#include "../src/ui/decorations/paleodecorations.h"
#include <qgsmapcanvas.h>
#include <qgsrubberband.h>
#include <qgsvectorlayer.h>
#include <qgsrasterlayer.h>
#include <qgsmapsettings.h>
#include <qgsmaprenderercustompainterjob.h>
#include <qgsrectangle.h>
#include <qgscategorizedsymbolrenderer.h>
#include <QStackedWidget>

#include <QComboBox>
#include <QLabel>
#include <QGraphicsPixmapItem>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QPdfDocument>
#include <QPdfView>
#include <QPushButton>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QTabWidget>
#include <QTableWidget>
#include <QToolButton>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <cmath>
#include <QtEndian>

// plan §4 数据页预览标签：重选聚焦、可关闭、空态/失败/外链缺失文案、
// 九类资产各自的面板内容、well_head 高亮信号、horizon 在地图上显示信号。

using paleo::tests::preview::makeStack;
using paleo::tests::preview::fixture;
using paleo::tests::preview::stage;
using paleo::tests::preview::importAll;
using paleo::tests::preview::Imported;

class TestDataPreview : public QObject
{
  Q_OBJECT

private slots:
  void initTestCase() { QVERIFY(QgisRuntime::isInitialized()); }

  void emptyStateBeforeAnyTab();
  void reselectFocusesExistingTab();
  void closableTabsRestoreEmptyState();
  void wellHeadSelectionEmitsHighlight();
  void missingExternalSourceShowsState();
  void horizonTabOffersShowOnMap();
  void everyTypeOpensContent();
  void unregisteredMapFitsViewportOnResize();
  void wellLogPreviewShowsCuttingsLithologyTrack();
  void captureSynchronousLoadingState();
  void topsTimeColumnStaysBlank();
  void multiWellTabComboAndTitle();
  void otherAssetDoesNotChangeChosenWell();
  void loadingFailureAndRetryStates();
  void retryRebuildsAfterFix();
  void wellHeadShowsBottomAndTypeColumns();
  void topsTableShowsXYColumns();
  void timeDepthEmptyShowsNoTable();
  void horizonShowsRejectedAndCollisions();
  void seismicTabLabelsAndTieMarker();
  void seismicPreviewColorMapsRecolorImageAndLegend();
  void seismicDecodeRunsThroughTaskService();
  // UIV-02(#280)：体加载未完成的关标签 → 页销毁取消任务；迟到回调对已
  // 销毁 3D 面板的 QPointer 守卫早退（曾是对空 QPointer 解引用崩溃）。
  void seismicVolumeLoadCancelledOnTabClose();
  void seismicTieShowsReasonWithoutTd();
  void seismicDefaultsToTieWellInline();
  void tamperedExternalSourceShowsShaMismatch();
  void document_pdfRendersInTab();
  void officeFormatsUseOfflinePreview_data();
  void officeFormatsUseOfflinePreview();
  void officePreviewSelectsRawAndHistoricalVersions();
  void xml_compositeSheetDefaultsToChartAndSwitches();
  void versionSwitchRebuildKeepsUnsavedEditsOnCancel();
  void xml_workbookKeepsChartDefaultAndTableSwitch();
  void xml_genericAuxiliaryOffersDataList();
  void xml_malformedXmlShowsFailureState();
  void coordinateStatusMappingIsChinese();
  void unresolvedMultiWellTabShowsDeadEnd();
  void lasPreviewHasNoSingleCurveView();
  void wellCompositePanelConfiguratorWiresPreviewPanels();
  void surveyAreaOpensQgisCanvasAndEmitsShowOnMain();
  void surveyWellPointsNavigateAndDraggingDoesNot();
  void wellDeviationOpensWithTrajectoryCurveAndTable();
  void vdbExtendedPreviewsOpenAndCapture();

private:
  // 共享一次导入的夹具集（每个测试自建栈，互不污染）。
};

void TestDataPreview::emptyStateBeforeAnyTab()
{
  DataPreviewTabs pv;
  auto *empty = pv.findChild<QLabel *>(QStringLiteral("previewEmptyLabel"));
  QVERIFY(empty);
  QVERIFY(empty->isVisible() || !empty->isHidden()); // 未开标签时可见
  QCOMPARE(empty->text(), QStringLiteral("还没有打开的预览 — 从顶部导入数据，再在左侧列表选择一条数据"));
  QCOMPARE(pv.tabCount(), 0);
  QVERIFY(paleo::tests::captureVisual(&pv, QStringLiteral("preview-empty")));
}

void TestDataPreview::reselectFocusesExistingTab()
{
  QTemporaryDir tmp;
  auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
  QVERIFY(st != nullptr);
  const Imported ids = importAll(*st, tmp);
  QVERIFY(!ids.las.isEmpty());
  QVERIFY(!ids.td.isEmpty());

  QSignalSpy captions(st->preview.get(), &DataPreviewTabs::activePreviewCaptionChanged);
  st->preview->openAsset(ids.las);
  st->preview->openAsset(ids.td);
  QCOMPARE(st->preview->tabCount(), 2);
  auto *tabs = st->preview->findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs"));
  QVERIFY(tabs);
  // §4 标题：「文件名 · 井名」（过滤型标签带井后缀）。
  QCOMPARE(tabs->tabText(tabs->currentIndex()), QStringLiteral("A1_TD.dat · A1"));
  st->preview->openAsset(ids.las); // 重选 → 聚焦已有标签，不开新
  QCOMPARE(st->preview->tabCount(), 2);
  QCOMPARE(tabs->tabText(tabs->currentIndex()), QStringLiteral("A1.Las · A1"));

  const auto loadedVersion = st->importSvc->catalog()->currentVersion(ids.las);
  QVERIFY(!captions.isEmpty());
  const auto caption = captions.last();
  const QString expected = tabs->tabText(tabs->currentIndex());
  QCOMPARE(caption.at(0).toString(), loadedVersion.versionNumber > 0
      ? QStringLiteral("%1 · v%2").arg(expected).arg(loadedVersion.versionNumber) : expected);
  QCOMPARE(caption.at(1).toString(), loadedVersion.sourceUri);

  // 阶段 B 验收语义：切到时深再切回，标签仍在
  st->preview->openAsset(ids.td);
  QCOMPARE(tabs->tabText(tabs->currentIndex()), QStringLiteral("A1_TD.dat · A1"));
  st->preview->openAsset(ids.las);
  QCOMPARE(tabs->tabText(tabs->currentIndex()), QStringLiteral("A1.Las · A1"));
}

void TestDataPreview::closableTabsRestoreEmptyState()
{
  QTemporaryDir tmp;
  auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
  QVERIFY(st != nullptr);
  const Imported ids = importAll(*st, tmp);
  st->preview->openAsset(ids.las);
  st->preview->openAsset(ids.td);
  QCOMPARE(st->preview->tabCount(), 2);
  st->preview->closeAssetTab(ids.td);
  QCOMPARE(st->preview->tabCount(), 1);
  st->preview->closeAssetTab(ids.las);
  QCOMPARE(st->preview->tabCount(), 0);
  auto *empty = st->preview->findChild<QLabel *>(QStringLiteral("previewEmptyLabel"));
  QVERIFY(empty);
  QVERIFY(!empty->isHidden());
}

void TestDataPreview::wellHeadSelectionEmitsHighlight()
{
  QTemporaryDir tmp;
  auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
  QVERIFY(st != nullptr);
  const Imported ids = importAll(*st, tmp);
  QVERIFY(!ids.wellHead.isEmpty());
  QSignalSpy spy(st->preview.get(), &DataPreviewTabs::wellSelected);
  st->preview->openAsset(ids.wellHead);
  // §4：多井井位表未选井前不高亮；「井」下拉框选中 A1 才发信号。
  QCOMPARE(spy.count(), 0);
  auto *tabs = st->preview->findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs"));
  QWidget *page = tabs->widget(tabs->currentIndex());
  auto *combo = page->findChild<QComboBox *>(QStringLiteral("wellCombo"));
  QVERIFY2(combo, "multi-well well_head tab must carry its own 井 combo");
  const int idx = combo->findText(QStringLiteral("A1"));
  QVERIFY(idx >= 0);
  combo->setCurrentIndex(idx);
  QCOMPARE(spy.count(), 1);
  QCOMPARE(spy.at(0).at(0).toString(), QStringLiteral("well-A1"));
  st->preview->resize(1100, 700); st->preview->show(); QTest::qWait(100);
  const auto target = st->importSvc->catalog()->entityById("well-A2");
  QVERIFY(target.hasSurface);
  QPointer<QgsMapCanvas> oldCanvas = page->findChild<QgsMapCanvas *>("wellHeadMapCanvas");
  QVERIFY(oldCanvas);
  oldCanvas->setExtent(QgsRectangle(target.surfaceX - 50, target.surfaceY - 50, target.surfaceX + 50, target.surfaceY + 50));
  oldCanvas->refresh();
  const auto point = oldCanvas->mapSettings().mapToPixel().transform(target.surfaceX, target.surfaceY).toQPointF().toPoint();
  QTest::mouseClick(oldCanvas->viewport(), Qt::LeftButton, {}, point);
  QTRY_COMPARE(combo->currentData().toString(), QString("well-A2"));
  QVERIFY(oldCanvas.isNull()); // 导航重建正文，拾取工具不能继续引用旧画布。
  QCOMPARE(spy.last().first().toString(), QString("well-A2"));
  QCOMPARE(st->preview->tabCount(), 1);
}

void TestDataPreview::missingExternalSourceShowsState()
{
  QTemporaryDir tmp;
  auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
  QVERIFY(st != nullptr);
  const Imported ids = importAll(*st, tmp);
  QVERIFY(!ids.sgySource.isEmpty());
  QFile::remove(ids.sgySource); // 外链源消失
  st->preview->openAsset(ids.sgy);
  QVERIFY(st->preview->isMissingSourceState(ids.sgy));
}

void TestDataPreview::horizonTabOffersShowOnMap()
{
  QTemporaryDir tmp;
  auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
  QVERIFY(st != nullptr);
  const Imported ids = importAll(*st, tmp);
  QVERIFY(!ids.d61.isEmpty());
  QSignalSpy spy(st->preview.get(), &DataPreviewTabs::showHorizonOnMapRequested);
  st->preview->openAsset(ids.d61);
  auto *tabs = st->preview->findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs"));
  QWidget *page = tabs->widget(tabs->currentIndex());
  auto *btn = page->findChild<QPushButton *>(QStringLiteral("showOnMapBtn"));
  QVERIFY2(btn, "horizon tab must offer show-on-map");
  // T29：按钮带 layerId 身份（双向同步按它寻址）。
  QCOMPARE(btn->property("layerId").toString(), QStringLiteral("horizon.D61"));
  btn->click();
  QCOMPARE(spy.count(), 1);
  QCOMPARE(spy.at(0).at(0).toString(), QStringLiteral("horizon.D61"));
  // 点击只发意图——按钮态由 shell 回调（显示成功/可见性变化）驱动。
  QCOMPARE(btn->text(), QStringLiteral("在地图上显示"));

  // 双向同步（T29）：shell 报告已在地图上 → 按钮改名；图层树隐藏 → 跟随回退。
  st->preview->setHorizonOnMap(QStringLiteral("horizon.D61"), true);
  QCOMPARE(btn->text(), QStringLiteral("已在地图上"));
  QVERIFY(btn->property("onMap").toBool());
  st->preview->setHorizonOnMap(QStringLiteral("horizon.D61"), false);
  QCOMPARE(btn->text(), QStringLiteral("在地图上显示"));
  QVERIFY(!btn->property("onMap").toBool());
  // 其它 layerId 不误伤。
  st->preview->setHorizonOnMap(QStringLiteral("horizon.D62"), true);
  QCOMPARE(btn->text(), QStringLiteral("在地图上显示"));

  // 层位预览内嵌 QGIS 画布：派生栅格以私有图层显示，不进项目图层树。
  auto *hzCanvas = page->findChild<QgsMapCanvas *>(QStringLiteral("horizonMapCanvas"));
  QVERIFY2(hzCanvas, "horizon preview must embed a map canvas for the derived raster");
  QVERIFY(!hzCanvas->layers().isEmpty());
  // 私有图层不注册进 QgsProject——预览不污染主图实例表。
  QVERIFY(st->projectSvc.project() == nullptr ||
          !st->projectSvc.project()->mapLayers().contains(hzCanvas->layers().first()->id()));

  // 回归断言（QGIS Continuous shader 不 classify 时 shade() 全空 → 画布
  // 纯白）：画布实际渲出的非白像素必须显著多于零（栅格数据 + 装饰）。
  st->preview->resize(1100, 700);
  st->preview->show();
  QTest::qWait(300); // 等 singleShot 缩放到图层范围 + 首帧刷新
  hzCanvas->refresh();
  QTest::qWait(500);
  const QImage img = hzCanvas->grab().toImage();
  int nonWhite = 0;
  for (int y = 0; y < img.height(); ++y)
    for (int x = 0; x < img.width(); ++x)
      if (img.pixel(x, y) != qRgb(255, 255, 255))
        ++nonWhite;
  QVERIFY2(nonWhite > 5000,
           qPrintable(QStringLiteral("horizon canvas rendered blank "
                                     "(nonWhite=%1)").arg(nonWhite)));
}

void TestDataPreview::wellLogPreviewShowsCuttingsLithologyTrack()
{
  QTemporaryDir tmp;
  // #1170 后无执行器的 requestLas 立即失败；同步执行器仍走生产终态排队链。
  paleo::tasks::SyncTaskExecutor tasks;
  auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
  QVERIFY(st != nullptr);
  st->preview->setTaskService(&tasks);
  const Imported ids = importAll(*st, tmp);
  DataCatalog *cat = st->importSvc->catalog();
  QVERIFY(cat);
  const QStringList wells = cat->wellsMatchingName(QStringLiteral("A1"));
  QCOMPARE(wells.size(), 1);

  const QString csv = tmp.filePath(QStringLiteral("A1岩屑录井数据.csv"));
  QFile file(csv);
  QVERIFY(file.open(QIODevice::WriteOnly));
  file.write("顶深,底深,岩性,描述\n1000,1012,细砂岩,A1岩屑\n1012,1030,泥岩,\n");
  file.close();

  QString error;
  CatalogAsset asset;
  asset.id = cat->nextAssetId();
  asset.type = QStringLiteral("document");
  asset.format = QStringLiteral("csv");
  asset.displayName = QStringLiteral("A1岩屑录井数据");
  QVERIFY2(cat->addAsset(asset, &error), qPrintable(error));
  CatalogVersion version;
  version.id = cat->nextVersionId();
  version.assetId = asset.id;
  version.stage = QStringLiteral("RAW");
  version.managed = false;
  version.path = csv;
  version.fileName = QStringLiteral("A1岩屑录井数据.csv");
  version.versionNumber = 1;
  QVERIFY2(cat->addVersion(version, &error), qPrintable(error));
  EntityAssetLink link;
  link.entityType = QStringLiteral("well");
  link.entityId = wells.front();
  link.assetId = asset.id;
  link.role = QStringLiteral("cuttings");
  QVERIFY2(cat->addLink(link, &error), qPrintable(error));

  st->preview->openAsset(ids.las);
  auto *tabs = st->preview->findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs"));
  QVERIFY(tabs);
  auto *panel = tabs->widget(tabs->currentIndex())
                    ->findChild<WellComposite::WellCompositePanel *>(QStringLiteral("wellCompositePanel"));
  QVERIFY2(panel, "well log preview needs the composite panel");
  QTRY_COMPARE_WITH_TIMEOUT(panel->currentData().lithologyIntervals.size(), 2, 5000);
  bool hasLithology = false;
  for (const auto &track : panel->canvas()->tracks())
  {
    if (track->type() != WellComposite::TrackType::Lithology)
      continue;
    hasLithology = true;
    QCOMPARE(track->title(), QStringLiteral("岩性"));
  }
  QVERIFY2(hasLithology, "cuttings linked to the well must produce a lithology track");
  QCOMPARE(panel->currentData().lithologyIntervals.at(0).lithoName, QStringLiteral("细砂岩"));
  QCOMPARE(panel->currentData().lithologyIntervals.at(1).lithoName, QStringLiteral("泥岩"));
  QVERIFY2(!panel->currentData().formationIntervals.isEmpty(),
           "the current well log needs its formation track before prediction");
  for (const auto &interval : panel->currentData().formationIntervals)
  {
    if (interval.name.trimmed().endsWith(QStringLiteral("组")))
      QCOMPARE(interval.unitType, QStringLiteral("组"));
    else
      QCOMPARE(interval.unitType, QStringLiteral("段"));
  }
}

void TestDataPreview::unregisteredMapFitsViewportOnResize()
{
  QTemporaryDir tmp;
  auto st = makeStack(tmp.filePath(QStringLiteral("project")));
  QVERIFY(st);
  const auto path = tmp.filePath(QStringLiteral("wide-facies-map.png"));
  QImage source(1500, 900, QImage::Format_RGB32);
  source.fill(Qt::darkCyan);
  QVERIFY(source.save(path));
  const auto original = DataCatalog::sha256FileHex(path);
  QString error;
  const auto asset = st->importSvc->importProjectFile(path, &error);
  QVERIFY2(!asset.isEmpty(), qPrintable(error));
  auto *preview = st->preview.get();
  preview->resize(900, 620);
  preview->show();
  preview->openAsset(asset);
  auto *view = preview->findChild<QGraphicsView *>(QStringLiteral("unregisteredMapImageView"));
  QVERIFY(view);
  QVERIFY(preview->findChild<QPushButton *>(QStringLiteral("goRegisterGuideBtn")));
  const auto items = view->scene()->items();
  QCOMPARE(items.size(), 1);
  auto *item = qgraphicsitem_cast<QGraphicsPixmapItem *>(items.first());
  QVERIFY(item);
  const auto decoded = item->pixmap().cacheKey();
  auto verifyFit = [&] {
    QCoreApplication::processEvents();
    const QRect viewport = view->viewport()->rect();
    const QRect drawn = view->mapFromScene(view->sceneRect()).boundingRect();
    const QSize expected = source.size().scaled(viewport.size(), Qt::KeepAspectRatio);
    QVERIFY(qAbs(drawn.width() - expected.width()) <= 6);
    QVERIFY(qAbs(drawn.height() - expected.height()) <= 6);
    QVERIFY((viewport.center() - drawn.center()).manhattanLength() <= 2);
    QCOMPARE(item->pixmap().cacheKey(), decoded);
  };
  verifyFit();
  preview->resize(600, 760);
  verifyFit();
  preview->resize(1160, 520);
  verifyFit();
  QCOMPARE(DataCatalog::sha256FileHex(path), original);
}

void TestDataPreview::everyTypeOpensContent()
{
  QTemporaryDir tmp;
  auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
  QVERIFY(st != nullptr);
  const Imported ids = importAll(*st, tmp);
  auto *tabs = st->preview->findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs"));

  // well_log：只有综合多井道柱状图（单道叠合检视已删除）
  st->preview->openAsset(ids.las);
  QWidget *lasPage = tabs->widget(tabs->currentIndex());
  QVERIFY2(lasPage->findChild<WellComposite::WellCompositePanel *>(QStringLiteral("wellCompositePanel")),
           "well_log tab needs the composite well-log panel");

  // well_stratification：多井 DC.dat 自带「井」下拉框；选中 A1 后见分层表
  st->preview->openAsset(ids.tops);
  QWidget *topsPage = tabs->widget(tabs->currentIndex());
  auto *topsCombo = topsPage->findChild<QComboBox *>(QStringLiteral("wellCombo"));
  QVERIFY2(topsCombo, "multi-well tops tab needs its own 井 combo");
  topsCombo->setCurrentIndex(topsCombo->findText(QStringLiteral("A1")));
  auto *table = topsPage->findChild<QTableWidget *>(QStringLiteral("topsTable"));
  QVERIFY2(table, "tops tab needs the stratification table after a well is chosen");
  QVERIFY(table->rowCount() > 10);

  // time_depth / well_head / horizon / seismic / image / document / geojson
  st->preview->openAsset(ids.td);
  QVERIFY(tabs->widget(tabs->currentIndex())->findChildren<QWidget *>().size() > 1);
  st->preview->openAsset(ids.wellHead);
  QWidget *whPage = tabs->widget(tabs->currentIndex());
  auto *whCombo = whPage->findChild<QComboBox *>(QStringLiteral("wellCombo"));
  QVERIFY2(whCombo, "multi-well well_head tab needs its own 井 combo");
  whCombo->setCurrentIndex(whCombo->findText(QStringLiteral("A1")));
  QVERIFY(whPage->findChildren<QLabel *>().size() >= 5);
  st->preview->openAsset(ids.d61);
  QVERIFY(tabs->widget(tabs->currentIndex())->findChild<QPushButton *>(QStringLiteral("showOnMapBtn")));
  st->preview->openAsset(ids.sgy);
  QVERIFY2(tabs->widget(tabs->currentIndex())->findChild<QSpinBox *>() != nullptr,
           "seismic tab needs a line selector");
  st->preview->openAsset(ids.png);
  QVERIFY(!tabs->widget(tabs->currentIndex())->findChildren<QLabel *>().isEmpty());
  st->preview->openAsset(ids.pdf);
  // 文档标签不再重复属性信息卡；pdf 原件直接内嵌预览——「用系统程序打开」
  // 只在失败/转换件兜底路径出现。
  QVERIFY2(tabs->widget(tabs->currentIndex())
                   ->findChild<QPdfView *>(QStringLiteral("pdfView")) != nullptr,
           "document tab needs inline PDF preview");
  st->preview->openAsset(ids.geojson);
  bool sawSpace = false;
  for (QLabel *l : tabs->widget(tabs->currentIndex())->findChildren<QLabel *>())
    if (l->text().contains(QStringLiteral("经纬度，与本测网不是同一空间")))
      sawSpace = true;
  QVERIFY2(sawSpace, "geojson tab must carry the CRS-mismatch caption");
  // D11：GeoJSON 标签带「临时配准（手工仿射）…」入口，确认后走
  // provisionalRegistrationRequested（对话框壳层测试不点）。
  auto *regBtn = tabs->widget(tabs->currentIndex())
                     ->findChild<QPushButton *>(
                         QStringLiteral("provisionalRegisterButton"));
  QVERIFY2(regBtn, "geojson tab needs the provisional-registration entry");

  // 相图 QGIS 画布预览与视图切换测试
  QWidget *geoPage = tabs->widget(tabs->currentIndex());
  auto *faciesCanvas = geoPage->findChild<QgsMapCanvas *>(QStringLiteral("faciesMapCanvas"));
  QVERIFY(faciesCanvas);
  auto *faciesDecor = faciesCanvas->findChild<PaleoDecorationManager *>(QStringLiteral("faciesDecorManager"));
  QVERIFY(faciesDecor);
  QVERIFY(faciesDecor->isScaleBarEnabled());
  QVERIFY(faciesDecor->isNorthArrowEnabled());

  QCOMPARE(faciesCanvas->layers().size(), 1);
  auto *vlayer = qobject_cast<QgsVectorLayer *>(faciesCanvas->layers().first());
  QVERIFY(vlayer);
  QVERIFY(vlayer->isValid());
  auto *renderer = dynamic_cast<QgsCategorizedSymbolRenderer *>(vlayer->renderer());
  QVERIFY(renderer);
  QVERIFY(vlayer->labelsEnabled());

  auto *viewStack = geoPage->findChild<QStackedWidget *>(QStringLiteral("faciesViewStack"));
  QVERIFY(viewStack);
  QCOMPARE(viewStack->currentIndex(), 0); // 默认为地图画布页

  auto *btnViewMap = geoPage->findChild<QToolButton *>(QStringLiteral("btnViewFaciesMap"));
  auto *btnViewTable = geoPage->findChild<QToolButton *>(QStringLiteral("btnViewFaciesTable"));
  QVERIFY(btnViewMap);
  QVERIFY(btnViewTable);

  btnViewTable->click();
  QCOMPARE(viewStack->currentIndex(), 1); // 切换至属性列表页
  auto *geoTable = geoPage->findChild<QTableWidget *>(QStringLiteral("geoJsonFeatureTable"));
  QVERIFY(geoTable);
  QVERIFY(geoTable->rowCount() > 0);

  btnViewMap->click();
  QCOMPARE(viewStack->currentIndex(), 0); // 切换回相图地图画布

  QCOMPARE(st->preview->tabCount(), 9);
  const QStringList names{"log", "tops", "timedepth", "wellhead", "horizon",
                          "seismic", "image", "document", "geojson"};
  if (!qEnvironmentVariable("PALEO_VISUAL_CAPTURE").isEmpty())
    for (int i = 0; i < tabs->count(); ++i)
    {
      tabs->setCurrentIndex(i);
      QVERIFY(paleo::tests::captureVisual(st->preview.get(),
          QStringLiteral("preview-") + names[i]));
    }
}

void TestDataPreview::captureSynchronousLoadingState()
{
  if (qEnvironmentVariable("PALEO_VISUAL_CAPTURE").isEmpty())
    QSKIP("Optional live synchronous loading evidence");
  for (const auto theme : {PaleoTheme::Theme::Light, PaleoTheme::Theme::Dark})
  {
    PaleoTheme::applyTheme(theme);
    QTemporaryDir tmp;
    auto st = makeStack(tmp.filePath("proj"));
    QFile file(tmp.filePath("loading.geojson"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("{ not json");
    file.close();
    QString error;
    const QString id = st->importSvc->importProjectFile(file.fileName(), &error);
    QVERIFY2(!id.isEmpty(), qPrintable(error));
    st->preview->resize(1100, 700);
    st->preview->show();
    QTest::qWait(100);
    paleo::tests::LoadingVisualCapture capture(st->preview.get(),
        theme == PaleoTheme::Theme::Light ? "preview-loading-light" : "preview-loading-dark");
    st->preview->openAsset(id);
    QVERIFY2(capture.saved, "Actual loading label did not show before synchronous read");
  }
  PaleoTheme::applyLightTheme();
}

void TestDataPreview::topsTimeColumnStaysBlank()
{
  QTemporaryDir tmp;
  auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
  QVERIFY(st != nullptr);
  const Imported ids = importAll(*st, tmp);
  st->preview->openAsset(ids.tops);
  auto *tabs = st->preview->findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs"));
  QWidget *topsPage = tabs->widget(tabs->currentIndex());
  auto *combo = topsPage->findChild<QComboBox *>(QStringLiteral("wellCombo"));
  QVERIFY(combo);
  combo->setCurrentIndex(combo->findText(QStringLiteral("A1")));
  auto *table = topsPage->findChild<QTableWidget *>(QStringLiteral("topsTable"));
  QVERIFY(table);
  QCOMPARE(table->columnCount(), 6);
  // DC.dat 里 Time 全为 -99999 → 显示空（不填假时间）；Time 列在第 5 列（X/Y 之后）
  QCOMPARE(table->horizontalHeaderItem(5)->text(), QStringLiteral("Time(ms)"));
  for (int r = 0; r < table->rowCount(); ++r)
  {
    QTableWidgetItem *timeItem = table->item(r, 5);
    QVERIFY(timeItem);
    QVERIFY2(timeItem->text().isEmpty(), qPrintable(timeItem->text()));
  }
}

// §4：多井资产（DC.dat、井位表）每个标签自带标为「井」的下拉框，只列已决
// 链接的井；默认未选 → 正文「先选择一口井」+ 裸文件名标题；选中后标题
// 变「文件名 · 井名」并按该井过滤。
void TestDataPreview::multiWellTabComboAndTitle()
{
  QTemporaryDir tmp;
  auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
  QVERIFY(st != nullptr);
  const Imported ids = importAll(*st, tmp);
  st->preview->openAsset(ids.tops);
  auto *tabs = st->preview->findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs"));
  QWidget *page = tabs->widget(tabs->currentIndex());

  auto *combo = page->findChild<QComboBox *>(QStringLiteral("wellCombo"));
  QVERIFY2(combo, "multi-well asset tab must carry a 井 combo");
  QCOMPARE(combo->count(), 20); // DC.dat 挂到 A1–A20 的已决链接
  QCOMPARE(combo->currentIndex(), -1); // 默认空
  auto *state = page->findChild<QLabel *>(QStringLiteral("stateText"));
  QVERIFY(state);
  QCOMPARE(state->text(), QStringLiteral("先选择一口井"));
  QVERIFY(!page->findChild<QTableWidget *>(QStringLiteral("topsTable")));
  QCOMPARE(tabs->tabText(tabs->currentIndex()), QStringLiteral("DC.dat"));

  const int idx = combo->findText(QStringLiteral("A1"));
  QVERIFY(idx >= 0);
  combo->setCurrentIndex(idx);
  QCOMPARE(tabs->tabText(tabs->currentIndex()), QStringLiteral("DC.dat · A1"));
  auto *table = page->findChild<QTableWidget *>(QStringLiteral("topsTable"));
  QVERIFY(table);
  QVERIFY(table->rowCount() > 10);
  QVERIFY(table->rowCount() < 100); // 只 A1 的层，不是全文件 516 行
}

// §4：下拉框不改其他标签里已选的井；选中另一条资产也不改本标签的井。
void TestDataPreview::otherAssetDoesNotChangeChosenWell()
{
  QTemporaryDir tmp;
  auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
  QVERIFY(st != nullptr);
  const Imported ids = importAll(*st, tmp);
  st->preview->openAsset(ids.tops);
  auto *tabs = st->preview->findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs"));
  QWidget *topsPage = tabs->widget(tabs->currentIndex());
  auto *combo = topsPage->findChild<QComboBox *>(QStringLiteral("wellCombo"));
  QVERIFY(combo);
  combo->setCurrentIndex(combo->findText(QStringLiteral("A2")));
  QCOMPARE(combo->currentText(), QStringLiteral("A2"));

  st->preview->openAsset(ids.las); // 打开另一条资产 → tops 标签的井不动
  QCOMPARE(combo->currentText(), QStringLiteral("A2"));
  int topsIdx = -1;
  for (int i = 0; i < tabs->count(); ++i)
    if (st->preview->assetIdAt(i) == ids.tops)
      topsIdx = i;
  QVERIFY(topsIdx >= 0);
  QCOMPARE(tabs->tabText(topsIdx), QStringLiteral("DC.dat · A2"));

  st->preview->openAsset(ids.tops); // 重选同一资产聚焦，不清选择
  QCOMPARE(combo->currentText(), QStringLiteral("A2"));
  QCOMPARE(tabs->tabText(tabs->currentIndex()), QStringLiteral("DC.dat · A2"));
}

// §4：加载态「正在读取」+文件名（同步读取前置钩子）；失败态「读取失败」+
// 原因+文件名+「重试」按钮。
void TestDataPreview::loadingFailureAndRetryStates()
{
  QTemporaryDir tmp;
  auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
  QVERIFY(st != nullptr);

  const QString badGeo = tmp.filePath(QStringLiteral("bad.geojson"));
  {
    QFile f(badGeo);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write("{ not json");
  }
  QString err;
  const QString assetId = st->importSvc->importProjectFile(badGeo, &err);
  QVERIFY2(!assetId.isEmpty(), qPrintable(err));

  st->preview->openAsset(assetId);
  auto *tabs = st->preview->findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs"));
  QWidget *page = tabs->widget(tabs->currentIndex());

  auto *state = page->findChild<QLabel *>(QStringLiteral("stateText"));
  QVERIFY(state);
  QVERIFY(state->text().contains(QStringLiteral("读取失败")));
  QVERIFY(state->text().contains(QStringLiteral("GeoJSON 解析失败")));
  QVERIFY(state->text().contains(QStringLiteral("bad.geojson")));
  QVERIFY2(page->findChild<QPushButton *>(QStringLiteral("retryBtn")),
           "failure state must offer 重试");
  QVERIFY(paleo::tests::captureVisual(st->preview.get(), QStringLiteral("preview-error")));
}

// 「重试」重建该标签：受管文件修好后再点，内容回来。
void TestDataPreview::retryRebuildsAfterFix()
{
  QTemporaryDir tmp;
  auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
  QVERIFY(st != nullptr);
  const Imported ids = importAll(*st, tmp);
  QVERIFY(!ids.tops.isEmpty());

  // 把受管副本置为不可读 → 打开即失败态。
  const CatalogVersion v = st->importSvc->catalog()->currentVersion(ids.tops);
  const QString abs = st->importSvc->absolutePathForVersion(v);
  QVERIFY(QFile::exists(abs));
#ifdef Q_OS_WIN
  // Windows：权限位收回不挡读（只读属性只挡写/删）——持零共享句柄模拟
  // 「占用中不可读」；对应「修复」步骤为 CloseHandle。
  HANDLE absLock = CreateFileW(
      reinterpret_cast<const wchar_t *>(abs.utf16()), GENERIC_READ, 0, nullptr,
      OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  QVERIFY(absLock != INVALID_HANDLE_VALUE);
#else
  QFile::setPermissions(abs, QFileDevice::Permissions{});
#endif

  st->preview->openAsset(ids.tops);
  auto *tabs = st->preview->findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs"));
  QWidget *page = tabs->widget(tabs->currentIndex());
  auto *combo = page->findChild<QComboBox *>(QStringLiteral("wellCombo"));
  QVERIFY(combo);
  combo->setCurrentIndex(combo->findText(QStringLiteral("A1"))); // 触发按井读取
  auto *state = page->findChild<QLabel *>(QStringLiteral("stateText"));
  QVERIFY(state);
  QVERIFY(state->text().contains(QStringLiteral("读取失败")));
  QVERIFY(state->text().contains(QStringLiteral("DC.dat")));
  auto *retry = page->findChild<QPushButton *>(QStringLiteral("retryBtn"));
  QVERIFY(retry);

#ifdef Q_OS_WIN
  CloseHandle(absLock);
#else
  QFile::setPermissions(abs, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                 QFileDevice::ReadGroup | QFileDevice::ReadOther);
#endif
  retry->click();
  QCOMPARE(st->preview->tabCount(), 1);
  QVERIFY2(page->findChild<QComboBox *>(QStringLiteral("wellCombo")),
           "retry must rebuild the tab");
  QVERIFY2(page->findChild<QTableWidget *>(QStringLiteral("topsTable")),
           "重建时恢复已选的井 → 分层表回来");
}

// §4：井口标签补 BottomX、BottomY、WellType；数值 JetBrains Mono 9pt 右对齐。
void TestDataPreview::wellHeadShowsBottomAndTypeColumns()
{
  QTemporaryDir tmp;
  auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
  QVERIFY(st != nullptr);
  const Imported ids = importAll(*st, tmp);
  st->preview->openAsset(ids.wellHead);
  auto *tabs = st->preview->findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs"));
  QWidget *page = tabs->widget(tabs->currentIndex());
  auto *combo = page->findChild<QComboBox *>(QStringLiteral("wellCombo"));
  QVERIFY(combo);
  combo->setCurrentIndex(combo->findText(QStringLiteral("A1")));

  bool sawBottomX = false, sawBottomY = false, sawType = false, sawStatus = false;
  bool sawStatusText = false;
  QLabel *monoValue = nullptr;
  for (QLabel *l : page->findChildren<QLabel *>())
  {
    const QString t = l->text();
    if (t == QStringLiteral("BottomX"))
      sawBottomX = true;
    if (t == QStringLiteral("BottomY"))
      sawBottomY = true;
    if (t == QStringLiteral("WellType"))
      sawType = true;
    if (t == QString::fromUtf8("坐标状态")) // T27 中文化
      sawStatus = true;
    if (t == QString::fromUtf8("工程坐标 · 米 · 未投影")) // untransformed → 状态栏同句
    {
      sawStatusText = true;
      QVERIFY(l->styleSheet().contains(QStringLiteral("#5D6E80"))); // 计划：仍 text-muted
    }
    if (t == QStringLiteral("5288.67"))
      monoValue = l;
  }
  QVERIFY(sawBottomX && sawBottomY && sawType && sawStatus && sawStatusText);
  QVERIFY2(monoValue, "A1 的 BottomX/X 值 5288.67 必须显示");
  QVERIFY(monoValue->font().families().contains(QStringLiteral("JetBrains Mono")));
  QVERIFY(monoValue->alignment() & Qt::AlignRight);
}

// T27：coordinate_status 枚举显示串中文化（§4 计划文案；未知/空按没有坐标）。
void TestDataPreview::coordinateStatusMappingIsChinese()
{
  QCOMPARE(DataPreviewTabs::coordinateStatusText(QStringLiteral("ok")),
           QString::fromUtf8("坐标有效"));
  QCOMPARE(DataPreviewTabs::coordinateStatusText(QStringLiteral("untransformed")),
           QString::fromUtf8("工程坐标 · 米 · 未投影"));
  QCOMPARE(DataPreviewTabs::coordinateStatusText(QStringLiteral("invalid")),
           QString::fromUtf8("坐标无效"));
  QCOMPARE(DataPreviewTabs::coordinateStatusText(QStringLiteral("missing")),
           QString::fromUtf8("没有坐标"));
  QCOMPARE(DataPreviewTabs::coordinateStatusText(QString()),
           QString::fromUtf8("没有坐标"));
}

// T31 死胡同：未决资产的多井 tab 无井可挂时给「挂到这口井」入口说明；
// 工程里一口井都没有时指向导入——都不留空白页。
void TestDataPreview::unresolvedMultiWellTabShowsDeadEnd()
{
  // 场景一：工程有井（A1），但这个 tops 资产未决（井名 Z9 不匹配）。
  {
    QTemporaryDir tmp;
    auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
    QVERIFY(st != nullptr);
    QString err;
    QVERIFY(!st->importSvc->importProjectFile(
                 fixture(QStringLiteral("ExportWellHead.dat")), &err)
                 .isEmpty()); // 建 A1
    const QString topsDir = tmp.filePath(QString::fromUtf8("井分层"));
    QDir().mkpath(topsDir);
    const QString topsPath = QDir(topsDir).filePath(QStringLiteral("Z9.dat"));
    {
      QFile f(topsPath);
      QVERIFY(f.open(QIODevice::WriteOnly));
      f.write("#WellTops File From SMI\n"
              "#WellName    Name         MD           X            Y            Z            TVD          Time(ms)    \n"
              "Z9           A            942.500      1000.0       2000.0       -942.500     942.500      -99999.000  \n");
    }
    const QString z9 = st->importSvc->importProjectFile(topsPath, &err);
    QVERIFY2(!z9.isEmpty(), qPrintable(err));

    st->preview->openAsset(z9);
    auto *tabs = st->preview->findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs"));
    QWidget *page = tabs->widget(tabs->currentIndex());
    auto *deadEnd = page->findChild<QLabel *>(QStringLiteral("deadEndText"));
    QVERIFY2(deadEnd, "unresolved multi-well tab must explain the dead end");
    QVERIFY(deadEnd->text().contains(QString::fromUtf8("尚未关联到任何井")));
    QVERIFY(deadEnd->text().contains(QString::fromUtf8("挂到这口井")));
  }

  // 场景二：工程里一口井都没有 → 指向导入工区文件夹。
  {
    QTemporaryDir tmp;
    auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
    QVERIFY(st != nullptr);
    const QString topsDir = tmp.filePath(QString::fromUtf8("井分层"));
    QDir().mkpath(topsDir);
    const QString topsPath = QDir(topsDir).filePath(QStringLiteral("Z9.dat"));
    {
      QFile f(topsPath);
      QVERIFY(f.open(QIODevice::WriteOnly));
      f.write("#WellTops File From SMI\n"
              "#WellName    Name         MD           X            Y            Z            TVD          Time(ms)    \n"
              "Z9           A            942.500      1000.0       2000.0       -942.500     942.500      -99999.000  \n");
    }
    QString err;
    const QString z9 = st->importSvc->importProjectFile(topsPath, &err);
    QVERIFY2(!z9.isEmpty(), qPrintable(err));
    st->preview->openAsset(z9);
    auto *tabs = st->preview->findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs"));
    QWidget *page = tabs->widget(tabs->currentIndex());
    auto *deadEnd = page->findChild<QLabel *>(QStringLiteral("deadEndText"));
    QVERIFY(deadEnd);
    QVERIFY(deadEnd->text().contains(QString::fromUtf8("还没有井")));
    QVERIFY(deadEnd->text().contains(QString::fromUtf8("导入工区文件夹")));
  }
}

// §4：分层表列 层名 MD TVD X Y Time(ms)；数字列 mono 右对齐。
void TestDataPreview::topsTableShowsXYColumns()
{
  QTemporaryDir tmp;
  auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
  QVERIFY(st != nullptr);
  const Imported ids = importAll(*st, tmp);
  st->preview->openAsset(ids.tops);
  auto *tabs = st->preview->findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs"));
  QWidget *page = tabs->widget(tabs->currentIndex());
  auto *combo = page->findChild<QComboBox *>(QStringLiteral("wellCombo"));
  QVERIFY(combo);
  combo->setCurrentIndex(combo->findText(QStringLiteral("A1")));
  auto *table = page->findChild<QTableWidget *>(QStringLiteral("topsTable"));
  QVERIFY(table);
  QCOMPARE(table->horizontalHeaderItem(0)->text(), QStringLiteral("层名"));
  QCOMPARE(table->horizontalHeaderItem(3)->text(), QStringLiteral("X"));
  QCOMPARE(table->horizontalHeaderItem(4)->text(), QStringLiteral("Y"));
  // A1 的 D61 分层点坐标 (5288.670, 8219.940)（§1）
  int d61 = -1;
  for (int r = 0; r < table->rowCount(); ++r)
    if (table->item(r, 0) && table->item(r, 0)->text() == QStringLiteral("D61"))
      d61 = r;
  QVERIFY(d61 >= 0);
  QCOMPARE(table->item(d61, 3)->text(), QStringLiteral("5288.67"));
  QCOMPARE(table->item(d61, 4)->text(), QStringLiteral("8219.94"));
  QVERIFY(table->item(d61, 3)->textAlignment() & Qt::AlignRight);
  QVERIFY(table->item(d61, 3)->font().families().contains(QStringLiteral("JetBrains Mono")));
}

// §4：新导入空值 TD 拒收；旧目录记录剔除 -99999 后正文「无时深表」，不画假线。
void TestDataPreview::timeDepthEmptyShowsNoTable()
{
  QTemporaryDir tmp;
  auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
  QVERIFY(st != nullptr);
  QString err;
  QVERIFY(!st->importSvc->importProjectFile(fixture(QStringLiteral("ExportWellHead.dat")), &err)
               .isEmpty());
  const QString tdDir = tmp.filePath(QString::fromUtf8("时深"));
  QVERIFY(QDir().mkpath(tdDir));
  const QString tdPath = QDir(tdDir).filePath(QStringLiteral("empty.dat"));
  {
    QFile f(tdPath);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write("# Well : A1\n380.0 -99999 -99999 -99999\n382.0 -99999 -99999 -99999\n");
  }
  DataCatalog *cat = st->importSvc->catalog();
  const int assetsBefore = cat->assets().size();
  const QString tdId = st->importSvc->importProjectFile(tdPath, &err);
  QVERIFY(tdId.isEmpty());
  QVERIFY2(err.contains(QStringLiteral("没有可用数据行")), qPrintable(err));
  QVERIFY(err.contains(QStringLiteral("哨兵 6")));
  QVERIFY(err.contains(QStringLiteral("TVDSS")));
  QCOMPARE(cat->assets().size(), assetsBefore);
  for (const CatalogVersion &version : cat->versions())
    QVERIFY(version.sourceUri != tdPath);

  // 明确构造既有项目的旧目录记录，保留预览空态覆盖；不让新导入绕过拒收。
  CatalogAsset legacy;
  legacy.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  legacy.type = QStringLiteral("time_depth");
  legacy.format = QStringLiteral("dat");
  legacy.displayName = QStringLiteral("legacy-empty.dat");
  CatalogVersion version;
  version.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  version.assetId = legacy.id;
  version.stage = QStringLiteral("RAW");
  version.managed = false;
  version.path = tdPath;
  version.sourceUri = tdPath;
  version.fileName = QStringLiteral("empty.dat");
  QFile source(tdPath);
  QVERIFY(source.open(QIODevice::ReadOnly));
  version.sha256 = QString::fromLatin1(QCryptographicHash::hash(source.readAll(), QCryptographicHash::Sha256).toHex());
  QVERIFY2(cat->addAsset(legacy, &err), qPrintable(err));
  QVERIFY2(cat->addVersion(version, &err), qPrintable(err));
  const QStringList wells = cat->wellsMatchingName(QStringLiteral("A1"));
  QCOMPARE(wells.size(), 1);
  EntityAssetLink link;
  link.entityType = QStringLiteral("well");
  link.entityId = wells.front();
  link.assetId = legacy.id;
  link.role = QStringLiteral("time_depth");
  QVERIFY2(cat->addLink(link, &err), qPrintable(err));
  st->preview->openAsset(legacy.id);
  auto *tabs = st->preview->findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs"));
  QWidget *page = tabs->widget(tabs->currentIndex());
  auto *state = page->findChild<QLabel *>(QStringLiteral("stateText"));
  QVERIFY(state);
  QCOMPARE(state->text(), QStringLiteral("无时深表"));
}

// §4/§3：层位标签显示拒绝点数与碰撞次数（越界点不写入，只计数）。
void TestDataPreview::horizonShowsRejectedAndCollisions()
{
  QTemporaryDir tmp;
  auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
  QVERIFY(st != nullptr);

  const QString dir = tmp.filePath(QString::fromUtf8("层位"));
  QVERIFY(QDir().mkpath(dir));
  const QString hz = QDir(dir).filePath(QStringLiteral("D61.dat"));
  {
    QFile f(hz);
    QVERIFY(f.open(QIODevice::WriteOnly));
    // 两行在网内 + 一行重复像元（碰撞）+ 一行越界（拒绝）。
    f.write("# Grid_size:411x641# Survey(Inline,Crossline,x,y)\n"
            "# P1:      1315,      4165,     0.00000,     0.00000\n"
            "# P2:      1315,      4805, 12793.00000,     0.00000\n"
            "# P3:      1725,      4805, 12793.00000, 16406.00000\n"
            "# Z_units: ms\n"
            "0.00000        0.00000        1254.54800     1315         4165\n"
            "19.98906       0.00000        1254.09700     1315         4166\n"
            "19.98906       0.00000        1254.00000     1315         4166\n"
            "9999.00000     0.00000        1200.00000     9999         9999\n");
  }
  QString err;
  const QString id = st->importSvc->importProjectFile(hz, &err);
  QVERIFY2(!id.isEmpty(), qPrintable(err));

  st->preview->openAsset(id);
  auto *tabs = st->preview->findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs"));
  QWidget *page = tabs->widget(tabs->currentIndex());
  bool sawCounts = false;
  for (QLabel *l : page->findChildren<QLabel *>())
    if (l->text().contains(QStringLiteral("拒绝 1")) &&
        l->text().contains(QStringLiteral("碰撞 1")))
      sawCounts = true;
  QVERIFY2(sawCounts, "horizon tab must show 拒绝点数 and 碰撞次数");
  auto *btn = page->findChild<QPushButton *>(QStringLiteral("showOnMapBtn"));
  QVERIFY(btn);
  QVERIFY(btn->isEnabled()); // 有派生栅格 → 可用
}

void TestDataPreview::seismicPreviewColorMapsRecolorImageAndLegend()
{
  PaleoTheme::ensureApplicationFonts();
  using paleo::datapreview_detail::SectionPanel;
  using seismic::SectionColorMapType;
  SectionPanel panel;
  panel.resize(600, 360);
  std::unique_ptr<QWidget> controls(panel.createColorMapControl(nullptr));
  auto *combo = controls->findChild<QComboBox *>(QStringLiteral("previewSectionColorMap"));
  QVERIFY(combo);
  QCOMPARE(combo->count(), seismic::kSectionColorMapCount);
  QVector<SegyTrace> traces(3);
  traces[0].samples.fill(1.0f, 100);
  traces[1].samples.fill(-1.0f, 100);
  traces[2].samples.fill(qQNaN(), 100);
  panel.setTraces(traces, 2000.0f, 20.0);
  panel.setTieMarker(QStringLiteral("A1 标定"), 22.0);
  const auto render = [&] {
    QImage image(panel.size(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    panel.render(&image);
    return image;
  };
  for (int i = 0; i < seismic::kSectionColorMapCount; ++i)
  {
    combo->setCurrentIndex(i);
    const auto type = static_cast<SectionColorMapType>(i);
    QCOMPARE(panel.colorMap(), type);
    const auto image = render();
    QCOMPARE(image.pixelColor(90, 180).rgb(), seismic::SampleColorMap(type, 1.0f));
    // 放大后的中间道中心可能跨半个目标像素，允许双线性重采样的 2/255 误差。
    const QColor actual = image.pixelColor(302, 180);
    const QColor expected(seismic::SampleColorMap(type, -1.0f));
    QVERIFY(std::abs(actual.red() - expected.red()) <= 2);
    QVERIFY(std::abs(actual.green() - expected.green()) <= 2);
    QVERIFY(std::abs(actual.blue() - expected.blue()) <= 2);
    QCOMPARE(image.pixelColor(500, 180), QColor(Qt::white)); // 缺测不能被涂成有效振幅。
    if (type == SectionColorMapType::Grayscale)
    {
      const auto legend = image.pixelColor(556, 80);
      QCOMPARE(legend.red(), legend.green());
      QCOMPARE(legend.red(), legend.blue());
    }
    const QString capture = qEnvironmentVariable("PALEO_SEISMIC_PREVIEW_CAPTURE");
    if (!capture.isEmpty() && (i == 0 || i == 1 || i == 3))
      QVERIFY(image.save(capture + QStringLiteral("-%1.png").arg(i)));
  }
  combo->setCurrentIndex(static_cast<int>(SectionColorMapType::Grayscale));
  panel.clearImage();
  panel.setTraces(traces, 2000.0f, 40.0);
  QCOMPARE(panel.colorMap(), SectionColorMapType::Grayscale); // 换测线保持选择。
  QCOMPARE(render().pixelColor(90, 180), QColor(Qt::white));
  traces[0].samples.fill(-.0001f, 100);
  traces[1].samples.fill(.0001f, 100);
  traces[2].samples.fill(1.0f, 100);
  panel.setTraces(traces, 2000.0f, 20.0);
  panel.setColorMap(SectionColorMapType::RedWhiteBlue);
  const auto weak = render();
  QVERIFY(weak.pixelColor(90, 180).blue() > weak.pixelColor(90, 180).red());
  QVERIFY(weak.pixelColor(302, 180).red() > weak.pixelColor(302, 180).blue());
}

// §4：地震标签 纵测线/横测线 切换；A1 D61 标定经 TD 表得到 ms。
void TestDataPreview::seismicTabLabelsAndTieMarker()
{
  QTemporaryDir tmp;
  paleo::tasks::SyncTaskExecutor tasks;
  auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
  QVERIFY(st != nullptr);
  st->preview->setTaskService(&tasks);
  const Imported ids = importAll(*st, tmp);
  QVERIFY(!ids.sgy.isEmpty());
  st->preview->openAsset(ids.sgy);
  auto *tabs = st->preview->findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs"));
  QWidget *page = tabs->widget(tabs->currentIndex());

  auto *mode = page->findChild<QComboBox *>(QStringLiteral("lineMode"));
  QVERIFY2(mode, "seismic tab needs 纵测线/横测线 selector");
  QCOMPARE(mode->itemText(0), QStringLiteral("纵测线"));
  QCOMPARE(mode->itemText(1), QStringLiteral("横测线"));
  auto *no = page->findChild<QSpinBox *>(QStringLiteral("lineSpin"));
  QVERIFY(no);
  QCOMPARE(no->minimum(), 1000); // mini_seismic 冻结测网 inline 1000–1002
  QCOMPARE(no->maximum(), 1002);

  auto *colors = page->findChild<QComboBox *>(QStringLiteral("previewSectionColorMap"));
  QVERIFY(colors);
  QCOMPARE(colors->count(), seismic::kSectionColorMapCount);
  colors->setCurrentIndex(1);
  bool recolored = false;
  for (QWidget *child : page->findChildren<QWidget *>())
    if (auto *section = dynamic_cast<paleo::datapreview_detail::SectionPanel *>(child))
      recolored = section->colorMap() == seismic::SectionColorMapType::Grayscale;
  QVERIFY(recolored);

  // A1 的 D61 TVD 1935 落在 A1_TD 可用范围内 → 有数值标定。
  auto *tie = page->findChild<QLabel *>(QStringLiteral("tieLabel"));
  QVERIFY(tie);
  QVERIFY(tie->text().startsWith(QStringLiteral("A1 D61")));
  QVERIFY(tie->text().contains(QStringLiteral("ms")));
  // 标题「文件名 · 测线」（本夹具井位在测网外 → 落回最小 inline）。
  QTRY_COMPARE_WITH_TIMEOUT(tabs->tabText(tabs->currentIndex()),
                            QStringLiteral("vol.sgy · IL1000"), 5000);
}

// D1：接了任务服务 → 索引/SHA/解码走任务池；完成后标题带测线后缀；
// 换测线派发新任务（索引缓存命中不再重建）。
void TestDataPreview::seismicDecodeRunsThroughTaskService()
{
  QTemporaryDir tmp;
  auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
  QVERIFY(st != nullptr);
  PaleoProjectStore taskStore;
  PaleoTaskService taskSvc(&taskStore);
  st->preview->setTaskService(&taskSvc);

  const Imported ids = importAll(*st, tmp);
  QVERIFY(!ids.sgy.isEmpty());
  st->preview->openAsset(ids.sgy);
  auto *tabs = st->preview->findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs"));
  QWidget *page = tabs->widget(tabs->currentIndex());

  // 解码任务注册进任务服务并跑成功。（wave/seismic-engine-deep 起工区打开
  // 还会派「秒开预览/加载地震体」任务——按「解码剖面」标题语义定位解码
  // 任务，不依赖任务表序号。）
  QTRY_VERIFY_WITH_TIMEOUT(!taskSvc.tasks().isEmpty(), 3000);
  QTRY_COMPARE_WITH_TIMEOUT(tabs->tabText(tabs->currentIndex()),
                            QStringLiteral("vol.sgy · IL1000"), 5000);
  QVERIFY([&]() {
    for (PaleoTask *t : taskSvc.tasks())
      if (t->title().startsWith(QStringLiteral("解码剖面")) &&
          t->state() == PaleoTask::State::Succeeded)
        return true;
    return false;
  }());
  auto *no = page->findChild<QSpinBox *>(QStringLiteral("lineSpin"));
  QVERIFY(no);

  // 换测线 → 第二个解码任务（索引缓存命中，不再 open 全文件）。
  QTest::qWait(180); // Past the time-slice debounce: a hidden tab must issue no full-plane read.
  for(auto* task:taskSvc.tasks())QVERIFY(task->title()!=QStringLiteral("读取水平时间切片")&&task->title()!=QStringLiteral("读取地震剖面"));
  no->setValue(1001);
  QTRY_VERIFY_WITH_TIMEOUT([&]() {
    int decodes = 0;
    for (PaleoTask *t : taskSvc.tasks())
      if (t->title().startsWith(QStringLiteral("解码剖面")))
        ++decodes;
    return decodes >= 2;
  }(), 3000);
  QTRY_COMPARE_WITH_TIMEOUT(tabs->tabText(tabs->currentIndex()),
                            QStringLiteral("vol.sgy · IL1001"), 5000);
}

// UIV-02(#280)：体加载未完成就关标签 → 页销毁取消在途体加载任务；迟到完成
// 回调对已销毁 3D 面板的 QPointer 守卫早退（曾是对空 QPointer 解引用崩溃）。
void TestDataPreview::seismicVolumeLoadCancelledOnTabClose()
{
  QTemporaryDir tmp;
  auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
  QVERIFY(st != nullptr);
  PaleoProjectStore taskStore;
  PaleoTaskService taskSvc(&taskStore);
  st->preview->setTaskService(&taskSvc);

  const Imported ids = importAll(*st, tmp);
  QVERIFY(!ids.sgy.isEmpty());
  st->preview->openAsset(ids.sgy);

  // 完整道头索引只为已打开的 3D 视图建立（buildSeismicContent 在
  // seismicSubTabs 切到「三维立体」时才 startVolumeLoad）。标题现为
  //「加载地震体索引: …」，仍以「加载地震体」为前缀。
  auto *tabs = st->preview->findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs"));
  QVERIFY(tabs);
  QWidget *page = tabs->widget(tabs->currentIndex());
  auto *modeTabs = page->findChild<QTabWidget *>(QStringLiteral("seismicSubTabs"));
  QVERIFY(modeTabs);
  const int tab3d = modeTabs->indexOf(page->findChild<QWidget *>(QStringLiteral("seismic3DPanel")));
  QVERIFY(tab3d >= 0);
  modeTabs->setCurrentIndex(tab3d);
  QCoreApplication::processEvents();

  // QPointer：终态任务会被服务 deleteLater 回收，裸指针跨事件泵会悬空。
  QPointer<PaleoTask> volTask;
  for (PaleoTask *t : taskSvc.tasks())
    if (t->title().startsWith(QStringLiteral("加载地震体")))
      volTask = t;
  QVERIFY(volTask != nullptr);

  // 加载完成前关标签：页销毁（deleteLater 泵事件后生效）→ 在途任务取消。
  st->preview->closeAssetTab(ids.sgy);
  QTRY_VERIFY(volTask->cancelRequested());

  // 泵事件直至任务收尾（Cancelled = 取消生效；Succeeded 只可能发生在取消
  // 之前的极小竞态窗口，同样合法）：全程不得崩溃——迟到回调里的守卫早退。
  QTRY_VERIFY_WITH_TIMEOUT(volTask && volTask->state() != PaleoTask::State::Running, 5000);
  QVERIFY(!volTask || volTask->state() == PaleoTask::State::Cancelled ||
          volTask->state() == PaleoTask::State::Succeeded);
}

// §4：没有 TD 表 → 标定写原因「无时深表」，绝不造时间。
void TestDataPreview::seismicTieShowsReasonWithoutTd()
{
  QTemporaryDir tmp;
  auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
  QVERIFY(st != nullptr);
  QString err;
  QVERIFY(!st->importSvc->importProjectFile(fixture(QStringLiteral("ExportWellHead.dat")), &err)
               .isEmpty());
  const QString topsPath = stage(tmp, QString::fromUtf8("井分层"), QStringLiteral("DC.dat"));
  QVERIFY(!st->importSvc->importProjectFile(topsPath, &err).isEmpty());
  const QString sgy = tmp.filePath(QStringLiteral("vol.sgy"));
  QVERIFY(QFile::copy(fixture(QStringLiteral("mini_seismic.sgy")), sgy));
  QVERIFY(!st->importSvc->importProjectFile(sgy, &err).isEmpty());

  const auto assets = st->importSvc->assets(QStringLiteral("seismic"));
  QCOMPARE(assets.size(), 1);
  st->preview->openAsset(assets.first());
  auto *tabs = st->preview->findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs"));
  QWidget *page = tabs->widget(tabs->currentIndex());
  auto *tie = page->findChild<QLabel *>(QStringLiteral("tieLabel"));
  QVERIFY(tie);
  QVERIFY(tie->text().contains(QStringLiteral("无时深表")));
  QVERIFY(!tie->text().contains(QStringLiteral("ms"))); // 不造时间
}

// §4/§7：初始测线是标定井所在 inline（分层点坐标经测网角点换算），
// 旁注「A1 所在测线」；判不出才回 min。合成 SEG-Y 把 A1 盖进测网。
static bool writeOrdinalSegy(const QString &path, int traces, int perLine,
                             qint32 frecBase, qint32 cdpBase,
                             double x0, double dx, double y0, double dy)
{
  QFile f(path);
  if (!f.open(QIODevice::WriteOnly))
    return false;
  f.write(QByteArray(3200, ' '));
  QByteArray bh(400, 0);
  qToBigEndian<qint16>(perLine, reinterpret_cast<uchar *>(bh.data()) + 12);
  qToBigEndian<qint16>(2000, reinterpret_cast<uchar *>(bh.data()) + 16);
  qToBigEndian<qint16>(64, reinterpret_cast<uchar *>(bh.data()) + 20);
  qToBigEndian<qint16>(5, reinterpret_cast<uchar *>(bh.data()) + 24); // IEEE
  f.write(bh);
  for (int i = 0; i < traces; ++i)
  {
    const int l = i / perLine, p = i % perLine;
    QByteArray th(240, 0);
    qToBigEndian<qint32>(i + 1, reinterpret_cast<uchar *>(th.data()) + 0);
    qToBigEndian<qint32>(frecBase + l, reinterpret_cast<uchar *>(th.data()) + 8);
    qToBigEndian<qint32>(cdpBase + p, reinterpret_cast<uchar *>(th.data()) + 20);
    qToBigEndian<qint16>(1, reinterpret_cast<uchar *>(th.data()) + 70); // 坐标比例
    qToBigEndian<qint32>(static_cast<qint32>(qRound64(x0 + p * dx)),
                         reinterpret_cast<uchar *>(th.data()) + 72);
    qToBigEndian<qint32>(static_cast<qint32>(qRound64(y0 + l * dy)),
                         reinterpret_cast<uchar *>(th.data()) + 76);
    qToBigEndian<qint16>(64, reinterpret_cast<uchar *>(th.data()) + 114);
    qToBigEndian<qint16>(2000, reinterpret_cast<uchar *>(th.data()) + 116);
    f.write(th);
    f.write(QByteArray(64 * 4, 0));
  }
  return true;
}

void TestDataPreview::seismicDefaultsToTieWellInline()
{
  QTemporaryDir tmp;
  paleo::tasks::SyncTaskExecutor tasks;
  auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
  QVERIFY(st != nullptr);
  st->preview->setTaskService(&tasks);
  QString err;
  QVERIFY(!st->importSvc->importProjectFile(fixture(QStringLiteral("ExportWellHead.dat")), &err)
               .isEmpty());
  const QString topsPath = stage(tmp, QString::fromUtf8("井分层"), QStringLiteral("DC.dat"));
  QVERIFY(!st->importSvc->importProjectFile(topsPath, &err).isEmpty());
  const QString tdPath = stage(tmp, QString::fromUtf8("时深"), QStringLiteral("A1_TD.dat"));
  QVERIFY(!st->importSvc->importProjectFile(tdPath, &err).isEmpty());

  // A1 分层点 (5288.67, 8219.94)：测网 x 5280–5310、y 8210–8230 把它盖住；
  // inline = 1500 + (8219.94-8210)/(8230-8210)*2 ≈ 1501。
  const QString sgy = tmp.filePath(QStringLiteral("sgy1500.sgy"));
  QVERIFY(writeOrdinalSegy(sgy, 12, 4, 1500, 4165, 5280.0, 10.0, 8210.0, 10.0));
  const QString sgyId = st->importSvc->importProjectFile(sgy, &err);
  QVERIFY2(!sgyId.isEmpty(), qPrintable(err));

  st->preview->openAsset(sgyId);
  auto *tabs = st->preview->findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs"));
  QWidget *page = tabs->widget(tabs->currentIndex());
  auto *no = page->findChild<QSpinBox *>(QStringLiteral("lineSpin"));
  QVERIFY(no);
  QCOMPARE(no->minimum(), 1500);
  QCOMPARE(no->maximum(), 1502);
  QCOMPARE(no->value(), 1501); // A1 所在 inline
  bool sawCaption = false;
  for (QLabel *l : page->findChildren<QLabel *>())
    if (l->text() == QStringLiteral("A1 所在测线"))
      sawCaption = true;
  QVERIFY2(sawCaption, "seismic tab must caption 「A1 所在测线」");
  QTRY_COMPARE_WITH_TIMEOUT(tabs->tabText(tabs->currentIndex()),
                            QStringLiteral("sgy1500.sgy · IL1501"), 5000);
}

// §3：外链源在入库后被动过 → 标签页如实写「源文件与入库时的 SHA-256 不一致」，
// 不给解码入口（没有测线选择器，没有剖面）。
void TestDataPreview::tamperedExternalSourceShowsShaMismatch()
{
  QTemporaryDir tmp;
  auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
  QVERIFY(st != nullptr);
  const QString sgy = tmp.filePath(QStringLiteral("vol.sgy"));
  QVERIFY(QFile::copy(fixture(QStringLiteral("mini_seismic.sgy")), sgy));
  QString err;
  const QString assetId = st->importSvc->importProjectFile(sgy, &err);
  QVERIFY2(!assetId.isEmpty(), qPrintable(err));
  const CatalogVersion v = st->importSvc->catalog()->currentVersion(assetId);
  QVERIFY(!v.managed);
  QVERIFY(!v.sha256.isEmpty());

  QFile f(sgy);
  QVERIFY(f.open(QIODevice::Append));
  QCOMPARE(f.write("X"), 1);
  f.close();

  st->preview->openAsset(assetId);
  auto *tabs = st->preview->findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs"));
  QVERIFY(tabs);
  QWidget *page = tabs->widget(tabs->currentIndex());
  QVERIFY(page);
  auto *state = page->findChild<QLabel *>(QStringLiteral("stateText"));
  QVERIFY2(state, "sha-mismatch tab must show the honest state line");
  QCOMPARE(state->text(), QStringLiteral("源文件与入库时的 SHA-256 不一致"));
  QVERIFY(!page->findChild<QSpinBox *>()); // 不解码
}

void TestDataPreview::document_pdfRendersInTab()
{
  // PDF 原件不经转换：直接进 QPdfView，catalog 里仍只有 RAW 版本。
  QTemporaryDir tmp;
  auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
  QVERIFY(st != nullptr);
  QString err;
  const QString pdfId = st->importSvc->importProjectFile(
      fixture(QStringLiteral("tiny.pdf")), &err);
  QVERIFY2(!pdfId.isEmpty(), qPrintable(err));

  st->preview->openAsset(pdfId);
  auto *tabs = st->preview->findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs"));
  QVERIFY(tabs);
  auto *view = tabs->widget(tabs->currentIndex())
                   ->findChild<QPdfView *>(QStringLiteral("pdfView"));
  QVERIFY2(view, "pdf document should render in QPdfView, not degrade");
  QVERIFY(view->document());
  QCOMPARE(view->document()->status(), QPdfDocument::Status::Ready);
  QCOMPARE(view->document()->pageCount(), 1);
  QCOMPARE(st->importSvc->catalog()->versionsForAsset(pdfId).size(), 1);
}

void TestDataPreview::officeFormatsUseOfflinePreview_data()
{
  QTest::addColumn<QString>("extension");
  for (const QString &ext : {"doc", "docx", "xls", "xlsx", "ppt", "pptx"})
    QTest::newRow(qPrintable(ext)) << ext;
}

void TestDataPreview::officeFormatsUseOfflinePreview()
{
  QFETCH(QString, extension);
  QTemporaryDir tmp;
  auto st = makeStack(tmp.filePath("proj"));
  QVERIFY(st != nullptr);
  const QString source = tmp.filePath("office." + extension);
  QVERIFY(QFile::copy(fixture("mini_report.docx"), source));
  QString error;
  const QString id = st->importSvc->importProjectFile(source, &error);
  QVERIFY2(!id.isEmpty(), qPrintable(error));
  const int versionsBefore = st->importSvc->catalog()->versionsForAsset(id).size();
  st->preview->openAsset(id);
  QVERIFY(st->preview->findChild<QWidget *>("officePreview"));
  QVERIFY(!st->preview->findChild<QPdfView *>());
  QVERIFY(!st->preview->findChild<QTableWidget *>("workbookSheetTable"));
  QCoreApplication::processEvents();
  QCOMPARE(st->importSvc->catalog()->versionsForAsset(id).size(), versionsBefore);
}

void TestDataPreview::officePreviewSelectsRawAndHistoricalVersions()
{
  QTemporaryDir tmp;
  auto st = makeStack(tmp.filePath("proj"));
  QVERIFY(st != nullptr);
  QString error;
  const QString id = st->importSvc->importProjectFile(fixture("mini_report.docx"), &error);
  QVERIFY2(!id.isEmpty(), qPrintable(error));
  DataCatalog *catalog = st->importSvc->catalog();
  const auto raw = catalog->currentVersion(id);
  CatalogVersion pdf;
  pdf.id = catalog->nextVersionId(); pdf.assetId = id; pdf.stage = "DERIVED";
  pdf.fileName = "legacy.pdf"; pdf.managed = false; pdf.path = fixture("tiny.pdf");
  pdf.parentVersionIds = {raw.id};
  QVERIFY2(catalog->addVersion(pdf, &error), qPrintable(error));
  st->preview->openAsset(id);
  QVERIFY(st->preview->findChild<QWidget *>("officePreview")); // default anchors to RAW
  st->preview->openVersion(pdf.id);
  QVERIFY(st->preview->findChild<QPdfView *>("pdfView")); // explicit history uses that version
  st->preview->openVersion(raw.id);
  QVERIFY(st->preview->findChild<QWidget *>("officePreview"));
  QCOMPARE(catalog->versionsForAsset(id).size(), 2); // no new derived artifacts
}

void TestDataPreview::xml_compositeSheetDefaultsToChartAndSwitches()
{
  // 工作表名「测井曲线-补充」——分类器现已按前缀识别（原精确名单缺口已修）：
  // 纯曲线工作簿是 well_log，预览走测井标签页（内嵌同一 WellCompositePanel
  // 井道图），曲线即图表数据。非曲线工作簿仍走 xmlViewStack 兜底分支——
  // 兄弟用例 xml_workbookKeepsChartDefaultAndTableSwitch 覆盖。
  QTemporaryDir tmp;
  paleo::tasks::SyncTaskExecutor tasks;
  auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
  QVERIFY(st != nullptr);
  st->preview->setTaskService(&tasks);
  const QString src = QFileInfo(QString::fromUtf8(__FILE__))
                          .dir()
                          .filePath(QStringLiteral("fixtures/outsource/composite_sheet.xml"));
  QString err;
  const QString id = st->importSvc->importProjectFile(src, &err);
  QVERIFY2(!id.isEmpty(), qPrintable(err));
  QCOMPARE(st->importSvc->catalog()->assetById(id).type, QStringLiteral("well_log"));

  st->preview->openAsset(id);
  auto *tabs = st->preview->findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs"));
  QVERIFY(tabs);
  QWidget *page = tabs->widget(tabs->currentIndex());
  auto *panel =
      page->findChild<WellComposite::WellCompositePanel *>(QStringLiteral("wellCompositePanel"));
  QVERIFY2(panel, "曲线工作簿预览应带井道图面板");
  // 该夹具索引列是「深度」而非 MD——轴语义闸不把未声明基准冒充 MD 上综合图：
  // GR 不出图，原位提示说明原因（原始数据保留，业务入口不静默错画）。
  const WellComposite::ComprehensiveWellData data = panel->currentData();
  for (const auto &curve : data.continuousCurves)
    QVERIFY2(curve.name != QStringLiteral("GR"),
             "DEPTH 未声明 MD 的曲线不应画上综合图");
  auto *hint = page->findChild<QLabel *>(QStringLiteral("lasPendingHint"));
  QVERIFY(hint);
  QTRY_VERIFY_WITH_TIMEOUT(hint->text().contains(QStringLiteral("MD")), 5000);
  QVERIFY(!hint->isHidden());
}

void TestDataPreview::versionSwitchRebuildKeepsUnsavedEditsOnCancel()
{
  // #1387：换版本重建与关页签同口径——未保存 TOP 编辑先询问；
  // 取消则放弃重建，旧面板与编辑保留（修复前重建不问，编辑随面板销毁）。
  QTemporaryDir tmp;
  paleo::tasks::SyncTaskExecutor tasks;
  auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
  QVERIFY(st != nullptr);
  st->preview->setTaskService(&tasks);
  const QString src = QFileInfo(QString::fromUtf8(__FILE__))
                          .dir()
                          .filePath(QStringLiteral("fixtures/outsource/composite_sheet.xml"));
  QString err;
  const QString id = st->importSvc->importProjectFile(src, &err);
  QVERIFY2(!id.isEmpty(), qPrintable(err));

  // 第二版本（派生档指向同一文件）——openVersion 触发重建路径
  DataCatalog *catalog = st->importSvc->catalog();
  const auto raw = catalog->currentVersion(id);
  CatalogVersion derived;
  derived.id = catalog->nextVersionId();
  derived.assetId = id;
  derived.stage = QStringLiteral("DERIVED");
  derived.fileName = QStringLiteral("derived.xml");
  derived.managed = false;
  derived.path = src;
  derived.parentVersionIds = {raw.id};
  QVERIFY2(catalog->addVersion(derived, &err), qPrintable(err));

  st->preview->openAsset(id);
  auto *tabs = st->preview->findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs"));
  QVERIFY(tabs);
  QWidget *page = tabs->widget(tabs->currentIndex());
  auto *panel =
      page->findChild<WellComposite::WellCompositePanel *>(QStringLiteral("wellCompositePanel"));
  QVERIFY2(panel, "曲线工作簿预览应带井道图面板");
  // 该夹具深度未声明 MD——曲线被轴语义闸扣留、面板不建编辑会话；
  // 直接喂一份含标志层的数据（重建询问路径不关心数据来路）。
  WellComposite::ComprehensiveWellData data;
  data.wellName = QStringLiteral("TEST-1");
  data.minDepth = 1000.0;
  data.maxDepth = 2000.0;
  data.standardHorizons = {{1500.0, QStringLiteral("T35")}};
  QVERIFY(panel->loadWellData(data, src));
  QVERIFY(panel->editSession());
  panel->editSession()->insertMarker(QStringLiteral("T1"), 1500.0);
  QVERIFY(panel->editSession()->isDirty());
  QPointer<WellComposite::WellCompositePanel> guard(panel);

  // 取消：重建放弃，面板存活、编辑未丢
  QTimer::singleShot(0, [] {
    if (auto *mb = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
      mb->reject();
  });
  st->preview->openVersion(derived.id);
  QTest::qWait(80);
  QVERIFY2(guard, "取消后旧面板不得销毁");
  QVERIFY(panel->editSession()->isDirty());
  QVERIFY(panel->hasUnsavedDerivedEdits());

  // 对照：让它走自动应答（offscreen 默认「保存」）——重建成行，旧面板销毁
  st->preview->openVersion(derived.id);
  QTRY_VERIFY_WITH_TIMEOUT(guard.isNull(), 2000);
}

void TestDataPreview::xml_workbookKeepsChartDefaultAndTableSwitch()
{
  // 纯工作簿 SpreadsheetML .xml（工作表名不触发井类嗅探 → unknown）：
  // 保留默认井道图（不能解析时如实报错），允许主动切换数据列表。
  QTemporaryDir tmp;
  auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
  QVERIFY(st != nullptr);
  const QString src = QFileInfo(QString::fromUtf8(__FILE__))
                          .dir()
                          .filePath(QStringLiteral("fixtures/outsource/plain_sheets.xml"));
  QString err;
  const QString id = st->importSvc->importProjectFile(src, &err);
  QVERIFY2(!id.isEmpty(), qPrintable(err));

  st->preview->openAsset(id);
  auto *tabs = st->preview->findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs"));
  QVERIFY(tabs);
  QWidget *page = tabs->widget(tabs->currentIndex());
  auto *viewStack = page->findChild<QStackedWidget *>(QStringLiteral("xmlViewStack"));
  QVERIFY2(viewStack, ".xml 预览应带「综合柱状图/表格」切换栈");
  QCOMPARE(viewStack->currentIndex(), 0);
  auto *btnComposite = page->findChild<QToolButton *>(QStringLiteral("btnXmlCompositeView"));
  auto *btnTable = page->findChild<QToolButton *>(QStringLiteral("btnXmlTableView"));
  QVERIFY(btnComposite); QVERIFY(btnTable);
  QCOMPARE(btnComposite->text(), QStringLiteral("井道图"));
  QCOMPARE(btnTable->text(), QStringLiteral("数据列表"));
  QVERIFY(btnComposite->isChecked());
  btnTable->click();
  QTRY_VERIFY(viewStack->currentWidget()->findChild<QTabWidget *>(QStringLiteral("workbookSheetTabs")));
  auto *sheetTabs = viewStack->currentWidget()
                        ->findChild<QTabWidget *>(QStringLiteral("workbookSheetTabs"));
  QVERIFY2(sheetTabs, "主动选择数据列表后应保留工作表");
  QVERIFY(!btnComposite->isHidden());
  QVERIFY(page->findChild<QToolButton *>(QStringLiteral("btnXmlTableView"))
              ->isChecked());
  QCOMPARE(sheetTabs->count(), 2);
  QCOMPARE(sheetTabs->tabText(0), QStringLiteral("数据表"));
  btnComposite->click();
  QCOMPARE(viewStack->currentIndex(), 0);
  QVERIFY(viewStack->currentWidget()->findChild<QPushButton *>(QStringLiteral("retryBtn")));
}

void TestDataPreview::xml_genericAuxiliaryOffersDataList()
{
  QTemporaryDir tmp;
  auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
  QVERIFY(st);
  const QString path = tmp.filePath("auxiliary.xml");
  QFile file(path); QVERIFY(file.open(QIODevice::WriteOnly));
  file.write("<reference kind=\"metadata\"><name>sample</name><value>42</value></reference>"); file.close();
  QString error;
  const auto id = st->importSvc->importProjectFile(path, &error);
  QVERIFY2(!id.isEmpty(), qPrintable(error));
  st->preview->openAsset(id);
  auto *stack = st->preview->findChild<QStackedWidget *>("xmlViewStack");
  QVERIFY(stack); QCOMPARE(stack->currentIndex(), 0);
  st->preview->findChild<QToolButton *>("btnXmlTableView")->click();
  QTRY_VERIFY(stack->currentWidget()->findChild<QTableWidget *>());
  const auto *table = stack->currentWidget()->findChild<QTableWidget *>();
  QCOMPARE(table->columnCount(), 2); QCOMPARE(table->rowCount(), 3);
  QCOMPARE(table->item(0, 0)->text(), QStringLiteral("/reference/@kind"));
  QCOMPARE(table->item(2, 1)->text(), QStringLiteral("42"));
  st->preview->closeAssetTab(id);
}

void TestDataPreview::xml_malformedXmlShowsFailureState()
{
  // 既非综合图也非工作簿的 .xml：两路俱败 → 栈内「读取失败 + 重试」。
  QTemporaryDir tmp;
  auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
  QVERIFY(st != nullptr);
  const QString src = QFileInfo(QString::fromUtf8(__FILE__))
                          .dir()
                          .filePath(QStringLiteral("fixtures/outsource/not_a_workbook.xml"));
  QString err;
  const QString id = st->importSvc->importProjectFile(src, &err);
  QVERIFY2(!id.isEmpty(), qPrintable(err));

  st->preview->openAsset(id);
  auto *tabs = st->preview->findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs"));
  QVERIFY(tabs);
  QWidget *page = tabs->widget(tabs->currentIndex());
  auto *viewStack = page->findChild<QStackedWidget *>(QStringLiteral("xmlViewStack"));
  QVERIFY(viewStack);
  QTRY_VERIFY(viewStack->currentWidget()->findChild<QPushButton *>(
      QStringLiteral("retryBtn")));
}

void TestDataPreview::lasPreviewHasNoSingleCurveView()
{
  QTemporaryDir tmp;
  auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
  QVERIFY(st != nullptr);
  const Imported ids = importAll(*st, tmp);
  QVERIFY(!ids.las.isEmpty());

  st->preview->openAsset(ids.las);
  auto *tabs = st->preview->findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs"));
  QVERIFY(tabs);
  QWidget *page = tabs->widget(tabs->currentIndex());
  QVERIFY(page);

  QVERIFY(page->findChild<WellComposite::WellCompositePanel *>(QStringLiteral("wellCompositePanel")));
  for (const char *name : {"curvePanel", "curveCombo", "btnSingleView", "btnResFormView"})
    QVERIFY2(!page->findChild<QWidget *>(QString::fromLatin1(name)), name);
  for (const QToolButton *button : page->findChildren<QToolButton *>())
    QVERIFY2(button->text() != QStringLiteral("单道叠合检视"), "单道叠合检视入口应已删除");
}

void TestDataPreview::wellCompositePanelConfiguratorWiresPreviewPanels()
{
  QTemporaryDir tmp;
  auto st = makeStack(tmp.filePath(QStringLiteral("proj")));
  QVERIFY(st != nullptr);
  const Imported ids = importAll(*st, tmp);
  QVERIFY(!ids.las.isEmpty());

  int calls = 0;
  st->preview->setWellCompositePanelConfigurator([&calls](WellComposite::WellCompositePanel *panel) {
    ++calls;
    panel->bindFaciesWorkflow(new WellFaciesWorkflow(panel));
  });
  st->preview->openAsset(ids.las);
  auto *tabs = st->preview->findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs"));
  QVERIFY(tabs);
  QWidget *page = tabs->widget(tabs->currentIndex());
  QVERIFY(page);
  auto *panel = page->findChild<WellComposite::WellCompositePanel *>(QStringLiteral("wellCompositePanel"));
  QVERIFY(panel);
  QCOMPARE(calls, 1);
  QVERIFY(panel->hasFaciesWorkflow());
}

void TestDataPreview::surveyAreaOpensQgisCanvasAndEmitsShowOnMain()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  auto st = makeStack(dir.path());
  QVERIFY(st);

  st->preview->setProject(st->projectSvc.project());
  QCOMPARE(st->preview->tabCount(), 0);

  st->preview->openSurveyArea();
  QCOMPARE(st->preview->tabCount(), 1);

  // Tab text is 测区全景地图
  auto *tabs = st->preview->findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs"));
  QVERIFY(tabs);
  QCOMPARE(tabs->tabText(0), QStringLiteral("测区全景地图"));

  // Check canvas exists
  auto *canvas = st->preview->findChild<QgsMapCanvas *>(QStringLiteral("surveyMapCanvas"));
  QVERIFY(canvas);

  // Check toolbar buttons exist
  auto *btnFull = st->preview->findChild<QToolButton *>(QStringLiteral("btnSurveyFullExtent"));
  auto *btnIn = st->preview->findChild<QToolButton *>(QStringLiteral("btnSurveyZoomIn"));
  auto *btnOut = st->preview->findChild<QToolButton *>(QStringLiteral("btnSurveyZoomOut"));
  auto *btnPan = st->preview->findChild<QToolButton *>(QStringLiteral("btnSurveyPan"));
  auto *btnSwitchMain = st->preview->findChild<QToolButton *>(QStringLiteral("btnSwitchToMainCanvas"));

  QVERIFY(btnFull);
  QVERIFY(btnIn);
  QVERIFY(btnOut);
  QVERIFY(btnPan);
  QVERIFY(btnSwitchMain);

  // Check button clicks work without crashing
  btnFull->click();
  btnIn->click();
  btnOut->click();
  btnPan->click();

  // Check requestShowOnMainCanvas signal
  QSignalSpy spy(st->preview.get(), &DataPreviewTabs::requestShowOnMainCanvas);
  btnSwitchMain->click();
  QCOMPARE(spy.count(), 1);

  // Check decorations
  auto *decorMgr = canvas->findChild<PaleoDecorationManager *>(QStringLiteral("surveyAreaDecorManager"));
  QVERIFY(decorMgr);
  QVERIFY(decorMgr->isScaleBarEnabled());
  QVERIFY(decorMgr->isNorthArrowEnabled());
  QVERIFY(!decorMgr->isGridEnabled());

  // 工区范围带与开关按钮已按用户要求撤下（不再画地震来源的范围框）。
  QVERIFY(!canvas->findChild<QgsRubberBand *>(QStringLiteral("surveyAreaRubberBand")));

  auto *btnScaleBar = st->preview->findChild<QToolButton *>(QStringLiteral("btnToggleScaleBar"));
  auto *btnNorthArrow = st->preview->findChild<QToolButton *>(QStringLiteral("btnToggleNorthArrow"));
  auto *btnGrid = st->preview->findChild<QToolButton *>(QStringLiteral("btnToggleGrid"));
  QVERIFY(!st->preview->findChild<QToolButton *>(QStringLiteral("btnToggleSurveyBoundary")));

  QVERIFY(btnScaleBar && btnScaleBar->isChecked());
  QVERIFY(btnNorthArrow && btnNorthArrow->isChecked());
  QVERIFY(btnGrid && !btnGrid->isChecked());

  // Test toggling decorations
  btnScaleBar->click();
  QVERIFY(!decorMgr->isScaleBarEnabled());
  btnScaleBar->click();
  QVERIFY(decorMgr->isScaleBarEnabled());

  btnGrid->click();
  QVERIFY(decorMgr->isGridEnabled());
  btnGrid->click();
  QVERIFY(!decorMgr->isGridEnabled());

  // Check extent label exists
  auto *extentLabel = st->preview->findChild<QLabel *>(QStringLiteral("surveyAreaExtentLabel"));
  QVERIFY(extentLabel);
  QVERIFY(!extentLabel->text().isEmpty());

  // Re-opening focuses the existing tab without creating duplicate tab
  st->preview->openSurveyArea();
  QCOMPARE(st->preview->tabCount(), 1);
}

int main(int argc, char *argv[])
{
  if (!QgisRuntime::initialize(QStringLiteral("/usr")))
  {
    qFatal("QgisRuntime::initialize failed");
    return 1;
  }
  TestDataPreview tc;
  const int rc = QTest::qExec(&tc, argc, argv);
  QgisRuntime::shutdown();
  return rc;
}

#include "tst_datapreview.moc"

void TestDataPreview::surveyWellPointsNavigateAndDraggingDoesNot() {
  QTemporaryDir dir;
  auto stack = makeStack(dir.path()); QVERIFY(stack);
  auto *cat = stack->importSvc->catalog();
  for (int i = 0; i < 2; ++i) {
    CatalogEntity well; well.id = QString("well-%1").arg(i); well.name = "同名井";
    well.entityType = "well"; well.hasSurface = true; well.surfaceX = i * 100; well.surfaceY = 100;
    QVERIFY(cat->addEntity(well));
  }
  stack->preview->resize(1100, 700); stack->preview->show(); stack->preview->openSurveyArea();
  auto *canvas = stack->preview->findChild<QgsMapCanvas *>("surveyMapCanvas"); QVERIFY(canvas);
  QTest::qWait(200); // 等全图初始定位与原生布局落定。
  canvas->setExtent(QgsRectangle(-100, 0, 200, 200)); canvas->refresh();
  QSignalSpy selected(stack->preview.get(), &DataPreviewTabs::wellSelected);
  const auto pixel = canvas->mapSettings().mapToPixel().transform(0, 100).toQPointF().toPoint();
  QTest::mousePress(canvas->viewport(), Qt::LeftButton, {}, pixel);
  QTest::mouseMove(canvas->viewport(), pixel + QPoint(70, 0));
  QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, {}, pixel + QPoint(70, 0));
  QTest::qWait(30); QCOMPARE(selected.count(), 0);
  canvas->setExtent(QgsRectangle(-100, 0, 200, 200)); canvas->refresh();
  const auto point = canvas->mapSettings().mapToPixel().transform(0, 100).toQPointF().toPoint();
  QTest::mouseClick(canvas->viewport(), Qt::LeftButton, {}, point);
  QTRY_COMPARE(selected.count(), 1);
  QCOMPARE(selected.first().first().toString(), QString("well-0"));
  QTest::mouseClick(canvas->viewport(), Qt::LeftButton, {}, QPoint(5, 5));
  QTest::qWait(30); QCOMPARE(selected.count(), 1);
}

void TestDataPreview::wellDeviationOpensWithTrajectoryCurveAndTable()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  auto stack = makeStack(dir.path());
  QVERIFY(stack);
  auto *cat = stack->importSvc->catalog();
  CatalogEntity well;
  well.id = QStringLiteral("well-syn-01");
  well.name = QStringLiteral("SYN-01");
  well.entityType = QStringLiteral("well");
  QVERIFY(cat->addEntity(well));

  const QString devPath = dir.filePath(QStringLiteral("SYN-01_dev.dat"));
  QFile f(devPath);
  QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
  f.write("# Well : SYN-01\n0.0 0.0 0.0\n140.5 11.125 270.75\n155.0 12.625 271.25\n");
  f.close();

  QString err;
  DataImportService::ImportOptions opts;
  opts.forceType = QStringLiteral("well_deviation");
  const QString aid = stack->importSvc->importProjectFile(devPath, opts, &err);
  QVERIFY2(!aid.isEmpty(), qPrintable(err));
  if (cat->linksForAsset(aid).isEmpty()) {
    EntityAssetLink link;
    link.entityType = QStringLiteral("well");
    link.entityId = well.id;
    link.assetId = aid;
    link.role = QStringLiteral("trajectory");
    link.unresolved = false;
    QVERIFY2(cat->addLink(link, &err), qPrintable(err));
  }
  stack->preview->resize(1000, 640);
  stack->preview->show();
  stack->preview->openAsset(aid);
  QTest::qWait(150);

  auto *tabs = stack->preview->findChild<QTabWidget *>(QStringLiteral("deviationTabs"));
  QVERIFY2(tabs != nullptr, "well_deviation should open built-in deviationTabs preview");
  QCOMPARE(tabs->count(), 3);
  QVERIFY(stack->preview->findChild<QWidget *>(QStringLiteral("deviationTrajectoryCanvas")) != nullptr);
  QVERIFY(stack->preview->findChild<QWidget *>(QStringLiteral("deviationCurvePanel")) != nullptr);
  auto *tbl = stack->preview->findChild<QTableWidget *>(QStringLiteral("deviationTable"));
  QVERIFY(tbl != nullptr);
  QCOMPARE(tbl->rowCount(), 3);
  QCOMPARE(tbl->item(1, 0)->text(), QStringLiteral("140.50"));
  QVERIFY(!tbl->item(1, 3)->text().isEmpty()); // computed TVD
}

void TestDataPreview::vdbExtendedPreviewsOpenAndCapture()
{
  const QString shotDir = qEnvironmentVariable("PALEO_VDB_EXT_SHOT_DIR");
  if (!shotDir.isEmpty()) {
    PaleoTheme::ensureApplicationFonts();
    PaleoTheme::applyLightTheme();
  }
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  auto stack = makeStack(dir.path());
  QVERIFY(stack);
  auto *cat = stack->importSvc->catalog();
  auto grab = [&](const char *name) {
    if (shotDir.isEmpty()) return;
    QDir().mkpath(shotDir);
    QTest::qWait(120);
    stack->preview->grab().save(QDir(shotDir).filePath(QString::fromLatin1(name)), "PNG");
  };

  // 1) 井斜数据预览截图（含轨迹/曲线/测站表）
  CatalogEntity well;
  well.id = QStringLiteral("well-syn-01");
  well.name = QStringLiteral("SYN-01");
  well.entityType = QStringLiteral("well");
  QVERIFY(cat->addEntity(well));
  const QString devPath = dir.filePath(QStringLiteral("SYN-01_dev.dat"));
  {
    QFile f(devPath);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write("# Well : SYN-01\n0.0 0.0 0.0\n140.5 11.125 270.75\n300.0 24.5 275.0\n480.0 36.25 280.5\n");
  }
  DataImportService::ImportOptions devOpts;
  devOpts.forceType = QStringLiteral("well_deviation");
  QString err;
  const QString devId = stack->importSvc->importProjectFile(devPath, devOpts, &err);
  QVERIFY2(!devId.isEmpty(), qPrintable(err));
  stack->preview->resize(1060, 660);
  stack->preview->show();
  stack->preview->openAsset(devId);
  QTest::qWait(100);
  if (auto *tabs = stack->preview->findChild<QTabWidget *>(QStringLiteral("deviationTabs"))) {
    tabs->setCurrentIndex(0); grab("ext_01_deviation_traj.png");
    tabs->setCurrentIndex(1); grab("ext_02_deviation_curve.png");
    tabs->setCurrentIndex(2); grab("ext_03_deviation_table.png");
  }

  // 2) 油水解释 / 岩性 / 原油性质（vdb_table 内置表预览）
  const QString owPath = dir.filePath(QStringLiteral("HZ19-1-1A_oilwater.json"));
  {
    QFile f(owPath);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(R"json([
      {"Well_Name":"HZ19-1-1A","Top_MD":2100.0,"Bottom_MD":2118.5,"解释结论":"油层","孔隙度(%)":18.6,"渗透率(mD)":42.3,"含油饱和度(%)":68.2},
      {"Well_Name":"HZ19-1-1A","Top_MD":2118.5,"Bottom_MD":2132.0,"解释结论":"油水同层","孔隙度(%)":16.1,"渗透率(mD)":21.7,"含油饱和度(%)":46.5},
      {"Well_Name":"HZ19-1-1A","Top_MD":2132.0,"Bottom_MD":2148.0,"解释结论":"水层","孔隙度(%)":15.4,"渗透率(mD)":18.0,"含油饱和度(%)":12.1},
      {"Well_Name":"HZ19-1-1A","Top_MD":2148.0,"Bottom_MD":2160.0,"解释结论":"干层","孔隙度(%)":6.8,"渗透率(mD)":0.4,"含油饱和度(%)":0.0}
    ])json");
  }
  DataImportService::ImportOptions tblOpts;
  tblOpts.forceType = QStringLiteral("vdb_table");
  const QString owId = stack->importSvc->importProjectFile(owPath, tblOpts, &err);
  QVERIFY2(!owId.isEmpty(), qPrintable(err));
  const auto owVer = cat->currentVersion(owId);
  const QVariantMap owExtra{{QStringLiteral("vdb"),
                             QVariantMap{{QStringLiteral("typeCode"), QStringLiteral("VDB_2206")}}}};
  QVERIFY2(cat->updateVersionExtra(owVer.id, owExtra, &err), qPrintable(err));
  stack->preview->openAsset(owId);
  QTest::qWait(100);
  auto *propTbl = stack->preview->findChild<QTableWidget *>(QStringLiteral("vdbPropertyTable"));
  QVERIFY(propTbl != nullptr);
  QCOMPARE(propTbl->rowCount(), 4);
  grab("ext_04_vdb_oilwater_table.png");

  // 3) 多断层（VDB_302 深度域 3D 断层明细预览）
  const QString fPath = dir.filePath(QStringLiteral("HZ_faults_3d.json"));
  {
    QFile f(fPath);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(R"([
      {"Fault_Name":"F-West","Survey_Name":"XJ30-3D","Index":1,"X":303500,"Y":2361200,"Z":-1420.5},
      {"Fault_Name":"F-West","Survey_Name":"XJ30-3D","Index":1,"X":303560,"Y":2361260,"Z":-1680.0},
      {"Fault_Name":"F-West","Survey_Name":"XJ30-3D","Index":2,"X":303800,"Y":2361450,"Z":-1450.0},
      {"Fault_Name":"F-West","Survey_Name":"XJ30-3D","Index":2,"X":303860,"Y":2361510,"Z":-1710.0},
      {"Fault_Name":"F-East","Survey_Name":"XJ30-3D","Index":1,"X":304100,"Y":2361800,"Z":-1510.0},
      {"Fault_Name":"F-East","Survey_Name":"XJ30-3D","Index":1,"X":304180,"Y":2361860,"Z":-1820.0}
    ])");
  }
  DataImportService::ImportOptions fOpts;
  fOpts.forceType = QStringLiteral("fault");
  const QString fId = stack->importSvc->importProjectFile(fPath, fOpts, &err);
  QVERIFY2(!fId.isEmpty(), qPrintable(err));
  const auto fVer = cat->currentVersion(fId);
  const QVariantMap fExtra{{QStringLiteral("vdb"),
                            QVariantMap{{QStringLiteral("typeCode"), QStringLiteral("VDB_302")}}}};
  QVERIFY2(cat->updateVersionExtra(fVer.id, fExtra, &err), qPrintable(err));
  stack->preview->openAsset(fId);
  QTest::qWait(100);
  auto *fTbl = stack->preview->findChild<QTableWidget *>(QStringLiteral("faultSummaryTable"));
  QVERIFY(fTbl != nullptr);
  QCOMPARE(fTbl->rowCount(), 3);
  grab("ext_05_fault_summary.png");

  // 4) 地震子波预览（Ricker 30 Hz 波形 + 振幅谱 + 采样表）
  const QString wPath = dir.filePath(QStringLiteral("ricker_30hz.json"));
  {
    QJsonArray samples;
    const double dt = 2.0, f0 = 30.0;
    for (int i = -25; i <= 25; ++i) {
      const double t = i * dt * 0.001;
      const double a = 3.14159265358979 * f0 * t;
      const double a2 = a * a;
      samples.append((1.0 - 2.0 * a2) * std::exp(-a2));
    }
    QJsonObject obj{{QStringLiteral("name"), QStringLiteral("Ricker-30Hz")},
                    {QStringLiteral("sampleIntervalMs"), dt},
                    {QStringLiteral("t0Ms"), -50.0},
                    {QStringLiteral("amplitudeScale"), 1.0},
                    {QStringLiteral("samples"), samples}};
    QFile f(wPath);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(QJsonDocument(obj).toJson(QJsonDocument::Compact));
  }
  DataImportService::ImportOptions wOpts;
  wOpts.forceType = QStringLiteral("wavelet");
  const QString wId = stack->importSvc->importProjectFile(wPath, wOpts, &err);
  QVERIFY2(!wId.isEmpty(), qPrintable(err));
  stack->preview->openAsset(wId);
  QTest::qWait(100);
  auto *wTabs = stack->preview->findChild<QTabWidget *>(QStringLiteral("waveletTabs"));
  QVERIFY(wTabs != nullptr);
  QCOMPARE(wTabs->count(), 2);
  wTabs->setCurrentIndex(0); grab("ext_06_wavelet_plot.png");
  wTabs->setCurrentIndex(1); grab("ext_07_wavelet_table.png");

  // 4b) VDB_2268 标准 JSON 地震子波（含数组根与 Welborel_No 原文拼写）
  const QString w2Path = dir.filePath(QStringLiteral("vdb2268_wavelet.json"));
  {
    QJsonObject o{{QStringLiteral("Wavelet_Name"), QStringLiteral("VDB2268-Ricker")},
                  {QStringLiteral("Sample_Rate"), 2},
                  {QStringLiteral("Wavelet_Length"), 5},
                  {QStringLiteral("Vec_Value"), QStringLiteral("[0.0,-0.25,1.0,-0.25,0.0]")},
                  {QStringLiteral("Main_Frequency"), 30.0},
                  {QStringLiteral("Welborel_No"), QStringLiteral("WB-01")}};
    QFile f(w2Path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(QJsonDocument(QJsonArray{o}).toJson(QJsonDocument::Compact));
  }
  const WaveletPreview wp = PreviewDocService::waveletPreviewAt(w2Path);
  QVERIFY2(wp.ok, qPrintable(wp.error));
  QCOMPARE(wp.name, QStringLiteral("VDB2268-Ricker"));
  QCOMPARE(wp.samples.size(), 5);
  QVERIFY(wp.metaLines.contains(QStringLiteral("Welborel_No: WB-01")));
}
