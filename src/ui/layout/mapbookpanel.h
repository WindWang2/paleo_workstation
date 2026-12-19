// 层：视图
#pragma once
#include "domain/paleoexport.h"
#include <QWidget>
#include <QVector>

#include "../../workflow/mapbook.h"
#include "../../workflow/mapbookqueue.h"

class QCheckBox;
class QComboBox;
class PaleoMapExtentWidget;
class QLabel;
class QLineEdit;
class QListWidget;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QTextEdit;

// ui/layout — PaleoMapBookPanel：地图册批量参数配置面板（视图层）。
//
// 层纪律：视图只发信号，不编排也不渲染——点「开始批量导出」只发
// batchRequested()，参数由本面板的 getter 与 previewTiles() 现算（格序列是
// 纯功能层 workflow/mapbook 的活），真正的跑批在功能层
// workflow/mapbookqueue，画图在 qgis/mapbooklayout。
//
// 面板自带三件事：参数录入、进度回显（setBusy/setProgress）、失败明细回显
// （appendLog）——都是被动显示，不做任何业务判断。
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT PaleoMapBookPanel : public QWidget
{
    Q_OBJECT

  public:
    explicit PaleoMapBookPanel( QWidget *parent = nullptr );

    // ---- 参数（读侧：组装方据此拼 Request；写侧：外部把当前工区范围灌进来）----
    PaleoMapBook::Area area() const;
    void setArea( const PaleoMapBook::Area &area );
    void setMapCanvas( QWidget *canvas );
    int cols() const;
    int rows() const;
    void setGrid( int cols, int rows );
    PaleoMapBook::Order order() const;
    QString bookName() const;
    void setBookName( const QString &name );
    QString outputDir() const;
    void setOutputDir( const QString &dir );
    QString titlePattern() const;
    QString footerPattern() const;
    double dpi() const;
    PaleoMapBookQueue::Format format() const;
    bool withIndexPage() const;
    int previewLimit() const; //!< 0 = 不设上限（全部）

    // 当前参数下的格序列（纯计算，不发信号、不落盘）。
    QVector<PaleoMapBook::Tile> previewTiles( QString *error = nullptr ) const;

    // ---- 回显（被动）----
    void setBusy( bool busy );
    void setProgress( int done, int total );
    void appendLog( const QString &line );
    void clearLog();
    // P5-W7：整册交付回显——逐页状态摘要（deliverySummary）、可打开的已产出
    // 文件入口（逐页成品 + 全部目录页 + manifest，激活即发 artifactActivated；
    // 打开前的存在性/路径校验在接线层，视图不碰文件系统）。
    void setDeliveryResult( const PaleoMapBookQueue::Result &result );

  signals:
    // 视图只发信号：批量参数已配好，请功能层编排（参数走 getter/previewTiles）。
    void batchRequested();
    void cancelRequested();
    void canvasVisibilityRequested( bool visible );
    // 用户请求打开某个已导出产物（绝对路径在 Result 里登记过；接线层负责
    // 存在性校验与实际打开）。
    void artifactActivated( const QString &path );

  private:
    void buildUi();
    void onStart();
    void onCancel();
    void onPickDir();

    QLineEdit *m_book = nullptr;
    QLineEdit *m_dir = nullptr;
    PaleoMapExtentWidget *m_extent = nullptr;
    QSpinBox *m_cols = nullptr;
    QSpinBox *m_rows = nullptr;
    QComboBox *m_order = nullptr;
    QComboBox *m_format = nullptr;
    QComboBox *m_dpi = nullptr;
    QLineEdit *m_title = nullptr;
    QLineEdit *m_footer = nullptr;
    QCheckBox *m_index = nullptr;
    QSpinBox *m_preview = nullptr;
    QPushButton *m_start = nullptr;
    QPushButton *m_cancel = nullptr;
    QLabel *m_status = nullptr;
    QProgressBar *m_progress = nullptr;
    QTextEdit *m_log = nullptr;
    QLabel *m_delivery = nullptr;   // P5-W7：整册交付摘要（含装配状态）
    QListWidget *m_artifacts = nullptr; // P5-W7：已产出文件入口（键盘可操作）
};
