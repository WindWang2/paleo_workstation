// 层：视图
#include "faultsurfacerenderer.h"

#include "../paleotheme_tokens.h"
#include "seismic3dcolormap.h"

#include <QFont>
#include <QFontMetrics>
#include <QHash>
#include <QLinearGradient>
#include <QPainter>

#include <algorithm>
#include <cmath>
#include <limits>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

namespace seismic {
namespace {

glm::vec3 corner(const glm::vec3 &lo, const glm::vec3 &hi, int bit)
{
    return glm::vec3((bit & 1) ? hi.x : lo.x, (bit & 2) ? hi.y : lo.y, (bit & 4) ? hi.z : lo.z);
}

void computeSmoothNormals(const std::vector<float> &positions, const std::vector<unsigned> &indices,
                          std::vector<float> *normalsOut)
{
    const size_t vertCount = positions.size() / 3;
    std::vector<glm::vec3> acc(vertCount, glm::vec3(0.0f));
    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
        const unsigned ia = indices[i], ib = indices[i + 1], ic = indices[i + 2];
        if (ia >= vertCount || ib >= vertCount || ic >= vertCount)
            continue;
        const glm::vec3 a(positions[ia * 3], positions[ia * 3 + 1], positions[ia * 3 + 2]);
        const glm::vec3 b(positions[ib * 3], positions[ib * 3 + 1], positions[ib * 3 + 2]);
        const glm::vec3 c(positions[ic * 3], positions[ic * 3 + 1], positions[ic * 3 + 2]);
        const glm::vec3 fn = glm::cross(b - a, c - a);
        const float len2 = glm::dot(fn, fn);
        if (len2 > 1e-12f) {
            acc[ia] += fn;
            acc[ib] += fn;
            acc[ic] += fn;
        }
    }
    normalsOut->assign(vertCount * 3, 0.0f);
    for (size_t i = 0; i < vertCount; ++i) {
        const float len = glm::length(acc[i]);
        const glm::vec3 n = (len > 1e-6f) ? (acc[i] / len) : glm::vec3(0.0f, 1.0f, 0.0f);
        (*normalsOut)[i * 3] = n.x;
        (*normalsOut)[i * 3 + 1] = n.y;
        (*normalsOut)[i * 3 + 2] = n.z;
    }
}

void buildBoundsBoxVertices(const glm::vec3 &lo, const glm::vec3 &hi, std::vector<float> *out)
{
    out->clear();
    const auto pushSeg = [&](const glm::vec3 &p, const glm::vec3 &q) {
        out->push_back(p.x); out->push_back(p.y); out->push_back(p.z);
        out->push_back(q.x); out->push_back(q.y); out->push_back(q.z);
    };
    // 12 条包围盒棱边
    const int edges[12][2] = {
        {0, 1}, {2, 3}, {4, 5}, {6, 7},
        {0, 2}, {1, 3}, {4, 6}, {5, 7},
        {0, 4}, {1, 5}, {2, 6}, {3, 7}
    };
    for (const auto &e : edges)
        pushSeg(corner(lo, hi, e[0]), corner(lo, hi, e[1]));

    // 底部 4×4 浅参考网格，增强三维空间纵深感
    constexpr int kGrid = 4;
    for (int i = 1; i < kGrid; ++i) {
        const float f = float(i) / float(kGrid);
        const float x = lo.x + f * (hi.x - lo.x);
        const float z = lo.z + f * (hi.z - lo.z);
        pushSeg({x, lo.y, lo.z}, {x, lo.y, hi.z});
        pushSeg({lo.x, lo.y, z}, {hi.x, lo.y, z});
    }
}

QPointF projectToScreen(const glm::vec3 &world, const glm::mat4 &view, const glm::mat4 &proj,
                        const QRect &rect, bool *visible)
{
    const glm::vec4 clip = proj * view * glm::vec4(world, 1.0f);
    if (clip.w <= 1e-4f) {
        if (visible) *visible = false;
        return {};
    }
    const glm::vec3 ndc = glm::vec3(clip) / clip.w;
    if (visible) *visible = (ndc.z >= -1.0f && ndc.z <= 1.0f);
    return QPointF(rect.left() + (ndc.x * 0.5f + 0.5f) * rect.width(),
                   rect.top() + (1.0f - (ndc.y * 0.5f + 0.5f)) * rect.height());
}

QString fmtCoord(double v)
{
    if (std::fabs(v) >= 100000.0)
        return QStringLiteral("%1 km").arg(v / 1000.0, 0, 'f', 2);
    return QStringLiteral("%1 m").arg(v, 0, 'f', 0);
}

} // namespace

FaultSceneMesh makeFaultSceneMesh(const paleo::fault::FaultSurfaceMesh &mesh)
{
    return makeFaultSceneMesh(mesh, FaultSceneBuildOptions{});
}

FaultSceneMesh makeFaultSceneMesh(const paleo::fault::FaultSurfaceMesh &mesh, const FaultSceneBuildOptions &opts)
{
    FaultSceneMesh scene;
    scene.title = opts.title;
    scene.stickCount = opts.stickCount;
    scene.useDepthColormap = opts.useDepthColormap;
    scene.showBoundsBox = opts.showBoundsBox;
    scene.alpha = opts.alpha;

    const int nVerts = mesh.vertices.size();
    scene.positions.reserve(static_cast<std::size_t>(nVerts) * 3);
    scene.triangleIndices.reserve(static_cast<std::size_t>(mesh.triangles.size()) * 3);

    double xLo = std::numeric_limits<double>::max(), xHi = std::numeric_limits<double>::lowest();
    double yLo = std::numeric_limits<double>::max(), yHi = std::numeric_limits<double>::lowest();
    double zLo = std::numeric_limits<double>::max(), zHi = std::numeric_limits<double>::lowest();
    for (const paleo::fault::FaultSurfaceVertex &v : mesh.vertices) {
        xLo = std::min(xLo, v.x); xHi = std::max(xHi, v.x);
        yLo = std::min(yLo, v.y); yHi = std::max(yHi, v.y);
        zLo = std::min(zLo, v.z); zHi = std::max(zHi, v.z);
    }
    if (nVerts > 0) {
        scene.hasWorldBounds = true;
        scene.worldXMin = xLo; scene.worldXMax = xHi;
        scene.worldYMin = yLo; scene.worldYMax = yHi;
        scene.worldZMin = zLo; scene.worldZMax = zHi;
    }

    const double cx = opts.normalizeForScene && nVerts > 0 ? 0.5 * (xLo + xHi) : 0.0;
    const double cy = opts.normalizeForScene && nVerts > 0 ? 0.5 * (yLo + yHi) : 0.0;
    const double cz = opts.normalizeForScene && nVerts > 0 ? 0.5 * (zLo + zHi) : 0.0;
    const double maxSpan = std::max({1.0, xHi - xLo, yHi - yLo, zHi - zLo});
    const double scale = (opts.normalizeForScene && nVerts > 0) ? (10.0 / maxSpan) : 1.0;

    // 符号约定：出现负 Z（含跨海平面 zLo < 0 < zHi）说明为高程坐标（向上为正）；
    // 全非负 Z 说明为正深度（向下为正），场景 Y 取 -z 以保持上浅下深。
    const bool zAlreadyUp = (nVerts > 0 && zLo < 0.0);
    scene.zUp = zAlreadyUp;
    const std::vector<QRgb> lut = opts.useDepthColormap
                                      ? Seismic3DColorMap::preset(QStringLiteral("彩虹谱")).buildLut()
                                      : std::vector<QRgb>{};
    const double zSpan = std::max(1e-6, zHi - zLo);
    if (opts.useDepthColormap && !lut.empty())
        scene.colors.reserve(static_cast<std::size_t>(nVerts) * 3);

    for (const paleo::fault::FaultSurfaceVertex &v : mesh.vertices) {
        const double sx = (v.x - cx) * scale;
        const double sy = (zAlreadyUp ? (v.z - cz) : -(v.z - cz)) * scale;
        const double sz = (v.y - cy) * scale;
        scene.positions.push_back(static_cast<float>(sx));
        scene.positions.push_back(static_cast<float>(sy));
        scene.positions.push_back(static_cast<float>(sz));
        if (opts.useDepthColormap && !lut.empty()) {
            const double rawT = std::clamp((v.z - zLo) / zSpan, 0.0, 1.0);
            const double t = zAlreadyUp ? rawT : (1.0 - rawT);
            const size_t idx = std::min<size_t>(lut.size() - 1, static_cast<size_t>(std::llround(t * (lut.size() - 1))));
            const QColor c(lut[idx]);
            scene.colors.push_back(static_cast<float>(c.redF()));
            scene.colors.push_back(static_cast<float>(c.greenF()));
            scene.colors.push_back(static_cast<float>(c.blueF()));
        }
    }
    for (const paleo::fault::FaultSurfaceTriangle &t : mesh.triangles) {
        scene.triangleIndices.push_back(static_cast<unsigned>(t.a));
        scene.triangleIndices.push_back(static_cast<unsigned>(t.b));
        scene.triangleIndices.push_back(static_cast<unsigned>(t.c));
    }
    computeSmoothNormals(scene.positions, scene.triangleIndices, &scene.normals);

    QHash<QString, QVector<int>> byStick;
    for (int i = 0; i < nVerts; ++i) {
        const QString id = mesh.vertices.at(i).stickId;
        if (!id.isEmpty() && mesh.vertices.at(i).pointIndex >= 0)
            byStick[id].append(i);
    }
    for (auto it = byStick.begin(); it != byStick.end(); ++it) {
        QVector<int> order = it.value();
        std::sort(order.begin(), order.end(), [&](int a, int b) {
            return mesh.vertices.at(a).pointIndex < mesh.vertices.at(b).pointIndex;
        });
        for (int i = 1; i < order.size(); ++i) {
            scene.stickLineIndices.push_back(static_cast<unsigned>(order[i - 1]));
            scene.stickLineIndices.push_back(static_cast<unsigned>(order[i]));
        }
    }
    if (scene.stickCount <= 0)
        scene.stickCount = byStick.size();
    return scene;
}

FaultSceneFit fitFaultSceneCamera(SeismicCameraController &camera, const FaultSceneMesh &mesh, float aspect)
{
    FaultSceneFit fit;
    if (mesh.positions.size() < 3)
        return fit;
    glm::vec3 lo(std::numeric_limits<float>::max());
    glm::vec3 hi(std::numeric_limits<float>::lowest());
    for (std::size_t i = 0; i + 2 < mesh.positions.size(); i += 3) {
        const glm::vec3 p(mesh.positions[i], mesh.positions[i + 1], mesh.positions[i + 2]);
        lo = glm::min(lo, p);
        hi = glm::max(hi, p);
    }
    fit.minBound = lo;
    fit.maxBound = hi;
    fit.valid = true;
    camera.FitToBounds(lo, hi, aspect);
    const float radius = std::max(0.1f, glm::length(hi - lo) * 0.5f);
    const float distance = std::max(camera.Distance(), 0.2f);
    fit.zNear = std::max(0.05f, (distance - radius) * 0.35f);
    fit.zFar = std::max(fit.zNear + 1.f, (distance + radius) * 2.0f);
    return fit;
}

bool faultSceneBoundsInsideFrustum(const SeismicCameraController &camera, const FaultSceneFit &fit, float aspect,
                                   float ndcLimit)
{
    if (!fit.valid)
        return false;
    const glm::mat4 view = camera.BuildViewMatrix();
    const glm::mat4 proj = camera.BuildProjectionMatrix(aspect, 45.f, fit.zNear, fit.zFar);
    for (int bit = 0; bit < 8; ++bit) {
        const glm::vec3 p = corner(fit.minBound, fit.maxBound, bit);
        const glm::vec4 clip = proj * view * glm::vec4(p, 1.f);
        if (!(clip.w > 0.f))
            return false;
        const glm::vec3 ndc = glm::vec3(clip) / clip.w;
        if (std::fabs(ndc.x) > ndcLimit || std::fabs(ndc.y) > ndcLimit || std::fabs(ndc.z) > ndcLimit)
            return false;
    }
    return true;
}

void drawFaultSceneOverlay(QPainter *p, const QRect &viewportRect, const glm::mat4 &view, const glm::mat4 &proj,
                           const FaultSceneMesh &mesh, const FaultSceneFit &fit)
{
    if (!p || !fit.valid || viewportRect.isEmpty())
        return;
    const auto &t = PaleoTheme::tokens();
    p->setRenderHint(QPainter::Antialiasing, true);

    // 1. 左上角断层标题与网格统计卡片
    if (!mesh.title.isEmpty() || mesh.triangleIndices.size() >= 3) {
        const QString heading = mesh.title.isEmpty() ? QStringLiteral("三维断层曲面") : mesh.title;
        const QString stats = QStringLiteral("%1 根断层棒 · %2 三角面")
                                  .arg(mesh.stickCount)
                                  .arg(mesh.triangleIndices.size() / 3);
        const QFont titleFont = PaleoTheme::bodyFont(t.bodyPt);
        const QFont metaFont = PaleoTheme::monoFont(t.labelPt);
        const QFontMetrics tfm(titleFont), mfm(metaFont);
        const int cw = std::max(tfm.horizontalAdvance(heading), mfm.horizontalAdvance(stats)) + t.spacingMd * 2;
        const int ch = tfm.height() + mfm.height() + t.spacingSm + t.spacingXs * 2;
        const QRect card(viewportRect.left() + t.spacingMd, viewportRect.top() + t.spacingMd, cw, ch);
        QColor bg = t.surface;
        bg.setAlpha(224);
        p->setPen(QPen(t.border, 1));
        p->setBrush(bg);
        p->drawRoundedRect(card, t.radiusSm, t.radiusSm);
        p->setFont(titleFont);
        p->setPen(t.text);
        p->drawText(card.adjusted(t.spacingSm, t.spacingXs, -t.spacingSm, 0), Qt::AlignLeft | Qt::AlignTop, heading);
        p->setFont(metaFont);
        p->setPen(t.textMuted);
        p->drawText(card.adjusted(t.spacingSm, 0, -t.spacingSm, -t.spacingXs), Qt::AlignLeft | Qt::AlignBottom, stats);
    }

    // 2. 包围盒世界坐标轴范围标签（选靠前下方棱边与左侧立柱，避免遮挡断层本体与相邻角标）
    if (mesh.showBoundsBox && mesh.hasWorldBounds) {
        p->setFont(PaleoTheme::monoFont(t.labelPt));
        const QFontMetrics fm(p->font());
        const glm::vec3 center = 0.5f * (fit.minBound + fit.maxBound);
        const auto pickLowerMid = [&](const glm::vec3 &a0, const glm::vec3 &a1,
                                      const glm::vec3 &b0, const glm::vec3 &b1) {
            const glm::vec3 ma = 0.5f * (a0 + a1);
            const glm::vec3 mb = 0.5f * (b0 + b1);
            bool va = false, vb = false;
            const QPointF pa = projectToScreen(ma, view, proj, viewportRect, &va);
            const QPointF pb = projectToScreen(mb, view, proj, viewportRect, &vb);
            if (va && (!vb || pa.y() >= pb.y()))
                return ma;
            return mb;
        };
        const auto pushOut = [&](const glm::vec3 &v, float dist) {
            glm::vec3 d(v.x - center.x, (v.y <= center.y) ? -0.35f : 0.35f, v.z - center.z);
            const float len = glm::length(d);
            return len > 1e-4f ? v + (d / len) * dist : v;
        };
        const glm::vec3 xMid = pickLowerMid(
            {fit.minBound.x, fit.minBound.y, fit.minBound.z}, {fit.maxBound.x, fit.minBound.y, fit.minBound.z},
            {fit.minBound.x, fit.minBound.y, fit.maxBound.z}, {fit.maxBound.x, fit.minBound.y, fit.maxBound.z});
        const glm::vec3 yMid = pickLowerMid(
            {fit.minBound.x, fit.minBound.y, fit.minBound.z}, {fit.minBound.x, fit.minBound.y, fit.maxBound.z},
            {fit.maxBound.x, fit.minBound.y, fit.minBound.z}, {fit.maxBound.x, fit.minBound.y, fit.maxBound.z});
        const double zTop = mesh.zUp ? mesh.worldZMax : mesh.worldZMin;
        const double zBottom = mesh.zUp ? mesh.worldZMin : mesh.worldZMax;
        const struct { glm::vec3 pos; QString text; } ticks[] = {
            {pushOut(xMid, 0.72f), QStringLiteral("X %1 – %2").arg(fmtCoord(mesh.worldXMin), fmtCoord(mesh.worldXMax))},
            {pushOut(yMid, 0.72f), QStringLiteral("Y %1 – %2").arg(fmtCoord(mesh.worldYMin), fmtCoord(mesh.worldYMax))},
            {pushOut({fit.minBound.x, fit.maxBound.y, fit.minBound.z}, 0.50f), QStringLiteral("Z %1").arg(fmtCoord(zTop))},
            {pushOut({fit.minBound.x, fit.minBound.y, fit.maxBound.z}, 0.55f), QStringLiteral("Z %1").arg(fmtCoord(zBottom))},
        };
        QVector<QRect> placed;
        if (!mesh.title.isEmpty() || mesh.triangleIndices.size() >= 3)
            placed.push_back(QRect(viewportRect.left(), viewportRect.top(), 260, 72));
        if (mesh.useDepthColormap)
            placed.push_back(QRect(viewportRect.right() - 152, viewportRect.top(), 152, 228));
        QColor chipBg = t.surface;
        chipBg.setAlpha(224);
        for (const auto &tk : ticks) {
            bool vis = false;
            const QPointF pt = projectToScreen(tk.pos, view, proj, viewportRect, &vis);
            if (!vis)
                continue;
            QRect box = fm.boundingRect(tk.text).adjusted(-6, -2, 6, 2);
            box.moveCenter(pt.toPoint());
            if (!viewportRect.adjusted(6, 6, -6, -6).contains(box))
                continue;
            bool overlaps = false;
            for (const QRect &r : placed) {
                if (r.adjusted(-4, -4, 4, 4).intersects(box)) {
                    overlaps = true;
                    break;
                }
            }
            if (overlaps)
                continue;
            placed.push_back(box);
            p->setPen(QPen(t.border, 1));
            p->setBrush(chipBg);
            p->drawRoundedRect(box, t.radiusSm, t.radiusSm);
            p->setPen(t.text);
            p->drawText(box, Qt::AlignCenter, tk.text);
        }
    }

    // 3. 高程色标图例卡（彩虹谱数据符号色，不随暗色主题翻转映射）
    if (mesh.useDepthColormap && mesh.hasWorldBounds) {
        const std::vector<QRgb> lut = Seismic3DColorMap::preset(QStringLiteral("彩虹谱")).buildLut();
        if (!lut.empty()) {
            const int cardW = 128;
            const int cardH = 208;
            const QRect card(viewportRect.right() - cardW - t.spacingMd,
                             viewportRect.top() + t.spacingMd, cardW, cardH);
            QColor bg = t.surface;
            bg.setAlpha(232);
            p->setPen(QPen(t.border, 1));
            p->setBrush(bg);
            p->drawRoundedRect(card, t.radiusSm, t.radiusSm);

            p->setFont(PaleoTheme::bodyFont(t.labelPt));
            p->setPen(t.text);
            const double zTop = mesh.zUp ? mesh.worldZMax : mesh.worldZMin;
            const double zBottom = mesh.zUp ? mesh.worldZMin : mesh.worldZMax;
            p->drawText(card.adjusted(t.spacingSm, t.spacingXs + 2, -t.spacingSm, 0),
                        Qt::AlignLeft | Qt::AlignTop,
                        mesh.zUp ? QStringLiteral("高程 Z (m)") : QStringLiteral("深度 Z (m)"));

            const QRect bar(card.left() + t.spacingSm, card.top() + 30, 16, cardH - 44);
            QLinearGradient grad(bar.left(), bar.bottom(), bar.left(), bar.top());
            for (int s = 0; s <= 8; ++s) {
                const double f = s / 8.0;
                const size_t idx = std::min<size_t>(lut.size() - 1, static_cast<size_t>(std::llround(f * (lut.size() - 1))));
                QColor c(lut[idx]);
                c.setAlpha(255);
                grad.setColorAt(f, c);
            }
            p->fillRect(bar, grad);
            // 清除上一张卡片留下的实色 brush，避免 drawRect 覆盖彩虹色带。
            p->setBrush(Qt::NoBrush);
            p->setPen(QPen(t.border, 1));
            p->drawRect(bar);

            p->setFont(PaleoTheme::monoFont(t.labelPt));
            p->setPen(t.textMuted);
            for (int s = 0; s <= 4; ++s) {
                const double f = s / 4.0;
                const double z = zBottom + f * (zTop - zBottom);
                const int ty = int(bar.bottom() - f * bar.height());
                p->drawText(QRect(bar.right() + 6, ty - 8, cardW - 36, 16),
                            Qt::AlignLeft | Qt::AlignVCenter, QString::number(z, 'f', 0));
            }
        }
    }
}

FaultSurfaceRenderer::~FaultSurfaceRenderer() = default;

void FaultSurfaceRenderer::Cleanup(QOpenGLFunctions_3_3_Core *gl)
{
    if (!gl)
        return;
    for (GLuint *b : {&ebo_, &lineEbo_, &vbo_, &normalVbo_, &colorVbo_, &boxVbo_}) {
        if (*b) { gl->glDeleteBuffers(1, b); *b = 0; }
    }
    for (GLuint *v : {&vao_, &lineVao_, &boxVao_}) {
        if (*v) { gl->glDeleteVertexArrays(1, v); *v = 0; }
    }
    indexCount_ = lineIndexCount_ = boxVertexCount_ = 0;
    program_.reset();
    lineProgram_.reset();
    initialized_ = false;
}

bool FaultSurfaceRenderer::Initialize(QOpenGLFunctions_3_3_Core *gl)
{
    if (!gl)
        return false;
    Cleanup(gl);

    program_ = std::make_unique<QOpenGLShaderProgram>();
    static const char *kVert = R"GLSL(
#version 330 core
layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec3 color;
uniform mat4 view;
uniform mat4 projection;
out vec3 vNormal;
out vec3 vColor;
void main() {
    vNormal = normal;
    vColor = color;
    gl_Position = projection * view * vec4(position, 1.0);
}
)GLSL";
    static const char *kFrag = R"GLSL(
#version 330 core
in vec3 vNormal;
in vec3 vColor;
uniform float uAlpha;
out vec4 fragColor;
void main() {
    vec3 n = normalize(vNormal);
    vec3 l1 = normalize(vec3(0.45, 0.72, 0.52));
    vec3 l2 = normalize(vec3(-0.35, -0.25, -0.65));
    float diff = 0.42 + 0.46 * abs(dot(n, l1)) + 0.16 * abs(dot(n, l2));
    fragColor = vec4(clamp(vColor * diff, 0.0, 1.0), uAlpha);
}
)GLSL";

    lineProgram_ = std::make_unique<QOpenGLShaderProgram>();
    static const char *kLineVert = R"GLSL(
#version 330 core
layout(location = 0) in vec3 position;
uniform mat4 view;
uniform mat4 projection;
void main() { gl_Position = projection * view * vec4(position, 1.0); }
)GLSL";
    static const char *kLineFrag = R"GLSL(
#version 330 core
uniform vec3 uColor;
uniform float uAlpha;
out vec4 fragColor;
void main() { fragColor = vec4(uColor, uAlpha); }
)GLSL";

    if (!program_->addShaderFromSourceCode(QOpenGLShader::Vertex, kVert) ||
        !program_->addShaderFromSourceCode(QOpenGLShader::Fragment, kFrag) || !program_->link() ||
        !lineProgram_->addShaderFromSourceCode(QOpenGLShader::Vertex, kLineVert) ||
        !lineProgram_->addShaderFromSourceCode(QOpenGLShader::Fragment, kLineFrag) || !lineProgram_->link())
        return false;

    gl->glGenVertexArrays(1, &vao_);
    gl->glGenVertexArrays(1, &lineVao_);
    gl->glGenVertexArrays(1, &boxVao_);
    gl->glGenBuffers(1, &vbo_);
    gl->glGenBuffers(1, &normalVbo_);
    gl->glGenBuffers(1, &colorVbo_);
    gl->glGenBuffers(1, &ebo_);
    gl->glGenBuffers(1, &lineEbo_);
    gl->glGenBuffers(1, &boxVbo_);
    initialized_ = true;
    return true;
}

bool FaultSurfaceRenderer::Update(QOpenGLFunctions_3_3_Core *gl, const FaultSceneMesh &mesh)
{
    mesh_ = mesh;
    if (!gl || !initialized_)
        return false;
    indexCount_ = GLsizei(mesh.triangleIndices.size());
    lineIndexCount_ = GLsizei(mesh.stickLineIndices.size());

    const size_t vertCount = mesh.positions.size() / 3;
    std::vector<float> normals = mesh.normals;
    if (normals.size() != mesh.positions.size())
        computeSmoothNormals(mesh.positions, mesh.triangleIndices, &normals);
    std::vector<float> colors = mesh.colors;
    if (colors.size() != mesh.positions.size()) {
        colors.resize(vertCount * 3);
        for (size_t i = 0; i < vertCount; ++i) {
            colors[i * 3] = mesh.color.redF();
            colors[i * 3 + 1] = mesh.color.greenF();
            colors[i * 3 + 2] = mesh.color.blueF();
        }
    }

    gl->glBindVertexArray(vao_);
    gl->glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    gl->glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(mesh.positions.size() * sizeof(float)), mesh.positions.data(), GL_STATIC_DRAW);
    gl->glEnableVertexAttribArray(0);
    gl->glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), nullptr);

    gl->glBindBuffer(GL_ARRAY_BUFFER, normalVbo_);
    gl->glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(normals.size() * sizeof(float)), normals.data(), GL_STATIC_DRAW);
    gl->glEnableVertexAttribArray(1);
    gl->glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), nullptr);

    gl->glBindBuffer(GL_ARRAY_BUFFER, colorVbo_);
    gl->glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(colors.size() * sizeof(float)), colors.data(), GL_STATIC_DRAW);
    gl->glEnableVertexAttribArray(2);
    gl->glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), nullptr);

    gl->glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo_);
    gl->glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(mesh.triangleIndices.size() * sizeof(unsigned)),
                     mesh.triangleIndices.data(), GL_STATIC_DRAW);

    gl->glBindVertexArray(lineVao_);
    gl->glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    gl->glEnableVertexAttribArray(0);
    gl->glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), nullptr);
    gl->glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, lineEbo_);
    gl->glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(mesh.stickLineIndices.size() * sizeof(unsigned)),
                     mesh.stickLineIndices.data(), GL_STATIC_DRAW);

    boxVertexCount_ = 0;
    if (mesh.showBoundsBox && vertCount > 0) {
        glm::vec3 lo(std::numeric_limits<float>::max());
        glm::vec3 hi(std::numeric_limits<float>::lowest());
        for (size_t i = 0; i < vertCount; ++i) {
            const glm::vec3 p(mesh.positions[i * 3], mesh.positions[i * 3 + 1], mesh.positions[i * 3 + 2]);
            lo = glm::min(lo, p);
            hi = glm::max(hi, p);
        }
        std::vector<float> boxVerts;
        buildBoundsBoxVertices(lo, hi, &boxVerts);
        boxVertexCount_ = GLsizei(boxVerts.size() / 3);
        gl->glBindVertexArray(boxVao_);
        gl->glBindBuffer(GL_ARRAY_BUFFER, boxVbo_);
        gl->glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(boxVerts.size() * sizeof(float)), boxVerts.data(), GL_STATIC_DRAW);
        gl->glEnableVertexAttribArray(0);
        gl->glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), nullptr);
    }
    gl->glBindVertexArray(0);
    return true;
}

void FaultSurfaceRenderer::Render(QOpenGLFunctions_3_3_Core *gl, const glm::mat4 &view,
                                  const glm::mat4 &projection) const
{
    if (!gl || !initialized_ || !program_ || !lineProgram_)
        return;

    const auto &t = PaleoTheme::tokens();
    gl->glEnable(GL_BLEND);
    gl->glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    // 1. 独立包围盒与参考底网（跟随 UI 主题 border 色）
    if (mesh_.showBoundsBox && boxVertexCount_ >= 2) {
        lineProgram_->bind();
        const GLuint lp = lineProgram_->programId();
        gl->glUniformMatrix4fv(gl->glGetUniformLocation(lp, "view"), 1, GL_FALSE, glm::value_ptr(view));
        gl->glUniformMatrix4fv(gl->glGetUniformLocation(lp, "projection"), 1, GL_FALSE, glm::value_ptr(projection));
        const QColor bc = t.textMuted;
        gl->glUniform3f(gl->glGetUniformLocation(lp, "uColor"), bc.redF(), bc.greenF(), bc.blueF());
        gl->glUniform1f(gl->glGetUniformLocation(lp, "uAlpha"), 0.60f);
        gl->glBindVertexArray(boxVao_);
        gl->glDrawArrays(GL_LINES, 0, boxVertexCount_);
        lineProgram_->release();
    }

    // 2. 光照着色断面三角网（polygon offset 避免与断棒线 Z 冲突）
    if (indexCount_ >= 3) {
        program_->bind();
        const GLuint progId = program_->programId();
        gl->glUniformMatrix4fv(gl->glGetUniformLocation(progId, "view"), 1, GL_FALSE, glm::value_ptr(view));
        gl->glUniformMatrix4fv(gl->glGetUniformLocation(progId, "projection"), 1, GL_FALSE, glm::value_ptr(projection));
        gl->glUniform1f(gl->glGetUniformLocation(progId, "uAlpha"), mesh_.alpha);
        gl->glEnable(GL_POLYGON_OFFSET_FILL);
        gl->glPolygonOffset(1.0f, 1.0f);
        gl->glDepthMask(mesh_.alpha >= 0.99f ? GL_TRUE : GL_FALSE);
        gl->glBindVertexArray(vao_);
        gl->glDrawElements(GL_TRIANGLES, indexCount_, GL_UNSIGNED_INT, nullptr);
        gl->glDisable(GL_POLYGON_OFFSET_FILL);
        gl->glDepthMask(GL_TRUE);
        program_->release();
    }

    // 3. 断层棒骨架线
    if (lineIndexCount_ >= 2) {
        lineProgram_->bind();
        const GLuint lp = lineProgram_->programId();
        gl->glUniformMatrix4fv(gl->glGetUniformLocation(lp, "view"), 1, GL_FALSE, glm::value_ptr(view));
        gl->glUniformMatrix4fv(gl->glGetUniformLocation(lp, "projection"), 1, GL_FALSE, glm::value_ptr(projection));
        const QColor sc = mesh_.useDepthColormap ? t.text : mesh_.color.darker(125);
        gl->glUniform3f(gl->glGetUniformLocation(lp, "uColor"), sc.redF(), sc.greenF(), sc.blueF());
        gl->glUniform1f(gl->glGetUniformLocation(lp, "uAlpha"), mesh_.useDepthColormap ? 0.38f : 0.90f);
        gl->glBindVertexArray(lineVao_);
        gl->glDrawElements(GL_LINES, lineIndexCount_, GL_UNSIGNED_INT, nullptr);
        lineProgram_->release();
    }

    gl->glBindVertexArray(0);
    gl->glDisable(GL_BLEND);
}

} // namespace seismic
