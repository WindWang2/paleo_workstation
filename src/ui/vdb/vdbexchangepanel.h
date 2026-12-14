// 层：视图
#pragma once

#include <QWidget>

class QEvent;
class QLabel;
class QObject;
class QPushButton;
class QShowEvent;
class QStackedWidget;
class QTabBar;

namespace paleo::vdb {

class VdbDownloadPage;
class VdbTransferRecordsPage;
class VdbUploadPage;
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
  void setCatalog(const VdbCatalogSnapshot &snapshot); // 交给下载页和上传页，并记下已授权的数据集数
  // 没有工程：主按钮禁用并给出原因。工程没有大地参考时不提供“工程坐标系”这一项。
  void setProjectOpen(bool open, bool hasGeoreference = false, const QString &projectCrs = {});
  void setBusy(bool busy, const QString &stage);
  void setTransferCount(int count); // “传输记录”页签上的记录数；0 不显示
  VdbDownloadPage *downloadPage() const;
  VdbUploadPage *uploadPage() const;
  VdbTransferRecordsPage *recordsPage() const;
  bool uploadPageActive() const; // 上传页是不是当前页

signals:
  void settingsRequested();
  void shown(); // 每次显示时发出：接线层据此在第一次打开面板时才连平台
  void pageChanged(); // 真的切了页之后发出（接线层据此在上传页打开时才去读工程里能传的数据）

protected:
  void showEvent(QShowEvent *event) override;
  bool eventFilter(QObject *watched, QEvent *event) override; // 当前页要重排：面板对外的尺寸跟着变

private:
  QLabel *m_connection = nullptr;
  QPushButton *m_connectionButton = nullptr;
  QTabBar *m_tabs = nullptr;
  QStackedWidget *m_pages = nullptr;
  VdbDownloadPage *m_download = nullptr;
  VdbUploadPage *m_upload = nullptr;
  VdbTransferRecordsPage *m_records = nullptr;
  int m_authorizedDatasets = 0;
};

} // namespace paleo::vdb
