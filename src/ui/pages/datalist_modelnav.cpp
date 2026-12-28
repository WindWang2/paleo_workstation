// 层：视图
#include "datalist.h"
#include "datalist_navspec_internal.h"
#include "dataopswidgets.h"
#include "../../catalog/datacatalog_api.h"
#include "../../services/previewdoc.h"
#include "../../services/areainventory.h"
#include "../../services/wellreadiness.h"
#include "../notifications/paleonotify.h"
#include <QAction>
#include <QActionGroup>
#include <QButtonGroup>
#include <QComboBox>
#include <QEvent>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHelpEvent>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QSettings>
#include <QSignalBlocker>
#include <QToolButton>
#include <QToolTip>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>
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
    } else if (nodeType == QLatin1String("seismic_section_marker")) {
      const QString markerId = item->data(0, Qt::UserRole + 4).toString();
      if (!markerId.isEmpty())
        emit seismicSectionMarkerToggleVisibleRequested(sectionId, markerId,
                                                        item->checkState(1) == Qt::Checked);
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

  const auto makeMarkerLeaf = [this](const paleo::seismicobj::SeismicSectionObject &sec,
                                     const paleo::seismicobj::SectionPointMarker &mk,
                                     bool includeSectionTag) {
    NavNodeSpec leaf;
    leaf.type = QStringLiteral("seismic_section_marker");
    leaf.sub = sec.id;
    leaf.role4 = mk.id;
    leaf.text0 = mk.name.isEmpty() ? mk.id : mk.name;
    const QString detail = markerNavDetailText(mk);
    if (includeSectionTag) {
      const QString secTag = sec.lineCode.isEmpty() ? sec.name : sec.lineCode;
      leaf.text1 = secTag.isEmpty() ? detail : QStringLiteral("%1 · %2").arg(secTag, detail);
    } else {
      leaf.text1 = detail;
    }
    leaf.checkable1 = true;
    leaf.checked1 = mk.visible;
    leaf.tooltip1 = tr("勾选以在平面图显示或隐藏该剖面标注点");
    leaf.tooltip0 =
        tr("%1\n所属剖面：%2\n类别：%3\n剖面位置：%4\nTWT：%5 ms\n平面：(%6, %7)\n地层：%8")
            .arg(leaf.text0,
                 sec.lineCode.isEmpty() ? sec.name : QStringLiteral("%1 (%2)").arg(sec.name, sec.lineCode),
                 mk.category, QString::number(mk.traceFrac, 'f', 4))
            .arg(std::isfinite(mk.twtMs) ? QString::number(mk.twtMs, 'f', 1) : tr("未知"))
            .arg(std::isfinite(mk.mapX) ? QString::number(mk.mapX, 'f', 1) : tr("未知"),
                 std::isfinite(mk.mapY) ? QString::number(mk.mapY, 'f', 1) : tr("未知"),
                 detail);
    leaf.icon = QStringLiteral("mIconPointLayer.svg");
    if (mk.strat.stale) leaf.status1 = 2;
    if (!mk.visible) leaf.warning = true;
    return leaf;
  };

  QVector<NavNodeSpec> allMarkerLeaves;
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
          mkGroup.children.append(makeMarkerLeaf(sec, mk, false));
          allMarkerLeaves.append(makeMarkerLeaf(sec, mk, true));
        }
        item.children.append(mkGroup);
      }
      secRoot.children.append(item);
    }
  }
  seismicRoot.children.append(secRoot);

  if (!allMarkerLeaves.isEmpty()) {
    NavNodeSpec mkRoot;
    mkRoot.text0 = tr("剖面标注点 (%1)").arg(int(allMarkerLeaves.size()));
    mkRoot.text1 = tr("工区剖面点位数据对象");
    mkRoot.type = QStringLiteral("category");
    mkRoot.sub = QStringLiteral("seismic_section_markers_root");
    mkRoot.icon = QStringLiteral("mIconPointLayer.svg");
    mkRoot.expanded = true;
    mkRoot.children = std::move(allMarkerLeaves);
    seismicRoot.children.append(mkRoot);
  }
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
    const QString sectionId = sub;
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
      bool ok = false;
      const QString next = QInputDialog::getText(this, tr("重命名点位"), tr("名称"), QLineEdit::Normal, name, &ok).trimmed();
      if (ok && !next.isEmpty()) emit seismicSectionMarkerRenameRequested(sectionId, markerId, next);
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
  const int secondaryTotal = int(horizons.size() - groupedHorizons.primary.size());
  horizonRoot.text0 = tr("层位 (%1)").arg(int(horizons.size()));
  horizonRoot.text1 = tr("一级 %1 / 二级 %2").arg(int(groupedHorizons.primary.size())).arg(secondaryTotal);
  horizonRoot.type = QStringLiteral("category");
  horizonRoot.icon = QStringLiteral("mActionOpenTable.svg");
  horizonRoot.expanded = !groupedHorizons.primary.isEmpty();

  const auto makeSecondaryLeaf = [](const paleo::inventory::Horizon &entry) {
    NavNodeSpec item;
    item.text0 = entry.displayName();
    item.text1 = entry.twtOrder >= 0
                     ? tr("序 %1 · #%2 · %3 点").arg(entry.twtOrder + 1).arg(entry.sourceIndex).arg(entry.pointCount)
                     : (entry.sourceIndex > 0 ? tr("#%1 · %2 点").arg(entry.sourceIndex).arg(entry.pointCount)
                                              : tr("%1 点").arg(entry.pointCount));
    item.tooltip0 = tr("%1\n所属层段：%2\n来源尾号：%3\n点数：%4")
                        .arg(entry.name, entry.parentInterval.isEmpty() ? tr("未匹配") : entry.parentInterval)
                        .arg(entry.sourceIndex).arg(entry.pointCount);
    item.id = entry.asset; item.type = QStringLiteral("horizon"); item.icon = QStringLiteral("mIconLineLayer.svg");
    return item;
  };
  QHash<QString, QVector<int>> groupsByTop;
  for (int gi = 0; gi < groupedHorizons.secondaryGroups.size(); ++gi) {
    const QString key = groupedHorizons.secondaryGroups.at(gi).parentInterval;
    const int sep = key.indexOf(QChar(0x2013));
    const QString top = (sep >= 0 ? key.left(sep) : key.section(QLatin1Char('-'), 0, 0)).trimmed().toLower();
    if (!top.isEmpty()) groupsByTop[top].append(gi);
  }
  QSet<int> consumedGroups;
  for (const auto &entry : groupedHorizons.primary) {
    NavNodeSpec item;
    item.text0 = entry.name; item.id = entry.asset;
    item.type = QStringLiteral("horizon"); item.icon = QStringLiteral("mActionOpenTable.svg");
    const auto gIdxs = groupsByTop.value(entry.name.trimmed().toLower());
    if (gIdxs.isEmpty()) {
      item.text1 = tr("一级 · %1 点").arg(entry.pointCount);
    } else if (gIdxs.size() == 1) {
      const auto &g = groupedHorizons.secondaryGroups.at(gIdxs.front());
      consumedGroups.insert(gIdxs.front());
      item.text1 = tr("%1 (%2 二级)").arg(g.parentInterval).arg(int(g.horizons.size()));
      item.tooltip0 = tr("%1（一级层位）\n点数：%2\n下伏二级层位：%3（%4 个）")
                          .arg(entry.name).arg(entry.pointCount).arg(g.parentInterval).arg(int(g.horizons.size()));
      for (const auto &sec : g.horizons) item.children.append(makeSecondaryLeaf(sec));
    } else {
      int total = 0;
      for (int gi : gIdxs) {
        const auto &g = groupedHorizons.secondaryGroups.at(gi);
        consumedGroups.insert(gi); total += int(g.horizons.size());
        NavNodeSpec gn;
        gn.text0 = tr("%1 (%2)").arg(g.parentInterval).arg(int(g.horizons.size()));
        gn.text1 = tr("二级解释层位"); gn.type = QStringLiteral("category");
        gn.sub = QStringLiteral("horizons_secondary:") + g.parentInterval;
        gn.icon = QStringLiteral("mActionFolder.svg");
        for (const auto &sec : g.horizons) gn.children.append(makeSecondaryLeaf(sec));
        item.children.append(gn);
      }
      item.text1 = tr("一级 · %1 二级").arg(total);
    }
    horizonRoot.children.append(item);
  }
  QVector<NavNodeSpec> leftovers;
  for (int gi = 0; gi < groupedHorizons.secondaryGroups.size(); ++gi)
    if (!consumedGroups.contains(gi))
      for (const auto &sec : groupedHorizons.secondaryGroups.at(gi).horizons)
        leftovers.append(makeSecondaryLeaf(sec));
  for (const auto &entry : groupedHorizons.unresolvedSecondary) leftovers.append(makeSecondaryLeaf(entry));
  if (!leftovers.isEmpty()) {
    NavNodeSpec unk;
    unk.text0 = tr("未匹配一级层段 (%1)").arg(int(leftovers.size()));
    unk.text1 = tr("需核对一级界面命名"); unk.type = QStringLiteral("category");
    unk.sub = QStringLiteral("horizons_secondary_unresolved"); unk.icon = QStringLiteral("mActionFolder.svg");
    unk.children = leftovers; horizonRoot.children.append(unk);
  }
  seismicRoot.children.append(horizonRoot);
  appendSeismicSectionsNavBranch(seismicRoot);
  tops.append(seismicRoot);
  return true;
}

namespace {
class DataTreeHoverTooltipFilter final : public QObject {
public:
  explicit DataTreeHoverTooltipFilter(QTreeWidget *tree) : QObject(tree), m_tree(tree) {}

protected:
  bool eventFilter(QObject *watched, QEvent *ev) override {
    if (!m_tree || watched != m_tree->viewport() || ev->type() != QEvent::ToolTip)
      return false;
    auto *he = static_cast<QHelpEvent *>(ev);
    QTreeWidgetItem *item = m_tree->itemAt(he->pos());
    if (!item) return false;
    const int col = m_tree->columnAt(he->pos().x());
    if (col >= 0 && !item->toolTip(col).isEmpty()) return false;
    const QString t0 = item->text(0);
    const QString t1 = item->text(1);
    const QString tip = t1.isEmpty() ? t0 : (t0 + QLatin1Char('\n') + t1);
    if (!tip.isEmpty()) {
      QToolTip::showText(he->globalPos(), tip, m_tree);
      return true;
    }
    return false;
  }

private:
  QTreeWidget *m_tree = nullptr;
};
} // namespace

void DataListPanel::updateDataTreeColumns(int viewportWidth) {
  if (!m_tree || viewportWidth <= 40 || m_treeSizingGuard) return;
  QScopedValueRollback<bool> guard(m_treeSizingGuard, true);
  if (m_treeDetailMode == 2) {
    m_tree->setColumnHidden(1, true);
    m_tree->setColumnWidth(0, viewportWidth);
    return;
  }
  m_tree->setColumnHidden(1, false);
  if (m_treeDetailMode == 1) {
    const int col1W = 28;
    m_tree->setColumnWidth(1, col1W);
    m_tree->setColumnWidth(0, qMax(100, viewportWidth - col1W));
    return;
  }
  int col0W = 0;
  if (m_treeUserResized) {
    col0W = qMax(80, int(std::lround(viewportWidth * m_treeCol0Ratio)));
  } else {
    col0W = qMax(155, viewportWidth * 68 / 100);
    if (col0W > viewportWidth - 48) col0W = qMax(80, viewportWidth - 48);
  }
  const int col1W = qMax(48, viewportWidth - col0W);
  if (m_tree->columnWidth(0) != col0W) m_tree->setColumnWidth(0, col0W);
  if (m_tree->columnWidth(1) != col1W) m_tree->setColumnWidth(1, col1W);
}

void DataListPanel::applyDataTreeIndentation(int px, bool persist) {
  m_treeIndentPx = qBound(6, px, 20);
  if (m_tree) m_tree->setIndentation(m_treeIndentPx);
  if (auto *cb = findChild<QComboBox *>(QStringLiteral("dataTreeIndentCombo"))) {
    const QSignalBlocker block(cb);
    const int idx = cb->findData(m_treeIndentPx);
    if (idx >= 0) cb->setCurrentIndex(idx);
  }
  if (persist) {
    QSettings s(QStringLiteral("paleo"), QStringLiteral("paleo"));
    s.setValue(QStringLiteral("dataops/treeIndentPx"), m_treeIndentPx);
  }
}

void DataListPanel::applyDataTreeDetailMode(int mode, bool persist) {
  m_treeDetailMode = qBound(0, mode, 2);
  if (auto *cb = findChild<QComboBox *>(QStringLiteral("dataTreeColumnModeCombo"))) {
    const QSignalBlocker block(cb);
    const int idx = cb->findData(m_treeDetailMode);
    if (idx >= 0) cb->setCurrentIndex(idx);
  }
  if (m_tree && m_tree->viewport())
    updateDataTreeColumns(m_tree->viewport()->width());
  if (persist) {
    QSettings s(QStringLiteral("paleo"), QStringLiteral("paleo"));
    s.setValue(QStringLiteral("dataops/treeDetailMode"), m_treeDetailMode);
  }
}

void DataListPanel::resetDataTreeColumns() {
  m_treeUserResized = false;
  m_treeCol0Ratio = 0.68;
  QSettings s(QStringLiteral("paleo"), QStringLiteral("paleo"));
  s.remove(QStringLiteral("dataops/treeUserResized"));
  s.remove(QStringLiteral("dataops/treeCol0Ratio"));
  if (m_tree && m_tree->viewport())
    updateDataTreeColumns(m_tree->viewport()->width());
}

void DataListPanel::setupDataTreeLayoutControls(QWidget *advancedPanel) {
  if (!m_tree) return;
  QSettings s(QStringLiteral("paleo"), QStringLiteral("paleo"));
  m_treeIndentPx = qBound(6, s.value(QStringLiteral("dataops/treeIndentPx"), 10).toInt(), 20);
  m_treeDetailMode = qBound(0, s.value(QStringLiteral("dataops/treeDetailMode"), 0).toInt(), 2);
  m_treeUserResized = s.value(QStringLiteral("dataops/treeUserResized"), false).toBool();
  m_treeCol0Ratio = qBound(0.35, s.value(QStringLiteral("dataops/treeCol0Ratio"), 0.68).toDouble(), 1.5);

  m_tree->setIndentation(m_treeIndentPx);
  if (m_tree->viewport())
    m_tree->viewport()->installEventFilter(new DataTreeHoverTooltipFilter(m_tree));

  auto *hdr = m_tree->header();
  hdr->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(hdr, &QHeaderView::sectionResized, this, [this](int logicalIndex, int, int newSize) {
    if (m_treeSizingGuard || m_treeDetailMode != 0 || logicalIndex != 0 || !m_tree || !m_tree->viewport())
      return;
    const int vw = m_tree->viewport()->width();
    if (vw <= 60 || newSize <= 20) return;
    m_treeUserResized = true;
    m_treeCol0Ratio = qBound(0.35, double(newSize) / vw, 1.5);
    QSettings cfg(QStringLiteral("paleo"), QStringLiteral("paleo"));
    cfg.setValue(QStringLiteral("dataops/treeUserResized"), true);
    cfg.setValue(QStringLiteral("dataops/treeCol0Ratio"), m_treeCol0Ratio);
  });
  connect(hdr, &QHeaderView::customContextMenuRequested, this, [this, hdr](const QPoint &pos) {
    QMenu menu(hdr);
    auto *indMenu = menu.addMenu(tr("缩进"));
    auto *indGrp = new QActionGroup(indMenu);
    for (const auto &opt : QVector<QPair<QString, int>>{
             {tr("紧凑 (8 px)"), 8}, {tr("标准 (10 px)"), 10}, {tr("宽松 (16 px)"), 16}}) {
      QAction *a = indMenu->addAction(opt.first);
      a->setCheckable(true);
      a->setChecked(m_treeIndentPx == opt.second);
      indGrp->addAction(a);
      connect(a, &QAction::triggered, this, [this, px = opt.second] { applyDataTreeIndentation(px); });
    }
    auto *modeMenu = menu.addMenu(tr("右侧列"));
    auto *modeGrp = new QActionGroup(modeMenu);
    for (const auto &opt : QVector<QPair<QString, int>>{
             {tr("双列（名称 + 摘要）"), 0}, {tr("仅显隐勾选（名称加宽）"), 1}, {tr("仅名称单列"), 2}}) {
      QAction *a = modeMenu->addAction(opt.first);
      a->setCheckable(true);
      a->setChecked(m_treeDetailMode == opt.second);
      modeGrp->addAction(a);
      connect(a, &QAction::triggered, this, [this, m = opt.second] { applyDataTreeDetailMode(m); });
    }
    menu.addSeparator();
    QAction *fitAct = menu.addAction(tr("自适应列宽"));
    connect(fitAct, &QAction::triggered, this, [this] {
      if (m_tree) {
        m_treeUserResized = true;
        m_tree->resizeColumnToContents(0);
      }
    });
    QAction *resetAct = menu.addAction(tr("恢复默认列宽"));
    connect(resetAct, &QAction::triggered, this, [this] { resetDataTreeColumns(); });
    menu.exec(hdr->mapToGlobal(pos));
  });

  if (advancedPanel && !advancedPanel->findChild<QWidget *>(QStringLiteral("dataTreeLayoutRow"))) {
    if (auto *advLay = qobject_cast<QVBoxLayout *>(advancedPanel->layout())) {
      auto *row = new QWidget(advancedPanel);
      row->setObjectName(QStringLiteral("dataTreeLayoutRow"));
      auto *hl = new QHBoxLayout(row);
      hl->setContentsMargins(0, 0, 0, 0);
      hl->setSpacing(PaleoTheme::tokens().spacingXs);
      auto *lbl = new QLabel(tr("缩进"), row);
      lbl->setFont(PaleoTheme::bodyFont(PaleoTheme::tokens().labelPt));
      hl->addWidget(lbl);
      auto *indCombo = new QComboBox(row);
      indCombo->setObjectName(QStringLiteral("dataTreeIndentCombo"));
      indCombo->addItem(tr("8px"), 8);
      indCombo->addItem(tr("10px"), 10);
      indCombo->addItem(tr("16px"), 16);
      indCombo->setCurrentIndex(qMax(0, indCombo->findData(m_treeIndentPx)));
      indCombo->setToolTip(tr("调整树节点缩进（8px 紧凑 / 10px 标准 / 16px 宽松）"));
      connect(indCombo, &QComboBox::currentIndexChanged, this, [this, indCombo](int) {
        applyDataTreeIndentation(indCombo->currentData().toInt());
      });
      hl->addWidget(indCombo);
      auto *modeCombo = new QComboBox(row);
      modeCombo->setObjectName(QStringLiteral("dataTreeColumnModeCombo"));
      modeCombo->addItem(tr("双列"), 0);
      modeCombo->addItem(tr("仅勾选"), 1);
      modeCombo->addItem(tr("单列"), 2);
      modeCombo->setCurrentIndex(qMax(0, modeCombo->findData(m_treeDetailMode)));
      modeCombo->setToolTip(tr("切换右侧列显示模式"));
      connect(modeCombo, &QComboBox::currentIndexChanged, this, [this, modeCombo](int) {
        applyDataTreeDetailMode(modeCombo->currentData().toInt());
      });
      hl->addWidget(modeCombo);
      auto *resetBtn = new QToolButton(row);
      resetBtn->setObjectName(QStringLiteral("dataTreeResetColsButton"));
      resetBtn->setText(tr("重置"));
      resetBtn->setToolTip(tr("恢复默认列宽比例"));
      resetBtn->setAutoRaise(true);
      connect(resetBtn, &QToolButton::clicked, this, [this] { resetDataTreeColumns(); });
      hl->addWidget(resetBtn);
      hl->addStretch(1);
      advLay->addWidget(row);
    }
  }
  if (m_tree->viewport())
    updateDataTreeColumns(m_tree->viewport()->width());
}

namespace {
void styleDrawerChrome(QFrame *card, QWidget *tabBar) {
  PaleoTheme::applyThemedStyleSheet(card, [] {
    const auto &t = PaleoTheme::tokens();
    return PaleoTheme::metricStyleSheet(QStringLiteral(
               "QFrame#dataOptionsCard { background: %1; border: 1px solid %2; border-radius: {rounded.md}px; }"))
        .arg(t.surface.name().toUpper(), t.border.name().toUpper());
  });
  PaleoTheme::applyThemedStyleSheet(tabBar, [] {
    const auto &t = PaleoTheme::tokens();
    return PaleoTheme::metricStyleSheet(QStringLiteral(
               "QWidget#dataOptionsTabBar { background: %1; border-radius: {rounded.sm}px; }"
               "QWidget#dataOptionsTabBar QPushButton { background: transparent; color: %2;"
               " border: 1px solid transparent; border-radius: {rounded.sm}px;"
               " font-size: {typography.label}pt; padding: {spacing.xs}px 0; min-height: 0; }"
               "QWidget#dataOptionsTabBar QPushButton:hover { background: %3; color: %4; }"
               "QWidget#dataOptionsTabBar QPushButton:checked { background: %5; color: %4; border: 1px solid %6; font-weight: 600; }"))
        .arg(t.surfaceAlt.name().toUpper(), t.textMuted.name().toUpper(), t.surfaceAltRaised.name().toUpper(),
             t.text.name().toUpper(), t.surface.name().toUpper(), t.border.name().toUpper());
  });
}

void styleDrawerActionButton(QAbstractButton *btn) {
  if (!btn) return;
  PaleoTheme::applyThemedStyleSheet(btn, [] {
    const auto &t = PaleoTheme::tokens();
    return PaleoTheme::metricStyleSheet(QStringLiteral(
               "QAbstractButton { background: %1; color: %2; border: 1px solid %3;"
               " border-radius: {rounded.sm}px; font-size: {typography.label}pt; padding: {spacing.xs}px {spacing.xs}px; min-height: 0; }"
               "QAbstractButton:hover { background: %4; border-color: %3; }"
               "QAbstractButton:disabled { color: %5; background: %6; }"))
        .arg(t.surface.name().toUpper(), t.text.name().toUpper(), t.border.name().toUpper(),
             t.surfaceAltRaised.name().toUpper(), t.textMuted.name().toUpper(), t.surfaceAlt.name().toUpper());
  });
}

void styleViewModePill(QToolButton *btn) {
  if (!btn) return;
  btn->setToolButtonStyle(Qt::ToolButtonTextOnly);
  PaleoTheme::applyThemedStyleSheet(btn, [] {
    const auto &t = PaleoTheme::tokens();
    return PaleoTheme::metricStyleSheet(QStringLiteral(
               "QToolButton { background: %1; color: %2; border: 1px solid %3;"
               " border-radius: %4px; font-size: {typography.label}pt; padding: {spacing.xs}px {spacing.sm}px; min-height: 0; }"
               "QToolButton:hover { background: %5; }"
               "QToolButton:checked { background: %6; color: %7; border-color: %6; font-weight: 600; }"))
        .arg(t.surfaceAlt.name().toUpper(), t.text.name().toUpper(), t.border.name().toUpper())
        .arg(PaleoTheme::chipRadius(PaleoTheme::bodyFont(t.labelPt)))
        .arg(t.surfaceAltRaised.name().toUpper(), t.primary.name().toUpper(), t.onPrimary.name().toUpper());
  });
}

void buildViewOptionsPage(QWidget *page, QWidget *advanced, QWidget *modeRow,
                          QWidget *header, QWidget *toolbar, QWidget *layoutRow) {
  auto *lay = new QVBoxLayout(page);
  lay->setContentsMargins(0, 0, 0, 0);
  lay->setSpacing(PaleoTheme::tokens().spacingXs);
  if (modeRow) {
    QList<QToolButton *> modeBtns;
    for (const char *nm : {"treeViewButton", "listViewButton", "iconViewButton", "virtualViewButton", "groupViewButton"})
      if (auto *b = modeRow->findChild<QToolButton *>(QLatin1String(nm))) modeBtns.append(b);
    delete modeRow->layout();
    auto *flow = new paleo::dataops::FlowLayout(modeRow, 0, PaleoTheme::tokens().spacingXs);
    for (auto *b : modeBtns) { b->setParent(modeRow); styleViewModePill(b); flow->addWidget(b); }
    modeRow->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    modeRow->setParent(page);
    lay->addWidget(modeRow);
  }
  auto *grid = new QGridLayout();
  grid->setContentsMargins(0, 0, 0, 0);
  grid->setSpacing(PaleoTheme::tokens().spacingXs);
  grid->setColumnStretch(1, 1);
  auto mkMuted = [&](const QString &txt) { auto *l = new QLabel(txt, page); PaleoTheme::styleMutedCaption(l); return l; };
  grid->addWidget(mkMuted(QObject::tr("缩进")), 0, 0);
  if (auto *w = layoutRow ? layoutRow->findChild<QComboBox *>(QStringLiteral("dataTreeIndentCombo")) : nullptr) {
    w->setParent(page); w->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed); grid->addWidget(w, 0, 1);
  }
  grid->addWidget(mkMuted(QObject::tr("右侧")), 1, 0);
  if (auto *w = layoutRow ? layoutRow->findChild<QComboBox *>(QStringLiteral("dataTreeColumnModeCombo")) : nullptr) {
    w->setParent(page); w->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed); grid->addWidget(w, 1, 1);
  }
  grid->addWidget(mkMuted(QObject::tr("排序")), 2, 0);
  auto *sortRow = new QHBoxLayout();
  sortRow->setContentsMargins(0, 0, 0, 0);
  sortRow->setSpacing(PaleoTheme::tokens().spacingXs);
  if (auto *w = toolbar ? toolbar->findChild<QComboBox *>(QStringLiteral("treeSortCombo")) : nullptr) {
    w->setParent(page); w->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed); sortRow->addWidget(w, 1);
  }
  if (auto *col = toolbar ? toolbar->findChild<QToolButton *>(QStringLiteral("columnConfigButton")) : nullptr) {
    col->setParent(page); col->setText(QObject::tr("列配置")); col->setToolButtonStyle(Qt::ToolButtonTextOnly);
    col->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed); styleDrawerActionButton(col); sortRow->addWidget(col, 0);
  }
  grid->addLayout(sortRow, 2, 1);
  lay->addLayout(grid);

  auto *treeActs = new QHBoxLayout();
  treeActs->setContentsMargins(0, 0, 0, 0);
  treeActs->setSpacing(PaleoTheme::tokens().spacingXs);
  const struct { QWidget *src; const char *name; const char *text; } kActs[] = {
      {header, "expandAllTreeButton", QT_TR_NOOP("展开")},
      {header, "collapseAllTreeButton", QT_TR_NOOP("折叠")},
      {layoutRow, "dataTreeResetColsButton", QT_TR_NOOP("重置列宽")},
  };
  for (const auto &a : kActs) {
    if (auto *b = a.src ? a.src->findChild<QToolButton *>(QLatin1String(a.name)) : nullptr) {
      b->setParent(page); b->setText(QObject::tr(a.text)); b->setAutoRaise(false);
      b->setToolButtonStyle(Qt::ToolButtonTextOnly);
      b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed); styleDrawerActionButton(b); treeActs->addWidget(b, 1);
    }
  }
  lay->addLayout(treeActs);
  for (QWidget *w : {layoutRow, header, toolbar})
    if (w) { w->hide(); w->setParent(advanced); }
}
} // namespace

void DataListPanel::organizeAdvancedOptionsDrawer(QWidget *advanced) {
  if (!advanced || advanced->findChild<QWidget *>(QStringLiteral("dataOptionsTabBar"))) return;
  auto *advLay = qobject_cast<QVBoxLayout *>(advanced->layout());
  if (!advLay) return;
  auto *header = advanced->findChild<QWidget *>(QStringLiteral("dataListHeader"));
  auto *toolbar = advanced->findChild<QWidget *>(QStringLiteral("dataOpsToolbar"));
  auto *modeRow = advanced->findChild<QWidget *>(QStringLiteral("dataViewModeRow"));
  auto *layoutRow = advanced->findChild<QWidget *>(QStringLiteral("dataTreeLayoutRow"));
  auto *assetActions = advanced->findChild<QWidget *>(QStringLiteral("dataAssetActions"));
  auto *filterWrap = advanced->findChild<QWidget *>(QStringLiteral("filterWrap"));
  auto *selBadge = advanced->findChild<QLabel *>(QStringLiteral("selectionBadge"));
  QWidget *typeRow = nullptr;
  for (int i = 0; i < advLay->count() && !typeRow; ++i)
    if (auto *w = advLay->itemAt(i)->widget(); w && w->findChild<QComboBox *>(QStringLiteral("assetTypeFilter")))
      typeRow = w;
  while (QLayoutItem *it = advLay->takeAt(0)) delete it;

  const auto &tok = PaleoTheme::tokens();
  const int xs = tok.spacingXs;
  const int half = qMax(2, xs / 2);
  advLay->setContentsMargins(xs, xs, xs, xs); advLay->setSpacing(xs);
  auto *card = new QFrame(advanced);
  card->setObjectName(QStringLiteral("dataOptionsCard"));
  auto *cardLay = new QVBoxLayout(card);
  cardLay->setContentsMargins(xs, xs, xs, xs); cardLay->setSpacing(xs);

  auto *tabBar = new QWidget(card);
  tabBar->setObjectName(QStringLiteral("dataOptionsTabBar"));
  auto *tabLay = new QHBoxLayout(tabBar);
  tabLay->setContentsMargins(half, half, half, half); tabLay->setSpacing(half);
  auto *tabGroup = new QButtonGroup(tabBar);
  const struct { const char *name; const char *label; int id; } kTabs[] = {
      {"dataOptionsTabFilter", QT_TR_NOOP("筛选"), 0},
      {"dataOptionsTabView", QT_TR_NOOP("显示"), 1},
      {"dataOptionsTabActions", QT_TR_NOOP("操作"), 2},
  };
  for (const auto &tb : kTabs) {
    auto *btn = new QPushButton(tr(tb.label), tabBar);
    btn->setObjectName(QLatin1String(tb.name));
    btn->setCheckable(true); btn->setChecked(tb.id == 0);
    btn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    tabGroup->addButton(btn, tb.id); tabLay->addWidget(btn, 1);
  }
  styleDrawerChrome(card, tabBar);
  cardLay->addWidget(tabBar);
  if (selBadge) { selBadge->setParent(card); cardLay->addWidget(selBadge, 0, Qt::AlignLeft); }

  auto *filterPage = new QWidget(card);
  filterPage->setObjectName(QStringLiteral("dataOptionsFilterPage"));
  auto *fl = new QVBoxLayout(filterPage);
  fl->setContentsMargins(0, 0, 0, 0); fl->setSpacing(xs);
  if (typeRow) { typeRow->setParent(filterPage); fl->addWidget(typeRow); }
  if (filterWrap) { filterWrap->setParent(filterPage); fl->addWidget(filterWrap); }
  if (m_tagCloud) m_tagCloud->setAutoHideWhenEmpty(true);
  cardLay->addWidget(filterPage);

  auto *viewPage = new QWidget(card);
  viewPage->setObjectName(QStringLiteral("dataOptionsViewPage"));
  buildViewOptionsPage(viewPage, advanced, modeRow, header, toolbar, layoutRow);
  viewPage->hide();
  cardLay->addWidget(viewPage);

  auto *actionsPage = new QWidget(card);
  actionsPage->setObjectName(QStringLiteral("dataOptionsActionsPage"));
  auto *al = new QVBoxLayout(actionsPage);
  al->setContentsMargins(0, 0, 0, 0); al->setSpacing(xs);
  if (assetActions) {
    for (auto *b : assetActions->findChildren<QAbstractButton *>()) styleDrawerActionButton(b);
    assetActions->setParent(actionsPage); al->addWidget(assetActions);
  }
  auto *undoRow = new QHBoxLayout();
  undoRow->setContentsMargins(0, 0, 0, 0); undoRow->setSpacing(xs);
  for (const char *nm : {"dataUndoButton", "dataRedoButton"}) {
    if (auto *b = toolbar ? toolbar->findChild<QAbstractButton *>(QLatin1String(nm)) : nullptr) {
      b->setParent(actionsPage); b->setMaximumWidth(QWIDGETSIZE_MAX);
      b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
      styleDrawerActionButton(b); undoRow->addWidget(b, 1);
    }
  }
  al->addLayout(undoRow);
  if (auto *b = header ? header->findChild<QToolButton *>(QStringLiteral("pendingResolveButton")) : nullptr) {
    b->setParent(actionsPage); b->setToolButtonStyle(Qt::ToolButtonTextOnly);
    b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    styleDrawerActionButton(b); al->addWidget(b);
  }
  actionsPage->hide();
  cardLay->addWidget(actionsPage);

  const QVector<QWidget *> pages = {filterPage, viewPage, actionsPage};
  connect(tabGroup, &QButtonGroup::idClicked, card, [pages, card, advanced](int id) {
    for (int i = 0; i < pages.size(); ++i) pages[i]->setVisible(i == id);
    card->updateGeometry(); advanced->updateGeometry();
  });
  advLay->addWidget(card);
}
