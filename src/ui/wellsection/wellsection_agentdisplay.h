// 层：视图
#pragma once
#include "domain/paleoexport.h"
#include "wellsectionscene.h"
#include "wellsectionstyle.h"

#include <QColor>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>
#include <optional>

class WellSectionPanel;

namespace wellsectionui {

// M2：WellSectionPanel 的 Agent 临时显示层（视图内部 typed 合同；JSON 与随机
// 句柄只在 ui/agentwellsectiondisplayadapter）。
//
// 语义边界（任务书 W5–W10）：
//   · 归属按组追踪（theme / spacing / gap / tracks / datum / window），首次覆盖
//     记下用户基底；用户原生动作（含改回同值、确认模板对话框）接管对应组；
//   · 轨道投影仅作用在 m_st.tpl，保持 m_tpl 与 mnemonics() 不变（零 dataRequested）；
//   · saveSectionEdits 读 persistentSpacingMode()（未接管时回用户基底）；
//   · 换井集/重载/strip 改变有效顶/关闭/析构时先归还仍归助手所有的组；
//   · clear 支持按组/耦合组单次布局恢复，不覆盖用户已接管的 viewport/组。
class PALEO_DOMAIN_UI_WELLS_EXPORT WellSectionAgentDisplay : public QObject {
  Q_OBJECT
public:
  enum Group : quint32 {
    GNone = 0,
    GTheme = 1u << 0,
    GSpacing = 1u << 1,
    GGap = 1u << 2,
    GTracks = 1u << 3,
    GDatum = 1u << 4,
    GWindow = 1u << 5,
    GAll = GTheme | GSpacing | GGap | GTracks | GDatum | GWindow
  };

  struct CurvePatch {
    int curveIndex = -1;
    std::optional<double> min;
    std::optional<double> max;
    std::optional<bool> logScale;
    std::optional<QColor> color;
  };

  struct TrackPatch {
    int trackIndex = -1; // 在 m_tpl.tracks 中的基础索引
    std::optional<int> widthPx;
    std::optional<bool> visible;
    std::optional<int> order;
    QVector<CurvePatch> curves;
  };

  struct LayoutPatch {
    std::optional<QString> themeId;
    std::optional<wellsection::SpacingMode> spacingMode;
    std::optional<double> gapPx;
  };

  struct WindowRequest {
    bool fit = false;
    double displayTop = 0.0;
    double displayBottom = 0.0;
    int startWellIndex = -1;
    int endWellIndex = -1;
  };

  struct ApplyOutcome {
    bool ok = false;
    bool changed = false;
    QString code;
    QString detail;
    QString field;
    QStringList changedGroups;
    QStringList warnings;
    bool clamped = false;
    QString clampReason;
    bool viewportReady = false;
    double requestedTop = 0.0;
    double requestedBottom = 0.0;
    double actualTop = 0.0;
    double actualBottom = 0.0;
    double actualPxPerMeter = 0.0;
  };

  struct ClearOutcome {
    bool ok = true;
    bool changed = false;
    QStringList restored;
    QStringList takenOver;
  };

  struct DatumCandidate {
    QString topName;
    bool eligible = false;
    QString reason;
    int missingCount = 0;
    int duplicateCount = 0;
    int unverifiedTvdCount = 0;
  };

  struct InspectPage {
    bool ok = true;
    QString code;
    QString detail;
    QJsonArray items;
    QJsonObject meta;
    bool hasMore = false;
    int nextOffset = 0;
    int scanned = 0;
    bool scanBudgetHit = false;
  };

  explicit WellSectionAgentDisplay(WellSectionPanel *panel);
  ~WellSectionAgentDisplay() override;

  // ---- 原生钩子（由 WellSectionPanel 生命周期调用）----
  void installHooks();
  void applyActiveProjection();
  void beforeContentChange(const QVector<wellsection::Well> &incomingWells);
  void beforeStripChange(const wellsection::SeismicStrip &incomingStrip);
  void markNextTemplateUserAccepted();
  void onTemplateReplaced(const wellsection::SectionTemplate &newTpl);
  void onTemplateReplaced(const wellsection::SectionTemplate &newTpl, bool userAccepted);
  void onStructuralUserChange(quint32 takenGroups = GNone);
  void onUserIntent(quint32 groups);
  void onSeismicRequested();
  void onClose();
  void notifyDisplayStateChanged();
  void beginInternalApply();
  void endInternalApply();

  // ---- 供 Panel 持久隔离与对话框使用 ----
  wellsection::SpacingMode persistentSpacingMode() const;
  wellsection::SectionTemplate templateForTracksDialog() const;

  // ---- 只读查询 ----
  bool hasActiveImageTrack() const;
  bool isSeismicPending() const { return m_seismicPending; }
  bool isViewportReady() const;
  bool hasOwnedOverrides() const { return m_owned != 0; }
  quint32 ownedGroups() const { return m_owned; }
  quint32 takenOverGroups() const { return m_takenOver; }
  quint64 contentSerial() const { return m_contentSerial; }
  quint64 displayRevision() const { return m_displayRevision; }
  quint64 frameSerial() const { return m_frameSerial; }
  QStringList displayBlockerCodes() const;
  QString topsSourceKindForWell(int wellIdx) const;
  QString gapLinkSourceForGap(int gapIdx) const;
  QVector<DatumCandidate> datumCandidates() const;
  static QStringList groupNames(quint32 mask);

  // ---- 结构化只读检查（有界分页，游标直达）----
  InspectPage inspectEffectiveTops(int wellIdxFilter, bool includeLoadedTops,
                                   int offset, int limit) const;
  InspectPage inspectGapLinks(int gapIdxFilter, int offset, int limit) const;
  InspectPage inspectCurveAvailability(int wellIdxFilter, int trackIdxFilter,
                                       int offset, int limit) const;

  // ---- typed 修改（先全量校验+工作量准入，再一次提交）----
  ApplyOutcome applyLayout(const LayoutPatch &patch);
  ApplyOutcome applyTracks(const QVector<TrackPatch> &patches);
  ApplyOutcome applyDatum(wellsection::DatumMode mode, const QString &flattenTop);
  ApplyOutcome applyWindow(const WindowRequest &req);
  ClearOutcome clearOverrides(quint32 groupMask);

  // ---- 测试观测计数 ----
  quint64 applyLayoutCount() const { return m_applyLayoutCount; }
  quint64 curveVersionBumps() const { return m_curveVersionBumps; }
  quint64 stripVersionBumps() const { return m_stripVersionBumps; }
  int lastProjectedBaseIndex(int visibleTrackIndex) const;

private:
  struct TrackProj {
    int baseIndex = -1;
    bool visible = true;
    int width = 56;
    QVector<wellsection::CurveStyle> curves;
  };

  void captureBaseGroups(quint32 groups);
  void initTrackProjectionFromPanel();
  QString checkMutablePreconditions(const QString &op, QString *detail) const;
  QString checkRenderBudget(const QVector<TrackProj> *projectedTracks,
                            const std::optional<double> &gapOverride,
                            QString *detail) const;
  void restoreOwnedInternal(quint32 mask, bool rebuild, bool suppressLayout);
  void bumpDisplayRevision();
  void bumpContentAndFrame();
  bool hasVisibleGeometry() const;

  WellSectionPanel *m_panel = nullptr;
  bool m_hooksInstalled = false;
  int m_internalApplying = 0;
  bool m_seismicPending = false;
  bool m_hasBaseViewport = false;
  bool m_nextTemplateIsUserAccepted = false;

  quint32 m_owned = GNone;
  quint32 m_takenOver = GNone;
  quint64 m_contentSerial = 1;
  quint64 m_displayRevision = 1;
  quint64 m_frameSerial = 1;

  // 用户基底快照（仅对首次被助手接管的组有效）。
  QString m_baseThemeId;
  wellsection::SpacingMode m_baseSpacing = wellsection::SpacingMode::Equal;
  double m_baseGapPx = 96.0;
  wellsection::Datum m_baseDatum;
  wellsection::Datum m_lastObservedDatum;
  bool m_baseAutofit = true;
  double m_basePxPerMeter = 1.0;
  int m_baseScrollH = 0;
  int m_baseScrollV = 0;
  QVector<TrackProj> m_proj;

  quint64 m_applyLayoutCount = 0;
  quint64 m_curveVersionBumps = 0;
  quint64 m_stripVersionBumps = 0;
};

} // namespace wellsectionui
