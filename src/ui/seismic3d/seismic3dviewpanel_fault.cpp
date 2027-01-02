// 层：视图
#include "seismic3dviewpanel.h"

#include <cmath>

namespace seismic {

void Seismic3DViewPanel::showWorldFaultSurface(const FaultSceneMesh &mesh)
{
    if (!viewport_)
        return;
    // 若先前未加载地震体导致回退态激活，切回 OpenGL 视口承载独立三维断层曲面。
    if (fallbackActive_ && fallback_) {
        fallback_->hide();
        fallbackActive_ = false;
    }
    viewport_->show();
    viewport_->setFaultSceneMesh(mesh);
    const float aspect = viewport_->height() > 0
                             ? static_cast<float>(viewport_->width()) / static_cast<float>(viewport_->height())
                             : 1.5f;
    viewport_->fitFaultSurfaces(aspect);
    // 自动按水平主跨度选择斜侧正对视角，避免默认俯仰正对断面边缘。
    const float spanX = mesh.hasWorldBounds ? float(mesh.worldXMax - mesh.worldXMin) : 1.0f;
    const float spanY = mesh.hasWorldBounds ? float(mesh.worldYMax - mesh.worldYMin) : 1.0f;
    const float yaw = (spanX >= spanY * 0.7f) ? 38.0f : -35.0f;
    viewport_->camera().SetYaw(yaw);
    viewport_->camera().SetPitch(24.0f);
    viewport_->camera().SetDistance(viewport_->camera().Distance() * 0.72f);
    syncPayloadChrome();
    viewport_->update();
}

} // namespace seismic
