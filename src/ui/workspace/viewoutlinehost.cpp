// 层：视图
#include "ui/workspace/viewoutlinehost.h"

#include "services/workspace/viewdescriptor.h"
#include "ui/paleoicons.h"
#include "ui/paleotheme.h"

#include <QLabel>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

namespace ViewTypeIds = paleo::workspace::ViewTypeIds;

namespace {

QTreeWidgetItem *addGroup(QTreeWidget *tree, const QString &title, const char *iconName) {
  auto *item = new QTreeWidgetItem(tree, QStringList{title});
  item->setIcon(0, PaleoIcons::qgisTheme(QLatin1String(iconName)));
  item->setFlags(item->flags() & ~(Qt::ItemIsEditable | Qt::ItemIsUserCheckable));
  return item;
}

QTreeWidgetItem *addChild(QTreeWidgetItem *parent, const QString &title,
                          const char *iconName) {
  auto *item = new QTreeWidgetItem(parent, QStringList{title});
  item->setIcon(0, PaleoIcons::qgisTheme(QLatin1String(iconName)));
  item->setFlags(item->flags() & ~(Qt::ItemIsEditable | Qt::ItemIsUserCheckable));
  PaleoTheme::setItemTextColor(item, 0, PaleoTheme::ItemTextColor::Muted);
  return item;
}

} // namespace

ViewOutlineHost::ViewOutlineHost(QWidget *layerTreeWidget, QWidget *parent)
    : QWidget(parent), m_layerTreeWidget(layerTreeWidget) {
  setObjectName(QStringLiteral("viewOutlineHost"));

  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  m_scopeHeader = new QLabel(tr("内容 · 二维地图"), this);
  m_scopeHeader->setObjectName(QStringLiteral("outlineScopeHeader"));
  m_scopeHeader->setMinimumHeight(m_scopeHeader->fontMetrics().height() +
                                  PaleoTheme::tokens().spacingSm);
  PaleoTheme::applyThemedStyleSheet(m_scopeHeader, [] {
    return PaleoTheme::mutedCaptionStyleSheet() +
           PaleoTheme::metricStyleSheet(QStringLiteral(
               " QLabel { padding: {spacing.xs}px {spacing.sm}px; }"));
  });
  layout->addWidget(m_scopeHeader);

  m_stack = new QStackedWidget(this);
  m_stack->setObjectName(QStringLiteral("viewOutlineStack"));

  if (m_layerTreeWidget) {
    m_layerTreeWidget->setParent(m_stack);
    m_stack->addWidget(m_layerTreeWidget); // index 0
  } else {
    auto *fallback = new QLabel(tr("未打开工程"), m_stack);
    fallback->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    const int pad = PaleoTheme::tokens().spacingSm;
    fallback->setContentsMargins(pad, pad, pad, pad);
    m_stack->addWidget(fallback); // index 0
  }

  m_outlineTree = new QTreeWidget(m_stack);
  m_outlineTree->setObjectName(QStringLiteral("viewOutlineTree"));
  m_outlineTree->setAccessibleName(tr("视图内容大纲"));
  m_outlineTree->setHeaderHidden(true);
  m_outlineTree->setIndentation(PaleoTheme::tokens().spacingMd - 2);
  m_outlineTree->setIconSize(PaleoIcons::toolbarSize());
  m_stack->addWidget(m_outlineTree); // index 1

  connect(m_outlineTree, &QTreeWidget::itemChanged, this,
          [this](QTreeWidgetItem *item, int column) {
            if (!item || column != 0) return;
            const QString key = item->data(0, Qt::UserRole + 1).toString();
            if (!key.isEmpty()) {
              emit outlineItemCheckedChanged(m_activeViewTypeId, key,
                                             item->checkState(0) == Qt::Checked);
            }
          });
  connect(m_outlineTree, &QTreeWidget::itemClicked, this,
          [this](QTreeWidgetItem *item, int column) {
            if (!item || column != 0) return;
            const QString key = item->data(0, Qt::UserRole + 1).toString();
            if (!key.isEmpty()) emit outlineItemClicked(m_activeViewTypeId, key);
          });
  connect(m_outlineTree, &QTreeWidget::itemDoubleClicked, this,
          [this](QTreeWidgetItem *item, int column) {
            if (!item || column != 0) return;
            const QString key = item->data(0, Qt::UserRole + 1).toString();
            if (!key.isEmpty()) emit outlineItemDoubleClicked(m_activeViewTypeId, key);
          });

  layout->addWidget(m_stack, 1);

  m_activeViewTypeId = QString::fromLatin1(ViewTypeIds::kMap2D);
  m_stack->setCurrentIndex(0);
}

QString ViewOutlineHost::scopeHeaderText() const {
  return m_scopeHeader ? m_scopeHeader->text() : QString();
}

void ViewOutlineHost::setCustomOutlineWidget(QWidget *widget) {
  if (m_customWidget) {
    m_stack->removeWidget(m_customWidget);
    m_customWidget->deleteLater();
    m_customWidget = nullptr;
  }
  if (!widget) {
    if (m_stack->currentIndex() >= 2) {
      m_stack->setCurrentIndex(0);
    }
    return;
  }
  m_customWidget = widget;
  m_customWidget->setParent(m_stack);
  const int idx = m_stack->addWidget(m_customWidget);
  m_stack->setCurrentIndex(idx);
}

void ViewOutlineHost::registerLiveOutline(const QString &viewTypeId,
                                          LiveOutlinePopulator populator) {
  const QString key = viewTypeId.trimmed();
  if (key.isEmpty()) return;
  if (populator) {
    m_liveOutlines.insert(key, std::move(populator));
  } else {
    m_liveOutlines.remove(key);
  }
  if (m_activeViewTypeId == key && key != QLatin1String(ViewTypeIds::kMap2D)) {
    rebuildOutline(key);
  }
}

void ViewOutlineHost::refreshActiveOutline() {
  if (m_activeViewTypeId.isEmpty() || m_activeViewTypeId == QLatin1String(ViewTypeIds::kMap2D)) {
    return;
  }
  rebuildOutline(m_activeViewTypeId);
}

void ViewOutlineHost::setActiveView(const QString &viewTypeId, const QString &viewTitle,
                                    bool isCompositePane) {
  const QString effectiveType = viewTypeId.trimmed().isEmpty()
                                    ? QString::fromLatin1(ViewTypeIds::kMap2D)
                                    : viewTypeId.trimmed();
  const QString display = viewTitle.trimmed().isEmpty() ? tr("二维地图") : viewTitle.trimmed();

  m_activeViewTypeId = effectiveType;
  m_isCompositePane = isCompositePane;

  if (m_scopeHeader) {
    m_scopeHeader->setText(isCompositePane ? tr("内容 · 组合 / %1").arg(display)
                                           : tr("内容 · %1").arg(display));
  }

  if (effectiveType == QLatin1String(ViewTypeIds::kMap2D)) {
    m_stack->setCurrentIndex(0);
    emit activeViewChanged(effectiveType, display, isCompositePane);
    return;
  }

  rebuildOutline(effectiveType);
  m_stack->setCurrentIndex(1);
  emit activeViewChanged(effectiveType, display, isCompositePane);
}

void ViewOutlineHost::rebuildOutline(const QString &viewTypeId) {
  if (!m_outlineTree) {
    return;
  }
  const QSignalBlocker block(m_outlineTree);
  m_outlineTree->clear();

  if (auto it = m_liveOutlines.constFind(viewTypeId); it != m_liveOutlines.constEnd() && it.value()) {
    it.value()(m_outlineTree);
    m_outlineTree->expandAll();
    return;
  }

  if (viewTypeId == QLatin1String(ViewTypeIds::kSeismic3D)) {
    auto *vol = addGroup(m_outlineTree, tr("体数据与切片"), "mIconRasterLayer.svg");
    addChild(vol, tr("Inline 测线切片"), "mIconLineLayer.svg");
    addChild(vol, tr("Crossline 测线切片"), "mIconLineLayer.svg");
    addChild(vol, tr("时间切片"), "mIconRasterLayer.svg");
    auto *horizons = addGroup(m_outlineTree, tr("三维层位面"), "mIconPolygonLayer.svg");
    addChild(horizons, tr("当前解释层位"), "mIconPolygonLayer.svg");
    auto *faults = addGroup(m_outlineTree, tr("断层面"), "mActionEditNodesTool.svg");
    addChild(faults, tr("活动断层解释"), "mActionEditNodesTool.svg");
    auto *wells = addGroup(m_outlineTree, tr("三维井轨迹"), "mIconPointLayer.svg");
    addChild(wells, tr("工区井位轨迹"), "mIconPointLayer.svg");
  } else if (viewTypeId == QLatin1String(ViewTypeIds::kSeismicSection)) {
    auto *geom = addGroup(m_outlineTree, tr("测线几何与道集"), "mIconLineLayer.svg");
    addChild(geom, tr("振幅剖面底图"), "mIconRasterLayer.svg");
    auto *picks = addGroup(m_outlineTree, tr("解释层位拾取"), "mIconLineLayer.svg");
    addChild(picks, tr("大层界线拾取"), "mIconLineLayer.svg");
    auto *marks = addGroup(m_outlineTree, tr("断层棒与标注点位"), "mActionEditNodesTool.svg");
    addChild(marks, tr("特殊点位标注"), "mIconPointLayer.svg");
    auto *projWells = addGroup(m_outlineTree, tr("投影井道"), "mIconPointLayer.svg");
    addChild(projWells, tr("缓冲区投影井曲线"), "mIconPointLayer.svg");
  } else if (viewTypeId == QLatin1String(ViewTypeIds::kWellComposite)) {
    auto *depth = addGroup(m_outlineTree, tr("深度与地层界限道"), "mIconLineLayer.svg");
    addChild(depth, tr("MD / TVD 深度尺"), "mIconLineLayer.svg");
    auto *logs = addGroup(m_outlineTree, tr("测井曲线道"), "mActionElevationProfile.svg");
    addChild(logs, tr("常规测井曲线"), "mActionElevationProfile.svg");
    auto *facies = addGroup(m_outlineTree, tr("岩性与相分类道"), "mIconPolygonLayer.svg");
    addChild(facies, tr("岩性填充与沉积相"), "mIconPolygonLayer.svg");
    auto *res = addGroup(m_outlineTree, tr("储层解释标记"), "mIconPointLayer.svg");
    addChild(res, tr("层段与取心结论"), "mIconPointLayer.svg");
  } else if (viewTypeId == QLatin1String(ViewTypeIds::kWellSection) ||
             viewTypeId == QLatin1String(ViewTypeIds::kStratigraphyCorr)) {
    auto *order = addGroup(m_outlineTree, tr("对比井序"), "mIconPointLayer.svg");
    addChild(order, tr("当前井组排序"), "mIconPointLayer.svg");
    auto *bounds = addGroup(m_outlineTree, tr("区域大层界线"), "mIconLineLayer.svg");
    addChild(bounds, tr("顶底界线控制"), "mIconLineLayer.svg");
    auto *links = addGroup(m_outlineTree, tr("井间连线与旋回"), "mActionJoinLines.svg");
    addChild(links, tr("自动与手工改接"), "mActionJoinLines.svg");
  } else if (viewTypeId == QLatin1String(ViewTypeIds::kFence)) {
    auto *net = addGroup(m_outlineTree, tr("栅状剖面网络"), "mIconLineLayer.svg");
    addChild(net, tr("多井连线拓扑"), "mIconLineLayer.svg");
    auto *cross = addGroup(m_outlineTree, tr("交汇测线"), "mIconLineLayer.svg");
    addChild(cross, tr("地震交切线"), "mIconLineLayer.svg");
    auto *track = addGroup(m_outlineTree, tr("层位追踪面"), "mIconPolygonLayer.svg");
    addChild(track, tr("闭合层位网格"), "mIconPolygonLayer.svg");
  } else if (viewTypeId == QLatin1String(ViewTypeIds::kDashboard)) {
    auto *stats = addGroup(m_outlineTree, tr("工区统计卡片"), "mActionOpenTable.svg");
    addChild(stats, tr("井与地震资产概览"), "mIconPointLayer.svg");
    auto *prog = addGroup(m_outlineTree, tr("分层位进度"), "mIconLineLayer.svg");
    addChild(prog, tr("各层段预测与编图状态"), "mIconPolygonLayer.svg");
  } else if (viewTypeId == QLatin1String(ViewTypeIds::kDataGraph)) {
    auto *net = addGroup(m_outlineTree, tr("实体与关系网络"), "mActionShowAllLayers.svg");
    addChild(net, tr("井集合与地震测区"), "mIconPointLayer.svg");
    auto *detail = addGroup(m_outlineTree, tr("节点详情与追溯"), "mActionIdentify.svg");
    addChild(detail, tr("当前选中实体关联"), "mActionOpenTable.svg");
  } else {
    auto *objs = addGroup(m_outlineTree, tr("当前视图对象"), "mActionOpenTable.svg");
    addChild(objs, tr("主数据项"), "mActionOpenTable.svg");
    auto *props = addGroup(m_outlineTree, tr("显示与过滤属性"), "mActionSettings.svg");
    addChild(props, tr("当前过滤条件"), "mActionSettings.svg");
  }

  m_outlineTree->expandAll();
}
