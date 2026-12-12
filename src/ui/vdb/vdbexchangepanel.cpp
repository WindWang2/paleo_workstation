// 层：视图
#include "vdbexchangepanel.h"
#include "vdbdownloadpage.h"
#include "vdbtransferspage.h"
#include "vdbuploadpage.h"
#include "../paleotheme.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QShowEvent>
#include <QStackedWidget>
#include <QStringList>
#include <QTabBar>
#include <QVBoxLayout>

namespace paleo::vdb {

VdbExchangePanel::VdbExchangePanel(QWidget *parent) : QWidget(parent) {
  setObjectName(QStringLiteral("vdbExchangePanel"));
  auto *outer = new QVBoxLayout(this);
  const auto &tokens = PaleoTheme::tokens();
  outer->setContentsMargins(tokens.spacingMd, tokens.spacingMd, tokens.spacingMd, tokens.spacingMd);
  outer->setSpacing(tokens.spacingSm);

  auto *bar = new QWidget(this);
  bar->setObjectName(QStringLiteral("vdbConnectionBar"));
  auto *barLayout = new QHBoxLayout(bar);
  barLayout->setContentsMargins(0, 0, 0, 0);
  barLayout->setSpacing(tokens.spacingSm);
  m_connection = new QLabel(bar);
  m_connection->setObjectName(QStringLiteral("vdbConnectionStatus"));
  m_connection->setWordWrap(true);
  PaleoTheme::applyThemedStyleSheet(m_connection, [] { return PaleoTheme::mutedCaptionStyleSheet(); });
  barLayout->addWidget(m_connection, 1);
  m_connectionButton = new QPushButton(tr("连接设置…"), bar);
  m_connectionButton->setObjectName(QStringLiteral("vdbConnectionSettings"));
  barLayout->addWidget(m_connectionButton);
  outer->addWidget(bar);

  m_tabs = new QTabBar(this);
  m_tabs->setObjectName(QStringLiteral("vdbTabs"));
  m_tabs->addTab(tr("下载"));
  m_tabs->addTab(tr("上传"));
  m_tabs->addTab(tr("传输记录"));
  outer->addWidget(m_tabs);

  m_pages = new QStackedWidget(this);
  m_pages->setObjectName(QStringLiteral("vdbPages"));
  m_download = new VdbDownloadPage(m_pages);
  m_upload = new VdbUploadPage(m_pages);
  m_records = new VdbTransferRecordsPage(m_pages);
  m_pages->addWidget(m_download);
  m_pages->addWidget(m_upload);
  m_pages->addWidget(m_records);
  outer->addWidget(m_pages, 1);

  connect(m_tabs, &QTabBar::currentChanged, m_pages, &QStackedWidget::setCurrentIndex);
  connect(m_tabs, &QTabBar::currentChanged, this, [this] { emit pageChanged(); });
  connect(m_connectionButton, &QPushButton::clicked, this, &VdbExchangePanel::settingsRequested);
  setConnected(false, QString(), QString());
  setProjectOpen(false);
}

void VdbExchangePanel::showEvent(QShowEvent *event) {
  QWidget::showEvent(event);
  emit shown();
}

void VdbExchangePanel::showDownloadPage() {
  if (m_tabs) m_tabs->setCurrentIndex(0);
  if (m_pages) m_pages->setCurrentIndex(0);
}

void VdbExchangePanel::setConnected(bool connected, const QString &environment, const QString &loginName,
                                    const QString &reason) {
  if (!m_connection) return;
  if (!connected) {
    // 没连上不弹窗：连接条写“未连接”和排查提示（设计 §8）。
    m_connection->setText(reason.isEmpty()
                              ? tr("未连接 · 请启动数智 CEC 并登录，确认本机代理正在运行。")
                              : tr("未连接 · %1").arg(reason));
  } else {
    // 环境名、当前用户、是否已授权。环境名由接线层给（它知道平台地址）。
    QStringList parts{tr("已连接")};
    if (!environment.isEmpty()) parts.append(environment);
    if (!loginName.isEmpty()) parts.append(loginName);
    parts.append(tr("已授权 %1 个数据集").arg(m_authorizedDatasets));
    m_connection->setText(parts.join(tr(" · ")));
  }
  if (m_download) m_download->setConnected(connected);
  if (m_upload) m_upload->setConnected(connected);
}

void VdbExchangePanel::setCatalog(const VdbCatalogSnapshot &snapshot) {
  m_authorizedDatasets = snapshot.datasets.size();
  if (m_download) m_download->setCatalog(snapshot);
  if (m_upload) m_upload->setCatalog(snapshot);
}

void VdbExchangePanel::setProjectOpen(bool open, bool hasGeoreference, const QString &projectCrs) {
  if (m_download) m_download->setProjectOpen(open, hasGeoreference, projectCrs);
  if (m_upload) m_upload->setProjectOpen(open);
  if (m_records) m_records->setProjectOpen(open);
}

void VdbExchangePanel::setBusy(bool busy, const QString &stage) {
  if (m_download) m_download->setBusy(busy);
  if (m_upload) m_upload->setBusy(busy);
  if (m_connectionButton) m_connectionButton->setEnabled(!busy);
  if (m_connection) m_connection->setToolTip(stage);
}

void VdbExchangePanel::setTransferCount(int count) {
  if (!m_tabs) return;
  m_tabs->setTabText(2, count > 0 ? tr("传输记录 (%1)").arg(count) : tr("传输记录"));
}

VdbDownloadPage *VdbExchangePanel::downloadPage() const { return m_download; }
VdbUploadPage *VdbExchangePanel::uploadPage() const { return m_upload; }
VdbTransferRecordsPage *VdbExchangePanel::recordsPage() const { return m_records; }

bool VdbExchangePanel::uploadPageActive() const { return m_pages && m_pages->currentWidget() == m_upload; }

} // namespace paleo::vdb
