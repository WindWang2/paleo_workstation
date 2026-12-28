// 层：视图
// ui/pages/dataopspanelops — D1 多选批量操作 + 右键菜单。
//   · 批量挂接目标实体选择对话框（D1.4）
//   · 批量改类型（确认 + 失败明细）（D1.5）
//   · 可回收清单对话框（软删/恢复/清空）（D1.6）
//   · 批量导出清单 CSV/JSON（D1.7）
//   · 批量打开预览（前几项进标签，超出提示）（D1.8）
//   · 上下文菜单矩阵（D1.3：单选/多选/异构选中分流）+ 单项操作
#pragma once
#include "domain/paleoexport.h"

#include "../dialogs/folderconfirm.h"

#include <QCheckBox>
#include <QClipboard>
#include <QHeaderView>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include "../paleofiledialog.h"
#include <QFormLayout>
#include <QGuiApplication>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QTableWidget>
#include <QVBoxLayout>

#include "../notifications/paleonotify.h"
#include "../paleotheme.h"
#include "dataops/dataopsexport.h"
#include "dataops/dataopsmodel.h"

namespace paleo::dataops
{

// ---- D1.4 目标实体选择对话框 --------------------------------------------------
// 单选（转义歧义）：井实体列表 + 搜索框；确认后返回 entityId。
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT EntityPickerDialog : public QDialog
{
  Q_OBJECT
public:
  explicit EntityPickerDialog(QWidget *parent = nullptr)
    : QDialog(parent)
  {
    setObjectName(QStringLiteral("entityPickerDialog"));
    setWindowTitle(tr("选择目标实体"));
    setModal(true);
    auto *lay = new QVBoxLayout(this);
    m_search = new QLineEdit(this);
    m_search->setObjectName(QStringLiteral("entityPickerSearch"));
    m_search->setPlaceholderText(tr("搜索实体名"));
    lay->addWidget(m_search);
    m_list = new QTableWidget(0, 2, this);
    m_list->setObjectName(QStringLiteral("entityPickerList"));
    m_list->setHorizontalHeaderLabels({tr("名称"), tr("类型")});
    m_list->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->verticalHeader()->setVisible(false);
    m_list->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_list->horizontalHeader()->setStretchLastSection(true);
    lay->addWidget(m_list, 1);
    auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(box, &QDialogButtonBox::accepted, this, [this] {
      if (!selectedEntityId().isEmpty()) {
        accept();
        return;
      }
      PaleoNotify::information(this, tr("选择目标实体"),
                               tr("没有可见的匹配实体。请修改搜索，或点选列表中的一行。"));
    });
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_search, &QLineEdit::textChanged, this, [this] { refilter(); });
    connect(m_list, &QTableWidget::cellDoubleClicked, this, [this](int, int) {
      if (!selectedEntityId().isEmpty())
        accept();
    });
    lay->addWidget(box);
    refilter();
  }

  // 实体全量装填（entityType 过滤 + override 显示名）。
  void loadEntities(DataCatalog *cat, const EntityOverrideStore &overrides,
                    const QString &entityType)
  {
    m_rows.clear();
    m_list->setRowCount(0);
    if (!cat)
      return;
    for (const CatalogEntity &e : cat->entities(entityType))
    {
      const QString name = overrides.displayName(e);
      const QString shown = name.isEmpty() ? e.id : name;
      const int r = m_list->rowCount();
      m_list->insertRow(r);
      auto *n = new QTableWidgetItem(shown);
      n->setData(Qt::UserRole, e.id);
      n->setFlags(n->flags() & ~Qt::ItemIsEditable);
      m_list->setItem(r, 0, n);
      auto *t = new QTableWidgetItem(e.entityType);
      t->setFlags(t->flags() & ~Qt::ItemIsEditable);
      m_list->setItem(r, 1, t);
      m_rows.append({shown, e.entityType, e.id});
    }
    if (m_list->rowCount() > 0)
      m_list->selectRow(0);
    refilter();
  }
  QString selectedEntityId() const
  {
    // 过滤只藏行：隐藏行即使仍处于选中态，也不能作为确定目标。
    for (QTableWidgetItem *it : m_list->selectedItems())
    {
      if (!it || m_list->isRowHidden(it->row()))
        continue;
      const QString id = it->data(Qt::UserRole).toString();
      if (!id.isEmpty())
        return id;
    }
    return QString();
  }

private:
  struct Row
  {
    QString name, type, id;
  };
  void refilter()
  {
    const QString needle = m_search->text().trimmed();
    const int selectedRow = m_list->currentRow();
    int firstVisible = -1;
    bool selectedVisible = false;
    for (int r = 0; r < m_list->rowCount(); ++r)
    {
      auto *name = m_list->item(r, 0);
      auto *type = m_list->item(r, 1);
      const bool hit = needle.isEmpty() ||
                       (name && name->text().contains(needle, Qt::CaseInsensitive)) ||
                       (type && type->text().contains(needle, Qt::CaseInsensitive));
      m_list->setRowHidden(r, !hit);
      if (!hit)
        continue;
      if (firstVisible < 0)
        firstVisible = r;
      if (r == selectedRow)
        selectedVisible = true;
    }
    // 当前选中被滤掉时改选第一条可见行；没有命中则清空，避免确定挂到看不见的实体。
    if (!selectedVisible)
    {
      m_list->clearSelection();
      if (firstVisible >= 0)
        m_list->selectRow(firstVisible);
    }
    if (auto *box = findChild<QDialogButtonBox *>())
      if (auto *ok = box->button(QDialogButtonBox::Ok))
      {
        const bool ready = !selectedEntityId().isEmpty();
        ok->setEnabled(ready);
        ok->setToolTip(ready ? QString()
                             : tr("没有可见的匹配实体，请修改搜索或点选一行"));
      }
  }
  QLineEdit *m_search = nullptr;
  QTableWidget *m_list = nullptr;
  QVector<Row> m_rows;
};

// ---- D1.5 批量改类型（确认 + 失败明细）----------------------------------------
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT BatchTypeDialog : public QDialog
{
  Q_OBJECT
public:
  explicit BatchTypeDialog(const QStringList &assetNames, const QStringList &typeVocab,
                           QWidget *parent = nullptr)
    : QDialog(parent)
  {
    setObjectName(QStringLiteral("batchTypeDialog"));
    setWindowTitle(tr("批量改类型"));
    setModal(true);
    auto *lay = new QVBoxLayout(this);
    auto *head = new QLabel(tr("将 %1 个资产的类型改为：").arg(assetNames.size()), this);
    lay->addWidget(head);
    m_names = new QLabel(assetNames.join(QStringLiteral("、")), this);
    m_names->setWordWrap(true);
    PaleoTheme::styleMutedCaption(m_names);
    lay->addWidget(m_names);
    m_combo = new QComboBox(this);
    m_combo->setObjectName(QStringLiteral("batchTypeCombo"));
    for (const QString &type : typeVocab)
      m_combo->addItem(PaleoFolderConfirm::folderTypeLabel(type), type);
    lay->addWidget(m_combo);
    m_note = new QLabel(this);
    m_note->setWordWrap(true);
    PaleoTheme::styleMutedCaption(m_note);
    lay->addWidget(m_note);
    auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    lay->addWidget(box);
  }
  void setNote(const QString &n) { m_note->setText(n); }
  QString chosenType() const { return m_combo->currentData().toString(); }
  int chosenIndex() const { return m_combo->currentIndex(); }

private:
  QLabel *m_names = nullptr;
  QComboBox *m_combo = nullptr;
  QLabel *m_note = nullptr;
};

// 改型失败明细对话框（D1.5 失败路径：列出未改成的资产 + 原因）。
// D.5：报告型提示走 PaleoNotify::report（ErrorHub 历史入账 + 模态全文）。
inline void showBatchFailureDetail(QWidget *parent, const QString &title,
                                   const QStringList &failures)
{
  PaleoNotify::report(parent, title,
                      QObject::tr("部分操作未完成（%1 项）：").arg(failures.size()) +
                          QLatin1Char('\n') + failures.join(QLatin1Char('\n')));
}

// ---- D1.6 可回收清单对话框（方向 30 收编：占用统计/滞留天数/物理删除）----
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT RecycleBinDialog : public QDialog
{
  Q_OBJECT
public:
  explicit RecycleBinDialog(QWidget *parent = nullptr)
    : QDialog(parent)
  {
    setObjectName(QStringLiteral("recycleBinDialog"));
    setWindowTitle(tr("可回收清单（软删资产）"));
    setModal(true);
    auto *lay = new QVBoxLayout(this);
    m_footnote = new QLabel(this);
    m_footnote->setObjectName(QStringLiteral("recycleFootnote"));
    lay->addWidget(m_footnote);
    m_table = new QTableWidget(0, 6, this);
    m_table->setObjectName(QStringLiteral("recycleBinTable"));
    m_table->setHorizontalHeaderLabels(
        {tr("名称"), tr("类型"), tr("大小"), tr("移除时间"), tr("滞留"), tr("原因")});
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_table->verticalHeader()->setVisible(false);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->horizontalHeader()->setStretchLastSection(true);
    lay->addWidget(m_table, 1);
    auto *row = new QWidget(this);
    auto *rl = new QHBoxLayout(row);
    rl->setContentsMargins(0, 0, 0, 0);
    m_restore = new QPushButton(tr("恢复选中"), row);
    m_restore->setObjectName(QStringLiteral("recycleRestoreButton"));
    m_restoreAll = new QPushButton(tr("全部恢复"), row);
    m_restoreAll->setObjectName(QStringLiteral("recycleRestoreAllButton"));
    m_purge = new QPushButton(tr("清空记录"), row);
    m_purge->setObjectName(QStringLiteral("recyclePurgeButton"));
    m_purgeSelected = new QPushButton(tr("物理删除选中…"), row);
    m_purgeSelected->setObjectName(QStringLiteral("recyclePurgeSelectedButton"));
    m_close = new QPushButton(tr("关闭"), row);
    rl->addWidget(m_restore);
    rl->addWidget(m_restoreAll);
    rl->addStretch(1);
    rl->addWidget(m_purgeSelected);
    rl->addWidget(m_purge);
    rl->addWidget(m_close);
    lay->addWidget(row);
    connect(m_restore, &QPushButton::clicked, this, [this] { emit restoreRequested(selectedIds()); });
    connect(m_restoreAll, &QPushButton::clicked, this, [this] { emit restoreAllRequested(); });
    connect(m_purge, &QPushButton::clicked, this, [this] {
      // D5.5：清空记录不可撤销（历史移除时间丢失）——显式确认并说明。
      // D.5：确认走 PaleoNotify::ask（ErrorHub 入账），不用裸 QMessageBox。
      if (PaleoNotify::ask(this, tr("清空可回收清单"),
                           tr("清空后这些软删记录将不可恢复。\n（catalog 中的资产记录不受影响）\n继续？")))
        emit purgeAllRequested();
    });
    connect(m_purgeSelected, &QPushButton::clicked, this, [this] {
      const QStringList ids = selectedIds();
      if (ids.isEmpty())
        return;
      // 物理删除 = 不可撤销的磁盘 + catalog 双清——强确认（列出后果）。
      // D.5：不可逆操作的确认同样走 PaleoNotify::ask。
      if (PaleoNotify::ask(
              this, tr("物理删除"),
              tr("将把选中的 %1 个资产从 catalog 与磁盘上彻底删除：\n"
                 "· 版本历史与链接一并清除，不可恢复；\n"
                 "· 受管文件字节被删除（外链源文件不动）；\n"
                 "· 被其他资产派生引用（血缘）的资产会被拒绝并说明。\n继续？")
                  .arg(ids.size())))
        emit purgeRequested(ids);
    });
    connect(m_close, &QPushButton::clicked, this, &QDialog::reject);
  }

  void loadEntries(const QVector<RecycleEntry> &entries)
  {
    m_table->setRowCount(0);
    const QDateTime now = QDateTime::currentDateTime();
    for (const RecycleEntry &e : entries)
    {
      const int r = m_table->rowCount();
      m_table->insertRow(r);
      auto *n = new QTableWidgetItem(e.displayName);
      n->setData(Qt::UserRole, e.assetId);
      n->setFlags(n->flags() & ~Qt::ItemIsEditable);
      m_table->setItem(r, 0, n);
      auto *t = new QTableWidgetItem(e.type);
      t->setFlags(t->flags() & ~Qt::ItemIsEditable);
      m_table->setItem(r, 1, t);
      auto *sz = new QTableWidgetItem;
      sz->setFlags(sz->flags() & ~Qt::ItemIsEditable);
      sz->setData(Qt::DisplayRole, m_sizes.value(e.assetId, qint64(-1)));
      sz->setText(sizeText(m_sizes.value(e.assetId, qint64(-1))));
      m_table->setItem(r, 2, sz);
      auto *d = new QTableWidgetItem(e.removedAt.toString(QStringLiteral("MM-dd hh:mm")));
      d->setFlags(d->flags() & ~Qt::ItemIsEditable);
      m_table->setItem(r, 3, d);
      auto *age = new QTableWidgetItem(ageText(e.removedAt, now));
      age->setFlags(age->flags() & ~Qt::ItemIsEditable);
      m_table->setItem(r, 4, age);
      auto *why = new QTableWidgetItem(e.reason);
      why->setFlags(why->flags() & ~Qt::ItemIsEditable);
      m_table->setItem(r, 5, why);
    }
    m_restore->setEnabled(m_table->rowCount() > 0);
    m_restoreAll->setEnabled(m_table->rowCount() > 0);
    updateFootnote(entries.size());
  }
  // 方向 30：软删资产的受管字节占用（assetId → bytes；无版本/全外链 = 0）。
  // 调用方在打开对话框前从 catalog 算好灌入——对话框不碰 catalog。
  void setEntrySizes(const QHash<QString, qint64> &sizes)
  {
    m_sizes = sizes;
  }
  // 物理删除依赖注入的 StorageGovernanceController；不可用时按 DESIGN.md
  // 「禁用带原因」口径禁用入口（软删恢复/清空记录不受影响）。
  void setPhysicalPurgeAvailable(bool available, const QString &reason = {})
  {
    m_purgeSelected->setEnabled(available);
    m_purgeSelected->setToolTip(available ? QString() : reason);
  }
  // 占用统计出口（测试/状态条复用）。
  qint64 totalBytes() const
  {
    qint64 t = 0;
    for (auto it = m_sizes.cbegin(); it != m_sizes.cend(); ++it)
      t += it.value();
    return t;
  }
  QStringList selectedIds() const
  {
    QStringList out;
    for (QTableWidgetItem *it : m_table->selectedItems())
    {
      const QString id = it->data(Qt::UserRole).toString();
      if (!id.isEmpty() && !out.contains(id))
        out << id;
    }
    return out;
  }

signals:
  void restoreRequested(const QStringList &assetIds); // NOLINT(readability-inconsistent-declaration-parameter-name)
  void restoreAllRequested();
  void purgeAllRequested();
  // 方向 30：物理删除（catalog + 磁盘双清，二次确认在对话框内完成）。
  void purgeRequested(const QStringList &assetIds); // NOLINT(readability-inconsistent-declaration-parameter-name)

private:
  static QString sizeText(qint64 bytes)
  {
    if (bytes < 0)
      return QObject::tr("—");
    if (bytes < 1024)
      return QObject::tr("%1 B").arg(bytes);
    if (bytes < 1024 * 1024)
      return QObject::tr("%1 KB").arg(QString::number(bytes / 1024.0, 'f', 1));
    if (bytes < 1024LL * 1024 * 1024)
      return QObject::tr("%1 MB").arg(QString::number(bytes / (1024.0 * 1024), 'f', 1));
    return QObject::tr("%1 GB").arg(QString::number(bytes / (1024.0 * 1024 * 1024), 'f', 2));
  }
  static QString ageText(const QDateTime &removedAt, const QDateTime &now)
  {
    if (!removedAt.isValid())
      return QObject::tr("—");
    const qint64 days = removedAt.daysTo(now);
    return days <= 0 ? QObject::tr("今天") : QObject::tr("%1 天").arg(days);
  }
  void updateFootnote(int count)
  {
    m_footnote->setText(count == 0
                            ? tr("清单为空。")
                            : tr("%1 项 · 受管占用 %2（外链源不计）。")
                                  .arg(count)
                                  .arg(sizeText(totalBytes())));
  }

  QHash<QString, qint64> m_sizes;
  QLabel *m_footnote = nullptr;
  QTableWidget *m_table = nullptr;
  QPushButton *m_restore = nullptr;
  QPushButton *m_restoreAll = nullptr;
  QPushButton *m_purge = nullptr;
  QPushButton *m_purgeSelected = nullptr;
  QPushButton *m_close = nullptr;
};

// ---- D1.7 批量导出清单 ---------------------------------------------------------
// 行快照 → CSV/JSON 写文件；返回写出路径（空 = 用户取消/失败）。
inline QString exportRowsToFile(QWidget *parent, const QVector<AssetRowInfo> &rows)
{
  if (rows.isEmpty())
    return QString();
  const QString base = QStringLiteral("paleo_export_%1")
                           .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_hhmmss")));
  const QString csvPath = PaleoFileDialog::getSaveFileName(
      parent, QObject::tr("导出清单（CSV）"), base + QStringLiteral(".csv"),
      QObject::tr("CSV 清单 (*.csv);;JSON 清单 (*.json)"));
  if (csvPath.isEmpty())
    return QString();
  const bool json = csvPath.endsWith(QLatin1String(".json"), Qt::CaseInsensitive);
  ExportFields f; // 全字段（路径/类型/版本/归属 + 标签/大小/时间）
  const QByteArray content =
      json ? exportJson(rows, f) : exportCsv(rows, f).toUtf8();
  if (!writeExportFile(csvPath, content))
  {
    // D.5：写入失败走统一错误通道（ErrorHub 入账），不用裸 QMessageBox。
    PaleoNotify::warning(parent, QObject::tr("导出失败"),
                         QObject::tr("无法写入文件：%1").arg(csvPath));
    return QString();
  }
  return csvPath;
}

// ---- D1.8 批量打开预览 ---------------------------------------------------------
// 前 maxTabs 项逐个发 assetActivated（标签由壳开）；超出 → 提示条文本。
// 返回 (openedIds, overflowCount)。
inline QPair<QStringList, int> batchOpenPreviewPlan(const QStringList &assetIds,
                                                    int maxTabs = 8)
{
  QStringList open;
  for (const QString &id : assetIds)
  {
    if (open.size() >= maxTabs)
      break;
    open << id;
  }
  return {open, assetIds.size() - open.size()};
}

// ---- D1.3 上下文菜单矩阵 -------------------------------------------------------
// 单资产 / 多资产 / 异构（资产+实体）/ 实体 四态的菜单构造。
// 返回动作 key 列表（供测试断言菜单面）；key → 调用方接线。
struct ContextMenuSpec
{
  bool hasAssets = false;
  bool hasEntities = false;
  int assetCount = 0;
  int entityCount = 0;
  bool singleAssetUnresolved = false; // 单选且该资产有未决链接
  bool singleAssetResolved = false;   // 单选且有已决链接
  bool singleAssetIsHorizon = false;  // 单选且是层位散点资产（网格化入口）
  bool singleAssetIsTops = false;     // 单选且是井分层资产（方向 32 编辑入口）
  bool singleAssetIsImage = false;    // 单选且是图片井附件（方向 79 锚深编辑）
  bool hasRecycleEntries = false;
};

inline QStringList contextMenuActions(const ContextMenuSpec &spec)
{
  QStringList acts;
  if (spec.assetCount == 0 && spec.entityCount == 0)
    return acts;
  if (spec.hasAssets)
  {
    // 资产面（mixed 时给公共子集——资产操作；实体专属操作不给）。
    acts << QStringLiteral("openPreview");
    if (spec.assetCount == 1 && !spec.hasEntities)
      acts << QStringLiteral("renameAsset"); // 数据对象自定义名称（单选资产）
    if (spec.assetCount == 1)
      acts << QStringLiteral("showVersions"); // 方向 30：版本对比/回滚入口
    if (spec.singleAssetIsHorizon)
      acts << QStringLiteral("gridHorizon"); // goal/gridding-surface-ops：层位网格化
    if (spec.singleAssetIsTops)
      acts << QStringLiteral("editTops"); // 方向 32：分层表编辑器
    if (spec.singleAssetIsImage)
      acts << QStringLiteral("editDepthAnchor"); // 方向 79：锚深后补编辑
    if (spec.assetCount > 1)
      acts << QStringLiteral("openPreviewAll");
    if (spec.singleAssetUnresolved || spec.assetCount > 1)
      acts << QStringLiteral("attachToEntity");
    if (spec.singleAssetResolved)
      acts << QStringLiteral("detachLink") << QStringLiteral("setPrimary")
           << QStringLiteral("editRole");
    if (spec.singleAssetResolved || spec.assetCount > 1)
      acts << QStringLiteral("transferLink");
    acts << QStringLiteral("addTag") << QStringLiteral("changeType");
    if (spec.assetCount > 1)
      acts << QStringLiteral("exportManifest") << QStringLiteral("removeSoft");
    acts << QStringLiteral("removeFromCatalog"); // 索引级删除：只删数据对象，文件一律不动
    acts << QStringLiteral("showInFolder");
    if (spec.assetCount == 1)
      acts << QStringLiteral("openExternal"); // 单资产：系统程序打开原件
  }
  if (spec.hasEntities && !spec.hasAssets)
  {
    acts << QStringLiteral("renameEntity") << QStringLiteral("editCoords")
         << QStringLiteral("deleteEntity");
  }
  else if (spec.hasEntities && spec.hasAssets)
  {
    acts << QStringLiteral("focusEntities");
  }
  acts << QStringLiteral("selectAll") << QStringLiteral("invertSelection");
  if (spec.hasRecycleEntries)
    acts << QStringLiteral("showRecycleBin");
  return acts;
}

} // namespace paleo::dataops

namespace paleo::dataops {
// ---- D4.7 挂接角色编辑 ------------------------------------------------------------
// 词表来自 roleRegistry（工程自定义可扩）。应用 = 新角色链接 addLink +
// 旧链接保留（catalog 无删除/更新 API——确认对话框明示不可撤销，D5.5）。
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT RoleEditDialog : public QDialog
{
  Q_OBJECT
public:
  explicit RoleEditDialog(QWidget *parent = nullptr)
    : QDialog(parent)
  {
    setObjectName(QStringLiteral("roleEditDialog"));
    setWindowTitle(tr("编辑挂接角色"));
    setModal(true);
    auto *lay = new QVBoxLayout(this);
    m_info = new QLabel(this);
    m_info->setWordWrap(true);
    lay->addWidget(m_info);
    m_combo = new QComboBox(this);
    m_combo->setObjectName(QStringLiteral("roleEditCombo"));
    lay->addWidget(m_combo);
    m_warn = new QLabel(this);
    m_warn->setObjectName(QStringLiteral("roleEditWarn"));
    m_warn->setWordWrap(true);
    PaleoTheme::applyThemedStyleSheet(m_warn, [] {
      return QStringLiteral("color: %1;").arg(PaleoTheme::tokens().warningText.name().toUpper());
    });
    lay->addWidget(m_warn);
    auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    lay->addWidget(box);
  }
  void loadRole(const QString &role, const QStringList &vocab)
  {
    m_old = role;
    m_combo->clear();
    m_combo->addItems(vocab);
    const int idx = m_combo->findText(role);
    if (idx >= 0)
      m_combo->setCurrentIndex(idx);
    m_info->setText(tr("当前角色：%1").arg(role));
    m_warn->setText(tr("注意：角色变更会新增一条新角色关联；旧角色关联保留"
                       "（目录暂无链接删除接口）。此操作不可撤销。"));
  }
  QString oldRole() const { return m_old; }
  QString newRole() const { return m_combo->currentText(); }

private:
  QLabel *m_info = nullptr;
  QComboBox *m_combo = nullptr;
  QLabel *m_warn = nullptr;
  QString m_old;
};

} // namespace paleo::dataops
