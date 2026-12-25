// 层：视图
#include "vdbpreviewdialog.h"
#include "../paleotheme.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QVBoxLayout>

namespace paleo::vdb {

VdbPreviewDialog::VdbPreviewDialog(QWidget *parent) : QDialog(parent) {
  setWindowTitle(tr("本地文件预览"));
  resize(780, 500);

  auto *root = new QVBoxLayout(this);
  root->setContentsMargins(PaleoTheme::tokens().spacingMd, PaleoTheme::tokens().spacingMd,
                           PaleoTheme::tokens().spacingMd, PaleoTheme::tokens().spacingMd);
  root->setSpacing(PaleoTheme::tokens().spacingSm);

  m_banner = new QLabel(this);
  m_banner->setObjectName(QStringLiteral("vdbPreviewFailureBanner"));
  m_banner->setWordWrap(true);
  m_banner->setVisible(false);
  PaleoTheme::applyThemedStyleSheet(m_banner, [] {
    const auto &t = PaleoTheme::tokens();
    return QStringLiteral("QLabel { color: %1; font-weight: 600; }").arg(t.error.name().toUpper());
  });
  root->addWidget(m_banner);

  m_title = new QLabel(this);
  m_title->setObjectName(QStringLiteral("vdbPreviewTitle"));
  m_title->setFont(PaleoTheme::bodyFont(PaleoTheme::tokens().titlePt));
  root->addWidget(m_title);

  auto *splitter = new QSplitter(Qt::Horizontal, this);
  m_fileList = new QListWidget(splitter);
  m_fileList->setObjectName(QStringLiteral("vdbPreviewFileList"));
  m_text = new QPlainTextEdit(splitter);
  m_text->setObjectName(QStringLiteral("vdbPreviewContent"));
  m_text->setReadOnly(true);
  m_text->setFont(PaleoTheme::monoFont());
  splitter->addWidget(m_fileList);
  splitter->addWidget(m_text);
  splitter->setStretchFactor(0, 1);
  splitter->setStretchFactor(1, 3);
  root->addWidget(splitter, 1);

  auto *buttons = new QHBoxLayout;
  buttons->setContentsMargins(0, 0, 0, 0);
  auto *close = new QPushButton(tr("关闭"), this);
  close->setAutoDefault(false);
  close->setDefault(false);
  buttons->addStretch(1);
  buttons->addWidget(close);
  root->addLayout(buttons);

  connect(m_fileList, &QListWidget::currentRowChanged, this, &VdbPreviewDialog::showFileAt);
  connect(close, &QPushButton::clicked, this, &QDialog::accept);
}

void VdbPreviewDialog::setFile(const QString &name, const QString &text, const QString &error) {
  VdbPreviewFile entry;
  entry.name = name;
  entry.fileName = name;
  entry.content = text;
  entry.error = error;
  entry.ok = error.isEmpty();
  setFiles({entry});
}

void VdbPreviewDialog::setFiles(const QVector<VdbPreviewFile> &files) {
  m_files = files;
  const QSignalBlocker blocker(m_fileList);
  m_fileList->clear();

  QStringList failedNames;
  for (const VdbPreviewFile &file : files) {
    const QString label = !file.fileName.isEmpty() ? file.fileName : file.name;
    auto *item = new QListWidgetItem(file.ok ? label : tr("[失败] %1").arg(label), m_fileList);
    if (!file.ok) {
      failedNames.append(label);
      PaleoTheme::setItemTextColor(item, PaleoTheme::ItemTextColor::Error);
    }
  }
  if (failedNames.isEmpty()) {
    m_banner->setVisible(false);
  } else {
    m_banner->setVisible(true);
    m_banner->setText(tr("以下 %1 个文件无法预览：%2").arg(failedNames.size()).arg(failedNames.join(QStringLiteral("、"))));
  }

  m_fileList->setVisible(files.size() > 1);
  if (!files.isEmpty()) {
    m_fileList->setCurrentRow(0);
    showFileAt(0);
  } else {
    m_title->clear();
    m_text->clear();
  }
}

void VdbPreviewDialog::showFileAt(int row) {
  if (row < 0 || row >= m_files.size()) return;
  const VdbPreviewFile &file = m_files.at(row);
  const QString titleName = !file.fileName.isEmpty() ? file.fileName : file.name;
  m_title->setText(file.ok ? titleName : tr("%1 — 无法预览").arg(titleName));
  m_text->setPlainText(file.ok ? file.content : file.error);
}

} // namespace paleo::vdb
