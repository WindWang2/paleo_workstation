// 层：视图
#pragma once

#include <QPointF>
#include <QRect>
#include <QRgb>
#include <QString>

#include <glm/glm.hpp>

#include <optional>
#include <vector>

#include "seismiccameracontroller.h"

class QPainter;

namespace seismic {

struct Seismic3DHudState {
    bool hudVisible = true;
    bool hasSeismic = false;
    bool hasProperty = false;
    bool hasFault = false;
    bool frameVisible = true;
    int ilMin = 0;
    int ilMax = 0;
    int xlMin = 0;
    int xlMax = 0;
    double twtMaxMs = 0.0;
    std::vector<QRgb> lut;
    float clipMin = -1.0f;
    float clipMax = 1.0f;
    QString clipBadge;
    bool bipolar = true;
    bool colorbarHovered = false;
};

QRect seismic3DTriadRect(const QRect &vpRect);
QRect seismic3DColorbarHitRect(const QRect &vpRect, bool expanded);

std::optional<SeismicCameraController::PresetView> hitTestSeismic3DTriad(
    const QPointF &pos, const QRect &vpRect, const glm::mat4 &view);

void drawSeismic3DHud(QPainter *p, const QRect &vpRect,
                      const glm::mat4 &view, const glm::mat4 &proj,
                      const Seismic3DHudState &state);

} // namespace seismic
