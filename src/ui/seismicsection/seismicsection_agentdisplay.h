// 层：视图
#pragma once
#include "domain/paleoexport.h"

#include <QDateTime>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <functional>
#include <memory>
#include <vector>

#include "ui/seismicsection/seismicsectioncanvas.h"

namespace seismic {

class SeismicSectionDockWidget;

// L2 Agent 显示层（主剖面侧）。只处理「谁拥有哪个显示字段」与 typed 应用：
//   · 归属与基线：助手覆盖某字段时记下该字段被覆盖前的用户值；用户在原生
//     界面改动某字段即归用户（基线条目作废）；清除只归还仍归助手的字段；
//   · typed 应用：render/gain 组经画布批量 setter 一次重建，视窗组单次提交；
//     应用后把控件落到画布真实读回值（信号阻断，不二次触发原生 setter）；
//   · typed 取片：沿 extractSliceAsync 原生通道导航，用 dock 请求号钩子结案。
// 不写 Catalog、不持久化偏好、不改解释会话。
class PALEO_DOMAIN_UI_SEISMIC_EXPORT SeismicSectionAgentDisplay : public QObject {
    Q_OBJECT

public:
    enum Field : quint32 {
        FColorMap = 1u << 0,
        FColorMapInverted = 1u << 1,
        FDisplayMode = 1u << 2,
        FContrast = 1u << 3,
        FThreshold = 1u << 4,
        FGain = 1u << 5,
        FPolarity = 1u << 6,
        FAgcEnabled = 1u << 7,
        FAgcWindowMs = 1u << 8,
        FGainCurve = 1u << 9,
        FViewport = 1u << 10
    };
    static constexpr quint32 kRenderFields =
        FColorMap | FColorMapInverted | FDisplayMode | FContrast | FThreshold;
    static constexpr quint32 kGainFields =
        FGain | FPolarity | FAgcEnabled | FAgcWindowMs | FGainCurve;

    struct Values {
        int colorMap = 0;
        bool colorMapInverted = false;
        int displayMode = 0;
        float contrast = 1.0f;
        float threshold = 0.0f;
        float gain = 1.0f;
        bool polarityInverted = false;
        bool agcEnabled = false;
        int agcWindowMs = 200;
        std::vector<SectionGainNode> gainCurve;
        SectionViewState view;
        double verticalExaggeration = 1.0;
    };

    struct ApplyResult {
        Values readback;
        quint32 changed = 0; // before → readback 实际变化的字段位
        quint32 owned = 0;   // 应用后仍归助手的字段位
        QStringList controlClamped; // 控件量程小于画布真实值的字段名
    };

    struct Content {
        bool valid = false;          // 画布当前有已接管的真实数据
        bool arbitrary = false;      // 任意线/井剖面（非线号身份）
        SgySliceType type = SgySliceType::Inline;
        int lineNumber = -1;
        int traces = 0;
        int samples = 0;
        double sampleIntervalMs = 0.0;
        double firstSampleMs = 0.0;
        double lastSampleMs = 0.0;
        bool timeSlice = false;
    };

    struct SourceBinding {
        bool bound = false;
        QString assetId;
        QString versionId;
        QString fileName;   // 仅基名（不外泄目录）
        QString fileIssue;  // 空 = 自装载以来未变；否则 machine 码
        QString trust = QStringLiteral("unbound"); // unbound / host_bound / catalog_match
    };

    struct PendingInfo {
        bool active = false;
        bool agentOwned = false;
        bool arbitrary = false;
        SgySliceType type = SgySliceType::Inline;
        int lineNumber = -1;
    };

    // ok=true 时 code ∈ {ready, unchanged}；ok=false 时 code 为稳定机器码。
    using SelectCompletion =
        std::function<void(bool ok, const QString &code, const QString &detail)>;
    struct SelectVerdict {   // 同步终态（selectLine 返回 false 时有效）
        bool ok = false;
        QString code;
        QString detail;
    };

    explicit SeismicSectionAgentDisplay(SeismicSectionDockWidget *dock);
    ~SeismicSectionAgentDisplay() override;

    // ---- 原生路径钩子（dock 主体 TU 一行调用）----
    void installHooks();
    void onSliceRequest(SgySliceType type, int index, quint64 request);
    void beforeContentReplace();
    void onContentLoaded(quint64 request);
    void onContentFailed(quint64 request, const QString &error);
    void onVolumeChanged();
    void onVolumeInstalled();
    void noteUserField(quint32 field);

    // ---- 只读投影 ----
    Values currentValues() const;
    quint64 ownedFields() const { return m_owned; }
    quint64 displayRevision() const;
    quint64 paintRevision() const;
    Content content() const;
    quint64 contentSerial() const { return m_contentSerial; }
    quint64 volumeSerial() const { return m_volumeSerial; }
    PendingInfo pending() const;
    SourceBinding sourceBinding() const;
    void bindSource(const QString &assetId, const QString &versionId);
    bool viewportReady() const;
    // 阻塞原因（机器码列表；空 = 可执行）：navigation 供 select_slice，viewport 供
    // set_viewport，display 供 set_render/set_gain。
    QStringList navigationBlockers() const;
    QStringList viewportBlockers() const;
    QStringList displayBlockers() const;
    static QStringList fieldNames(quint32 fields);

    // ---- typed 应用（外部已全量校验；GUI 线程）----
    // viewportNativeRange=true：视窗组按原生 fit 口径不钳 zoom（fit 请求）；false 与用户缩放同口径。
    ApplyResult apply(quint32 fields, const Values &target, bool viewportNativeRange = false);
    // 把没有原生信号的用户编辑（增益曲线对话框）折算成接管；适配器在每个工具入口调用。
    void syncUserDrift();
    // 归还仍归助手的字段；deferRebuild=true 只落字段（紧随的内容替换会重建）。
    // takenOver = 自上次归还/换内容以来被用户接管的曾归助手字段位。
    QStringList restoreOwned(bool deferRebuild, quint32 *takenOver = nullptr);
    Values fitValues(double verticalExaggeration) const;
    // 返回 false 并给 rejectCode（window_outside_section / viewport_not_ready）。
    bool windowValues(int traceStart, int traceEnd, double twtTopMs, double twtBottomMs,
                      Values *out, bool *clamped, QString *clampReason,
                      QString *rejectCode) const;

    // ---- typed 取片 ----
    // 返回 true = 已受理异步（终态经 done 恰一次，且总在后续事件循环交付）；
    // false = 同步终态（零显示副作用），verdict 给出结果。
    bool selectLine(SgySliceType type, int lineNumber, const SelectCompletion &done,
                    SelectVerdict *verdict);
    // 作废全部在途 Agent 取片回执（不取消 dock 任务、不回滚已发生的显示事实）。
    void cancelPending();

private:
    struct PendingSelect;
    bool taskBusy() const;
    void settle(PendingSelect *pending, bool ok, const QString &code, const QString &detail);
    QStringList syncWidgets(const Values &values);

    SeismicSectionDockWidget *m_dock = nullptr;
    quint32 m_owned = 0;
    Values m_baseline;
    bool m_widgetSyncPending = false; // 延迟归还后：下一次内容上屏时同步控件读数
    std::vector<SectionGainNode> m_appliedGainCurve; // 助手最后落盘的曲线（漂移判定基准）
    quint64 m_contentSerial = 1;
    quint64 m_volumeSerial = 0; // 每次 setVolume +1：首个加载的体即第 1 代
    quint32 m_takenOver = 0;
    bool m_contentValid = false;
    SourceBinding m_source;
    qint64 m_sourceSize = -1;
    QDateTime m_sourceMtime;
    struct PendingSelect *m_selectIntent = nullptr;
    std::vector<std::unique_ptr<PendingSelect>> m_pending;
};

} // namespace seismic
