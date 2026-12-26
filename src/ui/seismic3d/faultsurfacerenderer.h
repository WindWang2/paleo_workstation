// 层：视图
#pragma once

#include "../../domain/faultset.h"
#include "seismiccameracontroller.h"

#include <QColor>
#include <QOpenGLFunctions_3_3_Core>
#include <QOpenGLShaderProgram>
#include <QRect>
#include <QString>

#include <glm/glm.hpp>

#include <memory>
#include <vector>

class QPainter;

namespace seismic {

// 地质坐标（X 东、Y 北、Z 向上为负）→ 视口（X 东、Y 向上、Z 北）。
struct FaultSceneMesh {
    std::vector<float> positions; // xyz，场景坐标
    std::vector<float> normals;   // xyz，平滑顶点法向（空则渲染器自动重算）
    std::vector<float> colors;    // rgb（0..1，逐顶点色；空则回退 mesh.color）
    std::vector<unsigned> triangleIndices;
    std::vector<unsigned> stickLineIndices;
    QColor color{229, 57, 53}; // 与剖面断棒同一数据符号色（非深度着色回退）
    float alpha = 0.85f;
    QString title;
    int stickCount = 0;
    bool useDepthColormap = false;
    bool showBoundsBox = false;
    bool hasWorldBounds = false;
    bool zUp = true; // true: 高程 Z 向上为正；false: 正深度 Z 向下为正
    double worldXMin = 0.0, worldXMax = 0.0;
    double worldYMin = 0.0, worldYMax = 0.0;
    double worldZMin = 0.0, worldZMax = 0.0;
};

struct FaultSceneBuildOptions {
    bool normalizeForScene = false; // 质心归零并缩放到场景 10 单位跨度，消除大坐标 float32 精度损失
    bool useDepthColormap = false;  // 按真实高程 Z 映射共享「彩虹谱」色标
    bool showBoundsBox = false;     // 在无地震体时绘制独立三维包围盒、底网与世界坐标标注
    QString title;
    int stickCount = 0;
    float alpha = 0.88f;
};

struct FaultSceneFit {
    glm::vec3 minBound{0.f};
    glm::vec3 maxBound{0.f};
    float zNear = 0.1f;
    float zFar = 1000.f;
    bool valid = false;
};

FaultSceneMesh makeFaultSceneMesh(const paleo::fault::FaultSurfaceMesh &mesh);
FaultSceneMesh makeFaultSceneMesh(const paleo::fault::FaultSurfaceMesh &mesh, const FaultSceneBuildOptions &opts);

// 把相机装进断面包围盒，并给出能罩住包围盒的近远裁剪。
FaultSceneFit fitFaultSceneCamera(SeismicCameraController &camera, const FaultSceneMesh &mesh, float aspect);

// 八个角点都在 NDC 内（clip.w > 0）。
bool faultSceneBoundsInsideFrustum(const SeismicCameraController &camera, const FaultSceneFit &fit, float aspect,
                                   float ndcLimit = 1.02f);

// 独立三维断层的屏幕叠加标注（标题/统计、坐标角标与高程色标卡）。
void drawFaultSceneOverlay(QPainter *p, const QRect &viewportRect, const glm::mat4 &view, const glm::mat4 &proj,
                           const FaultSceneMesh &mesh, const FaultSceneFit &fit);

class FaultSurfaceRenderer {
public:
    FaultSurfaceRenderer() = default;
    ~FaultSurfaceRenderer();

    FaultSurfaceRenderer(const FaultSurfaceRenderer &) = delete;
    FaultSurfaceRenderer &operator=(const FaultSurfaceRenderer &) = delete;

    bool Initialize(QOpenGLFunctions_3_3_Core *gl);
    void Cleanup(QOpenGLFunctions_3_3_Core *gl);
    bool Update(QOpenGLFunctions_3_3_Core *gl, const FaultSceneMesh &mesh);
    void Render(QOpenGLFunctions_3_3_Core *gl, const glm::mat4 &view, const glm::mat4 &projection) const;

    void setMesh(const FaultSceneMesh &mesh) { mesh_ = mesh; }
    [[nodiscard]] const FaultSceneMesh &mesh() const { return mesh_; }
    [[nodiscard]] int triangleCount() const { return int(mesh_.triangleIndices.size() / 3); }
    [[nodiscard]] bool IsInitialized() const { return initialized_; }

private:
    std::unique_ptr<QOpenGLShaderProgram> program_;
    std::unique_ptr<QOpenGLShaderProgram> lineProgram_;
    FaultSceneMesh mesh_;
    GLuint vao_ = 0;
    GLuint vbo_ = 0;
    GLuint normalVbo_ = 0;
    GLuint colorVbo_ = 0;
    GLuint ebo_ = 0;
    GLuint lineVao_ = 0;
    GLuint lineEbo_ = 0;
    GLuint boxVao_ = 0;
    GLuint boxVbo_ = 0;
    GLsizei indexCount_ = 0;
    GLsizei lineIndexCount_ = 0;
    GLsizei boxVertexCount_ = 0;
    bool initialized_ = false;
};

} // namespace seismic
