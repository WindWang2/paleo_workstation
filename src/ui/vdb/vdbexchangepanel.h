// 层：视图
#pragma once

#include <QWidget>

class QLabel;
class QPushButton;
class QShowEvent;
class QStackedWidget;
class QTabBar;

namespace paleo::vdb {

class VdbDownloadPage;
struct VdbCatalogSnapshot;

// VDB 数据交换面板（设计 §5.1、§5.2）：顶部连接条、三个页签、宽幅内容区。
// 纯视图：只发意图、只显示别人推进来的状态；不创建工作流、引擎、存储，也不向编排拉数据
// （把编排的状态推进来是接线层 vdbpanelwiring 的事）。
class VdbExchangePanel : public QWidget {
  Q_OBJECT
public:
  explicit VdbExchangePanel(QWidget *parent = nullptr);

  void showDownloadPage();
  // connected 为 false 时显示“未连接”和排查提示；reason 非空时换成它（平台给的失败原因，不弹窗，设计 §8）。
  void setConnected(bool connected, const QString &environment, const QString &loginName,
                    const QString &reason = {});
  void setCatalog(const VdbCatalogSnapshot &snapshot); // 交给下载页，并记下已授权的数据集数
  // 没有工程：主按钮禁用并给出原因。工程没有大地参考时不提供“工程坐标系”这一项。
  void setProjectOpen(bool open, bool hasGeoreference = false, const QString &projectCrs = {});
  void setBusy(bool busy, const QString &stage);
  VdbDownloadPage *downloadPage() const;

signals:
  void settingsRequested();
  void shown(); // 每次显示时发出：接线层据此在第一次打开面板时才连平台

protected:
  void showEvent(QShowEvent *event) override;

private:
  QLabel *m_connection = nullptr;
  QPushButton *m_connectionButton = nullptr;
  QTabBar *m_tabs = nullptr;
  QStackedWidget *m_pages = nullptr;
  VdbDownloadPage *m_download = nullptr;
  QWidget *m_upload = nullptr;   // 上传页，PR-D 实装；本期是占位的只读空状态页
  QWidget *m_records = nullptr; // 传输记录页，PR-D 实装；本期是占位的只读空状态页
  int m_authorizedDatasets = 0;
};

} // namespace paleo::vdb
