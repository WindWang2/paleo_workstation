// 层：视图
#include "vdbexchangedialog.h"
#include "../common/layouthelpers.h"
#include "../paleotheme.h"

#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QShowEvent>
#include <QSizePolicy>
#include <QStringList>
#include <QVBoxLayout>

namespace paleo::vdb {

VdbExchangeDialog::VdbExchangeDialog(QWidget *page, const QString &title, bool showRecordsButton,
                                     QWidget *parent)
    : PaleoDialog(parent),
      m_page(page) {
  setWindowFlags(Qt::Window | Qt::WindowTitleHint | Qt::WindowSystemMenuHint |
                 Qt::WindowMinMaxButtonsHint | Qt::WindowCloseButtonHint);
  setHeaderTitle(title);
  setModal(false);
  setSizeGripEnabled(true);
  setAcceptButton(QString());
  setRejectButton(tr("关闭"));

  const auto &tokens = PaleoTheme::tokens();
  auto *outer = contentLayout();
  outer->setContentsMargins(0, 0, 0, 0);
  outer->setSpacing(0);

  auto *bar = new QWidget(this);
  bar->setObjectName(QStringLiteral("vdbConnectionBar"));
  auto *barLayout = new QHBoxLayout(bar);
  barLayout->setContentsMargins(tokens.spacingMd, tokens.spacingSm, tokens.spacingMd, tokens.spacingSm);
  barLayout->setSpacing(tokens.spacingSm);

  m_connection = new QLabel(bar);
  m_connection->setObjectName(QStringLiteral("vdbConnectionStatus"));
  m_connection->setWordWrap(true);
  m_connection->setMinimumWidth(0);
  m_connection->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  PaleoTheme::styleMutedCaption(m_connection);
  barLayout->addWidget(m_connection, 1);

  if (showRecordsButton) {
    m_recordsButton = new QPushButton(tr("传输记录"), bar);
    m_recordsButton->setObjectName(QStringLiteral("vdbRecordsButton"));
    m_recordsButton->setAutoDefault(false);
    m_recordsButton->setDefault(false);
    barLayout->addWidget(m_recordsButton);
    connect(m_recordsButton, &QPushButton::clicked, this, &VdbExchangeDialog::recordsRequested);
  }

  m_connectionButton = new QPushButton(tr("连接设置…"), bar);
  m_connectionButton->setObjectName(QStringLiteral("vdbConnectionSettings"));
  m_connectionButton->setAutoDefault(false);
  m_connectionButton->setDefault(false);
  barLayout->addWidget(m_connectionButton);
  connect(m_connectionButton, &QPushButton::clicked, this, &VdbExchangeDialog::settingsRequested);

  outer->addWidget(bar);

  outer->addWidget(paleo::ui::createDivider(this));

  m_scroll = new QScrollArea(this);
  m_scroll->setWidgetResizable(true);
  m_scroll->setFrameShape(QFrame::NoFrame);

  m_content = new QWidget(m_scroll);
  auto *contentLayout = new QVBoxLayout(m_content);
  contentLayout->setContentsMargins(tokens.spacingMd, tokens.spacingSm, tokens.spacingMd, tokens.spacingMd);
  contentLayout->setSpacing(0);
  if (m_page) {
    m_page->setParent(m_content);
    m_page->installEventFilter(this);
    contentLayout->addWidget(m_page);
  }
  m_scroll->setWidget(m_content);

  outer->addWidget(m_scroll, 1);

  setConnected(false, QString(), QString());
}

void VdbExchangeDialog::setAuthorizedDatasets(int count) { m_authorizedDatasets = count; }

void VdbExchangeDialog::setConnected(bool connected, const QString &environment, const QString &loginName,
                                     const QString &reason) {
  if (!m_connection) return;
  if (!connected) {
    m_connection->setText(reason.isEmpty()
                              ? tr("未连接 · 请启动数智 CEC 并登录，确认本机代理正在运行。")
                              : tr("未连接 · %1").arg(reason));
    return;
  }
  QStringList parts{tr("已连接")};
  if (!environment.isEmpty()) parts.append(environment);
  if (!loginName.isEmpty()) parts.append(loginName);
  parts.append(tr("已授权 %1 个数据集").arg(m_authorizedDatasets));
  m_connection->setText(parts.join(tr(" · ")));
}

void VdbExchangeDialog::setBusy(bool busy, const QString &stage) {
  if (m_connectionButton) m_connectionButton->setEnabled(!busy);
  if (m_connection) m_connection->setToolTip(stage);
}

void VdbExchangeDialog::setTransferCount(int count) {
  if (!m_recordsButton) return;
  m_recordsButton->setText(count > 0 ? tr("传输记录 (%1)").arg(count) : tr("传输记录"));
}

QScrollArea *VdbExchangeDialog::scrollArea() const { return m_scroll; }

QWidget *VdbExchangeDialog::page() const { return m_page; }

void VdbExchangeDialog::showEvent(QShowEvent *event) {
  QDialog::showEvent(event);
  emit shown();
}

bool VdbExchangeDialog::eventFilter(QObject *watched, QEvent *event) {
  if (event->type() == QEvent::LayoutRequest && m_page && watched == m_page && m_content) {
    m_content->updateGeometry();
  }
  return QDialog::eventFilter(watched, event);
}

} // namespace paleo::vdb
