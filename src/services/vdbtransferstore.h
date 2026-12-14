// 层：数据
#pragma once

#include <QObject>
#include <QString>
#include <QVector>

#include <functional>

#include "../domain/vdbtypes.h"

class QJsonObject;
class QTimer;

class DataCatalog;

namespace paleo::vdb {

// 传输记录：工程内 .paleo/vdb_transfers.json，原子写入（QSaveFile），参照 ImportLedger 的写法。
// 只能在工程线程（界面线程）使用。票据永不写入。
class VdbTransferStore : public QObject {
  Q_OBJECT
public:
  explicit VdbTransferStore(QObject *parent = nullptr);
  ~VdbTransferStore() override;

  // 打开时按设计 §7 把停在中间阶段的记录归位。文件缺失或损坏都当空表打开，损坏留一条警告。
  // 成功返回 None；换工程前 pending writes 无法落盘、catalog/path 前置不满足时返回结构化 VdbError。
  VdbError open(DataCatalog *catalog);
  void close(); // 关之前把待写的内容落盘
  bool isOpen() const;

  QString add(VdbTransferRecord record); // 分配 id 与时间，进待写队列，返回 id
  const VdbTransferRecord *find(const QString &id) const; // 指针在下一次增改前有效
  void update(const QString &id, const std::function<void(VdbTransferRecord &)> &change);
  QVector<VdbTransferRecord> records() const;
  bool flush(); // 立即落盘。工程关闭前调用；失败返回 false 并留警告

signals:
  void changed(); // 每次增改之后发出，先于落盘；界面据此刷新

protected:
  virtual bool backupCorruptFile(); // 测试子类可注入备份失败；生产仍走同一路径
  virtual bool writeNow(); // 测试子类覆写计数/注入写失败；生产仍走同一路径

private:
  void scheduleWrite();

  QVector<VdbTransferRecord> m_records;
  QString m_path;
  bool m_open = false;
  bool m_dirty = false;
  bool m_needsBackup = false; // 装载时发现损坏/未知值；首次覆盖前保全原字节
  QTimer *m_writeTimer;
};

// JSON 与记录互转。公开出来给测试和 PR-D 的上传编排用。ok 为 false 表示未知枚举等不可识别字段。
QJsonObject vdbTransferToJson(const VdbTransferRecord &record);
VdbTransferRecord vdbTransferFromJson(const QJsonObject &json, bool *ok = nullptr);

} // namespace paleo::vdb
