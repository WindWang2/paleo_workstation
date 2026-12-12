// 层：视图
#include "vdbpreviewdialog.h"

#include "../paleotheme.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTextCursor>
#include <QVBoxLayout>

namespace paleo::vdb {

VdbPreviewDialog::VdbPreviewDialog(QWidget *parent) : QDialog(parent) {
  setObjectName(QStringLiteral("vdbPreviewDialog"));
  setWindowTitle(tr("预览将上传的文件"));
  const auto &tokens = PaleoTheme::tokens();
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(tokens.spacingMd, tokens.spacingMd, tokens.spacingMd, tokens.spacingMd);
  layout->setSpacing(tokens.spacingSm);

  m_title = new QLabel(this);
  m_title->setObjectName(QStringLiteral("vdbPreviewTitle"));
  m_title->setWordWrap(true);
  PaleoTheme::applyThemedStyleSheet(m_title, [] { return PaleoTheme::mutedCaptionStyleSheet(); });
  layout->addWidget(m_title);

  m_text = new QPlainTextEdit(this);
  m_text->setObjectName(QStringLiteral("vdbPreviewText"));
  m_text->setReadOnly(true);
  m_text->setFont(PaleoTheme::monoFont());
  layout->addWidget(m_text, 1);

  auto *buttons = new QHBoxLayout;
  buttons->addStretch(1);
  auto *close = new QPushButton(tr("关闭"), this);
  close->setObjectName(QStringLiteral("vdbPreviewClose"));
  buttons->addWidget(close);
  layout->addLayout(buttons);
  connect(close, &QPushButton::clicked, this, &QDialog::accept);
  resize(720, 560);
}

void VdbPreviewDialog::setFile(const QString &name, const QString &text, const QString &error) {
  m_title->setText(error.isEmpty() ? tr("%1 的开头（上传的就是这份文件）：").arg(name)
                                   : tr("%1 的文件生成不出来：%2").arg(name, error));
  m_text->setPlainText(error.isEmpty() ? text : QString());
  m_text->moveCursor(QTextCursor::Start);
}

} // namespace paleo::vdb
