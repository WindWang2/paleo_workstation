// 层：视图
#pragma once
#include "domain/paleoexport.h"

#include "domain/faultset.h"
#include "services/paleotask.h"
#include "services/seismictaskservice.h"
#include <QComboBox>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QPointer>
#include <QProgressBar>
#include <QSlider>
#include <QToolButton>
#include <memory>

#include "services/seismictaskservice.h"
#include "ui/seismicsection/seismicsectioncanvas.h"

class DataCatalog;
class QCheckBox;
class QDialog;
class QTableWidget;
class QUndoStack;
struct PaleoUndoTarget;

namespace paleo::fault {
class FaultInterpretationController;
}
namespace paleo::workspace {
class ViewLinkageHub;
}

namespace seismic {

class SeismicPickPanel;
class SeismicAttrPanel;
class InversionPanel;
struct InversionPanelParams;
class SeismicSectionAgentDisplay;

// 剖面书签（D2.12）：命名线号 + 视口范围，QSettings 按体身份持久化
struct SectionBookmark {
    QString name;
    int modeIndex = 0;          // 0=IL 1=XL 2=Time 3=任意线
    int sliceValue = 0;
    SectionViewState view;
};

class PALEO_DOMAIN_UI_SEISMIC_EXPORT SeismicSectionDockWidget : public QDockWidget {
    Q_OBJECT

public:
    explicit SeismicSectionDockWidget(QWidget *parent = nullptr);
    explicit SeismicSectionDockWidget(const QString &title, QWidget *parent = nullptr);
    ~SeismicSectionDockWidget() override;

    SeismicSectionCanvas *canvas() const { return m_canvas; }
    // 工作区原生视图内容控件（实现 IPaleoView；脱离 QDockWidget 提升后仍可定位与归位）。
    QWidget *contentWidget() const { return m_contentWidget; }
    // 内容视图接入多视图联动总线（光标 / 定位 / 层位上下文）；nullptr = 不联动。
    void setLinkageHub(paleo::workspace::ViewLinkageHub *hub);
    // 总线在场且当前剖面带道坐标：图上光标由总线按道坐标投影，旧的控制器通道让位。
    bool followsMapCursorViaHub() const;
    // 工作台壳内坐标读数归统一状态栏：隐藏自带底栏，仅在有任务进度时露出进度条。
    void setEmbeddedStatusBarVisible(bool visible);
    bool isEmbeddedStatusBarVisible() const { return m_embeddedStatusBarVisible; }
    // L2：Agent 显示接缝对象（构造即装配；视图层 adapter 经此读写主剖面）。
    SeismicSectionAgentDisplay *agentDisplay() const { return m_agentDisplay; }

    // Direct data feed
    void setSectionData(const SgySliceImage &image,
                        float sampleIntervalMs = 2.0f,
                        double startSampleMs = 0.0f,
                        const std::vector<float> &columnDistancesM = {},
                        const std::vector<glm::dvec2> &mapCoords = {});

    void setTimeOriginMs(double value) { m_timeOriginMs = value; }
    double timeOriginMs() const { return m_timeOriginMs; }
    void setTaskService(SeismicTaskService *service) {
      m_taskService = service;
    }
    [[nodiscard]] SeismicTaskService *taskService() const {
      return m_taskService;
    }
    void refreshWellOverlay(const std::vector<SectionWellInfo> &wells);
    bool hasRoute() const { return !m_route.empty(); }
    const std::vector<glm::dvec2> &currentRoute() const { return m_route; }
    const std::vector<glm::ivec2> &currentPathPoints() const { return m_lastPathPoints; }
    SgySliceType currentSliceType() const { return m_sliceType; }
    int currentSliceIndex() const { return m_sliceIndex; }
    QString currentSectionTitle() const;
    QString currentSourcePath() const;
    void setWells(const std::vector<SectionWellInfo> &wells);
    void setTimeDepthModel(const TimeDepthModel &model);
    void setLineTitle(const QString &title);
    // 清除已提交的剖面路线（地图连线语义）：hasRoute() 复归 false，
    // 「保存剖面新版本」随之失效；画布图像保留至下一次提取。
    void clearRoute();

    // Volume binding and extraction
    void setVolume(std::shared_ptr<const SgyVolume> volume);
    [[nodiscard]] std::shared_ptr<const SgyVolume> volume() const { return m_volume; }
    void setSectionMode(int modeIndex);
    void extractSliceAsync(SgySliceType type, int index);

    // Asynchronous background extraction of arbitrary or well section path
    void extractSectionFromVolumeAsync(
        std::shared_ptr<const SgyVolume> volume,
        const std::vector<glm::ivec2> &pathPoints,
        const QString &lineTitle = QString(),
        const std::vector<glm::dvec2> &mapPolyline = {},
        const std::vector<SectionWellInfo> &candidateWells = {},const QStringList &selectedWellIds = {},
        const paleo::document::InterpretationSelection *selection=nullptr);
    void invalidateInterpretation();

    // D2.12 书签列表（测试与外部驱动用）
    QList<SectionBookmark> bookmarks() const { return m_bookmarks; }
    void addBookmark(const QString &name);   // 存当前线号+视口
    void removeBookmark(int index);
    void applyBookmark(int index);

    // ---- D5 井震与任意线 ----
    void setCandidateWells(const std::vector<SectionWellInfo> &wells); // D5.3/D5.7 候选井（地图链路外亦可注入）
    std::vector<SectionWellInfo> candidateWells() const { return m_candidateWells; }
    QStringList selectedWellIds() const { return m_selectedWellIds; }
    void showArbitraryLineEditor();                    // D5.1 多段折线路径编辑器
    void showWellSideTrace();                          // D5.6 井旁道小图（最近井）
    void computeSyntheticOverlays();                   // D5.4
    void showHorizonConnections();

    // ---- D4 解释工具 ----
    const SeismicInterpretationSession &interpretationSession() const { return m_session; }
    SeismicInterpretationSession &mutableSession();            // undo 命令写入口
    void refreshInterpretationOverlay();                       // 会话 → 画布叠加+面板
    QString sessionFilePath() const;
    void setInterpretationCatalog(DataCatalog *catalog, const QString &assetId,
                                  const QString &versionId, const QString &outputDir);
    // #226：登记上下文读数（壳级测试断言接线与切工程跟随；生产不读）。
    DataCatalog *interpretationCatalog() const { return m_catalog; }
    QString interpretationAssetId() const { return m_catalogAssetId; }
    QString interpretationOutputDir() const { return m_interpretationDir; }
    // #236：工程边界复位——清解释会话/可登记属性结果/在途扫描与预览/书签
    // 下拉（换工程后旧工程的一切解释态不得残留）。
    void resetInterpretationState();
    // 画布拾取 → 解析测线号入会话（undo 可撤销）
    void addPickFromCanvas(int traceCol, double twtMs);
    void addPicks(const QList<SeismicPick> &picks);   // 批量（追踪结果）
    void removePick(int id);
    void renamePickHorizon(int id, const QString &newName);
    void addFaultFromCanvas(const QVector<QPair<double, double>> &points);
    // goal/fault-interpretation：注入编排器后，剖面断层拾取改走 FaultSet
    // （undo 入编排器栈、落工程存储）；未注入时保持旧会话伴生文件路径。
    void setFaultController(paleo::fault::FaultInterpretationController *controller);
    paleo::fault::FaultInterpretationController *faultController() const {
        return m_faultController;
    }
    // 断面与当前剖面的交线。点列由功能层算好，dock 只转给画布。
    void setFaultSurfaceCut(const SeismicSectionCanvas::FaultSurfaceCutDisplay &cut);
    // 当前剖面的断层定位身份：IL/XL 切片 → 线号；任意线 → m_lastPathPoints
    // 点串（同路径重提取可复现）；时间切片/无剖面 → false。
    bool currentFaultSection(paleo::fault::FaultSectionRef *out) const;
    bool saveInterpretationSession(QString *error = nullptr);
    // 最近一次会话落盘失败（写短或 commit）。成功保存或工程边界复位后为 false。
    bool hasUnsavedInterpretation() const { return m_interpretationUnsaved; }
    // #1390：换体遇到未写上拾取时的询问 seam（nullptr = 模态；offscreen 无 seam 放行）。
    using VolumeSwitchAsk =
        std::function<int(const QString &title, const QString &text)>;
    void setVolumeSwitchAskForTesting(const VolumeSwitchAsk &ask) { m_volumeSwitchAsk = ask; }
    bool loadInterpretationSession(QString *error = nullptr);
    QString registerCurrentHorizonAsset(QString *error = nullptr);
    QString registerCurrentFaultAsset(QString *error = nullptr);

    // ---- goal/seismic-attributes 属性计算 ----
    SeismicAttrPanel *attrPanel() const { return m_attrPanel; }
    // 面板意图 → 当前剖面的属性任务（进度/取消/叠加回填在此编排）
    void computeAttributeOnCurrentSection(
        SeismicTaskService::SeismicAttrKind kind,
        const SeismicTaskService::SeismicAttrParams &params);
    // 最近一次成功结果 → catalog 派生资产（登记上下文同解释登记注入）
    QString registerCurrentAttributeAsset(QString *error = nullptr);

    // ---- goal/attr-volume 属性体化扫描 ----
    // 时间切片扫描（IL×XL 地理栅格）：完成即登记 DERIVED + 发层树声明；
    // 属性体扫描（SATV）：完成即登记 + 静默预览任务喂 3D 体视。
    void computeTimeSliceAttribute(
        SeismicTaskService::SeismicAttrKind kind,
        const SeismicTaskService::SeismicAttrParams &params, int sampleIndex);
    void computeAttributeVolume(
        SeismicTaskService::SeismicAttrKind kind,
        const SeismicTaskService::SeismicAttrParams &params);
    // 扫描产物目录：解释目录优先；未注入时 <sgy>.attrs 伴生目录（会话
    // 伴生文件同先例）。空 = 无体可写（服务侧如实拒绝体扫描）。
    QString attrScanOutputDir() const;

    // goal/seismic-inversion：最近井 AC×DEN+时深+井旁道 → 子波（DERIVED 登记）；
    // 反演任务（InversionWorkflow 三段式，PaleoTaskService 通道）。
    InversionPanel *inversionPanel() const { return m_invPanel; }
    void extractWaveletFromNearestWell();
    void runInversion(const InversionPanelParams &params);
    void setTrackSeedPick(int pickId) { m_trackSeedPick = pickId; }
    void setTrackOptions(const SeismicTrackOptions &opt) { m_trackOptions = opt; }
    void runTracking();                                // D4.2 种子追踪（异步）
    void cancelTracking();                             // 取消在途追踪
    bool trackingActive() const { return m_trackTask != nullptr; }
    const SeismicTrackReport &lastTrackReport() const { return m_lastTrackReport; }

    // ---- goal/horizon-3d 层位 3D 体传播 ----
    enum class PropagationReadiness { Ready, NoVolume, NotInlineSection, NoSeeds };
    // 入口可用性 + 禁用原因（面板 reason tooltip / 测试断言用）
    PropagationReadiness propagationReadiness(QString *reason = nullptr) const;
    void runVolumePropagation();                       // 种子剖面沿 IL 全体扩散（异步）
    void cancelVolumePropagation();                    // 取消在途传播
    bool propagationActive() const { return m_propTask != nullptr; }

    SeismicPickPanel *pickPanel() const { return m_pickPanel; }
    // #748：剖面/拾取共用的解释撤销栈（主窗口撤销组按焦点切换）。
    QUndoStack *undoStack() const { return m_undoStack; }
    QUndoStack *interpretationNativeUndoStack() const;
    PaleoUndoTarget interpretationUndoTarget();
    void setInterpretationReadOnly(bool readOnly);
    bool isInterpretationReadOnly() const { return m_interpretationReadOnly; }
    void setPickMode(SectionPickMode mode);

signals:
    void interpretationUndoScopeChanged();
    void interpretationUndoStateChanged();
  void setupRequested();
  void sectionExtractionFinished(bool success, const QString &message);
  void pointClickedOnMap(double x, double y);
  // goal/horizon-autotrack — 追踪任务终态（ok=false：取消/失败；报告经
  // lastTrackReport()/面板覆盖率行取）
  void trackingFinished(bool ok);
  // goal/horizon-3d — 体传播任务终态（ok=true：资产已登记/可上图）
  void propagationFinished(bool ok);
  // goal/horizon-autotrack — 层位资产登记产出可上图声明（app 装配接
  // QgisLayerService::declare）
  void horizonLayerDeclared(const LayerDeclaration &decl);
  // goal/attr-volume — 时间切片属性登记完成（诚实栅格 URI，可开可上图）；
  // 属性体 3D 预览取数完成（服务线程烘焙好的三槽切片 + 堆叠层，app 直接
  // 喂视口）。ok=false 时 message 带人话原因（扫描/登记/预览取数失败）。
  void timeSliceAttrLayerReady(const LayerDeclaration &decl);
  void attrVolumeReady(const seismic::SeismicTaskService::AttributeVolumePreview &preview,
                       bool ok, const QString &message);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
    void onZoomChanged(double zoom);
    void onTraceHovered(int traceIndex, double twtMs, double depthM, float amplitude, double mapX, double mapY);
    void onExportSnapshot();
    void onSectionModeChanged(int modeIndex);
    void onSliceSliderChanged(int value);
    void onTraceClicked(int traceIndex, double twtMs, double depthM, float amplitude, double mapX, double mapY);
    void onCopyImage();
    void onPrintImage();

private:
    // #989：sectionExtractionFinished 由 dock 自己发出——异步回调经守卫
    // 指针只调本方法，不替本组件伪发信号。
    void notifySectionExtractionFinished(bool success, const QString &message)
    {
      emit sectionExtractionFinished(success, message);
    }
    void updateWellTrajectories(const std::vector<SectionWellInfo> &projected,
                                const std::vector<double> &distances);
    // 候选井按当前剖面几何投影（任意线用 m_route/m_distances，IL/XL 用画布
    // 列坐标）；无有效剖面几何（时间切片/未加载/无坐标）时返回空。
    std::vector<SectionWellInfo> projectedCandidateWells() const;
    void setupUi();
    void setupHorizonOverlayControl(QWidget *toolbar);
    void setupDisplayBar(QWidget *parent);          // D2.x 显示控制行
    void showTraceHeaderCard(int traceIndex);       // D2.11
    void updateCompareSlice();                      // D2.10 卷帘 B 图提取
    void saveBookmarksToSettings() const;           // D2.12
    void loadBookmarksFromSettings();
    QString volumeSettingsKey() const;

    QPointer<QWidget> m_contentWidget;
    QWidget *createWorkbenchContentWidget();
    SeismicSectionCanvas *m_canvas = nullptr;
    // ---- L2 Agent 显示接缝（实现在 seismicsectiondock_agentdisplay.cpp）----
    friend class SeismicSectionAgentDisplay;
    SeismicSectionAgentDisplay *m_agentDisplay = nullptr;
    void agentDisplayInstall();
    void agentDisplayOnSliceRequest(SgySliceType type, int index, quint64 request);
    void agentDisplayBeforeContentReplace();
    void agentDisplayOnContentLoaded(quint64 request);
    void agentDisplayOnContentFailed(quint64 request, const QString &error);
    void agentDisplayOnVolumeChanged();
    void agentDisplayOnVolumeInstalled(); // m_volume 赋值后：登记来源文件装载基线
    void agentDisplayOnBookmarkApplied();
    // L2：下一次 extractSliceAsync 的 per-request 读取限额（Agent 取片写入、取片即消费；
    // 0 = 既有合同）
    qint64 m_nextSliceLimit = 0;
    QPointer<QToolButton> m_horizonOverlayToggle;
    QPointer<QToolButton> m_secondaryHorizonToggle;
    bool m_horizonVisibilityChosen = false;
    bool m_sliceIncludeSecondary = false;
    bool m_secondaryFetchAttempted = false;
    std::shared_ptr<const SgyVolume> m_volume;
    bool m_wellTraceBusy = false; // PW-100：井旁道异步提取在途
    // 井旁道单线提取在途任务（SeismicTaskService 通道，#773）：退出/销毁时
    // 取消——归还并发闸，排队/在飞读取受 PaleoTaskService shutdown 排空。
    QPointer<PaleoTask> m_wellTraceTask;
    // IL/XL/Time 切片在途任务（SeismicTaskService 通道）：同型同号去抖 +
    // 新请求 requestCancel 顶替旧在途（被顶替的读取在逐线检查点退出，
    // 不再占并发闸）。完成回调按「世代号+请求号」守卫丢弃陈旧结果。
    QPointer<PaleoTask> m_sliceTask;
    SgySliceType m_sliceType = SgySliceType::Inline;
    int m_sliceIndex = -1;
    quint64 m_sliceRequest = 0;
    SeismicTaskService *m_taskService = nullptr;
    QPointer<PaleoTask> m_extraction;
    quint64 m_generation = 0;
    double m_timeOriginMs = 0;
    std::vector<glm::dvec2> m_route;
    std::vector<float> m_distances;

    // Toolbar widgets
    QLabel *m_lblTitle = nullptr;
    QComboBox *m_cboSectionMode = nullptr;
    QWidget *m_sliceGroup = nullptr;
    QLabel *m_lblSliceIndex = nullptr;
    QSlider *m_sliderSlice = nullptr;
    QSpinBox *m_spinSlice = nullptr;
    QLabel *m_lblTimeMs = nullptr;

    QToolButton *m_btnZoomIn = nullptr;
    QToolButton *m_btnZoomOut = nullptr;
    QToolButton *m_btnFit = nullptr;
    QToolButton *m_btnReset = nullptr;
    QToolButton *m_btnUnitToggle = nullptr;
    QComboBox *m_cboColorMap = nullptr;
    QSlider *m_sliderGain = nullptr;
    QDoubleSpinBox *m_spinGain = nullptr;
    QToolButton *m_btnWellOptions = nullptr;
    QToolButton *m_btnExport = nullptr;
    QToolButton *m_btnCopy = nullptr;               // D2.13
    QToolButton *m_btnPrint = nullptr;              // D2.13

    // D2.x 显示控制行
    QComboBox *m_cboDisplayMode = nullptr;          // D2.2
    QCheckBox *m_chkInvert = nullptr;               // D2.8
    QDoubleSpinBox *m_spinThreshold = nullptr;      // D2.3
    QToolButton *m_btnPolarity = nullptr;           // D2.3
    QToolButton *m_btnAgc = nullptr;                // D2.4
    QSpinBox *m_spinAgcWindow = nullptr;            // D2.4
    QToolButton *m_btnGainCurve = nullptr;          // D2.4
    QDoubleSpinBox *m_spinVExag = nullptr;          // D2.7
    QToolButton *m_btnDualScale = nullptr;          // D2.5
    QToolButton *m_btnCurtain = nullptr;            // D2.10
    QToolButton *m_btnPickMode = nullptr;           // D4.1
    QToolButton *m_btnFaultMode = nullptr;          // D4.4
    QSlider *m_sliderCurtain = nullptr;             // D2.10
    QComboBox *m_cboBookmark = nullptr;             // D2.12
    QToolButton *m_btnBookmarkAdd = nullptr;        // D2.12
    QToolButton *m_btnBookmarkDel = nullptr;        // D2.12

    // Status bar widgets
    QWidget *m_statusBarRow = nullptr;
    bool m_embeddedStatusBarVisible = true;
    void syncStatusBarRow();
    QLabel *m_lblCoordinates = nullptr;
    QProgressBar *m_progressBar = nullptr;

    // D2.11 道头卡（非模态）
    QPointer<QDialog> m_traceCard;
    QPointer<QTableWidget> m_traceCardTable;

    // D2.12 书签
    QList<SectionBookmark> m_bookmarks;
    // 换线/换模式触发的异步重提取会在到达回调里 fitToWindow 复位视口——
    // 书签/定位的目标视口先暂存，提取完成后重放（同线不重提取则直接应用）。
    SectionViewState m_pendingViewReplay;
    bool m_hasPendingViewReplay = false;

    // D2.10 卷帘 B 图提取状态（同一切片通道，独立在途任务 + 请求号守卫）
    QPointer<PaleoTask> m_compareTask;
    quint64 m_compareRequest = 0;

    // ---- D5 ----
    std::vector<SectionWellInfo> m_candidateWells;
    QStringList m_selectedWellIds;

    // ---- D4 解释 ----
    SeismicInterpretationSession m_session;
    QUndoStack *m_undoStack = nullptr;
    void cancelPendingInterpretation();
    bool m_interpretationReadOnly = false;
    bool m_interpretationUnsaved = false;
    VolumeSwitchAsk m_volumeSwitchAsk; // #1390 换体询问 seam
    quint64 m_interpretationEpoch = 0;
    SeismicPickPanel *m_pickPanel = nullptr;
    paleo::fault::FaultInterpretationController *m_faultController = nullptr;
    std::vector<glm::ivec2> m_lastPathPoints; // 任意线剖面身份（IL/XL 点串）
    void refreshFaultStickOverlay();          // FaultSet 棒 → 画布（按当前剖面过滤）
    SgySliceImage m_lastSlice;                 // 追踪原料（最近一次剖面提取）
    int m_trackSeedPick = -1;
    SeismicTrackOptions m_trackOptions;
    QPointer<PaleoTask> m_trackTask;           // goal/horizon-autotrack 异步追踪
    SeismicTrackReport m_lastTrackReport;
    QPointer<PaleoTask> m_propTask;            // goal/horizon-3d 异步体传播
    DataCatalog *m_catalog = nullptr;          // 资产登记上下文（app 层注入）
    QString m_catalogAssetId;
    QString m_catalogVersionId;
    QString m_interpretationDir;
    void setupInterpretationUi(QWidget *parent);

    // ---- goal/seismic-attributes ----
    SeismicAttrPanel *m_attrPanel = nullptr;
    InversionPanel *m_invPanel = nullptr;
    QToolButton *m_btnAttr = nullptr;
    QPointer<PaleoTask> m_attrTask;
    // goal/attr-volume：3D 预览静默任务 + 世代号（新预览顶替旧预览——
    // 陈旧属性体不得迟到覆盖 3D 视口）
    QPointer<PaleoTask> m_attrPreviewTask;
    quint64 m_attrPreviewGen = 0;
    // goal/seismic-inversion：在途反演任务 + 世代号（陈旧发布丢弃）+ 最近子波
    QPointer<PaleoTask> m_invTask;
    quint64 m_invGeneration = 0;
    SeismicTaskService::SeismicAttrResult m_lastAttrResult;
    SeismicTaskService::SeismicAttrParams m_lastAttrParams;
    QString m_lastAttrSourcePath;
    void setupAttrPanelUi(QWidget *parent);
    void setupInversionPanelUi(QWidget *parent);
};

} // namespace seismic
