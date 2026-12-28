// 层：视图
#include "ui/workspace/viewinteractionbanner.h"

#include "ui/paleotheme.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QToolButton>

ViewInteractionBanner::ViewInteractionBanner(QWidget *parent,
                                             const QString &bannerObjectName,
                                             const QString &hintObjectName,
                                             const QString &stopObjectName)
    : QWidget(parent) {
  setObjectName(bannerObjectName);
  setAttribute(Qt::WA_StyledBackground, true);
  setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
  auto *layout = new QHBoxLayout(this);
  const auto &tok = PaleoTheme::tokens();
  layout->setContentsMargins(tok.spacingSm, tok.spacingXs, tok.spacingSm, tok.spacingXs);
  layout->setSpacing(tok.spacingSm);

  m_hint = new QLabel(this);
  m_hint->setObjectName(hintObjectName);
  m_hint->setWordWrap(false);
  m_hint->setFont(PaleoTheme::bodyFont(tok.labelPt));
  m_hint->setTextFormat(Qt::PlainText);
  m_hint->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);

  m_stop = new QToolButton(this);
  m_stop->setObjectName(stopObjectName);
  m_stop->setText(tr("结束工具"));
  m_stop->setFont(PaleoTheme::bodyFont(tok.labelPt));
  m_stop->setToolTip(tr("结束当前工具操作，保留尚未保存的编辑"));
  m_stop->setAccessibleName(m_stop->toolTip());
  m_stop->setEnabled(false);

  PaleoTheme::applyThemedStyleSheet(this, [bannerObjectName, stopObjectName] {
    const auto &t = PaleoTheme::tokens();
    return PaleoTheme::metricStyleSheet(QStringLiteral(
               "QWidget#%1 { background: %2; border: 1px solid %3; border-radius: {rounded.sm}px; }"
               "QToolButton#%4 { background: %2; color: %5; border: 1px solid %3;"
               " border-radius: {rounded.sm}px; padding: {spacing.xs}px {spacing.sm}px; min-height: 0; }"
               "QToolButton#%4:hover { background: %6; }"))
        .arg(bannerObjectName, t.surface.name().toUpper(), t.border.name().toUpper(),
             stopObjectName, t.text.name().toUpper(), t.surfaceAltRaised.name().toUpper());
  });

  connect(m_stop, &QToolButton::clicked, this, &ViewInteractionBanner::stopRequested);

  layout->addWidget(m_hint, 1);
  layout->addWidget(m_stop);
  setVisible(false);
}

void ViewInteractionBanner::setOperationState(bool active,
                                              const QString &mode,
                                              const QString &target,
                                              const QString &hint,
                                              const QString &stopTip) {
  m_active = active;
  setVisible(active);

  const QString text = tr("%1 · %2 — %3").arg(mode, target, hint);
  m_hint->setText(text);
  m_hint->setToolTip(text);
  m_hint->setAccessibleName(text);

  m_stop->setEnabled(active);
  if (active) {
    const QString tip = stopTip.isEmpty() ? tr("结束当前工具操作，保留尚未保存的编辑") : stopTip;
    m_stop->setToolTip(tip);
    m_stop->setAccessibleName(tip);
  } else {
    const QString tip = tr("当前没有活动工具");
    m_stop->setToolTip(tip);
    m_stop->setAccessibleName(tip);
  }
}
