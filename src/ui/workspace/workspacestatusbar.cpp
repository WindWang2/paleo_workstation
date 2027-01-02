// 层：视图
#include "ui/workspace/workspacestatusbar.h"

#include "services/workspace/viewdescriptor.h"
#include "ui/paleotheme.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QFrame>
#include <QLabel>
#include <QMenu>
#include <QStatusBar>
#include <QWidget>

using namespace paleo::workspace;

namespace {

QString channelMenuLabel(LinkageChannel ch) {
  switch (ch) {
  case LinkageChannel::A:
    return LinkageChannelPill::tr("频道 A");
  case LinkageChannel::B:
    return LinkageChannelPill::tr("频道 B");
  case LinkageChannel::C:
    return LinkageChannelPill::tr("频道 C");
  case LinkageChannel::None:
    return LinkageChannelPill::tr("独立");
  }
  return LinkageChannelPill::tr("独立");
}

QString channelPillText(LinkageChannel ch) {
  switch (ch) {
  case LinkageChannel::A:
    return LinkageChannelPill::tr("联动 A");
  case LinkageChannel::B:
    return LinkageChannelPill::tr("联动 B");
  case LinkageChannel::C:
    return LinkageChannelPill::tr("联动 C");
  case LinkageChannel::None:
    return LinkageChannelPill::tr("独立");
  }
  return LinkageChannelPill::tr("独立");
}

QString channelStyleSheet(LinkageChannel ch, PaleoTheme::Theme theme) {
  const auto &t = PaleoTheme::tokens(theme);
  QColor fg = t.textMuted;
  QColor bg = t.surfaceAlt;
  QColor border = t.border;
  if (ch == LinkageChannel::A) {
    fg = t.primaryText;
    bg = t.surfaceAlt;
    border = t.primaryText;
  } else if (ch == LinkageChannel::B) {
    fg = t.successText;
    bg = t.successBg;
    border = t.success;
  } else if (ch == LinkageChannel::C) {
    fg = t.warningText;
    bg = t.warningBg;
    border = t.warning;
  }
  return PaleoTheme::metricStyleSheet(
      QStringLiteral(
          "QToolButton { color: %1; background: %2; border: 1px solid %3; "
          "border-radius: {rounded.sm}px; padding: 0 {spacing.sm}px; "
          "font-size: {typography.body}pt; font-weight: 500; } "
          "QToolButton::menu-indicator { image: none; width: 0px; }"),
      theme)
      .arg(fg.name(), bg.name(), border.name());
}

QString truncateText(const QString &text, int maxLen) {
  if (text.size() <= maxLen) {
    return text;
  }
  return text.left(maxLen - 1) + QStringLiteral("…");
}

QString formatStatusMetrics(const ViewStatusReadout &readout) {
  QString text = readout.primaryMetrics;
  if (!readout.cursorText.isEmpty()) {
    text = text.isEmpty() ? readout.cursorText
                          : readout.cursorText + QStringLiteral(" · ") + text;
  }
  return text;
}

bool prefersLiveReadout(const QString &viewTypeId) {
  return viewTypeId == QLatin1String(ViewTypeIds::kCrossplot) ||
         viewTypeId == QLatin1String(ViewTypeIds::kTable) ||
         viewTypeId == QLatin1String(ViewTypeIds::kOffice) ||
         viewTypeId == QLatin1String(ViewTypeIds::kImageGeoref) ||
         viewTypeId == QLatin1String(ViewTypeIds::kSeismicSection);
}

QString metricsFromLiveView(const QString &viewInstanceId) {
  if (viewInstanceId.isEmpty() || !QApplication::instance()) {
    return {};
  }
  const QWidgetList widgets = QApplication::allWidgets();
  for (QWidget *widget : widgets) {
    if (!widget ||
        widget->property("paleo.viewInstanceId").toString() != viewInstanceId) {
      continue;
    }
    const auto *view = dynamic_cast<const IPaleoView *>(widget);
    if (!view) {
      continue;
    }
    const QString text = formatStatusMetrics(view->statusReadout());
    if (!text.isEmpty()) {
      return text;
    }
  }
  return {};
}

QObject *liveViewSource(const QString &viewInstanceId) {
  if (viewInstanceId.isEmpty() || !QApplication::instance()) {
    return nullptr;
  }
  const QWidgetList widgets = QApplication::allWidgets();
  for (QWidget *widget : widgets) {
    if (!widget ||
        widget->property("paleo.viewInstanceId").toString() != viewInstanceId) {
      continue;
    }
    if (!dynamic_cast<const IPaleoView *>(widget)) {
      continue;
    }
    if (widget->metaObject()->indexOfSignal(
            "statusReadoutChanged(paleo::workspace::ViewStatusReadout)") < 0) {
      continue;
    }
    return widget;
  }
  return nullptr;
}

} // namespace

LinkageChannelPill::LinkageChannelPill(QWidget *parent) : QToolButton(parent) {
  setObjectName(QStringLiteral("linkageChannelPill"));
  setPopupMode(QToolButton::InstantPopup);
  setToolButtonStyle(Qt::ToolButtonTextOnly);
  setFocusPolicy(Qt::TabFocus);
  setFixedHeight(20);

  auto *menu = new QMenu(this);
  m_group = new QActionGroup(this);
  m_group->setExclusive(true);

  const LinkageChannel channels[] = {
      LinkageChannel::A,
      LinkageChannel::B,
      LinkageChannel::C,
      LinkageChannel::None,
  };
  for (LinkageChannel ch : channels) {
    QAction *act = menu->addAction(channelMenuLabel(ch));
    act->setCheckable(true);
    act->setData(static_cast<int>(ch));
    m_group->addAction(act);
    connect(act, &QAction::triggered, this, [this, ch] {
      setChannel(ch);
      emit channelSelected(ch);
    });
  }
  setMenu(menu);

  PaleoTheme::applyThemedStyleSheet(this, [this] {
    return channelStyleSheet(m_channel, PaleoTheme::currentTheme());
  });
  refreshAppearance();
}

void LinkageChannelPill::setChannel(LinkageChannel channel) {
  m_channel = channel;
  if (m_group) {
    for (QAction *act : m_group->actions()) {
      act->setChecked(act->data().toInt() == static_cast<int>(channel));
    }
  }
  refreshAppearance();
}

void LinkageChannelPill::refreshAppearance() {
  setText(channelPillText(m_channel));
  setAccessibleName(tr("视图联动频道：%1").arg(channelMenuLabel(m_channel)));
  setToolTip(m_channel == LinkageChannel::None
                 ? tr("独立浏览：不接收也不发送同频道光标/视口同步")
                 : tr("与同属「%1」的其他视图同步光标、定位与选择").arg(channelMenuLabel(m_channel)));
  setStyleSheet(channelStyleSheet(m_channel, PaleoTheme::currentTheme()));
}

WorkspaceStatusBarController::WorkspaceStatusBarController(QStatusBar *statusBar, QObject *parent,
                                                           bool deferChannelPill)
    : QObject(parent), m_statusBar(statusBar) {
  if (!m_statusBar) {
    return;
  }
  m_metricsLabel = new QLabel(m_statusBar);
  m_metricsLabel->setObjectName(QStringLiteral("statusViewMetrics"));
  m_metricsLabel->setFont(PaleoTheme::monoFont());
  m_metricsLabel->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
  m_metricsLabel->setFixedHeight(20);
  m_metricsLabel->setVisible(false);

  m_undoLabel = new QLabel(m_statusBar);
  m_undoLabel->setObjectName(QStringLiteral("statusUndoTarget"));
  m_undoLabel->setProperty("statusRole", QStringLiteral("muted"));
  m_undoLabel->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
  m_undoLabel->setFixedHeight(20);
  m_undoLabel->setVisible(false);

  m_channelPill = new LinkageChannelPill(m_statusBar);
  m_channelPill->setObjectName(QStringLiteral("statusLinkageChannel"));
  connect(m_channelPill, &LinkageChannelPill::channelSelected,
          this, &WorkspaceStatusBarController::activeChannelSelected);

  m_statusBar->addPermanentWidget(m_metricsLabel);
  m_statusBar->addPermanentWidget(m_undoLabel);
  if (!deferChannelPill) {
    appendChannelPill();
  }
}

void WorkspaceStatusBarController::appendChannelPill() {
  if (!m_statusBar || !m_channelPill || m_channelPillAppended) {
    return;
  }
  auto *sep = new QFrame(m_statusBar);
  sep->setObjectName(QStringLiteral("statusLinkageSeparator"));
  sep->setProperty("statusSeparator", true);
  sep->setFixedSize(1, 12);
  m_statusBar->addPermanentWidget(sep);
  m_statusBar->addPermanentWidget(m_channelPill);
  m_channelPillAppended = true;
}

void WorkspaceStatusBarController::registerMap2DReadoutWidgets(QWidget *coords,
                                                               QWidget *scale,
                                                               QWidget *crs) {
  m_map2dWidgets.clear();
  for (QWidget *w : {coords, scale, crs}) {
    if (w) {
      m_map2dWidgets.append(w);
    }
  }
  syncReadoutSeparator();
}

void WorkspaceStatusBarController::registerMap2DExtraWidget(QWidget *widget) {
  if (widget) {
    m_map2dExtraWidgets.append(widget);
  }
}

void WorkspaceStatusBarController::setReadoutLeadingSeparator(QWidget *separator) {
  m_readoutLeadingSep = separator;
  syncReadoutSeparator();
}

void WorkspaceStatusBarController::setMap2DWidgetsVisible(bool visible) {
  for (const auto &w : m_map2dWidgets) {
    if (w) {
      w->setVisible(visible);
    }
  }
  for (const auto &w : m_map2dExtraWidgets) {
    if (w) {
      w->setVisible(visible);
    }
  }
}

void WorkspaceStatusBarController::syncReadoutSeparator() {
  if (!m_readoutLeadingSep) {
    return;
  }
  const bool hasMap2D = (m_activeViewTypeId.isEmpty() ||
                         m_activeViewTypeId == QLatin1String(ViewTypeIds::kMap2D)) &&
                        !m_map2dWidgets.isEmpty();
  const bool hasMetrics = m_metricsLabel && !m_metricsLabel->isHidden();
  const bool hasUndo = m_undoLabel && !m_undoLabel->isHidden();
  m_readoutLeadingSep->setVisible(hasMap2D || hasMetrics || hasUndo);
}

QString WorkspaceStatusBarController::defaultMetricsPlaceholder(const QString &viewTypeId,
                                                                int active3DCount,
                                                                int max3DCount) const {
  if (viewTypeId == QLatin1String(ViewTypeIds::kSeismic3D)) {
    return tr("三维地震 · 视口 %1/%2").arg(active3DCount).arg(max3DCount);
  }
  if (viewTypeId == QLatin1String(ViewTypeIds::kSeismicSection)) {
    return tr("地震剖面");
  }
  if (viewTypeId == QLatin1String(ViewTypeIds::kWellComposite) ||
      viewTypeId == QLatin1String(ViewTypeIds::kWellSection) ||
      viewTypeId == QLatin1String(ViewTypeIds::kStratigraphyCorr) ||
      viewTypeId == QLatin1String(ViewTypeIds::kFence)) {
    return {};
  }
  if (viewTypeId == QLatin1String(ViewTypeIds::kDashboard)) {
    return tr("工区概览");
  }
  if (viewTypeId == QLatin1String(ViewTypeIds::kDataGraph)) {
    return tr("资料图谱");
  }
  if (viewTypeId == QLatin1String(ViewTypeIds::kCrossplot) ||
      viewTypeId == QLatin1String(ViewTypeIds::kTable)) {
    return tr("已选 0 行");
  }
  if (viewTypeId == QLatin1String(ViewTypeIds::kOffice) ||
      viewTypeId == QLatin1String(ViewTypeIds::kImageGeoref)) {
    return tr("只读 / 文档视图");
  }
  return {};
}

void WorkspaceStatusBarController::setActiveView(const QString &viewTypeId,
                                                 const QString &viewInstanceId,
                                                 LinkageChannel channel,
                                                 int active3DCount,
                                                 int max3DCount) {
  const bool sameView = viewTypeId == m_activeViewTypeId &&
                        viewInstanceId == m_activeViewInstanceId;
  const QString previousMetrics = m_metricsLabel ? m_metricsLabel->text() : QString();
  m_activeViewTypeId = viewTypeId;
  m_activeViewInstanceId = viewInstanceId;
  bindActiveViewReadout(viewInstanceId);
  if (m_channelPill) {
    m_channelPill->setChannel(channel);
  }
  const bool isMap2d = viewTypeId.isEmpty() || viewTypeId == QLatin1String(ViewTypeIds::kMap2D);
  setMap2DWidgetsVisible(isMap2d);
  if (m_metricsLabel) {
    if (isMap2d) {
      m_metricsLabel->setVisible(false);
    } else {
      const QString placeholder =
          defaultMetricsPlaceholder(viewTypeId, active3DCount, max3DCount);
      QString text;
      // 「已选 0 行」/「只读 / 文档视图」不能盖掉视图里已经有的读数；
      // 井/剖面等无占位文案的视图直接取实时读数，避免标签一直隐藏。
      if (prefersLiveReadout(viewTypeId) || placeholder.isEmpty()) {
        text = metricsFromLiveView(viewInstanceId);
      }
      if (text.isEmpty() && sameView && prefersLiveReadout(viewTypeId) &&
          !previousMetrics.isEmpty() && previousMetrics != placeholder) {
        text = previousMetrics;
      }
      if (text.isEmpty()) {
        text = placeholder;
      }
      m_metricsLabel->setText(text);
      m_metricsLabel->setVisible(!text.isEmpty());
    }
  }
  syncReadoutSeparator();
}

void WorkspaceStatusBarController::bindActiveViewReadout(const QString &viewInstanceId) {
  QObject *source = liveViewSource(viewInstanceId);
  if (source == m_readoutSource.data()) {
    return;
  }
  if (m_readoutConn) {
    QObject::disconnect(m_readoutConn);
  }
  m_readoutConn = QMetaObject::Connection();
  m_readoutSource = source;
  if (source) {
    m_readoutConn = connect(source,
                            SIGNAL(statusReadoutChanged(paleo::workspace::ViewStatusReadout)),
                            this, SLOT(updateReadout(paleo::workspace::ViewStatusReadout)));
  }
}

void WorkspaceStatusBarController::updateReadout(const ViewStatusReadout &readout) {
  if (!m_metricsLabel) {
    return;
  }
  // 只接受当前活跃视图的读数（旧活跃视图/后台复合窗格的残余连接一律忽略）。
  if (sender() && sender() != m_readoutSource.data()) {
    return;
  }
  const bool isMap2d = m_activeViewTypeId.isEmpty() ||
                       m_activeViewTypeId == QLatin1String(ViewTypeIds::kMap2D);
  if (isMap2d) {
    return;
  }
  const QString text = formatStatusMetrics(readout);
  if (!text.isEmpty()) {
    m_metricsLabel->setText(text);
    m_metricsLabel->setVisible(true);
    syncReadoutSeparator();
  }
}

void WorkspaceStatusBarController::updateFromLinkageEvent(const ViewLinkageEvent &event) {
  if (!m_metricsLabel) {
    return;
  }
  if (event.kind != LinkageEventKind::SpatialCursor &&
      event.kind != LinkageEventKind::LocationFocus) {
    return;
  }
  if (m_channelPill && event.channel != m_channelPill->channel()) {
    return;
  }
  QString text;
  if (m_activeViewTypeId == QLatin1String(ViewTypeIds::kSeismicSection)) {
    const QString twt = event.hasTwtMs ? QString::number(event.twtMs, 'f', 1) : QStringLiteral("—");
    const QString pos = event.traceFraction >= 0.0 && event.traceFraction <= 1.0
                            ? QString::number(event.traceFraction * 100.0, 'f', 1) + QLatin1Char('%')
                            : QStringLiteral("—");
    text = tr("位置 %1 · TWT %2 ms · Map X %3, Y %4")
               .arg(pos)
               .arg(twt)
               .arg(QString::number(event.worldX, 'f', 1))
               .arg(QString::number(event.worldY, 'f', 1));
  } else if (m_activeViewTypeId == QLatin1String(ViewTypeIds::kSeismic3D)) {
    const QString twt = event.hasTwtMs ? QString::number(event.twtMs, 'f', 1) : QStringLiteral("—");
    text = tr("X %1 · Y %2 · TWT %3 ms")
               .arg(QString::number(event.worldX, 'f', 1))
               .arg(QString::number(event.worldY, 'f', 1))
               .arg(twt);
  } else if (m_activeViewTypeId == QLatin1String(ViewTypeIds::kWellComposite) ||
             m_activeViewTypeId == QLatin1String(ViewTypeIds::kWellSection)) {
    if (event.hasMdMeters) {
      text = tr("MD %1 m").arg(QString::number(event.mdMeters, 'f', 2));
    }
  }
  if (text.isEmpty()) {
    return;
  }
  m_metricsLabel->setText(text);
  m_metricsLabel->setVisible(true);
  syncReadoutSeparator();
}

void WorkspaceStatusBarController::syncUndoStep(bool available, const QString &description) {
  if (!m_undoLabel) {
    return;
  }
  if (!available || description.trimmed().isEmpty()) {
    m_undoLabel->setVisible(false);
    syncReadoutSeparator();
    return;
  }
  const QString full = tr("撤销：%1").arg(description.trimmed());
  m_undoLabel->setText(truncateText(full, 28));
  m_undoLabel->setToolTip(full);
  m_undoLabel->setVisible(true);
  syncReadoutSeparator();
}
