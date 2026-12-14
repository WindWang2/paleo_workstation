// 层：视图
#pragma once

#include <QHash>
#include <QList>
#include <QStringList>
#include <QVector>
#include <QWidget>

#include "../../workflow/vdbexchangeworkflow.h"
#include "vdbconfirm.h"

class QComboBox;
class QGridLayout;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QStackedWidget;
class QTableWidget;
class QTreeWidget;

namespace paleo::vdb {

using VdbUploadEntry = VdbExchangeWorkflow::UploadItemInput; // 清单里的一条
using VdbUploadable = VdbExchangeWorkflow::Uploadable;      // 工程里“这口井的这一类数据”能不能传

// 上传页（设计 §5.4）：页头（接收软件、接收人）、左栏数据集树、右栏待上传清单、补填与修改、底部操作条。
// 纯视图：清单的增删改在这里；挑哪口井、选接收人、生成文件、上传都只发意图，由接线层（vdbpanelwiring）
// 转给编排，状态全靠外部推进来。两个实现文件：这里是页头、数据集树和状态推进；清单、补填、操作条在
// vdbuploadpage_list.cpp。
class VdbUploadPage : public QWidget {
  Q_OBJECT
public:
  explicit VdbUploadPage(QWidget *parent = nullptr);

  void setCatalog(const VdbCatalogSnapshot &snapshot); // 上传侧的数据集、可直发的目标软件、接收人名单的取得情况
  void setUploadable(const QVector<VdbUploadable> &uploadable, const QString &error = {}); // 左栏每类的可上传数量
  void addItems(const QVector<VdbUploadEntry> &items, const QStringList &notes = {}); // “从项目添加”的结果
  void setItems(const QVector<VdbUploadEntry> &items); // 重设清单（换工程后清空时传空）
  void setTransfers(const QVector<VdbTransferRecord> &records); // 上传途中：各行的阶段取自当前工程的上传记录
  void setReceivers(const QStringList &userNames); // 接收人对话框的结果
  void setConnected(bool connected);
  void setProjectOpen(bool open); // 关工程：清单和说明都不留
  void setBusy(bool busy);
  void setConfirm(const VdbConfirm &confirm);
  void finishRun(const QVector<VdbUploadResult> &results); // 一趟上传结束：清单清空，留一句结果

  QVector<VdbUploadEntry> items() const;
  QString receiverSoftware() const; // 直发目标软件的编号；空 = 常规回传
  QStringList receivers() const;

signals:
  void pickRequested();                                 // “从项目添加”
  void receiversRequested(const QStringList &current);  // “接收人…”（选了直发才有）
  void itemsChanged(const QVector<VdbUploadEntry> &items);
  void previewRequested(const VdbUploadEntry &item);     // 预览这一条将生成的文件
  // 确认之后才发（设计 §14 U6）。receiverSoftware 空 = 常规回传；receivers 是接收人用户名。
  void uploadRequested(const QVector<VdbUploadEntry> &items, const QString &receiverSoftware,
                       const QStringList &receivers);

protected:
  void showEvent(QShowEvent *event) override;
  void hideEvent(QHideEvent *event) override; // 藏起来之前回到上下排
  void resizeEvent(QResizeEvent *event) override;
  bool eventFilter(QObject *watched, QEvent *event) override;

private:
  QWidget *buildHeader();
  QWidget *buildDatasetColumn();
  QWidget *buildList(); // 清单、补填与修改、操作条（vdbuploadpage_list.cpp）
  void reflow();        // 按可用宽度决定上下排还是并排（数据集树与清单、页头、补填表单）
  void relayout(bool stacked);
  void updateDatasetTree();
  void updateReceivers();
  void updateActions();      // 各按钮能不能用、不能用的原因；缺层底的条目标红
  void confirmAndSubmit();   // 先确认，确认了才发 uploadRequested
  void rebuildRows();        // 清单变了：重画各行
  void updateRow(int row);   // 一行的文字、状态格和颜色
  void loadForm();           // 选中行变了：把选中行的值填进表单
  void applyForm();          // 把表单里的值写到选中的行
  void removeSelected();
  QList<int> selectedRows() const;
  QString blockerOf(const VdbUploadEntry &item) const; // 缺层底的原因；不缺为空
  void clearItems();

  // “井|数据集|测井文件” → 当前工程的上传记录；清单的行按它对上自己的记录。
  static QString recordKey(const QString &wellId, const QString &dataset, const QString &versionId);
  static bool isStratification(const VdbUploadEntry &item);

  VdbConfirm m_confirm;
  QVector<VdbUploadable> m_uploadable;
  QString m_uploadableError;
  QHash<QString, QString> m_datasetNames; // 平台上传目录里的名称：typeCode → typeName
  QStringList m_authorized;               // 平台授权上传的 typeCode
  VdbError m_directDeliveryError; // 平台没给出可直发的软件和接收人时的原因
  QStringList m_receivers;
  QVector<VdbUploadEntry> m_items;
  QStringList m_notes; // 进不了清单的条目的原因
  QHash<QString, VdbTransferRecord> m_records;
  QWidget *m_scrollHost = nullptr; // 外层停靠栏滚动区的可视区
  // 先按上下排摆（最窄的摆法），显示出来时再按实际可用的宽度定：面板多半开在窄停靠栏里，第一帧就该是对的。
  bool m_stacked = true;
  QGridLayout *m_grid = nullptr;
  QGridLayout *m_headerLayout = nullptr;
  QGridLayout *m_form = nullptr;
  QList<QWidget *> m_formLabels, m_formWidgets; // 补填表单的标签与输入框，按次序
  QWidget *m_datasetColumn = nullptr;
  QWidget *m_list = nullptr;
  QComboBox *m_receiverSoftware = nullptr;
  QPushButton *m_receiversButton = nullptr;
  QLabel *m_receiversLabel = nullptr;
  QTreeWidget *m_datasets = nullptr;
  QPushButton *m_add = nullptr;
  QTableWidget *m_table = nullptr;
  QStackedWidget *m_content = nullptr; // 表与空状态
  QLabel *m_empty = nullptr;
  QLineEdit *m_objectName = nullptr;
  QLineEdit *m_wellbore = nullptr;
  QLineEdit *m_workArea = nullptr;
  QLineEdit *m_bottomMd = nullptr;
  QComboBox *m_strataLevel = nullptr;
  QPushButton *m_apply = nullptr;
  QLabel *m_blocker = nullptr;
  QLabel *m_summary = nullptr;
  QLabel *m_badge = nullptr;
  QPushButton *m_remove = nullptr;
  QPushButton *m_preview = nullptr;
  QPushButton *m_submit = nullptr;
  QProgressBar *m_progress = nullptr;
};

} // namespace paleo::vdb
