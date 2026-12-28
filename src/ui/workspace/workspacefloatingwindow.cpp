// 层：视图
#include "ui/workspace/workspacefloatingwindow.h"

#include "ui/paleotheme_tokens.h"
#include "ui/workspace/workspacestatusbar.h"

#include <QCloseEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QToolButton>
#include <QVBoxLayout>

WorkspaceFloatingWindow::WorkspaceFloatingWindow(const QString &documentId,
                                                 const QString &title,
                                                 QWidget *content,
                                                 paleo::workspace::LinkageChannel channel,
                                                 QWidget *parent)
    : QWidget(parent, Qt::Window),
      m_documentId(documentId),
      m_title(title),
      m_content(content) {
  setObjectName(QStringLiteral("workspaceFloatingWindow.") + documentId);
  setWindowTitle(title);
  resize(960, 640);

  m_layout = new QVBoxLayout(this);
  m_layout->setContentsMargins(0, 0, 0, 0);
  m_layout->setSpacing(0);

  auto *bar = new QWidget(this);
  bar->setObjectName(QStringLiteral("floatingWindowTopBar"));
  bar->setFixedHeight(28);
  auto *barLay = new QHBoxLayout(bar);
  const int pad = PaleoTheme::tokens().spacingSm;
  barLay->setContentsMargins(pad, 0, pad, 0);
  barLay->setSpacing(PaleoTheme::tokens().spacingXs);

  m_titleLabel = new QLabel(title, bar);
  m_titleLabel->setObjectName(QStringLiteral("floatingWindowTitle"));
  m_channelPill = new LinkageChannelPill(bar);
  m_channelPill->setChannel(channel);
  connect(m_channelPill, &LinkageChannelPill::channelSelected, this, [this](auto ch) {
    emit channelChanged(m_documentId, ch);
  });

  m_reattachBtn = new QToolButton(bar);
  m_reattachBtn->setObjectName(QStringLiteral("floatingDockBackButton"));
  m_reattachBtn->setText(tr("停回主窗"));
  m_reattachBtn->setToolTip(tr("将此独立视图重新停回主窗口标签栏"));
  m_reattachBtn->setAutoRaise(true);
  connect(m_reattachBtn, &QToolButton::clicked, this, &WorkspaceFloatingWindow::requestReattach);

  barLay->addWidget(m_titleLabel, 1);
  barLay->addWidget(m_channelPill);
  barLay->addWidget(m_reattachBtn);
  m_layout->addWidget(bar);

  if (m_content) {
    m_content->setParent(this);
    m_content->show();
    m_layout->addWidget(m_content, 1);
  }
}

void WorkspaceFloatingWindow::requestReattach() {
  if (m_reattached) {
    return;
  }
  m_reattached = true;
  QWidget *returned = m_content.data();
  if (returned) {
    m_layout->removeWidget(returned);
    returned->setParent(nullptr);
    m_content.clear();
  }
  emit reattachRequested(m_documentId, returned, m_title);
  close();
}

void WorkspaceFloatingWindow::closeEvent(QCloseEvent *event) {
  if (!m_reattached) {
    requestReattach();
  }
  event->accept();
}
