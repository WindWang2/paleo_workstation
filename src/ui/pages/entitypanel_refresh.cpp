// 层：视图
// PR-2.4：自 entitypanel.cpp 析出——EntityPanel::refresh（实体视图刷新，
// 原 779 行）。方法体逐字搬迁；匿名 namespace 小工具与原 TU 各持一份副本。
#include "entitypanel.h"
#include "../../services/previewdoc.h"
#include "../../workflow/assetassociation.h"
#include "../windowsizing_internal.h"
#include "../../workflow/derivationworkflow.h"
#include <QHideEvent>
#include <QSet>
#include <QShowEvent>
#include "datalistops.h"
#include "derivationgraph.h"
#include "pageshared.h"
#include "../paleotheme.h"
#include "../../services/paleotaskservice.h" // F3：GeoJSON 统计任务池路径
#include "../../catalog/datacatalog.h"
#include "../../catalog/entityview.h"
#include "dataopspanelextra.h"
#include "dataopspanelops.h"
#include <QColor>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGraphicsView>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include "../notifications/paleonotify.h"
#include <QDialog>  // 原经 <QMessageBox> 传递引入
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QToolButton>
#include <QFile>
#include <QFrame>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QLabel>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>
#include <memory>
#include <tuple>
using namespace paleo::pagesinternal;

namespace
{
  // p5a 实体视图占位格（「缺失」/「—」）：缺源可见但样式克制（upstream
  // missing-source 原则——空角色如实显示为缺失槽位，灰字、不可交互）。
  struct WellLogRow
  {
    EntityAssetLink link;
    bool unresolved = false;
  };

  void clearCellWidgets(QTableWidget *table)
  {
    if (!table)
      return;
    for (int r = 0; r < table->rowCount(); ++r)
      for (int c = 0; c < table->columnCount(); ++c)
        if (QWidget *w = table->cellWidget(r, c))
        {
          table->removeCellWidget(r, c);
          w->setParent(nullptr);
          w->deleteLater();
        }
  }
} // namespace

void EntityPanel::refresh()
{
  // 新选择作废一切在途 GeoJSON 统计：旧实现的世代号只在发起新 geojson
  // 请求时递增——从 geojson 资产切到非 geojson 资产时在途回调照常执行，
  // 把 A 的要素统计写进 B 的属性面板。
  ++m_geoSeq;
  m_mappingReferenceVersion.clear();
  m_mappingReference->setEnabled(false);
  m_mappingReference->setToolTip(tr("请先选择已保存的编图或单因素图件版本"));
  refreshDerivation();
  QWidget *root = this;
  if (!root)
    return;
  if (m_multiAssetIds.size() > 1)
  {
    refreshMultiSummary();
    return;
  }
  m_multiAssetIds.clear();
  m_multiEntityIds.clear();
  auto *content = child<QWidget>(root, "entityViewContent");
  auto *empty = child<QLabel>(root, "entityViewEmptyLabel");
  auto *header = child<QLabel>(root, "entityViewHeader");
  auto *roleTable = child<QTableWidget>(root, "entityRoleTable");
  auto *derived = child<QTableWidget>(root, "derivedProductsTable");
  auto *missing = child<QLabel>(root, "missingSourcesLabel");
  if (!content || !empty || !header || !roleTable || !derived || !missing)
    return;

  auto *propName = child<QLabel>(root, "propName");
  auto *propType = child<QLabel>(root, "propType");
  auto *propFormat = child<QLabel>(root, "propFormat");
  auto *propPath = child<QLabel>(root, "propPath");
  auto *propVersion = child<QLabel>(root, "propVersion");
  auto *propStatus = child<QLabel>(root, "propStatus");
  auto *propCrs = child<QLabel>(root, "propCrs");
  auto *propCoord = child<QLabel>(root, "propCoord");
  auto *propZRange = child<QLabel>(root, "propZRange");
  auto *propGrid = child<QLabel>(root, "propGrid");
  auto *propRoleSummary = child<QLabel>(root, "propRoleSummary");
  auto *propDetailsText = child<QLabel>(root, "propDetailsText");

  PreviewDocService *svc = m_doc;
  DataCatalog *cat = svc ? svc->catalog() : nullptr;
  const QString entityId = m_entityId;
  const QString assetId = m_assetId;

  if (!cat || !cat->isOpen())
  {
    empty->setText(tr("工程还没打开 — 打开工程后在左侧列表选择实体，"
                      "这里显示它的角色槽数据全貌"));
    empty->setVisible(true);
    content->setVisible(false);
    return;
  }

  if (entityId.isEmpty() && assetId.isEmpty())
  {
    empty->setText(tr("在左侧数据列表选择实体或资产，这里按角色词表显示"
                      "它的数据全貌与派生产物"));
    empty->setVisible(true);
    content->setVisible(false);
    return;
  }

  if (assetId == QLatin1String("survey_area") || assetId == QLatin1String("project_dashboard"))
  {
    empty->setVisible(false);
    content->setVisible(true);
    header->setText(assetId == QLatin1String("project_dashboard") ? tr("工区看板") : tr("测区全景 (Survey Area)"));
    if (propName) propName->setText(assetId == QLatin1String("project_dashboard") ? tr("工区统计与项目进度") : tr("工区全景与空间范围"));
    if (propType) propType->setText(assetId == QLatin1String("project_dashboard") ? tr("工区概况看板") : tr("测区全景地图 (Survey Map)"));
    if (propFormat) propFormat->setText(tr("QGIS 地图工程"));
    if (propPath) propPath->setText(cat->catalogPath());
    if (propVersion) propVersion->setText(tr("当前工程"));
    if (propStatus) propStatus->setText(assetId == QLatin1String("project_dashboard") ? tr("按已登记资料更新") : tr("已加载 · 双击打开全景地图"));

    const QVector<CatalogEntity> wells = cat->entities(QStringLiteral("well"));
    const QVector<CatalogEntity> surveys = cat->entities(QStringLiteral("seismic_survey"));
    CatalogEntity survey = surveys.isEmpty() ? CatalogEntity() : surveys.front();
    if (propCrs) propCrs->setText(tr("工区三维测网坐标系 (米)"));
    if (propCoord)
    {
      if (!survey.corners.isEmpty())
      {
        propCoord->setText(tr("角点 1: (%1, %2)\n角点 2: (%3, %4)")
                               .arg(QString::number(survey.corners.first().first, 'f', 1))
                               .arg(QString::number(survey.corners.first().second, 'f', 1))
                               .arg(QString::number(survey.corners.last().first, 'f', 1))
                               .arg(QString::number(survey.corners.last().second, 'f', 1)));
      }
      else if (survey.inlineMax > survey.inlineMin)
      {
        propCoord->setText(tr("Inline: %1 ~ %2\nCrossline: %3 ~ %4")
                               .arg(int(survey.inlineMin))
                               .arg(int(survey.inlineMax))
                               .arg(int(survey.xlineMin))
                               .arg(int(survey.xlineMax)));
      }
      else
      {
        propCoord->setText(tr("工区全景坐标覆盖"));
      }
    }
    if (propZRange) propZRange->setText(tr("多测线 / 多层位 / 测井联合空间"));
    if (propGrid) propGrid->setText(tr("总井数: %1 口").arg(wells.size()));
    if (propRoleSummary) propRoleSummary->setText(tr("包含工区所有井位、地震工区范围、构造解释层位及辅助地质底图"));

    if (propDetailsText)
    {
      QStringList details;
      details << tr("数据目录: %1").arg(cat->catalogPath());
      details << tr("井实体数: %1 口").arg(wells.size());
      details << tr("地震工区数: %1 个").arg(surveys.size());
      propDetailsText->setText(details.join(QStringLiteral("\n")));
    }

    clearCellWidgets(roleTable); roleTable->setRowCount(0);
    roleTable->setHorizontalHeaderLabels({tr("角色"), tr("主关联"), tr("其他成员"), tr("未决")});
    derived->setRowCount(0);
    missing->hide();
    return;
  }

  // 情况 2：选中了具体资产（例如地震体、层位、测井文件、GeoJSON相图、参考资料等）
  if (!assetId.isEmpty())
  {
    const CatalogAsset a = cat->assetById(assetId);
    if (a.id.isEmpty())
    {
      empty->setText(tr("所选资产不在目录中：%1").arg(assetId));
      empty->setVisible(true);
      content->setVisible(false);
      return;
    }

    empty->setVisible(false);
    content->setVisible(true);
    const CatalogVersion v = m_versionId.isEmpty() ? cat->currentVersion(a.id) : m_doc->versionForPreview(m_versionId);
    const QString abs = svc ? svc->absolutePathForVersion(v) : QString();
    if (v.extra.value(QStringLiteral("mapping_product")).toBool() &&
        (v.extra.value(QStringLiteral("layer_type")) ==
             QLatin1String("vector") ||
         v.extra.value(QStringLiteral("layer_type")) ==
             QLatin1String("raster"))) {
      m_mappingReferenceVersion = v.id;
      m_mappingReference->setEnabled(!v.id.isEmpty());
      m_mappingReference->setToolTip(
          tr("引用 %1 · v%2；重算后仍保留所选版本，不切换当前编辑图件")
              .arg(a.displayName)
              .arg(v.versionNumber));
    }

    QString typeDisplay = a.type;
    QString formatDisplay = tr("未知格式");
    const bool isGeoJson = a.type == QLatin1String("geojson") ||
                           a.type == QLatin1String("boundary") ||
                           a.displayName.endsWith(QLatin1String(".geojson"), Qt::CaseInsensitive);

    if (v.extra.value(QStringLiteral("mapping_product")).toBool()) {
      typeDisplay = tr("编图 / 单因素图件");
      const auto format = v.fileName.section(QLatin1Char('.'), -1).toUpper();
      formatDisplay = tr("%1 · %2").arg(
          format.isEmpty() ? a.format.toUpper() : format,
          v.extra.value(QStringLiteral("layer_type")) == QLatin1String("vector")
              ? tr("矢量")
              : tr("栅格"));
      header->setText(
          v.extra.value(QStringLiteral("title"), a.displayName).toString());
    } else if (a.type == QLatin1String("seismic")) {
      typeDisplay = tr("三维地震数据体 (3D Seismic)");
      formatDisplay = tr("SEG-Y rev1.0 (IEEE/IBM FP32)");
      header->setText(QStringLiteral("%1  (%2)").arg(a.displayName, tr("三维地震")));
    } else if (a.type == QLatin1String("horizon")) {
      typeDisplay = tr("解释层位 (Horizon Grid)");
      formatDisplay = tr("CPS-3 / ZMAP ASCII");
      header->setText(QStringLiteral("%1  (%2)").arg(a.displayName, tr("解释层位")));
    } else if (a.type == QLatin1String("well_log")) {
      typeDisplay = tr("测井曲线 (Well Log)");
      formatDisplay = tr("CWLS LAS 2.0");
      header->setText(QStringLiteral("%1  (%2)").arg(a.displayName, tr("测井曲线")));
    } else if (a.type == QLatin1String("boundary")) {
      typeDisplay = tr("工区边界 (Boundary)");
      formatDisplay = tr("GeoJSON 矢量");
      header->setText(QStringLiteral("%1  (%2)").arg(a.displayName, tr("工区边界")));
    } else if (isGeoJson) {
      typeDisplay = tr("参考相图 (GeoJSON 矢量)");
      formatDisplay = tr("GeoJSON");
      header->setText(QStringLiteral("%1  (%2)").arg(a.displayName, tr("参考相图")));
    } else if (a.type == QLatin1String("auxiliary") ||
               a.type == QLatin1String("document")) {
      typeDisplay = tr("辅助参考资料");
      formatDisplay = a.displayName.section(QLatin1Char('.'), -1).toUpper();
      header->setText(QStringLiteral("%1  (%2)").arg(a.displayName, a.type));
    } else {
      header->setText(QStringLiteral("%1  (%2)").arg(a.displayName, a.type));
    }

    // 1. 基本信息
    if (propName) propName->setText(a.displayName);
    if (propType) propType->setText(typeDisplay);
    if (propFormat) propFormat->setText(formatDisplay);
    if (propPath) propPath->setText(v.path.isEmpty() ? tr("—") : v.path);
    if (propVersion) propVersion->setText(v.versionNumber > 0 ? tr("v%1").arg(v.versionNumber) : tr("—"));
    if (propStatus)
    {
      if (isGeoJson && v.extra.value(QStringLiteral("provisional")).toBool())
        propStatus->setText(tr("就绪 · 临时配准"));
      else if (isGeoJson)
        propStatus->setText(tr("就绪 · 未配准"));
      else
        propStatus->setText(tr("就绪 · 可预览"));
    }

    // 2. 空间与几何
    if (a.type == QLatin1String("seismic"))
    {
      const QVector<CatalogEntity> surveys = cat->entities(QStringLiteral("seismic_survey"));
      CatalogEntity survey = surveys.isEmpty() ? CatalogEntity() : surveys.front();
      if (propCrs) propCrs->setText(tr("工区三维地震测网坐标系"));
      if (propCoord)
      {
        if (survey.inlineMax > survey.inlineMin)
          propCoord->setText(tr("Inline: %1 ~ %2\nCrossline: %3 ~ %4")
              .arg(int(survey.inlineMin)).arg(int(survey.inlineMax))
              .arg(int(survey.xlineMin)).arg(int(survey.xlineMax)));
        else
          propCoord->setText(tr("三维地震数据范围"));
      }
      if (propZRange)
      {
        // 只写实测值：catalog 冻结了起始时间与采样间隔；TWT 末点依赖样本
        // 数（catalog 未存），取不到不臆造。
        if (survey.sampleIntervalUs > 0)
          propZRange->setText(tr("双程旅行时：起始 %1 ms · 采样间隔 %2 ms")
                                  .arg(survey.startTimeMs, 0, 'f', 1)
                                  .arg(survey.sampleIntervalUs / 1000.0, 0, 'f', 1));
        else
          propZRange->setText(tr("—"));
      }
      if (propGrid)
      {
        // 道数 catalog 未存——按冻结的测网范围给真实规格，取不到写「—」。
        if (survey.inlineMax > survey.inlineMin && survey.xlineMax > survey.xlineMin)
          propGrid->setText(tr("三维测网 %1 × %2（Inline × Crossline）")
                                .arg(int(survey.inlineMax - survey.inlineMin) + 1)
                                .arg(int(survey.xlineMax - survey.xlineMin) + 1));
        else
          propGrid->setText(tr("—"));
      }
    }
    else if (a.type == QLatin1String("horizon"))
    {
      if (propCrs) propCrs->setText(tr("工区局部测网坐标系（米）"));
      if (propCoord) propCoord->setText(tr("工区构造层位面网格"));
      if (propZRange) propZRange->setText(tr("双程时间 / 构造深度 (TWT)"));
      if (propGrid) propGrid->setText(tr("—")); // 网格规格 catalog 未存，不臆造
    }
    else if (isGeoJson)
    {
      // F3（goal/perf-systematize 簇2）：GeoJSON 统计（bounds/要素数/属性键）
      // 迁单遍流式门面 + 异步任务（旧路径 readAll 整读 DOM 解析两遍，大相图
      // 阻塞 UI 线程）。此处只铺静态文案，统计占位如实在场；summary 到达后
      // 统一装填（见下方 details 块尾部的一次请求，两处消费共用）。
      if (propCrs)
      {
        if (v.extra.value(QStringLiteral("provisional")).toBool())
          propCrs->setText(tr("工区局部测网（临时配准仿射变换）"));
        else
          propCrs->setText(tr("WGS 84 (经纬度) · 经纬度，与本测网不是同一空间"));
      }
      if (propCoord)
        propCoord->setText(tr("统计中…"));
      if (propZRange) propZRange->setText(tr("—（平面矢量数据）"));
      if (propGrid) propGrid->setText(tr("统计中…"));
    }
    else
    {
      if (propCrs) propCrs->setText(tr("工区局部测网坐标系（米）"));
      if (propCoord) propCoord->setText(tr("工区基准坐标"));
      if (propZRange) propZRange->setText(tr("—"));
      if (propGrid) propGrid->setText(tr("—"));
    }

    // 3. 业务角色与关联
    const QVector<EntityAssetLink> links = cat->linksForAsset(a.id);
    if (propRoleSummary)
    {
      if (links.isEmpty())
        propRoleSummary->setText(tr("独立资产（未挂接到井实体）"));
      else
        propRoleSummary->setText(tr("已挂接 %1 条业务关联").arg(links.size()));
    }
    clearCellWidgets(roleTable); roleTable->setRowCount(0);
    roleTable->setHorizontalHeaderLabels({tr("角色"), QStringLiteral("关联实体"), QStringLiteral("主/成员"), tr("状态")});
    for (const EntityAssetLink &l : links)
    {
      const int r = roleTable->rowCount();
      roleTable->insertRow(r);
      auto *rItem = new QTableWidgetItem(l.role);
      rItem->setFlags(rItem->flags() & ~Qt::ItemIsEditable);
      roleTable->setItem(r, 0, rItem);

      const CatalogEntity e = cat->entityById(l.entityId);
      auto *eItem = new QTableWidgetItem(e.name.isEmpty() ? l.entityId : e.name);
      eItem->setFlags(eItem->flags() & ~Qt::ItemIsEditable);
      roleTable->setItem(r, 1, eItem);

      auto *mItem = new QTableWidgetItem(l.isPrimary ? tr("主关联") : tr("成员"));
      mItem->setFlags(mItem->flags() & ~Qt::ItemIsEditable);
      roleTable->setItem(r, 2, mItem);

      auto *uItem = new QTableWidgetItem(l.unresolved ? tr("未决") : tr("已确认"));
      uItem->setFlags(uItem->flags() & ~Qt::ItemIsEditable);
      roleTable->setItem(r, 3, uItem);
    }

    // 4. 属性明细 / 特征
    if (propDetailsText)
    {
      QStringList details;
      bool geoDetailsHandled = false; // F3：GeoJSON 详情文本由 applier 全权管理时置位
      details << tr("资产标识: %1").arg(a.id);
      details << tr("显示名称: %1").arg(a.displayName);
      if (!v.path.isEmpty())
        details << tr("存储位置: %1").arg(v.path);
      if (a.type == QLatin1String("seismic"))
      {
        details << tr("数据类型: 地震振幅数据体 (SEG-Y)");
        details << tr("振幅动态范围: 浮点连续振幅");
      }
      else if (a.type == QLatin1String("horizon"))
      {
        details << tr("层位属性: 构造解释层面");
        details << tr("数据格式: 规则网格插值曲面");
      }
      else if (isGeoJson)
      {
        // F3：详情行的 GeoJSON 段先铺占位（统计中…），非 Geo 行照常同步铺。
        // 统计到达后由此处的 applier 用 detailsBeforeGeo 重建完整详情文本。
        const QStringList detailsBeforeGeo = details;
        const bool provisional = v.extra.value(QStringLiteral("provisional")).toBool();
        const QString spatialHint = provisional
            ? tr("空间提示: 已临时配准（手工仿射变换至工区测网）")
            : tr("空间提示: 经纬度，与本测网不是同一空间（可使用「临时配准」功能）");
        details << tr("要素个数: 统计中…")
                << tr("坐标范围: 统计中…")
                << tr("属性字段: 统计中…")
                << tr("相名字段: 统计中…")
                << spatialHint;

        // 一次请求装两处（属性标签 + 详情文本；世代号随选择变化作废旧代）。
        const QPointer<EntityPanel> self(this);
        const auto applySummary =
            [self, detailsBeforeGeo, spatialHint](const PreviewDocService::GeoJsonSummary &s) {
              if (!self)
                return;
              QStringList faciesKeys;
              for (const QString &k : s.propKeys)
                if (k.contains(QString::fromUtf8("相")))
                  faciesKeys.append(k);
              if (QLabel *coord = self->findChild<QLabel *>(QStringLiteral("propCoord")))
                coord->setText(s.hasBounds
                                   ? tr("X %1–%2, Y %3–%4")
                                         .arg(QString::number(s.bounds[0], 'f', 2),
                                              QString::number(s.bounds[2], 'f', 2),
                                              QString::number(s.bounds[1], 'f', 2),
                                              QString::number(s.bounds[3], 'f', 2))
                                   : tr("未定义坐标"));
              if (QLabel *grid = self->findChild<QLabel *>(QStringLiteral("propGrid")))
                grid->setText(tr("要素个数：%1").arg(s.featureCount));
              if (QLabel *dt = self->findChild<QLabel *>(QStringLiteral("propDetailsText")))
              {
                QStringList d = detailsBeforeGeo;
                d << tr("要素个数: %1").arg(s.featureCount);
                if (s.hasBounds)
                  d << tr("坐标范围: X %1–%2, Y %3–%4")
                           .arg(QString::number(s.bounds[0], 'f', 2),
                                QString::number(s.bounds[2], 'f', 2),
                                QString::number(s.bounds[1], 'f', 2),
                                QString::number(s.bounds[3], 'f', 2));
                d << tr("属性字段: %1").arg(s.propKeys.isEmpty() ? tr("无") : s.propKeys.join(QStringLiteral(", ")));
                d << tr("相名字段: %1").arg(faciesKeys.isEmpty() ? tr("无") : faciesKeys.join(QStringLiteral(", ")));
                d << spatialHint;
                dt->setText(d.join(QStringLiteral("\n")));
              }
            };
        if (abs.isEmpty() || !QFile::exists(abs))
        {
          // 文件缺失：不留「统计中」悬置——空 summary 即回退（未定义坐标/0）。
          applySummary(PreviewDocService::GeoJsonSummary{});
          geoDetailsHandled = true;
        }
        else
        {
          geoDetailsHandled = requestGeoJsonSummary(abs, applySummary);
        }
      }
      if (!geoDetailsHandled) // F3：同步路径 applier 已装终态，跳过占位覆盖
        propDetailsText->setText(details.join(QStringLiteral("\n")));
    }

    // 5. 派生产物
    for (int r = 0; r < derived->rowCount(); ++r)
      if (QWidget *w = derived->cellWidget(r, 2))
      {
        derived->removeCellWidget(r, 2);
        w->setParent(nullptr);
        w->deleteLater();
      }
    derived->setRowCount(0);
    const QVector<CatalogVersion> allVers = cat->versionsForAsset(a.id);
    for (const CatalogVersion &ver : allVers)
    {
      if (ver.stage == QLatin1String("DERIVED") || (v.versionNumber > 0 && ver.versionNumber > v.versionNumber))
      {
        const int r = derived->rowCount();
        derived->insertRow(r);
        auto *nameItem = new QTableWidgetItem(ver.fileName.isEmpty() ? a.displayName : ver.fileName);
        nameItem->setFlags(nameItem->flags() & ~Qt::ItemIsEditable);
        derived->setItem(r, 0, nameItem);
        auto *verItem = new QTableWidgetItem(tr("v%1").arg(ver.versionNumber));
        verItem->setFont(PaleoTheme::monoFont());
        verItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        derived->setItem(r, 1, verItem);
        if (ver.extra.value(QStringLiteral("stale")).toBool())
          derived->setCellWidget(
              r, 2, PaleoTheme::capsuleLabel(tr("过时"), PaleoTheme::CapsuleKind::Warning, derived));
        else if (ver.extra.value(QStringLiteral("provisional")).toBool())
          derived->setCellWidget(
              r, 2, PaleoTheme::capsuleLabel(tr("临时配准"), PaleoTheme::CapsuleKind::Neutral, derived));
        else
          derived->setItem(r, 2, mutedCell(QStringLiteral("—")));
      }
    }
    missing->hide();
    // D4.8 统计段：资产态摘要。
    if (auto *stats = findChild<QLabel *>(QStringLiteral("propStatsText")))
      stats->setText(tr("版本 %1 个（当前 %2）· 关联 %3 条 · 未决 %4")
                         .arg(cat->versionsForAsset(a.id).size())
                         .arg(v.versionNumber > 0 ? tr("v%1").arg(v.versionNumber) : tr("—"))
                         .arg(links.size())
                         .arg(int(std::count_if(links.begin(), links.end(),
                                                [](const EntityAssetLink &l) {
                                                  return l.unresolved;
                                                }))));
    // P3 D4.3：资产版本时间线（新→旧版本卡）。
    if (m_timeline)
      m_timeline->loadVersions(cat->versionsForAsset(a.id));
    if (m_topology)
      m_topology->loadTopology(cat,
                               m_ctx.entityOverrides ? *m_ctx.entityOverrides
                                                     : paleo::dataops::EntityOverrideStore(), m_entityId, m_assetId);
    return;
  }

  // 情况 3：选中了实体
  if (!entityId.isEmpty())
  {
    const EntityView view = entityDataView(*cat, entityId);
    if (view.entity.id.isEmpty())
    {
      empty->setText(tr("所选实体不在目录中：%1").arg(entityId));
      empty->setVisible(true);
      content->setVisible(false);
      return;
    }

    empty->setVisible(false);
    content->setVisible(true);

    // D4.1/D4.2：显示名/坐标经实体改写表（视图层 override，可撤销）。
    const paleo::dataops::EntityOverride ovr =
        m_ctx.entityOverrides ? m_ctx.entityOverrides->overrideFor(view.entity.id)
                              : paleo::dataops::EntityOverride();
    const QString title = !ovr.name.isEmpty() ? ovr.name
                          : view.entity.name.isEmpty() ? view.entity.id
                                                       : view.entity.name;
    QString kindText = tr("井实体");
    if (view.entity.entityType == QLatin1String("auxiliary"))
      kindText = tr("辅助资料");
    else if (view.entity.entityType == QLatin1String("seismic_survey"))
      kindText = tr("地震工区");
    else if (view.entity.entityType == QLatin1String("sequence_boundary"))
      kindText = tr("层序界面");
    else if (view.entity.entityType == QLatin1String("planned"))
      kindText = tr("计划井（布井候选）");
    header->setText(QStringLiteral("%1  (%2)").arg(title, kindText));

    // 1. 基本信息
    if (propName) propName->setText(title);
    if (propType)
    {
      const QString t = view.entity.entityType;
      propType->setText(t == QLatin1String("auxiliary") ? tr("辅助资料 (Auxiliary)")
          : t == QLatin1String("seismic_survey") ? tr("地震工区 (Survey)")
          : t == QLatin1String("sequence_boundary") ? tr("层序界面 (Sequence boundary)")
          : t == QLatin1String("planned") ? tr("计划井 (Planned well)")
          : tr("井 (Well)"));
    }
    if (propFormat) propFormat->setText(tr("工程实体记录"));
    if (propPath) propPath->setText(tr("受管工程目录"));
    if (propVersion) propVersion->setText(tr("v1"));
    if (propStatus) propStatus->setText(tr("正常 · 已接入"));

    // 2. 空间与几何
    if (propCrs) propCrs->setText(tr("工区局部测网坐标系（米）"));
    if (propCoord)
    {
      if (ovr.hasCoords)
        propCoord->setText(tr("地面坐标 X: %1, Y: %2")
            .arg(QString::number(ovr.surfaceX, 'f', 2))
            .arg(QString::number(ovr.surfaceY, 'f', 2)));
      else if (view.entity.hasSurface)
        propCoord->setText(tr("地面坐标 X: %1, Y: %2")
            .arg(QString::number(view.entity.surfaceX, 'f', 2))
            .arg(QString::number(view.entity.surfaceY, 'f', 2)));
      else
        propCoord->setText(tr("未定义坐标"));
    }
    if (propZRange)
    {
      const auto td = view.entity.tdValue(), kb = view.entity.kbValue();
      if (td && *td > 0)
        propZRange->setText(tr("完钻井深 %1 m (补心高 %2 m)").arg(QString::number(*td, 'f', 2))
            .arg(kb ? QString::number(*kb, 'f', 2) : tr("—")));
      else
        propZRange->setText(tr("—"));
    }
    if (propGrid)
    {
      if (view.entity.entityType == QLatin1String("auxiliary"))
        propGrid->setText(tr("参考相图 / 辅助图件"));
      else if (view.entity.entityType == QLatin1String("seismic_survey"))
        propGrid->setText(tr("地震三维测网网格"));
      else
        propGrid->setText(tr("单井测量与轨迹"));
    }

    // 3. 业务角色与关联
    if (propRoleSummary)
      propRoleSummary->setText(tr("关联资产槽位（全 9 槽词表枚举）"));

    clearCellWidgets(roleTable); roleTable->setRowCount(0);
    roleTable->setHorizontalHeaderLabels({tr("角色"), tr("主关联"), tr("其他成员"), tr("未决")});
    for (const RoleSlot &slot : view.roleSlots)
    {
      const bool slotEmpty = slot.primary.assetId.isEmpty() && slot.members.isEmpty() &&
                             slot.unresolved.isEmpty();
      if (slot.def.role == QLatin1String("well_log") && !slotEmpty)
      {
        const QString roleLabel =
            slot.def.display.isEmpty() ? slot.def.role : slot.def.display;
        QVector<WellLogRow> logRows;
        if (!slot.primary.assetId.isEmpty())
          logRows.append(WellLogRow{slot.primary, false});
        for (const EntityAssetLink &m : slot.members)
          logRows.append(WellLogRow{m, false});
        for (const EntityAssetLink &u : slot.unresolved)
          logRows.append(WellLogRow{u, true});
        std::stable_sort(logRows.begin(), logRows.end(),
                         [](const WellLogRow &a, const WellLogRow &b) {
                           return a.link.ordinal < b.link.ordinal;
                         });
        for (const WellLogRow &row : logRows)
        {
          const int r = roleTable->rowCount();
          roleTable->insertRow(r);
          auto *roleItem = new QTableWidgetItem(roleLabel);
          roleItem->setFlags(roleItem->flags() & ~Qt::ItemIsEditable);
          roleTable->setItem(r, 0, roleItem);

          const CatalogAsset a = cat->assetById(row.link.assetId);
          QString shown = a.displayName.isEmpty() ? row.link.assetId : a.displayName;
          const CatalogVersion pv = cat->currentVersion(row.link.assetId);
          if (!pv.id.isEmpty())
            shown += tr(" v%1").arg(pv.versionNumber);
          if (!row.unresolved)
            shown = tr("%1 · %2").arg(shown, row.link.isPrimary ? tr("主文件") : tr("成员"));
          auto *nameItem = new QTableWidgetItem(shown);
          nameItem->setFlags(nameItem->flags() & ~Qt::ItemIsEditable);
          roleTable->setItem(r, 1, nameItem);

          if (row.unresolved)
          {
            roleTable->setItem(r, 2, mutedCell(QStringLiteral("—")));
            auto *pending = new QTableWidgetItem(tr("未决关联"));
            pending->setFlags(pending->flags() & ~Qt::ItemIsEditable);
            if (!row.link.note.isEmpty())
              pending->setToolTip(row.link.note);
            roleTable->setItem(r, 3, pending);
          }
          else if (!row.link.isPrimary)
          {
            auto *btn = new QPushButton(tr("设为主文件"), roleTable);
            btn->setObjectName(QStringLiteral("setWellLogPrimaryButton"));
            const QString linkedAssetId = row.link.assetId;
            connect(btn, &QPushButton::clicked, this, [this, entityId, linkedAssetId] {
              emit wellLogSetPrimaryRequested(entityId, linkedAssetId);
            });
            roleTable->setCellWidget(r, 2, btn);
            roleTable->setItem(r, 3, mutedCell(QStringLiteral("—")));
            roleTable->resizeRowToContents(r);
          }
          else
          {
            roleTable->setItem(r, 2, mutedCell(QStringLiteral("—")));
            roleTable->setItem(r, 3, mutedCell(QStringLiteral("—")));
          }
        }
        continue;
      }

      const int r = roleTable->rowCount();
      roleTable->insertRow(r);
      auto *roleItem = new QTableWidgetItem(
          slot.def.display.isEmpty() ? slot.def.role : slot.def.display);
      roleItem->setFlags(roleItem->flags() & ~Qt::ItemIsEditable);
      if (slotEmpty)
        PaleoTheme::setItemTextColor(roleItem, PaleoTheme::ItemTextColor::Muted); // 空槽灰字（现取随主题）
      roleTable->setItem(r, 0, roleItem);

      if (!slot.primary.assetId.isEmpty())
      {
        const CatalogAsset pa = cat->assetById(slot.primary.assetId);
        QString primary = pa.displayName.isEmpty() ? slot.primary.assetId : pa.displayName;
        const CatalogVersion pv = cat->currentVersion(slot.primary.assetId);
        if (!pv.id.isEmpty())
          primary += tr(" v%1").arg(pv.versionNumber);
        auto *it = new QTableWidgetItem(primary);
        it->setFlags(it->flags() & ~Qt::ItemIsEditable);
        roleTable->setItem(r, 1, it);
      }
      else
        roleTable->setItem(r, 1, mutedCell(slotEmpty ? tr("缺失") : QStringLiteral("—")));

      QStringList memberNames, pendingNames, pendingNotes;
      for (const EntityAssetLink &m : slot.members)
      {
        const CatalogAsset a = cat->assetById(m.assetId);
        memberNames << (a.displayName.isEmpty() ? m.assetId : a.displayName);
      }
      for (const EntityAssetLink &u : slot.unresolved)
      {
        const CatalogAsset a = cat->assetById(u.assetId);
        pendingNames << (a.displayName.isEmpty() ? u.assetId : a.displayName);
        if (!u.note.isEmpty())
          pendingNotes << u.note;
      }
      auto *membersItem = memberNames.isEmpty()
                              ? mutedCell(QStringLiteral("—"))
                              : new QTableWidgetItem(memberNames.join(QStringLiteral("、")));
      if (!memberNames.isEmpty())
        membersItem->setFlags(membersItem->flags() & ~Qt::ItemIsEditable);
      roleTable->setItem(r, 2, membersItem);
      if (pendingNames.isEmpty())
        roleTable->setItem(r, 3, mutedCell(QStringLiteral("—")));
      else
      {
        auto *it = new QTableWidgetItem(pendingNames.join(QStringLiteral("、")));
        it->setFlags(it->flags() & ~Qt::ItemIsEditable);
        if (!pendingNotes.isEmpty())
          it->setToolTip(pendingNotes.join(QStringLiteral("\n"))); // 候选名在徽标同款位置
        roleTable->setItem(r, 3, it);
      }
    }

    // 4. 属性明细 / 特征
    if (propDetailsText)
    {
      QStringList details;
      if (view.entity.entityType == QLatin1String("auxiliary"))
      {
        details << tr("资料标识: %1").arg(view.entity.id);
        details << tr("资料名称: %1").arg(view.entity.name);
      }
      else
      {
        details << tr("井编号: %1").arg(view.entity.id);
        details << tr("井名: %1").arg(view.entity.name);
        if (view.entity.hasSurface)
        {
          details << tr("井口坐标: X=%1, Y=%2")
                         .arg(QString::number(view.entity.surfaceX, 'f', 2))
                         .arg(QString::number(view.entity.surfaceY, 'f', 2));
        }
        const QVector<EntityAssetLink> links = cat->linksForEntity(view.entity.id);
        QStringList logNames, topNames;
        for (const EntityAssetLink &l : links)
        {
          const CatalogAsset a = cat->assetById(l.assetId);
          if (l.role == QLatin1String("well_log"))
            logNames << a.displayName;
          else if (l.role == QLatin1String("tops"))
            topNames << a.displayName;
        }
        if (!logNames.isEmpty())
          details << tr("测井曲线数据: %1").arg(logNames.join(QStringLiteral(", ")));
        if (!topNames.isEmpty())
          details << tr("分层数据: %1").arg(topNames.join(QStringLiteral(", ")));
      }
      propDetailsText->setText(details.join(QStringLiteral("\n")));
    }

    // 5. 下游派生产物
    for (int r = 0; r < derived->rowCount(); ++r)
      if (QWidget *w = derived->cellWidget(r, 2))
      {
        derived->removeCellWidget(r, 2);
        w->setParent(nullptr);
        w->deleteLater();
      }
    derived->setRowCount(0);
    for (const CatalogVersion &v : view.derivedProducts)
    {
      const int r = derived->rowCount();
      derived->insertRow(r);
      const CatalogAsset a = cat->assetById(v.assetId);
      const QString name = !a.displayName.isEmpty() ? a.displayName
                           : !v.fileName.isEmpty()  ? v.fileName
                                                    : v.id;
      auto *nameItem = new QTableWidgetItem(name);
      nameItem->setFlags(nameItem->flags() & ~Qt::ItemIsEditable);
      derived->setItem(r, 0, nameItem);
      auto *ver = new QTableWidgetItem(tr("v%1").arg(v.versionNumber));
      ver->setFont(PaleoTheme::monoFont());
      ver->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
      derived->setItem(r, 1, ver);
      if (v.extra.value(QStringLiteral("stale")).toBool())
        derived->setCellWidget(
            r, 2, PaleoTheme::capsuleLabel(tr("过时"), PaleoTheme::CapsuleKind::Warning, derived));
      else
        derived->setItem(r, 2, mutedCell(QStringLiteral("—")));
    }

    // 悬空血缘诊断
    if (view.missingSources.isEmpty())
      missing->hide();
    else
    {
      missing->setText(tr("血缘诊断：缺失源版本 %1")
                           .arg(view.missingSources.join(QStringLiteral("、"))));
      missing->setStyleSheet(
          PaleoTheme::capsuleStyleSheet(PaleoTheme::CapsuleKind::Warning));
      missing->show();
    }
    // P3 D4.3：实体态时间线 = 已决资产的全部版本（新→旧聚合）。
    if (m_timeline)
    {
      QVector<CatalogVersion> agg;
      for (const RoleSlot &slot : view.roleSlots)
      {
        if (!slot.primary.assetId.isEmpty())
          agg += cat->versionsForAsset(slot.primary.assetId);
        for (const EntityAssetLink &m : slot.members)
          agg += cat->versionsForAsset(m.assetId);
      }
      m_timeline->loadVersions(agg);
    }
    if (m_topology)
      m_topology->loadTopology(cat,
                               m_ctx.entityOverrides ? *m_ctx.entityOverrides
                                                     : paleo::dataops::EntityOverrideStore(), m_entityId, m_assetId);
    // D4.8 统计段：实体态摘要。
    if (auto *stats = findChild<QLabel *>(QStringLiteral("propStatsText")))
    {
      int filled = 0;
      for (const RoleSlot &slot : view.roleSlots)
        if (!slot.primary.assetId.isEmpty() || !slot.members.isEmpty())
          ++filled;
      stats->setText(tr("角色槽 %1/%2 已填 · 派生产物 %3 · 缺失源 %4")
                         .arg(filled)
                         .arg(view.roleSlots.size())
                         .arg(view.derivedProducts.size())
                         .arg(view.missingSources.size()));
    }
    return;
  }
}
