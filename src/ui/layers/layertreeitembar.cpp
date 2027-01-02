// 层：视图
#include "layertreeitembar.h"

#include "../paleoicons.h"
#include "../paleotheme.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QSignalBlocker>
#include <QSlider>
#include <QToolButton>
#include <QVBoxLayout>

LayerTreeItemBar::LayerTreeItemBar(QWidget *parent)
    : QWidget(parent)
{
  setObjectName(QStringLiteral("layerTreeItemBar"));
  setAttribute(Qt::WA_StyledBackground, true);
  PaleoTheme::applyThemedStyleSheet(this, [] {
    const auto &t = PaleoTheme::tokens();
    return QStringLiteral(
               "LayerTreeItemBar { background: %1; border-top: 1px solid %2; }")
        .arg(t.surfaceAlt.name().toUpper(), t.border.name().toUpper());
  });

  const auto &t = PaleoTheme::tokens();
  auto *root = new QVBoxLayout(this);
  root->setContentsMargins(t.spacingSm, t.spacingXs, t.spacingSm, t.spacingXs);
  root->setSpacing(t.spacingXs);

  auto *row1 = new QHBoxLayout();
  row1->setContentsMargins(0, 0, 0, 0);
  row1->setSpacing(t.spacingXs);

  auto *opLabel = new QLabel(tr("不透明"), this);
  row1->addWidget(opLabel);

  m_opacitySlider = new QSlider(Qt::Horizontal, this);
  m_opacitySlider->setObjectName(QStringLiteral("layerTreeOpacitySlider"));
  m_opacitySlider->setAccessibleName(tr("图层不透明度"));
  m_opacitySlider->setRange(0, 100);
  m_opacitySlider->setValue(100);
  row1->addWidget(m_opacitySlider, 1);

  m_opacityValue = new QLabel(QStringLiteral("100%"), this);
  m_opacityValue->setObjectName(QStringLiteral("layerTreeOpacityValue"));
  m_opacityValue->setFont(PaleoTheme::monoFont());
  m_opacityValue->setMinimumWidth(fontMetrics().horizontalAdvance(QStringLiteral("100%")) + 4);
  m_opacityValue->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  row1->addWidget(m_opacityValue);

  m_blendCombo = new QComboBox(this);
  m_blendCombo->setObjectName(QStringLiteral("layerTreeBlendCombo"));
  m_blendCombo->setAccessibleName(tr("图层混合模式"));
  m_blendCombo->addItem(tr("正常"), int(QPainter::CompositionMode_SourceOver));
  m_blendCombo->addItem(tr("正片叠底"), int(QPainter::CompositionMode_Multiply));
  m_blendCombo->addItem(tr("叠加"), int(QPainter::CompositionMode_Overlay));
  m_blendCombo->addItem(tr("滤色"), int(QPainter::CompositionMode_Screen));
  m_blendCombo->addItem(tr("变暗"), int(QPainter::CompositionMode_Darken));
  m_blendCombo->addItem(tr("变亮"), int(QPainter::CompositionMode_Lighten));
  row1->addWidget(m_blendCombo);
  root->addLayout(row1);

  auto *row2 = new QHBoxLayout();
  row2->setContentsMargins(0, 0, 0, 0);
  row2->setSpacing(t.spacingXs);

  m_lockButton = new QToolButton(this);
  m_lockButton->setObjectName(QStringLiteral("layerTreeLockButton"));
  m_lockButton->setAccessibleName(tr("锁定图层"));
  m_lockButton->setText(tr("锁定"));
  m_lockButton->setCheckable(true);
  m_lockButton->setAutoRaise(true);
  m_lockButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  m_lockButton->setIcon(PaleoIcons::qgisTheme(QStringLiteral("mIconInfo.svg")));
  m_lockButton->setIconSize(PaleoIcons::toolbarSize());
  row2->addWidget(m_lockButton);

  m_snapButton = new QToolButton(this);
  m_snapButton->setObjectName(QStringLiteral("layerTreeSnapButton"));
  m_snapButton->setAccessibleName(tr("参与编辑磁吸"));
  m_snapButton->setText(tr("磁吸"));
  m_snapButton->setCheckable(true);
  m_snapButton->setAutoRaise(true);
  m_snapButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  m_snapButton->setIcon(PaleoIcons::qgisTheme(QStringLiteral("mIconTopologicalEditing.svg")));
  m_snapButton->setIconSize(PaleoIcons::toolbarSize());
  row2->addWidget(m_snapButton);

  row2->addStretch(1);

  m_pinButton = new QToolButton(this);
  m_pinButton->setObjectName(QStringLiteral("layerTreePinCompanionButton"));
  m_pinButton->setAccessibleName(tr("固定为常驻参考层"));
  m_pinButton->setText(tr("固定参考"));
  m_pinButton->setAutoRaise(true);
  m_pinButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  m_pinButton->setIcon(PaleoIcons::qgisTheme(QStringLiteral("mActionSharing.svg")));
  m_pinButton->setIconSize(PaleoIcons::toolbarSize());
  m_pinButton->setToolTip(tr("将随视图同步的伴生层固定为常驻参考层"));
  m_pinButton->setVisible(false);
  row2->addWidget(m_pinButton);
  root->addLayout(row2);

  connect(m_opacitySlider, &QSlider::valueChanged, this, [this](int val) {
    m_opacityValue->setText(QStringLiteral("%1%").arg(val));
    if (!m_layerKey.isEmpty())
      emit opacityChanged(m_layerKey, val);
  });
  connect(m_blendCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
    if (m_layerKey.isEmpty() || idx < 0)
      return;
    emit blendModeChanged(m_layerKey, m_blendCombo->itemData(idx).toInt());
  });
  connect(m_lockButton, &QToolButton::toggled, this, [this](bool checked) {
    if (!m_layerKey.isEmpty())
      emit lockToggled(m_layerKey, checked);
  });
  connect(m_snapButton, &QToolButton::toggled, this, [this](bool checked) {
    if (!m_layerKey.isEmpty())
      emit snapToggled(m_layerKey, checked);
  });
  connect(m_pinButton, &QToolButton::clicked, this, [this] {
    if (!m_layerKey.isEmpty())
      emit pinCompanionRequested(m_layerKey);
  });

  setLayerState(QString(), QgisAuxiliaryLayerHelper::LayerControlState{});
}

void LayerTreeItemBar::setLayerState(
    const QString &layerKey,
    const QgisAuxiliaryLayerHelper::LayerControlState &state)
{
  const QSignalBlocker b1(m_opacitySlider);
  const QSignalBlocker b2(m_blendCombo);
  const QSignalBlocker b3(m_lockButton);
  const QSignalBlocker b4(m_snapButton);

  m_layerKey = state.valid ? layerKey : QString();
  const QString noLayerTip = tr("先在上方图层树中选择一个图层");

  m_opacitySlider->setEnabled(state.valid);
  m_blendCombo->setEnabled(state.valid);
  m_lockButton->setEnabled(state.valid);

  m_opacitySlider->setValue(state.valid ? state.opacityPercent : 100);
  m_opacityValue->setText(QStringLiteral("%1%").arg(state.valid ? state.opacityPercent : 100));
  m_opacitySlider->setToolTip(state.valid ? tr("调整当前图层不透明度（0–100%）") : noLayerTip);

  // 未列出的混合模式（QGIS 原生属性/.qgz 可设）不得静默回退「正常」：
  // 动态补一项显示真实模式代码，避免控件值与图层状态漂移。
  while (m_blendCombo->count() > 6)
    m_blendCombo->removeItem(m_blendCombo->count() - 1);
  int blendIdx = state.valid ? m_blendCombo->findData(state.blendMode) : 0;
  if (state.valid && blendIdx < 0) {
    m_blendCombo->addItem(QStringLiteral("其他（%1）").arg(state.blendMode), state.blendMode);
    blendIdx = m_blendCombo->count() - 1;
  }
  m_blendCombo->setCurrentIndex(blendIdx >= 0 ? blendIdx : 0);
  m_blendCombo->setToolTip(state.valid ? tr("调整当前图层叠加混合模式") : noLayerTip);

  m_lockButton->setChecked(state.valid && state.locked);
  m_lockButton->setToolTip(state.valid ? tr("锁定为只读辅助参考，防止误编辑") : noLayerTip);

  const bool canSnap = state.valid && state.isVector;
  m_snapButton->setEnabled(canSnap);
  m_snapButton->setChecked(canSnap && state.snapEnabled);
  m_snapButton->setToolTip(canSnap ? tr("编辑时允许磁吸到该矢量图层")
                                   : (state.valid ? tr("仅矢量图层支持磁吸") : noLayerTip));

  m_pinButton->setVisible(state.valid && state.isCompanion);
  m_pinButton->setEnabled(state.valid && state.isCompanion);
}
