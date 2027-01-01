// 层：视图
#include "datalist.h"

#include "../notifications/paleonotify.h"
#include "../paleoprompt.h"
#include "../../catalog/datacatalog_api.h"
#include "../../services/previewdoc.h"
#include "services/workspace/viewdescriptor.h"
#include "ui/host/viewregistry.h"

#include <QAction>
#include <QMenu>
#include <QSet>
#include <QTreeWidget>
#include <QTreeWidgetItem>

#include <memory>

namespace {

namespace DataItemKinds = paleo::workspace::DataItemKinds;
using paleo::workspace::DataItemRef;
using paleo::workspace::ViewTypeDescriptor;

QString formatOpenViewLabel(const DataListPanel::OpenViewTarget &target)
{
  QString label = target.title.trimmed().isEmpty() ? target.docId : target.title.trimmed();
  if (!target.channelLabel.trimmed().isEmpty()) {
    label += DataListPanel::tr(" · 频道 %1").arg(target.channelLabel.trimmed());
  }
  if (target.active) {
    label += DataListPanel::tr("（当前）");
  }
  return label;
}

} // namespace

void DataListPanel::setOpenViewsProvider(std::function<QVector<OpenViewTarget>()> provider)
{
  m_openViewsProvider = std::move(provider);
}

void DataListPanel::notifyOverlayItemOnViewRequested(const DataItemRef &item,
                                                     const QString &assetType,
                                                     const QString &targetDocId,
                                                     const QString &targetViewTypeId)
{
  emit overlayItemOnViewRequested(item, assetType, targetDocId, targetViewTypeId);
}

void DataListPanel::appendOverlayToOpenViewsSubmenu(QMenu *menu,
                                                    const DataItemRef &item,
                                                    const QString &effectiveType)
{
  if (!menu || !m_viewRegistry || !m_openViewsProvider || !item.isValid())
    return;
  const QList<ViewTypeDescriptor> allowed =
      m_viewRegistry->overlayDescriptorsFor(item, effectiveType);
  if (allowed.isEmpty())
    return;
  QSet<QString> allowedTypes;
  for (const ViewTypeDescriptor &desc : allowed) {
    allowedTypes.insert(desc.viewTypeId);
  }
  const QVector<OpenViewTarget> targets = m_openViewsProvider();
  QVector<OpenViewTarget> matched;
  for (const OpenViewTarget &t : targets) {
    if (!t.docId.isEmpty() && allowedTypes.contains(t.viewTypeId)) {
      matched.append(t);
    }
  }
  if (matched.isEmpty())
    return;
  QMenu *subMenu = menu->addMenu(tr("叠加到已打开视图"));
  subMenu->setObjectName(QStringLiteral("overlayToOpenViewsMenu"));
  for (const OpenViewTarget &target : matched) {
    QAction *act = subMenu->addAction(formatOpenViewLabel(target));
    act->setObjectName(QStringLiteral("overlayTarget.") + target.docId);
    connect(act, &QAction::triggered, this,
            [this, item, effectiveType, docId = target.docId, viewTypeId = target.viewTypeId] {
              notifyOverlayItemOnViewRequested(item, effectiveType, docId, viewTypeId);
            });
  }
}

void DataListPanel::appendSingleWellEntityContextActions(QMenu *menu, const QString &entityId)
{
  if (!menu || !m_doc || !m_doc->catalog())
    return;
  const CatalogEntity ent = m_doc->catalog()->entityById(entityId);
  if (ent.entityType != QLatin1String("well"))
    return;
  // 实体菜单没有树节点的 UserRole+4：模型井 id 从实体 extra 取（与树节点
  // 同源，F6-5）；无模型井的目录井保持 0。
  const qlonglong modelWellId =
      ent.extra.value(QStringLiteral("areaModelWellId")).toLongLong();
  QMenu *openWith = menu->addMenu(tr("打开方式"));
  openWith->setObjectName(QStringLiteral("wellEntityOpenWithMenu"));
  const QString wellName = m_entityOv.displayName(ent);
  auto *openChart = openWith->addAction(tr("单井柱状图"));
  connect(openChart, &QAction::triggered, this, [this, modelWellId, wellName, entityId] {
    if (modelWellId > 0)
    {
      emit modelWellOpenModeRequested(modelWellId, wellName, entityId, QStringLiteral("chart"));
      return;
    }
    // 无模型井 id：与树双击回退同口径，打开该井首个已决关联资产（实体 id
    // 不是资产 id，直接当资产打开必然静默失败）。
    if (DataCatalog *cat = m_doc ? m_doc->catalog() : nullptr)
      for (const EntityAssetLink &l : cat->linksForEntity(entityId))
        if (!l.unresolved && !l.assetId.isEmpty())
        {
          emit assetWellActivated(l.assetId, entityId);
          emit assetFocusRequested(l.assetId);
          return;
        }
    emit modelWellOpenModeRequested(0, wellName, entityId, QStringLiteral("chart"));
  });
  auto *openSection = openWith->addAction(tr("连井剖面"));
  connect(openSection, &QAction::triggered, this, [this, modelWellId, wellName, entityId] {
    emit modelWellOpenModeRequested(modelWellId, wellName, entityId, QStringLiteral("well_section"));
  });
  auto *openCorr = openWith->addAction(tr("地层对比"));
  connect(openCorr, &QAction::triggered, this, [this, modelWellId, wellName, entityId] {
    emit modelWellOpenModeRequested(modelWellId, wellName, entityId, QStringLiteral("correlation"));
  });
  // 叠加子菜单按数值模型井 id 建 DataItemRef（加载器做 toLongLong）；
  // 无模型井 id 时跳过，避免生成必然解析失败的无效项。
  if (modelWellId > 0)
    appendOverlayToOpenViewsSubmenu(
        menu,
        DataItemRef{QString::fromLatin1(DataItemKinds::kModelWell), QString::number(modelWellId), {}, {}},
        QStringLiteral("well_head"));
  menu->addSeparator();
}

QMenu *DataListPanel::buildSeismicMarkerMenu(const QString &sectionId,
                                             const QString &markerId,
                                             QWidget *parent)
{
  if (sectionId.isEmpty() || markerId.isEmpty())
    return nullptr;
  const paleo::seismicobj::SectionPointMarker *mkPtr = nullptr;
  for (const auto &s : m_seismicSections) {
    if (s.id != sectionId)
      continue;
    mkPtr = s.findMarker(markerId);
    break;
  }
  if (!mkPtr)
    return nullptr;
  auto *menu = new QMenu(parent);
  menu->setObjectName(QStringLiteral("seismicSectionMarkerContextMenu"));
  auto *locateAct = menu->addAction(tr("定位到点位"));
  connect(locateAct, &QAction::triggered, this, [this, sectionId, markerId] {
    emit seismicSectionMarkerLocateRequested(sectionId, markerId);
  });
  auto *renameAct = menu->addAction(tr("重命名…"));
  connect(renameAct, &QAction::triggered, this, [this, sectionId, markerId, name = mkPtr->name] {
    PaleoPrompt::TextOptions opt;
    opt.text = name;
    opt.acceptText = tr("重命名");
    const auto entered = PaleoPrompt::getText(this, tr("重命名点位"), tr("名称"), opt);
    if (entered && !entered->trimmed().isEmpty())
      emit seismicSectionMarkerRenameRequested(sectionId, markerId, entered->trimmed());
  });
  auto *editAct = menu->addAction(tr("编辑属性…"));
  connect(editAct, &QAction::triggered, this, [this, sectionId, markerId] {
    emit seismicSectionMarkerEditRequested(sectionId, markerId);
  });
  const bool visible = mkPtr->visible;
  auto *visAct = menu->addAction(visible ? tr("在平面图隐藏") : tr("在平面图显示"));
  connect(visAct, &QAction::triggered, this, [this, sectionId, markerId, visible] {
    emit seismicSectionMarkerToggleVisibleRequested(sectionId, markerId, !visible);
  });
  auto *reinferAct = menu->addAction(tr("重新推断地层位置"));
  connect(reinferAct, &QAction::triggered, this, [this, sectionId, markerId] {
    emit seismicSectionMarkerReinferStratRequested(sectionId, markerId);
  });
  auto *evAct = menu->addAction(tr("记为解释证据"));
  connect(evAct, &QAction::triggered, this, [this, sectionId, markerId] {
    emit seismicSectionMarkerLinkEvidenceRequested(sectionId, markerId);
  });
  menu->addSeparator();
  auto *delAct = menu->addAction(tr("删除点位"));
  connect(delAct, &QAction::triggered, this, [this, sectionId, markerId] {
    emit seismicSectionMarkerDeleteRequested(sectionId, markerId);
  });
  return menu;
}

QMenu *DataListPanel::buildSeismicSectionMenu(const QString &sectionId, QWidget *parent)
{
  const paleo::seismicobj::SeismicSectionObject *secPtr = nullptr;
  for (const auto &s : m_seismicSections) {
    if (s.id == sectionId) {
      secPtr = &s;
      break;
    }
  }
  if (!secPtr)
    return nullptr;
  const QString currentName = secPtr->name;
  const bool currentlyVisible = secPtr->planar.visibleOnMap;

  auto *menu = new QMenu(parent);
  menu->setObjectName(QStringLiteral("seismicSectionContextMenu"));
  auto *openAct = menu->addAction(tr("打开剖面视图"));
  connect(openAct, &QAction::triggered, this, [this, sectionId] {
    emit seismicSectionActivated(sectionId);
  });
  auto *openStrataAct = menu->addAction(tr("打开剖面并叠加地层"));
  openStrataAct->setObjectName(QStringLiteral("openSeismicSectionWithStrataAction"));
  connect(openStrataAct, &QAction::triggered, this, [this, sectionId] {
    emit seismicSectionOpenModeRequested(sectionId, QStringLiteral("tab_strata"));
  });
  QMenu *openWith = menu->addMenu(tr("打开方式"));
  auto *openTab = openWith->addAction(tr("独立剖面标签"));
  connect(openTab, &QAction::triggered, this, [this, sectionId] {
    emit seismicSectionOpenModeRequested(sectionId, QStringLiteral("tab"));
  });
  auto *openSplit = openWith->addAction(tr("左地图 + 右剖面分屏"));
  connect(openSplit, &QAction::triggered, this, [this, sectionId] {
    emit seismicSectionOpenModeRequested(sectionId, QStringLiteral("split"));
  });
  auto *open3d = openWith->addAction(tr("三维地震幕帘"));
  connect(open3d, &QAction::triggered, this, [this, sectionId] {
    emit seismicSectionOpenModeRequested(sectionId, QStringLiteral("3d"));
  });
  auto *locateAct = menu->addAction(tr("在平面图定位"));
  connect(locateAct, &QAction::triggered, this, [this, sectionId] {
    emit seismicSectionLocateRequested(sectionId);
  });
  auto *visAct = menu->addAction(currentlyVisible ? tr("隐藏平面测线") : tr("显示平面测线"));
  connect(visAct, &QAction::triggered, this, [this, sectionId, currentlyVisible] {
    emit seismicSectionToggleMapVisibleRequested(sectionId, !currentlyVisible);
  });
  appendOverlayToOpenViewsSubmenu(
      menu, DataItemRef{QString::fromLatin1(DataItemKinds::kSeismicSectionObject), sectionId, {}, {}},
      QString());
  menu->addSeparator();
  auto *renameAct = menu->addAction(tr("重命名…"));
  connect(renameAct, &QAction::triggered, this, [this, sectionId, currentName] {
    PaleoPrompt::TextOptions opt;
    opt.text = currentName;
    opt.acceptText = tr("重命名");
    const auto entered = PaleoPrompt::getText(this, tr("重命名地震剖面"), tr("新名称："), opt);
    const QString next = entered ? entered->trimmed() : QString();
    if (entered && !next.isEmpty() && next != currentName)
      emit seismicSectionRenameRequested(sectionId, next);
  });
  auto *dupAct = menu->addAction(tr("复制为新剖面"));
  connect(dupAct, &QAction::triggered, this, [this, sectionId] {
    emit seismicSectionDuplicateRequested(sectionId);
  });
  auto *delAct = menu->addAction(tr("删除剖面…"));
  connect(delAct, &QAction::triggered, this, [this, sectionId, currentName] {
    if (PaleoNotify::ask(this, tr("删除地震剖面"),
                         tr("确定删除剖面「%1」及其全部标注吗？").arg(currentName))) {
      emit seismicSectionDeleteRequested(sectionId);
    }
  });
  menu->addSeparator();
  auto *drawAct = menu->addAction(tr("在地图上绘制新剖面…"));
  connect(drawAct, &QAction::triggered, this, &DataListPanel::seismicSectionDrawNewRequested);
  return menu;
}

QMenu *DataListPanel::buildWellSectionMenu(const QString &sectionId, QWidget *parent)
{
  const WellSectionNavEntry *secPtr = nullptr;
  for (const auto &s : m_wellSections) {
    if (s.sectionId == sectionId) {
      secPtr = &s;
      break;
    }
  }
  if (!secPtr)
    return nullptr;
  const bool currentlyVisible = secPtr->visibleOnMap;
  auto *menu = new QMenu(parent);
  menu->setObjectName(QStringLiteral("wellSectionContextMenu"));
  auto *openAct = menu->addAction(tr("打开连井剖面"));
  connect(openAct, &QAction::triggered, this, [this, sectionId] {
    emit wellSectionActivated(sectionId);
  });
  QMenu *openWith = menu->addMenu(tr("打开方式"));
  auto *openTab = openWith->addAction(tr("独立标签"));
  connect(openTab, &QAction::triggered, this, [this, sectionId] {
    emit wellSectionOpenModeRequested(sectionId, QStringLiteral("tab"));
  });
  auto *openSplit = openWith->addAction(tr("左地图 + 右剖面分屏"));
  connect(openSplit, &QAction::triggered, this, [this, sectionId] {
    emit wellSectionOpenModeRequested(sectionId, QStringLiteral("split"));
  });
  auto *openFence = openWith->addAction(tr("栅栏图"));
  connect(openFence, &QAction::triggered, this, [this, sectionId] {
    emit wellSectionOpenModeRequested(sectionId, QStringLiteral("fence"));
  });
  auto *locateAct = menu->addAction(tr("在平面图定位"));
  connect(locateAct, &QAction::triggered, this, [this, sectionId] {
    emit wellSectionLocateRequested(sectionId);
  });
  if (secPtr->hasPlanarCoords) {
    auto *visAct = menu->addAction(currentlyVisible ? tr("隐藏平面轨迹") : tr("显示平面轨迹"));
    connect(visAct, &QAction::triggered, this, [this, sectionId, currentlyVisible] {
      emit wellSectionToggleMapVisibleRequested(sectionId, !currentlyVisible);
    });
  }
  return menu;
}

QMenu *DataListPanel::buildSeismicLineMenu(const QString &assetId,
                                           const QString &sliceAxis,
                                           QWidget *parent)
{
  if (assetId.isEmpty())
    return nullptr;
  auto *menu = new QMenu(parent);
  menu->setObjectName(QStringLiteral("seismicLineContextMenu"));
  auto *openAct = menu->addAction(tr("打开剖面视图"));
  connect(openAct, &QAction::triggered, this, [this, assetId, sliceAxis] {
    emit seismicLineActivated(assetId, sliceAxis);
  });
  QMenu *openWith = menu->addMenu(tr("打开方式"));
  auto *openTab = openWith->addAction(tr("独立剖面标签"));
  connect(openTab, &QAction::triggered, this, [this, assetId, sliceAxis] {
    emit seismicLineOpenModeRequested(assetId, sliceAxis, QStringLiteral("tab"));
  });
  auto *openSplit = openWith->addAction(tr("右侧同屏分屏"));
  connect(openSplit, &QAction::triggered, this, [this, assetId, sliceAxis] {
    emit seismicLineOpenModeRequested(assetId, sliceAxis, QStringLiteral("split"));
  });
  auto *open3d = openWith->addAction(tr("三维地震视口"));
  connect(open3d, &QAction::triggered, this, [this, assetId, sliceAxis] {
    emit seismicLineOpenModeRequested(assetId, sliceAxis, QStringLiteral("3d"));
  });
  auto *locateAct = menu->addAction(tr("在平面图定位工区"));
  connect(locateAct, &QAction::triggered, this, [this, assetId, sliceAxis] {
    emit seismicLineOpenModeRequested(assetId, sliceAxis, QStringLiteral("locate_map"));
  });
  return menu;
}

QMenu *DataListPanel::buildModelWellMenu(QTreeWidgetItem *item, QWidget *parent)
{
  const qlonglong modelWellId = item->data(0, Qt::UserRole + 4).toLongLong();
  if (modelWellId <= 0)
    return nullptr;
  const QString wellName = item->text(0);
  const QString entityId = item->data(0, Qt::UserRole + 1).toString();
  auto *menu = new QMenu(parent);
  menu->setObjectName(QStringLiteral("modelWellContextMenu"));
  auto *openAct = menu->addAction(tr("打开单井柱状图"));
  connect(openAct, &QAction::triggered, this, [this, modelWellId, wellName] {
    emit modelWellChartRequested(modelWellId, wellName);
  });
  QMenu *openWith = menu->addMenu(tr("打开方式"));
  auto *openChart = openWith->addAction(tr("单井柱状图"));
  connect(openChart, &QAction::triggered, this, [this, modelWellId, wellName, entityId] {
    emit modelWellOpenModeRequested(modelWellId, wellName, entityId, QStringLiteral("chart"));
  });
  auto *openSection = openWith->addAction(tr("连井剖面"));
  connect(openSection, &QAction::triggered, this, [this, modelWellId, wellName, entityId] {
    emit modelWellOpenModeRequested(modelWellId, wellName, entityId, QStringLiteral("well_section"));
  });
  auto *openCorr = openWith->addAction(tr("地层对比"));
  connect(openCorr, &QAction::triggered, this, [this, modelWellId, wellName, entityId] {
    emit modelWellOpenModeRequested(modelWellId, wellName, entityId, QStringLiteral("correlation"));
  });
  auto *locateAct = menu->addAction(tr("在平面图定位井位"));
  connect(locateAct, &QAction::triggered, this, [this, modelWellId, wellName, entityId] {
    if (!entityId.isEmpty())
      emit wellSelected(entityId);
    emit modelWellOpenModeRequested(modelWellId, wellName, entityId, QStringLiteral("map_locate"));
  });
  appendOverlayToOpenViewsSubmenu(
      menu,
      DataItemRef{QString::fromLatin1(DataItemKinds::kModelWell), QString::number(modelWellId), {}, {}},
      QString());
  if (m_vdbUpload && !entityId.isEmpty()) {
    menu->addSeparator();
    auto *vdbAct = menu->addAction(tr("添加到 VDB 上传清单"));
    vdbAct->setObjectName(QStringLiteral("addToVdbUploadAction"));
    connect(vdbAct, &QAction::triggered, this, [this, entityId] {
      if (m_vdbUpload)
        m_vdbUpload({entityId}, {});
    });
  }
  return menu;
}

QMenu *DataListPanel::buildContextMenuForTreeItem(QTreeWidgetItem *item, QWidget *parent)
{
  if (!item)
    return nullptr;
  QWidget *menuParent = parent ? parent : this;
  const QString nodeType = item->data(0, Qt::UserRole + 2).toString();
  const QString sub = item->data(0, Qt::UserRole + 3).toString();

  if (nodeType == QLatin1String("seismic_section_create_hint") ||
      (nodeType == QLatin1String("category") && sub == QLatin1String("seismic_section_group"))) {
    auto *menu = new QMenu(menuParent);
    menu->setObjectName(QStringLiteral("seismicSectionGroupContextMenu"));
    auto *drawAct = menu->addAction(tr("在地图上绘制地震剖面…"));
    connect(drawAct, &QAction::triggered, this, &DataListPanel::seismicSectionDrawNewRequested);
    return menu;
  }
  if (nodeType == QLatin1String("seismic_section_marker"))
    return buildSeismicMarkerMenu(sub, item->data(0, Qt::UserRole + 4).toString(), menuParent);
  if (nodeType == QLatin1String("seismic_section_object") && !sub.isEmpty())
    return buildSeismicSectionMenu(sub, menuParent);
  if (nodeType == QLatin1String("well_section_object") && !sub.isEmpty())
    return buildWellSectionMenu(sub, menuParent);
  if (nodeType == QLatin1String("seismic_line"))
    return buildSeismicLineMenu(item->data(0, Qt::UserRole).toString(),
                                sub.isEmpty() ? QStringLiteral("inline") : sub, menuParent);
  if (nodeType == QLatin1String("well"))
    return buildModelWellMenu(item, menuParent);
  return nullptr;
}

bool DataListPanel::tryShowSeismicSectionContextMenu(const QPoint &pos)
{
  if (!m_tree)
    return false;
  QTreeWidgetItem *item = m_tree->itemAt(pos);
  if (!item)
    return false;
  std::unique_ptr<QMenu> menu(buildContextMenuForTreeItem(item, this));
  if (!menu)
    return false;
  menu->exec(m_tree->viewport()->mapToGlobal(pos));
  return true;
}
