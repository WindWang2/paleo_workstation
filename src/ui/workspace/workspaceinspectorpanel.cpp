// 层：视图
#include "ui/workspace/workspaceinspectorpanel.h"

#include "ui/paleoicons.h"
#include "ui/paleotheme.h"

#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QToolButton>
#include <QVBoxLayout>

using paleo::workspace::LinkageChannel;

namespace {

QString formatChannelLabel(LinkageChannel ch) {
  switch (ch) {
  case LinkageChannel::A:
    return WorkspaceInspectorPanel::tr("频道 A");
  case LinkageChannel::B:
    return WorkspaceInspectorPanel::tr("频道 B");
  case LinkageChannel::C:
    return WorkspaceInspectorPanel::tr("频道 C");
  case LinkageChannel::None:
    return WorkspaceInspectorPanel::tr("独立");
  }
  return WorkspaceInspectorPanel::tr("独立");
}

QString dashIfEmpty(const QString &value) {
  return value.trimmed().isEmpty() ? QStringLiteral("—") : value.trimmed();
}

QLabel *makeValueLabel(QWidget *parent, bool mono = false) {
  auto *label = new QLabel(QStringLiteral("—"), parent);
  label->setWordWrap(true);
  label->setTextFormat(Qt::PlainText); // 井名/图层名/标题按纯文本显示，避免被当富文本吞标签
  label->setTextInteractionFlags(Qt::TextSelectableByMouse);
  if (mono) {
    label->setFont(PaleoTheme::monoFont());
  }
  return label;
}

QFrame *makeDivider(QWidget *parent) {
  auto *line = new QFrame(parent);
  line->setFrameShape(QFrame::HLine);
  line->setFrameShadow(QFrame::Plain);
  PaleoTheme::applyThemedStyleSheet(line, [] {
    const auto &t = PaleoTheme::tokens();
    return QStringLiteral("QFrame { color: %1; }").arg(t.border.name());
  });
  return line;
}

} // namespace

WorkspaceInspectorPanel::WorkspaceInspectorPanel(QWidget *parent) : QWidget(parent) {
  setObjectName(QStringLiteral("workspaceInspectorPanel"));

  auto *outer = new QVBoxLayout(this);
  outer->setContentsMargins(0, 0, 0, 0);
  outer->setSpacing(0);

  auto *scroll = new QScrollArea(this);
  scroll->setObjectName(QStringLiteral("inspectorScrollArea"));
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setWidgetResizable(true);

  auto *body = new QWidget(scroll);
  auto *lay = new QVBoxLayout(body);
  const int pad = PaleoTheme::tokens().spacingSm;
  const int gap = PaleoTheme::tokens().spacingSm;
  lay->setContentsMargins(pad, pad, pad, pad);
  lay->setSpacing(gap);

  // ---- Section 1: Identity Summary ----
  m_titleLabel = new QLabel(tr("未选中对象"), body);
  m_titleLabel->setObjectName(QStringLiteral("inspectorSummaryTitle"));
  m_titleLabel->setWordWrap(true);
  m_titleLabel->setTextFormat(Qt::PlainText);
  PaleoTheme::applyThemedStyleSheet(m_titleLabel, [] {
    return PaleoTheme::sectionTitleStyleSheet();
  });
  lay->addWidget(m_titleLabel);

  m_subtitleLabel = new QLabel(
      tr("在任意视图中点选井位、层位、图斑或剖面点位查看属性"), body);
  m_subtitleLabel->setObjectName(QStringLiteral("inspectorSummarySubtitle"));
  m_subtitleLabel->setWordWrap(true);
  m_subtitleLabel->setTextFormat(Qt::PlainText);
  PaleoTheme::applyThemedStyleSheet(m_subtitleLabel, [] {
    return PaleoTheme::mutedCaptionStyleSheet();
  });
  lay->addWidget(m_subtitleLabel);

  lay->addWidget(makeDivider(body));

  // ---- Section 2: High-Frequency Context Properties ----
  auto *formHost = new QWidget(body);
  formHost->setObjectName(QStringLiteral("inspectorPropertyForm"));
  auto *form = new QFormLayout(formHost);
  form->setContentsMargins(0, 0, 0, 0);
  form->setHorizontalSpacing(PaleoTheme::tokens().spacingSm);
  form->setVerticalSpacing(PaleoTheme::tokens().spacingXs);

  m_viewValueLabel = makeValueLabel(formHost);
  m_channelValueLabel = makeValueLabel(formHost);
  m_horizonValueLabel = makeValueLabel(formHost, true);
  m_unitValueLabel = makeValueLabel(formHost);
  m_wellValueLabel = makeValueLabel(formHost, true);
  m_layerValueLabel = makeValueLabel(formHost);
  m_readOnlyValueLabel = makeValueLabel(formHost);

  m_viewValueLabel->setObjectName(QStringLiteral("inspectorViewValue"));
  m_channelValueLabel->setObjectName(QStringLiteral("inspectorChannelValue"));
  m_horizonValueLabel->setObjectName(QStringLiteral("inspectorHorizonValue"));
  m_unitValueLabel->setObjectName(QStringLiteral("inspectorUnitValue"));
  m_wellValueLabel->setObjectName(QStringLiteral("inspectorWellValue"));
  m_layerValueLabel->setObjectName(QStringLiteral("inspectorLayerValue"));
  m_readOnlyValueLabel->setObjectName(QStringLiteral("inspectorReadOnlyValue"));

  form->addRow(tr("当前视图"), m_viewValueLabel);
  form->addRow(tr("联动频道"), m_channelValueLabel);
  form->addRow(tr("当前界限"), m_horizonValueLabel);
  form->addRow(tr("分析层段"), m_unitValueLabel);
  form->addRow(tr("选中井位"), m_wellValueLabel);
  form->addRow(tr("选中图层"), m_layerValueLabel);
  form->addRow(tr("编辑状态"), m_readOnlyValueLabel);
  lay->addWidget(formHost);

  m_extensionHost = new QWidget(body);
  m_extensionHost->setObjectName(QStringLiteral("inspectorExtensionHost"));
  m_extensionLayout = new QVBoxLayout(m_extensionHost);
  m_extensionLayout->setContentsMargins(0, 0, 0, 0);
  m_extensionLayout->setSpacing(PaleoTheme::tokens().spacingSm);
  m_extensionHost->setVisible(false);
  lay->addWidget(m_extensionHost);

  lay->addWidget(makeDivider(body));

  // ---- Section 3: Collapsible More Details & Verification ----
  m_moreToggle = new QToolButton(body);
  m_moreToggle->setObjectName(QStringLiteral("inspectorMoreToggle"));
  m_moreToggle->setText(tr("更多详情与核验"));
  m_moreToggle->setCheckable(true);
  m_moreToggle->setChecked(false);
  m_moreToggle->setAutoRaise(true);
  m_moreToggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  m_moreToggle->setArrowType(Qt::RightArrow);
  m_moreToggle->setFocusPolicy(Qt::TabFocus);
  lay->addWidget(m_moreToggle);

  m_moreBody = new QWidget(body);
  m_moreBody->setObjectName(QStringLiteral("inspectorMoreBody"));
  auto *moreLay = new QVBoxLayout(m_moreBody);
  moreLay->setContentsMargins(PaleoTheme::tokens().spacingSm, 0, 0, 0);
  moreLay->setSpacing(PaleoTheme::tokens().spacingXs);

  auto *moreForm = new QFormLayout;
  moreForm->setContentsMargins(0, 0, 0, 0);
  moreForm->setHorizontalSpacing(PaleoTheme::tokens().spacingSm);
  moreForm->setVerticalSpacing(PaleoTheme::tokens().spacingXs);

  m_instanceIdLabel = makeValueLabel(m_moreBody, true);
  m_viewTypeIdLabel = makeValueLabel(m_moreBody, true);
  m_channelPeersLabel = makeValueLabel(m_moreBody, true);

  moreForm->addRow(tr("视图实例"), m_instanceIdLabel);
  moreForm->addRow(tr("视图类型"), m_viewTypeIdLabel);
  moreForm->addRow(tr("同频道联动视图数"), m_channelPeersLabel);
  moreLay->addLayout(moreForm);

  auto *btnRow = new QHBoxLayout;
  btnRow->setContentsMargins(0, PaleoTheme::tokens().spacingXs, 0, 0);
  btnRow->setSpacing(PaleoTheme::tokens().spacingXs);

  m_locateBtn = new QPushButton(PaleoIcons::qgisTheme(QStringLiteral("mActionZoomFullExtent.svg")),
                                tr("定位到主地图"), m_moreBody);
  m_locateBtn->setObjectName(QStringLiteral("inspectorLocateOnMapButton"));
  m_graphBtn = new QPushButton(PaleoIcons::qgisTheme(QStringLiteral("mActionShowAllLayers.svg")),
                               tr("打开资料图谱"), m_moreBody);
  m_graphBtn->setObjectName(QStringLiteral("inspectorOpenDataGraphButton"));
  btnRow->addWidget(m_locateBtn);
  btnRow->addWidget(m_graphBtn);
  moreLay->addLayout(btnRow);

  m_moreBody->setVisible(false);
  lay->addWidget(m_moreBody);
  lay->addStretch(1);

  connect(m_moreToggle, &QToolButton::toggled, this, [this](bool expanded) {
    m_moreBody->setVisible(expanded);
    m_moreToggle->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
  });
  connect(m_locateBtn, &QPushButton::clicked, this,
          &WorkspaceInspectorPanel::locateOnMapRequested);
  connect(m_graphBtn, &QPushButton::clicked, this,
          &WorkspaceInspectorPanel::openDataGraphRequested);

  scroll->setWidget(body);
  outer->addWidget(scroll, 1);
}

void WorkspaceInspectorPanel::registerViewExtensionWidget(const QString &viewTypeId,
                                                          QWidget *widget) {
  const QString key = viewTypeId.trimmed();
  if (key.isEmpty() || !widget || !m_extensionHost || !m_extensionLayout) return;
  if (auto old = m_extensions.value(key)) {
    if (old != widget) {
      m_extensionLayout->removeWidget(old);
      old->deleteLater();
    }
  }
  widget->setParent(m_extensionHost);
  m_extensionLayout->addWidget(widget);
  m_extensions.insert(key, widget);
  syncExtensionVisibility();
}

void WorkspaceInspectorPanel::syncExtensionVisibility() {
  if (!m_extensionHost) return;
  bool anyVisible = false;
  for (auto it = m_extensions.constBegin(); it != m_extensions.constEnd(); ++it) {
    if (auto w = it.value()) {
      const bool show = (it.key() == m_activeViewTypeId);
      w->setVisible(show);
      anyVisible = anyVisible || show;
    }
  }
  m_extensionHost->setVisible(anyVisible);
}

void WorkspaceInspectorPanel::setActiveViewContext(const QString &viewTypeId,
                                                   const QString &viewTitle,
                                                   const QString &instanceId,
                                                   LinkageChannel channel,
                                                   int channelPeerCount,
                                                   bool readOnly) {
  m_activeViewTypeId = viewTypeId.trimmed();
  m_viewTitle = viewTitle.trimmed();
  m_viewValueLabel->setText(dashIfEmpty(m_viewTitle));
  m_channelValueLabel->setText(formatChannelLabel(channel));
  m_readOnlyValueLabel->setText(readOnly ? tr("只读") : tr("可编辑"));
  m_instanceIdLabel->setText(dashIfEmpty(instanceId));
  m_viewTypeIdLabel->setText(dashIfEmpty(m_activeViewTypeId));
  m_channelPeersLabel->setText(QString::number(qMax(0, channelPeerCount)));
  syncExtensionVisibility();
  refreshSummary();
}

void WorkspaceInspectorPanel::setGeologicalSelection(const QString &horizon,
                                                     const QString &unitDisplayName,
                                                     const QString &wellId,
                                                     const QString &layerId) {
  m_horizon = horizon.trimmed();
  m_unit = unitDisplayName.trimmed();
  m_wellId = wellId.trimmed();
  m_layerId = layerId.trimmed();
  m_horizonValueLabel->setText(dashIfEmpty(m_horizon));
  m_unitValueLabel->setText(dashIfEmpty(m_unit));
  m_wellValueLabel->setText(dashIfEmpty(m_wellId));
  m_layerValueLabel->setText(dashIfEmpty(m_layerId));
  refreshSummary();
}

void WorkspaceInspectorPanel::refreshSummary() {
  if (!m_wellId.isEmpty()) {
    m_titleLabel->setText(tr("井位：%1").arg(m_wellId));
    m_subtitleLabel->setText(m_viewTitle.isEmpty()
                                 ? tr("已选中井位对象，可展开下方详情定位或查看图谱")
                                 : tr("活动视图：%1").arg(m_viewTitle));
  } else if (!m_layerId.isEmpty()) {
    m_titleLabel->setText(tr("图层：%1").arg(m_layerId));
    m_subtitleLabel->setText(m_viewTitle.isEmpty()
                                 ? tr("已选中图层对象")
                                 : tr("活动视图：%1").arg(m_viewTitle));
  } else if (!m_unit.isEmpty()) {
    m_titleLabel->setText(tr("层段：%1").arg(m_unit));
    m_subtitleLabel->setText(m_viewTitle.isEmpty()
                                 ? tr("当前分析层段上下文")
                                 : tr("活动视图：%1").arg(m_viewTitle));
  } else if (!m_horizon.isEmpty()) {
    m_titleLabel->setText(tr("界限：%1").arg(m_horizon));
    m_subtitleLabel->setText(m_viewTitle.isEmpty()
                                 ? tr("当前地层界限上下文")
                                 : tr("活动视图：%1").arg(m_viewTitle));
  } else {
    m_titleLabel->setText(tr("未选中对象"));
    m_subtitleLabel->setText(
        tr("在任意视图中点选井位、层位、图斑或剖面点位查看属性"));
  }
}

bool WorkspaceInspectorPanel::isMoreExpanded() const {
  return m_moreBody && m_moreBody->isVisible();
}

QString WorkspaceInspectorPanel::summaryTitle() const {
  return m_titleLabel ? m_titleLabel->text() : QString();
}

QString WorkspaceInspectorPanel::viewValueText() const {
  return m_viewValueLabel ? m_viewValueLabel->text() : QString();
}

QString WorkspaceInspectorPanel::horizonValueText() const {
  return m_horizonValueLabel ? m_horizonValueLabel->text() : QString();
}

QString WorkspaceInspectorPanel::wellValueText() const {
  return m_wellValueLabel ? m_wellValueLabel->text() : QString();
}
