// 层：视图
#include "datalist.h"
#include "../paleoprompt.h"
#include "datalist_navspec_internal.h"
#include "../../catalog/datacatalog_api.h"
#include "../../services/previewdoc.h"
#include "../../services/areainventory.h"
#include "../../services/wellreadiness.h"
#include "../notifications/paleonotify.h"
#include <QAction>
#include <QLineEdit>
#include <QMenu>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <cmath>


namespace {
QString markerNavDetailText(const paleo::seismicobj::SectionPointMarker &mk)
{
  QStringList parts;
  parts << QStringLiteral("%1%").arg(QString::number(mk.traceFrac * 100.0, 'f', 1));
  if (std::isfinite(mk.twtMs))
    parts << QStringLiteral("%1 ms").arg(QString::number(mk.twtMs, 'f', 0));
  if (std::isfinite(mk.mapX) && std::isfinite(mk.mapY))
    parts << QStringLiteral("(%1, %2)").arg(QString::number(mk.mapX, 'f', 0), QString::number(mk.mapY, 'f', 0));
  QString stratTxt;
  if (mk.strat.mode != paleo::seismicobj::StratBindingMode::Unbound) {
    if (!mk.stratumName.isEmpty()) stratTxt = mk.stratumName;
    else if (!mk.strat.topHorizonName.isEmpty() || !mk.strat.bottomHorizonName.isEmpty())
      stratTxt = QStringLiteral("%1–%2").arg(mk.strat.topHorizonName, mk.strat.bottomHorizonName);
    else if (!mk.strat.unitId.isEmpty()) stratTxt = mk.strat.unitId;
    if (mk.strat.stale)
      stratTxt = stratTxt.isEmpty() ? QObject::tr("待复核") : (stratTxt + QObject::tr(" · 待复核"));
  } else if (!mk.stratumName.isEmpty()) {
    stratTxt = mk.stratumName;
  } else {
    stratTxt = QObject::tr("未绑定");
  }
  parts << stratTxt;
  if (!mk.visible) parts << QObject::tr("隐藏");
  return parts.join(QStringLiteral(" · "));
}
} // namespace

void DataListPanel::setSeismicSections(
    const QVector<paleo::seismicobj::SeismicSectionObject> &sections) {
  m_seismicSections = sections;
  wireSeismicSectionTree();
  refreshAssetTree();
}

void DataListPanel::setWellSections(const QVector<WellSectionNavEntry> &sections) {
  m_wellSections = sections;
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
    } else if (nodeType == QLatin1String("well_section_object")) {
      const QString sectionId = sel.front()->data(0, Qt::UserRole + 3).toString();
      if (!sectionId.isEmpty()) emit wellSectionSelected(sectionId);
    } else if (nodeType == QLatin1String("seismic_section_marker")) {
      const QString sectionId = sel.front()->data(0, Qt::UserRole + 3).toString();
      const QString markerId = sel.front()->data(0, Qt::UserRole + 4).toString();
      if (!sectionId.isEmpty() && !markerId.isEmpty())
        emit seismicSectionMarkerSelected(sectionId, markerId);
    }
  });
  connect(m_tree, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item, int) {
    if (!item) return;
    const QString nodeType = item->data(0, Qt::UserRole + 2).toString();
    if (nodeType == QLatin1String("seismic_section_object")) {
      const QString sectionId = item->data(0, Qt::UserRole + 3).toString();
      if (!sectionId.isEmpty()) emit seismicSectionActivated(sectionId);
    } else if (nodeType == QLatin1String("well_section_object")) {
      const QString sectionId = item->data(0, Qt::UserRole + 3).toString();
      if (!sectionId.isEmpty()) emit wellSectionActivated(sectionId);
    } else if (nodeType == QLatin1String("seismic_section_marker")) {
      const QString sectionId = item->data(0, Qt::UserRole + 3).toString();
      const QString markerId = item->data(0, Qt::UserRole + 4).toString();
      if (!sectionId.isEmpty() && !markerId.isEmpty())
        emit seismicSectionMarkerActivated(sectionId, markerId);
    } else if (nodeType == QLatin1String("seismic_section_create_hint")) {
      emit seismicSectionDrawNewRequested();
    }
  });
  connect(m_tree, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *item, int column) {
    if (!item || column != 1) return;
    const QString nodeType = item->data(0, Qt::UserRole + 2).toString();
    const QString sectionId = item->data(0, Qt::UserRole + 3).toString();
    if (sectionId.isEmpty()) return;
    if (nodeType == QLatin1String("seismic_section_object")) {
      emit seismicSectionToggleMapVisibleRequested(sectionId, item->checkState(1) == Qt::Checked);
    } else if (nodeType == QLatin1String("well_section_object")) {
      emit wellSectionToggleMapVisibleRequested(sectionId, item->checkState(1) == Qt::Checked);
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
      if (sec.planar.isValid()) {
        item.checkable1 = true;
        item.checked1 = sec.planar.visibleOnMap;
        item.tooltip1 = tr("勾选以在平面图显示或隐藏该剖面轨迹（无需打开纵向视图）");
      }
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
      if (!sec.markers.isEmpty()) {
        NavNodeSpec mkGroup;
        mkGroup.text0 = tr("点位标注 (%1)").arg(sec.markers.size());
        mkGroup.text1 = tr("剖面特殊点位");
        mkGroup.type = QStringLiteral("category");
        mkGroup.sub = QStringLiteral("seismic_section_marker_group:%1").arg(sec.id);
        mkGroup.icon = QStringLiteral("mIconPointLayer.svg");
        mkGroup.expanded = true;
        for (const auto &mk : sec.markers) {
          NavNodeSpec leaf;
          leaf.type = QStringLiteral("seismic_section_marker");
          leaf.sub = sec.id;
          leaf.role4 = mk.id;
          leaf.text0 = mk.name.isEmpty() ? mk.id : mk.name;
          leaf.text1 = markerNavDetailText(mk);
          leaf.tooltip0 =
              tr("%1\n类别：%2\n剖面位置：%3\nTWT：%4 ms\n平面：(%5, %6)\n地层：%7")
                  .arg(leaf.text0, mk.category, QString::number(mk.traceFrac, 'f', 4))
                  .arg(std::isfinite(mk.twtMs) ? QString::number(mk.twtMs, 'f', 1) : tr("未知"))
                  .arg(std::isfinite(mk.mapX) ? QString::number(mk.mapX, 'f', 1) : tr("未知"),
                       std::isfinite(mk.mapY) ? QString::number(mk.mapY, 'f', 1) : tr("未知"),
                       leaf.text1);
          leaf.icon = QStringLiteral("mIconPointLayer.svg");
          if (mk.strat.stale) leaf.status1 = 2;
          if (!mk.visible) leaf.warning = true;
          mkGroup.children.append(leaf);
        }
        item.children.append(mkGroup);
      }
      secRoot.children.append(item);
    }
  }
  seismicRoot.children.append(secRoot);
}

void DataListPanel::appendWellSectionsNavBranch(NavNodeSpec &wellRoot) const {
  const_cast<DataListPanel *>(this)->wireSeismicSectionTree();
  if (m_wellSections.isEmpty()) return;
  NavNodeSpec secRoot;
  secRoot.text0 = tr("连井剖面 (%1)").arg(int(m_wellSections.size()));
  secRoot.text1 = tr("工区连井剖面与平面轨迹");
  secRoot.type = QStringLiteral("category");
  secRoot.sub = QStringLiteral("well_section_group");
  secRoot.icon = QStringLiteral("mActionJoinLines.svg");
  secRoot.expanded = true;
  for (const auto &sec : m_wellSections) {
    if (sec.sectionId.trimmed().isEmpty()) continue;
    NavNodeSpec item;
    item.type = QStringLiteral("well_section_object");
    item.sub = sec.sectionId;
    item.text0 = sec.displayName.trimmed().isEmpty() ? sec.sectionId : sec.displayName;
    const QString countTxt = tr("%1 井").arg(int(sec.wellIds.size()));
    item.text1 = sec.visibleOnMap ? countTxt : tr("隐藏 · %1").arg(countTxt);
    if (sec.hasPlanarCoords) {
      item.checkable1 = true;
      item.checked1 = sec.visibleOnMap;
      item.tooltip1 = tr("勾选以在平面图显示或隐藏该连井剖面轨迹（无需打开纵向视图）");
    }
    const QString wellOrder = sec.wellNames.isEmpty()
                                  ? sec.wellIds.join(QStringLiteral(" → "))
                                  : sec.wellNames.join(QStringLiteral(" → "));
    item.tooltip0 = tr("%1\n节 ID：%2\n井序：%3").arg(item.text0, sec.sectionId, wellOrder);
    item.icon = QStringLiteral("mActionJoinLines.svg");
    secRoot.children.append(item);
  }
  if (!secRoot.children.isEmpty())
    wellRoot.children.append(secRoot);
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

  if (nodeType == QLatin1String("seismic_section_marker")) {
    const QString &sectionId = sub;
    const QString markerId = item->data(0, Qt::UserRole + 4).toString();
    if (sectionId.isEmpty() || markerId.isEmpty()) return false;
    const paleo::seismicobj::SectionPointMarker *mkPtr = nullptr;
    for (const auto &s : m_seismicSections) {
      if (s.id != sectionId) continue;
      mkPtr = s.findMarker(markerId);
      break;
    }
    if (!mkPtr) return false;
    QMenu menu(this);
    menu.setObjectName(QStringLiteral("seismicSectionMarkerContextMenu"));
    auto *locateAct = menu.addAction(tr("定位到点位"));
    connect(locateAct, &QAction::triggered, this, [this, sectionId, markerId] {
      emit seismicSectionMarkerLocateRequested(sectionId, markerId);
    });
    auto *renameAct = menu.addAction(tr("重命名…"));
    connect(renameAct, &QAction::triggered, this, [this, sectionId, markerId, name = mkPtr->name] {
      PaleoPrompt::TextOptions opt;
      opt.text = name;
      opt.acceptText = tr("重命名");
      const auto entered = PaleoPrompt::getText(this, tr("重命名点位"), tr("名称"), opt);
      if (entered && !entered->trimmed().isEmpty())
        emit seismicSectionMarkerRenameRequested(sectionId, markerId, entered->trimmed());
    });
    auto *editAct = menu.addAction(tr("编辑属性…"));
    connect(editAct, &QAction::triggered, this, [this, sectionId, markerId] {
      emit seismicSectionMarkerEditRequested(sectionId, markerId);
    });
    const bool visible = mkPtr->visible;
    auto *visAct = menu.addAction(visible ? tr("在平面图隐藏") : tr("在平面图显示"));
    connect(visAct, &QAction::triggered, this, [this, sectionId, markerId, visible] {
      emit seismicSectionMarkerToggleVisibleRequested(sectionId, markerId, !visible);
    });
    auto *reinferAct = menu.addAction(tr("重新推断地层位置"));
    connect(reinferAct, &QAction::triggered, this, [this, sectionId, markerId] {
      emit seismicSectionMarkerReinferStratRequested(sectionId, markerId);
    });
    auto *evAct = menu.addAction(tr("记为解释证据"));
    connect(evAct, &QAction::triggered, this, [this, sectionId, markerId] {
      emit seismicSectionMarkerLinkEvidenceRequested(sectionId, markerId);
    });
    menu.addSeparator();
    auto *delAct = menu.addAction(tr("删除点位"));
    connect(delAct, &QAction::triggered, this, [this, sectionId, markerId] {
      emit seismicSectionMarkerDeleteRequested(sectionId, markerId);
    });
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
    PaleoPrompt::TextOptions opt;
    opt.text = currentName;
    opt.acceptText = tr("重命名");
    const auto entered = PaleoPrompt::getText(this, tr("重命名地震剖面"), tr("新名称："), opt);
    const QString next = entered ? entered->trimmed() : QString();
    if (entered && !next.isEmpty() && next != currentName) {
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
  appendWellSectionsNavBranch(wellRoot);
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
