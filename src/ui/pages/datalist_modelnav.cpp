// 层：视图
#include "datalist.h"
#include "datalist_navspec_internal.h"
#include "../../catalog/datacatalog_api.h"
#include "../../services/previewdoc.h"
#include "../../services/areainventory.h"
#include "../../services/wellreadiness.h"
#include "../notifications/paleonotify.h"
#include <QAction>
#include <QInputDialog>
#include <QMenu>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <cmath>

void DataListPanel::setSeismicSections(
    const QVector<paleo::seismicobj::SeismicSectionObject> &sections) {
  m_seismicSections = sections;
  wireSeismicSectionTree();
  refreshAssetTree();
}

void DataListPanel::wireSeismicSectionTree() {
  if (m_seismicTreeWired || !m_tree) return;
  m_seismicTreeWired = true;
  connect(m_tree, &QTreeWidget::itemSelectionChanged, this, [this] {
    if (!m_tree) return;
    const auto sel = m_tree->selectedItems();
    if (sel.size() != 1) return;
    const QString nodeType = sel.front()->data(0, Qt::UserRole + 2).toString();
    if (nodeType == QLatin1String("seismic_section_object")) {
      const QString sectionId = sel.front()->data(0, Qt::UserRole + 3).toString();
      if (!sectionId.isEmpty()) emit seismicSectionSelected(sectionId);
    }
  });
  connect(m_tree, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item, int) {
    if (!item) return;
    const QString nodeType = item->data(0, Qt::UserRole + 2).toString();
    if (nodeType == QLatin1String("seismic_section_object")) {
      const QString sectionId = item->data(0, Qt::UserRole + 3).toString();
      if (!sectionId.isEmpty()) emit seismicSectionActivated(sectionId);
    } else if (nodeType == QLatin1String("seismic_section_create_hint")) {
      emit seismicSectionDrawNewRequested();
    }
  });
}

void DataListPanel::appendSeismicSectionsNavBranch(NavNodeSpec &seismicRoot) const {
  const_cast<DataListPanel *>(this)->wireSeismicSectionTree();
  NavNodeSpec secRoot;
  secRoot.text0 = tr("地震剖面 (%1)").arg(int(m_seismicSections.size()));
  secRoot.text1 = tr("工区一级剖面对象与标注");
  secRoot.type = QStringLiteral("category");
  secRoot.sub = QStringLiteral("seismic_section_group");
  secRoot.icon = QStringLiteral("mActionAddPolyline.svg");
  secRoot.expanded = !m_seismicSections.isEmpty();

  if (m_seismicSections.isEmpty()) {
    NavNodeSpec hint;
    hint.text0 = tr("在地图上绘制剖面新建…");
    hint.text1 = tr("双击或右键开始绘制");
    hint.type = QStringLiteral("seismic_section_create_hint");
    hint.icon = QStringLiteral("mActionAddPolyline.svg");
    secRoot.children.append(hint);
  } else {
    for (const auto &sec : m_seismicSections) {
      NavNodeSpec item;
      item.type = QStringLiteral("seismic_section_object");
      item.sub = sec.id; // 避免混入 catalog assetId（Qt::UserRole）
      item.role4 = sec.lineCode;
      item.text0 = sec.lineCode.isEmpty()
                       ? sec.name
                       : QStringLiteral("%1 (%2)").arg(sec.name, sec.lineCode);
      const QString lenTxt = sec.planar.totalLengthM > 0.0
                                 ? tr("%1 km").arg(QString::number(sec.planar.totalLengthM / 1000.0, 'f', 2))
                                 : tr("无平面线");
      const QString annTxt = tr("%1 点 · %2 带").arg(sec.markers.size()).arg(sec.zones.size());
      item.text1 = sec.planar.visibleOnMap
                       ? QStringLiteral("%1 · %2").arg(lenTxt, annTxt)
                       : tr("隐藏 · %1 · %2").arg(lenTxt, annTxt);
      item.tooltip0 =
          tr("%1\n类型：%2\n长度：%3 · 方位：%4°\n道数：%5 · 地层：%6 · 标注：%7 点 / %8 带\n来源：%9")
              .arg(item.text0,
                   paleo::seismicobj::sectionKindDisplayName(sec.profile.kind),
                   lenTxt,
                   QString::number(sec.planar.azimuthDeg, 'f', 0))
              .arg(sec.profile.traceCount)
              .arg(sec.strata.size())
              .arg(sec.markers.size())
              .arg(sec.zones.size())
              .arg(sec.profile.sourceVolumePath.isEmpty() ? tr("未绑定") : sec.profile.sourceVolumePath);
      item.icon = sec.profile.kind == paleo::seismicobj::SectionKind::WellLine
                      ? QStringLiteral("mActionAddPolyline.svg")
                      : QStringLiteral("mIconLineLayer.svg");
      secRoot.children.append(item);
    }
  }
  seismicRoot.children.append(secRoot);
}

bool DataListPanel::tryShowSeismicSectionContextMenu(const QPoint &pos) {
  if (!m_tree) return false;
  QTreeWidgetItem *item = m_tree->itemAt(pos);
  if (!item) return false;
  const QString nodeType = item->data(0, Qt::UserRole + 2).toString();
  const QString sub = item->data(0, Qt::UserRole + 3).toString();

  if (nodeType == QLatin1String("seismic_section_create_hint") ||
      (nodeType == QLatin1String("category") && sub == QLatin1String("seismic_section_group"))) {
    QMenu menu(this);
    menu.setObjectName(QStringLiteral("seismicSectionGroupContextMenu"));
    auto *drawAct = menu.addAction(tr("在地图上绘制地震剖面…"));
    connect(drawAct, &QAction::triggered, this, &DataListPanel::seismicSectionDrawNewRequested);
    menu.exec(m_tree->viewport()->mapToGlobal(pos));
    return true;
  }

  if (nodeType != QLatin1String("seismic_section_object") || sub.isEmpty()) return false;
  const paleo::seismicobj::SeismicSectionObject *secPtr = nullptr;
  for (const auto &s : m_seismicSections) {
    if (s.id == sub) {
      secPtr = &s;
      break;
    }
  }
  if (!secPtr) return false;
  const QString sectionId = secPtr->id;
  const QString currentName = secPtr->name;
  const bool currentlyVisible = secPtr->planar.visibleOnMap;

  QMenu menu(this);
  menu.setObjectName(QStringLiteral("seismicSectionContextMenu"));
  auto *openAct = menu.addAction(tr("打开剖面视图"));
  connect(openAct, &QAction::triggered, this, [this, sectionId] {
    emit seismicSectionActivated(sectionId);
  });

  QMenu *openWith = menu.addMenu(tr("打开方式"));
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

  auto *locateAct = menu.addAction(tr("在平面图定位"));
  connect(locateAct, &QAction::triggered, this, [this, sectionId] {
    emit seismicSectionLocateRequested(sectionId);
  });
  auto *visAct = menu.addAction(currentlyVisible ? tr("隐藏平面测线") : tr("显示平面测线"));
  connect(visAct, &QAction::triggered, this, [this, sectionId, currentlyVisible] {
    emit seismicSectionToggleMapVisibleRequested(sectionId, !currentlyVisible);
  });

  menu.addSeparator();
  auto *renameAct = menu.addAction(tr("重命名…"));
  connect(renameAct, &QAction::triggered, this, [this, sectionId, currentName] {
    bool ok = false;
    const QString next =
        QInputDialog::getText(this, tr("重命名地震剖面"), tr("新名称："), QLineEdit::Normal, currentName, &ok)
            .trimmed();
    if (ok && !next.isEmpty() && next != currentName) {
      emit seismicSectionRenameRequested(sectionId, next);
    }
  });
  auto *dupAct = menu.addAction(tr("复制为新剖面"));
  connect(dupAct, &QAction::triggered, this, [this, sectionId] {
    emit seismicSectionDuplicateRequested(sectionId);
  });
  auto *delAct = menu.addAction(tr("删除剖面…"));
  connect(delAct, &QAction::triggered, this, [this, sectionId, currentName] {
    if (PaleoNotify::ask(this, tr("删除地震剖面"),
                         tr("确定删除剖面「%1」及其全部标注吗？").arg(currentName))) {
      emit seismicSectionDeleteRequested(sectionId);
    }
  });

  menu.addSeparator();
  auto *drawAct = menu.addAction(tr("在地图上绘制新剖面…"));
  connect(drawAct, &QAction::triggered, this, &DataListPanel::seismicSectionDrawNewRequested);
  menu.exec(m_tree->viewport()->mapToGlobal(pos));
  return true;
}

bool DataListPanel::appendAreaModelWellSeismic(QVector<NavNodeSpec> &tops) const {
  DataCatalog *catalog = m_doc ? m_doc->catalog() : nullptr;
  if (!catalog) return false;
  const auto model = paleo::inventory::readAreaInventory(*catalog);
  if (!model || (model->wells.isEmpty() && model->volumes.isEmpty() && model->horizons.isEmpty())) return false;
  const auto &wells = model->wells;
  const auto &volumes = model->volumes;
  const auto &horizons = model->horizons;

  NavNodeSpec wellRoot;
  wellRoot.text0 = tr("测井 (%1 井)").arg(int(wells.size()));
  wellRoot.text1 = tr("双击有井道资料的井打开井道图；其余井保留时深/辅助资料");
  wellRoot.type = QStringLiteral("category");
  wellRoot.icon = QStringLiteral("mIconPointLayer.svg");
  // 数据库存与分析适用性分开：井树只显示资料是否存在。
  for (const auto &well : wells) {
    NavNodeSpec item;
    item.role4 = well.id;
    item.eid = m_doc->entityIdForModelWell(well.id);
    item.type = QStringLiteral("well");
    item.icon = QStringLiteral("mIconPointLayer.svg");
    item.text0 = well.name;
    const auto support=well.availability;
    item.tooltip0 = support.label;
    item.sub = support.tracks ? QStringLiteral("well_tracks") : QStringLiteral("well_auxiliary");
    if (std::isfinite(well.x) && std::isfinite(well.y)) {
      item.text1 = QStringLiteral("X: %1, Y: %2")
                       .arg(QString::number(well.x, 'f', 1))
                       .arg(QString::number(well.y, 'f', 1));
      item.monoDetail = true;
    } else {
      item.text1 = item.tooltip0;
    }
    paleo::WellReadiness inventory;
    inventory.hasCurves=support.curves;inventory.hasTimeDepth=support.timeDepth;
    applyWellReadinessBadge(item,inventory);
    wellRoot.children.append(item);
  }
  tops.append(wellRoot);

  NavNodeSpec seismicRoot;
  seismicRoot.text0 = tr("地震 (%1)").arg(int(volumes.size() + horizons.size() + m_seismicSections.size()));
  seismicRoot.text1 = tr("数据基座：地震体 / 层位");
  seismicRoot.type = QStringLiteral("category");
  seismicRoot.icon = QStringLiteral("mIconPolygonLayer.svg");
  for (const auto &entry : volumes) {
    NavNodeSpec item;
    item.text0 = entry.name;
    item.id = entry.asset;
    item.type = QStringLiteral("seismic_volume");
    item.icon = QStringLiteral("mIconPolygonLayer.svg");
    if (entry.hasLines) {
      item.text1 = QStringLiteral("Inline %1–%2 · Xline %3–%4 · %5%6")
                       .arg(entry.inlineMin).arg(entry.inlineMax)
                       .arg(entry.crosslineMin).arg(entry.crosslineMax)
                       .arg(entry.interval, 0, 'g', 6)
                       .arg(entry.timeUnit);
      if (!item.id.isEmpty()) {
        NavNodeSpec inl;
        inl.text0 = tr("Inline 剖面 (%1–%2)").arg(entry.inlineMin).arg(entry.inlineMax);
        inl.text1 = tr("双击预览剖面");
        inl.id = item.id; inl.type = QStringLiteral("seismic_line"); inl.sub = QStringLiteral("inline");
        inl.icon = QStringLiteral("mIconLineLayer.svg");
        NavNodeSpec xl = inl;
        xl.text0 = tr("Crossline 剖面 (%1–%2)").arg(entry.crosslineMin).arg(entry.crosslineMax);
        xl.sub = QStringLiteral("crossline");
        item.children.append(inl);
        item.children.append(xl);
        item.expanded = true;
      }
    } else {
      item.text1 = entry.fileName;
    }
    seismicRoot.children.append(item);
  }
  NavNodeSpec horizonRoot;
  const auto groupedHorizons = paleo::inventory::groupHorizonsByLevel(horizons);
  horizonRoot.text0 = tr("层位 (%1)").arg(int(horizons.size()));
  horizonRoot.text1 = tr("一级 %1 / 二级 %2")
                          .arg(int(groupedHorizons.primary.size()))
                          .arg(int(horizons.size() - groupedHorizons.primary.size()));
  horizonRoot.type = QStringLiteral("category");
  horizonRoot.icon = QStringLiteral("mActionOpenTable.svg");

  NavNodeSpec primaryGroup;
  primaryGroup.text0 = tr("一级层位 (%1)").arg(int(groupedHorizons.primary.size()));
  primaryGroup.text1 = tr("区域主层序界面");
  primaryGroup.type = QStringLiteral("category");
  primaryGroup.sub = QStringLiteral("horizons_primary");
  primaryGroup.icon = QStringLiteral("mActionOpenTable.svg");
  primaryGroup.expanded = !groupedHorizons.primary.isEmpty();
  for (const auto &entry : groupedHorizons.primary) {
    NavNodeSpec item;
    item.text0 = entry.name;
    item.text1 = tr("%1 点").arg(entry.pointCount);
    item.id = entry.asset;
    item.type = QStringLiteral("horizon");
    item.icon = QStringLiteral("mActionOpenTable.svg");
    primaryGroup.children.append(item);
  }
  if (!primaryGroup.children.isEmpty())
    horizonRoot.children.append(primaryGroup);

  const int secondaryTotal = int(horizons.size() - groupedHorizons.primary.size());
  if (secondaryTotal > 0) {
    NavNodeSpec secondaryRoot;
    secondaryRoot.text0 = tr("二级层位 (%1)").arg(secondaryTotal);
    secondaryRoot.text1 = tr("按一级层段分组（如 horizon_charisma）");
    secondaryRoot.type = QStringLiteral("category");
    secondaryRoot.sub = QStringLiteral("horizons_secondary");
    secondaryRoot.icon = QStringLiteral("mActionFolder.svg");
    secondaryRoot.expanded = false;
    const auto makeSecondaryLeaf = [](const paleo::inventory::Horizon &entry) {
      NavNodeSpec item;
      item.text0 = entry.displayName();
      item.text1 = entry.twtOrder >= 0
                       ? tr("序 %1 · #%2 · %3 点").arg(entry.twtOrder + 1).arg(entry.sourceIndex).arg(entry.pointCount)
                       : (entry.sourceIndex > 0
                              ? tr("#%1 · %2 点").arg(entry.sourceIndex).arg(entry.pointCount)
                              : tr("%1 点").arg(entry.pointCount));
      item.tooltip0 = tr("%1\n所属层段：%2\n来源尾号：%3\n点数：%4")
                          .arg(entry.name,
                               entry.parentInterval.isEmpty() ? tr("未匹配") : entry.parentInterval)
                          .arg(entry.sourceIndex)
                          .arg(entry.pointCount);
      item.id = entry.asset;
      item.type = QStringLiteral("horizon");
      item.icon = QStringLiteral("mIconLineLayer.svg");
      return item;
    };
    for (const auto &group : groupedHorizons.secondaryGroups) {
      NavNodeSpec grpNode;
      grpNode.text0 = tr("%1 (%2)").arg(group.parentInterval).arg(int(group.horizons.size()));
      grpNode.text1 = tr("二级解释层位");
      grpNode.type = QStringLiteral("category");
      grpNode.sub = QStringLiteral("horizons_secondary:") + group.parentInterval;
      grpNode.icon = QStringLiteral("mActionFolder.svg");
      for (const auto &entry : group.horizons)
        grpNode.children.append(makeSecondaryLeaf(entry));
      secondaryRoot.children.append(grpNode);
    }
    if (!groupedHorizons.unresolvedSecondary.isEmpty()) {
      NavNodeSpec unk;
      unk.text0 = tr("未匹配父层段 (%1)").arg(int(groupedHorizons.unresolvedSecondary.size()));
      unk.text1 = tr("需核对一级界面命名");
      unk.type = QStringLiteral("category");
      unk.sub = QStringLiteral("horizons_secondary_unresolved");
      unk.icon = QStringLiteral("mActionFolder.svg");
      for (const auto &entry : groupedHorizons.unresolvedSecondary)
        unk.children.append(makeSecondaryLeaf(entry));
      secondaryRoot.children.append(unk);
    }
    horizonRoot.children.append(secondaryRoot);
  }
  seismicRoot.children.append(horizonRoot);
  appendSeismicSectionsNavBranch(seismicRoot);
  tops.append(seismicRoot);
  return true;
}
