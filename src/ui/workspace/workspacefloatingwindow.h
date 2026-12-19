// 层：视图
#pragma once

#include "domain/paleoexport.h"
#include "domain/workspace/viewlinkageevent.h"

#include <QPointer>
#include <QString>
#include <QWidget>

class LinkageChannelPill;
class QLabel;
class QToolButton;
class QVBoxLayout;

// Detached secondary-monitor window hosting a torn-off tab while keeping it connected
// to the same ViewLinkageHub channel and offering one-click reattachment to the main window.
class PALEO_DOMAIN_UI_WELLS_EXPORT WorkspaceFloatingWindow final : public QWidget {
  Q_OBJECT
public:
  WorkspaceFloatingWindow(const QString &documentId,
                          const QString &title,
                          QWidget *content,
                          paleo::workspace::LinkageChannel channel = paleo::workspace::LinkageChannel::A,
                          QWidget *parent = nullptr);

  QString documentId() const { return m_documentId; }
  QString documentTitle() const { return m_title; }
  LinkageChannelPill *channelPill() const { return m_channelPill; }
  QToolButton *reattachButton() const { return m_reattachBtn; }

  void requestReattach();

signals:
  void reattachRequested(const QString &documentId, QWidget *content, const QString &title);
  void channelChanged(const QString &documentId, paleo::workspace::LinkageChannel channel);

protected:
  void closeEvent(QCloseEvent *event) override;

private:
  QString m_documentId;
  QString m_title;
  QPointer<QWidget> m_content;
  QVBoxLayout *m_layout = nullptr;
  QLabel *m_titleLabel = nullptr;
  LinkageChannelPill *m_channelPill = nullptr;
  QToolButton *m_reattachBtn = nullptr;
  bool m_reattached = false;
};
