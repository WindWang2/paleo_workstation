// 层：视图
#pragma once

#include "../paleodialog.h"

class QEvent;
class QLabel;
class QObject;
class QPushButton;
class QScrollArea;
class QShowEvent;
class QWidget;

namespace paleo::vdb {

// 独立非模态 VDB 对话框外壳：承载单个功能页（下载页 / 上传页 / 传输记录页），
// 顶部保留统一的连接状态条、「传输记录」入口（按需显示）与「连接设置…」。
class VdbExchangeDialog : public PaleoDialog {
  Q_OBJECT
public:
  explicit VdbExchangeDialog(QWidget *page, const QString &title, bool showRecordsButton,
                             QWidget *parent = nullptr);

  void setAuthorizedDatasets(int count);
  void setConnected(bool connected, const QString &environment, const QString &loginName,
                    const QString &reason = {});
  void setBusy(bool busy, const QString &stage);
  void setTransferCount(int count);

  QScrollArea *scrollArea() const;
  QWidget *page() const;

signals:
  void shown();
  void settingsRequested();
  void recordsRequested();

protected:
  void showEvent(QShowEvent *event) override;
  bool eventFilter(QObject *watched, QEvent *event) override;

private:
  QWidget *m_page = nullptr;
  QWidget *m_content = nullptr;
  QScrollArea *m_scroll = nullptr;
  QLabel *m_connection = nullptr;
  QPushButton *m_recordsButton = nullptr;
  QPushButton *m_connectionButton = nullptr;
  int m_authorizedDatasets = 0;
};

} // namespace paleo::vdb
