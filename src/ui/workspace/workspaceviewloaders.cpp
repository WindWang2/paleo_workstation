// 层：视图
#include "ui/workspace/workspaceviewloaders.h"

#include "catalog/datacatalog_api.h"
#include "domain/wellrecords.h"
#include "services/previewdoc.h"
#include "services/welllogset.h"
#include "ui/wellcomposite/wellcompositepanel.h"
#include "workflow/documentsession.h"
#include "workflow/xmlpreviewsession.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QPointer>

#include <cmath>

namespace {

WellComposite::CurveData toWellCompositeCurve(const QString &name,
                                              const QString &unit,
                                              const QVector<double> &depths,
                                              const QVector<double> &values,
                                              int colorIndex) {
  WellComposite::CurveData cd;
  // 纸面曲线沿用 CurveData 默认数据色。本文件没有别的曲线色，不用主色/状态色当分类色。
  cd.name = name.isEmpty()
                ? QCoreApplication::translate("WellCompositeView", "曲线 %1").arg(qMax(0, colorIndex) + 1)
                : name;
  cd.unit = unit;
  cd.depths.reserve(depths.size());
  for (double d : depths) {
    cd.depths.append(static_cast<float>(d));
  }
  cd.values.reserve(values.size());
  float valMin = 1e9f;
  float valMax = -1e9f;
  for (double v : values) {
    if (v <= -999.0 || v >= 99999.0) {
      cd.values.append(-9999.0f);
      continue;
    }
    const float fv = static_cast<float>(v);
    cd.values.append(fv);
    if (fv < valMin) valMin = fv;
    if (fv > valMax) valMax = fv;
  }
  cd.minScale = (valMin < valMax) ? valMin : 0.0f;
  cd.maxScale = (valMin < valMax) ? valMax : 100.0f;
  return cd;
}

XmlPreviewSession *prepareWellXmlSession(WellComposite::WellCompositePanel *panel,
                                         PaleoTaskService *taskSvc,
                                         paleo::document::DocumentSession *docSession,
                                         const QString &wellEntityId,
                                         const QString &sourcePath,
                                         const QString &wellName) {
  auto *session = panel->findChild<XmlPreviewSession *>(QStringLiteral("wellCompositeViewLoader"));
  if (!session) {
    session = new XmlPreviewSession(panel);
    session->setObjectName(QStringLiteral("wellCompositeViewLoader"));
  }
  QObject::disconnect(session, &XmlPreviewSession::ready, panel, nullptr);
  session->setTaskService(taskSvc);
  // 无实体井/无会话也必须刷新绑定：XmlPreviewSession 复用自面板，残留
  // 上一口井的 m_document/m_wellId 会把旧井分层关系带进新井井道图查询。
  session->setDocumentSession(docSession, wellEntityId);
  const QPointer<WellComposite::WellCompositePanel> safePanel(panel);
  QObject::connect(session, &XmlPreviewSession::ready, panel,
                   [safePanel, sourcePath, wellName](const XmlPreviewData &data) {
                     if (!safePanel) return;
                     if (data.chartOk) {
                       (void)safePanel->loadWellData(data.chart, sourcePath, false);
                       QStringList summary;
                       if (!data.interpretationSummary.isEmpty()) summary.append(data.interpretationSummary);
                       summary.append(data.chart.dataWarnings);
                       const QString text = summary.join(QLatin1Char('\n')).trimmed();
                       if (!text.isEmpty()) safePanel->setPreviewSummary(text);
                     } else {
                       if (!wellName.isEmpty()) safePanel->setWellName(wellName);
                       if (!data.chartError.isEmpty()) {
                         safePanel->setPreviewSummary(
                             QCoreApplication::translate("WellCompositeView", "井道图无法读取：%1")
                                 .arg(data.chartError));
                       }
                     }
                   });
  return session;
}

void loadLasAssetIntoPanel(WellComposite::WellCompositePanel *panel,
                           const QString &itemId,
                           const QString &absPath,
                           const QString &wellName,
                           const QString &indexBasis,
                           const QString &format,
                           PreviewDocService *previewDoc) {
  if (auto *oldConn = panel->findChild<QObject *>(QStringLiteral("wellCompositeLasConn"))) {
    delete oldConn;
  }
  const QString prevKey = panel->property("paleo.wellViewLasKey").toString();
  if (!prevKey.isEmpty()) {
    previewDoc->releaseLas(prevKey, panel);
  }
  const QString reqKey =
      QStringLiteral("wellview:%1:%2").arg(reinterpret_cast<quintptr>(panel)).arg(itemId);
  panel->setProperty("paleo.wellViewLasKey", reqKey);

  auto *connOwner = new QObject(panel);
  connOwner->setObjectName(QStringLiteral("wellCompositeLasConn"));
  const quint64 selfTag = PreviewDocService::consumerTag(panel);
  const QPointer<WellComposite::WellCompositePanel> safePanel(panel);

  QObject::connect(previewDoc, &PreviewDocService::lasReady, connOwner,
                   [safePanel, reqKey, selfTag, wellName, indexBasis, format](
                       const QString &key,
                       const QStringList &names,
                       const QList<LasCurve> &curves,
                       quint64 consumer) {
                     if (!safePanel || consumer != selfTag || key != reqKey) return;
                     if (curves.size() != names.size()) {
                       safePanel->setPreviewSummary(
                           QCoreApplication::translate("WellCompositeView",
                                                       "曲线装载失败：头/整份曲线数不一致"));
                       return;
                     }
                     WellCurveRef ref;
                     ref.indexBasis = indexBasis;
                     ref.format = format;
                     QVector<double> md;
                     QString error;
                     if (!WellLogSet::mdAxisInMetres(ref, curves, &md, &error)) {
                       safePanel->setPreviewSummary(error);
                       return;
                     }
                     QVector<WellComposite::CurveData> compCurves;
                     compCurves.reserve(names.size() > 1 ? names.size() - 1 : 0);
                     for (int i = 1; i < names.size(); ++i) {
                       compCurves.append(
                           toWellCompositeCurve(names.at(i), curves.at(i).unit, md, curves.at(i).values, i - 1));
                     }
                     (void)safePanel->loadLasCurves(wellName, compCurves);
                   });
  QObject::connect(previewDoc, &PreviewDocService::lasFailed, connOwner,
                   [safePanel, reqKey, selfTag](const QString &key, const QString &reason, quint64 consumer) {
                     if (!safePanel || consumer != selfTag || key != reqKey) return;
                     safePanel->setPreviewSummary(
                         QCoreApplication::translate("WellCompositeView", "曲线装载失败：%1").arg(reason));
                   });
  previewDoc->requestLas(reqKey, absPath, {}, panel);
}

} // namespace

namespace paleo::workspace_shell {

WellAnchorLocation resolveWellAnchorLocation(const paleo::workspace::DataItemRef &item,
                                             PreviewDocService *previewDoc) {
  using namespace paleo::workspace;
  WellAnchorLocation out;
  if (!item.isValid() || !previewDoc || !previewDoc->catalogQuery()) {
    return out;
  }
  const CatalogQuery cat = previewDoc->catalogQuery();
  QString wellEntityId;
  if (item.kind == QLatin1String(DataItemKinds::kModelWell)) {
    bool ok = false;
    const qlonglong modelWellId = item.id.toLongLong(&ok);
    if (ok && modelWellId > 0) {
      wellEntityId = previewDoc->entityIdForModelWell(modelWellId);
    }
  } else if (item.kind == QLatin1String(DataItemKinds::kCatalogAsset)) {
    wellEntityId = previewDoc->entityIdForAsset(item.id);
  }
  if (wellEntityId.isEmpty()) {
    return out;
  }
  const CatalogEntity ent = cat->entityById(wellEntityId);
  if (ent.id.isEmpty() || !ent.hasSurface ||
      !std::isfinite(ent.surfaceX) || !std::isfinite(ent.surfaceY)) {
    return out;
  }
  out.valid = true;
  out.wellId = ent.id;
  out.wellName = ent.name;
  out.mapX = ent.surfaceX;
  out.mapY = ent.surfaceY;
  out.crs = ent.extra.value(QStringLiteral("wellCoordinatesCrs")).toString().trimmed();
  return out;
}

void loadWellCompositeItem(WellComposite::WellCompositePanel *panel,
                           const paleo::workspace::DataItemRef &item,
                           PreviewDocService *previewDoc,
                           PaleoTaskService *taskSvc,
                           paleo::document::DocumentSession *docSession) {
  using namespace paleo::workspace;
  if (!panel)
    return;
  if (!item.isValid() || !previewDoc || !previewDoc->catalogQuery()) {
    panel->setPreviewSummary(
        QCoreApplication::translate("WellCompositeView", "工程数据目录未就绪"));
    return;
  }
  const CatalogQuery cat = previewDoc->catalogQuery();
  const QString projectDir = cat->projectDir();
  panel->setProjectName(projectDir);
  // F7-1：只读工程（catalog 拒写）下工作区面板同拍持有只读态。
  if (cat->refusesWrites())
    panel->setReadOnly(true, QCoreApplication::translate("WellCompositeView", "当前工程为只读状态"));

  if (item.kind == QLatin1String(DataItemKinds::kModelWell)) {
    bool ok = false;
    const qlonglong modelWellId = item.id.toLongLong(&ok);
    if (!ok || modelWellId <= 0) {
      panel->setPreviewSummary(
          QCoreApplication::translate("WellCompositeView", "井标识无效：%1").arg(item.id));
      return;
    }
    const QString wellEntityId = previewDoc->entityIdForModelWell(modelWellId);
    QString wellName = !wellEntityId.isEmpty() ? cat->entityById(wellEntityId).name : QString();
    if (wellName.isEmpty()) {
      wellName = QCoreApplication::translate("WellCompositeView", "井 %1").arg(modelWellId);
    }
    panel->setWellName(wellName);
    auto *session = prepareWellXmlSession(panel, taskSvc, docSession, wellEntityId, QString(), wellName);
    session->openModelWell(projectDir, modelWellId, wellName);
    return;
  }
  if (item.kind != QLatin1String(DataItemKinds::kCatalogAsset)) {
    panel->setPreviewSummary(
        QCoreApplication::translate("WellCompositeView", "不支持的数据类型：%1").arg(item.kind));
    return;
  }
  const CatalogAsset asset = cat->assetById(item.id);
  if (asset.id.isEmpty()) {
    panel->setPreviewSummary(QCoreApplication::translate("WellCompositeView", "未找到数据资产"));
    return;
  }
  const CatalogVersion currentVer = cat->currentVersion(item.id);
  const CatalogVersion version = item.versionId.isEmpty() ? currentVer : cat->versionById(item.versionId);
  if (version.id.isEmpty()) {
    panel->setPreviewSummary(QCoreApplication::translate("WellCompositeView", "未找到资产版本"));
    return;
  }
  const QString absPath = previewDoc->absolutePathForVersion(version);
  if (absPath.isEmpty()) {
    panel->setPreviewSummary(QCoreApplication::translate("WellCompositeView", "未找到资产文件"));
    return;
  }
  const QString wellEntityId = previewDoc->entityIdForAsset(item.id);
  QString wellName = !wellEntityId.isEmpty() ? cat->entityById(wellEntityId).name : QString();
  if (wellName.isEmpty()) wellName = asset.displayName;
  panel->setWellName(wellName);

  const bool isCurrent = item.versionId.isEmpty() || item.versionId == currentVer.id;
  const qlonglong modelSource =
      (isCurrent && version.stage == QLatin1String("RAW"))
          ? version.extra.value(QStringLiteral("areaModelSourceId")).toLongLong()
          : 0;
  const qlonglong modelWell =
      !wellEntityId.isEmpty()
          ? cat->entityById(wellEntityId).extra.value(QStringLiteral("areaModelWellId")).toLongLong()
          : 0;
  const QString fmt = asset.format.toLower();
  const bool isLas = (modelSource == 0) &&
                     (fmt == QLatin1String("las") ||
                      QFileInfo(absPath).suffix().compare(QLatin1String("las"), Qt::CaseInsensitive) == 0);
  if (isLas) {
    loadLasAssetIntoPanel(panel, item.id, absPath, wellName, QString(), fmt, previewDoc);
    return;
  }
  auto *session = prepareWellXmlSession(panel, taskSvc, docSession, wellEntityId, absPath, wellName);
  session->open(absPath, version.sha256, projectDir, modelSource, modelWell, cat->refusesWrites());
}

TableDataPayload loadTablePayload(const paleo::workspace::DataItemRef &item,
                                  PreviewDocService *previewDoc) {
  TableDataPayload out;
  if (!item.isValid() || !previewDoc || !previewDoc->catalogQuery()) {
    out.statusNote = QCoreApplication::translate("DataTableView", "工程数据目录未就绪");
    return out;
  }
  const CatalogQuery cat = previewDoc->catalogQuery();
  const CatalogAsset asset = cat->assetById(item.id);
  if (asset.id.isEmpty()) {
    out.statusNote = QCoreApplication::translate("DataTableView", "未找到数据资产");
    return out;
  }
  const CatalogVersion ver =
      item.versionId.isEmpty() ? cat->currentVersion(item.id) : cat->versionById(item.versionId);
  const QString absPath = previewDoc->absolutePathForVersion(ver);
  out.title = asset.displayName;
  if (absPath.isEmpty()) {
    out.statusNote = QCoreApplication::translate("DataTableView", "未找到资产文件");
    return out;
  }
  QString err;
  if (asset.type == QLatin1String("well_head")) {
    QVector<WellHeadRecord> recs;
    if (!PreviewDocService::wellHeadsAt(absPath, &recs, &err)) {
      out.statusNote = err;
      return out;
    }
    out.ok = true;
    out.selectionDomain = QStringLiteral("wellpanel");
    out.idColumn = 0;
    out.headers = {QCoreApplication::translate("DataTableView", "井名"),
                   QStringLiteral("X"), QStringLiteral("Y"),
                   QStringLiteral("KB"), QStringLiteral("TD"),
                   QCoreApplication::translate("DataTableView", "井型")};
    out.rows.reserve(recs.size());
    for (const auto &r : recs) {
      out.rows.append({r.name, QString::number(r.x, 'f', 2), QString::number(r.y, 'f', 2),
                       std::isfinite(r.kb) ? QString::number(r.kb, 'f', 2) : QString(),
                       std::isfinite(r.td) ? QString::number(r.td, 'f', 2) : QString(), r.wellType});
    }
    return out;
  }
  if (asset.type == QLatin1String("well_stratification")) {
    QVector<WellTopRecord> recs;
    if (!PreviewDocService::wellTopsAt(absPath, &recs, &err)) {
      out.statusNote = err;
      return out;
    }
    out.ok = true;
    out.selectionDomain = QStringLiteral("wellpanel");
    out.idColumn = 0;
    out.headers = {QCoreApplication::translate("DataTableView", "井名"),
                   QCoreApplication::translate("DataTableView", "层名"),
                   QStringLiteral("MD"), QStringLiteral("TVD"), QStringLiteral("TWT (ms)")};
    out.rows.reserve(recs.size());
    for (const auto &r : recs) {
      out.rows.append({r.wellName, r.topName,
                       r.hasMd ? QString::number(r.md, 'f', 2) : QString(),
                       r.hasTvd ? QString::number(r.tvd, 'f', 2) : QString(),
                       r.hasTime ? QString::number(r.timeMs, 'f', 2) : QString()});
    }
    return out;
  }
  if (asset.type == QLatin1String("time_depth")) {
    TimeDepthTable td;
    if (!PreviewDocService::timeDepthAt(absPath, &td, &err)) {
      out.statusNote = err;
      return out;
    }
    out.ok = true;
    out.headers = {QStringLiteral("TWT (ms)"), QStringLiteral("TVDSS"),
                   QStringLiteral("TVD"), QStringLiteral("MD")};
    out.rows.reserve(td.rows.size());
    for (const auto &r : td.rows) {
      out.rows.append({QString::number(r.timeMs, 'f', 2),
                       std::isfinite(r.tvdss) ? QString::number(r.tvdss, 'f', 2) : QString(),
                       r.hasTvd ? QString::number(r.tvd, 'f', 2) : QString(),
                       r.hasMd ? QString::number(r.md, 'f', 2) : QString()});
    }
    return out;
  }
  const WorkbookPreview wb = PreviewDocService::workbookPreviewAt(absPath);
  if (!wb.ok || wb.sheets.isEmpty()) {
    out.statusNote = wb.error.isEmpty()
                         ? QCoreApplication::translate("DataTableView", "暂不支持预览该文件格式")
                         : wb.error;
    return out;
  }
  out.ok = true;
  out.headers = wb.sheets.first().headers;
  out.rows = wb.sheets.first().rows;
  return out;
}

ImageRefPayload resolveImageRef(const paleo::workspace::DataItemRef &item,
                                PreviewDocService *previewDoc) {
  ImageRefPayload out;
  if (!item.isValid() || !previewDoc || !previewDoc->catalogQuery()) {
    out.error = QCoreApplication::translate("ImageRefView", "工程数据目录未就绪");
    return out;
  }
  const CatalogQuery cat = previewDoc->catalogQuery();
  const CatalogAsset asset = cat->assetById(item.id);
  if (asset.id.isEmpty()) {
    out.error = QCoreApplication::translate("ImageRefView", "未找到参考图像资产");
    return out;
  }
  const CatalogVersion ver =
      item.versionId.isEmpty() ? cat->currentVersion(item.id) : cat->versionById(item.versionId);
  out.title = asset.displayName;
  out.absPath = previewDoc->absolutePathForVersion(ver);
  if (out.absPath.isEmpty()) {
    out.error = QCoreApplication::translate("ImageRefView", "未找到图像文件");
    return out;
  }
  out.ok = true;
  return out;
}

OfficeDocumentPayload resolveOfficeDocument(const paleo::workspace::DataItemRef &item,
                                            PreviewDocService *previewDoc) {
  OfficeDocumentPayload out;
  if (!item.isValid() || !previewDoc || !previewDoc->catalogQuery()) {
    out.error = QCoreApplication::translate("OfficeDocumentView", "工程数据目录未就绪");
    return out;
  }
  const CatalogQuery cat = previewDoc->catalogQuery();
  const CatalogAsset asset = cat->assetById(item.id);
  if (asset.id.isEmpty()) {
    out.error = QCoreApplication::translate("OfficeDocumentView", "未找到文档资产");
    return out;
  }
  const CatalogVersion ver =
      item.versionId.isEmpty() ? cat->currentVersion(item.id) : cat->versionById(item.versionId);
  out.title = asset.displayName;
  out.absPath = previewDoc->absolutePathForVersion(ver);
  out.sha256 = ver.sha256;
  out.projectDir = cat->projectDir();
  if (out.absPath.isEmpty()) {
    out.error = QCoreApplication::translate("OfficeDocumentView", "未找到文档文件");
    return out;
  }
  out.ok = true;
  return out;
}

} // namespace paleo::workspace_shell
