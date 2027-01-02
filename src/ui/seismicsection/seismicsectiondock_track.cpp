// 层：视图
// 方向 65：goal/horizon-autotrack 种子追踪 + goal/horizon-3d 层位体传播。
// 两段都走 QPointer 迟到回调守卫；追踪合并替换是一步 undo（ReplacePicksCommand）。
#include "ui/seismicsection/seismicsectiondock_internal.h"

#include "domain/seismic/sectionaxis.h"

#include "services/seismictaskservice.h"

namespace seismic {

void SeismicSectionDockWidget::runTracking() {
    // goal/horizon-autotrack：多种子异步追踪（原 D4.2 单种子同步升级）。
    // 种子集 = 当前剖面、同层位的手动拾取（conf==1，D4.10 语义）；种子
    // pick 缺席时回落最后一个拾取。
    const auto fail = [this](const QString &reason) {
        if (m_pickPanel)
            m_pickPanel->showTrackError(reason);
    };
    if (m_interpretationReadOnly) {
        fail(tr("只读工程不能追踪同相轴"));
        return;
    }
    if (m_trackTask)
        return; // 在途中不重复触发（取消走 cancelTracking；按钮已是取消）
    const SeismicPick *seed = m_session.pickById(m_trackSeedPick);
    if (!seed && !m_session.picks.isEmpty())
        seed = &m_session.picks.last();
    if (!seed) {
        fail(tr("没有种子拾取（先在纵/横测线上拾取同相轴）"));
        return;
    }
    if (m_lastSlice.values.empty()) {
        fail(tr("当前剖面没有地震切片，无法追踪"));
        return;
    }

    const SectionRef ref = m_canvas->sectionRef();
    if (!ref.valid) {
        fail(tr("当前剖面身份无效，无法追踪"));
        return;
    }
    // opt-02：时间切片方向闸（与下方 propagationReadiness 的 NotInlineSection
    // 对称）——Time 方向下 m_lastSlice 仍是上一条垂直剖面，按 (Time, 采样号)
    // 伪身份追踪会产出垃圾拾取并入会话自动落盘。
    if (ref.type == SgySliceType::Time) {
        if (m_pickPanel)
            m_pickPanel->showTrackError(
                tr("追踪需以纵/横测线剖面为工作面（当前为时间切片）"));
        return;
    }
    // 按值捕获（异步回调点火时本函数栈已退——引用捕获会悬垂）
    const auto onSection = [ref](const SeismicPick &p) {
        return ref.type == SgySliceType::Inline ? p.inlineNo == ref.index
                                                : p.xlineNo == ref.index;
    };
    const auto colOf = [ref](const SeismicPick &p) {
        return sectionColumnForLine(ref.colLines, ref.colMin,
                                    ref.type == SgySliceType::Inline ? p.xlineNo : p.inlineNo);
    };
    const QString interpreter = seed->interpreter;
    const QString horizon = seed->horizonName;
    const double dtMsSeed = m_volume && m_volume->SampleIntervalUs() > 0
        ? m_volume->SampleIntervalUs() / 1000.0 : 2.0;
    QList<QPair<int, int>> seeds;
    for (const SeismicPick &p : m_session.picks)
        if (p.horizonName == horizon && p.confidence == 1.0f && onSection(p))
        {
            const int col = colOf(p);
            // #146：种子样点按 TWT 重算（旧会话 sampleIndex 可能未扣记录延迟）。
            const int sample = sectionSampleForTwt(p.twtMs, ref.t0Ms, dtMsSeed);
            if (col >= 0 && col < m_lastSlice.width && sample >= 0 && sample < m_lastSlice.height)
                seeds.append({col, sample});
        }
    if (seeds.isEmpty()) {
        fail(tr("当前剖面没有可用于追踪的手动拾取（置信度 1，且落在切片范围内）"));
        return;
    }

    const float dtMs = m_volume && m_volume->SampleIntervalUs() > 0
        ? m_volume->SampleIntervalUs() / 1000.0f : 2.0f;
    if (!m_taskService) {
        if (m_pickPanel)
            m_pickPanel->showTrackError(tr("地震任务服务未注入"));
        return; // A-W1：dock 构造不再自建私有服务，未注入时如实降级
    }
    if (m_pickPanel)
        m_pickPanel->setTrackingActive(true);
    QPointer<SeismicSectionDockWidget> guard(this); // 注入共享服务时迟到回调守卫
    const quint64 interpretationEpoch = m_interpretationEpoch;
    SeismicTrackOptions trackOptions = m_trackOptions;
    trackOptions.columnLines = ref.colLines; // #147
    trackOptions.startTimeMs = ref.t0Ms;     // #146
    m_trackTask = m_taskService->startHorizonTracking(
        m_lastSlice, ref.type, ref.index, ref.colMin, ref.colMax, seeds,
        trackOptions, interpreter, horizon, dtMs,
        [this, guard, horizon, colOf, onSection, interpretationEpoch](bool ok, const QList<SeismicPick> &picks,
                                                      const SeismicTrackReport &report,
                                                      const QString &error) {
            if (!guard || m_interpretationReadOnly || interpretationEpoch != m_interpretationEpoch)
                return;
            m_trackTask = nullptr;
            m_lastTrackReport = report;
            if (m_pickPanel)
            {
                m_pickPanel->setTrackingActive(false);
                if (ok)
                    m_pickPanel->showTrackReport(report);
                else if (!error.isEmpty())
                    m_pickPanel->showTrackError(error);
            }
            if (!ok)
            {
                emit trackingFinished(false);
                return;
            }
            // 合并替换（一步 undo）：同列新旧机器拾取取高置信；手动列不动
            QHash<int, const SeismicPick *> machineByCol;
            QSet<int> manualCols;
            for (const SeismicPick &p : m_session.picks)
            {
                if (p.horizonName != horizon || !onSection(p))
                    continue;
                const int col = colOf(p);
                if (col < 0 || col >= m_lastSlice.width)
                    continue;
                if (p.confidence == 1.0f)
                    manualCols.insert(col);
                else if (!machineByCol.contains(col))
                    machineByCol.insert(col, &p);
            }
            QList<SeismicPick> removed, added;
            for (const SeismicPick &p : picks)
            {
                const int col = colOf(p);
                if (manualCols.contains(col))
                    continue; // 手动优先（含种子列）：不覆盖不重复
                const auto it = machineByCol.constFind(col);
                if (it != machineByCol.constEnd())
                {
                    if (p.confidence > (*it)->confidence)
                    {
                        removed << *(*it);
                        added << p;
                    }
                }
                else
                {
                    added << p;
                }
            }
            if (!removed.isEmpty() || !added.isEmpty())
                m_undoStack->push(new ReplacePicksCommand(this, removed, added));
            emit trackingFinished(true);
        });
}

void SeismicSectionDockWidget::cancelTracking() {
    if (m_trackTask)
        m_trackTask->requestCancel();
}

void SeismicSectionDockWidget::cancelPendingInterpretation()
{
    // Reloading even the same file invalidates commands prepared for its old IDs.
    ++m_interpretationEpoch;
    cancelTracking();
    cancelVolumePropagation();
    m_trackTask.clear();
    m_propTask.clear();
    if (m_pickPanel) {
        m_pickPanel->setTrackingActive(false);
        m_pickPanel->setPropagateActive(false);
    }
}

// ---- goal/horizon-3d 层位 3D 体传播 ---------------------------------------

SeismicSectionDockWidget::PropagationReadiness
SeismicSectionDockWidget::propagationReadiness(QString *reason) const {
    if (!m_volume || !m_volume->IsLoaded()) {
        if (reason)
            *reason = tr("无可用地震体（先加载 SEG-Y）");
        return PropagationReadiness::NoVolume;
    }
    const SectionRef ref = m_canvas ? m_canvas->sectionRef() : SectionRef{};
    if (!ref.valid || ref.type != SgySliceType::Inline) {
        if (reason)
            *reason = tr("3D 传播需以 inline 剖面为种子剖面（当前非 inline 切片/任意线）");
        return PropagationReadiness::NotInlineSection;
    }
    // 空层位与执行侧同口径回落 H1（addPickFromCanvas 同样把空层位归一为 H1），
    // 否则就绪判定通配任意层位、执行却只找 H1，入口 Ready 后必然失败。
    const QString horizon = m_pickPanel && !m_pickPanel->currentHorizon().isEmpty()
                                ? m_pickPanel->currentHorizon()
                                : QStringLiteral("H1");
    const auto hasSeed = [ref, horizon](const SeismicPick &p) {
        return p.inlineNo == ref.index &&
               p.horizonName == horizon &&
               p.confidence == 1.0f; // 手动拾取为种子（机器拾取不自带起点权威）
    };
    for (const SeismicPick &p : m_session.picks)
        if (hasSeed(p)) {
            if (reason)
                reason->clear();
            return PropagationReadiness::Ready;
        }
    if (reason)
        *reason = tr("种子剖面无当前层位的手动拾取（先 Ctrl+左键 拾取）");
    return PropagationReadiness::NoSeeds;
}

void SeismicSectionDockWidget::runVolumePropagation() {
    if (m_interpretationReadOnly) {
        if (m_pickPanel)
            m_pickPanel->showTrackError(tr("只读工程不能做三维传播"));
        emit propagationFinished(false);
        return;
    }
    // goal/horizon-3d：种子剖面（当前 inline）手动拾取 → IL 全体滑窗扩散
    // → 层位面资产（DERIVED 锚源体版本）+ GeoTIFF 上图声明。结果不进会话
    // 拾取表——全体拾取集是图件级对象，非单剖面编辑对象（QC 走报告/图层）。
    if (m_propTask)
        return; // 在途中不重复触发（取消走 cancelVolumePropagation）
    QString reason;
    if (propagationReadiness(&reason) != PropagationReadiness::Ready) {
        if (m_pickPanel)
            m_pickPanel->showTrackError(reason);
        emit propagationFinished(false);
        return;
    }
    const SectionRef ref = m_canvas->sectionRef();
    const QString horizon = m_pickPanel && !m_pickPanel->currentHorizon().isEmpty()
                                ? m_pickPanel->currentHorizon()
                                : QStringLiteral("H1");
    QString interpreter;
    const double dtMsSeed = m_volume->SampleIntervalUs() > 0
                                ? m_volume->SampleIntervalUs() / 1000.0 : 2.0;
    SeismicTaskService::VolumePropagationRequest req;
    req.seedInline = ref.index;
    for (const SeismicPick &p : m_session.picks) {
        if (p.inlineNo != ref.index ||
            (!horizon.isEmpty() && p.horizonName != horizon) ||
            p.confidence != 1.0f)
            continue;
        // #146：种子样点按 TWT 重算（旧会话 sampleIndex 可能未扣记录延迟）
        const int sample = sectionSampleForTwt(p.twtMs, ref.t0Ms, dtMsSeed);
        if (sample >= 0 && sample < m_volume->SampleCount())
            req.seeds.append({p.xlineNo, sample}); // 种子域 = (xline 线号, 采样)
        if (interpreter.isEmpty())
            interpreter = p.interpreter;
    }
    if (req.seeds.isEmpty()) {
        if (m_pickPanel)
            m_pickPanel->showTrackError(tr("种子拾取无法换算到采样域（TWT 越界）"));
        emit propagationFinished(false);
        return;
    }
    req.windowSamples = m_trackOptions.windowSamples;
    req.maxSearchSamples = m_trackOptions.maxSearchSamples;
    req.correlationThreshold = m_trackOptions.correlationThreshold;
    req.dipHistoryPicks = m_trackOptions.dipHistoryPicks;
    req.startTimeMs = ref.t0Ms; // #146 记录延迟入 TWT 域
    req.interpreter = interpreter.isEmpty() ? tr("解释") : interpreter;
    req.horizonName = horizon;

    if (!m_taskService) {
        if (m_pickPanel)
            m_pickPanel->showTrackError(tr("地震任务服务未注入"));
        return; // A-W1：同 runTracking
    }
    if (m_pickPanel)
        m_pickPanel->setPropagateActive(true);
    QPointer<SeismicSectionDockWidget> guard(this); // 迟到回调守卫（同 runTracking）
    const quint64 interpretationEpoch = m_interpretationEpoch;
    m_propTask = m_taskService->startVolumePropagation(
        m_volume, req,
        [this, guard, horizon, interpretationEpoch](bool ok, const QList<SeismicPick> &picks,
                               const SeismicTrackReport &report,
                               const QString &error) {
            if (!guard || m_interpretationReadOnly || interpretationEpoch != m_interpretationEpoch)
                return;
            m_propTask = nullptr;
            if (m_pickPanel) {
                m_pickPanel->setPropagateActive(false);
                if (ok)
                    m_pickPanel->showTrackReport(report);
                else if (!error.isEmpty())
                    m_pickPanel->showTrackError(error);
            }
            if (!ok) {
                emit propagationFinished(false);
                return;
            }
            // DERIVED 资产登记（catalog 未注入 = 无登记上下文，如实报出）
            if (m_catalog) {
                LayerDeclaration decl;
                QString err;
                const QString path = SeismicTaskService::registerPropagatedHorizonAsset(
                    m_catalog, m_catalogAssetId, m_catalogVersionId, horizon,
                    picks, m_interpretationDir, &err, &decl);
                if (!path.isEmpty()) {
                    if (!decl.layerId.isEmpty())
                        emit horizonLayerDeclared(decl); // 上图（app 装配接 declare）
                } else if (m_pickPanel) {
                    m_pickPanel->showTrackError(tr("层位资产登记失败：%1").arg(err));
                }
            } else if (m_pickPanel) {
                m_pickPanel->showTrackError(
                    tr("追踪完成，但数据目录未连接，层位面未登记上图"));
            }
            emit propagationFinished(true);
        });
}

void SeismicSectionDockWidget::cancelVolumePropagation() {
    if (m_propTask)
        m_propTask->requestCancel();
}

} // namespace seismic
