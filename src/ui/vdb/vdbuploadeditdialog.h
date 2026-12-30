// 层：视图
#pragma once

#include "../../workflow/vdbexchangeworkflow.h"

#include "../paleodialog.h"
#include <QStringList>
#include <QVector>

class QComboBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;

namespace paleo::vdb {

// 上传清单行编辑 / 批量编辑对话框（视频 3 对齐）：
// 单条模式支持数据名称、对象类型、对象、工区、资源描述及 VDB_3 井筒/层底/级别；批量模式省略数据名称，只应用改动项。
class VdbUploadEditDialog : public PaleoDialog {
  Q_OBJECT
public:
  explicit VdbUploadEditDialog(QWidget *parent = nullptr);

  void setSingleItem(const VdbExchangeWorkflow::UploadItemInput &item, const QStringList &authorizedBots,
                     const QVector<VdbChoice> &objects, const QVector<VdbChoice> &workAreas);
  void setBatchItems(const QVector<VdbExchangeWorkflow::UploadItemInput> &items, const QStringList &authorizedBots,
                     const QVector<VdbChoice> &objects, const QVector<VdbChoice> &workAreas);

  void setObjects(const QVector<VdbChoice> &objects);
  void setWorkAreas(const QVector<VdbChoice> &workAreas);
  void showError(const QString &text);

  void applyTo(QVector<VdbExchangeWorkflow::UploadItemInput> &items, const QVector<int> &rows) const;

signals:
  void objectSearchRequested(const QString &bot, const QString &keyword);
  void workAreaSearchRequested(const QString &keyword);

private:
  void populateComboChoices(QComboBox *combo, const QVector<VdbChoice> &choices, const QString &current);

  bool m_batch = false;
  QLineEdit *m_displayName = nullptr;
  QComboBox *m_objectType = nullptr;
  QComboBox *m_objectName = nullptr;
  QComboBox *m_workArea = nullptr;
  QPlainTextEdit *m_description = nullptr;
  QLabel *m_searchError = nullptr;

  QGroupBox *m_strataGroup = nullptr;
  QLineEdit *m_wellbore = nullptr;
  QLineEdit *m_bottomMd = nullptr;
  QComboBox *m_strataLevel = nullptr;
};

} // namespace paleo::vdb
