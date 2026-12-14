// 层：视图
#pragma once

#include <QDialog>
#include <QString>

class QLabel;
class QPlainTextEdit;

namespace paleo::vdb {

// 预览对话框：把这一条将上传的文件（JSON 或 LAS）的开头给用户看一眼。纯展示：文本推进来。
class VdbPreviewDialog : public QDialog {
  Q_OBJECT
public:
  explicit VdbPreviewDialog(QWidget *parent = nullptr);

  // error 非空：文件生成不出来，只显示原因。
  void setFile(const QString &name, const QString &text, const QString &error = {});

private:
  QLabel *m_title = nullptr;
  QPlainTextEdit *m_text = nullptr;
};

} // namespace paleo::vdb
