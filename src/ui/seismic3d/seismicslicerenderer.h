// 层：视图
#pragma once

#include <QOpenGLFunctions_3_3_Core>
#include <QOpenGLShaderProgram>

#include <glm/glm.hpp>

#include <array>
#include <map>
#include <memory>
#include <vector>

#include "../../domain/seismic/sgyvolume.h"

namespace seismic {

enum class SeismicSliceSlot {
    Inline = 0,
    Crossline = 1,
    Time = 2,
    Line = 3
};

// 属性体砖块的 IJK 轴范围（末下标，不是个数）。i→xline 轴，j→inline 轴，
// k→采样轴。与地震体共用同一套归一化立方体和切片着色器。
struct PropertyBrickAxes {
    int iMin = 0;
    int iMax = 1;
    int jMin = 0;
    int jMax = 1;
    int kMin = 0;
    int kMax = 1;
};

class SeismicSliceRenderer {
public:
    SeismicSliceRenderer() = default;
    ~SeismicSliceRenderer();

    SeismicSliceRenderer(const SeismicSliceRenderer &) = delete;
    SeismicSliceRenderer &operator=(const SeismicSliceRenderer &) = delete;

    bool Initialize(QOpenGLFunctions_3_3_Core *gl);
    void Cleanup(QOpenGLFunctions_3_3_Core *gl);

    bool UpdateSlice(
        QOpenGLFunctions_3_3_Core *gl,
        SeismicSliceSlot slot,
        const SgyVolume &volume,
        SgySliceType type,
        int index,
        const SgySliceImage &image);

    // 属性体切片：几何走砖块 IJK，纹理/着色器与地震切片同一条路径。
    // NaN 由调用方把 alpha 写成 0（着色器 discard）。
    bool UpdatePropertySlice(
        QOpenGLFunctions_3_3_Core *gl,
        SeismicSliceSlot slot,
        const PropertyBrickAxes &axes,
        SgySliceType type,
        int index,
        const SgySliceImage &image);
    bool UpdatePropertyStackLayer(
        QOpenGLFunctions_3_3_Core *gl,
        int layerIdx,
        const PropertyBrickAxes &axes,
        int kIndex,
        const SgySliceImage &image);

    bool UpdateLineSlice(
        QOpenGLFunctions_3_3_Core *gl,
        const SgyVolume &volume,
        const std::vector<glm::ivec2> &pathPoints,
        const SgySliceImage &image);

    void Render(
        QOpenGLFunctions_3_3_Core *gl,
        const glm::mat4 &view,
        const glm::mat4 &projection,
        const glm::mat4 &model = glm::mat4(1.0f)) const;

    void SetSlotVisible(SeismicSliceSlot slot, bool value);
    [[nodiscard]] bool IsSlotVisible(SeismicSliceSlot slot) const;
    [[nodiscard]] bool IsSlotReady(SeismicSliceSlot slot) const;
    void ClearSlot(QOpenGLFunctions_3_3_Core *gl, SeismicSliceSlot slot);
    // D-05/SF-1（full-audit-20261020）：换体清全部堆叠层 GPU 状态——
    // 新体取数失败/未开体渲染时旧体平面不得残留上屏（纹理资源保留复用，
    // 仅清 ready 标志）。
    void ClearStackLayers(QOpenGLFunctions_3_3_Core *gl);

    // D7.1 传递函数（GPU 1D LUT）：enable=true 时切片/堆叠层/任意剖面纹理
    // 改传归一化索引（GL_RG8），着色器按 LUT 取色取不透明度。lutRgba 为
    // 256×4 straight-alpha RGBA；重传仅 256B——TF 修改零取数零重烘焙。
    bool SetTransferFunction(QOpenGLFunctions_3_3_Core *gl,
                             const std::vector<unsigned char> &lutRgba,
                             bool enable);
    [[nodiscard]] bool IsTransferFunctionEnabled() const { return tfEnabled_; }
    void SetAmplitudeWindow(float clipMin, float clipMax, float gain,
                            bool flipPolarity, bool useWindow);

    // D3.3 切片透明度（0..1；渲染期 uniform，重设纹理无关）
    void SetSliceAlpha(float alpha);
    [[nodiscard]] float sliceAlpha() const { return sliceAlpha_; }

    // D3.1 体渲染（切片堆叠）：n 层水平切片按体积分布渲染，交互期降层数、
    // 静止期精渲（数据提取与层调度在面板层——这里只管几何与纹理）
    static constexpr int kMaxStackLayers = 16;
    bool UpdateStackLayer(QOpenGLFunctions_3_3_Core *gl, int layerIdx,
                          const SgyVolume &volume, int sampleIndex, const SgySliceImage &image);
    void SetStackVisible(bool visible) { stackVisible_ = visible; }
    [[nodiscard]] bool IsStackVisible() const { return stackVisible_; }
    void SetStackLayerVisible(int layerIdx, bool visible);
    // D.13 换体清场：堆叠层几何/纹理按体归一化，换体即失效。纹理对象保留
    // 复用（下次 UpdateStackLayer 走 TexSubImage/TexImage 重写），只清零就绪位。
    void ResetForVolumeChange();
    [[nodiscard]] bool IsStackLayerReady(int layerIdx) const;

    // D.14：GL 未就绪（Initialize 前）时 UpdateStackLayer 暂存层数据，
    // ReplayStagedStackLayers 在 Initialize 后补传——面板 glReady 只重发三槽
    // 切片，不补堆叠层；不补传则 stackMode_ 为真却一层不显示。
    void ReplayStagedStackLayers(QOpenGLFunctions_3_3_Core *gl, const SgyVolume &volume);
    [[nodiscard]] bool HasStagedStackLayers() const { return !stagedStackLayers_.empty(); }

    void SetVisible(bool value) { visible_ = value; }
    [[nodiscard]] bool IsVisible() const { return visible_; }
    [[nodiscard]] bool IsInitialized() const { return initialized_; }

    static float HorizontalScale() { return 6.0f; }
    static float HeightScale() { return 4.4f; }

private:
    // 纹理上传统一口：TF 模式传 GL_RG8 索引+掩码，否则 RGBA8 预烘焙色。
    // 复用同尺寸纹理走 TexSubImage（避免重新分配）。
    bool UploadSliceTexture(QOpenGLFunctions_3_3_Core *gl, GLuint texture,
                            const SgySliceImage &image);

    std::unique_ptr<QOpenGLShaderProgram> program_;
    std::array<GLuint, 4> vaos_{};
    std::array<GLuint, 4> vbos_{};
    std::array<GLuint, 4> ebos_{};
    std::array<GLuint, 4> textures_{};
    std::array<GLsizei, 4> indexCounts_{};
    std::array<bool, 4> slotReady_{};
    std::array<bool, 4> slotVisible_{true, true, true, true};
    std::array<std::vector<unsigned int>, 4> dynamicIndices_;

    // D3.1 体渲染堆叠层（VAO/VBO/纹理 + 就绪/可见标志）
    std::array<GLuint, kMaxStackLayers> stackVaos_{};
    std::array<GLuint, kMaxStackLayers> stackVbos_{};
    std::array<GLuint, kMaxStackLayers> stackTextures_{};
    std::array<bool, kMaxStackLayers> stackReady_{};
    std::array<bool, kMaxStackLayers> stackVisibleLayer_{};
    bool stackVisible_ = false;

    // D.14：Initialize 前到达的堆叠层暂存（key = layerIdx，同层末次覆盖）
    struct StagedStackLayer {
        int sampleIndex = 0;
        SgySliceImage image;
    };
    std::map<int, StagedStackLayer> stagedStackLayers_;

    // D3.3 透明度
    float sliceAlpha_ = 1.0f;

    // D7.1 传递函数
    GLuint tfLutTex_ = 0;
    bool tfEnabled_ = false;
    bool useAmpWindow_ = false;
    float ampClipMin_ = -1.0f;
    float ampClipMax_ = 1.0f;
    float ampGain_ = 1.0f;
    bool ampFlipPolarity_ = false;

    bool initialized_ = false;
    bool visible_ = true;
};

} // namespace seismic
