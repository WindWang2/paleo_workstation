// 层：视图
#pragma once
#include "domain/paleoexport.h"

#include <QWidget>
#include <QPointer>
#include <QString>

#include <array>
#include <memory>

#include "seismic3dcolormap.h"
#include "seismic3dfallback.h"
#include "seismic3dtf.h"
#include "seismic3dviewportwidget.h"
#include "../../domain/seismic/seismichistogram.h"
#include "../../services/seismictaskservice.h"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFrame;
class QHBoxLayout;
class QResizeEvent;
class QVBoxLayout;
class QSlider;
class QSpinBox;
class QLabel;
class QToolButton;
class QTimer;
class QShowEvent;

namespace seismic {

class Seismic3DViewPanel;
class AgentSeismic3DPanelBridge;

class PALEO_DOMAIN_UI_SEISMIC_EXPORT Seismic3DViewPanel : public QWidget {
    Q_OBJECT
public:
    void showInlineWarning(const QString &text);
    explicit Seismic3DViewPanel(QWidget *parent = nullptr);
    ~Seismic3DViewPanel() override;

    AgentSeismic3DPanelBridge &agentBridge();
    [[nodiscard]] const AgentSeismic3DPanelBridge &agentBridge() const;

    void setTaskService(SeismicTaskService *taskSvc);
    void setVolume(std::shared_ptr<SgyVolume> volume);
    // SEG-Y 首样时间（记录延迟，ms）：TWT = timeOriginMs_ + sample·dt。
    void setTimeOriginMs(double ms);
    [[nodiscard]] double timeOriginMs() const { return timeOriginMs_; }
    bool promoteIndexedVolume(std::shared_ptr<SgyVolume> next);
    [[nodiscard]] std::shared_ptr<SgyVolume> volume() const;

    // 渐进 LOD（wave/seismic-engine-deep 主线4）：显式 .sf3p 分页工作区。
    // 拖动滑杆期间切到最粗层（交互跟手），静止 ~350ms 后升回 L0 并重取三槽
    // 切片；仅 paged 通道生效，未设置时保持 Auto 直读/工作区行为。
    void setChunkWorkspace(const QString &metaPath) { chunkWorkspace_ = metaPath; }
    void setPagedWorkspace(const QString &sf3pPath);
    [[nodiscard]] QString pagedWorkspace() const { return pagedPath_; }
    [[nodiscard]] int activeLodLevel() const { return activeLod_; }

    [[nodiscard]] Seismic3DViewportWidget *viewport() const { return viewport_; }

    void setInline(int inlineNo);
    void setCrossline(int xlineNo);
    void setTimeSample(int sampleIdx);

    [[nodiscard]] int currentInline() const;
    [[nodiscard]] int currentCrossline() const;
    [[nodiscard]] int currentTimeSample() const;

    // D3.4 井位标记（调用者换算到 inline/xline + sampleFrac；D7.3 轨迹可选）
    void setWells(const std::vector<Seismic3DWell> &wells);

    // D7.3 层位面上图：服务层 SeismicHorizonGrid（IDW 网格）→ 3D 面片
    // （twt 色标映射）；逐层位显隐（层树/overlay 菜单联动入口）。
    void setHorizons(const QStringList &names, const std::vector<SeismicHorizonGrid> &grids);
    void setHorizonVisible(const QString &name, bool visible);
    void setHorizonVisibleAt(int index, bool visible);
    [[nodiscard]] bool isHorizonVisible(const QString &name) const;
    [[nodiscard]] QStringList horizonNames() const;
    void setWellLabelsVisible(bool visible);
    [[nodiscard]] bool wellLabelsVisible() const;
    // D3.12 多体叠加：第二工区轮廓
    void setSecondaryVolume(std::shared_ptr<const SgyVolume> secondary);
    [[nodiscard]] bool hasSecondaryVolume() const;

    // D3.5 当前 colormap（预设名或"自定义"）
    void setColorMap(const Seismic3DColorMap &cmap);
    [[nodiscard]] Seismic3DColorMap colorMap() const { return cmap_; }
    [[nodiscard]] Seismic3DColorMap effectiveColorMap() const;
    // Petrel 全局振幅统计与物理裁剪标尺（默认 ±P99，消除单片噪点洗白与交线异色）
    [[nodiscard]] const SeismicAmplitudeStats &amplitudeStats() const { return volumeStats_; }
    [[nodiscard]] AmplitudeClipMode clipMode() const { return clipMode_; }
    void setClipMode(AmplitudeClipMode mode);
    [[nodiscard]] float clipMin() const { return clipMin_; }
    [[nodiscard]] float clipMax() const { return clipMax_; }
    void setClipRange(float minVal, float maxVal);
    [[nodiscard]] float gain() const { return gain_; }
    void setGain(float gain);
    [[nodiscard]] bool isSymmetricClip() const { return symmetricClip_; }
    void setSymmetricClip(bool symmetric);
    [[nodiscard]] bool isPolarityFlipped() const { return polarityFlipped_; }
    void setPolarityFlipped(bool flipped);
    // D3.3 透明度与值域裁剪（0..1 归一化带）
    void setSliceAlpha(float alpha);
    void setValueRange(float minFrac, float maxFrac);

    // D7.1 传递函数：启用后 3D 场景走 GPU LUT 路径（色彩+不透明度）；
    // 修改只重传 256B LUT，切片/堆叠层值纹理不动（真·实时，零取数）。
    void setTransferFunction(const Seismic3DTransferFunction &tf);
    void setTransferFunctionEnabled(bool enabled);
    [[nodiscard]] bool isTransferFunctionEnabled() const { return tfActive_; }
    [[nodiscard]] const Seismic3DTransferFunction &transferFunction() const { return tf_; }

    // D7.2 任意剖面：两点=斜剖面 / N 点=栅栏（视口拾取 → 服务取数 → 贴入 3D）
    bool enterObliqueSectionPick();   // 两点自动提交；无体不可入返回 false
    bool enterFenceSectionPick();     // 回车/双击提交；无体不可入返回 false
    void requestLineSection(const std::vector<glm::ivec2> &pathPoints);
    void clearLineSection();
    [[nodiscard]] bool isLineSectionReady() const { return viewport_ && viewport_->isLineSectionReady(); }

    // D7.4 切片动画扫掠：T/IL/XL 轴向帧推进（fps 可调、可暂停/恢复/停止、
    // 可导出 PNG 序列）。当前帧走既有异步取数（协作取消/顶替内置），另发
    // 前向 ±N 预取暖 SgyDataCache——播放期 UI 线程零阻塞。
    void startSweep(SgySliceType axis, int fps);
    void pauseSweep();
    void resumeSweep();
    void stopSweep();
    [[nodiscard]] bool isSweepRunning() const { return sweepTimer_ && sweepTimer_->isActive(); }
    void setSweepExportDir(const QString &dir); // 空 = 不导出
    [[nodiscard]] QString sweepExportDir() const { return sweepExportDir_; }
    [[nodiscard]] int sweepExportedCount() const { return sweepExportedCount_; }

    // D3.9 回退态查询（GL 不可用时视口被 2D 拼接件替换）
    [[nodiscard]] bool isFallbackActive() const { return fallbackActive_; }
    [[nodiscard]] Seismic3DFallbackWidget *fallbackWidget() const { return fallback_; }
    void activateFallback();         // D3.9：GL 不可用/测试显式进入 CPU 回退

    // D3.1 体渲染（切片堆叠）开关
    void setStackModeEnabled(bool enabled);
    [[nodiscard]] bool isStackModeEnabled() const { return stackMode_; }

    // D3.6 相机书签
    void saveCameraBookmark(const QString &name);
    void removeCameraBookmark(int index);
    void applyCameraBookmark(int index);
    [[nodiscard]] QStringList cameraBookmarkNames() const;

    // 色彩与振幅配置器（检查器展开时定位到属性页；否则弹锚定浮层）
    void triggerColorConfigurator();
    void openColorPopover();
    void setHudVisibleFromHost(bool visible);
    [[nodiscard]] bool isHudVisibleFromHost() const;
    void setSliceBarVisibleFromHost(bool visible);
    [[nodiscard]] bool isSliceBarVisibleFromHost() const;
    void syncPayloadChrome();

    // P5 工作台外壳：隐藏嵌入式顶栏与显示控制行（控件仍保留，避免破坏对象树契约）。
    void setEmbeddedToolbarVisible(bool visible);
    [[nodiscard]] bool isEmbeddedToolbarVisible() const;
    void triggerPresetView(SeismicCameraController::PresetView preset);
    void triggerFitToBounds();
    void setFrameVisibleFromHost(bool visible);
    void setSliceVisibleFromHost(SeismicSliceSlot slot, bool visible);
    [[nodiscard]] bool isFrameVisibleFromHost() const;
    [[nodiscard]] bool isSliceVisibleFromHost(SeismicSliceSlot slot) const;
    // 独立三维断层曲面直显（不依赖已加载地震体，如 VDB_302 深度域三维断层）。
    void showWorldFaultSurface(const FaultSceneMesh &mesh);

signals:
    void inlineChanged(int inlineNo);
    void crosslineChanged(int xlineNo);
    void timeChanged(int sampleIdx);
    void lodChanged(const QString &quality); // 质量标签变化（含直读/工作区态）
    void displayConfigChanged();
    void colorConfiguratorRequested();
    // D7.3：层位/井显隐变化（层树联动回写面）
    void horizonVisibilityChanged(const QString &name, bool visible);
    void wellVisibilityChanged(bool visible);
    // D7.4：扫掠帧推进（index = 轴向当前体索引值）
    void sweepFrameChanged(int index);

private slots:
    void onInlineSliderChanged(int val);
    void onCrosslineSliderChanged(int val);
    void onTimeSliderChanged(int val);
    void onSliderPressed();
    void onSliderReleased();

protected:
    // D3.9：GL 看门狗在首个 show 才武装（dock 构造即隐藏，提前计时必误判）。
    void showEvent(QShowEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void buildUi();
    void buildBottomSliceBar(QVBoxLayout *mainLay); // 单行三列紧凑 IL/XL/Z 滑块栏
    void ensureMemoryHintBar();                           // 单行可关闭告警/内存预算提示条
    void buildDisplayBar();          // D3.x 显示控制（高频入主栏，低频收进「工具 ▾」弹出面板）
    // #554：buildDisplayBar 按控件族机械拆段——每族「构建+接线」一体、可独立
    // 调用；控件入栏顺序与拆分前逐字一致。
    void buildColorControls(QHBoxLayout *lay, QWidget *bar);  // D3.5/D3.3 色标+透明度/值域
    void openCustomColorMapEditor(); // 「自定义…」不改画面；编辑器未应用则停在上一档
    void applyCustomColorStops(const QVector<Seismic3DColorStop> &stops);
    void buildRenderControls(QHBoxLayout *lay, QWidget *bar); // D7.1/D3.1/D7.2/D7.3
    void buildSweepControls(QHBoxLayout *lay, QWidget *bar);  // D7.4
    void buildViewControls(QHBoxLayout *lay, QWidget *bar);   // D3.10/D3.6/D3.7
    void requestSliceUpdate(SeismicSliceSlot slot, SgySliceType type, int index);
    bool applyTransferFunction();    // D7.1：LUT 重传 + 缓存切片/堆叠层值纹理重喂
    void requestStackLayers();       // D3.1 堆叠层提取（A1/A2：体窗合并通道 + 逐层回落）
    void requestStackLayersPerLayer(const std::vector<int> &samples); // A1 回落：每层一次窄读
    // 逐层收口：失败留行内告警；全部失败时松开「体渲染」（画面与按钮一致）。
    void finishStackLayer(bool applied, const QString &error, int &remaining, int &failed,
                          QString &lastError);
    bool recolorizeSlice(SeismicSliceSlot slot); // D3.5/D3.3 重着色+上传与真实结果
    void updateVolumeStatsFromCachedSlices(int slotIndex);
    void syncHudColorbar();
    void recolorizeAllReadySlices();
    void syncCompactSliceControls();
    void updateBottomSliceBarMode();
    void rebuildViewMenu();
    void updateTimeMsLabel(int sampleIdx);
    void switchLod(int level, bool refreshAfter);
    // A2：精化重取。onlyStale=true 时跳过「内容已是 L0 且索引未变」的槽位
    // （拖动只动了一个滑杆——未动的两个槽位整组重取是冗余请求）。
    void refreshVisibleSlices(bool onlyStale = false);
    // A1：体窗堆叠通道的体量估算（paged 按激活 LOD 的 IL/XL 面积因子缩减；
    // 直读无 LOD 全量）。超预算 → 逐层切片回落（窄读）。
    [[nodiscard]] qint64 estimateStackWindowBytes() const;
    // A2：顶替在途切片读（协作取消 + 回调免告警标记）
    void supersedeInFlightSlice(std::size_t slotIndex);
    void updateQualityLabel(const QString &quality);
    void checkMemoryBudget();        // D3.8
    // D3.6/#463：相机书签持久化唯一入口（保存/删除共用同一字段清单，防两份
    // 序列化复制漂移——字段集演进只改这里）。
    void persistCameraBookmarks() const;

    Seismic3DViewportWidget *viewport_ = nullptr;
    QPointer<SeismicTaskService> taskSvc_;

    // Toolbar buttons
    QWidget *topBar_ = nullptr;
    QWidget *displayBar_ = nullptr;
    QToolButton *btnIso_ = nullptr;
    QToolButton *btnTop_ = nullptr;
    QToolButton *btnFront_ = nullptr;
    QToolButton *btnSide_ = nullptr;
    QToolButton *btnFit_ = nullptr;
    QToolButton *btnFrame_ = nullptr;
    QToolButton *btnInline_ = nullptr;
    QToolButton *btnCrossline_ = nullptr;
    QToolButton *btnTime_ = nullptr;
    QLabel *qualityLabel_ = nullptr;   // LOD/后端质量标签

    // Sliders & Spinboxes (standard 3-axis row + responsive <540px compact single-axis row)
    QWidget *bottomSliceBar_ = nullptr;
    QWidget *standardSliceRow_ = nullptr;
    QWidget *compactSliceRow_ = nullptr;
    QToolButton *btnCompactIl_ = nullptr;
    QToolButton *btnCompactXl_ = nullptr;
    QToolButton *btnCompactZ_ = nullptr;
    QSlider *compactSlider_ = nullptr;
    QSpinBox *compactSpin_ = nullptr;
    QLabel *compactMsLabel_ = nullptr;
    int compactAxis_ = 0; // 0=IL, 1=XL, 2=Z
    bool sliceBarUserVisible_ = true;
    QSlider *inlineSlider_ = nullptr;
    QSpinBox *inlineSpin_ = nullptr;
    QSlider *xlineSlider_ = nullptr;
    QSpinBox *xlineSpin_ = nullptr;
    QSlider *timeSlider_ = nullptr;
    QSpinBox *timeSpin_ = nullptr;
    QLabel *timeMsLabel_ = nullptr;

    // Paged/LOD state
    QString pagedPath_, chunkWorkspace_;
    int coarsestLod_ = 0;         // progressive 打开后的最粗层级（0 = 无）
    int activeLod_ = 0;
    bool lodSwitchInFlight_ = false;
    QTimer *lodRefineTimer_ = nullptr;

    // Track active requests to avoid queue explosion
    int pendingInline_ = -1;
    int pendingCrossline_ = -1;
    int pendingTime_ = -1;
    bool inlineExtracting_ = false;
    bool crosslineExtracting_ = false;
    bool timeExtracting_ = false;

    // A2（wave/deepen-perf）拖动链路取数合并：
    // slotTasks_     —— 在途任务句柄：新请求顶替时 requestCancel（引擎协作
    //                  中止，不再为已经被拖过的索引跑完全程）
    // slotSuperseded_—— 本端主动取消标记（回调据此免打「提取失败」告警）
    // slotCoarse_    —— 槽位内容取自粗 LOD（松手精化只需重取这些槽位）
    std::array<QPointer<PaleoTask>, 3> slotTasks_{};
    std::array<bool, 3> slotSuperseded_{};
    std::array<bool, 3> slotCoarse_{};

    // D-05（full-audit-20261020）换体世代号：堆叠层/任意剖面回调无槽位句柄
    // 可顶替，setVolume 自增后在途回调整体作废（旧体平面不得贴新体几何）。
    quint64 volumeGeneration_ = 0;

    // D3.x 显示控制行控件
    QComboBox *cboColorMap_ = nullptr;
    QToolButton *btnCmapEdit_ = nullptr;       // D3.5 自定义控制点编辑
    QToolButton *btnTf_ = nullptr;             // D7.1 传递函数开关
    QToolButton *btnTfEdit_ = nullptr;         // D7.1 TF 编辑器
    QToolButton *btnOblique_ = nullptr;        // D7.2 斜剖面拾取（两点）
    QToolButton *btnFence_ = nullptr;          // D7.2 栅栏拾取（多点）
    QToolButton *btnSectionClear_ = nullptr;   // D7.2 清除剖面
    QToolButton *btnOverlay_ = nullptr;        // D7.3 层位/井 overlay 菜单
    class QMenu *overlayMenu_ = nullptr;       // D7.3 逐层位/井/标注 checkable 菜单
    QComboBox *cboSweepAxis_ = nullptr;        // D7.4 扫掠轴向 T/IL/XL
    QSpinBox *spinSweepFps_ = nullptr;         // D7.4 帧率
    QToolButton *btnSweepPlay_ = nullptr;      // D7.4 播放/暂停
    QToolButton *btnSweepExport_ = nullptr;    // D7.4 PNG 序列导出
    QSlider *sliderAlpha_ = nullptr;           // D3.3 透明度
    QDoubleSpinBox *spinRangeMin_ = nullptr;   // D3.3 值域裁剪
    QDoubleSpinBox *spinRangeMax_ = nullptr;
    QToolButton *btnStack_ = nullptr;          // D3.1 体渲染堆叠
    QToolButton *btnShot_ = nullptr;           // D3.7 截图
    QCheckBox *chkFps_ = nullptr;              // D3.10 帧率
    QComboBox *cboCamBookmark_ = nullptr;      // D3.6 相机书签
    QToolButton *btnCamSave_ = nullptr;
    QToolButton *btnCamDel_ = nullptr;
    QToolButton *btnToolsMenu_ = nullptr;      // 色彩/振幅配置器入口（检查器属性页 / 浮层）
    QToolButton *btnViewMenu_ = nullptr;       // 合并视角预设 + 书签下拉
    class QMenu *viewMenu_ = nullptr;
    QToolButton *btnSectionMenu_ = nullptr;    // 合并斜剖面 / 栅栏 / 清除剖面下拉
    class QMenu *sectionMenu_ = nullptr;
    QToolButton *btnSliceBarToggle_ = nullptr; // 显隐底部步进栏
    QToolButton *btnHudToggle_ = nullptr;      // 显隐视口轴标/色标尺图饰
    QFrame *colorPopover_ = nullptr;
    class Seismic3DInspectorWidget *colorPopoverWidget_ = nullptr;
    QWidget *memoryHintBar_ = nullptr;         // 单行可关闭提示容器
    QLabel *memoryHintLabel_ = nullptr;        // D3.8
    // goal/ui-experience-polish：行内告警通道（切片失败可见化）——与内存
    // 提示共用一条 warning 条。

    // D3.5/D3.3 渲染状态
    Seismic3DColorMap cmap_;
    double timeOriginMs_ = 0.0;      // SEG-Y 首样时间（记录延迟，ms）
    bool customCmapActive_ = false;  // false = 默认 Petrel 深肩红白蓝
    SeismicAmplitudeStats volumeStats_{};
    bool statsLockedForVolume_ = false;
    int statsPlanesMask_ = 0;
    AmplitudeClipMode clipMode_ = AmplitudeClipMode::P99;
    float clipMin_ = -1.0f;
    float clipMax_ = 1.0f;
    float gain_ = 1.0f;
    bool symmetricClip_ = true;
    bool polarityFlipped_ = false;
    float alpha_ = 1.0f;
    float rangeMinFrac_ = 0.0f;
    float rangeMaxFrac_ = 1.0f;
    std::array<SgySliceImage, 3> cachedSlices_;   // values 保真缓存（重着色用）
    std::array<int, 3> cachedIndex_{};
    std::array<bool, 3> cachedReady_{};

    // D3.1 堆叠层
    bool stackMode_ = false;
    bool stackExtracting_ = false;
    int stackTargetLayers_ = 0;

    // D7.1 TF 状态 + 堆叠层 values 缓存（TF 翻转/修改时重喂值纹理的原料；
    // 逐层与体窗两通道都在回调里落一份）
    Seismic3DTransferFunction tf_;
    bool tfActive_ = false;
    std::array<SgySliceImage, SeismicSliceRenderer::kMaxStackLayers> cachedStackImages_{};
    std::array<int, SeismicSliceRenderer::kMaxStackLayers> cachedStackSamples_{};
    std::array<bool, SeismicSliceRenderer::kMaxStackLayers> cachedStackReady_{};

    // D7.2 任意剖面缓存（TF 翻转/修改重喂值纹理）
    SgySliceImage cachedLineImage_;
    std::vector<glm::ivec2> cachedLinePath_;
    bool cachedLineReady_ = false;

    // D7.3 层位/井 overlay 状态
    bool wellsVisible_ = true;
    std::vector<Seismic3DWell> lastWells_;        // 显隐恢复的井集底稿
    QStringList overlayHorizonNames_;             // 层位名序（与视口索引对齐）
    void rebuildOverlayMenu(); // 层位集变化后重建 checkable 菜单

    // D7.4 扫掠状态（T: 采样号轴；IL/XL: 真实线号值表序）
    QTimer *sweepTimer_ = nullptr;
    SgySliceType sweepAxis_ = SgySliceType::Time;
    int sweepOrdinal_ = 0;
    QString sweepExportDir_;
    int sweepExportedCount_ = 0;
    int sweepPrefetchInFlight_ = 0;
    static constexpr int kSweepPrefetchWindow = 4; // 前向预取片数
    [[nodiscard]] int sweepOrdinalCount() const;
    [[nodiscard]] int sweepIndexAt(int ordinal) const;
    [[nodiscard]] SeismicSliceSlot sweepSlot() const;
    void onSweepTick();

    // D3.9 回退
    bool fallbackActive_ = false;
    Seismic3DFallbackWidget *fallback_ = nullptr;
    QTimer *glWatchTimer_ = nullptr;
    // GL 判决有界重试：加载期 GUI 线程拥塞时首帧 paint 可晚于 3s 才调度，
    // initializeGL 尚未获得机会≠建不出——真失败是持久的，重试收敛后兜底。
    int glWatchRetries_ = 0;
    static constexpr int kGlWatchMaxRetries = 4; // ≈3s+4×3s 共 ~15s 预算

    // D3.6 相机书签（内存态；QSettings 持久化在 save/apply 中）
    struct CamBookmark {
        QString name;
        SeismicCameraController::CameraState state;
    };
    QList<CamBookmark> camBookmarks_;

    std::unique_ptr<AgentSeismic3DPanelBridge> agentBridge_;
    friend class AgentSeismic3DPanelBridge;
};

} // namespace seismic
