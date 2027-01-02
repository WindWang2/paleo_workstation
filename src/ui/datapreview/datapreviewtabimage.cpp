// 层：视图
#include "datapreviewtabs.h"
#include "datapreviewtabs_internal.h"

// 共享辅助来自内部头——与 datapreviewtabs.cpp 用同一 using 引入。
using namespace paleo::datapreview_detail;
#include "../paleoviewport.h"
#include "../paleotheme_tokens.h" // DESIGN.md token 出口（颜色/字阶/活体样式共用）
#include "../paleoicons.h" // 角落最大化/还原自绘图标
#include "../../qgis/previewrendercache.h"
#include "../../domain/seismic/nicestep.h"
#include "../../domain/wellrecords.h"     // WellTopRecord/TimeDepthTable（domain 纯数据）
#include "../../domain/sectiontrace.h"    // SegyTrace/SegySectionGrid（domain 纯数据）
#include "../../services/lasdoctypes.h"              // LasCurve/LasDoc（经 services 门面，PR-3.3 不再直连 io/）
#include "../../services/imagelod.h"      // 图片 LOD：解码期降采样装载（未配准大图护栏）
#include "../../services/previewdoc.h"    // 唯一数据门面——解析/解码/SHA/PDF 编排全经它（W1）
#include "../../services/welllogset.h"    // 井曲线并集（综合柱状图；只读 ~C 头）
#include "../../services/paleotask.h" // PaleoTask 进度/取消（地震转码区）
#include "../seismic3d/seismic3dviewpanel.h"
#include "../seismicsection/seismicsectioncanvas.h"
#include "../wellcomposite/wellcompositepanel.h"
#include "../decorations/paleodecorations.h"
#include "previewhistogramwidget.h"
#include "previewmappage.h"
#include "previewmapstates.h"
#include "previewprofilepanel.h"
#include "previewtocpanel.h"
#include "../../qgis/factorcontour.h"
#include "../../qgis/previewrasteranalysis.h"
#include <qgsmapcanvas.h>
#include <qgslayertreemapcanvasbridge.h>
#include <qgsmaptoolpan.h>
#include <qgsproject.h>
#include <qgsrasterbandstats.h>
#include <qgsrasterdataprovider.h>
#include <qgsrasterlayer.h>
#include <qgsrastershader.h>
#include <qgscolorrampshader.h>
#include <qgscolorrampimpl.h>
#include <qgssinglebandpseudocolorrenderer.h>
#include <qgsrubberband.h>
#include <qgsexpression.h>
#include <qgsgeometry.h>
#include <qgsvectorlayer.h>
#include <qgsfields.h>
#include <qgscategorizedsymbolrenderer.h>
#include <qgssinglesymbolrenderer.h>
#include <qgssymbol.h>
#include <qgsfillsymbol.h>
#include <qgsmarkersymbol.h>
#include <qgsmarkersymbollayer.h>
#include <qgslinesymbol.h>
#include <qgspallabeling.h>
#include <qgsvectorlayerlabeling.h>
#include <qgstextbuffersettings.h>
#include <QButtonGroup>
#include <QTimer>
#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QCryptographicHash>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QFileInfo>
#include <QHeaderView>
#include <QDesktopServices>
#include <QFile>
#include <QHBoxLayout>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMenu>
#include "../notifications/paleonotify.h"
#include <QPainter>
#include <QPointer>
#include <QMouseEvent>
#include <QPdfDocument>
#include <QPdfView>
#include <QPixmap>
#include <QScreen>
#include <QtMath>
#include "../common/fittedimageview.h"
#include "../common/layouthelpers.h"
#include "../paleotheme.h"
#include <QPushButton>
#include <QProgressBar>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QToolButton>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTableWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <cmath>
#include <limits>
#include "datapreviewtabs_internal.h"

// 方向20 轮4：buildContent 的「image_reference」分支按资产类型析出。
// 共享辅助来自内部头，与主文件同一 using。
// 段内的 page 是本段新建的 PreviewMapPage，与 buildContent 那个被
// Q_UNUSED 丢弃的 page 形参同名但无关，故本函数签名不收它。

QWidget *DataPreviewTabs::buildImageReferenceContent(
    CatalogQuery cat, const CatalogAsset &asset, const CatalogVersion &v,
    const QString &abs, const QString &assetId, QWidget *host, QVBoxLayout *lay)
{
  // D2.7：有 world file/配准边车 → 栅格上图；未配准 → 图片查看器 + 引导。
  // 托管副本身旁没有边车、源目录有 → 成对搬进临时目录再上图（GDAL 只认
  // 数据文件旁的边车）。
  const auto georefPair =
      PreviewMapStates::stageGeorefPairIfNeeded(abs, v.sourceUri, host);
  const QString worldFile = georefPair.second;
  if (!worldFile.isEmpty())
  {
    auto raster = std::make_unique<QgsRasterLayer>(georefPair.first, asset.displayName,
                                                   QStringLiteral("gdal"));
    if (raster->isValid() && !raster->extent().isEmpty())
    {
      auto *page = new PreviewMapPage(host);
      page->setTaskService(m_doc ? m_doc->taskService() : nullptr);
      page->setObjectName(QStringLiteral("imagePreviewPage"));
      page->setAssetKey(PreviewRenderCache::projectAssetKey(cat->projectDir(), assetId));
      page->setRenderCacheIdentity(PreviewRenderCache::projectAssetKey(cat->projectDir(), assetId), v.id);
      page->mapCanvas()->canvas()->setObjectName(QStringLiteral("imageMapCanvas"));
      page->decorations()->setObjectName(QStringLiteral("imageDecorManager"));
      page->setProfileEnabled(false); // 影像非连续值面——剖面采样无意义
      QgsRasterLayer *rasterRaw = raster.release();
      rasterRaw->setParent(host);
      page->addMapLayer(rasterRaw, asset.displayName, abs);
      // D2.11 大图（>50MB 无金字塔）提示：降级仍可用。
      addRasterPyramidHint(m_doc, rasterRaw, assetId, host, lay);
      lay->addWidget(page, 1);
      lay->addWidget(caption8(tr("已按配准边车 %1 上图（RGB 影像原色）")
                                  .arg(QFileInfo(worldFile).fileName()),
                              host));
      QTimer::singleShot(0, host, [page, rasterRaw]() {
        page->mapCanvas()->zoomToLayer(rasterRaw);
        page->primeRenderCache();
        if (!page->mapCanvas()->overlayVisible())
          page->showLowResSnapshot();
      });
      return host;
    }
  }
  // 未配准 → 图片查看器（原行为）+ 「去配准」引导入口（D2.7）。
  // Decode once for a full-screen document, with a bounded physical pixel budget.
  // Changing docks, entering focus mode and moving between screens only change the view transform.
  constexpr int maxEdge = 4096;
  const auto *screen = host->screen();
  const int edge = screen ? qBound(1, qCeil(qMax(screen->size().width(), screen->size().height()) *
                                           screen->devicePixelRatio()), maxEdge) : maxEdge;
  const auto img = paleo::imagelod::loadThumbnail(abs, edge);
  if (img.isNull())
  {
    lay->addWidget(failureState(assetId, tr("无法解析图片"), host), 1);
    return host;
  }
  // 紧凑单行顶栏（32~36px）：收敛文件名/尺寸、未配准提示与「去配准…」入口，
  // 消除原底部约 75px 空白页脚，让沉积相图占据最大主视口。
  lay->setSpacing(0);
  const auto &tok = PaleoTheme::tokens();
  auto *topBar = new QWidget(host);
  topBar->setObjectName(QStringLiteral("imageRefToolbar"));
  PaleoTheme::styleSurfaceContainer(topBar, PaleoTheme::SurfaceRole::SurfaceAlt);
  topBar->setFixedHeight(qMax(32, host->fontMetrics().height() + 12));
  auto *barLay = new QHBoxLayout(topBar);
  barLay->setContentsMargins(tok.spacingSm, 2, tok.spacingSm, 2);
  barLay->setSpacing(tok.spacingSm);
  const QString dimText = img.fullSize.isValid()
      ? tr("%1 · %2×%3").arg(asset.displayName).arg(img.fullSize.width()).arg(img.fullSize.height())
      : asset.displayName;
  auto *titleLbl = new QLabel(dimText, topBar);
  titleLbl->setObjectName(QStringLiteral("imageRefTitleLabel"));
  PaleoTheme::styleMutedCaption(titleLbl);
  titleLbl->setMinimumWidth(0);
  titleLbl->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  titleLbl->setToolTip(dimText);
  barLay->addWidget(titleLbl, 1);
  auto *warn = warnLabel(tr("未配准，不加入地图"), topBar); // §4
  // 32px 固定高顶栏内不折行，窄窗格下省略显示，全文经 tooltip 可读。
  warn->setWordWrap(false);
  warn->setMinimumWidth(0);
  warn->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
  warn->setToolTip(warn->text());
  barLay->addWidget(warn);
  auto *regGuideBtn = new QPushButton(tr("去配准…"), topBar);
  regGuideBtn->setObjectName(QStringLiteral("goRegisterGuideBtn"));
  regGuideBtn->setToolTip(tr("把这张平面相图配准到工程测网"));
  paleo::ui::compactButton(regGuideBtn);
  connect(regGuideBtn, &QPushButton::clicked, host, [this, host]() {
    PaleoNotify::report(
        host, tr("去配准"),
        tr("配准两条路：\n"
           "· 在图片旁放同名 world file（.wld/.pgw/.jgw，六参数文本）——"
           "重新打开预览即按栅格上图；\n"
           "· 或把相图界线转为 GeoJSON，用 D11「临时配准（手工仿射）」"
           "登记为 DERIVED 版本。"));
  });
  barLay->addWidget(regGuideBtn);
  lay->addWidget(topBar);
  lay->addWidget(paleo::ui::createDivider(host));

  auto *view = new paleo::ui::FittedImageView(paleo::ui::FittedImageView::Mode::FitOnly, host);
  view->setObjectName(QStringLiteral("unregisteredMapImageView"));
  view->setAccessibleName(asset.displayName);
  view->setPhoto(QPixmap::fromImage(img.thumbnail));
  if (img.fullSize.isValid() && img.thumbnail.size() != img.fullSize)
    view->setToolTip(tr("原图 %1×%2 像素，预览已降采样显示")
                         .arg(img.fullSize.width()).arg(img.fullSize.height()));
  lay->addWidget(view, 1);
  return host;
}
