// 层：视图
#pragma once

#include "../../domain/vdbtypes.h"

#include "../paleodialog.h"
#include <QString>
#include <QVector>

class QLabel;
class QListWidget;
class QPlainTextEdit;

namespace paleo::vdb {

// 本地文件预览对话框（视频 3 对齐）：支持单条及多条预览，顶部失败提示条 + 左侧文件列表 + 右侧等宽内容。
class VdbPreviewDialog : public PaleoDialog {
  Q_OBJECT
public:
  explicit VdbPreviewDialog(QWidget *parent = nullptr);

  void setFile(const QString &name, const QString &text, const QString &error = {});
  void setFiles(const QVector<VdbPreviewFile> &files);

private:
  void showFileAt(int row);

  QLabel *m_banner = nullptr;
  QLabel *m_title = nullptr;
  QListWidget *m_fileList = nullptr;
  QPlainTextEdit *m_text = nullptr;
  QVector<VdbPreviewFile> m_files;
};

} // namespace paleo::vdb
