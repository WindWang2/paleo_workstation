// 层：视图
#include <QLabel>
// seismic3dviewpanel_volume — 换体入口 TU（full-audit-20261020 自 viewpanel
// 主文件拆出，file 预算纪律 1827 冻结值不涨）：#158 在途切片顶替 +
// D-05 面板侧派生内容弃置（缓存清空/世代号/回退弹回/§35 reason tooltip）。
#include <algorithm>
#include "seismic3dviewpanel.h"
#include "seismic3dviewpanel_agent.h"
#include "seismic3dviewportwidget.h"
#include "../../qgis/qgisuiutils.h"
#include <QComboBox>
#include <QSlider>
#include <QSpinBox>
#include <QToolButton>
#include <QWidget>
#include <QScrollArea>
#include <QTimer>

// SF-1（full-audit-20261020）：视图侧堆叠层清理入口定义在此 TU——
// viewportwidget 主文件 1003 冻结值不涨（file-budget/ui-size 只缩不涨纪律）。
void seismic::Seismic3DViewportWidget::clearStackLayers() {
    // PW-098：清掉的堆叠层不应在上下文重建后复活
    replayProperty_.erase(std::remove_if(replayProperty_.begin(), replayProperty_.end(),
                                         [](const PendingPropertySlice &item) { return item.stack; }),
                          replayProperty_.end());
    if (glInitialized_) {
        makeCurrent();
        sliceRenderer_.ClearStackLayers(this);
        doneCurrent();
    }
    update();
}

namespace seismic {

void Seismic3DViewportWidget::restoreCamera(const SeismicCameraController::CameraState &state) {
    camera_.setExactNativeState(state);initialFitDone_=true;update();
}

void Seismic3DViewPanel::updateQualityLabel(const QString &quality) {
    const auto vol=volume();
    const bool isPreview = vol&&qint64(vol->InlineCount())*vol->XlineCount()>2000000;
    const QString text = isPreview
        ?tr("预览：IL/XL ≤128 道，时间面 ≤64×48；完整分辨率见二维视图")
        :(quality.isEmpty() ? QString() : QStringLiteral("LOD %1").arg(quality));
    qualityLabel_->setText(isPreview ? tr("预览模式") : text);
    qualityLabel_->setToolTip(text);
    qualityLabel_->setVisible(!text.isEmpty());
    emit lodChanged(text);
}

bool Seismic3DViewPanel::promoteIndexedVolume(std::shared_ptr<SgyVolume> next) {
    const auto previous=volume();
    if(!previous||!next||!previous->IsRuleBased()||next->IsRuleBased()||!next->IsIndexComplete()||previous->Path()!=next->Path())return false;
    agentBridge().beforePromotionCameraCapture();
    const auto state=viewport_->camera().state();
    const int il=currentInline(),xl=currentCrossline(),sample=currentTimeSample();
    setVolume(next);
    setInline(next->FindNearestInlineValue(il));setCrossline(next->FindNearestXlineValue(xl));
    setTimeSample(std::clamp(sample,0,next->SampleMax()));
    agentBridge().restorePromotedCamera(state);
    if(property("fullPrecisionAfterIndex").toBool()&&!pagedPath_.isEmpty())lodRefineTimer_->start(0);
    return true;
}

void Seismic3DViewPanel::setVolume(std::shared_ptr<SgyVolume> volume) {
    agentBridge().beforeVolumeChange();
    // #158：换体/清体先中止旧体在途的切片读取（结果按槽位句柄丢弃）。
    for (std::size_t si = 0; si < slotTasks_.size(); ++si)
        supersedeInFlightSlice(si);
    // D-05（full-audit-20261020）：换体同时弃置面板侧派生内容——旧体堆叠层/
    // 任意剖面不得贴新体几何（applyTransferFunction 也不会再重喂旧缓存）；
    // stackExtracting_ 残留 true 会永久挡住新体的堆叠请求；世代号让仍在途
    // 的旧体回调（无槽位句柄可顶替）整体作废。
    ++volumeGeneration_;
    // Old-generation callbacks intentionally do not touch the new volume.
    // Release their slot state here so promotion cannot strand all three reads.
    inlineExtracting_ = crosslineExtracting_ = timeExtracting_ = false;
    pendingInline_ = pendingCrossline_ = pendingTime_ = -1;
    slotTasks_.fill(nullptr); slotSuperseded_.fill(false); cachedReady_.fill(false);
    cachedStackReady_.fill(false);
    cachedStackImages_.fill({});
    cachedStackSamples_.fill({});
    cachedLineReady_ = false;
    cachedLinePath_.clear();
    cachedLineImage_ = {};
    stackExtracting_ = false;
    slotCoarse_.fill(false);
    viewport_->setVolume(volume);
    viewport_->clearLineSection(); // 旧体任意剖面 GPU 槽位一并弃置（isLineSectionReady 归零）
    viewport_->clearStackLayers(); // SF-1：旧体堆叠层 GPU ready 态一并弃置（新体取数失败不残留）
    if (fallback_)
        fallback_->clearSlices(); // 旧体 CPU 画面不得冒充新内容

    const bool loaded = volume && volume->IsLoaded();
    // 无体（如切到无地震的工程）时切片控件禁用，不再对旧 SEG-Y 发起读取。
    // §35/D-10（full-audit-20261020）：禁用必须带 reason tooltip。
    const QString sliceReason = loaded
        ? QString()
        : tr("先在数据管理导入并加载地震体（带坐标），切片控件方可使用");
    for (QWidget *w : {static_cast<QWidget *>(inlineSlider_), static_cast<QWidget *>(inlineSpin_),
                       static_cast<QWidget *>(xlineSlider_), static_cast<QWidget *>(xlineSpin_),
                       static_cast<QWidget *>(timeSlider_), static_cast<QWidget *>(timeSpin_)})
        if (w) {
            w->setEnabled(loaded);
            w->setToolTip(sliceReason);
        }
    if (!loaded) {
        // 清到无体后旧体的质量/内存告警/时间读数与分页 LOD 状态一并复位。
        updateQualityLabel(QString());
        if (memoryHintLabel_)
            memoryHintLabel_->clear();
        if (memoryHintBar_)
            memoryHintBar_->hide();
        if (timeMsLabel_)
            timeMsLabel_->clear();
        pagedPath_.clear();
        activeLod_ = 0;
        coarsestLod_ = 0;
        if (lodRefineTimer_)
            lodRefineTimer_->stop();
        return;
    }

    const int inlMin = volume->InlineMin();
    const int inlMax = volume->InlineMax();
    const int xlMin = volume->XlineMin();
    const int xlMax = volume->XlineMax();
    const int sampleMax = volume->SampleMax();

    inlineSlider_->blockSignals(true);
    inlineSpin_->blockSignals(true);
    inlineSlider_->setRange(inlMin, inlMax);
    inlineSpin_->setRange(inlMin, inlMax);
    // 数值中点未必是真实测线号（测网步长>1/边缘缺线很常见），吸附到
    // 最近真实线号——否则初始提取静默失败，视口只剩包围盒线框。
    const int midInl = volume->FindNearestInlineValue((inlMin + inlMax) / 2.0);
    inlineSlider_->setValue(midInl);
    inlineSpin_->setValue(midInl);
    inlineSlider_->blockSignals(false);
    inlineSpin_->blockSignals(false);

    xlineSlider_->blockSignals(true);
    xlineSpin_->blockSignals(true);
    xlineSlider_->setRange(xlMin, xlMax);
    xlineSpin_->setRange(xlMin, xlMax);
    const int midXl = volume->FindNearestXlineValue((xlMin + xlMax) / 2.0);
    xlineSlider_->setValue(midXl);
    xlineSpin_->setValue(midXl);
    xlineSlider_->blockSignals(false);
    xlineSpin_->blockSignals(false);

    timeSlider_->blockSignals(true);
    timeSpin_->blockSignals(true);
    timeSlider_->setRange(0, sampleMax);
    timeSpin_->setRange(0, sampleMax);
    const int midTime = sampleMax / 2;
    timeSlider_->setValue(midTime);
    timeSpin_->setValue(midTime);
    timeSlider_->blockSignals(false);
    timeSpin_->blockSignals(false);

    updateTimeMsLabel(midTime);

    // Initial 3D slices extraction
    requestSliceUpdate(SeismicSliceSlot::Inline, SgySliceType::Inline, midInl);
    requestSliceUpdate(SeismicSliceSlot::Crossline, SgySliceType::Xline, midXl);
    requestSliceUpdate(SeismicSliceSlot::Time, SgySliceType::Time, midTime);

    checkMemoryBudget(); // D3.8 体量 > RAM/2 → 提示分页通道
    if (qint64(volume->InlineCount()) * volume->XlineCount() > 2000000)
        updateQualityLabel(tr("预览：IL/XL ≤128 道，时间面 ≤64×48；完整分辨率见二维视图"));

    // 体积变化时重发体渲染堆叠层
    if (stackMode_)
        requestStackLayers();
}

void Seismic3DViewPanel::setEmbeddedToolbarVisible(bool visible) {
    if (!topBar_)
        return;
    topBar_->setVisible(visible);
    // topBar_ 被 PaleoToolRow 包裹（父链：viewport → QScrollArea）；宿主须同步显隐，
    // 否则隐藏顶栏后仍留下空滚动行。isEmbeddedToolbarVisible 仍以 topBar_ 为准。
    if (QWidget *vp = topBar_->parentWidget())
        if (auto *host = qobject_cast<QScrollArea *>(vp->parentWidget()))
            host->setVisible(visible);
}

bool Seismic3DViewPanel::isEmbeddedToolbarVisible() const {
    return topBar_ && !topBar_->isHidden();
}

void Seismic3DViewPanel::triggerPresetView(SeismicCameraController::PresetView preset) {
    if (viewport_)
        viewport_->setPresetView(preset);
}

void Seismic3DViewPanel::triggerFitToBounds() {
    if (viewport_)
        viewport_->fitToBounds();
}

void Seismic3DViewPanel::setFrameVisibleFromHost(bool visible) {
    if (btnFrame_)
        btnFrame_->setChecked(visible);
    else if (viewport_)
        viewport_->setFrameVisible(visible);
}

void Seismic3DViewPanel::setSliceVisibleFromHost(SeismicSliceSlot slot, bool visible) {
    QToolButton *btn = nullptr;
    if (slot == SeismicSliceSlot::Inline)
        btn = btnInline_;
    else if (slot == SeismicSliceSlot::Crossline)
        btn = btnCrossline_;
    else if (slot == SeismicSliceSlot::Time)
        btn = btnTime_;
    if (btn)
        btn->setChecked(visible);
    else if (viewport_)
        viewport_->setSlotVisible(slot, visible);
}

bool Seismic3DViewPanel::isFrameVisibleFromHost() const {
    return btnFrame_ ? btnFrame_->isChecked() : (viewport_ && viewport_->isFrameVisible());
}

bool Seismic3DViewPanel::isSliceVisibleFromHost(SeismicSliceSlot slot) const {
    if (slot == SeismicSliceSlot::Inline && btnInline_)
        return btnInline_->isChecked();
    if (slot == SeismicSliceSlot::Crossline && btnCrossline_)
        return btnCrossline_->isChecked();
    if (slot == SeismicSliceSlot::Time && btnTime_)
        return btnTime_->isChecked();
    return viewport_ && viewport_->isSlotVisible(slot);
}

void Seismic3DViewPanel::openCustomColorMapEditor() {
    if (!cboColorMap_ || !btnCmapEdit_)
        return;
    // 「自定义…」本身不着色。先回到上次真正生效的档，再开编辑器；
    // 取消或非法控制点时标签与画面仍是那一档。
    const int applied = cboColorMap_->property("paleo.cmapApplied").toInt();
    cboColorMap_->blockSignals(true);
    cboColorMap_->setCurrentIndex(applied);
    cboColorMap_->blockSignals(false);
    btnCmapEdit_->click();
}

void Seismic3DViewPanel::applyCustomColorStops(const QVector<Seismic3DColorStop> &stops) {
    agentBridge().noteUserField(QStringLiteral("color"));
    cmap_.setName(tr("自定义"));
    cmap_.setStops(stops);
    customCmapActive_ = true;
    if (cboColorMap_) {
        cboColorMap_->blockSignals(true);
        cboColorMap_->setCurrentIndex(cboColorMap_->count() - 1);
        cboColorMap_->blockSignals(false);
        cboColorMap_->setProperty("paleo.cmapApplied", cboColorMap_->count() - 1);
    }
    for (int slot = 0; slot < 3; ++slot)
        if (cachedReady_[static_cast<std::size_t>(slot)])
            recolorizeSlice(static_cast<SeismicSliceSlot>(slot));
}

void Seismic3DViewPanel::finishStackLayer(bool applied, const QString &error, int &remaining,
                                         int &failed, QString &lastError) {
    if (!applied) {
        ++failed;
        if (!error.isEmpty())
            lastError = error;
    }
    if (--remaining != 0)
        return;
    stackExtracting_ = false;
    if (failed <= 0 || !stackMode_)
        return;
    const QString why = lastError.isEmpty()
        ? tr("体渲染有 %1 层切片提取失败").arg(failed)
        : tr("体渲染有 %1 层切片提取失败：%2").arg(failed).arg(lastError);
    paleo::qgis::logMessage(why, QStringLiteral("Seismic3D"), paleo::qgis::LogLevel::Warning);
    showInlineWarning(why);
    if (failed < stackTargetLayers_)
        return;
    if (btnStack_ && btnStack_->isChecked())
        btnStack_->setChecked(false);
    else if (stackMode_)
        setStackModeEnabled(false);
}

} // namespace seismic
