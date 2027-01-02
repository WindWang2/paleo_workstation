// 层：视图
#pragma once
#include "domain/paleoexport.h"

#include <QWidget>

class PaleoTaskService;
class QLabel;

#include "../../qgis/previewrasteranalysis.h"

#include <functional>
#include <memory>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSlider;
class QStackedWidget;
class QgsLayerTree;
class QgsLayerTreeGroup;
class QgsLayerTreeLayer;
class QgsLayerTreeModel;
class QgsLayerTreeView;
class QgsMapCanvas;
class QgsMapLayer;
class QgsRasterLayer;
class QgsVectorLayer;

// ui/datapreview/previewtocpanel — 预览图层管理（真实 QGIS QgsLayerTreeView）与符号快调。
// 私有 QgsLayerTree + QgsLayerTreeModel + QgsLayerTreeView（组、图例、拖拽排序、筛选、
// 工具条与 QGIS 默认右键菜单）+ 栅格/矢量快调 + 透明度/混合 + 图例 + PreviewStateMemory。
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT PreviewTocPanel : public QWidget
{
    Q_OBJECT
  public:
    explicit PreviewTocPanel( QWidget *parent = nullptr );
    ~PreviewTocPanel() override;
    void setTaskService(PaleoTaskService *tasks) { m_tasks = tasks; }
    void setCanvas( QgsMapCanvas *canvas );
    QgsLayerTreeView *treeView() const { return m_treeView; }
    QWidget *treeViewWidget() const;
    QgsLayerTree *layerTreeRoot() const { return m_root.get(); }

    // assetKey 非空时启用状态记忆（层名键）。
    void setAssetKey( const QString &assetKey );
    QString assetKey() const { return m_assetKey; }

    // 层注册（name 为显示名；tooltip = 源路径）。重复 add 同一层为幂等。
    // defaultVisible 是首次加入的可见位；同资产重开时按 D4.7 记忆恢复。
    void addLayer( QgsMapLayer *layer, const QString &name, const QString &sourcePath,
                   bool defaultVisible = true );
    // 同 addLayer，但置于列表底部（底图层）。
    void addLayerAtBottom( QgsMapLayer *layer, const QString &name, const QString &sourcePath );
    void removeLayer( QgsMapLayer *layer );
    void clear();
    int layerCount() const;
    QList<QgsMapLayer *> layersTopToBottom() const;
    QgsMapLayer *currentLayer() const;
    // 宿主（画布侧）可见性变化回写 UI（不加发信号，防回环）。
    void setLayerVisibleInUi( QgsMapLayer *layer, bool visible );

    // D2.4 图例（分类渲染的 category 列表）。
    struct LegendEntry
    {
      QString name;
      QColor color;
    };
    void setLegendEntries( const QVector<LegendEntry> &entries );
    int legendEntryCount() const { return m_legendEntries.size(); }

    // D4.4 分类样式回调：分支持有相色逻辑（faciesColor），面板只收集参数。
    // categorized=false → 单色（color 有效）；true → 分类（field 有效）。
    std::function<void( QgsVectorLayer *, const QString &field, bool categorized,
                        const QColor &color )>
        vectorStyleApplier;

    // 状态记忆落盘时机：显式 flush（页关闭/切换时宿主调用）+ 每次变化即存。
    void saveMemory() const;

  signals:
    void layerVisibilityChanged( QgsMapLayer *layer, bool visible );
    void layerOrderChanged( const QList<QgsMapLayer *> &layersTopToBottom );
    void layerRemoveRequested( QgsMapLayer *layer );
    void rasterStyleChanged( QgsRasterLayer *layer );
    void layerOpacityChanged( QgsMapLayer *layer, double opacity );
    void layerBlendChanged( QgsMapLayer *layer, int blendMode );
    void attributeTableRequested( QgsVectorLayer *layer ); // D7.3 全表入口
    void liveStylingRequested();

  private:
    PaleoTaskService *m_tasks = nullptr;
    quint64 m_styleGeneration = 0;
    struct RowInfo
    {
      QgsMapLayer *layer = nullptr;
      QString name;
      QString sourcePath;
      bool visible = true;
      double opacity = 1.0; // 滑杆当前值（0..1；D4.7 随资产记忆）
    };
    void rebuildList();
    void setupLayerTree( QWidget *parent, class QVBoxLayout *lay );
    QWidget *buildTreeToolbar();
    void showContextMenu( const QPoint &pos );
    void openLayerProperties( QgsMapLayer *layer );
    void queueOrderSync();
    void syncOrderFromTree();
    void applyFilter();
    bool filterGroup( QgsLayerTreeGroup *group, const QString &needle );
    void moveCurrentNode( int targetRow );
    int currentNodeIndex( int *outCount = nullptr ) const;
    RowInfo *findRow( const QgsMapLayer *layer );
    const RowInfo *findRow( const QgsMapLayer *layer ) const;
    void rebuildQuickPanel();
    void applyRasterStyle( QgsRasterLayer *rl );
    void applyVectorStyle( QgsVectorLayer *vl );
    void applyOpacityFromSlider( int value );

    QString m_assetKey;
    QList<RowInfo> m_rows; // index 0 = 顶
    QVector<LegendEntry> m_legendEntries;

    std::unique_ptr<QgsLayerTree> m_root;
    QgsLayerTreeModel *m_model = nullptr;
    QgsLayerTreeView *m_treeView = nullptr;
    QgsMapCanvas *m_canvas = nullptr;
    QLineEdit *m_filterEdit = nullptr;
    QLabel *m_listEmptyLabel = nullptr; // goal/ui-experience-polish：TOC 空态指引（PaleoEmptyStateLabel）
    bool m_orderSyncQueued = false;
    QStackedWidget *m_quickPanel = nullptr;
    QLabel *m_propsLabel = nullptr;
    QWidget *m_legendBox = nullptr;
    QLabel *m_legendContent = nullptr;

    // 栅格快调控件（当前层切换时回填）
    QComboBox *m_rampCombo = nullptr;
    QComboBox *m_stretchCombo = nullptr;
    QCheckBox *m_invertCheck = nullptr;
    QDoubleSpinBox *m_minSpin = nullptr;
    QDoubleSpinBox *m_maxSpin = nullptr;
    QSlider *m_opacitySlider = nullptr;
    QComboBox *m_blendCombo = nullptr;
    // 矢量快调控件
    QComboBox *m_fieldCombo = nullptr;
    QCheckBox *m_categorizedCheck = nullptr;
    QPushButton *m_colorBtn = nullptr;
    QPushButton *m_attrTableBtn = nullptr;
    QPushButton *m_removeBtn = nullptr;
    bool m_suppressSignals = false;
    bool m_manualRangeEdited = false; // 用户已手动改值域：异步统计回调不得覆盖
    // 上次成功套用的色带/拉伸；失败时拨回。
    int m_committedRamp = 0;
    int m_committedStretch = 0;
    bool m_committedInvert = false;
    double m_committedManualMin = 0.0;
    double m_committedManualMax = 0.0;
};
