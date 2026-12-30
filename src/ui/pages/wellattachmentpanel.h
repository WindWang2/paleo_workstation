// 层：视图
#pragma once
#include "domain/paleoexport.h"
#include "../paleodialog.h"
#include <QHash>
#include <QPixmap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

#include "../../workflow/wellattachmentops.h"

class QComboBox;
class QLabel;
class QPushButton;
class QTableWidget;
class QTableWidgetItem;
class DataCatalog;
class PaleoTaskService;
namespace paleo::dataops
{
class RecycleBin;
}

// ui/pages/wellattachmentpanel — 井附件管理面板（方向 79）：按井列
// core/lab_analysis 照片清单（缩略图/文件名/锚深/来源/角色/版本/状态），
// 未锚定照片如实列「未锚定」——正是后补编辑的入口面。锚深行内编辑 +
// 对话框编辑共用 workflow/wellattachmentops 的校验（非法输入拒收列因，
// 状态行出 reasonText 文案）；清除/移除是显式按钮（清锚有确认）。移除 =
// 软删意图信号回属主（DataListPanel 的命令栈 + 可回收清单——版本级
// catalog 操作，磁盘文件不动）。
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT WellAttachmentPanel : public PaleoDialog
{
  Q_OBJECT
  public:
    // cat 只读 + mutator（锚深就地更新，与 DataListPanel 直改 catalog 同
    // 口径）；recycle 只用于过滤已软删行（移除执行归属主）。
    // 工程目录不在这里缓存：换工程会原地 open 同一 catalog，refresh 每次
    // 读 cat->projectDir()。
    WellAttachmentPanel(DataCatalog *cat,
                        const paleo::dataops::RecycleBin *recycle,
                        QWidget *parent = nullptr);
    ~WellAttachmentPanel() override;

    // 属主指定井（树「岩心照片 (N)」双击跳转）；不重载已选井。
    void setWell(const QString &wellId);
    void refresh();
    // catalog 对象换成另一个时改绑（原地 open 不必调用）。指针不变则空操作。
    void setCatalog(DataCatalog *cat);

    // #773：缩略图后台解码的任务服务（PaleoTaskService 专用 workerPool，
    // ≤4 线程 + 退出排空 + 面板先亡取消在途解码）。无服务宿主（测试壳）
    // 回落 QtConcurrent 全局池（paleo::tasks::pool 的既有口径）。
    void setTaskService(PaleoTaskService *service);

  signals:
    // 软删意图（属主走 BatchRemoveCmd——可撤销、共享可回收清单）。
    void removeRequested(const QStringList &assetIds);

  private:
    void buildUi();
    void reloadWells();
    void applyCellEdit(int row, QTableWidgetItem *item, const QString &text);
    void openEditorForRow(int row);          // 预览 + 深度输入对话框
    void clearAnchorForRow(int row);
    void removeSelected();
    void setStatus(const QString &text, bool success); // 空串 = 清
    void syncRowButtons();

    // D.4：缩略图缓存键（path|size|mtime——文件被替换即换键重解码）与
    // 后台解码落地。refresh 由 catalog.changed 触发（任何 catalog 变更、
    // 每次锚深落库都会走到），无缓存 + 同步解码会让附件多的井整体卡顿。
    static QString thumbnailKey(const QString &path);
    void decodeThumbnails(const QVector<QPair<QString, QString>> &jobs); // (键, 路径)
    void applyThumbnailBatch(const QHash<QString, QPixmap> &decoded);

    enum class StatusTone { Clear, Success, Error };

    DataCatalog *m_cat = nullptr;
    const paleo::dataops::RecycleBin *m_recycle = nullptr;
    PaleoTaskService *m_taskService = nullptr;
    QVector<paleo::WellAttachmentRow> m_rows;
    QComboBox *m_wellBox = nullptr;
    QTableWidget *m_table = nullptr;
    QLabel *m_status = nullptr;
    StatusTone m_statusTone = StatusTone::Clear;
    QPushButton *m_editBtn = nullptr;
    QPushButton *m_clearBtn = nullptr;
    QPushButton *m_removeBtn = nullptr;
    bool m_updating = false; // 程序化刷新期间屏蔽 itemChanged 回声
    QHash<QString, QPixmap> m_thumbCache; // 缩略图缓存（GUI 线程专用）
    QSet<QString> m_thumbPending;         // 已排队未落地的键（防同批重复解码）
};
