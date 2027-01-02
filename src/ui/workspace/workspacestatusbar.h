// 层：视图
#pragma once

#include "domain/paleoexport.h"
#include "domain/workspace/viewlinkageevent.h"
#include "ui/host/ipaleoview.h"

#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QToolButton>

class QActionGroup;
class QLabel;
class QStatusBar;
class QWidget;

// Dual-channel (letter + theme token color) pill selector for view linkage channel A/B/C/None.
class PALEO_DOMAIN_UI_WELLS_EXPORT LinkageChannelPill final : public QToolButton {
  Q_OBJECT
public:
  explicit LinkageChannelPill(QWidget *parent = nullptr);

  paleo::workspace::LinkageChannel channel() const { return m_channel; }
  void setChannel(paleo::workspace::LinkageChannel channel);

signals:
  void channelSelected(paleo::workspace::LinkageChannel channel);

private:
  void refreshAppearance();

  paleo::workspace::LinkageChannel m_channel = paleo::workspace::LinkageChannel::A;
  QActionGroup *m_group = nullptr;
};

// Drives the dynamic status bar readout slot (2D map vs 3D seismic vs seismic section vs well),
// active UndoScope target summary, and linkage channel pill.
class PALEO_DOMAIN_UI_WELLS_EXPORT WorkspaceStatusBarController final : public QObject {
  Q_OBJECT
public:
  explicit WorkspaceStatusBarController(QStatusBar *statusBar, QObject *parent = nullptr,
                                        bool deferChannelPill = false);

  void registerMap2DReadoutWidgets(QWidget *coords, QWidget *scale, QWidget *crs);
  void registerMap2DExtraWidget(QWidget *widget);
  void setReadoutLeadingSeparator(QWidget *separator);
  void appendChannelPill();
  void setActiveView(const QString &viewTypeId,
                     const QString &viewInstanceId,
                     paleo::workspace::LinkageChannel channel,
                     int active3DCount = 0,
                     int max3DCount = 2);
public slots:
  void updateReadout(const paleo::workspace::ViewStatusReadout &readout);

public:
  void updateFromLinkageEvent(const paleo::workspace::ViewLinkageEvent &event);
  void syncUndoStep(bool available, const QString &description);

  LinkageChannelPill *channelPill() const { return m_channelPill; }
  QLabel *viewMetricsLabel() const { return m_metricsLabel; }
  QLabel *undoTargetLabel() const { return m_undoLabel; }
  QString activeViewTypeId() const { return m_activeViewTypeId; }

signals:
  void activeChannelSelected(paleo::workspace::LinkageChannel channel);

private:
  void setMap2DWidgetsVisible(bool visible);
  void syncReadoutSeparator();
  void bindActiveViewReadout(const QString &viewInstanceId);
  QString defaultMetricsPlaceholder(const QString &viewTypeId, int active3DCount, int max3DCount) const;

  QPointer<QStatusBar> m_statusBar;
  QList<QPointer<QWidget>> m_map2dWidgets;
  QList<QPointer<QWidget>> m_map2dExtraWidgets;
  QPointer<QWidget> m_readoutLeadingSep;
  QLabel *m_metricsLabel = nullptr;
  QLabel *m_undoLabel = nullptr;
  LinkageChannelPill *m_channelPill = nullptr;
  bool m_channelPillAppended = false;
  QString m_activeViewTypeId;
  QString m_activeViewInstanceId;
  QPointer<QObject> m_readoutSource;
  QMetaObject::Connection m_readoutConn;
};
