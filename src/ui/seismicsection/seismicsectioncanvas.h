// 层：视图
#pragma once
#include "domain/paleoexport.h"

#include <QWidget>
#include <QImage>
#include <vector>
#include <glm/glm.hpp>

#include "domain/faultset.h"
#include "domain/seismic/nicestep.h"
#include "domain/seismic/sectionwellprojector.h"
#include "domain/seismic/seismicsectionobject.h"
#include "domain/seismic/sgyvolume.h"
#include "domain/seismic/timedepthmodel.h"
#include "services/seismictaskservice.h"
#include "seismiccolormap.h"

class QToolButton;

namespace seismic {

// SectionColorMapType 8 档预设 + SampleColorMap 移到 seismiccolormap.h——
// 连井剖面井间缝共用同一 LUT（2026-10-11 井间缝色标对齐剖面）。

// 显示三模（D2.2）：密度 / wiggle 变面积 / 混合
enum class SectionDisplayMode {
    Density = 0,   // 变面积密度
    WiggleVA = 1,  // 波形变面积（正相位涂黑）
    Mixed = 2      // 密度淡显 + 波形叠加
};

enum class SectionVerticalUnit {
    TwoWayTimeMs = 0,  // TWT (ms)
    DepthMeters = 1    // Depth (m)
};

enum class SectionOrientation {
    Vertical = 0,   // Inline, Crossline, Arbitrary line (X: traces/dist, Y: TWT ms / depth m)
    TimeSlice = 1   // Horizontal time slice (X: Crosslines, Y: Inlines, Constant TWT ms)
};

// 增益曲线控制点（D2.4）：TWT → 增益倍数，分段线性
struct SectionGainNode {
    double twtMs = 0.0;
    double gain = 1.0;
};

// D4.1 解释拾取模式：无 / 种子拾取 / 断层线绘制 / 特殊点位标注 / 区间标注框选
enum class SectionPickMode {
    None = 0,
    Seed = 1,        // 点击放层位种子点
    Fault = 2,       // 拖拽画断层折线
    PointMarker = 3, // 点击添加剖面特殊点位标注
    ZoneBox = 4      // 拖拽框选剖面区间/异常带标注
};

// D4.1 剖面身份（列号 → 测线号换算；IL 剖面列=XL 轴，XL 剖面列=IL 轴）
struct SectionRef
{
    SgySliceType type = SgySliceType::Inline;
    int index = 0;
    int colMin = 0;
    int colMax = 0;
    // #147：列轴 = 体的实际线号表（步长可 >1）；空 → colMin+col。换算走 sectionaxis.h。
    std::vector<int> colLines;
    // #146：剖面首样 TWT（记录延迟）；样点 ↔ TWT 换算基准。
    double t0Ms = 0.0;
    bool valid = false;
};

// 剖面书签快照（D2.12）：线号 + 视口范围，canvas 与 dock 间往返
struct SectionViewState {
    double zoomX = 1.0;
    double zoomY = 1.0;
    double panX = 0.0;
    double panY = 0.0;
};

class PALEO_DOMAIN_UI_SEISMIC_EXPORT SeismicSectionCanvas : public QWidget {
    Q_OBJECT

public:
    explicit SeismicSectionCanvas(QWidget *parent = nullptr);
    ~SeismicSectionCanvas() override = default;

    // Data feed
    void setSectionData(const SgySliceImage &image,
                        float sampleIntervalMs = 2.0f,
                        double startSampleMs = 0.0f,
                        const std::vector<float> &columnDistancesM = {},
                        const std::vector<glm::dvec2> &mapCoords = {});

    void setTimeSliceData(const SgySliceImage &image,
                          double twtMs,
                          int inlineMin, int inlineMax,
                          int xlineMin, int xlineMax);

    // 瓦片渐进时间片（wave/seismic-engine-deep 主线2）：begin 建立全网格
    // NaN 底图并适应窗口；append 只重绘该瓦片区域（分块贴图，不整图重建）；
    // finish 以完整图整体替换但不重置用户视口。
    // 与 setTimeSliceData 的取舍：paged 后端冷缓存首见走瓦片流（引擎焦点
    // 优先，先出中心再补边角）；直读/热缓存路径一次性整图更省。
    void beginTimeSliceTiled(int xlineCount, int inlineCount, double twtMs,
                             int inlineMin, int inlineMax, int xlineMin, int xlineMax);
    void appendTimeSliceTile(const SgySliceImage &tile, int x, int y);
    void finishTimeSliceTiled(const SgySliceImage &full);

    void setOrientation(SectionOrientation orientation);
    SectionOrientation orientation() const { return m_orientation; }

    double currentTimeMs() const { return m_currentTimeMs; }
    int inlineMin() const { return m_inlineMin; }
    int inlineMax() const { return m_inlineMax; }
    int xlineMin() const { return m_xlineMin; }
    int xlineMax() const { return m_xlineMax; }

    void clearData();
    void setHorizonOverlays(const SectionHorizons& horizons);
    const SectionHorizons& horizonOverlays()const{return m_horizons;}
    void setHorizonOverlaysVisible(bool visible);
    bool horizonOverlaysVisible()const{return m_horizonsVisible;}
    void setSecondaryHorizonsVisible(bool visible);
    bool secondaryHorizonsVisible()const{return m_secondaryHorizonsVisible;}
    void setShowStrataBands(bool show);
    bool showStrataBands() const { return m_showStrataBands; }
    void setStrataBandAlpha(double alpha);
    double strataBandAlpha() const { return m_strataBandAlpha; }
    bool hasData() const { return m_traces > 0 && m_samples > 0; }

    // D2.14：空数据/无效线号的原因态（无数据时的占位文案）
    void setNoDataReason(const QString &reason);
    QString noDataReason() const { return m_noDataReason; }

    // ---- D5 井震与任意线 ----
    // 井轨迹（顶/底剖面位置对；空 = 垂直简化）。
    // goal/well-trajectory：vertices 非空（≥2）时按测斜折线画，优先于两点简化。
    struct TrajVertex
    {
        double tracePos = 0.0; // 折线顶点的剖面横向位置（trace 分数）
        double twtMs = 0.0;
    };
    struct WellTrajectory
    {
        QString wellId;
        double topTracePos = 0.0;
        double bottomTracePos = 0.0;
        double topTwtMs = 0.0;
        double bottomTwtMs = 0.0;
        std::vector<TrajVertex> vertices; // 测斜站逐点投影（空 = 无测斜）
    };
    void setWellTrajectories(const std::vector<WellTrajectory> &traj);
    const std::vector<WellTrajectory> &wellTrajectories() const { return m_wellTrajectories; }

    // 合成记录 overlay（每井一份；ok=false 时画降级原因注记）
    struct SyntheticOverlay
    {
        QString wellId;
        bool ok = false;
        QString reason;
        std::vector<double> twtMs;
        std::vector<float> amplitude;
    };
    void setSyntheticOverlays(const std::vector<SyntheticOverlay> &overlays);

    // 多井开关：>0 时只显示离剖面最近的 N 口井（D5.7）
    void setMaxVisibleWells(int n);
    int maxVisibleWells() const { return m_maxVisibleWells; }

    // ---- D4 解释 ----
    void setPickMode(SectionPickMode mode);
    SectionPickMode pickMode() const { return m_pickMode; }
    void syncCornerAnnotationState(bool visible, bool readOnly, bool pointActive, bool zoneActive);
    // 测试断言面：断层折线草稿点数（0 = 无草稿）——释放键收笔/清理契约
    // 用（L3.12：任意释放键都不留草稿）。
    int faultDraftPointCount() const
    {
        return static_cast<int>(m_faultDraft.size());
    }
    void setSectionRef(const SectionRef &ref) { m_sectionRef = ref; }
    SectionRef sectionRef() const { return m_sectionRef; }
    // 叠加数据（画布只画不存——会话模型在 dock）
    void setPickOverlays(const QList<SeismicPick> &picks, const QList<SeismicFaultSegment> &faults);
    // 测试/联动断言面：当前叠加的拾取点（undo/redo 画布同步契约用）
    const QList<SeismicPick> &pickOverlays() const { return m_pickOverlays; }

    // ---- goal/fault-interpretation：FaultSet 断层棒回显 ----
    // 剖面身份（IL/XL/任意线）由 dock 侧解析并过滤，画布只画点列；
    // highlighted = 该棒所属断层在 SelectionContext 联动中被选中。
    struct FaultStickDisplay
    {
        QVector<QPair<double, double>> points; // (traceFrac 0..1, twtMs 或 depth)
        // 棒纵向域：Depth 棒绘制时经时深模型换算回 TWT 再走统一映射；
        // UI 轴单位（verticalUnit）只是刻度显示，不决定棒域。
        paleo::fault::VerticalDomain verticalDomain = paleo::fault::VerticalDomain::TwtMs;
        bool highlighted = false;
    };
    void setFaultStickOverlays(const QVector<FaultStickDisplay> &sticks);
    // 测试/联动断言面：当前叠加的 FaultSet 棒（含高亮位）
    const QVector<FaultStickDisplay> &faultStickOverlays() const { return m_faultStickOverlays; }

    // 断面与当前剖面的交线（非拾取剖面）。点列是 (traceFrac, 纵向样值)。
    // 琥珀色虚线：派生交线待复核，和拾取棒 #E53935 分开。
    struct FaultSurfaceCutDisplay
    {
        QVector<QPair<double, double>> points;
        bool visible = true;
    };
    void setFaultSurfaceCut(const FaultSurfaceCutDisplay &cut);
    const FaultSurfaceCutDisplay &faultSurfaceCut() const { return m_faultSurfaceCut; }

    // ---- 剖面一级对象点位/区间标注、相交线与平面位置联动叠加 ----
    struct SectionPointMarkerDisplay
    {
        QString id;
        QString name;
        QString category;
        double traceFrac = 0.0;
        double twtMs = 0.0;
        QColor color;
        bool selected = false;
        bool visible = true;
        paleo::seismicobj::MarkerSymbolShape symbolShape =
            paleo::seismicobj::MarkerSymbolShape::Diamond;
        QString note;
    };
    struct SectionZoneDisplay
    {
        QString id;
        QString name;
        QString category;
        double startFrac = 0.0;
        double endFrac = 0.0;
        double topTwtMs = qQNaN();
        double bottomTwtMs = qQNaN();
        QColor color;
        QString note;
        bool selected = false;
        bool visible = true;
    };
    struct SectionIntersectionDisplay
    {
        QString otherSectionId;
        QString label;
        double traceFrac = 0.0;
        double otherFrac = 0.0;
        QString tieSummary;
    };
    void setPointMarkerOverlays(const QVector<SectionPointMarkerDisplay> &markers);
    const QVector<SectionPointMarkerDisplay> &pointMarkerOverlays() const { return m_pointMarkerOverlays; }
    void setZoneOverlays(const QVector<SectionZoneDisplay> &zones);
    const QVector<SectionZoneDisplay> &zoneOverlays() const { return m_zoneOverlays; }
    void setIntersectionOverlays(const QVector<SectionIntersectionDisplay> &intersections);
    const QVector<SectionIntersectionDisplay> &intersectionOverlays() const { return m_intersectionOverlays; }
    void setMapSyncCursor(bool visible, double traceFrac);
    bool mapSyncCursorVisible() const { return m_mapSyncCursorVisible; }
    double mapSyncTraceFrac() const { return m_mapSyncTraceFrac; }
    void centerOnTraceFrac(double traceFrac, double twtMs = qQNaN());

    // Wells and calibration
    void setWells(const std::vector<SectionWellInfo> &wells);
    const std::vector<SectionWellInfo>& wells() const { return m_wells; }
    void setTimeDepthModel(const TimeDepthModel &model);
    const TimeDepthModel& timeDepthModel() const { return m_tdModel; }

    // Visualization parameters
    void setColorMap(SectionColorMapType type);
    SectionColorMapType colorMap() const { return m_colorMap; }

    void setColorMapInverted(bool inverted);      // D2.8 反转
    bool colorMapInverted() const { return m_cmapInverted; }

    void setDisplayMode(SectionDisplayMode mode); // D2.2 显示三模
    SectionDisplayMode displayMode() const { return m_displayMode; }

    void setGain(float gain);
    float gain() const { return m_gain; }

    void setContrast(float contrast);
    float contrast() const { return m_contrast; }

    void setAmplitudeThreshold(float threshold);  // D2.3 密度阈值（0=不裁）
    float amplitudeThreshold() const { return m_threshold; }

    void setPolarityInverted(bool inverted);      // D2.3 极性
    bool polarityInverted() const { return m_polarityInverted; }

    void setAgcEnabled(bool enabled, int windowMs); // D2.4 AGC
    bool agcEnabled() const { return m_agcEnabled; }
    int agcWindowMs() const { return m_agcWindowMs; }

    void setGainCurve(const std::vector<SectionGainNode> &nodes); // D2.4 手动增益曲线
    std::vector<SectionGainNode> gainCurve() const { return m_gainCurve; }

    void setVerticalUnit(SectionVerticalUnit unit);
    SectionVerticalUnit verticalUnit() const { return m_vertUnit; }

    void setDualScaleEnabled(bool enabled);       // D2.5 双刻度（TWT+深度）
    bool dualScaleEnabled() const { return m_dualScale; }

    void setShowWells(bool show);
    bool showWells() const { return m_showWells; }

    void setShowFormationTops(bool show);
    bool showFormationTops() const { return m_showTops; }

    void setShowWellCurves(bool show);
    bool showWellCurves() const { return m_showCurves; }

    void setShowAmplitude(bool show);
    bool showAmplitude() const { return m_showAmplitude; }
    void setShowFaults(bool show);
    bool showFaults() const { return m_showFaults; }
    void setShowPointMarkers(bool show);
    bool showPointMarkers() const { return m_showPointMarkers; }
    void setShowZoneAnnotations(bool show);
    bool showZoneAnnotations() const { return m_showZoneAnnotations; }
    void setShowIntersections(bool show);
    bool showIntersections() const { return m_showIntersections; }

    void setBufferDistanceM(double bufferM);
    double bufferDistanceM() const { return m_bufferDistanceM; }

    // Navigation and scaling
    void zoomIn();
    void zoomOut();
    void resetZoom();
    void fitToWindow();

    double zoomX() const { return m_zoomX; }
    double zoomY() const { return m_zoomY; }

    void setVerticalExaggeration(double factor);  // D2.7 纵向拉伸
    double verticalExaggeration() const { return m_vExag; }

    // D2.12 书签：视口状态存取
    SectionViewState viewState() const;
    void setViewState(const SectionViewState &state);

    // 直接设定缩放/平移（测试与外部驱动；zy<0 时保持当前纵横向比）
    void setZoom(double zx, double zy = -1.0);
    void panBy(int dx, int dy);

    // D2.10 卷帘对比：B 剖面 + 分割位置（0..1，画布横向比例）
    void setCompareData(const SgySliceImage &image, const QString &label);
    void setCompareEnabled(bool enabled);
    bool compareEnabled() const { return m_compareEnabled; }
    void setCurtainPos(double frac);
    double curtainPos() const { return m_curtainPos; }
    QString compareLabel() const { return m_compareLabel; }

    // goal/seismic-attributes 属性叠加层：与剖面逐位同几何的半透明色层
    // （画布只画不存——状态归 dock/面板）。attr 尺寸与当前剖面不一致时忽略
    // 并告警（换剖面几何变化时自动清除防错位）。上色走当前色标 LUT，值域
    // 用 attr 自带 valueMin/valueMax 归一（NaN=透明）。
    void setAttrOverlay(const SgySliceImage &attr);
    void setAttrOverlayAlpha(double alpha);
    void clearAttrOverlay();
    bool hasAttrOverlay() const { return !m_attrImage.isNull(); }
    double attrOverlayAlpha() const { return m_attrAlpha; }

    // goal/property-modeling：层段属性叠加。几何必须与当前剖面逐道逐样一致
    // （IJK 投影由功能层做完再送进来）。NaN = 透明，不盖地震底图。
    void setZoneOverlay(const SgySliceImage &zone);
    void setZoneOverlayAlpha(double alpha);
    void clearZoneOverlay();
    bool hasZoneOverlay() const { return !m_zoneImage.isNull(); }
    double zoneOverlayAlpha() const { return m_zoneAlpha; }

    // D2.9 导出：当前画布（图像+坐标轴+色标）按倍率渲染成 PNG
    bool exportPng(const QString &filePath, double scale = 2.0);

    // D2.13 打印/复制
    QImage grabCanvasImage(double scale = 1.0);

    // D2.4 显示值查询（AGC/增益曲线/极性已应用；NaN=缺失）——读数与测试用
    float displayValueAt(int traceIdx, int sampleIdx) const { return displayValue(traceIdx, sampleIdx); }

    // ---- L2 Agent 显示接缝（typed 批量应用 / 只读投影；实现在 seismicsectioncanvas_agent.cpp）----
    // 显示修订：任何显示状态变化（参数/视窗/数据）都推进；宿主据此签发 state_token。
    quint64 displayRevision() const { return m_displayRevision; }
    // 绘制修订：只计真实经事件循环送达的 QEvent::Paint（update() 排队不算上屏）。
    // 仅供测试/取证观测"是否真的上屏"，不参与任何归属或回执判定。
    quint64 paintRevision() const { return m_paintRevision; }
    double panX() const { return m_panX; }
    double panY() const { return m_panY; }
    // 逻辑视口矩形（画布坐标，含左右标尺边距）；零尺寸/未布局时宽高 ≤ 1。
    QRect logicalViewport() const { return viewportRect(); }
    // 一次 patch 恰一次显示缓冲/纹理重建（外部已按真实范围校验；越界返回 false 零变更）。
    // deferRebuild=true 只落字段（紧随其后的 setSectionData 会按新参数重建）。
    bool applyRenderBatch(int colorMap, bool colorMapInverted, int displayMode, float contrast,
                          float threshold, bool deferRebuild);
    bool applyGainBatch(float gain, bool polarityInverted, bool agcEnabled, int agcWindowMs,
                        const std::vector<SectionGainNode> &gainCurve, bool deferRebuild);
    // 耦合视窗组（zoom/pan/纵向拉伸）单次提交：不经 vExag 二次缩放。
    // nativeRange=false：与用户缩放路径（滚轮/捏合/setZoom/setViewState）同口径，zoom 钳
    // [0.12, 64]。nativeRange=true：与原生 fitToWindow 同口径不钳（原生 fit 的 zoomX = 宽/道
    // 可远超 64）；供 fit 请求与归还原值使用——基线值本就是画布上真实存在过的值。
    void applyViewportBatch(double zoomX, double zoomY, double panX, double panY,
                            double verticalExaggeration, bool nativeRange = false);

    // Geometry queries
    int traceCount() const { return m_traces; }
    int sampleCount() const { return m_samples; }
    double totalDistanceM() const;
    double sampleIntervalMs() const { return m_dtMs; }
    double startSampleMs() const { return m_t0Ms; }
    const std::vector<glm::dvec2> &mapCoords() const { return m_mapCoords; }

    // Coordinates conversion
    double traceToPixelX(double trace) const;
    double timeToPixelY(double twtMs) const;
    double inlineToPixelY(double inlineNo) const;
    double pixelToTrace(double px) const;
    double pixelToTime(double py) const;
    double pixelToInline(double py) const;

signals:
    void horizonOverlaysChanged();
    void traceHovered(int traceIndex, double twtMs, double depthM, float amplitude, double mapX, double mapY);
    void traceHoverLeft();
    void traceClicked(int traceIndex, double twtMs, double depthM, float amplitude, double mapX, double mapY);
    void zoomChanged(double zoomFactor);
    // 键盘 PgUp/PgDn 请求切片步进（±1）；切片索引归 dock 的滑杆所有。
    void sliceStepRequested(int delta);
    // D2.10 卷帘拖动（状态栏读数用）
    void curtainMoved(double frac);
    // D4.1/D4.4：拾取（列号+TWT；IL/XL 由 dock 经 SectionRef 解析）/ 断层折线
    void pickPlaced(int traceCol, double twtMs);
    void faultDrawn(const QVector<QPair<double, double>> &points); // (traceFrac, twtMs)
    void pointMarkerPlaced(int traceCol, double traceFrac, double twtMs, double depthM, double mapX, double mapY);
    void pointMarkerClicked(const QString &markerId);
    void pointMarkerMoved(const QString &markerId, double traceFrac, double twtMs,
                          double depthM, double mapX, double mapY);
    void pointMarkerContextRequested(const QString &markerId, const QPoint &globalPos);
    void blankContextRequested(double traceFrac, double twtMs, double depthM,
                               double mapX, double mapY, const QPoint &globalPos);
    void cornerPointModeToggled(bool active);
    void cornerZoneModeToggled(bool active);
    void zoneAnnotationPlaced(double startFrac, double endFrac,
                              double topTwtMs, double bottomTwtMs);
    void zoneAnnotationClicked(const QString &zoneId);
    void intersectionLineClicked(const QString &otherSectionId, double otherFrac);
    // L2：用户在画布上的原生导航（滚轮/拖动/双击/方向键/+-）——宿主据此把视窗组
    // 移交用户；Agent 的批量应用与书签重放不经本信号。
    void userViewportTouched();

protected:
    bool event(QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    struct WellPinLabel {
        int wellIndex;
        double pinX;
        QRectF badge;
        QString name, text;
    };
    // L2：显示修订推进（每个状态变化路径调用；与 update() 同处）。
    void touchDisplay() { ++m_displayRevision; }
    // L2：批量应用后的统一重建（render/gain 组共用；实现在 seismicsectioncanvas_agent.cpp）
    void rebuildDisplayBatch();
    void paintMapSyncCursor(QPainter &p, const QRect &vp) const;
    void paintZoneOverlays(QPainter &p, const QRect &vp) const;
    void paintIntersectionOverlays(QPainter &p, const QRect &vp) const;
    void paintZoneDraft(QPainter &p, const QRect &vp) const;
    void paintPointMarkers(QPainter &p, const QRect &vp) const;
    void initCornerAnnotationBar();
    void repositionCornerAnnotationBar();
    QWidget *m_cornerBar = nullptr;
    QToolButton *m_cornerPointBtn = nullptr;
    QToolButton *m_cornerZoneBtn = nullptr;
    quint64 m_displayRevision = 0;
    quint64 m_paintRevision = 0;
    QVector<WellPinLabel> wellPinLabels() const;
    void paintWellPins(QPainter &p);
    void paintWellTracks(QPainter& painter,const SectionWellInfo& well,const QRect& viewport,double x);
    void paintWellPath(QPainter& painter,const SectionWellInfo& well,const QRect& viewport,double x);
    void paintHorizonOverlays(QPainter& painter,const QRect& viewport);
    SectionHorizons m_horizons;
    bool m_horizonsVisible=false;
    bool m_secondaryHorizonsVisible=false;
    bool m_showStrataBands = true;
    double m_strataBandAlpha = 0.22;
    void rebuildImage();
    // 把 m_slice.values 的 [x0,x0+w)×[y0+h) 区域按当前色标/增益写入
    // m_cachedImage（瓦片流与整图重建共用一条上色路径）。
    void paintValueRegion(int x0, int y0, int w, int h);
    // D2.2 wiggle 变面积渲染（值取自显示缓冲）
    void paintWiggleOverlay(QPainter &p, const QRect &vp, double alpha);
    // D2.6 LOD 抽稀：深度放大/缩小时按步长抽行渲染（min/max 保幅）
    const QImage &lodImage() const;
    bool needsLod() const; // PW-095
    // D2.4 AGC/增益曲线后的显示值（hover 读数仍用原始值）
    float displayValue(int traceIdx, int sampleIdx) const;
    void rebuildDisplayValues();
    // D2.8 256 档 LUT（colormap + 反转）
    void rebuildColorLut();
    // goal/seismic-attributes：attr.values → m_attrImage（NaN=透明）
    void rebuildAttrImage();
    QImage bakeOverlay(const SgySliceImage &src, bool flipRows);
    void rebuildZoneImage();
    float gainAtTwt(double twtMs) const;
    void updateHoverInfo(const QPoint &pos, bool clicked = false);
    QRect viewportRect() const;
    double curtainPixelX() const; // D2.10 卷帘分割线像素位置

    // Data storage
    SgySliceImage m_slice;
    int m_traces = 0;
    int m_samples = 0;
    float m_dtMs = 2.0f;
    double m_t0Ms = 0.0f;
    std::vector<float> m_columnDistances;
    std::vector<glm::dvec2> m_mapCoords;

    // Time Slice parameters
    SectionOrientation m_orientation = SectionOrientation::Vertical;
    double m_currentTimeMs = 0.0;
    int m_inlineMin = 1;
    int m_inlineMax = 1;
    int m_xlineMin = 1;
    int m_xlineMax = 1;

    // D2.14 原因态
    QString m_noDataReason;

    // Image rendering cache
    QImage m_cachedImage;
    // D2.6 LOD 抽稀缓存（键 = 抽稀步长；0 = 无效）
    mutable QImage m_lodCache;
    mutable int m_lodStride = 0; // PW-095：strideX*1000+strideY（0 = 失效）
    // PW-093：瓦片流时间切片的动态范围——首个有限值才落种（不再伪 [0,1]），
    // m_tileScaleAbsMax = 上次整图上色所用 absMax（超阈值变化即整图重绘）。
    bool m_tileRangeEmpty = false;
    float m_tileScaleAbsMax = 0.0f;
    // D2.1 纹理缓存：(线号, 增益, colormap, 范围) 键控 LRU
    struct CacheEntry {
        qint64 key = 0;
        QImage image;
    };
    std::vector<CacheEntry> m_textureCache;
    qint64 m_textureCacheKey = 0;
    int m_currentSliceId = 0;

    // D2.2 显示模式 / D2.3 阈值与极性 / D2.8 colormap 与反转
    SectionDisplayMode m_displayMode = SectionDisplayMode::Density;
    SectionColorMapType m_colorMap = SectionColorMapType::RedWhiteBlue;
    bool m_cmapInverted = false;
    float m_threshold = 0.0f;
    bool m_polarityInverted = false;
    std::vector<QRgb> m_colorLut;

    float m_gain = 1.0f;
    float m_contrast = 1.45f;
    SectionVerticalUnit m_vertUnit = SectionVerticalUnit::TwoWayTimeMs;

    // D2.4 AGC 与手动增益曲线
    bool m_agcEnabled = false;
    int m_agcWindowMs = 200;
    std::vector<SectionGainNode> m_gainCurve;
    std::vector<float> m_displayValues; // AGC 处理后的显示缓冲（空 = 直通原始值）

    // 显示振幅的基准尺度：AGC 生效时显示值已是无量纲（道内 RMS≈1，
    // 截幅 ±5），再除以原始体 absMax 会把整幅压成中间色——此时候选
    // 尺度为 1，gain/contrast 直接作用；其余路径按 absMax 归一。
    float amplitudeBaseScale() const {
        if (m_agcEnabled && m_orientation == SectionOrientation::Vertical)
            return 1.0f;
        const float absMax = qAbs(m_slice.valueMin) > qAbs(m_slice.valueMax)
                                 ? qAbs(m_slice.valueMin) : qAbs(m_slice.valueMax);
        return absMax > 1e-8f ? 1.0f / absMax : 1.0f;
    }

    // D2.5 双刻度
    bool m_dualScale = false;

    // D2.7 纵向拉伸
    double m_vExag = 1.0;

    // D2.10 卷帘对比
    SgySliceImage m_compareSlice;
    QString m_compareLabel;
    // goal/seismic-attributes 属性叠加层
    SgySliceImage m_attrOverlay;   // 原值（NaN 语义保留）
    QImage m_attrImage;            // 按 LUT/自带值域烘焙的叠加图
    double m_attrAlpha = 0.65;
    // goal/property-modeling 层段叠加（与属性层分立，画在属性之上）
    SgySliceImage m_zoneOverlay;
    QImage m_zoneImage;
    double m_zoneAlpha = 0.65;
    bool m_compareEnabled = false;
    double m_curtainPos = 0.5;
    bool m_draggingCurtain = false;
    QImage m_compareImage;

    // Calibration and wells
    TimeDepthModel m_tdModel;
    std::vector<SectionWellInfo> m_wells;
    bool m_showWells = true;
    bool m_showTops = true;
    bool m_showCurves = true;
    bool m_showAmplitude = true;
    bool m_showFaults = true;
    bool m_showPointMarkers = true;
    bool m_showZoneAnnotations = true;
    bool m_showIntersections = true;
    double m_bufferDistanceM = 500.0;

    // Pan & zoom transform
    double m_zoomX = 1.0;
    double m_zoomY = 1.0;
    double m_panX = 0.0;
    double m_panY = 0.0;

    // Ruler margins
    int m_leftMargin = 72;   // Vertical ruler width
    int m_topMargin = 60;    // Horizontal ruler and wellpins height
    int m_rightMargin = 64;  // Color bar width（双刻度时兼作深度轴）

    // D4 解释状态
    SectionPickMode m_pickMode = SectionPickMode::None;
    SectionRef m_sectionRef;
    QList<SeismicPick> m_pickOverlays;
    QList<SeismicFaultSegment> m_faultOverlays;
    QVector<FaultStickDisplay> m_faultStickOverlays; // FaultSet 棒（goal/fault-interpretation）
    FaultSurfaceCutDisplay m_faultSurfaceCut;       // 断面-剖面交线（goal/fault-surface）
    QVector<SectionPointMarkerDisplay> m_pointMarkerOverlays;
    QVector<SectionZoneDisplay> m_zoneOverlays;
    QVector<SectionIntersectionDisplay> m_intersectionOverlays;
    QString m_draggingMarkerId;
    double m_dragMarkerFrac = 0.0;
    double m_dragMarkerTwt = 0.0;
    bool m_zoneDraftActive = false;
    QPoint m_zoneDraftStart;
    QPoint m_zoneDraftEnd;
    bool m_mapSyncCursorVisible = false;
    double m_mapSyncTraceFrac = 0.0;

    // D5.3/D5.4/D5.7
    std::vector<WellTrajectory> m_wellTrajectories;
    std::vector<SyntheticOverlay> m_syntheticOverlays;
    int m_maxVisibleWells = 0; // 0 = 全部
    QVector<QPair<double, double>> m_faultDraft; // 绘制中的断层折线

    // Interaction state
    bool m_isPanning = false;
    QPoint m_pressPos;
    bool m_dragged = false;
    QPoint m_lastMousePos;
    QPoint m_currentMousePos;
    bool m_pressMoved = false;
    bool m_hasHover = false;
};

} // namespace seismic
