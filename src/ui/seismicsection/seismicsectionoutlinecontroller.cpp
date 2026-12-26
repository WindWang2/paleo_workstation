// 层：视图
#include "ui/seismicsection/seismicsectionoutlinecontroller.h"

#include "domain/seismic/seismicsectionintersection.h"
#include "services/workspace/viewdescriptor.h"
#include "ui/notifications/paleonotify.h"
#include "ui/paleoicons.h"
#include "ui/paleotheme.h"
#include "ui/seismicsection/seismicsectioncanvas.h"
#include "ui/workspace/viewoutlinehost.h"
#include "workflow/seismicsectionobjectcontroller.h"

#include <QMetaObject>
#include <QTreeWidget>
#include <QTreeWidgetItem>

namespace seismic {
namespace {

using paleo::seismicobj::SeismicSectionObject;
namespace ViewTypeIds = paleo::workspace::ViewTypeIds;

QTreeWidgetItem *makeCheckNode(QTreeWidget *tree,
                               const QString &title,
                               const char *iconName,
                               const QString &key,
                               bool checked) {
  auto *item = new QTreeWidgetItem(tree, QStringList{title});
  item->setIcon(0, PaleoIcons::qgisTheme(QLatin1String(iconName)));
  item->setData(0, Qt::UserRole + 1, key);
  item->setFlags((item->flags() & ~Qt::ItemIsEditable) | Qt::ItemIsUserCheckable);
  item->setCheckState(0, checked ? Qt::Checked : Qt::Unchecked);
  return item;
}

QTreeWidgetItem *makeChildNode(QTreeWidgetItem *parent,
                               const QString &title,
                               const char *iconName,
                               const QString &key,
                               bool checkable,
                               bool checked = false) {
  auto *item = new QTreeWidgetItem(parent, QStringList{title});
  item->setIcon(0, PaleoIcons::qgisTheme(QLatin1String(iconName)));
  item->setData(0, Qt::UserRole + 1, key);
  if (checkable) {
    item->setFlags((item->flags() & ~Qt::ItemIsEditable) | Qt::ItemIsUserCheckable);
    item->setCheckState(0, checked ? Qt::Checked : Qt::Unchecked);
  } else {
    item->setFlags(item->flags() & ~(Qt::ItemIsEditable | Qt::ItemIsUserCheckable));
    PaleoTheme::setItemTextColor(item, 0, PaleoTheme::ItemTextColor::Muted);
  }
  return item;
}

void appendSectionChildren(QTreeWidgetItem *horizonsNode,
                           QTreeWidgetItem *markersNode,
                           QTreeWidgetItem *zonesNode,
                           QTreeWidgetItem *intersNode,
                           const SeismicSectionObject *sec,
                           const paleo::seismicobj::SeismicSectionObjectController *ctl) {
  if (!sec) return;
  for (const auto &st : sec->strata) {
    const QString label = std::isfinite(st.avgTwtMs)
                              ? QStringLiteral("%1 · %2 ms").arg(st.name, QString::number(st.avgTwtMs, 'f', 1))
                              : st.name;
    makeChildNode(horizonsNode, label, "mIconLineLayer.svg",
                  QStringLiteral("stratum:") + st.id, false);
  }
  for (const auto &mk : sec->markers) {
    const QString label = mk.name.isEmpty() ? mk.category : mk.name;
    makeChildNode(markersNode, label, "mIconPointLayer.svg",
                  QStringLiteral("marker:") + mk.id, true, mk.visible);
  }
  for (const auto &z : sec->zones) {
    const QString label = z.name.isEmpty() ? z.category : z.name;
    makeChildNode(zonesNode, label, "mIconPolygonLayer.svg",
                  QStringLiteral("zone:") + z.id, true, z.visible);
  }
  if (ctl) {
    const auto hits = ctl->intersectionsForSection(sec->id, true);
    for (const auto &h : hits) {
      const QString name = h.otherLineCode.isEmpty() ? h.otherSectionName : h.otherLineCode;
      makeChildNode(intersNode, QStringLiteral("× %1").arg(name), "mIconLineLayer.svg",
                    QStringLiteral("intersection:") + h.otherSectionId, false);
    }
  }
}

} // namespace

SeismicSectionOutlineController::SeismicSectionOutlineController(
    ViewOutlineHost *host,
    paleo::seismicobj::SeismicSectionObjectController *controller,
    CanvasResolver activeCanvasResolver,
    SectionIdResolver activeSectionIdResolver,
    QObject *parent)
    : QObject(parent),
      m_host(host),
      m_controller(controller),
      m_canvasResolver(std::move(activeCanvasResolver)),
      m_sectionIdResolver(std::move(activeSectionIdResolver)) {
  if (m_host) {
    const QString kType = QString::fromLatin1(ViewTypeIds::kSeismicSection);
    m_host->registerLiveOutline(kType, [this](QTreeWidget *tree) { populateTree(tree); });
    connect(m_host, &ViewOutlineHost::outlineItemCheckedChanged,
            this, &SeismicSectionOutlineController::onItemCheckedChanged);
    connect(m_host, &ViewOutlineHost::outlineItemClicked,
            this, &SeismicSectionOutlineController::onItemClicked);
    connect(m_host, &ViewOutlineHost::outlineItemDoubleClicked,
            this, &SeismicSectionOutlineController::onItemDoubleClicked);
  }
  if (m_controller) {
    connect(m_controller, &paleo::seismicobj::SeismicSectionObjectController::collectionChanged,
            this, &SeismicSectionOutlineController::scheduleRefresh);
    connect(m_controller, &paleo::seismicobj::SeismicSectionObjectController::sectionUpdated,
            this, &SeismicSectionOutlineController::scheduleRefresh);
    connect(m_controller, &paleo::seismicobj::SeismicSectionObjectController::activeSectionChanged,
            this, &SeismicSectionOutlineController::scheduleRefresh);
    connect(m_controller, &paleo::seismicobj::SeismicSectionObjectController::activeMarkerChanged,
            this, &SeismicSectionOutlineController::scheduleRefresh);
    connect(m_controller, &paleo::seismicobj::SeismicSectionObjectController::activeZoneChanged,
            this, &SeismicSectionOutlineController::scheduleRefresh);
  }
}

SeismicSectionOutlineController::~SeismicSectionOutlineController() {
  if (m_host) {
    m_host->registerLiveOutline(QString::fromLatin1(ViewTypeIds::kSeismicSection), {});
  }
}

QString SeismicSectionOutlineController::resolveSectionId() const {
  if (m_sectionIdResolver) {
    const QString id = m_sectionIdResolver();
    if (!id.isEmpty()) return id;
  }
  return m_controller ? m_controller->activeSectionId() : QString();
}

void SeismicSectionOutlineController::scheduleRefresh() {
  if (m_refreshQueued || !m_host ||
      m_host->activeViewTypeId() != QLatin1String(ViewTypeIds::kSeismicSection)) {
    return;
  }
  m_refreshQueued = true;
  QMetaObject::invokeMethod(
      this,
      [this] {
        m_refreshQueued = false;
        if (m_host && m_host->activeViewTypeId() == QLatin1String(ViewTypeIds::kSeismicSection)) {
          m_host->refreshActiveOutline();
        }
      },
      Qt::QueuedConnection);
}

void SeismicSectionOutlineController::populateTree(QTreeWidget *tree) const {
  if (!tree) return;
  SeismicSectionCanvas *canvas = m_canvasResolver ? m_canvasResolver() : nullptr;
  const QString secId = resolveSectionId();
  const SeismicSectionObject *sec = (m_controller && !secId.isEmpty())
                                        ? m_controller->sectionById(secId)
                                        : nullptr;
  const int mkCount = sec ? static_cast<int>(sec->markers.size()) : 0;
  const int zoneCount = sec ? static_cast<int>(sec->zones.size()) : 0;
  const int hitCount = (sec && m_controller)
                           ? static_cast<int>(m_controller->intersectionsForSection(sec->id, true).size())
                           : 0;

  makeCheckNode(tree, tr("振幅底图"), "mIconRasterLayer.svg",
                QStringLiteral("layer:amplitude"), canvas ? canvas->showAmplitude() : true);
  auto *horizons = makeCheckNode(tree, tr("地层交线"), "mIconLineLayer.svg",
                                 QStringLiteral("layer:horizons"),
                                 canvas ? canvas->horizonOverlaysVisible() : false);
  auto *wells = makeCheckNode(tree, tr("投影井道"), "mIconPointLayer.svg",
                              QStringLiteral("layer:wells"), canvas ? canvas->showWells() : true);
  makeChildNode(wells, tr("地层分层"), "mIconLineLayer.svg",
                QStringLiteral("layer:tops"), true, canvas ? canvas->showFormationTops() : true);
  makeCheckNode(tree, tr("断层棒"), "mActionEditNodesTool.svg",
                QStringLiteral("layer:faults"), canvas ? canvas->showFaults() : true);
  auto *markers = makeCheckNode(tree, tr("点位标注 (%1)").arg(mkCount), "mIconPointLayer.svg",
                                QStringLiteral("layer:markers"),
                                canvas ? canvas->showPointMarkers() : true);
  auto *zones = makeCheckNode(tree, tr("区间标注 (%1)").arg(zoneCount), "mIconPolygonLayer.svg",
                              QStringLiteral("layer:zones"),
                              canvas ? canvas->showZoneAnnotations() : true);
  auto *inters = makeCheckNode(tree, tr("相交剖面 (%1)").arg(hitCount), "mIconLineLayer.svg",
                               QStringLiteral("layer:intersections"),
                               canvas ? canvas->showIntersections() : true);

  appendSectionChildren(horizons, markers, zones, inters, sec, m_controller.data());
}

void SeismicSectionOutlineController::onItemCheckedChanged(const QString &viewTypeId,
                                                           const QString &itemKey,
                                                           bool checked) {
  if (viewTypeId != QLatin1String(ViewTypeIds::kSeismicSection)) return;
  if (itemKey.startsWith(QLatin1String("layer:"))) {
    SeismicSectionCanvas *canvas = m_canvasResolver ? m_canvasResolver() : nullptr;
    if (!canvas) return;
    if (itemKey == QLatin1String("layer:amplitude")) canvas->setShowAmplitude(checked);
    else if (itemKey == QLatin1String("layer:horizons")) canvas->setHorizonOverlaysVisible(checked);
    else if (itemKey == QLatin1String("layer:wells")) canvas->setShowWells(checked);
    else if (itemKey == QLatin1String("layer:tops")) canvas->setShowFormationTops(checked);
    else if (itemKey == QLatin1String("layer:faults")) canvas->setShowFaults(checked);
    else if (itemKey == QLatin1String("layer:markers")) canvas->setShowPointMarkers(checked);
    else if (itemKey == QLatin1String("layer:zones")) canvas->setShowZoneAnnotations(checked);
    else if (itemKey == QLatin1String("layer:intersections")) canvas->setShowIntersections(checked);
    return;
  }
  const QString secId = resolveSectionId();
  if (!m_controller || secId.isEmpty()) return;
  const auto *sec = m_controller->sectionById(secId);
  if (!sec) return;
  const auto commitVisible = [this](const paleo::VoidResult &res, const QString &title) {
    if (res) return;
    PaleoNotify::warning(m_host, title,
                         res.message().isEmpty() ? tr("可见性没有写入工程") : res.message());
    scheduleRefresh(); // 勾选已切，但模型未改——排队重绘大纲以拨回原状态
  };
  if (itemKey.startsWith(QLatin1String("marker:"))) {
    const QString mkId = itemKey.mid(7);
    if (const auto *mk = sec->findMarker(mkId)) {
      auto copy = *mk;
      copy.visible = checked;
      commitVisible(m_controller->updateMarker(secId, copy), tr("点位可见性"));
    }
  } else if (itemKey.startsWith(QLatin1String("zone:"))) {
    const QString zId = itemKey.mid(5);
    if (const auto *z = sec->findZone(zId)) {
      auto copy = *z;
      copy.visible = checked;
      commitVisible(m_controller->updateZone(secId, copy), tr("区间可见性"));
    }
  }
}

void SeismicSectionOutlineController::onItemClicked(const QString &viewTypeId,
                                                    const QString &itemKey) {
  if (viewTypeId != QLatin1String(ViewTypeIds::kSeismicSection) || !m_controller) return;
  const QString secId = resolveSectionId();
  if (secId.isEmpty()) return;
  if (itemKey.startsWith(QLatin1String("marker:"))) {
    m_controller->selectMarker(secId, itemKey.mid(7));
  } else if (itemKey.startsWith(QLatin1String("zone:"))) {
    m_controller->selectZone(secId, itemKey.mid(5));
  }
}

void SeismicSectionOutlineController::onItemDoubleClicked(const QString &viewTypeId,
                                                          const QString &itemKey) {
  if (viewTypeId != QLatin1String(ViewTypeIds::kSeismicSection)) return;
  if (itemKey.startsWith(QLatin1String("intersection:"))) {
    emit intersectionJumpRequested(itemKey.mid(13));
    return;
  }
  if (!m_controller) return;
  const QString secId = resolveSectionId();
  if (!secId.isEmpty() && itemKey.startsWith(QLatin1String("marker:"))) {
    m_controller->locateMarker(secId, itemKey.mid(7));
  }
}

} // namespace seismic
