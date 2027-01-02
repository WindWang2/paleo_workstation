// 层：视图
#include "datapreviewtabs.h"
#include "datapreviewtabs_internal.h"
#include <QPointer>

using namespace paleo::datapreview_detail;

// 画布 CRS 钉到图层真实坐标系（addMapLayer 之前调用）：缺省局部网格是
// Engineering CRS，会被 canOverlay 正确拒绝在线底图叠加（古地理图预览
// 「不能加载底图」的根因）。与井位/测区/GeoJSON 相图页同纪律。
template<typename LayerT>
LayerT *pinPreviewCrsToLayer(PreviewMapPage *page, LayerT *layer)
{
  if (layer->crs().isValid())
    page->mapCanvas()->setOverrideCrs(layer->crs());
  return layer;
}

#include "../paleotheme_tokens.h"
#include "../paleoicons.h"
#include "../../qgis/previewrendercache.h"
#include "../../domain/faciescatalog.h"
#include "../../domain/seismicclusterproduct.h"
#include "../../domain/singlefactorrequest.h"
#include "previewhistogramwidget.h"
#include "previewidentifypanel.h"
#include "previewmappage.h"
#include "previewmapstates.h"
#include "previewprofilepanel.h"
#include "previewtocpanel.h"
#include "../../qgis/facieshierarchyrenderer.h"
#include "../../qgis/factorstylewriter.h"
#include "../../qgis/mappingartifactwriter.h"
#include "../../qgis/previewrasteranalysis.h"
#include "../../qgis/qgisstyleservice.h"
#include "../../qgis/samplepointstyle.h"

#include <qgsmapcanvas.h>
#include <qgsrasterlayer.h>
#include <qgsvectorlayer.h>
#include <qgsfields.h>
#include <qgssinglebandpseudocolorrenderer.h>
#include <qgsrastershader.h>
#include <qgscolorrampshader.h>

#include <QAction>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

namespace
{
  QVariantList previewFacies(CatalogQuery catalog, const CatalogAsset &asset,
                             const CatalogVersion &version)
  {
    const auto frozen = version.extra.value(QStringLiteral("facies")).toList();
    const auto horizon = version.extra.value(QStringLiteral("horizon")).toString();
    if (!frozen.isEmpty() || !catalog || horizon.isEmpty() || asset.type == QLatin1String("paleogeographic_map"))
      return frozen;
    const QString name = QStringLiteral("facies-schema-%1").arg(horizon);
    for (const auto &candidate : catalog->assets()) {
      if (candidate.type == QLatin1String("facies_schema") && candidate.displayName == name)
        return catalog->currentVersion(candidate.id).extra.value(QStringLiteral("facies")).toList();
    }
    return {};
  }

  // 非相类点/面层的通用呈现（P5-W2 起 #538 规模闸口径下从
  // buildMapProductContent 拆出）：井点因子层走样点表达（井名 + factor_value
  // 双行实际值，与主图/历史成果/导出同一契约），不落入 name/NAME/id/fid/
  // 首字段回退——那会把 well_id 当标签且丢因子值；其余矢量维持原有回退。
  void applyNonFaciesVectorPresentation(QgsVectorLayer *vlayer)
  {
    if (!vlayer)
      return;
    if (PaleoSamplePointStyle::isWellFactorPoints(vlayer))
    {
      PaleoSamplePointStyle::applyWellFactorLabels(vlayer);
      return;
    }
    QString labelField;
    for (const QString &cand : {QStringLiteral("相"), QStringLiteral("微相"), QStringLiteral("亚相"),
                                QStringLiteral("facies"), QStringLiteral("name"), QStringLiteral("NAME"),
                                QStringLiteral("id"), QStringLiteral("fid")})
    {
      if (vlayer->fields().indexOf(cand) >= 0)
      {
        labelField = cand;
        break;
      }
    }
    if (labelField.isEmpty() && !vlayer->fields().isEmpty())
      labelField = vlayer->fields().at(0).name();

    if (!labelField.isEmpty())
      applyFaciesRendererToLayer(vlayer, labelField);
  }
} // namespace

QWidget *DataPreviewTabs::buildMapProductContent(
    CatalogQuery cat, const CatalogAsset &asset, const CatalogVersion &v,
    const QString &abs, const QString &assetId, QWidget *host, QVBoxLayout *lay)
{
  const QString layerType = v.extra.value(QStringLiteral("source_type"), v.extra.value(QStringLiteral("layer_type"))).toString();
  bool isRaster = false;
  // 资产格式来自首版，旧工程的同一资产可以同时有多种版本格式。
  const QString suffix = QFileInfo(abs).suffix().toLower();
  const QStringList rasterFormats{QStringLiteral("tif"), QStringLiteral("tiff")};
  const QStringList vectorFormats{QStringLiteral("gpkg"), QStringLiteral("geojson")};
  if (layerType == QLatin1String("raster") || layerType == QLatin1String("vector"))
    isRaster = layerType == QLatin1String("raster");
  else if (rasterFormats.contains(suffix) || vectorFormats.contains(suffix))
    isRaster = rasterFormats.contains(suffix);
  else if (rasterFormats.contains(asset.format) || vectorFormats.contains(asset.format))
    isRaster = rasterFormats.contains(asset.format);
  else if (asset.type == QLatin1String("seismic_prediction") ||
           asset.type == QLatin1String("composed_facies") ||
           asset.type == QLatin1String("single_factor_raster") ||
           asset.type == QLatin1String("single_factor_cartographic_work") ||
           asset.type == QLatin1String("facies_fusion_raster"))
    isRaster = true;

  const QString title = v.extra.value(QStringLiteral("title"), asset.displayName).toString();

  if (isRaster)
  {
    auto raster = std::make_unique<QgsRasterLayer>(abs, title, QStringLiteral("gdal"));
    bool continuousStyle = false;
    if (!raster->isValid() || raster->extent().isEmpty())
    {
      lay->addWidget(PreviewMapStates::buildErrorPage(
                         tr("无法读取成果栅格图件"), abs, host, tr("重试"),
                         [this, assetId] { rebuildAssetTab(assetId); }),
                     1);
      return host;
    }

    addRasterPyramidHint(m_doc, raster.get(), assetId, host, lay);

    auto *page = new PreviewMapPage(host);
    page->setTaskService(m_doc ? m_doc->taskService() : nullptr);
    page->setObjectName(QStringLiteral("mapProductPreviewPage"));
    page->setAssetKey(PreviewRenderCache::projectAssetKey(cat->projectDir(), assetId));
    page->setRenderCacheIdentity(PreviewRenderCache::projectAssetKey(cat->projectDir(), assetId), v.id);
    page->mapCanvas()->canvas()->setObjectName(QStringLiteral("mapProductCanvas"));
    page->decorations()->setObjectName(QStringLiteral("mapProductDecorManager"));

    if (v.extra.value(QStringLiteral("provisional")).toBool())
      page->decorations()->setWatermarkEnabled(true);

    const QString styledKind = v.extra.value(QStringLiteral("kind"), asset.type).toString();
    const QString styledSource = v.extra.value(QStringLiteral("value_source")).toString();
    const bool analysisRaster =
        paleo::singlefactor::isAnalysisFactorRaster(styledKind, styledSource);
    const bool cartographic =
        paleo::singlefactor::rejectsQuantitativeUse(styledKind, styledSource);
    const QString factorId = v.extra.value(QStringLiteral("factor_id")).toString();

    if ((analysisRaster || cartographic || !factorId.isEmpty()) && !factorId.isEmpty())
    {
      FactorStyleWriter::applyTo(raster.get(), factorId);
    }
    else if (paleo::seismic::isRawClusterProduct(asset.type))
      QgisStyleService::applySeismicClusterStyle(raster.get(), v.extra.value("cluster_ids").toList());
    else if (asset.type != "paleogeographic_map" || !v.extra.value(QStringLiteral("facies")).toList().isEmpty())
    {
      auto faciesList = previewFacies(cat, asset, v);
      if (faciesList.isEmpty() &&
          (styledKind.contains(QLatin1String("prediction")) ||
           styledKind.contains(QLatin1String("facies")) ||
           asset.type.contains(QLatin1String("prediction")) ||
           asset.type.contains(QLatin1String("facies"))))
      {
        faciesList = FaciesCatalog::defaults();
      }

      if (!faciesList.isEmpty())
      {
        MappingArtifactWriter::applyFaciesStyle(raster.get(), faciesList);
      }
      else
      {
        continuousStyle = true;
      }
    }

    QgsRasterLayer *rawRaster = raster.release();
    rawRaster->setParent(host);
    page->addMapLayer(pinPreviewCrsToLayer(page, rawRaster), title, abs);

    // 统计面板 (D5.5)
    {
      auto *statsPage = new QWidget(page);
      auto *statsLay = new QFormLayout(statsPage);
      const auto addStat = [&statsLay, statsPage](const QString &k, const QString &val,
                                                  const QString &objectName) {
        auto *l = new QLabel(val, statsPage);
        l->setObjectName(objectName);
        l->setFont(monoFont());
        l->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        statsLay->addRow(k, l);
      };
      addStat(tr("最小值"), tr("计算中…"), QStringLiteral("mapProductStatMin"));
      addStat(tr("最大值"), tr("计算中…"), QStringLiteral("mapProductStatMax"));
      addStat(tr("均值"), tr("计算中…"), QStringLiteral("mapProductStatMean"));
      addStat(tr("标准差"), tr("计算中…"), QStringLiteral("mapProductStatStd"));
      addStat(tr("有效像元占比"), tr("计算中…"),
              QStringLiteral("mapProductStatValid"));
      page->addAnalysisTab(tr("统计"), statsPage);
      const QPointer<QgsRasterLayer> statsRaster = rawRaster;
      const auto styleTouched = rasterStyleTouchedGuard(page, statsRaster); // 「样式未换」哨兵
      PreviewRasterAnalysis::requestSummary(
          abs, m_doc ? m_doc->taskService() : nullptr, page,
          [page, statsRaster, styleTouched,
           continuousStyle](const PreviewRasterAnalysis::BandSummary &sum) {
            if (!sum.valid || !statsRaster) {
              if (statsRaster) // 失败/取消也落地，不留「计算中…」（诚实状态）
                markStatsUnavailable(page, "mapProductStat");
              return;
            }
            setStatLabel(page, "mapProductStatMin", QString::number(sum.min, 'f', 2));
            setStatLabel(page, "mapProductStatMax", QString::number(sum.max, 'f', 2));
            setStatLabel(page, "mapProductStatMean", QString::number(sum.mean, 'f', 2));
            setStatLabel(page, "mapProductStatStd", QString::number(sum.stdDev, 'f', 2));
            setStatLabel(page, "mapProductStatValid",
                         QStringLiteral("%1%").arg(sum.validRatio() * 100, 0, 'f', 1));
            if (continuousStyle && !*styleTouched) {
              PreviewRasterAnalysis::applyPseudoColorRenderer(
                  statsRaster, 1, sum.min, sum.max,
                  *PreviewRasterAnalysis::rampPreset(
                      QStringLiteral("depthBlues")),
                  false, PreviewRasterAnalysis::Classification::Continuous);
              page->mapCanvas()->canvas()->refresh();
            }
          });
    }

    // 直方图面板 (D2.3/D5.8)
    {
      auto *histPage = new QWidget(page);
      auto *histLay = new QVBoxLayout(histPage);
      histLay->setContentsMargins(PaleoTheme::tokens().spacingXs, PaleoTheme::tokens().spacingXs,
                                  PaleoTheme::tokens().spacingXs, PaleoTheme::tokens().spacingXs);
      auto *hist = new PreviewHistogramWidget(false, histPage);
      hist->setObjectName(QStringLiteral("mapProductHistogram"));
      auto histogramGeneration = std::make_shared<quint64>(0);
      auto *histogramTasks = m_doc ? m_doc->taskService() : nullptr;
      const QPointer<QgsRasterLayer> selected = rawRaster;
      const auto refreshHist = [hist, selected, abs, histogramGeneration,
                                histogramTasks](int bins) {
        if (!selected)
          return;
        const auto generation = ++*histogramGeneration;
        PreviewRasterAnalysis::requestHistogram(
            abs, bins, histogramTasks, hist,
            [hist, selected, histogramGeneration,
             generation](const PreviewRasterAnalysis::Histogram &result) {
              if (!selected || generation != *histogramGeneration)
                return;

              hist->setHistogram(result);
              if (auto *r = dynamic_cast<QgsSingleBandPseudoColorRenderer *>(
                      selected->renderer()))
                if (auto *fn = r->shader()->rasterShaderFunction())
                  hist->setStretchMarks(fn->minimumValue(), fn->maximumValue());
            });
      };
      refreshHist(64);
      QObject::connect(hist, &PreviewHistogramWidget::binsChanged, histPage, refreshHist);
      QObject::connect(page->tocPanel(), &PreviewTocPanel::rasterStyleChanged, histPage,
                       [refreshHist, hist] { refreshHist(hist->bins()); });
      histLay->addWidget(hist, 1);
      page->addAnalysisTab(tr("直方图"), histPage);
    }

    // 剖面功能 (D5.1)
    QObject::connect(
        page, &PreviewMapPage::profileLineDrawn, host,
        [page, abs, tasks = m_doc ? m_doc->taskService() : nullptr](
            const QgsPointXY &p1, const QgsPointXY &p2, int total) {
          PreviewRasterAnalysis::requestProfile(
              abs, p1, p2, tasks, page,
              [page, p1, p2,
               total](const QVector<PreviewRasterAnalysis::ProfileSample>
                          &samples) {
                if (samples.isEmpty())
                  return; // 读取失败/取消的空回调不留空「剖面 N」图例项
                QVector<PreviewProfilePanel::Sample> pts;
                pts.reserve(samples.size());
                for (const auto &sm : samples)
                  pts.append({sm.distance, sm.value, sm.valid});
                page->profilePanel()->addProfile(tr("剖面 %1").arg(total), pts,
                                                 p1, p2);
              });
        });
    page->setProfileEnabled(true);

    lay->addWidget(page, 1);

    QTimer::singleShot(0, host, [page]() {
      page->mapCanvas()->zoomToFullExtent();
      page->primeRenderCache();
      if (!page->mapCanvas()->overlayVisible())
        page->showLowResSnapshot();
    });

    return host;
  }
  else
  {
    QString layerSource = abs;
    const QString sourceSuffix = v.extra.value(QStringLiteral("source_suffix")).toString();
    if (!sourceSuffix.isEmpty() && !layerSource.contains(QLatin1Char('|')))
      layerSource += sourceSuffix;

    auto vlayer = std::make_unique<QgsVectorLayer>(
        layerSource, title, QStringLiteral("ogr"));
    if (!vlayer->isValid() && !sourceSuffix.isEmpty())
    {
      vlayer = std::make_unique<QgsVectorLayer>(abs, title, QStringLiteral("ogr"));
    }
    if (!vlayer->isValid() && abs.endsWith(QLatin1String(".gpkg"), Qt::CaseInsensitive))
    {
      for (const QString &sub : {QStringLiteral("|layername=facies_polygons"),
                                 QStringLiteral("|layername=features"),
                                 QStringLiteral("|layername=contours")})
      {
        vlayer = std::make_unique<QgsVectorLayer>(abs + sub, title, QStringLiteral("ogr"));
        if (vlayer->isValid())
          break;
      }
    }

    if (!vlayer->isValid())
    {
      lay->addWidget(PreviewMapStates::buildErrorPage(
                         tr("无法读取成果矢量图件"), abs, host, tr("重试"),
                         [this, assetId] { rebuildAssetTab(assetId); }),
                     1);
      return host;
    }

    auto *page = new PreviewMapPage(host);
    page->setTaskService(m_doc ? m_doc->taskService() : nullptr);
    page->setObjectName(QStringLiteral("mapProductPreviewPage"));
    page->setAssetKey(PreviewRenderCache::projectAssetKey(cat->projectDir(), assetId));
    page->setRenderCacheIdentity(PreviewRenderCache::projectAssetKey(cat->projectDir(), assetId), v.id);
    page->mapCanvas()->canvas()->setObjectName(QStringLiteral("mapProductCanvas"));
    page->decorations()->setObjectName(QStringLiteral("mapProductDecorManager"));

    const QString styledKind = v.extra.value(QStringLiteral("kind"), asset.type).toString();
    if (styledKind == QLatin1String("contour_lines") ||
        styledKind == QLatin1String("single_factor_cartographic_contour") ||
        asset.type == QLatin1String("contour_lines"))
    {
      QgisStyleService::applyContourLayerStyle(vlayer.get());
    }
    else if (paleo::seismic::isRawClusterProduct(asset.type))
      QgisStyleService::applySeismicClusterStyle(vlayer.get(), v.extra.value("cluster_ids").toList());
    else if (asset.type != "paleogeographic_map" || !v.extra.value(QStringLiteral("facies")).toList().isEmpty())
    {
      auto faciesList = previewFacies(cat, asset, v);
      if (faciesList.isEmpty() && vlayer->fields().indexOf(QStringLiteral("facies_code")) >= 0)
      {
        faciesList = FaciesCatalog::defaults();
      }

      if (vlayer->fields().indexOf(QStringLiteral("facies_code")) >= 0)
      {
        FaciesHierarchyRenderer::apply(vlayer.get(), faciesList, QString());
        // 连续单因素面标区间；其他面只标相名，井点保留井名＋相名。
        MappingArtifactWriter::applyFaciesLabels(
            vlayer.get(),
            vlayer->fields().indexOf(QStringLiteral("value_min")) >= 0 &&
                    vlayer->fields().indexOf(QStringLiteral("value_max")) >= 0
                ? 4
                : MappingArtifactWriter::defaultFaciesLabelMode(vlayer.get()));
      }
      else
      {
        applyNonFaciesVectorPresentation(vlayer.get());
      }
    }

    MappingArtifactWriter::restoreVectorCrs(vlayer.get());
    QgsVectorLayer *rawVector = vlayer.release();
    rawVector->setParent(host);
    page->addMapLayer(pinPreviewCrsToLayer(page, rawVector), title, abs);

    // 属性表按钮
    auto *tableAction = new QAction(
        PaleoIcons::qgisTheme(QStringLiteral("mActionOpenTable.svg")),
        tr("属性表"), page);
    tableAction->setObjectName(QStringLiteral("previewAction_openAttrTable"));
    tableAction->setToolTip(tr("打开要素属性表"));
    QObject::connect(tableAction, &QAction::triggered, page, [page, rawVector] {
      auto *dlg = new PreviewAttributeTableDialog(rawVector, page);
      dlg->show();
    });
    page->addToolBarAction(tableAction);

    // 标注开关按钮
    auto *labelAction = new QAction(
        PaleoIcons::qgisTheme(QStringLiteral("mActionLabeling.svg")),
        tr("标注"), page);
    labelAction->setObjectName(QStringLiteral("previewAction_toggleLabels"));
    labelAction->setCheckable(true);
    labelAction->setChecked(rawVector->labelsEnabled());
    labelAction->setToolTip(tr("显示/隐藏要素标注"));
    QObject::connect(labelAction, &QAction::toggled, page, [rawVector, page](bool on) {
      rawVector->setLabelsEnabled(on);
      page->mapCanvas()->canvas()->refresh();
    });
    page->addToolBarAction(labelAction);

    lay->addWidget(page, 1);

    QTimer::singleShot(0, host, [page]() {
      page->mapCanvas()->zoomToFullExtent();
      page->primeRenderCache();
      if (!page->mapCanvas()->overlayVisible())
        page->showLowResSnapshot();
    });

    return host;
  }
}
