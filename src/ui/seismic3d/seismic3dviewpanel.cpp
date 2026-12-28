// 层：视图
// token 例外：DESIGN 数据符号例外：井轨迹配色与色带编辑示例字符串，保存为数据样式。（tools/ui-token-exceptions.json 精确计数）。
#include "seismic3dviewpanel.h"
#include "seismic3dviewpanel_agent.h"
#include "ui/common/fitwidth.h"

#include "../paleotheme.h"
#include "domain/seismic/sgysectionbuilder.h"
#include "seismic3dtfeditor.h"
#include "services/paleotaskservice.h" // PaleoTask 完整类型（QPointer 在途句柄）

#include <QApplication>
#include <QCheckBox>
#include <QCoreApplication>
#include <QDialog>
#include <QMenu>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QRegularExpression>
#include <QTextEdit>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QDir>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QVBoxLayout>
#include <QGridLayout>
#include "../notifications/paleonotify.h"
#include <QSettings>
#include <QToolButton>
#include <QSlider>
#include <QSpinBox>
#include <QLabel>
#include <QFrame>
#include <QShowEvent>
#include <QTimer>

#include "../../qgis/qgisuiutils.h"

#if defined(Q_OS_UNIX)
#include <unistd.h>
#elif defined(Q_OS_WINDOWS)
#include <windows.h>
#endif
#include "seismic3dviewpanel_internal.h"

namespace seismic {

Seismic3DViewPanel::Seismic3DViewPanel(QWidget *parent)
    : QWidget(parent) {
    buildUi();
}

void Seismic3DViewPanel::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    // D3.9：看门狗只在真显示后计时（dock 初始隐藏，GL 要等首个 show 才建）。
    // 每次可见期重置重试预算——藏过再显给满额。
    if (!fallbackActive_ && !viewport_->isGlReady() && glWatchTimer_ &&
        !glWatchTimer_->isActive()) {
        glWatchRetries_ = 0;
        glWatchTimer_->start();
    }
}

void Seismic3DViewPanel::setTaskService(SeismicTaskService *taskSvc) {
    taskSvc_ = taskSvc;
}

void Seismic3DViewPanel::setPagedWorkspace(const QString &sf3pPath) {
    pagedPath_ = sf3pPath;
    coarsestLod_ = 0;
    activeLod_ = 0;
    if (pagedPath_.isEmpty()) {
        updateQualityLabel(QString());
        return;
    }
    if (!taskSvc_) {
        return;
    }
    // progressiveLod 打开：起步即最粗层，交互拖动便宜；静止后由精化定时器升 L0
    QPointer<Seismic3DViewPanel> guard(this);
    taskSvc_->startPagedOpen(pagedPath_, [guard](bool ok, const SeismicBackendStatus &status, const QString &) {
        if (!guard)
            return;
        if (!ok) {
            guard->updateQualityLabel(QStringLiteral("?"));
            return;
        }
        guard->coarsestLod_ = status.activeLod;
        guard->activeLod_ = status.activeLod;
        guard->updateQualityLabel(status.quality);
        guard->refreshVisibleSlices();
        // A2（wave/deepen-perf）：粗层首见后静止自动精化——此前要等用户拖一次
        // 滑杆才升 L0，默认视图永远停在 progressive 打开的最粗层。
        if (guard->activeLod_ != 0)
            guard->lodRefineTimer_->start();
    });
}

void Seismic3DViewPanel::onSliderPressed() {
    lodRefineTimer_->stop();
    if (!property("fullPrecisionAfterIndex").toBool() && !pagedPath_.isEmpty() && coarsestLod_ > 0 && activeLod_ != coarsestLod_)
        switchLod(coarsestLod_, /*refreshAfter=*/false);
    // D3.1 体渲染交互降采样：拖动期间只显示 4 层
    if (stackMode_)
        viewport_->setStackLayerCount(4);
}

void Seismic3DViewPanel::onSliderReleased() {
    if (!pagedPath_.isEmpty())
        lodRefineTimer_->start();
    // D3.1 静止精渲：回到全 16 层
    if (stackMode_)
        viewport_->setStackLayerCount(SeismicSliceRenderer::kMaxStackLayers);
}

void Seismic3DViewPanel::switchLod(int level, bool refreshAfter) {
    if (!taskSvc_ || pagedPath_.isEmpty() || lodSwitchInFlight_)
        return;
    lodSwitchInFlight_ = true;
    QPointer<Seismic3DViewPanel> guard(this);
    taskSvc_->startLodSwitch(pagedPath_, level,
                             [guard, level, refreshAfter](bool ok, const QString &quality, const QString &) {
        if (!guard)
            return;
        guard->lodSwitchInFlight_ = false;
        if (!ok)
            return;
        guard->activeLod_ = level;
        guard->updateQualityLabel(quality);
        if (refreshAfter)
            guard->refreshVisibleSlices(/*onlyStale=*/true); // A2：只补粗层槽位
    });
}

void Seismic3DViewPanel::refreshVisibleSlices(bool onlyStale) {
    auto vol = volume();
    if (!vol || !vol->IsLoaded())
        return;
    const struct { SeismicSliceSlot slot; SgySliceType type; int index; } wanted[3] = {
        {SeismicSliceSlot::Inline, SgySliceType::Inline, currentInline()},
        {SeismicSliceSlot::Crossline, SgySliceType::Xline, currentCrossline()},
        {SeismicSliceSlot::Time, SgySliceType::Time, currentTimeSample()},
    };
    for (int i = 0; i < 3; ++i) {
        // A2（wave/deepen-perf）：内容已是当前 LOD 层级（slotCoarse_=false 即
        // L0 产物）且索引未变的槽位跳过——拖动只动一个滑杆时，另外两个槽位
        // 的整组重取是纯冗余（改前每手势固定 3 请求，改后 1 请求）。
        if (onlyStale && !slotCoarse_[std::size_t(i)] && cachedReady_[std::size_t(i)] &&
            cachedIndex_[std::size_t(i)] == wanted[i].index)
            continue;
        requestSliceUpdate(wanted[i].slot, wanted[i].type, wanted[i].index);
    }
}

std::shared_ptr<SgyVolume> Seismic3DViewPanel::volume() const {
    return viewport_->volume();
}

void Seismic3DViewPanel::setInline(int inlineNo) {
    inlineSlider_->setValue(inlineNo);
}

void Seismic3DViewPanel::setCrossline(int xlineNo) {
    xlineSlider_->setValue(xlineNo);
}

void Seismic3DViewPanel::setTimeSample(int sampleIdx) {
    timeSlider_->setValue(sampleIdx);
}

int Seismic3DViewPanel::currentInline() const {
    return inlineSlider_->value();
}

int Seismic3DViewPanel::currentCrossline() const {
    return xlineSlider_->value();
}

int Seismic3DViewPanel::currentTimeSample() const {
    return timeSlider_->value();
}

void Seismic3DViewPanel::onInlineSliderChanged(int val) {
    if (auto vol = volume(); vol && vol->IsLoaded()) {
        const int snapped = vol->FindNearestInlineValue(val);
        if (snapped != val) {
            // 回填真实线号（重发 valueChanged → spin 同步 + 本函数以吸附值再入）
            inlineSlider_->setValue(snapped);
            return;
        }
    }
    requestSliceUpdate(SeismicSliceSlot::Inline, SgySliceType::Inline, val);
    agentBridge().noteRequestedChanged();
    emit inlineChanged(val);
}

void Seismic3DViewPanel::onCrosslineSliderChanged(int val) {
    if (auto vol = volume(); vol && vol->IsLoaded()) {
        const int snapped = vol->FindNearestXlineValue(val);
        if (snapped != val) {
            xlineSlider_->setValue(snapped);
            return;
        }
    }
    requestSliceUpdate(SeismicSliceSlot::Crossline, SgySliceType::Xline, val);
    agentBridge().noteRequestedChanged();
    emit crosslineChanged(val);
}

void Seismic3DViewPanel::onTimeSliderChanged(int val) {
    updateTimeMsLabel(val);
    requestSliceUpdate(SeismicSliceSlot::Time, SgySliceType::Time, val);
    agentBridge().noteRequestedChanged();
    emit timeChanged(val);
}

void Seismic3DViewPanel::updateTimeMsLabel(int sampleIdx) {
    auto vol = volume();
    if (!vol || !vol->IsLoaded()) {
        timeMsLabel_->setText(QStringLiteral("%1").arg(sampleIdx));
        return;
    }
    const double ms = sampleIdx * (vol->SampleIntervalUs() / 1000.0);
    timeMsLabel_->setText(QStringLiteral("%1 ms").arg(ms, 0, 'f', 1));
}

void Seismic3DViewPanel::requestSliceUpdate(SeismicSliceSlot slot, SgySliceType type, int index) {
    auto vol = volume();
    if (!vol || !vol->IsLoaded()) {
        return;
    }

    if (taskSvc_) {
        const std::size_t si = static_cast<std::size_t>(slot) % 3;
        // Track extracting flag per slot to avoid flooding
        if (slot == SeismicSliceSlot::Inline) {
            if (inlineExtracting_) {
                pendingInline_ = index;
                supersedeInFlightSlice(si); // A2：被顶替的读协作中止，不跑完全程
                return;
            }
            inlineExtracting_ = true;
        } else if (slot == SeismicSliceSlot::Crossline) {
            if (crosslineExtracting_) {
                pendingCrossline_ = index;
                supersedeInFlightSlice(si);
                return;
            }
            crosslineExtracting_ = true;
        } else if (slot == SeismicSliceSlot::Time) {
            if (timeExtracting_) {
                pendingTime_ = index;
                supersedeInFlightSlice(si);
                return;
            }
            timeExtracting_ = true;
        }

        // 回调经服务的任务终态发射；面板可能已先析构（测试 teardown / 关页），
        // QPointer 守卫避免对已亡视口贴图。
        QPointer<Seismic3DViewPanel> guard(this);
        const int lodAtDispatch = activeLod_; // A2：判定内容粗细以派发时层级为准
        PaleoTask *task = taskSvc_->startSliceExtraction(
            vol, type, index,
            [guard, slot, si, type, index, lodAtDispatch, generation=volumeGeneration_, provisional=vol->IsRuleBased()](bool success, std::shared_ptr<const SgySliceImage> image, const QString &error) {
            if (!guard || guard->volumeGeneration_ != generation)
                return;
            if (slot == SeismicSliceSlot::Inline) {
                guard->inlineExtracting_ = false;
            } else if (slot == SeismicSliceSlot::Crossline) {
                guard->crosslineExtracting_ = false;
            } else if (slot == SeismicSliceSlot::Time) {
                guard->timeExtracting_ = false;
            }
            const bool superseded = guard->slotSuperseded_[si];
            guard->slotSuperseded_[si] = false;
            guard->slotTasks_[si] = nullptr;

            if (success && image) {
                // D3.5/D3.3：缓存 values 保真副本（重着色/值域裁剪的原料）
                guard->cachedSlices_[si] = *image;
                guard->cachedIndex_[si] = index;
                guard->cachedReady_[si] = true;
                guard->slotCoarse_[si] = provisional || lodAtDispatch != 0; // A2：粗层产物标记（精化需重取）
                guard->agentBridge().noteCacheAdopted(si, index, lodAtDispatch,
                                                      provisional || lodAtDispatch != 0);
                if (guard->tfActive_) {
                    // D7.1：TF 模式直传 values（渲染器 LUT 取色），CPU 零重烘焙
                    guard->viewport_->updateSlice(slot, type, index, *image);
                } else if (guard->customCmapActive_)
                    guard->recolorizeSlice(slot);
                else
                    guard->viewport_->updateSlice(slot, type, index, *image);
                if (guard->fallbackActive_ && guard->fallback_) {
                    const QImage qimg(reinterpret_cast<const uchar *>(image->rgba.data()),
                                      image->width, image->height,
                                      image->width * 4, QImage::Format_RGBA8888);
                    const int fs = slot == SeismicSliceSlot::Crossline ? 1 : (slot == SeismicSliceSlot::Time ? 2 : 0);
                    guard->fallback_->setSlice(fs, qimg.copy(),
                                               (fs == 0 ? tr("纵测线 IL %1") : fs == 1 ? tr("横测线 XL %1") : tr("时间切片 Z %1")).arg(index),
                                               guard->agentBridge().contentRevision(),
                                               guard->agentBridge().cacheRevisionAt(int(si)),
                                               guard->agentBridge().state().renderRevision);
                }
            } else {
                // 提取失败必须留痕——静默失败的表现是"只剩包围盒线框"。
                // A2 例外：本端主动顶替触发的取消不是失败（新请求已在路上）。
                // goal/ui-experience-polish：留痕升级——MessageLog 之外面板内
                // warning 行可见（用户不打开日志窗口也能看到失败原因）。
                if (!superseded) {
                    const QString why = tr("地震切片提取失败（槽位 %1，索引 %2）：%3")
                                            .arg(static_cast<int>(slot))
                                            .arg(index)
                                            .arg(error);
                    paleo::qgis::logMessage(
                        why, QStringLiteral("Seismic3D"), paleo::qgis::LogLevel::Warning);
                    if (guard)
                        QMetaObject::invokeMethod(
                            guard.data(), [guard, why] { guard->showInlineWarning(why); },
                            Qt::QueuedConnection);
                }
            }
            // Drain pending request if user moved slider during extraction
            if (slot == SeismicSliceSlot::Inline && guard->pendingInline_ >= 0) {
                const int next = guard->pendingInline_;
                guard->pendingInline_ = -1;
                guard->requestSliceUpdate(slot, type, next);
            } else if (slot == SeismicSliceSlot::Crossline && guard->pendingCrossline_ >= 0) {
                const int next = guard->pendingCrossline_;
                guard->pendingCrossline_ = -1;
                guard->requestSliceUpdate(slot, type, next);
            } else if (slot == SeismicSliceSlot::Time && guard->pendingTime_ >= 0) {
                const int next = guard->pendingTime_;
                guard->pendingTime_ = -1;
                guard->requestSliceUpdate(slot, type, next);
            }
        }, pagedPath_, true, chunkWorkspace_);
        slotTasks_[si] = task; // A2：在途句柄（缓存命中同步回调时 task 已终态，QPointer 自清）
    } else {
        // Synchronous fallback (e.g. testing)
        SgySliceImage image;
        std::string err;
        if (vol->ExtractSlice(type, index, image, err)) {
            const std::size_t si = static_cast<std::size_t>(slot) % 3;
            cachedSlices_[si] = image;
            cachedIndex_[si] = index;
            cachedReady_[si] = true;
            slotCoarse_[si] = false;
            agentBridge().noteCacheAdopted(int(si), index, activeLod_, vol->IsRuleBased());
            if (tfActive_)
                viewport_->updateSlice(slot, type, index, image); // D7.1 值直传
            else if (customCmapActive_)
                recolorizeSlice(slot);
            else
                viewport_->updateSlice(slot, type, index, image);
            if (fallbackActive_ && fallback_) {
                const QImage qimg(reinterpret_cast<const uchar *>(image.rgba.data()),
                                  image.width, image.height,
                                  image.width * 4, QImage::Format_RGBA8888);
                const int fs = slot == SeismicSliceSlot::Crossline ? 1 : (slot == SeismicSliceSlot::Time ? 2 : 0);
                fallback_->setSlice(fs, qimg.copy(),
                                    (fs == 0 ? tr("纵测线 IL %1") : fs == 1 ? tr("横测线 XL %1") : tr("时间切片 Z %1")).arg(index),
                                    agentBridge().contentRevision(), agentBridge().cacheRevisionAt(int(si)),
                                    agentBridge().state().renderRevision);
            }
        }
    }
}

// A2（wave/deepen-perf）：新请求顶替在途读——协作取消（引擎 CancelToken 轮询
// 谓词 / 直读 progress 回调），被拖过的索引不再占用整段读取时长。
void Seismic3DViewPanel::supersedeInFlightSlice(std::size_t slotIndex)
{
    if (auto *inFlight = slotTasks_[slotIndex].data()) {
        slotSuperseded_[slotIndex] = true;
        inFlight->requestCancel();
    }
}


// ---- D3.5/D3.3：重着色 + 值域裁剪（alpha 带外置 0）+ 上传 ----
bool Seismic3DViewPanel::recolorizeSlice(SeismicSliceSlot slot) {
    const std::size_t si = static_cast<std::size_t>(slot) % 3;
    if (!cachedReady_[si] || !viewport_)
        return false;
    if (tfActive_ && !(fallbackActive_ && fallback_)) {
        // D7.1：TF 模式色彩/不透明度全由 GPU LUT 决定——直传 values
        const SgySliceType type0 = si == 0 ? SgySliceType::Inline
                                 : (si == 1 ? SgySliceType::Xline : SgySliceType::Time);
        return viewport_->updateSlice(slot, type0, cachedIndex_[si], cachedSlices_[si]);
    }
    SgySliceImage img = cachedSlices_[si]; // values 保真副本
    if (!tfActive_ && customCmapActive_) {
        cmap_.colorizeSlice(img, 1.0f, 1.45f);
        // D3.3 值域裁剪：|v|/absMax 带外 → alpha 0（着色器 discard）
        if (rangeMinFrac_ > 0.0f || rangeMaxFrac_ < 1.0f) {
            const float absMax = std::max(std::abs(img.valueMin), std::abs(img.valueMax));
            if (absMax > 1e-8f) {
                for (std::size_t i = 0; i < img.values.size(); ++i) {
                    const float v = img.values[i];
                    const float a = std::abs(v) / absMax;
                    if (!std::isfinite(v) || a < rangeMinFrac_ || a > rangeMaxFrac_)
                        img.rgba[i * 4 + 3] = 0; // 带外透明（着色器 discard）
                }
            }
        }
    }
    if (fallbackActive_ && fallback_) {
        const QImage qimg(reinterpret_cast<const uchar *>(img.rgba.data()),
                          img.width, img.height, img.width * 4, QImage::Format_RGBA8888);
        const int fs = slot == SeismicSliceSlot::Crossline ? 1 : (slot == SeismicSliceSlot::Time ? 2 : 0);
        fallback_->setSlice(fs, qimg.copy(),
                            (fs == 0 ? tr("纵测线 IL %1") : fs == 1 ? tr("横测线 XL %1") : tr("时间切片 Z %1")).arg(cachedIndex_[si]),
                            agentBridge().contentRevision(), agentBridge().cacheRevisionAt(int(si)),
                            viewport_->agentBridge().noteRenderRequested());
        return true;
    }
    const SgySliceType type = si == 0 ? SgySliceType::Inline
                          : (si == 1 ? SgySliceType::Xline : SgySliceType::Time);
    return viewport_->updateSlice(slot, type, cachedIndex_[si], img);
}

void Seismic3DViewPanel::setColorMap(const Seismic3DColorMap &cmap) {
    agentBridge().noteUserField(QStringLiteral("color"));
    cmap_ = cmap;
    customCmapActive_ = true;
    for (int slot = 0; slot < 3; ++slot)
        if (cachedReady_[static_cast<std::size_t>(slot)])
            recolorizeSlice(static_cast<SeismicSliceSlot>(slot));
}

void Seismic3DViewPanel::setSliceAlpha(float alpha) {
    agentBridge().noteUserField(QStringLiteral("alpha"));
    alpha_ = std::clamp(alpha, 0.05f, 1.0f);
    viewport_->setSliceAlpha(alpha_);
}

void Seismic3DViewPanel::setValueRange(float minFrac, float maxFrac) {
    agentBridge().noteUserField(QStringLiteral("color"));
    rangeMinFrac_ = std::clamp(std::min(minFrac, maxFrac), 0.0f, 1.0f);
    rangeMaxFrac_ = std::clamp(std::max(minFrac, maxFrac), 0.0f, 1.0f);
}

// ---- D7.1 传递函数 ----
void Seismic3DViewPanel::setTransferFunction(const Seismic3DTransferFunction &tf) {
    agentBridge().noteUserField(QStringLiteral("transfer"));
    tf_ = tf;
    if (!tfActive_)
        setTransferFunctionEnabled(true);
    else
        applyTransferFunction();
}

void Seismic3DViewPanel::setTransferFunctionEnabled(bool enabled) {
    agentBridge().noteUserField(QStringLiteral("transfer"));
    if (tfActive_ == enabled || (fallbackActive_ && enabled)) return;
    tfActive_ = enabled;
    if (fallbackActive_) { for (int slot = 0; slot < 3; ++slot) if (cachedReady_[std::size_t(slot)]) recolorizeSlice(static_cast<SeismicSliceSlot>(slot)); return; } // 回退
    applyTransferFunction();
}

// LUT 重传（256B）+ 按当前模式重喂缓存切片/堆叠层（TF 开=值纹理、关=恢复
// CPU 预烘焙色）。取数零新增——全部走面板既有 values 缓存。
bool Seismic3DViewPanel::applyTransferFunction() {
    if (!viewport_ || fallbackActive_)
        return false;
    // #146：未打开过 TF 编辑器时 tf_ 仍是空停靠点——buildLutRgba 会给出
    // 全 255 alpha 的均匀灰，一键开「传递函数」整个视口变成不透明灰色。
    // 与 btnTfEdit_ 入口同守卫：回落「均匀半透明」预设。
    if (tfActive_ && !tf_.isValid())
        tf_ = Seismic3DTransferFunction::preset(QStringLiteral("均匀半透明"));
    bool ok = viewport_->setTransferFunction(tf_.buildLutRgba(), tfActive_);
    for (int slot = 0; slot < 3; ++slot) {
        if (!cachedReady_[static_cast<std::size_t>(slot)])
            continue;
        const SeismicSliceSlot s = static_cast<SeismicSliceSlot>(slot);
        if (tfActive_) {
            // 值纹理直传（渲染器按 LUT 取色）
            const SgySliceType type = slot == 0 ? SgySliceType::Inline
                                  : (slot == 1 ? SgySliceType::Xline : SgySliceType::Time);
            ok = viewport_->updateSlice(s, type, cachedIndex_[static_cast<std::size_t>(slot)],
                                        cachedSlices_[static_cast<std::size_t>(slot)]) && ok;
        } else if (customCmapActive_) {
            ok = recolorizeSlice(s) && ok;
        } else {
            // 引擎预烘焙 rgba 副本仍在缓存里
            const SgySliceType type = slot == 0 ? SgySliceType::Inline
                                  : (slot == 1 ? SgySliceType::Xline : SgySliceType::Time);
            ok = viewport_->updateSlice(s, type, cachedIndex_[static_cast<std::size_t>(slot)],
                                        cachedSlices_[static_cast<std::size_t>(slot)]) && ok;
        }
    }
    for (int layer = 0; layer < SeismicSliceRenderer::kMaxStackLayers; ++layer) {
        if (!cachedStackReady_[static_cast<std::size_t>(layer)])
            continue;
        ok = viewport_->updateStackLayer(layer, cachedStackSamples_[static_cast<std::size_t>(layer)],
                                         cachedStackImages_[static_cast<std::size_t>(layer)]) && ok;
    }
    if (cachedLineReady_ && cachedLinePath_.size() >= 2)
        ok = viewport_->updateLineSlice(cachedLinePath_, cachedLineImage_) && ok; // D7.2 重喂
    return ok;
}

// ---- D7.2 任意斜剖面 / 栅栏 ----
bool Seismic3DViewPanel::enterObliqueSectionPick() {
    if (!viewport_ || !volume() || !volume()->IsLoaded())
        return false;
    viewport_->setSectionPickMode(true, /*autoCommitAtTwo=*/true);
    return true;
}

bool Seismic3DViewPanel::enterFenceSectionPick() {
    if (!viewport_ || !volume() || !volume()->IsLoaded())
        return false;
    viewport_->setSectionPickMode(true, /*autoCommitAtTwo=*/false);
    return true;
}

// 拾取路径 → 任意剖面取数（服务异步；BuildLineSection 同步回落）→ 贴入 3D。
// 两点=斜剖面、N 点=栅栏——同一通道（BuildLineSection 原生多段折线）。
void Seismic3DViewPanel::requestLineSection(const std::vector<glm::ivec2> &pathPoints) {
    agentBridge().beforeUnsupportedMode(QStringLiteral("line_content"));
    auto vol = volume();
    if (!vol || !vol->IsLoaded() || pathPoints.size() < 2) {
        if (pathPoints.size() >= 2)
            showInlineWarning(tr("任意剖面需要先加载地震体"));
        return;
    }

    if (taskSvc_) {
        QPointer<Seismic3DViewPanel> guard(this);
        const quint64 generation = volumeGeneration_;
        SgySectionOptions options; // 默认：≤2048 列、最近道（数值可靠）
        taskSvc_->startSectionExtraction(
            vol, pathPoints, options,
            [guard, pathPoints, generation](bool success, std::shared_ptr<const SgySliceImage> image,
                                const SgySectionStats &stats, const QString &error) {
                if (!guard || guard->volumeGeneration_ != generation)
                    return; // 换体作废：旧体剖面不贴新体
                if (success && image && image->width > 1) {
                    guard->cachedLineImage_ = *image;
                    guard->cachedLinePath_ = pathPoints;
                    guard->cachedLineReady_ = true;
                    guard->viewport_->updateLineSlice(pathPoints, *image);
                } else {
                    const QString why = success
                        ? QObject::tr("任意剖面提取列数不足（路径可能全部落空）：%1 列").arg(stats.columns)
                        : QObject::tr("任意剖面提取失败：%1").arg(error);
                    paleo::qgis::logMessage(why, QStringLiteral("Seismic3D"), paleo::qgis::LogLevel::Warning);
                    guard->showInlineWarning(why);
                }
            });
        return;
    }

    // 同步回落（测试/无服务）：BuildLineSection 直取
    SgySliceImage image;
    SgySectionStats stats;
    std::string err;
    if (BuildLineSection(*vol, pathPoints, SgySectionOptions{}, image, stats, err)) {
        cachedLineImage_ = image;
        cachedLinePath_ = pathPoints;
        cachedLineReady_ = true;
        viewport_->updateLineSlice(pathPoints, image);
    } else {
        const QString why = tr("任意剖面提取失败：%1").arg(QString::fromStdString(err));
        paleo::qgis::logMessage(why, QStringLiteral("Seismic3D"), paleo::qgis::LogLevel::Warning);
        showInlineWarning(why);
    }
}

void Seismic3DViewPanel::clearLineSection() {
    cachedLineReady_ = false;
    cachedLinePath_.clear();
    if (viewport_)
        viewport_->clearLineSection();
}

// ---- D3.4 / D3.12 / D7.3 ----
void Seismic3DViewPanel::setWells(const std::vector<Seismic3DWell> &wells) {
    lastWells_ = wells;
    viewport_->setWells(wellsVisible_ ? wells : std::vector<Seismic3DWell>{});
    agentBridge().noteWellsDatasetChanged();
}

// ---- D7.3 层位面 + overlay 显隐 ----
void Seismic3DViewPanel::setHorizons(const QStringList &names,
                                     const std::vector<SeismicHorizonGrid> &grids) {
    agentBridge().beforeOverlayDatasetChange();
    std::vector<Seismic3DHorizonSurface> items;
    items.reserve(grids.size());
    // 层位兜底色板（数据符号色，非 UI token；主呈色是 twt→彩虹谱逐顶点映射）
    const QColor kColors[] = {
        QColor(46, 134, 193), QColor(231, 76, 60), QColor(39, 174, 96),
        QColor(243, 156, 18), QColor(142, 68, 173), QColor(0, 172, 193),
    };
    overlayHorizonNames_.clear();
    for (std::size_t i = 0; i < grids.size(); ++i) {
        const SeismicHorizonGrid &g = grids[i];
        Seismic3DHorizonSurface s;
        s.name = names.value(int(i), tr("层位%1").arg(i + 1));
        s.color = kColors[i % std::size(kColors)];
        s.visible = true;
        if (g.isValid() && g.twtMs.size() ==
                               std::size_t(g.inlineCount) * std::size_t(g.xlineCount)) {
            s.inlineMin = g.inlineMin;
            s.inlineCount = g.inlineCount;
            s.inlineStep = std::max(1, g.inlineStep);
            s.xlineMin = g.xlineMin;
            s.xlineCount = g.xlineCount;
            s.xlineStep = std::max(1, g.xlineStep);
            s.twtMs = g.twtMs;
        }
        overlayHorizonNames_ << s.name;
        items.push_back(std::move(s));
    }
    viewport_->setHorizons(items);
    rebuildOverlayMenu();
    agentBridge().noteOverlayDatasetChanged(agentHorizonVertexCount(grids));
}

void Seismic3DViewPanel::setHorizonVisible(const QString &name, bool visible) {
    setHorizonVisibleAt(overlayHorizonNames_.indexOf(name), visible);
}

void Seismic3DViewPanel::setHorizonVisibleAt(int index, bool visible) {
    if (agentBridge().userSetHorizonVisibleAt(index, visible)) emit horizonVisibilityChanged(overlayHorizonNames_.value(index), visible);
}

bool Seismic3DViewPanel::isHorizonVisible(const QString &name) const {
    const int idx = overlayHorizonNames_.indexOf(name);
    return idx >= 0 && viewport_ && viewport_->isHorizonVisible(idx);
}

QStringList Seismic3DViewPanel::horizonNames() const {
    return overlayHorizonNames_;
}

void Seismic3DViewPanel::setWellLabelsVisible(bool visible) {
    agentBridge().noteUserField(QStringLiteral("well_labels"));
    viewport_->setWellLabelsVisible(visible);
}

bool Seismic3DViewPanel::wellLabelsVisible() const {
    return viewport_ && viewport_->wellLabelsVisible();
}

// checkable 菜单在 agent bridge TU 构建（仅窄接缝搬移，语义不变）。

void Seismic3DViewPanel::setSecondaryVolume(std::shared_ptr<const SgyVolume> secondary) {
    viewport_->setSecondaryVolume(std::move(secondary));
}

bool Seismic3DViewPanel::hasSecondaryVolume() const {
    return viewport_->hasSecondaryVolume();
}

// ---- D3.1 体渲染（切片堆叠）----
void Seismic3DViewPanel::setStackModeEnabled(bool enabled) {
    if (enabled)
        agentBridge().beforeUnsupportedMode(QStringLiteral("stack_content"));
    stackMode_ = enabled; if (!enabled) { stackExtracting_ = false; cachedStackReady_.fill(false); viewport_->clearStackLayers(); } // 弃置隐藏堆叠层缓存/GPU 态
    viewport_->setStackVisible(enabled);
    if (enabled)
        requestStackLayers();
}

// A1/A2：分页且体量 ≤256MB 时一次体窗切 16 层，否则逐层窄读。
qint64 Seismic3DViewPanel::estimateStackWindowBytes() const {
    auto vol = volume();
    if (!vol || !vol->IsLoaded())
        return 0;
    qint64 bytes = qint64(vol->InlineCount()) * vol->XlineCount() *
                   (vol->SampleMax() + 1) * 4;
    if (pagedPath_.isEmpty() || activeLod_ <= 0)
        return bytes;
    // LOD 面积因子：L1=4×4、L2=8×8、L3=16×16 → 16^level（采样轴因子恒 1）
    for (int level = 0; level < activeLod_; ++level)
        bytes /= 16;
    return bytes;
}

void Seismic3DViewPanel::requestStackLayers() {
    if (!stackMode_ || stackExtracting_)
        return;
    auto vol = volume();
    if (!vol || !vol->IsLoaded() || vol->SampleMax() <= 0) {
        showInlineWarning(tr("体渲染需要先加载带采样轴的地震体"));
        if (btnStack_ && btnStack_->isChecked())
            btnStack_->setChecked(false);
        else if (stackMode_)
            setStackModeEnabled(false);
        return;
    }
    const int sampleMax = vol->SampleMax();
    constexpr int kLayers = SeismicSliceRenderer::kMaxStackLayers;
    std::vector<int> samples;
    samples.reserve(kLayers);
    for (int layer = 0; layer < kLayers; ++layer) {
        const int sample = static_cast<int>((layer + 0.5) / kLayers * (sampleMax + 1));
        if (sample <= sampleMax)
            samples.push_back(sample);
    }
    const int layerCount = int(samples.size());

    constexpr qint64 kStackWindowBudgetBytes = 256ll * 1024 * 1024;
    if (taskSvc_ && !pagedPath_.isEmpty() && estimateStackWindowBytes() <= kStackWindowBudgetBytes) {
        // 体窗合并通道：全网格 × 全采样（引擎按激活 LOD 映射到粗层轴）
        engine::VoxelWindowRequest request;
        request.inlineBegin = vol->InlineMin();
        request.xlineBegin = vol->XlineMin();
        request.sampleBegin = 0;
        request.inlineCount = vol->InlineCount();
        request.xlineCount = vol->XlineCount();
        request.sampleCount = sampleMax + 1;
        stackExtracting_ = true;
        stackTargetLayers_ = layerCount;
        const quint64 generation = volumeGeneration_;
        QPointer<Seismic3DViewPanel> guard(this);
        taskSvc_->startVoxelWindow(
            pagedPath_, request,
            [guard, samples, generation](bool ok, const engine::VoxelWindow &window, const QString &error) {
                if (!guard || guard->volumeGeneration_ != generation)
                    return; // 换体作废：旧体结果不贴新体
                guard->stackExtracting_ = false; if (!guard->stackMode_) return; // 已关闭体渲染：丢弃迟到结果
                const QString cancelledMark =
                    QCoreApplication::translate("SeismicTaskService", "体素窗口读取已取消");
                if (!ok || window.empty()) {
                    if (error != cancelledMark) {
                        paleo::qgis::logMessage(
                            QObject::tr("体窗堆叠取数失败，回落逐层切片：%1").arg(error),
                            QStringLiteral("Seismic3D"), paleo::qgis::LogLevel::Warning);
                        guard->requestStackLayersPerLayer(samples); // 如实回落（非取消态）
                    }
                    return;
                }
                auto volume = guard->volume();
                for (int i = 0; i < int(samples.size()); ++i) {
                    SgySliceImage plane;
                    if (!SeismicTaskService::slicePlaneFromWindow(window, samples[std::size_t(i)], plane))
                        continue;
                    if (volume && !guard->tfActive_)
                        volume->Recolorize(plane); // 与切片通道同一份预烘焙色彩
                    guard->cachedStackImages_[std::size_t(i)] = plane; // D7.1 values 缓存
                    guard->cachedStackSamples_[std::size_t(i)] = samples[std::size_t(i)];
                    guard->cachedStackReady_[std::size_t(i)] = true;
                    guard->viewport_->updateStackLayer(i, samples[std::size_t(i)], plane);
                }
            });
        return;
    }
    requestStackLayersPerLayer(samples);
}

// 逐层切片通道（原 D3.1 路径：每层一次窄读时间片）
void Seismic3DViewPanel::requestStackLayersPerLayer(const std::vector<int> &samples) {
    auto vol = volume();
    if (!vol || !vol->IsLoaded())
        return;
    const int layerCount = int(samples.size());
    stackExtracting_ = true;
    stackTargetLayers_ = layerCount;
    auto remaining = std::make_shared<int>(layerCount);
    auto failed = std::make_shared<int>(0);
    auto lastError = std::make_shared<QString>();
    const quint64 generation = volumeGeneration_;
    for (int i = 0; i < layerCount; ++i) {
        const int sample = samples[std::size_t(i)];
        const int layerIdx = i;
        QPointer<Seismic3DViewPanel> guard(this);
        auto dispatch = [this, guard, vol, sample, layerIdx, remaining, failed, lastError, generation]() {
            if (taskSvc_) {
                taskSvc_->startSliceExtraction(
                    vol, SgySliceType::Time, sample,
                    [guard, layerIdx, sample, remaining, failed, lastError, generation](
                        bool ok, std::shared_ptr<const SgySliceImage> img, const QString &error) {
                        if (!guard || guard->volumeGeneration_ != generation)
                            return; // 换体作废：旧体结果不贴新体
                        const bool applied = ok && img && guard->stackMode_;
                        if (applied) {
                            guard->cachedStackImages_[std::size_t(layerIdx)] = *img; // D7.1
                            guard->cachedStackSamples_[std::size_t(layerIdx)] = sample;
                            guard->cachedStackReady_[std::size_t(layerIdx)] = true;
                            guard->viewport_->updateStackLayer(layerIdx, sample, *img);
                        }
                        guard->finishStackLayer(applied, error, *remaining, *failed, *lastError);
                    }, pagedPath_, true, chunkWorkspace_);
            } else {
                SgySliceImage img;
                std::string err;
                const bool extracted = vol->ExtractSlice(SgySliceType::Time, sample, img, err);
                const bool applied = extracted && guard && guard->stackMode_;
                if (applied) {
                    guard->cachedStackImages_[std::size_t(layerIdx)] = img; // D7.1
                    guard->cachedStackSamples_[std::size_t(layerIdx)] = sample;
                    guard->cachedStackReady_[std::size_t(layerIdx)] = true;
                    guard->viewport_->updateStackLayer(layerIdx, sample, img);
                }
                if (guard)
                    guard->finishStackLayer(applied, QString::fromStdString(err),
                                            *remaining, *failed, *lastError);
            }
        };
        dispatch();
    }
    if (!taskSvc_ && layerCount == 0)
        stackExtracting_ = false;
}

// ---- D3.6 相机书签 ----
// 持久化唯一序列化点（#463）：name + 6 个数字段
// yaw,pitch,distance,target.x,target.y,target.z——保存/删除共用，与恢复侧
// 解析字段集对称；两份内联复制曾是漂移隐患（保存侧漏 target.z 即整包静默丢）。
void Seismic3DViewPanel::persistCameraBookmarks() const {
    QSettings settings;
    QStringList entries;
    for (const auto &b : camBookmarks_)
        entries << QStringLiteral("%1|%2,%3,%4,%5,%6,%7")
                       .arg(b.name)
                       .arg(b.state.yaw).arg(b.state.pitch)
                       .arg(b.state.distance)
                       .arg(b.state.target.x).arg(b.state.target.y)
                       .arg(b.state.target.z);
    settings.setValue(QStringLiteral("seismic/3dCamBookmarks"), entries);
}

void Seismic3DViewPanel::saveCameraBookmark(const QString &name) {
    agentBridge().noteUserField(QStringLiteral("camera"));
    CamBookmark bm;
    bm.name = name;
    bm.state = viewport_->camera().state();
    camBookmarks_.append(bm);
    cboCamBookmark_->addItem(name);
    // QSettings 持久化（全局列表——相机视角跨工区可复用）
    persistCameraBookmarks();
}

void Seismic3DViewPanel::applyCameraBookmark(int index) {
    if (index < 0 || index >= camBookmarks_.size())
        return;
    agentBridge().noteUserField(QStringLiteral("camera"));
    viewport_->camera().setExactNativeState(camBookmarks_[index].state);
    viewport_->update();
}

QStringList Seismic3DViewPanel::cameraBookmarkNames() const {
    QStringList names;
    for (const auto &b : camBookmarks_)
        names << b.name;
    return names;
}

// ---- D3.9 回退 ----
void Seismic3DViewPanel::activateFallback() {
    if (fallbackActive_)
        return;
    agentBridge().beforeUnsupportedMode(QStringLiteral("fallback"));
    fallbackActive_ = true;
    fallback_ = new Seismic3DFallbackWidget(this);
    if (auto *mainLay = qobject_cast<QVBoxLayout *>(layout())) {
        const int idx = mainLay->indexOf(viewport_);
        viewport_->hide();
        mainLay->insertWidget(idx < 0 ? mainLay->count() : idx, fallback_, 1);
    }
    agentBridge().noteFallbackActivated();
    // 已缓存的切片喂给回退件
    for (int slot = 0; slot < 3; ++slot)
        if (cachedReady_[static_cast<std::size_t>(slot)])
            recolorizeSlice(static_cast<SeismicSliceSlot>(slot));
    paleo::qgis::logMessage(tr("三维视口 GL 不可用，已切换 2D 切片拼接回退视图"),
                            QStringLiteral("Seismic3D"), paleo::qgis::LogLevel::Warning);
}

// ---- D3.8 内存预算 ----
void Seismic3DViewPanel::checkMemoryBudget() {
    auto vol = volume();
    if (!vol || !vol->IsLoaded())
        return;
    const qint64 volumeBytes = qint64(vol->InlineMax() - vol->InlineMin() + 1) *
                               (vol->XlineMax() - vol->XlineMin() + 1) *
                               (vol->SampleMax() + 1) * 4;
    qint64 totalRam = 0;
#if defined(Q_OS_UNIX)
    const long pages = sysconf(_SC_PHYS_PAGES);
    const long pageSize = sysconf(_SC_PAGESIZE);
    if (pages > 0 && pageSize > 0)
        totalRam = qint64(pages) * pageSize;
#elif defined(Q_OS_WINDOWS)
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status))
        totalRam = qint64(status.ullTotalPhys);
#endif
    if (totalRam <= 0 || volumeBytes * 2 < totalRam)
        return; // 体 < RAM/2：无需提示
    const double gb = 1024.0 * 1024.0 * 1024.0;
    const QString hint = pagedPath_.isEmpty()
        ? tr("体 %1 GB 超过内存预算（RAM/2 ≈ %2 GB）——建议「转码分页工作区 (.sf3p)」后启用分页通道")
              .arg(volumeBytes / gb, 0, 'f', 1).arg(totalRam / 2 / gb, 0, 'f', 1)
        : tr("体 %1 GB 超过内存预算——已启用 .sf3p 分页通道（按页取数，常驻内存受控）")
              .arg(volumeBytes / gb, 0, 'f', 1);
    if (!memoryHintLabel_) {
        memoryHintLabel_ = new QLabel(this);
        memoryHintLabel_->setFont(PaleoTheme::bodyFont(PaleoTheme::tokens().labelPt));
        memoryHintLabel_->setContentsMargins(PaleoTheme::tokens().spacingSm, 0,
                                             PaleoTheme::tokens().spacingSm, 0);
        PaleoTheme::styleTextRole(memoryHintLabel_, PaleoTheme::TextRole::Warning);
        memoryHintLabel_->setWordWrap(true);
        if (auto *mainLay = qobject_cast<QVBoxLayout *>(layout()))
            mainLay->addWidget(memoryHintLabel_);
    }
    memoryHintLabel_->setText(hint);
    memoryHintLabel_->setVisible(true);
    paleo::qgis::logMessage(hint, QStringLiteral("Seismic3D"), paleo::qgis::LogLevel::Warning);
}

// goal/ui-experience-polish：非阻塞行内告警（切片提取失败等）——复用内存
// 提示条控件；新告警覆盖旧文案，成功路径不再自动清（下次装配重建）。
void Seismic3DViewPanel::showInlineWarning(const QString &text)
{
    if (!memoryHintLabel_) {
        memoryHintLabel_ = new QLabel(this);
        memoryHintLabel_->setFont(PaleoTheme::bodyFont(PaleoTheme::tokens().labelPt));
        memoryHintLabel_->setContentsMargins(PaleoTheme::tokens().spacingSm, 0,
                                             PaleoTheme::tokens().spacingSm, 0);
        PaleoTheme::styleTextRole(memoryHintLabel_, PaleoTheme::TextRole::Warning);
        memoryHintLabel_->setWordWrap(true);
        if (auto *mainLay = qobject_cast<QVBoxLayout *>(layout()))
            mainLay->addWidget(memoryHintLabel_);
    }
    memoryHintLabel_->setText(text);
    memoryHintLabel_->setVisible(true);
}
} // namespace seismic
