// 层：视图
#include "editingsnappingstrip.h"

#include "../../qgis/qgissnappingservice.h"
#include "../../qgis/qgistopologyguard.h"
#include "../paleoicons.h"
#include "../paleotheme_tokens.h"

#include <QAction>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QSignalBlocker>
#include <QToolButton>

namespace
{

constexpr int kStripHeight = 32;

QToolButton *makeStripButton(const QString &objName, const QString &text,
                             const QString &tip, const QString &iconName,
                             bool checkable, QWidget *parent)
{
  auto *btn = new QToolButton(parent);
  btn->setObjectName(objName);
  btn->setText(text);
  btn->setToolTip(tip);
  btn->setCheckable(checkable);
  btn->setAutoRaise(true);
  btn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  btn->setIcon(PaleoIcons::qgisTheme(iconName));
  btn->setIconSize(QSize(14, 14));
  btn->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
  return btn;
}

} // namespace

EditingSnappingStrip::EditingSnappingStrip(QWidget *parent)
  : QWidget(parent)
{
  setObjectName(QStringLiteral("editingSnappingStrip"));
  setFixedHeight(kStripHeight);
  setAutoFillBackground(false);
  buildUi();
  refreshFromServices();
}

EditingSnappingStrip::~EditingSnappingStrip() = default;

void EditingSnappingStrip::paintEvent(QPaintEvent *)
{
  const auto &t = PaleoTheme::tokens();
  QPainter p(this);
  p.fillRect(rect(), t.surfaceAlt);
  p.fillRect(0, height() - 1, width(), 1, t.border);
}

void EditingSnappingStrip::buildUi()
{
  const auto &t = PaleoTheme::tokens();
  auto *lay = new QHBoxLayout(this);
  lay->setContentsMargins(t.spacingSm, 0, t.spacingSm, 0);
  lay->setSpacing(t.spacingXs);

  m_snapBtn = makeStripButton(QStringLiteral("snappingToggleButton"), tr("磁吸"),
                              tr("切换磁吸捕捉 (S)"), QStringLiteral("mIconSnapping.svg"),
                              true, this);
  lay->addWidget(m_snapBtn);
  connect(m_snapBtn, &QToolButton::toggled, this, [this](bool on) {
    if (m_snappingSvc)
      m_snappingSvc->setEnabled(on);
  });

  m_scopeCombo = new QComboBox(this);
  m_scopeCombo->setObjectName(QStringLiteral("snappingScopeCombo"));
  m_scopeCombo->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
  m_scopeCombo->setToolTip(tr("磁吸作用图层范围"));
  m_scopeCombo->addItem(tr("当前层"), static_cast<int>(paleo::editing::SnappingScope::ActiveLayer));
  m_scopeCombo->addItem(tr("全部层"), static_cast<int>(paleo::editing::SnappingScope::AllLayers));
  m_scopeCombo->addItem(tr("按层配置"), static_cast<int>(paleo::editing::SnappingScope::Advanced));
  lay->addWidget(m_scopeCombo);
  connect(m_scopeCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
    if (m_snappingSvc && idx >= 0)
    {
      const auto scope = static_cast<paleo::editing::SnappingScope>(
          m_scopeCombo->itemData(idx).toInt());
      m_snappingSvc->setScope(scope);
    }
  });

  m_layersBtn = makeStripButton(QStringLiteral("snappingLayersButton"), tr("捕捉层"),
                                tr("按图层开启或关闭磁吸捕捉"),
                                QStringLiteral("mActionOpenTable.svg"), false, this);
  m_layersBtn->setPopupMode(QToolButton::InstantPopup);
  m_layersMenu = new QMenu(m_layersBtn);
  m_layersBtn->setMenu(m_layersMenu);
  connect(m_layersMenu, &QMenu::aboutToShow, this, &EditingSnappingStrip::rebuildSnapLayersMenu);
  lay->addWidget(m_layersBtn);

  m_typesBtn = makeStripButton(QStringLiteral("snappingTypesButton"), tr("类型"),
                               tr("选择磁吸捕捉几何类型"),
                               QStringLiteral("mIconSnappingVertex.svg"), false, this);
  m_typesBtn->setPopupMode(QToolButton::InstantPopup);
  m_typesMenu = new QMenu(m_typesBtn);
  m_typesBtn->setMenu(m_typesMenu);
  const std::pair<QString, paleo::editing::SnappingTypeBit> typeDefs[] = {
      {tr("顶点"), paleo::editing::SnapVertex},
      {tr("线段"), paleo::editing::SnapSegment},
      {tr("端点"), paleo::editing::SnapLineEndpoint},
      {tr("中点"), paleo::editing::SnapMiddleOfSegment},
      {tr("质心"), paleo::editing::SnapCentroid},
      {tr("面积"), paleo::editing::SnapArea},
  };
  for (const auto &[label, bit] : typeDefs)
  {
    QAction *act = m_typesMenu->addAction(label);
    act->setCheckable(true);
    act->setProperty("snapBit", static_cast<unsigned int>(bit));
    connect(act, &QAction::toggled, this, [this, bit](bool on) {
      if (m_snappingSvc)
        m_snappingSvc->setTypeBit(bit, on);
    });
  }
  m_typesMenu->addSeparator();
  QAction *interAct = m_typesMenu->addAction(tr("交点捕捉"));
  interAct->setCheckable(true);
  interAct->setObjectName(QStringLiteral("snappingIntersectionAction"));
  connect(interAct, &QAction::toggled, this, [this](bool on) {
    if (m_snappingSvc)
      m_snappingSvc->setIntersectionSnapping(on);
  });
  QAction *selfAct = m_typesMenu->addAction(tr("自捕捉"));
  selfAct->setCheckable(true);
  selfAct->setObjectName(QStringLiteral("snappingSelfAction"));
  connect(selfAct, &QAction::toggled, this, [this](bool on) {
    if (m_snappingSvc)
      m_snappingSvc->setSelfSnapping(on);
  });
  connect(m_typesMenu, &QMenu::aboutToShow, this, &EditingSnappingStrip::syncTypesMenu);
  lay->addWidget(m_typesBtn);

  m_tolSpin = new QDoubleSpinBox(this);
  m_tolSpin->setObjectName(QStringLiteral("snappingToleranceSpin"));
  m_tolSpin->setRange(0.5, 10000.0);
  m_tolSpin->setDecimals(1);
  m_tolSpin->setSingleStep(1.0);
  m_tolSpin->setFont(PaleoTheme::monoFont());
  m_tolSpin->setToolTip(tr("磁吸捕捉容差数值"));
  m_tolSpin->setMaximumWidth(72);
  lay->addWidget(m_tolSpin);
  connect(m_tolSpin, &QDoubleSpinBox::valueChanged, this, [this](double val) {
    if (m_snappingSvc)
      m_snappingSvc->setTolerance(val);
  });

  m_unitCombo = new QComboBox(this);
  m_unitCombo->setObjectName(QStringLiteral("snappingUnitCombo"));
  m_unitCombo->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
  m_unitCombo->setToolTip(tr("磁吸捕捉容差单位"));
  m_unitCombo->addItem(tr("px"), static_cast<int>(paleo::editing::SnappingUnit::Pixels));
  m_unitCombo->addItem(tr("m"), static_cast<int>(paleo::editing::SnappingUnit::LayerUnits));
  lay->addWidget(m_unitCombo);
  connect(m_unitCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
    if (m_snappingSvc && idx >= 0)
    {
      const auto unit = static_cast<paleo::editing::SnappingUnit>(
          m_unitCombo->itemData(idx).toInt());
      m_snappingSvc->setUnit(unit);
    }
  });

  auto *sep = new QFrame(this);
  sep->setFrameShape(QFrame::VLine);
  sep->setFrameShadow(QFrame::Plain);
  lay->addWidget(sep);

  m_tracingBtn = makeStripButton(QStringLiteral("tracingToggleButton"), tr("追踪"),
                                 tr("沿已有矢量边界自动追踪绘制 (T)"),
                                 QStringLiteral("mActionTracing.svg"), true, this);
  lay->addWidget(m_tracingBtn);
  connect(m_tracingBtn, &QToolButton::toggled, this, [this](bool on) {
    if (m_snappingSvc)
      m_snappingSvc->setTracingEnabled(on);
  });

  m_topoBtn = makeStripButton(QStringLiteral("topologicalToggleButton"), tr("拓扑"),
                              tr("拓扑编辑：共边节点同步移动/增删"),
                              QStringLiteral("mIconTopologicalEditing.svg"), true, this);
  lay->addWidget(m_topoBtn);
  connect(m_topoBtn, &QToolButton::toggled, this, [this](bool on) {
    if (m_topologyGuard)
      m_topologyGuard->setTopologicalEditing(on);
    emit topologicalToggled(on);
  });

  m_avoidCombo = new QComboBox(this);
  m_avoidCombo->setObjectName(QStringLiteral("avoidIntersectionsCombo"));
  m_avoidCombo->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
  m_avoidCombo->setToolTip(tr("新绘制或整形面要素的重叠避让策略"));
  m_avoidCombo->addItem(tr("允许重叠"),
                        static_cast<int>(paleo::editing::AvoidIntersectionsMode::Allow));
  m_avoidCombo->addItem(tr("避让当前层"),
                        static_cast<int>(paleo::editing::AvoidIntersectionsMode::CurrentLayer));
  m_avoidCombo->addItem(tr("避让指定层"),
                        static_cast<int>(paleo::editing::AvoidIntersectionsMode::AdvancedLayers));
  lay->addWidget(m_avoidCombo);
  connect(m_avoidCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
    if (m_topologyGuard && idx >= 0)
    {
      const auto mode = static_cast<paleo::editing::AvoidIntersectionsMode>(
          m_avoidCombo->itemData(idx).toInt());
      m_topologyGuard->setAvoidIntersectionsMode(mode);
    }
  });

  m_avoidLayersBtn = makeStripButton(QStringLiteral("avoidLayersButton"), tr("避让层"),
                                     tr("勾选需要避让重叠的多边形图层"),
                                     QStringLiteral("mIconPolygonLayer.svg"), false, this);
  m_avoidLayersBtn->setPopupMode(QToolButton::InstantPopup);
  m_avoidLayersMenu = new QMenu(m_avoidLayersBtn);
  m_avoidLayersBtn->setMenu(m_avoidLayersMenu);
  connect(m_avoidLayersMenu, &QMenu::aboutToShow, this,
          &EditingSnappingStrip::rebuildAvoidLayersMenu);
  lay->addWidget(m_avoidLayersBtn);

  m_inspectBtn = makeStripButton(QStringLiteral("topologyInspectButton"), tr("拓扑质检"),
                                 tr("检查当前编辑图层的几何有效性与重叠"),
                                 QStringLiteral("mIconSuccess.svg"), false, this);
  lay->addWidget(m_inspectBtn);
  connect(m_inspectBtn, &QToolButton::clicked, this, [this] {
    if (!m_topologyGuard || m_activeLayerId.isEmpty())
      return;
    const auto issues = m_topologyGuard->runLayerTopologyCheck(m_activeLayerId);
    updateIssueBadge(issues.size(), true);
    emit topologyIssuesFound(m_activeLayerId, issues);
  });

  m_issueBadge = new QLabel(this);
  m_issueBadge->setObjectName(QStringLiteral("topologyIssueBadge"));
  m_issueBadge->setTextFormat(Qt::PlainText);
  lay->addWidget(m_issueBadge);
  lay->addStretch(1);
}

void EditingSnappingStrip::bindServices(QgisSnappingService *snappingSvc,
                                        QgisTopologyGuard *topologyGuard)
{
  if (m_snappingSvc)
    disconnect(m_snappingSvc, nullptr, this, nullptr);
  if (m_topologyGuard)
    disconnect(m_topologyGuard, nullptr, this, nullptr);

  m_snappingSvc = snappingSvc;
  m_topologyGuard = topologyGuard;

  if (m_snappingSvc)
  {
    connect(m_snappingSvc, &QgisSnappingService::configChanged, this,
            &EditingSnappingStrip::syncFromSnappingService);
    connect(m_snappingSvc, &QgisSnappingService::tracingChanged, this,
            &EditingSnappingStrip::syncFromSnappingService);
  }
  if (m_topologyGuard)
  {
    connect(m_topologyGuard, &QgisTopologyGuard::avoidIntersectionsChanged, this,
            &EditingSnappingStrip::syncFromTopologyGuard);
    connect(m_topologyGuard, &QgisTopologyGuard::topologicalEditingChanged, this,
            &EditingSnappingStrip::syncFromTopologyGuard);
    connect(m_topologyGuard, &QgisTopologyGuard::topologyCheckCompleted, this,
            [this](const QString &layerId, const QList<paleo::editing::TopologyIssue> &issues) {
              if (layerId == m_activeLayerId)
                updateIssueBadge(issues.size(), true);
            });
  }
  refreshFromServices();
}

void EditingSnappingStrip::setUserInputWidget(QWidget *widget)
{
  if (m_userInputWidget == widget)
    return;
  auto *lay = qobject_cast<QHBoxLayout *>(layout());
  if (!lay)
    return;
  if (m_userInputWidget)
    lay->removeWidget(m_userInputWidget);
  m_userInputWidget = widget;
  if (m_userInputWidget)
  {
    m_userInputWidget->setParent(this);
    lay->addWidget(m_userInputWidget);
  }
}

void EditingSnappingStrip::setActiveLayerId(const QString &layerId)
{
  if (m_activeLayerId == layerId)
    return;
  m_activeLayerId = layerId;
  syncInspectButton();
  updateIssueBadge(0, false);
}

void EditingSnappingStrip::syncInspectButton()
{
  const bool hasLayer = !m_activeLayerId.isEmpty();
  const bool ready = m_topologyGuard && hasLayer;
  m_inspectBtn->setEnabled(ready);
  if (ready)
    m_inspectBtn->setToolTip(tr("检查当前编辑图层的几何有效性与重叠"));
  else if (!hasLayer)
    m_inspectBtn->setToolTip(tr("请先选择要质检的编辑图层。"));
  else
    m_inspectBtn->setToolTip(tr("拓扑质检尚未就绪。"));
}

void EditingSnappingStrip::refreshFromServices()
{
  syncFromSnappingService();
  syncFromTopologyGuard();
  syncInspectButton();
}

void EditingSnappingStrip::rebuildSnapLayersMenu()
{
  m_layersMenu->clear();
  if (!m_snappingSvc)
    return;
  const auto items = m_snappingSvc->layerItems();
  if (items.isEmpty())
  {
    QAction *empty = m_layersMenu->addAction(tr("当前没有可捕捉矢量图层"));
    empty->setEnabled(false);
    return;
  }
  for (const auto &item : items)
  {
    const QString label = item.isCompanion ? tr("%1 [联动]").arg(item.name) : item.name;
    QAction *act = m_layersMenu->addAction(label);
    act->setCheckable(true);
    act->setChecked(item.enabled);
    const QString id = item.layerId;
    connect(act, &QAction::toggled, this, [this, id](bool on) {
      if (m_snappingSvc)
        m_snappingSvc->setLayerEnabled(id, on);
    });
  }
}

void EditingSnappingStrip::rebuildAvoidLayersMenu()
{
  m_avoidLayersMenu->clear();
  if (!m_topologyGuard)
    return;
  const auto choices = m_topologyGuard->polygonLayerChoices();
  if (choices.isEmpty())
  {
    QAction *empty = m_avoidLayersMenu->addAction(tr("当前没有多边形图层"));
    empty->setEnabled(false);
    return;
  }
  for (const auto &choice : choices)
  {
    const QString label = choice.isCompanion ? tr("%1 [联动]").arg(choice.name) : choice.name;
    QAction *act = m_avoidLayersMenu->addAction(label);
    act->setCheckable(true);
    act->setChecked(choice.selected);
    const QString id = choice.layerId;
    connect(act, &QAction::toggled, this, [this, id](bool on) {
      if (m_topologyGuard)
        m_topologyGuard->setAvoidIntersectionsLayerSelected(id, on);
    });
  }
}

void EditingSnappingStrip::syncTypesMenu()
{
  if (!m_snappingSvc)
    return;
  const auto st = m_snappingSvc->state();
  for (QAction *act : m_typesMenu->actions())
  {
    const QVariant bitVar = act->property("snapBit");
    if (bitVar.isValid())
    {
      const QSignalBlocker block(act);
      const auto bit = static_cast<paleo::editing::SnappingTypeBit>(bitVar.toUInt());
      act->setChecked(st.types.testFlag(bit));
    }
    else if (act->objectName() == QLatin1String("snappingIntersectionAction"))
    {
      const QSignalBlocker block(act);
      act->setChecked(st.intersectionSnapping);
    }
    else if (act->objectName() == QLatin1String("snappingSelfAction"))
    {
      const QSignalBlocker block(act);
      act->setChecked(st.selfSnapping);
    }
  }
}

void EditingSnappingStrip::syncFromSnappingService()
{
  const bool hasSvc = !m_snappingSvc.isNull();
  m_snapBtn->setEnabled(hasSvc);
  m_scopeCombo->setEnabled(hasSvc);
  m_layersBtn->setEnabled(hasSvc);
  m_typesBtn->setEnabled(hasSvc);
  m_tolSpin->setEnabled(hasSvc);
  m_unitCombo->setEnabled(hasSvc);
  m_tracingBtn->setEnabled(hasSvc);
  if (!hasSvc)
    return;

  const auto st = m_snappingSvc->state();
  {
    const QSignalBlocker b(m_snapBtn);
    m_snapBtn->setChecked(st.enabled);
  }
  {
    const QSignalBlocker b(m_scopeCombo);
    const int idx = m_scopeCombo->findData(static_cast<int>(st.scope));
    if (idx >= 0)
      m_scopeCombo->setCurrentIndex(idx);
  }
  {
    const QSignalBlocker b(m_tolSpin);
    m_tolSpin->setValue(st.tolerance);
  }
  {
    const QSignalBlocker b(m_unitCombo);
    const int idx = m_unitCombo->findData(static_cast<int>(st.unit));
    if (idx >= 0)
      m_unitCombo->setCurrentIndex(idx);
  }
  {
    const QSignalBlocker b(m_tracingBtn);
    m_tracingBtn->setChecked(st.tracingEnabled);
  }
  syncTypesMenu();
}

void EditingSnappingStrip::syncFromTopologyGuard()
{
  const bool hasGuard = !m_topologyGuard.isNull();
  m_topoBtn->setEnabled(hasGuard);
  m_avoidCombo->setEnabled(hasGuard);
  m_avoidLayersBtn->setEnabled(hasGuard);
  if (!hasGuard)
  {
    m_avoidLayersBtn->setVisible(false);
    return;
  }
  {
    const QSignalBlocker b(m_topoBtn);
    m_topoBtn->setChecked(m_topologyGuard->topologicalEditing());
  }
  const auto mode = m_topologyGuard->avoidIntersectionsMode();
  {
    const QSignalBlocker b(m_avoidCombo);
    const int idx = m_avoidCombo->findData(static_cast<int>(mode));
    if (idx >= 0)
      m_avoidCombo->setCurrentIndex(idx);
  }
  m_avoidLayersBtn->setVisible(mode == paleo::editing::AvoidIntersectionsMode::AdvancedLayers);
}

void EditingSnappingStrip::updateIssueBadge(int count, bool checked)
{
  if (!checked)
  {
    m_issueBadge->clear();
    return;
  }
  const auto &t = PaleoTheme::tokens();
  QPalette pal = m_issueBadge->palette();
  pal.setColor(QPalette::WindowText, count == 0 ? t.textMuted : t.errorText);
  m_issueBadge->setPalette(pal);
  m_issueBadge->setText(count == 0 ? tr("拓扑正常") : tr("%1 处问题").arg(count));
}
