// 层：视图
#include "datapreviewtabs.h"
#include "datapreviewtabs_internal.h"
#include "../common/layouthelpers.h"

#include "officepreviewwidget.h"
#include "ui/workspace/documentpreviewfactory.h"
#include "../paleofiledialog.h"
#include <QPdfDocument>
#include <QPdfView>

// 共享辅助来自内部头——与 datapreviewtabs.cpp 用同一 using 引入（族内先例：
// datapreviewtabworkbook/tabxml 同款）。
using namespace paleo::datapreview_detail;

namespace {
bool hasPreviewType(const QString &type)
{
  static const QStringList types = {
      QStringLiteral("well_log"), QStringLiteral("well_head"), QStringLiteral("well_stratification"),
      QStringLiteral("well_deviation"), QStringLiteral("time_depth"), QStringLiteral("vdb_table"),
      QStringLiteral("horizon"), QStringLiteral("seismic"), QStringLiteral("wavelet"),
      QStringLiteral("fault"), QStringLiteral("fault_set"), QStringLiteral("fault_surface"),
      QStringLiteral("image_reference"), QStringLiteral("document"), QStringLiteral("outsource_workbook"),
      QStringLiteral("geojson"), QStringLiteral("boundary"), QStringLiteral("seismic_prediction"),
      QStringLiteral("wells_prediction"), QStringLiteral("composed_facies"),
      QStringLiteral("facies_polygons"), QStringLiteral("edited_facies"),
      QStringLiteral("single_factor_raster"), QStringLiteral("contour_lines"),
      QStringLiteral("facies_fusion_raster")};
  return types.contains(type);
}

bool usesOfficePreview(const CatalogAsset &asset, const QVariantMap &versionExtra,
                       bool auxOnly, const QString &abs)
{
  if (!paleo::workspace::documentPreviewSupportsOffice(abs))
    return false;
  if (auxOnly)
    return true;
  if (asset.type == QLatin1String("paleogeographic_map"))
    return versionExtra.value(QStringLiteral("source_type")).toString() == QLatin1String("document");
  // Geological assets (e.g. CSV well logs/heads/tops/horizons) must route to their
  // domain previewers rather than being hijacked by generic CSV/Office preview.
  static const QStringList kDomainTypes = {
      QStringLiteral("well_log"), QStringLiteral("well_head"),
      QStringLiteral("well_stratification"), QStringLiteral("well_deviation"),
      QStringLiteral("time_depth"), QStringLiteral("horizon"),
      QStringLiteral("seismic"), QStringLiteral("vdb_table"),
      QStringLiteral("wavelet"), QStringLiteral("fault"),
      QStringLiteral("fault_set"), QStringLiteral("fault_surface")};
  return !kDomainTypes.contains(asset.type);
}
}

QWidget *DataPreviewTabs::buildContent(const QString &assetId, QWidget *page)
{
  CatalogQuery cat = m_doc->catalogQuery();
  const CatalogAsset asset = cat->assetById(assetId);
  if (asset.id.isEmpty())
    return nullptr;
  const QString chosenId = m_chosenVersionOfAsset.value(assetId);
  const CatalogVersion v = chosenId.isEmpty() ? cat->currentVersion(assetId) : m_doc->versionForPreview(chosenId);
  if (v.id.isEmpty() || v.assetId != assetId) return stateLabel(tr("所选版本不在目录中"), page, true);
  page->setProperty("previewVersionId", v.id);
  CatalogVersion sourceVersion = v; // abs 实际对应的版本（文档标签锚回 RAW 原件）
  QString abs = m_doc->absolutePathForVersion(v);
  // 文档/工作簿资产：RAW 原件是规范来源——currentVersion 可能已指向
  // DERIVED 转换件，缺失检查与「用系统程序打开」必须锚在原件上；
  // Office 原件交给本机编辑页。
  if ((asset.type == QLatin1String("document") ||
       asset.type == QLatin1String("outsource_workbook")) && chosenId.isEmpty())
  {
    const CatalogVersion rawOriginal = latestRawVersion(cat, assetId);
    if (!rawOriginal.id.isEmpty())
    {
      sourceVersion = rawOriginal;
      abs = m_doc->absolutePathForVersion(rawOriginal);
    }
  }

  const auto links = cat->linksForAsset(assetId);
  // 已决井链接 → 多井标签的「井」下拉框数据源（未决链接不进列表，§4）。
  QVector<QPair<QString, QString>> wells; // (entityId, 井名)
  QString linkedBoundary;
  bool hasResolvedNonAux = false;
  bool hasAuxLink = false;
  for (const EntityAssetLink &l : links)
  {
    if (l.unresolved || l.entityId.isEmpty())
      continue;
    if (l.entityType == QLatin1String("well"))
    {
      const CatalogEntity w = cat->entityById(l.entityId);
      wells.append({l.entityId, w.name.isEmpty() ? l.entityId : w.name});
      hasResolvedNonAux = true;
      continue;
    }
    if (l.entityType == QLatin1String("sequence_boundary") && linkedBoundary.isEmpty())
      linkedBoundary = l.entityId;
    if (l.entityType == QLatin1String("auxiliary"))
      hasAuxLink = true;
    else
      hasResolvedNonAux = true;
  }
  // 固定辅助参考（§4 阶段 D）：XML 被内容判成井类但按规则钉在辅助实体上
  // （如 参考资料/ 下的 HZ28-6-1）——链接全部是 auxiliary 时一律走参考面板，
  // 绝不拿 well_head/well_log 类型去解析。
  const bool auxOnly = hasAuxLink && !hasResolvedNonAux;

  QWidget *host = new QWidget(this);
  auto *lay = new QVBoxLayout(host);
  lay->setContentsMargins(0, 0, 0, 0);
  lay->setSpacing(PaleoTheme::tokens().spacingSm);

  // Model-backed current RAW logs use their stored identity, including when an
  // external source is offline. A failed model read must remain a model error.
  if (!auxOnly && asset.type == QLatin1String("well_log") && v.stage == QLatin1String("RAW") &&
      v.id == cat->currentVersion(assetId).id && v.extra.value("areaModelSourceId").toLongLong() > 0)
    return buildModelWellLogContent(cat, assetId, abs, wells, host, lay);
  if (asset.type == QLatin1String("horizon") && v.stage == QLatin1String("RAW") &&
      v.id == cat->currentVersion(assetId).id && v.extra.value("areaModelSourceId").toLongLong() > 0)
    return buildHorizonContent(cat, asset, v, assetId, linkedBoundary, host, lay);

  // 外链/受管缺失态（§4：「找不到源文件」+路径）。外链版本（wave4）多给一个
  // 「重新定位文件…」出口——服务层流式 SHA-256 复验，内容一致才重接，不一致
  // 如实拒绝；受管文件缺失不是这条恢复路径能解的，不给按钮、只留文案。
  if (abs.isEmpty() || !QFile::exists(abs))
  {
    lay->addWidget(stateLabel(tr("找不到源文件\n%1").arg(abs.isEmpty() ? v.path : abs), host, true), 1);
    if (!sourceVersion.managed && m_doc)
    {
      auto *btn = new QPushButton(tr("重新定位文件…"), host);
      btn->setObjectName(QStringLiteral("relocateBtn"));
      const QString versionId = sourceVersion.id;
      connect(btn, &QPushButton::clicked, host, [this, assetId, versionId] {
        const QString picked = PaleoFileDialog::getOpenFileName(
            this, tr("重新定位源文件"), QString(), QString());
        if (!picked.isEmpty())
          relocateMissingSourceWith(assetId, versionId, picked);
      });
      paleo::ui::compactButton(btn);
      lay->addWidget(btn, 0, Qt::AlignHCenter);
    }
    return host;
  }

  // 外链完整性（§3）：入库时留过 SHA-256 的源文件被改过就不再解码——
  // 正文如实写「源文件与入库时的 SHA-256 不一致」。闸门本体（同步/后台
  // 两条路 + 失配回填）在 externalShaGateError。
  const QString shaGate =
      externalShaGateError(assetId, sourceVersion, abs, auxOnly, v.extra, host);
  if (!shaGate.isEmpty())
  {
    lay->addWidget(stateLabel(shaGate, host, true), 1);
    return host;
  }

  // Office / PDF 原件走轻量原生 C++/Qt 预览（无 WebEngine、无外部编辑器）；
  // 地质专有类型（如 CSV 测井/井头/分层/层位）保留给对应领域预览器。
  if (usesOfficePreview(asset, v.extra, auxOnly, abs)) {
    // PR-3.3：Office/PDF 渲染器统一经文档预览工厂创建，不再在页签里直接 new。
    paleo::workspace::OfficePreviewRendererRequest req{
        abs, sourceVersion.managed ? QString() : sourceVersion.sha256,
        m_doc ? m_doc->taskService() : nullptr, cat->refusesWrites() ? QString() : cat->projectDir()};
    lay->addWidget(paleo::workspace::createOfficePreviewRenderer(req, host), 1);
    return host;
  }

  if (asset.type == QLatin1String("well_log") && !auxOnly && v.extra.value(QStringLiteral("logCompositeTemplate")).toBool())
    return buildAuxiliaryXmlContent(abs, assetId, host, lay, sourceVersion.managed ? QString() : sourceVersion.sha256, false);

  if (asset.type == QLatin1String("well_log") && !auxOnly)
    return buildWellLogContent(cat, asset, v, abs, assetId, wells, auxOnly,
                              links, host, lay);

  const bool wellFilterable = asset.type == QLatin1String("well_head") ||
                              asset.type == QLatin1String("well_stratification") ||
                              asset.type == QLatin1String("well_deviation") ||
                              asset.type == QLatin1String("time_depth");

  if (wellFilterable && !auxOnly)
    return buildWellFilteredContent(cat, asset, abs, assetId, wells, host, lay);

  if (asset.type == QLatin1String("horizon"))
    return buildHorizonContent(cat, asset, v, assetId, linkedBoundary, host, lay);

  if (asset.type == QLatin1String("seismic"))
    return buildSeismicContent(cat, asset, v, abs, assetId, links, host, lay);

  if (asset.type == QLatin1String("vdb_table"))
    return buildVdbTableContent(asset, v, abs, host, lay);

  if (asset.type == QLatin1String("wavelet"))
    return buildWaveletContent(asset, abs, host, lay);

  if (asset.type == QLatin1String("fault") || asset.type == QLatin1String("fault_set") ||
      asset.type == QLatin1String("fault_surface"))
    return buildFaultSummaryContent(asset, v, abs, host, lay);

  if ((asset.type == "document" && QStringList{"png", "jpg", "jpeg", "tif", "tiff"}.contains(asset.format)) || asset.type == QLatin1String("image_reference") || (asset.type == "paleogeographic_map" && !v.extra.value("spatial").toBool() && v.extra.value("source_type") == "raster"))
    return buildImageReferenceContent(cat, asset, v, abs, assetId, host, lay);

  if (asset.type == QLatin1String("document") || (asset.type == "paleogeographic_map" && v.extra.value("source_type") == "document"))
    return buildReferenceDocumentContent(abs, host, lay);

  // SpreadsheetML XML 保留原生数据表；xls/xlsx 走原生表格/元信息预览。
  if (asset.type == QLatin1String("outsource_workbook")) {
    if (abs.endsWith(QLatin1String(".xml"), Qt::CaseInsensitive))
      return buildAuxiliaryXmlContent(abs, assetId, host, lay, sourceVersion.managed ? QString() : sourceVersion.sha256);
    return buildOutsourceWorkbookContent(abs, host, lay);
  }

  if (v.extra.value(QStringLiteral("provisional")).toBool() &&
      abs.endsWith(QLatin1String(".gpkg"), Qt::CaseInsensitive))
    return buildMapProductContent(cat, asset, v, abs, assetId, host, lay);

  if (asset.type == QLatin1String("geojson") ||
      (asset.type == QLatin1String("boundary") &&
       asset.displayName.endsWith(QLatin1String(".geojson"), Qt::CaseInsensitive)))
    return buildGeoJsonContent(cat, asset, v, abs, assetId, host, lay);

  if (isMapProductAsset(asset, v) || (asset.type == "paleogeographic_map" && v.extra.value("spatial").toBool()))
    return buildMapProductContent(cat, asset, v, abs, assetId, host, lay);

  // ---- 辅助/参考与未知类型（§4 阶段 D）：预览内容为主，文件名/类型等属性
  // 信息由右侧属性面板承担（不再重复占空间）；「未配准，不加入地图」警告照旧；
  // HZ28-6-1 XML 额外写「不对应 A1–A20」；无内嵌预览时留「用系统程序打开」
  // 兜底出口。----
  {
    QString auxName;
    for (const EntityAssetLink &l : links)
      if (l.entityType == QLatin1String("auxiliary") && !l.entityId.isEmpty())
      {
        auxName = cat->entityById(l.entityId).name;
        break;
      }
    lay->addWidget(warnLabel(tr("未配准，不加入地图"), host));
    // 参考资料/ 下 HZ28-6-1 的 XML：不按内容挂井、不并进 A1–A20（§3 固定规则）。
    if (asset.displayName.contains(QStringLiteral("HZ28-6-1")) ||
        auxName.contains(QStringLiteral("HZ28-6-1")))
      lay->addWidget(warnLabel(tr("不对应 A1–A20"), host));

    if (abs.endsWith(QLatin1String(".xml"), Qt::CaseInsensitive))
    {
      return buildAuxiliaryXmlContent(abs, assetId, host, lay, sourceVersion.managed ? QString() : sourceVersion.sha256);
    }
    // P2 D2.12 未知类型：统一「不支持预览」态 + 可支持类型清单（不再留白）。
    if (!hasPreviewType(asset.type))
      lay->addWidget(PreviewMapStates::buildUnsupportedPage(asset.type, host), 1);
    else
      lay->addStretch(1);
    lay->addWidget(makeOpenExternalRow(abs, host), 0, Qt::AlignLeft);
    return host;
  }
}

// 外链完整性闸门（§3）：返回空 = 放行；非空 = 死胡同文案（调用方上屏）。
// 三条路并存的理由：Office 原件 / logCompositeTemplate / 辅助 XML 由各自的
// 后台会话复验（OfficePreviewWidget / XmlPreviewSession），地震解码任务自带
// 复验——都不在本页重复做。其余资产类（大体积外链栅格/GeoJSON/井表…）接上
// 任务服务时走后台复验：hash 在任务池算，未返回前先放行骨架，失配再由任务
// 回填失败态（rebuildAssetTab 重入时由 m_shaFailedOfVersion 直接上屏，不再
// 整读一遍）——GUI 线程不再为一道 SHA 整读大文件。无任务服务（测试/小夹具）
// 保持同步复验旧路径。托管/无指纹/本会话已验的短路在门面里。
QString DataPreviewTabs::externalShaGateError(const QString &assetId,
                                              const CatalogVersion &sourceVersion,
                                              const QString &abs, bool auxOnly,
                                              const QVariantMap &versionExtra,
                                              QWidget *host)
{
  if (!m_doc)
    return QString();
  // 上一次后台复验已回填的失配原因：重入时直接上屏。
  const QString failedBefore = m_shaFailedOfVersion.value(sourceVersion.id);
  if (!failedBefore.isEmpty())
    return failedBefore;
  CatalogQuery cat = m_doc->catalogQuery();
  if (!cat)
    return QString();
  const CatalogAsset asset = cat->assetById(assetId);
  const bool shaCheckedElsewhere =
      usesOfficePreview(asset, versionExtra, auxOnly, abs) ||
      versionExtra.value(QStringLiteral("logCompositeTemplate")).toBool() ||
      (abs.endsWith(QLatin1String(".xml"), Qt::CaseInsensitive) &&
       (auxOnly || asset.type == QLatin1String("unknown") ||
        asset.type == QLatin1String("auxiliary") ||
        asset.type == QLatin1String("outsource_workbook"))) ||
      (m_doc->taskService() && asset.type == QLatin1String("seismic"));
  if (shaCheckedElsewhere)
    return QString(); // 复验由对应后台通道承担
  if (!m_doc->taskService())
  {
    QString verr;
    // I4：typed 导航调用栈内的闸门按 per-request SHA 策略（Agent 只读导航
    // 失配只回报，不写 Catalog；普通 UI 缺省策略不变）。
    return m_doc->verifyExternalSha(assetId, sourceVersion, &verr, navigationShaPolicy())
               ? QString()
               : verr;
  }
  const QString versionId = sourceVersion.id;
  m_doc->verifyExternalShaAsync(
      assetId, sourceVersion, abs, host,
      [this, assetId, versionId](bool ok, const QString &error) {
        if (ok)
        {
          m_shaFailedOfVersion.remove(versionId);
          return;
        }
        if (!m_pageOfAsset.contains(assetId))
          return; // 页已关闭：关标签已清负缓存，不回填陈旧失配
        m_shaFailedOfVersion.insert(versionId, error);
        rebuildAssetTab(assetId); // 回填失败态
      },
      navigationShaPolicy());
  return QString();
}

QWidget *DataPreviewTabs::buildModelWellLogContent(CatalogQuery cat, const QString &assetId,
                                                   const QString &abs,
                                                   const QVector<QPair<QString, QString>> &wells,
                                                   QWidget *host, QVBoxLayout *lay)
{
  // 模型支路同样要落定本标签的井身份（K2 登记/解释联动/井道图选井都读
  // m_wellEntityOfAsset）：单井源按唯一已决井直落（与 buildWellLogContent 同口径），
  // 多井源给井下拉框，选井后按该井重建模型正文。
  if (m_wellEntityOfAsset.value(assetId).isEmpty() && wells.size() == 1)
  {
    m_wellEntityOfAsset[assetId] = wells.front().first;
    m_titleSuffixOfAsset[assetId] = wells.front().second;
  }
  if (wells.size() <= 1)
    return buildAuxiliaryXmlContent(abs, assetId, host, lay, {}, false);

  auto *bar = new QWidget(host);
  auto *barLay = new QHBoxLayout(bar);
  barLay->setContentsMargins(0, 0, 0, 0);
  barLay->addWidget(caption8(tr("井"), bar));
  auto *combo = new QComboBox(bar);
  combo->setObjectName(QStringLiteral("wellCombo"));
  combo->setAccessibleName(tr("井"));
  for (const auto &w : wells)
    combo->addItem(w.second, w.first);
  combo->setCurrentIndex(-1);
  barLay->addWidget(combo);
  barLay->addStretch(1);
  lay->addWidget(bar);

  auto *bodyHost = new QWidget(host);
  lay->addWidget(bodyHost, 1);

  const auto applyWell = [this, assetId, abs, cat, combo, bodyHost](const QString &wellId) {
    if (wellId.isEmpty())
      m_wellEntityOfAsset.remove(assetId);
    else
      m_wellEntityOfAsset[assetId] = wellId;
    m_titleSuffixOfAsset[assetId] = wellId.isEmpty() ? QString() : cat->entityById(wellId).name;
    updateTabTitle(assetId);
    forgetWellDisplay(assetId);
    // 整个正文容器清空重建（旧 XmlPreviewSession 一并销毁，防迟到回调打到已删控件）。
    delete bodyHost->layout();
    const auto children = bodyHost->findChildren<QObject *>(QString(), Qt::FindDirectChildrenOnly);
    for (QObject *child : children)
      delete child;
    auto *bodyLay = new QVBoxLayout(bodyHost);
    bodyLay->setContentsMargins(0, 0, 0, 0);
    if (wellId.isEmpty())
      bodyLay->addWidget(stateLabel(tr("先选择一口井"), bodyHost), 1);
    else
      buildAuxiliaryXmlContent(abs, assetId, bodyHost, bodyLay, {}, false);
  };
  connect(combo, &QComboBox::currentIndexChanged, host, [applyWell, combo](int idx) {
    applyWell(idx >= 0 ? combo->itemData(idx).toString() : QString());
  });
  // 重建时恢复本标签之前选中的井；否则保持未选（与多井 wellFilterable 同口径）。
  const QString prev = m_wellEntityOfAsset.value(assetId);
  const int prevIdx = prev.isEmpty() ? -1 : combo->findData(prev);
  if (prevIdx >= 0)
    combo->setCurrentIndex(prevIdx); // 触发 applyWell → 正文按该井渲染
  else
    applyWell(QString());
  return host;
}
