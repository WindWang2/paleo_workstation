// 层：视图
#pragma once
#include "domain/paleoexport.h"
#include <QMap>
#include <QStringList>
#include <QVector>
#include <QWidget>

#include "domain/stratigraphicunit.h"
#include "paleo_data/stratigraphic_framework.h"

namespace paleo::strat { struct SchemeSelectorChoices; }
class SelectionContext;
class QComboBox;
class QBoxLayout;
class QHBoxLayout;
class QLabel;
class QToolButton;

struct SubIntervalLabeledChoice
{
  QString label;
  QString id;
};

// ui/subintervalselectorbar — 选取地层方案、修订和相邻地震界限之间的层段。
//
// 与 HorizonChipBar（界面编辑模式）并列：本控件只写 SelectionContext::setActiveUnit，
// 不调用 QgisLayerService::setActiveHorizon，因此不重置地图视角、编辑会话或面板布局。
// 方案 / 修订下拉把 schemeId+revision 写入 UnitSelection；超长列表可输入过滤并分页。
// 缺方案时回退工程草稿。
class PALEO_DOMAIN_UI_WELLS_EXPORT SubIntervalSelectorBar : public QWidget
{
  Q_OBJECT
  public:
    explicit SubIntervalSelectorBar( SelectionContext *selection, QWidget *parent = nullptr );

    // 用工程界面名单重建父单元选项（无 DS 方案时走 draftScheme）。
    void reloadFromBoundaries( const QStringList &orderedBoundaries,
                               const QString &schemeId = QStringLiteral( "project-default" ),
                               const QString &schemeName = QStringLiteral( "工程默认" ) );

    // 优先从工程 area-model 加载方案/修订；失败则回退 draftScheme(fallbackBoundaries)。
    void reloadFromProject( const QString &projectDir, const QStringList &fallbackBoundaries );
    void refreshProjectResults();

    // 直接注入方案快照。
    void setSchemeSnapshot( const paleo::data::StratigraphicScheme &scheme );

    // 注入各一级层段（如 "T70–T72"）下按 TWT 排好序的二级地震层位名列表。
    void setSecondaryHorizons( const QMap<QString, QStringList> &secondaryByParent );

    // 把壳侧「界限」入口（地震层位 = 地层界限）放到本条最左端并加分隔线，
    // 画布顶部不再单独占一行。
    void insertLeadingWidget( QWidget *widget );
    // 窄画布折成两行（界限+方案/修订 / 层段+状态）时为 true。
    bool isWrapped() const;
    // 嵌入固定单行工具条（如 WorkbenchContextToolbar）时禁止折成两行。
    void setAllowWrap( bool allow );

    // 测试/状态栏：当前选中的显示名；无选择时为空。
    QString currentDisplayName() const;
    paleo::strat::UnitSelection currentSelection() const { return m_current; }

  signals:
    // 用户切换分析层段后发出（与 activeUnitChanged 同步，便于状态栏一句提示）。
    void unitSelectionCommitted( const paleo::strat::UnitSelection &unit );
    // 缺界面 / 方案不完整等可读原因。
    void readinessMessage( const QString &message );

  private:
    void resizeEvent( QResizeEvent *event ) override;
    void updateWrap();
    QWidget *buildRowContainers( QHBoxLayout **secondaryLayout );
    void rebuildSchemeCombo( const paleo::strat::SchemeSelectorChoices *choices = nullptr );
    void rebuildRevisionCombo( const paleo::strat::SchemeSelectorChoices *choices = nullptr );
    void refillSchemeComboPage( bool jumpToCurrent = false );
    void refillRevisionComboPage( bool jumpToCurrent = false );
    void rebuildParentCombo();
    void rebuildSecondaryCombo();
    void buildSecondaryCombo( QWidget *row, QHBoxLayout *lay );
    void updateSchemePageChrome();
    void updateRevisionPageChrome();
    void applySelection( const paleo::strat::UnitSelection &sel, bool broadcast );
    void onSchemeChanged( int index );
    void onRevisionChanged( int index );
    void onParentChanged( int index );
    void onSecondaryChanged( int index );
    void onSchemeFilterEdited( const QString &text );
    void onRevisionFilterEdited( const QString &text );
    void syncFromContext( const paleo::strat::UnitSelection &unit );
    void applyLoadedScheme( const paleo::data::StratigraphicScheme &scheme, bool broadcast );
    bool loadSelectedScheme( bool broadcast );
    QString readinessText() const;
    void setStatusText( const QString &text );

    SelectionContext *m_selection = nullptr;
    QComboBox *m_schemeCombo = nullptr;
    QComboBox *m_revisionCombo = nullptr;
    QComboBox *m_parent = nullptr;
    QComboBox *m_secondary = nullptr;
    QLabel *m_modeLabel = nullptr;
    QLabel *m_schemeIcon = nullptr;
    QLabel *m_revisionIcon = nullptr;
    QLabel *m_schemePageLabel = nullptr;
    QLabel *m_revisionPageLabel = nullptr;
    QLabel *m_status = nullptr;
    QWidget *m_rowContainer = nullptr;
    QWidget *m_primaryRow = nullptr;
    QWidget *m_secondaryRow = nullptr;
    QWidget *m_splitSeparator = nullptr;
    QBoxLayout *m_rowLayout = nullptr;
    QToolButton *m_schemePrev = nullptr;
    QToolButton *m_schemeNext = nullptr;
    QToolButton *m_revisionPrev = nullptr;
    QToolButton *m_revisionNext = nullptr;
    paleo::data::StratigraphicScheme m_scheme;
    QVector<SubIntervalLabeledChoice> m_schemeChoices;
    QVector<SubIntervalLabeledChoice> m_revisionChoices;
    QString m_schemeFilter;
    QString m_revisionFilter;
    int m_schemePage = 0;
    int m_revisionPage = 0;
    QString m_projectDir;
    QStringList m_fallbackBoundaries;
    QMap<QString, QStringList> m_secondaryByParent;
    paleo::strat::UnitSelection m_current;
    bool m_block = false;
    bool m_fromDataService = false;
    bool m_allowWrap = true;
};
