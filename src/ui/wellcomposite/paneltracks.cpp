// 层：视图
// 综合图面板·道编排与会话（编辑会话同步、相工作流、道操作槽、spec 增量、会话记忆）——自 wellcompositepanel.cpp 拆出（方向 66，行为零变更）
#include "wellcompositepanel.h"
#include "../../workflow/wellfaciesworkflow.h"
#include "../../linkage/selectioncontext.h"
#include "editsession.h"
#include "wellpositionlegendwidget.h"
#include "trackconfigdialog.h"
#include "hiddentrackbar.h"
#include "trackops.h"
#include "trackregistry.h"
#include <QDialog>
#include "../paleofiledialog.h"
#include <QSaveFile>
#include <QSet>
#include <algorithm>
#include <QMap>
#include "../notifications/paleonotify.h"
#include <QSignalBlocker>
#include <QScrollBar>

namespace WellComposite
{

// 编辑会话数据 → 画布道重同步（undo/redo/编辑后统一走这里）
void WellCompositePanel::syncSessionToTracks()
{
  if (!m_editSession)
    return;
  const auto &doc = m_editSession->document();
  m_canvas->setMarkerLines(doc.standardHorizons);

  for (const auto &t : m_canvas->tracks())
  {
    if (!t)
      continue;
    if (t->type() == TrackType::Formation)
    {
      auto ft = std::static_pointer_cast<FormationTrack>(t);
      // 层序/砂层组同为 FormationTrack 但数据源不同——按数据源身份路由，
      // 不能按标题（用户可经道配置改名，改名层序道曾被分层区间覆盖）。
      switch (ft->source())
      {
        case FormationTrack::FormationSource::Sequence:
          ft->setIntervals(doc.sequenceIntervals);
          break;
        case FormationTrack::FormationSource::SandGroup:
          break; // 砂层组不受分层编辑会话同步（与旧标题判据同语义）
        case FormationTrack::FormationSource::Layers:
          if (!doc.formationIntervals.isEmpty())
          {
            QVector<FormationInterval> byType;
            for (const auto &fi : doc.formationIntervals)
              if (fi.unitType == ft->title())
                byType.append(fi);
            ft->setIntervals(byType.isEmpty() ? doc.formationIntervals : byType);
          }
          break;
      }
    }
    else if (t->type() == TrackType::Lithology)
    {
      auto lt = std::static_pointer_cast<LithologyTrack>(t);
      lt->setIntervals(doc.lithologyIntervals);
    }
    else if (t->type() == TrackType::FaciesCompound && t != m_predictionTrack)
    {
      auto fc = std::static_pointer_cast<FaciesCompoundTrack>(t);
      fc->setIntervals(doc.faciesIntervals);
    }
    else if (t->type() == TrackType::StratigraphyCompound)
    {
      auto sc = std::static_pointer_cast<StratigraphyCompoundTrack>(t);
      if (!doc.stratigraphyIntervals.isEmpty())
        sc->setIntervals(doc.stratigraphyIntervals);
    }
  }
  m_canvas->updateAll();
  emit faciesDataChanged(doc);
}

void WellCompositePanel::bindFaciesWorkflow(WellFaciesWorkflow *workflow) {
  if (!workflow || m_faciesWorkflow || property("comparisonPreview").toBool()) return;
  m_faciesWorkflow = workflow;
  workflow->setAllowPartialPrediction(m_wholeWellPreview);
  connect(this, &WellCompositePanel::faciesDataChanged, workflow, &WellFaciesWorkflow::setData);
  connect(this, &WellCompositePanel::faciesPredictionRequested, workflow, &WellFaciesWorkflow::run);
  connect(this, &WellCompositePanel::faciesCancelRequested, workflow, &WellFaciesWorkflow::cancel);
  connect(this, &WellCompositePanel::faciesModelsRequested, workflow, &WellFaciesWorkflow::refreshModels);
  connect(this, &WellCompositePanel::faciesModelSelected, workflow, &WellFaciesWorkflow::selectModel);
  connect(this, &WellCompositePanel::faciesConfigurationRequested, workflow, [workflow](const QString &url, const QString &key, bool allowInsecureHttp) {
    WellFaciesConfig config; config.baseUrl = QUrl(url); config.apiKey = key.toUtf8(); config.allowInsecureHttp = allowInsecureHttp; workflow->configure(config);
  });
  connect(workflow, &WellFaciesWorkflow::modelsChanged, this, [this](const QVariantList &models) {
    QSignalBlocker block(m_faciesModel); m_faciesModel->clear();
    for (const auto &v : models) {
      const auto m = v.toMap(); m_faciesModel->addItem(m.value("name").toString(), m.value("id"));
      m_faciesModel->setItemData(m_faciesModel->count()-1, m.value("requirements"), Qt::ToolTipRole);
      if (m.value("selected").toBool()) m_faciesModel->setCurrentIndex(m_faciesModel->count()-1);
    }
  });
  connect(workflow, &WellFaciesWorkflow::planChanged, this, [this](const QString &summary) { m_faciesPlan = summary; });
  connect(workflow, &WellFaciesWorkflow::availabilityChanged, this, [this](bool ready, const QString &reason) {
    m_faciesReady = ready;
    const bool busy = m_btnCancelFacies->isEnabled();
    if (!busy)
      m_btnPredictFacies->setEnabled(true);
    const QString modelTip = tr("%1\n模型可用于全部地层段；按实际地层组组织任务，模型的组名标注不限制预测范围")
                                 .arg(m_faciesModel->currentData(Qt::ToolTipRole).toString());
    const QString predictTip = ready
        ? tr("提交当前井的对应井段预测相（按地层组逐组，逐组返回）：%1").arg(m_faciesPlan)
        : reason;
    m_faciesModel->setProperty("faciesIdleTip", modelTip);
    m_btnPredictFacies->setProperty("faciesIdleTip", predictTip);
    if (!busy) {
      m_faciesModel->setToolTip(modelTip);
      m_btnPredictFacies->setToolTip(predictTip.isEmpty() ? tr("测井相预测服务尚未连接") : predictTip);
    }
    m_faciesStatus->setText(ready ? tr("可预测：%1").arg(m_faciesPlan) : reason);
    m_faciesStatus->setToolTip(m_faciesStatus->text());
  });
  connect(workflow, &WellFaciesWorkflow::busyChanged, this, [this](bool busy) {
    m_btnCancelFacies->setEnabled(busy);
    m_btnCancelFacies->setToolTip(busy ? tr("停止本地等待（所有地层），服务端已受理任务继续执行")
                                       : tr("没有正在等待的预测"));
    const auto setBusyTip = [busy](QWidget *widget, const QString &busyTip, const QString &idleTip) {
      if (!widget)
        return;
      widget->setEnabled(!busy);
      widget->setToolTip(busy ? busyTip : idleTip);
    };
    const QString predictSaved = m_btnPredictFacies->property("faciesIdleTip").toString();
    const QString predictIdle = m_faciesReady
        ? tr("提交当前井的对应井段预测相（按地层组逐组，逐组返回）：%1").arg(m_faciesPlan)
        : (predictSaved.isEmpty() ? tr("测井相预测服务尚未连接") : predictSaved);
    const QString modelSaved = m_faciesModel->property("faciesIdleTip").toString();
    const QString modelIdle = modelSaved.isEmpty()
        ? tr("网络测井相模型版本；层段身份由上方分析层段决定，不在此下拉选择界面名。")
        : modelSaved;
    setBusyTip(m_btnPredictFacies, tr("预测进行中，不能再次提交"), predictIdle);
    setBusyTip(m_faciesModel, tr("预测进行中，不能更换模型"), modelIdle);
    setBusyTip(m_btnRefreshFacies, tr("预测进行中，不能刷新模型"),
               tr("获取网络服务当前可调用的模型及输入要求"));
    setBusyTip(m_btnFaciesService, tr("预测进行中，不能更改预测服务"),
               tr("设置测井相预测服务地址与 API 密钥"));
    if (m_faciesStratTrack)
      m_faciesStratTrack->setEnabled(!busy && !m_selectionContext && !m_wholeWellPreview);
    if(!busy&&m_wholeWellPreview&&property("locatePredictionOnReturn").toBool()){
      setProperty("locatePredictionOnReturn",false);
      if(m_predictionTrack){
        m_canvas->setScrollDepth(property("predictionFirstDepth").toDouble());
        m_canvas->syncScrollBars();qreal left=0;
        for(const auto &track:m_canvas->tracks()){
          if(track==m_predictionTrack)break;
          if(track->isVisible())left+=track->width();
        }
        for(auto *bar:m_canvas->findChildren<QScrollBar *>())
          if(bar->orientation()==Qt::Horizontal)bar->setValue(qMax(0,int(left-m_canvas->width()/3.0)));
      }
    }
  });
  const auto refreshStratTracks = [this, workflow] {
    if (!m_faciesStratTrack || !workflow) return;
    if (m_wholeWellPreview) {
      QSignalBlocker blocker(m_faciesStratTrack);m_faciesStratTrack->clear();
      m_faciesStratTrack->addItem(tr("整井（按地层组逐组）"));
      m_faciesStratTrack->setEnabled(false);
      m_faciesStratTrack->setToolTip(tr("整井预览按地层组逐组预测，范围已锁定，不能改选"));
      return;
    }
    if(m_selectionContext){
      QSignalBlocker blocker(m_faciesStratTrack);m_faciesStratTrack->clear();
      m_faciesStratTrack->addItem(m_selectionContext->activeUnit().displayName);m_faciesStratTrack->setEnabled(false);return;
    }
    const QVariantMap prev = m_faciesStratTrack->currentData().toMap();
    QSignalBlocker block(m_faciesStratTrack);
    m_faciesStratTrack->clear();
    m_faciesStratTrack->addItem(tr("跟随分析层段 / 全部地层组"), QVariantMap{});
    int selectIdx = 0;
    for (const auto &v : workflow->availableStratigraphicTracks()) {
      const auto t = v.toMap();
      const QString trackName = t.value(QStringLiteral("trackName")).toString();
      const QString schemeId = t.value(QStringLiteral("schemeId")).toString();
      for (const QString &unitName : t.value(QStringLiteral("unitNames")).toStringList()) {
        const QVariantMap itemData{{QStringLiteral("trackName"), trackName},
                                   {QStringLiteral("unitName"), unitName},
                                   {QStringLiteral("schemeId"), schemeId}};
        m_faciesStratTrack->addItem(QStringLiteral("%1 · %2").arg(trackName, unitName), itemData);
        if (!prev.isEmpty() && prev.value(QStringLiteral("trackName")) == trackName &&
            prev.value(QStringLiteral("unitName")) == unitName)
          selectIdx = m_faciesStratTrack->count() - 1;
      }
    }
    m_faciesStratTrack->setCurrentIndex(selectIdx);
  };
  connect(this, &WellCompositePanel::faciesDataChanged, this, [refreshStratTracks](const ComprehensiveWellData &) {
    refreshStratTracks();
  });
  connect(workflow, &WellFaciesWorkflow::statusChanged, m_faciesStatus, [this](const QString &text) { m_faciesStatus->setText(text);m_faciesStatus->setToolTip(text); });
  connect(workflow, &WellFaciesWorkflow::resultReady, this, &WellCompositePanel::showFaciesPrediction);
  connect(workflow, &WellFaciesWorkflow::resultCleared, this, &WellCompositePanel::clearFaciesPrediction);
  connect(workflow, &WellFaciesWorkflow::attributeAvailabilityChanged, this, [this](bool available, const QString &reason) {
    for (const auto &name : {"btnWellAttributes", "btnWellFormations", "btnWellFactors"}) if (auto *button = findChild<QToolButton *>(name)) {
      button->setEnabled(available);
      button->setToolTip(available && QString::fromLatin1(name) == QStringLiteral("btnWellAttributes")
          ? tr("查看或编辑井段岩性与相解释；沉积相道含源文件解释和预测回写值，可在图道配置中调整")
          : reason);
    }
  });
  connect(workflow, &WellFaciesWorkflow::attributesReady, this, &WellCompositePanel::showWellAttributes);
  for (const auto &entry : {qMakePair(QStringLiteral("btnWellAttributes"), false), qMakePair(QStringLiteral("btnWellFactors"), true)})
    if (auto *button = findChild<QToolButton *>(entry.first))
      connect(button, &QToolButton::clicked, workflow, [workflow, factors = entry.second] { workflow->requestAttributeTable(factors); });
  if (auto *button = findChild<QToolButton *>(QStringLiteral("btnWellFormations")))
    connect(button, &QToolButton::clicked, workflow, &WellFaciesWorkflow::requestFormationTable);
  workflow->setData(m_data);
  refreshStratTracks();
  if (m_selectionContext) workflow->setAnalysisUnit(m_selectionContext->activeUnit());
}
void WellCompositePanel::showWellAttributes(const ComprehensiveWellData &data) {
  m_data.lithologyIntervals = data.lithologyIntervals;
  m_data.faciesIntervals = data.faciesIntervals;
  bool hasLithology = false, hasFacies = false;
  for (int i = m_canvas->trackCount() - 1; i >= 0; --i) {
    const auto track = m_canvas->tracks().at(i);
    if (track->type() == TrackType::Lithology) {
      if (data.lithologyIntervals.isEmpty()) m_canvas->removeTrack(i);
      else { std::static_pointer_cast<LithologyTrack>(track)->setIntervals(data.lithologyIntervals); hasLithology = true; }
    } else if (track->type() == TrackType::FaciesCompound && track != m_predictionTrack) {
      if (data.faciesIntervals.isEmpty()) m_canvas->removeTrack(i);
      else { std::static_pointer_cast<FaciesCompoundTrack>(track)->setIntervals(data.faciesIntervals); hasFacies = true; }
    }
  }
  if (!hasLithology && !data.lithologyIntervals.isEmpty()) {
    auto track = std::make_shared<LithologyTrack>(tr("岩性"), 90.0);
    track->setIntervals(data.lithologyIntervals); m_canvas->addTrack(track);
  }
  if (!hasFacies && !data.faciesIntervals.isEmpty()) {
    auto track = std::make_shared<FaciesCompoundTrack>(tr("沉积相"), 180.0);
    track->setIntervals(data.faciesIntervals); m_canvas->addTrack(track);
  }
  if (m_legendWidget) m_legendWidget->setWellData(m_data);
  m_hiddenBar->setTracks(currentSpecs());
  updateDefaultLayoutButton();
  m_canvas->updateAll();
}
void WellCompositePanel::clearFaciesPrediction() {
  for (int i=m_canvas->trackCount()-1; i>=0; --i) {
    const auto track = m_canvas->tracks().at(i);
    if (track == m_predictionTrack || track == m_confidenceTrack || m_dominantTracks.contains(track)) m_canvas->removeTrack(i);
  }
  m_predictionTrack.reset(); m_confidenceTrack.reset(); m_dominantTracks.clear(); m_btnShowFacies->setEnabled(false);
  if (m_legendWidget) m_legendWidget->setWellData(m_data);
  m_btnShowFacies->setToolTip(tr("先运行测井相预测"));
}
void WellCompositePanel::showFaciesPrediction(const WellFaciesResult &result) {
  clearFaciesPrediction();
  auto legendData = m_data;
  legendData.faciesIntervals += result.hierarchyIntervals;
  if (m_legendWidget) m_legendWidget->setWellData(legendData);
  std::shared_ptr<WellTrack> labels;
  if (!result.hierarchyIntervals.isEmpty()) {
    auto track = std::make_shared<FaciesCompoundTrack>(tr("预测相"), 180.0);
    track->setIntervals(result.hierarchyIntervals);
    labels = track;
  } else {
    auto legacy = std::make_shared<TextTrack>(tr("预测相"), 120.0);
    legacy->setIntervals(result.intervals);
    legacy->setKeepTextVisible(true);
    labels = legacy;
  }
  auto confidence = std::make_shared<CurveTrack>(tr("预测置信度"), 140.0);
  confidence->setParticipatesInStandardLayout(false);
  confidence->addCurve(result.confidence);
  m_predictionTrack = labels; m_confidenceTrack = confidence;
  labels->setVisible(m_btnShowFacies->isChecked()); confidence->setVisible(m_btnShowFacies->isChecked());
  m_canvas->addTrack(labels); m_canvas->addTrack(confidence);
  // 优势相道：每个地层单位一块，文字 = 优势微相 + 占比；组、段两级都有时各一道。
  QMap<QString, QVector<TextInterval>> byLevel;
  for (const auto &d : result.dominant) {
    TextInterval interval;
    interval.topDepth = d.top; interval.bottomDepth = d.bottom; interval.category = d.formation;
    interval.text = (d.tie ? tr("%1 %2%（并列）") : tr("%1 %2%")).arg(d.dominant).arg(qRound(d.ratio * 100));
    byLevel[d.unitType] << interval;
  }
  QStringList levels{QStringLiteral("组"), QStringLiteral("段")};
  for (const auto &d : result.dominant) if (!levels.contains(d.unitType)) levels << d.unitType;
  for (const auto &level : levels) {
    if (!byLevel.contains(level)) continue;
    auto dominant = std::make_shared<TextTrack>(byLevel.size() > 1 ? tr("优势相（%1）").arg(level) : tr("优势相"), 120.0);
    dominant->setIntervals(byLevel.value(level)); dominant->setKeepTextVisible(true);
    dominant->setVisible(m_btnShowFacies->isChecked());
    m_dominantTracks << dominant; m_canvas->addTrack(dominant);
  }
  m_btnShowFacies->setEnabled(true);
  m_btnShowFacies->setToolTip(tr("显示或隐藏预测相、置信度和优势相；模型 %1 %2；任务 %3")
                            .arg(result.modelName, result.modelVersion, result.jobId));
  if(m_wholeWellPreview&&!result.intervals.isEmpty())setProperty("predictionFirstDepth",result.intervals.first().topDepth);
  m_canvas->updateAll();
}

// ----------------------------------------------------------------------------
// D1.5/D1.6/D1.10 道操作槽
// ----------------------------------------------------------------------------
void WellCompositePanel::onTrackCsvRequested(int trackIndex)
{
  const QString csv = m_canvas->trackCsvAt(trackIndex);
  if (csv.isEmpty())
    return;

  const QString suggested = QStringLiteral("%1_%2.csv").arg(m_wellName.isEmpty() ? QStringLiteral("well") : m_wellName,
                                                            m_canvas->tracks().at(trackIndex)->title());
  QString path = PaleoFileDialog::getSaveFileName(this, tr("导出该道 CSV"), suggested,
                                              QStringLiteral("CSV (*.csv)"));
  if (path.isEmpty())
    return;
  if (!path.endsWith(QStringLiteral(".csv"), Qt::CaseInsensitive))
    path += QStringLiteral(".csv");

  // 原子写 + 写满校验：旧实现 QFile Truncate 直写且丢弃 write() 返回值，
  // 磁盘满/路径失效时产出截断文件却仍提示「已导出」。
  QSaveFile f(path);
  const QByteArray payload = QByteArray("\xEF\xBB\xBF") + csv.toUtf8(); // UTF-8 BOM（Excel 中文兼容）
  if (!f.open(QIODevice::WriteOnly) || f.write(payload) != payload.size() || !f.commit())
  {
    const QString detail = f.errorString();
    f.cancelWriting();
    PaleoNotify::warning(this, tr("导出失败"),
                         tr("无法写入文件: %1%2")
                             .arg(path, detail.isEmpty() ? QString() : QStringLiteral("（") + detail + QStringLiteral("）")));
    return;
  }
  m_lblStatus->setText(tr("已导出: %1").arg(path));
}

void WellCompositePanel::onTrackConfigRequested(int trackIndex)
{
  if (trackIndex < 0 || trackIndex >= m_canvas->trackCount())
    return;
  if (readOnlyActive())
  {
    // F7-1：只读下拒绝道配置/曲线覆盖层 sidecar 写入入口。
    if (m_lblStatus)
      m_lblStatus->setText(readOnlyMessage());
    return;
  }

  const auto track = m_canvas->tracks().at(trackIndex); // 拷贝 shared_ptr：后续跨 exec()
  if (!track->documentTrackId().isEmpty())
  {
    const QString why = tr("文档绑定道不能在这里配置：曲线和样点来自井文档的当前测深窗口");
    if (m_lblStatus)
      m_lblStatus->setText(why);
    PaleoNotify::information(this, tr("道配置"), why);
    return;
  }
  TrackSpec initial = TrackRegistry::instance().captureSpec(track);
  if (initial.typeId.isEmpty())
    initial.typeId = TrackRegistry::typeIdForEnum(track->type());

  // 曲线族道：曲线池按「道内有效值优先」装配（同名曲线用道上的当前值替换池值）。
  // 旧实现直接传裸池值——对话框按池值预填、按池值做差，用户此前（或 sidecar
  // 覆盖层）设过的量程/单位/颜色/对数态在往返中被静默清空（D3.12 覆盖层
  // 从未被任何代码写入 sidecar）。
  QVector<CurveData> curvePool = TrackOps::combinedCurvePool(m_data.continuousCurves, m_data.discreteCurves);
  if (auto ct = std::dynamic_pointer_cast<CurveTrack>(track))
  {
    for (const auto &eff : ct->curves())
    {
      for (auto &pooled : curvePool)
      {
        if (pooled.name.compare(eff.name, Qt::CaseInsensitive) == 0)
        {
          pooled.minScale = eff.minScale;
          pooled.maxScale = eff.maxScale;
          pooled.isLogarithmic = eff.isLogarithmic;
          pooled.unit = eff.unit;
          pooled.color = eff.color;
          break;
        }
      }
    }
  }

  TrackConfigDialog dlg(initial, curvePool, this);
  if (dlg.exec() != QDialog::Accepted)
    return;

  const TrackSpec spec = dlg.resultSpec();
  track->setTitle(spec.title);
  track->setWidth(spec.width);
  track->setVisible(spec.visible);
  track->setPrintIncluded(spec.printIncluded);

  if (auto lt = std::dynamic_pointer_cast<LithologyTrack>(track))
  {
    lt->setGrainQuantum(spec.params.value(QStringLiteral("grainQuantum"), lt->grainQuantum()).toDouble());
    lt->setWidthEncoding(spec.params.value(QStringLiteral("widthEncoding"), lt->widthEncoding()).toBool());
  }
  if (auto ct = std::dynamic_pointer_cast<CurveTrack>(track))
  {
    ct->setShowGrid(spec.showGrid());
    ct->setGridDensity(spec.gridDensity());
    if (!spec.curveNames().isEmpty())
    {
      // 对话框只回差量覆盖；重注入以「道内当前有效覆盖」为基底合并差量，
      // 未改动的 sidecar/会话覆盖不得被裸 m_data 复位。
      TrackSpec injectSpec = spec;
      QVariantMap full = initial.curveOverrides();
      const QVariantMap edited = spec.curveOverrides();
      for (auto it = edited.constBegin(); it != edited.constEnd(); ++it)
      {
        QVariantMap one = full.value(it.key()).toMap();
        const QVariantMap diff = it.value().toMap();
        for (auto d = diff.constBegin(); d != diff.constEnd(); ++d)
          one.insert(d.key(), d.value());
        full.insert(it.key(), one);
      }
      injectSpec.setCurveOverrides(full);
      TrackOps::injectCurvesFromWellData(*ct, injectSpec, m_data);
    }
    // K2：对话框差量里的键移交用户；其余仍归 Agent 的键在重注入后补回。
    agentAfterUserConfigDialog(track, spec.curveOverrides());
    // D3.12：曲线覆盖层落 sidecar（此前只读不写，重开即丢）。
    // 合并口径：sidecar 已有条目保留，本次对话框的差量叠加进去——曲线未改时
    // 不产生差量，原有覆盖层不会被清空。
    if (m_store && !spec.curveNames().isEmpty() && !readOnlyActive())
    {
      QVariantMap merged = m_store->curveOverrides();
      const QVariantMap edited = spec.curveOverrides();
      bool curveDiff = false; // 没有任何曲线显示键变化：不重写 sidecar
      for (const QString &name : spec.curveNames())
      {
        // K2：仍归 Agent 所有的显示键不落 sidecar（原条目保持不动）。
        const QVariantMap diff =
            agentProjectSidecarOverride(track, name, edited.value(name).toMap());
        if (diff.isEmpty())
          continue;
        curveDiff = true;
        QVariantMap one = merged.value(name).toMap();
        for (auto it = diff.constBegin(); it != diff.constEnd(); ++it)
          one.insert(it.key(), it.value());
        merged.insert(name, one);
      }
      if (curveDiff)
      {
        m_store->setCurveOverrides(merged);
        persistSidecar();
      }
    }
  }
  m_canvas->updateAll();
  onTrackOrderOrWidthChanged();
}

void WellCompositePanel::onTrackDuplicateRequested(int trackIndex)
{
  if (trackIndex < 0 || trackIndex >= m_canvas->trackCount())
    return;
  auto dup = TrackOps::duplicateTrack(m_canvas->tracks().at(trackIndex));
  if (!dup)
    return;
  dup->setTitle(dup->title() + tr(" 副本"));
  m_canvas->insertTrack(trackIndex + 1, dup);
  if (m_hiddenBar)
    m_hiddenBar->setTracks(currentSpecs());
}

void WellCompositePanel::onTrackVisibilityChanged(int trackIndex)
{
  // D1.10 隐藏道管理条刷新
  m_hiddenBar->setTracks(currentSpecs());
  onTrackOrderOrWidthChanged();
}

void WellCompositePanel::onTrackOrderOrWidthChanged()
{
  // 隐藏道条缓存的是道序号（= 画布绝对下标）：重排/宽度变化后重建索引，
  // 否则旧 chip 点击会恢复到错误下标。
  if (m_hiddenBar)
    m_hiddenBar->setTracks(currentSpecs());
  // K2：Agent 应用期不落会话记忆（临时显示不持久化）；用户来源的变化先按值
  // 对账移交被改字段，再写去掉仍归 Agent 所有覆盖后的基底投影。
  if (agentApplying())
    return;
  agentNoteUserDisplayChange();
  updateDefaultLayoutButton();
  // D1.8 会话记忆（道序/宽度/显隐/打印开关）
  WellCompositeStore::saveSessionTracks(m_projectName, m_wellName, persistenceSpecs());

  // D1.4 宽度集合独立记忆（标题键）——与道配置同一份基底投影
  QVariantMap widths;
  for (const TrackSpec &spec : persistenceSpecs())
    widths.insert(spec.title, spec.width);
  WellCompositeStore::saveWidthSet(m_projectName, m_wellName, widths);
}

QList<TrackSpec> WellCompositePanel::currentSpecs(bool includeDocumentTracks) const
{
  QList<TrackSpec> specs;
  for (const auto &t : m_canvas->tracks())
  {
    if (!includeDocumentTracks && t && !t->documentTrackId().isEmpty())
      continue;
    TrackSpec spec = TrackRegistry::instance().captureSpec(t);
    if (spec.typeId.isEmpty() && t)
      spec.typeId = TrackRegistry::typeIdForEnum(t->type());
    specs << spec;
  }
  return specs;
}

void WellCompositePanel::applySpecsIncrementally(const QList<TrackSpec> &specs)
{
  // D1.1 道增删改不重建面板：按 spec 列表增量调整既有道（顺序/宽度/可见性/
  // 打印开关按「类型+标题」匹配）；旧自定义曲线道按名字从完整曲线池重建。
  if (specs.isEmpty())
    return;

  QList<std::shared_ptr<WellTrack>> reordered;
  QSet<QString> restoredCurves;
  for (const auto &spec : specs)
  {
    std::shared_ptr<WellTrack> match;
    for (const auto &track : m_canvas->tracks())
    {
      if (!track || reordered.contains(track)) continue;
      const bool legacyInterpretation = track != m_predictionTrack &&
          track->type() == TrackType::FaciesCompound &&
          (spec.title == tr("维护相") || spec.title == tr("沉积相") || spec.title == tr("井段相解释"));
      if (TrackRegistry::typeIdForEnum(track->type()) == spec.typeId &&
          (track->title() == spec.title || legacyInterpretation))
      { match = track; break; }
    }
    // 默认组合变更后，旧会话的自定义曲线道或扩展 Vista 道仍按原配置恢复。
    if (!match && spec.typeId == QStringLiteral("curve") && !spec.curveNames().isEmpty())
      match = TrackRegistry::instance().createTrack(spec);
    else if (!match && TrackRegistry::instance().contains(spec.typeId) &&
             spec.typeId != QStringLiteral("curve") && spec.typeId != QStringLiteral("gr") &&
             spec.typeId != QStringLiteral("discrete"))
    {
      match = TrackRegistry::instance().createTrack(spec);
      if (match)
        TrackOps::injectTrackData(match, spec, m_data, m_petroParams);
    }
    if (!match) continue;
    match->setWidth(spec.width);
    match->setVisible(spec.visible);
    match->setPrintIncluded(spec.printIncluded);
    if (auto litho = std::dynamic_pointer_cast<LithologyTrack>(match))
    {
      litho->setGrainQuantum(spec.params.value(QStringLiteral("grainQuantum"), litho->grainQuantum()).toDouble());
      litho->setWidthEncoding(spec.params.value(QStringLiteral("widthEncoding"), litho->widthEncoding()).toBool());
    }
    if (auto curve = std::dynamic_pointer_cast<CurveTrack>(match))
    {
      curve->setShowGrid(spec.showGrid());
      curve->setGridDensity(spec.gridDensity());
      if (!spec.curveNames().isEmpty())
      {
        const auto original = curve->curves();
        if (!TrackOps::injectCurvesFromWellData(*curve, spec, m_data))
        { curve->setCurves(original); continue; }
      }
      for (const auto &item : curve->curves()) restoredCurves.insert(item.name);
    }
    reordered << match;
  }
  // 新数据中的曲线保留默认可见性；已由旧配置恢复的曲线不再重复附加。
  // 旧会话没有三级层序/四级层序时，把这两道插回地层道右侧，避免被挤到图外。
  int cycleInsert = 0;
  for (int i = 0; i < reordered.size(); ++i)
    if (reordered.at(i) && reordered.at(i)->type() == TrackType::Formation)
      cycleInsert = i + 1;
  for (const auto &track : m_canvas->tracks())
  {
    if (!track || reordered.contains(track)) continue;
    if (auto curve = std::dynamic_pointer_cast<CurveTrack>(track))
    {
      auto remaining = curve->curves();
      remaining.erase(std::remove_if(remaining.begin(), remaining.end(), [&restoredCurves](const CurveData &c) {
        return restoredCurves.contains(c.name);
      }), remaining.end());
      if (remaining.isEmpty()) continue;
      curve->setCurves(remaining);
    }
    const bool cycle = track->type() == TrackType::Symbol && track->title().contains(QStringLiteral("层序"));
    if (cycle) { reordered.insert(cycleInsert, track); ++cycleInsert; }
    else reordered << track;
  }
  m_canvas->setTracks(reordered);
  m_canvas->syncScrollBars();
  m_canvas->updateAll();
}

void WellCompositePanel::saveSessionState() const
{
  if (m_wellName.isEmpty())
    return;
  // K2：写去掉仍归 Agent 所有覆盖后的基底投影（析构保存不得带入临时显示）。
  WellCompositeStore::saveSessionTracks(m_projectName, m_wellName, persistenceSpecs());
}

namespace
{
bool isResultTrack(const std::shared_ptr<WellTrack> &t, const std::shared_ptr<WellTrack> &prediction,
                   const std::shared_ptr<WellTrack> &confidence,
                   const QList<std::shared_ptr<WellTrack>> &dominant)
{
  return t && (t == prediction || t == confidence || dominant.contains(t));
}
} // namespace

bool WellCompositePanel::isDefaultLayout() const
{
  const ComprehensiveWellData doc = m_editSession ? m_editSession->document() : m_data;
  QList<TrackSpec> current;
  for (const auto &t : m_canvas->tracks())
  {
    if (!t || !t->documentTrackId().isEmpty() ||
        isResultTrack(t, m_predictionTrack, m_confidenceTrack, m_dominantTracks)) continue;
    TrackSpec spec = TrackRegistry::instance().captureSpec(t);
    if (spec.typeId.isEmpty()) spec.typeId = TrackRegistry::typeIdForEnum(t->type());
    current << spec;
  }
  QList<TrackSpec> defaults;
  for (const auto &t : TrackOps::defaultLayoutTracks(doc, m_scaleCombo->currentText()))
  {
    TrackSpec spec = TrackRegistry::instance().captureSpec(t);
    if (spec.typeId.isEmpty()) spec.typeId = TrackRegistry::typeIdForEnum(t->type());
    defaults << spec;
  }
  return TrackOps::layoutSignature(current) == TrackOps::layoutSignature(defaults);
}

void WellCompositePanel::updateDefaultLayoutButton()
{
  if (!m_btnDefaultLayout) return;
  const bool hasData = m_canvas && m_canvas->trackCount() > 0;
  const bool canRestore = hasData && !isDefaultLayout();
  m_btnDefaultLayout->setEnabled(canRestore);
  if (!hasData)
    m_btnDefaultLayout->setToolTip(tr("当前没有井道，不能恢复默认布局"));
  else if (!canRestore)
    m_btnDefaultLayout->setToolTip(tr("当前已经是默认测井查看，不必再恢复"));
  else
    m_btnDefaultLayout->setToolTip(
        tr("一键恢复默认测井查看：深度道、地层道、岩性道、三个测井曲线道（有 GR 时含 GR）、沉积相（相/亚相/微相）、层序（有数据时）"));
}

void WellCompositePanel::restoreDefaultLayout()
{
  const ComprehensiveWellData doc = m_editSession ? m_editSession->document() : m_data;
  m_chartTemplateId = QStringLiteral("default");
  auto tracks = TrackOps::defaultLayoutTracks(doc, m_scaleCombo->currentText());
  for (const auto &t : m_canvas->tracks())
    if (t && (!t->documentTrackId().isEmpty() ||
              isResultTrack(t, m_predictionTrack, m_confidenceTrack, m_dominantTracks)))
      tracks << t; // 文档绑定与预测结果独立于布局模板。
  m_canvas->setTracks(tracks);
  m_canvas->setScaleRatio(m_scaleCombo->currentText());
  m_canvas->setDepthUnitLabel(m_depthFeet ? QStringLiteral("ft") : QString());
  m_canvas->setHighContrast(m_highContrast);
  refreshTwtLabels();
  m_canvas->syncScrollBars();
  m_canvas->updateAll();
  m_hiddenBar->setTracks(currentSpecs());
  onTrackOrderOrWidthChanged(); // 记忆落盘 + 按钮复位
  refreshWellHeaderBanner();
  emit chartTemplateChanged(m_chartTemplateId);
}

void WellCompositePanel::restoreSessionState()
{
  if (m_wellName.isEmpty())
    return;
  const QList<TrackSpec> remembered = WellCompositeStore::loadSessionTracks(m_projectName, m_wellName);
  applySpecsIncrementally(remembered);
  m_hiddenBar->setTracks(currentSpecs());
}

} // namespace WellComposite
