// 层：视图
#pragma once
#include "domain/paleoexport.h"

#include <functional>
class QBoxLayout;

#include <QComboBox>
#include <QLabel>
#include <QToolButton>
#include <QWidget>
#include <QPointer>

#include <limits>
#include <memory>
#include <functional>
#include "domain/welllogfacies.h"

#include "wellcompositecanvas.h"
#include "domain/wellcompositemodel.h"
#include "domain/wellvista_palette.h"
#include "wellcompositeagentdisplay.h" // K2：Agent 临时显示的 typed 值合同
#include "wellcompositestore.h"
#include "depthtools.h"
#include "depthtransform.h"
#include "exportengine.h"

// ui/wellcomposite/ — WellCompositePanel: ResFormStar 风格单井综合柱状图总装面板
//
// 包含置顶工具条（比例尺、缩放控制、井名、深度读数条、书签/跳转/吸附/编辑开关）
// 与多井道画布（WellCompositeCanvas）+ 隐藏道管理条（HiddenTrackBar）+
// 底部位置图例条，统一对接 LAS 曲线与 XML/Excel 综合柱状图数据源。
//
// 深度升级（wave/wellcomposite-deep）：
//   D1.5/D1.6/D1.10 道菜单/配置/隐藏条接线；D1.8 会话记忆；
//   D2.2 区间统计对话框；D2.3 标注钉；D2.6 书签；D2.7 Ctrl+G；
//   D2.11 深度读数条；D2.12 gap 阈值；D3.14 编辑模式工具条。

class PaleoTaskService; // F2：两段式 XML 任务池（全局作用域——勿入 WellComposite）
class WellFaciesWorkflow;
class SelectionContext;

namespace WellComposite
{

class WellPositionLegendWidget;
class HiddenTrackBar;
class EditSession;
class WellHeaderBanner;

class PALEO_DOMAIN_UI_WELLS_EXPORT WellCompositePanel : public QWidget
{
  Q_OBJECT

public:
  enum class PredictionScope { SelectedUnit, WholeWellPreview, Comparison };
  explicit WellCompositePanel(QWidget *parent = nullptr, PredictionScope scope = PredictionScope::SelectedUnit);
  void addPreviewAction(const QString &text, std::function<void()> action);
  void setPreviewSummary(const QString &text);
  void setDocumentCurveTracks(const QList<QPair<QString, QString>> &tracks, bool editable);
  void setDocumentCurveWindow(const QString &id, const CurveData &curve, const QString &error);
  ~WellCompositePanel() override;
  // 组装根/壳显式注入功能层与层段分析选择；面板只发意图、接收可用性与绘图数据。
  void bindFaciesWorkflow(WellFaciesWorkflow *workflow);
  bool hasFaciesWorkflow() const { return !m_faciesWorkflow.isNull(); }
  void bindSelectionContext(SelectionContext *selection);
  void showFaciesPrediction(const WellFaciesResult &result);
  void showWellAttributes(const ComprehensiveWellData &data);

  WellCompositeCanvas *canvas() const { return m_canvas; }
  WellPositionLegendWidget *legendWidget() const { return m_legendWidget; }

  // 加载并装配中国石油标准综合柱状图 XML (SpreadsheetML)
  bool loadComprehensiveXml(const QString &xmlPath);
  // 已解析的完整井数据共用入口；测区井可携带曲线、段与岩性，参考井同样适用。
  bool loadWellData(const ComprehensiveWellData &data, const QString &sourcePath = {}, bool reference = false);
  // F2（goal/perf-systematize 簇2）：两段式——XML 在任务池解析（综合图可含
  // 数 MB 曲线数据，同步解析阻塞 UI 线程），结果 GUI 线程装配并发射
  // comprehensiveXmlLoaded(ok)；无任务服务时同步执行、返回前信号已发
  //（测试/小环境行为与旧路径一致）。文件不存在同步返回 false（快速失败）。
  bool loadComprehensiveXmlAsync(const QString &xmlPath, PaleoTaskService *svc);

  // 加载并装配单井 LAS 曲线（支持关联地层分层道与 1-4 根曲线分道合并显示）
  bool loadLasCurves(const QString &wellName, const QVector<CurveData> &curves,
                     const QVector<FormationInterval> &formations = {});
  // 图片道（catalog core/lab_analysis 井附件照片，depthMd 锚）——LAS 装配后
  // 由壳喂入：留档 m_data.images、深度范围扩到盖住锚位、追加一条 ImageTrack
  //（默认标题「岩心照片」，可删/复制走既有 trackops）。空集 = 空操作。
  void setCoreImages(const QVector<ImageDepthItem> &items);
  // 岩性道（解释岩性或岩屑录井）。LAS 装配后喂入；空集不造道。
  void setLithologyIntervals(const QVector<LithologyInterval> &items);

  // 设置并显示井名；reference=true 时徽章标识为参考井（辅助资料内的井，非测区井序列）
  void setWellName(const QString &name, bool reference = false);
  QString wellName() const { return m_wellName; }
  qlonglong modelWellId() const {return m_data.modelWellId;}
  bool isReferenceWell() const { return m_referenceWell; }

  // D1.8 会话键的项目段（未设置时 "default"）
  void setProjectName(const QString &project);
  QString projectName() const { return m_projectName; }

  // 获取当前装配的综合数据
  ComprehensiveWellData currentData() const { return m_data; }

  // 打开曲线道组合/解散管理对话框
  void openCurveConfigDialog();

  // ---- D2.x 深度交互面 ----
  QList<DepthBookmark> bookmarks() const { return m_bookmarks; }
  void setBookmarks(const QList<DepthBookmark> &bms);          // 测试/模板恢复入口
  bool addBookmark(const QString &name, double depth);         // D2.6
  bool jumpToBookmark(const QString &name);                    // 点击跳转
  void setDepthUnitFeet(bool feet);                            // D6.3
  bool depthUnitFeet() const { return m_depthFeet; }
  void setGapThresholdMeters(double meters);                   // D2.12
  double gapThresholdMeters() const { return m_gapThresholdM; }

  // ---- D1 深度装配链（wave/deepen-perf）：壳/derivedsink 经 io 解析后喂 ----
  // 井斜表（MD/井斜/方位）→ DepthTransform TVD；时深对（TVD m, TWT ms）→
  // TWT 副刻度 + 读数条。任一为空 = 该能力禁用（不猜表）。
  void applyDepthTables(const QVector<DeviationStation> &stations,
                        const QVector<QPair<double, double>> &tvdTwtPairs,
                        double kbElevation = std::numeric_limits<double>::quiet_NaN());
  void applyTimeDepthAlignment(const std::optional<seismic::TimeDepthModel> &model,
                              double shiftMs, const QString &status);
  bool hasDeviationSurvey() const { return m_depthTransform.hasDeviationSurvey(); }
  bool hasTimeDepthTable() const { return m_depthTransform.hasTimeDepthTable(); }
  double mdToTvd(double md) const { return m_depthTransform.mdToTvd(md); }
  double twtAtDepth(double md) const
  {
    return m_depthTransform.twtAtMd(md);
  }
  void clearDepthTables(); // 换井/换源时复位
  // D1：读数条尾缀（TVD/TWT；无表回空）——测试与壳侧状态显示共用
  QString depthReadoutSuffix(double md) const;

  // D2.3 标注钉（含持久化）
  QList<DepthPin> pins() const { return m_canvas ? m_canvas->pins() : QList<DepthPin>(); }
  void addPinAt(double depth, const QString &text);
  void clearPins();

  // 源数据路径（sidecar 挂靠；缺省空 = 无 sidecar 持久化）
  QString sourceDataPath() const { return m_sourceDataPath; }
  void setSourceDataPath(const QString &path);

  // ---- K2：Agent 临时显示（typed；句柄与 JSON 只在 ui/agentwelldisplayadapter）----
  // 实现在 panelagentdisplay.cpp。有效显示 = 用户原生基底 + 仍归 Agent 所有的
  // 覆盖；持久化一律写基底投影，用户在原生界面改过的字段按值对账移交用户。
  enum class AgentSidecarPolicy { Normal, ReadOnlyReport };
  // 须在装配数据前设置：Agent 打开栈内创建的面板遇坏 sidecar 只报告，不备份/
  // 覆盖/修复；普通用户打开保持 Normal。
  void setAgentSidecarPolicy(AgentSidecarPolicy policy);
  // 真实 MD 覆盖（曲线数据范围；识别无数据时的 0–1000 兜底）。
  AgentMdCoverage agentMdCoverage() const;
  bool agentAssembled() const; // 真实数据装配已完成
  // 可配置 = 普通测井曲线道（非 document-bound、非预测/置信度/优势相结果道）。
  bool agentTrackConfigurable(const WellTrack *track, QString *reasonCode = nullptr) const;
  // 仍归 Agent 所有的字段名（轨道级；curveIndex>=0 时追加该曲线的字段）。
  QStringList agentOwnedFields(const WellTrack *track, int curveIndex = -1) const;
  bool agentOwnsDepthView() const;
  int agentOverrideCount() const;
  // 坏 sidecar 且助手只读打开未修复：本会话该面板的附属数据改动不会持久化（回执事实）。
  bool agentSidecarWriteBlocked(QString *reason) const;
  quint64 agentDisplayRevision() const; // 任何显示/内容变化 +1（state_token 材料）
  // 显示修改：先整体校验后应用，失败零显示变更并给出机器码。changed 按补丁
  // 顺序给出实际改变的子集；回执以调用方随后回读为准。
  bool agentApplyTrackPatches(const QVector<AgentTrackPatchApply> &patches,
                              QVector<AgentTrackPatch> *changed, QString *code, QString *field);
  bool agentApplyCurveDisplay(WellTrack *track, int curveIndex,
                              const AgentCurveDisplayPatch &patch, QStringList *changed,
                              QString *code);
  bool agentApplyDepthView(const AgentDepthViewRequest &request, AgentDepthView *actual,
                           QString *code);
  // 只清仍归 Agent 所有的覆盖；已被用户接管的字段保持用户值。
  void agentClearOverrides(AgentClearReport *report);

  // ---- D3.x 编辑模式面（D3.14 工具条随 editMode 显隐） ----
  void setEditMode(bool on);
  bool editMode() const;
  // F7-1：工程只读态（WellCompositeView::setReadOnly 下发 / EditSession 只读）——
  // 拒绝钉注、书签、曲线覆盖层等附属 sidecar 写入并刷新相关控件可用态。
  void setReadOnly(bool readOnly, const QString &reason = QString());
  bool isReadOnly() const { return m_readOnly; }
  QString readOnlyReason() const { return m_readOnlyReason; }
  // 外部解释工作流拥有界线与撤销栈；预览组件只提供绘制和深度手势。
  void setBoundaryAnnotationMode(bool on, bool editable = true);
  EditSession *editSession() const { return m_editSession.get(); }

  // D3.9/D3.3 保存编辑：产派生文档意图信号 + sidecar 审计追加 + 标记已保存。
  // 返回 false = 无会话/无脏编辑，或壳登记派生版本失败（脏态保留可重试）。
  bool saveDerived();
  // 壳（derivedsink）登记结果同步回填：直连信号下在 saveDerived 的 emit 内
  // 被调用。ok=false 时 error 为失败原文——编辑会话保持脏态，不得 markSaved。
  void completeDerivedSave(bool ok, const QString &error);
  bool hasUnsavedDerivedEdits() const;
  // 关预览标签：保存走 saveDerived；放弃由调用方销毁面板；取消则留下。
  bool resolveUnsavedEdits();

  // D7.4 高对比模式
  void setHighContrast(bool on);
  bool highContrast() const { return m_highContrast; }

  // D1.10 隐藏道管理条（测试可达）
  HiddenTrackBar *hiddenBar() const { return m_hiddenBar; }

  // D2.11 读数条标签（测试可达）
  QLabel *readoutLabel() const { return m_lblReadout; }
  // P5 工作台外壳：隐藏嵌入式顶栏行与读数条（保留对象名供既有契约查找）。
  void setEmbeddedChromeVisible(bool visible);
  bool isEmbeddedChromeVisible() const;
  QWidget *topBarWidget() const { return m_topBar; }
  void triggerZoomIn();
  void triggerZoomOut();
  void triggerResetZoom();
  void triggerGotoDepth();
  void triggerConfigCurves();
  void triggerExportPdf();
  QString scaleComboText() const;
  void setScaleComboText(const QString &text);

  // ---- ResForm Vista 图件模板 / 专用道 / 工程井头框 / 岩石物理参数 ----
  void applyChartTemplate(const QString &templateId);
  QString currentChartTemplateId() const { return m_chartTemplateId; }
  int addTrackByTypeId(const QString &typeId);
  void setWellHeaderVisible(bool visible);
  bool isWellHeaderVisible() const;
  VistaPetrophys::PetroParams petroParams() const { return m_petroParams; }
  void setPetroParams(const VistaPetrophys::PetroParams &params);
  void refreshWellHeaderBanner();
  void notifyTracksLayoutChanged() { emit tracksLayoutChanged(); }

signals:
  void tracksLayoutChanged();
  void chartTemplateChanged(const QString &templateId);
  void previewVisibilityChanged(bool visible);
  void boundaryDepthEdited(const QString &name, double md, bool freePlacement);
  void faciesDataChanged(const WellComposite::ComprehensiveWellData &data);
  void faciesPredictionRequested();
  void faciesCancelRequested();
  void faciesModelsRequested();
  void faciesModelSelected(const QString &id);
  void faciesConfigurationRequested(const QString &url, const QString &key,
                                    bool allowInsecureHttp);
  void wellLoaded(const QString &wellName);
  // F2（goal/perf-systematize 簇2）：两段式 XML 装配终态（含同步路径；
  // ok=false = 解析失败——页面侧据此换装失败面）。
  // D3.3 派生版本意图：编辑落盘由壳/测试接（视图不写工程目录）。
  // D1（wave/deepen-perf）：追加 auditLines——壳侧 DERIVED 登记把逐条审计
  // 写进派生 XML「编辑审计」工作表（摘要字符串只够展示，不够落档）。
  void derivedDocumentReady(const WellComposite::ComprehensiveWellData &doc,
                            const QString &auditSummary,
                            const QStringList &auditLines);
  void comprehensiveXmlLoaded(bool ok); // F2：两段式 XML 装配终态
  // K2：真实数据装配终态（曲线道已建 = true；装配失败/无数据 = false）。
  void agentAssemblyFinished(bool ok);

public slots:
  // D2.7 Ctrl+G
  void openGotoDepthDialog();
  // 一键恢复默认测井查看模板（深度/地层/岩性/测井曲线×3/沉积相/层序）；保留预测结果道
  void restoreDefaultLayout();

public:
  // 当前道布局是否与默认模板一致（「恢复默认」按钮据此启用）
  bool isDefaultLayout() const;

protected:
  bool event(QEvent *event) override;

private slots:
  void exportCurrent(ExportEngine::Format format);      // D4.5/D4.6/D4.7
  void printCurrent();                                  // D4.8/D4.9
  void manageExportPresets();                           // D4.10
  void onIntervalSelected(double top, double bottom);   // D2.2
  void onPinCreateRequested(double depth);              // D2.3
  void onPinEditRequested(int pinIndex);                // D2.3
  void onTrackCsvRequested(int trackIndex);             // D1.5
  void onTrackConfigRequested(int trackIndex);          // D1.6
  void onTrackDuplicateRequested(int trackIndex);       // D1.5
  void onTrackVisibilityChanged(int trackIndex);        // D1.10 + D1.8 记忆
  void onTrackOrderOrWidthChanged();                    // D1.8 记忆
  void onBookmarkMenuAboutToShow();                     // D2.6
  void onMarkerMoved(const QString &name, double newDepth, bool freePlacement); // D3.1 接编辑栈

private:
  void setupPreviewFooter(QBoxLayout *root);
  void initVistaExtensions();
  bool m_wholeWellPreview = false;
  void clearFaciesPrediction();
  void setupUi();
  void setupFaciesChrome(QWidget *topBar, QBoxLayout *topLay,
                        const std::function<QString()> &themedBtnStyle);
  void setupTracksFromData(const ComprehensiveWellData &data);
  // F2：已解析数据的 GUI 线程装配（同步/异步路径共用；不碰文件）。
  void applyComprehensiveData(const ComprehensiveWellData &data, const QString &xmlPath, bool reference = true);
  void rebuildLegendData();
  void syncSessionToTracks(); // 编辑会话数据 → 画布道重同步
  void refreshTwtLabels();    // D1：时深表 → 深度标尺道 TWT 副刻度

  // D1.8 会话记忆读写（按井+项目）
  void saveSessionState() const;
  void restoreSessionState();
  void updateDefaultLayoutButton();
  void connectDefaultLayoutButton();
  void setupLayoutButtons(QWidget *topBar, QBoxLayout *topLay, const std::function<QString()> &style);
  QList<TrackSpec> currentSpecs(bool includeDocumentTracks = true) const;

  // ---- K2：Agent 临时显示的内部面（实现 panelagentdisplay.cpp）----
  // 去掉仍归 Agent 所有覆盖后的持久基底投影（会话道配置 / 道宽集用）。
  QList<TrackSpec> persistenceSpecs() const;
  // 道配置对话框把曲线显示键回写 sidecar：仍归 Agent 所有的键不写。
  QVariantMap agentProjectSidecarOverride(const std::shared_ptr<WellTrack> &track,
                                          const QString &curveName,
                                          const QVariantMap &edited) const;
  // 道配置对话框应用后（edited = 对话框差量，只含用户真正改动的键）：这些键移交
  // 用户，其余仍归 Agent 的键在重注入后补回，再按值对账。
  void agentAfterUserConfigDialog(const std::shared_ptr<WellTrack> &track, const QVariantMap &edited);
  bool agentApplying() const;
  bool agentSidecarReadOnlyPolicy() const;
  void agentNoteSidecarUntouched();
  void agentNoteReload();       // 重新装载：旧覆盖不复活
  void agentNoteAssembled(bool ok = true); // 真实装配终态（失败/无数据也算终态）
  void agentReconcile();        // 按值对账（只读显示值，不落盘）
  void agentNoteUserDisplayChange();    // 用户来源的显示变化（会话记忆落盘前）
  void agentNoteUserDepthNavigation();  // 用户显式测深导航：视窗覆盖移交
  class AgentDisplayState &agentDisplay(); // 懒建 + 懒接线（不进 setupUi）
  void applySpecsIncrementally(const QList<TrackSpec> &specs);

  // sidecar
  void loadSidecar();
  void saveSidecar();
  // 持久化 sidecar 并如实上报失败（返回是否落盘成功；无 store 返回 false）
  bool persistSidecar();
  // F7-1：面板只读或编辑会话只读（任一成立即拒绝附属 sidecar 写入）。
  bool readOnlyActive() const;
  QString readOnlyMessage() const;
  void refreshReadOnlyControls();

  // D3.6 指派应用（编辑会话内；分层名未识别时由用户显式指派）
  void applyStratAssignments(QVector<FormationInterval> *formations) const;

  QString m_wellName;
  bool m_referenceWell = false;
  QString m_projectName = QStringLiteral("default");
  QString m_sourceDataPath;
  ComprehensiveWellData m_data;

  bool m_depthFeet = false;   // D6.3
  double m_gapThresholdM = 0.0; // D2.12
  bool m_highContrast = false; // D7.4
  bool m_readOnly = false;     // F7-1：工程只读态（拒绝 sidecar 写入）
  QString m_readOnlyReason;
  DepthTransform m_depthTransform; // D1：井斜/时深装配（壳喂）

  QList<DepthBookmark> m_bookmarks;
  std::unique_ptr<WellCompositeStore> m_store;
  // K2：Agent 临时显示状态（shared_ptr 以支持不完整类型；懒建于首次装载/访问）。
  std::shared_ptr<class AgentDisplayState> m_agentDisplay;

  // D3.x 编辑会话（undo 栈/脏状态/审计；Phase 3 交付物）
  std::unique_ptr<EditSession> m_editSession;
  int m_xmlLoadSeq = 0; // F2：两段式 XML 世代号（换源/重入后旧结果丢弃）
  // #1386：派生登记结果回填（saveDerived 内重置；未回填 = 无 sink 接线的裸面板）
  bool m_derivedSaveReported = false;
  bool m_derivedSaveOk = false;
  QString m_derivedSaveError;

  QWidget *m_topBar = nullptr;
  QWidget *m_topBarRow = nullptr;
  QWidget *m_readoutBar = nullptr;
  QLabel *m_lblWellName = nullptr;
  QComboBox *m_scaleCombo = nullptr;
  QToolButton *m_btnZoomOut = nullptr;
  QLabel *m_lblZoom = nullptr;
  QToolButton *m_btnZoomIn = nullptr;
  QToolButton *m_btnResetZoom = nullptr;
  QToolButton *m_btnConfigCurves = nullptr;
  QToolButton *m_btnDefaultLayout = nullptr; // 一键恢复默认测井查看
  QToolButton *m_btnBookmarks = nullptr;
  QToolButton *m_btnGoto = nullptr;
  QToolButton *m_btnSnap = nullptr;
  QToolButton *m_btnExport = nullptr;   // D4.5–D4.10 导出菜单入口
  QToolButton *m_btnEdit = nullptr;     // D3.1/D3.14 TOPs 编辑模式
  bool m_boundaryAnnotationMode = false;
  bool m_boundaryAnnotationEditable = false;
  QToolButton *m_btnSaveDerived = nullptr; // D1：保存派生版本（→壳 DERIVED 登记）
  QLabel *m_lblStatus = nullptr;
  QLabel *m_lblReadout = nullptr;       // D2.11
  QToolButton *m_btnPredictFacies = nullptr, *m_btnCancelFacies = nullptr;
  QToolButton *m_btnFaciesService = nullptr, *m_btnRefreshFacies = nullptr, *m_btnShowFacies = nullptr;
  QComboBox *m_faciesModel = nullptr;
  QComboBox *m_faciesStratTrack = nullptr;
  QLabel *m_faciesStatus = nullptr;
  QLabel *m_analysisUnitLabel = nullptr;
  QPointer<SelectionContext> m_selectionContext;
  QPointer<WellFaciesWorkflow> m_faciesWorkflow;
  QString m_faciesPlan; // 逐地层组预测计划摘要（功能层给，面板只渲染）
  bool m_faciesReady = false;
  std::shared_ptr<WellTrack> m_predictionTrack, m_confidenceTrack;
  QVector<std::shared_ptr<WellTrack>> m_dominantTracks; // 优势相道（组/段各一道）

  WellCompositeCanvas *m_canvas = nullptr;
  WellPositionLegendWidget *m_legendWidget = nullptr;
  HiddenTrackBar *m_hiddenBar = nullptr;
  WellHeaderBanner *m_wellHeaderBanner = nullptr;
  QString m_chartTemplateId = QStringLiteral("default");
  VistaPetrophys::PetroParams m_petroParams;
};

} // namespace WellComposite
