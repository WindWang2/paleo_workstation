// 层：视图
#include "datapreviewtabs.h"
#include "datapreviewtabs_internal.h"
#include <qgsmapcanvas.h>

#include <QAction>
#include "../notifications/paleonotify.h"

// 共享辅助来自内部头——与 datapreviewtabs.cpp 用同一 using 引入（族内先例：
// datapreviewtabworkbook/tabxml 同款）。
using namespace paleo::datapreview_detail;

// ---- D2.10 同目录组图：叠一层同目录可地图化资产（geojson/带配准图片/
// 层位栅格）。不支持的类型如实跳过，不造假层。----
void DataPreviewTabs::addSiblingOverlayButton(CatalogQuery catalog, const QString &sourcePath,
                                               const QString &assetId, PreviewMapPage *page, QWidget *owner)
{
  const auto siblings = PreviewMapStates::siblingMappableAssets(
      catalog, sourcePath, [this](const CatalogVersion &v) { return m_doc->absolutePathForVersion(v); });
  QVector<QPair<QString, QString>> others;
  for (const auto &sib : siblings)
    if (sib.first != assetId)
      others.append(sib);
  if (others.isEmpty())
    return;
  auto *overlayBtn = new QToolButton(page);
  overlayBtn->setObjectName(QStringLiteral("siblingOverlayButton"));
  overlayBtn->setText(tr("同目录叠加"));
  overlayBtn->setToolTip(tr("把同目录下的相图/配准图片/层位栅格叠加到本预览"));
  overlayBtn->setPopupMode(QToolButton::InstantPopup);
  auto *menu = new QMenu(overlayBtn);
  for (const auto &sib : others)
  {
    QAction *act = menu->addAction(sib.second);
    QObject::connect(act, &QAction::triggered, owner, [this, page, sib, owner]() {
      addSiblingOverlayLayer(page, sib.first, sib.second, owner);
    });
  }
  overlayBtn->setMenu(menu);
  page->addToolBarWidget(overlayBtn);
}

void DataPreviewTabs::addSiblingOverlayLayer(PreviewMapPage *page, const QString &sibAssetId,
                                             const QString &sibName, QWidget *owner)
{
  const auto fail = [page, owner, sibName](const QString &why) {
    QWidget *host = page ? static_cast<QWidget *>(page) : owner;
    if (!host)
      return;
    const QString text = sibName.isEmpty()
                             ? why
                             : DataPreviewTabs::tr("无法叠加「%1」：%2").arg(sibName, why);
    PaleoNotify::warning(host, DataPreviewTabs::tr("同目录叠加失败"), text);
  };
  if (!page || !m_doc || sibAssetId.isEmpty())
  {
    fail(tr("预览页或目录未就绪"));
    return;
  }
  CatalogQuery cat = m_doc->catalogQuery();
  const CatalogAsset asset = cat->assetById(sibAssetId);
  if (asset.id.isEmpty())
  {
    fail(tr("目录里找不到该资产"));
    return;
  }
  const CatalogVersion v = cat->currentVersion(sibAssetId);
  const QString abs = m_doc->absolutePathForVersion(v);
  if (abs.isEmpty() || !QFile::exists(abs))
  {
    const QString shown = abs.isEmpty() ? sibName : QFileInfo(abs).fileName();
    fail(abs.isEmpty() ? tr("没有可用的文件路径")
                       : tr("文件不存在（%1）").arg(shown.isEmpty() ? abs : shown));
    return;
  }

  if (asset.type == QLatin1String("geojson") ||
      (asset.type == QLatin1String("boundary") &&
       abs.endsWith(QLatin1String(".geojson"), Qt::CaseInsensitive)))
  {
    auto *vl = new QgsVectorLayer(abs, sibName, QStringLiteral("ogr"));
    vl->setParent(owner);
    if (!vl->isValid())
    {
      vl->deleteLater();
      fail(tr("图层打不开"));
      return;
    }
    QString field;
    for (const QgsField &f : vl->fields())
    {
      const QString n = f.name();
      if (n == QStringLiteral("相") || n.contains(QStringLiteral("相")) ||
          n.compare(QLatin1String("facies"), Qt::CaseInsensitive) == 0)
      {
        field = n;
        break;
      }
    }
    if (!field.isEmpty())
      applyFaciesRendererToLayer(vl, field);
    page->addMapLayer(vl, sibName, abs);
    return;
  }
  if (asset.type == QLatin1String("image_reference"))
  {
    if (PreviewMapStates::detectWorldFile(abs).isEmpty())
    {
      fail(tr("图片未配准，不能叠到地图")); // D2.7：未配准图片不进地图
      return;
    }
    auto *rl = new QgsRasterLayer(abs, sibName, QStringLiteral("gdal"));
    rl->setParent(owner);
    if (!rl->isValid() || rl->extent().isEmpty())
    {
      rl->deleteLater();
      fail(rl->isValid() ? tr("图层范围为空") : tr("图层打不开"));
      return;
    }
    page->addMapLayer(rl, sibName, abs);
    return;
  }
  if (asset.type == QLatin1String("horizon"))
  {
    CatalogVersion best;
    for (const CatalogVersion &cv : cat->versionsForAsset(sibAssetId))
      if (cv.stage == QLatin1String("DERIVED") && cv.versionNumber >= best.versionNumber)
        best = cv;
    if (best.id.isEmpty())
    {
      fail(tr("没有派生栅格"));
      return;
    }
    const QString tif = m_doc->absolutePathForVersion(best);
    if (tif.isEmpty() || !QFile::exists(tif))
    {
      fail(tr("派生栅格文件不存在"));
      return;
    }
    auto *rl = new QgsRasterLayer(tif, sibName, QStringLiteral("gdal"));
    rl->setParent(owner);
    if (!rl->isValid() || rl->extent().isEmpty())
    {
      rl->deleteLater();
      fail(rl->isValid() ? tr("派生栅格范围为空") : tr("派生栅格打不开"));
      return;
    }
    PreviewRasterAnalysis::requestSummary(
        tif, m_doc ? m_doc->taskService() : nullptr, owner,
        [rl, page](const PreviewRasterAnalysis::BandSummary &sum) {
          if (!sum.valid)
            return;
          PreviewRasterAnalysis::applyPseudoColorRenderer(
              rl, 1, sum.min, sum.max,
              *PreviewRasterAnalysis::rampPreset(QStringLiteral("terrain")),
              false, PreviewRasterAnalysis::Classification::Continuous);
          page->mapCanvas()->canvas()->refresh();
        });
    page->addMapLayer(rl, sibName, tif);
    return;
  }
  fail(asset.type.isEmpty() ? tr("不支持叠加此类型")
                            : tr("不支持叠加类型 %1").arg(asset.type));
}
