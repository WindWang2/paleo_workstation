// 层：视图
// 方向 65：画布交互控制 TU——鼠标按下/移动/释放（平移、拾取、断层拖拽、卷帘
// 拖动）、滚轮缩放、双击适应窗口、leave 与 hover 读数上报。
#include "ui/seismicsection/seismicsectioncanvas.h"
#include "domain/seismic/sectionaxis.h"

#include <QMouseEvent>
#include <QToolTip>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <limits>

namespace seismic {

namespace {

// #482：hover 十字带脏区——十字线只占「鼠标所在横带（视口全宽）+ 纵带
// （视口全高）」，重绘这两条带即可刷新/擦除十字线，底图、wiggle 多边形、
// 井轨迹全量重绘是大剖面 hover 卡顿源。kCrossPad 覆盖 1px 虚线笔宽与
// 抗锯齿余量；Qt 会把多次 update 合并成一次重绘。
constexpr int kCrossPad = 4;

void updateCrossBand(QWidget *w, const QRect &vp, const QPoint &at)
{
    w->update(QRect(vp.left(), at.y() - kCrossPad, vp.width(), 2 * kCrossPad + 1));
    w->update(QRect(at.x() - kCrossPad, vp.top(), 2 * kCrossPad + 1, vp.height()));
}

} // namespace

void SeismicSectionCanvas::setZoneOverlays(const QVector<SectionZoneDisplay> &zones) {
    m_zoneOverlays = zones;
    touchDisplay();
    update();
}

void SeismicSectionCanvas::setIntersectionOverlays(const QVector<SectionIntersectionDisplay> &intersections) {
    m_intersectionOverlays = intersections;
    touchDisplay();
    update();
}

void SeismicSectionCanvas::setShowAmplitude(bool show) {
    if (m_showAmplitude == show) return;
    m_showAmplitude = show;
    touchDisplay();
    update();
}

void SeismicSectionCanvas::setShowFaults(bool show) {
    if (m_showFaults == show) return;
    m_showFaults = show;
    touchDisplay();
    update();
}

void SeismicSectionCanvas::setShowPointMarkers(bool show) {
    if (m_showPointMarkers == show) return;
    m_showPointMarkers = show;
    touchDisplay();
    update();
}

void SeismicSectionCanvas::setShowZoneAnnotations(bool show) {
    if (m_showZoneAnnotations == show) return;
    m_showZoneAnnotations = show;
    touchDisplay();
    update();
}

void SeismicSectionCanvas::setShowIntersections(bool show) {
    if (m_showIntersections == show) return;
    m_showIntersections = show;
    touchDisplay();
    update();
}

void SeismicSectionCanvas::mousePressEvent(QMouseEvent *event) {
    // 区间/异常带框选模式
    if (m_pickMode == SectionPickMode::ZoneBox && event->button() == Qt::LeftButton &&
        viewportRect().contains(event->pos()) && hasData() &&
        m_orientation == SectionOrientation::Vertical) {
        m_zoneDraftActive = true;
        m_zoneDraftStart = event->pos();
        m_zoneDraftEnd = event->pos();
        m_isPanning = false;
        update();
        return;
    }
    // 特殊点位标注模式——左键拾取剖面坐标与对应平面 XY
    if (m_pickMode == SectionPickMode::PointMarker && event->button() == Qt::LeftButton &&
        viewportRect().contains(event->pos()) && hasData() &&
        m_orientation == SectionOrientation::Vertical) {
        const int col = std::clamp(static_cast<int>(std::round(pixelToTrace(event->pos().x()))), 0, m_traces - 1);
        const double traceFrac = m_traces > 1 ? static_cast<double>(col) / static_cast<double>(m_traces - 1) : 0.0;
        const double twt = pixelToTime(event->pos().y());
        const double depth = m_tdModel.TwtMsToDepth(twt);
        double mapX = qQNaN();
        double mapY = qQNaN();
        if (col < static_cast<int>(m_mapCoords.size())) {
            mapX = m_mapCoords[col].x;
            mapY = m_mapCoords[col].y;
        }
        emit pointMarkerPlaced(col, traceFrac, twt, depth, mapX, mapY);
        return;
    }
    // D4.1：种子拾取模式——点击放点（列号+TWT 交由 dock 解析测线号）
    if (m_pickMode == SectionPickMode::Seed && event->button() == Qt::LeftButton &&
        viewportRect().contains(event->pos()) && hasData()) {
        const double twt = (m_orientation == SectionOrientation::TimeSlice)
            ? m_currentTimeMs : pixelToTime(event->pos().y());
        const int col = std::clamp(static_cast<int>(std::round(pixelToTrace(event->pos().x()))), 0, m_traces - 1);
        emit pickPlaced(col, twt);
        return;
    }
    // D4.4：断层模式——按下开始画折线
    if (m_pickMode == SectionPickMode::Fault && event->button() == Qt::LeftButton &&
        viewportRect().contains(event->pos()) && hasData()) {
        // opt-02：时间切片无 TWT 纵轴语义——断层折线不起草（pixelToTime 用
        // 的是上一条垂直剖面的陈旧 t0/dt，落草即伪 TWT：FaultController 路
        // 径松手无声消失、legacy 会话路径存伪身份断层）。对照 Seed 模式的
        // TimeSlice 分支（种子有采样位概念，有意不同）。
        if (m_orientation == SectionOrientation::TimeSlice) {
            QToolTip::showText(event->globalPosition().toPoint(),
                               tr("时间切片不能画断层（水平向无 TWT，请切回纵/横测线）"),
                               this);
            return;
        }
        m_faultDraft.clear();
        m_faultDraft.append({pixelToTrace(event->pos().x()), pixelToTime(event->pos().y())});
        m_isPanning = false;
        return;
    }
    // 点位右键上下文菜单请求（未命中点位时转发空白处右键菜单）
    if (event->button() == Qt::RightButton && hasData() &&
        m_orientation == SectionOrientation::Vertical && viewportRect().contains(event->pos())) {
        if (m_showPointMarkers) {
            for (const auto &m : m_pointMarkerOverlays) {
                if (!m.visible) continue;
                const double px = traceToPixelX(m.traceFrac * std::max(1, m_traces - 1));
                const double py = timeToPixelY(m.twtMs);
                if (std::hypot(event->pos().x() - px, event->pos().y() - py) <= 10.0) {
                    emit pointMarkerContextRequested(m.id, event->globalPosition().toPoint());
                    return;
                }
            }
        }
        const double trace = std::clamp(pixelToTrace(event->pos().x()), 0.0, double(std::max(0, m_traces - 1)));
        const double frac = m_traces > 1 ? trace / double(m_traces - 1) : 0.0;
        const double twt = pixelToTime(event->pos().y());
        const double depth = m_tdModel.TwtMsToDepth(twt);
        double mx = std::numeric_limits<double>::quiet_NaN();
        double my = std::numeric_limits<double>::quiet_NaN();
        if (!m_mapCoords.empty()) {
            const int idx0 = std::clamp(static_cast<int>(std::floor(trace)), 0, static_cast<int>(m_mapCoords.size()) - 1);
            const int idx1 = std::min(idx0 + 1, static_cast<int>(m_mapCoords.size()) - 1);
            const double t = std::clamp(trace - idx0, 0.0, 1.0);
            mx = m_mapCoords[idx0].x * (1.0 - t) + m_mapCoords[idx1].x * t;
            my = m_mapCoords[idx0].y * (1.0 - t) + m_mapCoords[idx1].y * t;
        }
        emit blankContextRequested(frac, twt, depth, mx, my, event->globalPosition().toPoint());
        return;
    }
    // 点位拖拽起点检测
    if (m_showPointMarkers && m_pickMode == SectionPickMode::None && event->button() == Qt::LeftButton && hasData() &&
        m_orientation == SectionOrientation::Vertical && viewportRect().contains(event->pos())) {
        for (const auto &m : m_pointMarkerOverlays) {
            if (!m.visible) continue;
            const double px = traceToPixelX(m.traceFrac * std::max(1, m_traces - 1));
            const double py = timeToPixelY(m.twtMs);
            if (std::hypot(event->pos().x() - px, event->pos().y() - py) <= 10.0) {
                m_draggingMarkerId = m.id;
                m_dragMarkerFrac = m.traceFrac;
                m_dragMarkerTwt = m.twtMs;
                m_pressPos = event->pos();
                m_pressMoved = false;
                setCursor(Qt::SizeAllCursor);
                update();
                return;
            }
        }
    }
    if (event->button() == Qt::LeftButton || event->button() == Qt::MiddleButton) {
        // D2.10：靠近卷帘分割线 → 拖帘，否则平移
        const double curtainX = curtainPixelX();
        const bool nearCurtain = curtainX > 0 && std::abs(event->pos().x() - curtainX) <= 7.0;
        m_pressPos = event->pos();
        m_pressMoved = false;
        if (nearCurtain && event->button() == Qt::LeftButton) {
            m_draggingCurtain = true;
        } else {
            m_isPanning = true;
        }
        m_lastMousePos = event->pos();
        m_pressPos = event->pos();
        m_dragged = false;
        setCursor(Qt::ClosedHandCursor);
    }
}

void SeismicSectionCanvas::mouseMoveEvent(QMouseEvent *event) {
    const QPoint prevHoverPos = m_currentMousePos;
    const bool prevHoverValid = m_hasHover;
    m_currentMousePos = event->pos();
    m_hasHover = true;

    if ((event->pos() - m_pressPos).manhattanLength() > 4)
        m_pressMoved = true;

    if (m_zoneDraftActive) {
        m_zoneDraftEnd = event->pos();
        update();
        return;
    }
    if (!m_draggingMarkerId.isEmpty() && hasData()) {
        const double trace = std::clamp(pixelToTrace(event->pos().x()), 0.0, double(std::max(0, m_traces - 1)));
        m_dragMarkerFrac = m_traces > 1 ? trace / double(m_traces - 1) : 0.0;
        m_dragMarkerTwt = pixelToTime(event->pos().y());
        updateHoverInfo(event->pos());
        update();
        return;
    }
    if (m_draggingCurtain) {
        const QRect vp = viewportRect();
        setCurtainPos(static_cast<double>(event->pos().x() - vp.left()) / std::max(1, vp.width()));
        return;
    }
    // D4.4：断层折线跟踪
    if (m_pickMode == SectionPickMode::Fault && !m_faultDraft.isEmpty()) {
        m_faultDraft.append({pixelToTrace(event->pos().x()), pixelToTime(event->pos().y())});
        update();
        return;
    }
    if (m_isPanning) {
      if ((event->pos() - m_pressPos).manhattanLength() > 4)
        m_dragged = true;
      const QPoint delta = event->pos() - m_lastMousePos;
      m_panX += delta.x();
      m_panY += delta.y();
      m_lastMousePos = event->pos();
      if (m_dragged && (delta.x() != 0 || delta.y() != 0)) {
        touchDisplay();
        emit userViewportTouched(); // L2：拖动平移 = 用户原生导航
      }
      update();
    } else {
        // 帘附近给 Split 光标提示可拖
        const double curtainX = curtainPixelX();
        if (curtainX > 0 && std::abs(event->pos().x() - curtainX) <= 7.0)
            setCursor(Qt::SplitHCursor);
        else
            setCursor(Qt::CrossCursor);
        updateHoverInfo(event->pos());
        if (hasData() && m_orientation == SectionOrientation::Vertical) {
            QString tip;
            if (m_showPointMarkers) {
                for (const auto &m : m_pointMarkerOverlays) {
                    if (!m.visible) continue;
                    const double px = traceToPixelX(m.traceFrac * std::max(1, m_traces - 1));
                    const double py = timeToPixelY(m.twtMs);
                    if (std::hypot(event->pos().x() - px, event->pos().y() - py) <= 10.0) {
                        tip = tr("%1 (%2)\nTWT: %3 ms%4")
                                  .arg(m.name, m.category, QString::number(m.twtMs, 'f', 1),
                                       m.note.isEmpty() ? QString() : QStringLiteral("\n") + m.note);
                        break;
                    }
                }
            }
            if (tip.isEmpty() && m_showIntersections) {
                for (const auto &it : m_intersectionOverlays) {
                    const double px = traceToPixelX(std::clamp(it.traceFrac, 0.0, 1.0) * std::max(1, m_traces - 1));
                    if (std::abs(event->pos().x() - px) <= 8.0 && event->pos().y() <= viewportRect().top() + 30) {
                        tip = it.tieSummary.isEmpty() ? tr("相交剖面：%1").arg(it.label) : it.tieSummary;
                        break;
                    }
                }
            }
            if (!tip.isEmpty()) {
                QToolTip::showText(event->globalPosition().toPoint(), tip, this);
            }
        }
        // #482：hover 只重绘旧/新十字带脏区（横带全宽 + 纵带全高），
        // 不再整幅 update()——大剖面（ wiggle 多边形 + 井轨迹全量重绘）
        // 的鼠标移动卡顿源。
        const QRect vp = viewportRect();
        if (prevHoverValid && vp.contains(prevHoverPos))
            updateCrossBand(this, vp, prevHoverPos);
        updateCrossBand(this, vp, event->pos());
    }
}

void SeismicSectionCanvas::mouseReleaseEvent(QMouseEvent *event) {
    if (m_zoneDraftActive) {
        const bool commit = event->button() == Qt::LeftButton;
        m_zoneDraftActive = false;
        const QPoint p0 = m_zoneDraftStart;
        const QPoint p1 = event->pos();
        update();
        if (commit && hasData() && m_orientation == SectionOrientation::Vertical && std::abs(p1.x() - p0.x()) >= 4) {
            const double t0 = std::clamp(pixelToTrace(std::min(p0.x(), p1.x())), 0.0, double(std::max(0, m_traces - 1)));
            const double t1 = std::clamp(pixelToTrace(std::max(p0.x(), p1.x())), 0.0, double(std::max(0, m_traces - 1)));
            const double f0 = m_traces > 1 ? t0 / double(m_traces - 1) : 0.0;
            const double f1 = m_traces > 1 ? t1 / double(m_traces - 1) : 0.0;
            const double topTwt = std::abs(p1.y() - p0.y()) >= 6 ? pixelToTime(std::min(p0.y(), p1.y())) : qQNaN();
            const double botTwt = std::abs(p1.y() - p0.y()) >= 6 ? pixelToTime(std::max(p0.y(), p1.y())) : qQNaN();
            emit zoneAnnotationPlaced(f0, f1, topTwt, botTwt);
        }
        return;
    }
    if (!m_draggingMarkerId.isEmpty()) {
        if (event->button() != Qt::LeftButton) {
            // 非左键释放：放弃拖拽（与断层草稿同款），不提交移动
            m_draggingMarkerId.clear();
            setCursor(Qt::CrossCursor);
            update();
            return;
        }
        const QString id = m_draggingMarkerId;
        m_draggingMarkerId.clear();
        setCursor(Qt::CrossCursor);
        if (m_pressMoved && hasData()) {
            const int col = std::clamp(static_cast<int>(std::round(m_dragMarkerFrac * std::max(0, m_traces - 1))),
                                       0, std::max(0, m_traces - 1));
            const double depth = m_tdModel.TwtMsToDepth(m_dragMarkerTwt);
            double mapX = qQNaN(), mapY = qQNaN();
            if (col < static_cast<int>(m_mapCoords.size())) {
                mapX = m_mapCoords[col].x;
                mapY = m_mapCoords[col].y;
            }
            emit pointMarkerMoved(id, m_dragMarkerFrac, m_dragMarkerTwt, depth, mapX, mapY);
        } else {
            emit pointMarkerClicked(id);
        }
        update();
        return;
    }
    if (event->button() == Qt::LeftButton || event->button() == Qt::MiddleButton) {
        m_isPanning = false;
        m_draggingCurtain = false;
        setCursor(Qt::CrossCursor);
    }
    // D4.4：断层折线收笔/清理对任意释放键生效（L3.12）——旧实现只写在
    // 左/中键分支里：左键起草后以其它键释放，草稿既不清除也不收笔，红色
    // 虚线残留并继续随鼠标生长，直到下一次左键按下。左键 = 收笔（≥2 点
    // 才算线）；其它键 = 放弃草稿。
    if (m_pickMode == SectionPickMode::Fault && !m_faultDraft.isEmpty()) {
        if (event->button() == Qt::LeftButton && m_faultDraft.size() >= 2) {
            QVector<QPair<double, double>> fracPts;
            for (const auto &pt : m_faultDraft)
                fracPts.append({pt.first / std::max(1, m_traces - 1), pt.second});
            emit faultDrawn(fracPts);
        }
        m_faultDraft.clear();
        update();
        return;
    }
    // D2.11：左键原地点击（未拖动）→ 道拾取事件（道头卡/解释拾取入口）。
    // 点击与 hover 共用同一取数函数：行号按点击像素解析（旧实现 TimeSlice
    // 分支硬编码 sample 0，上报的是首行幅值而非点击行）。
    if (event->button() == Qt::LeftButton && !m_pressMoved && hasData() &&
        viewportRect().contains(event->pos()) && m_pickMode == SectionPickMode::None) {
        const QRect vp = viewportRect();
        if (m_showIntersections) {
            for (const auto &it : m_intersectionOverlays) {
                const double px = traceToPixelX(std::clamp(it.traceFrac, 0.0, 1.0) * std::max(1, m_traces - 1));
                if (std::abs(event->pos().x() - px) <= 8.0 && event->pos().y() <= vp.top() + 30) {
                    emit intersectionLineClicked(it.otherSectionId, it.otherFrac);
                    return;
                }
            }
        }
        if (m_showPointMarkers) {
            for (const auto &m : m_pointMarkerOverlays) {
                if (!m.visible) continue;
                const double px = traceToPixelX(m.traceFrac * std::max(1, m_traces - 1));
                const double py = timeToPixelY(m.twtMs);
                if (std::hypot(event->pos().x() - px, event->pos().y() - py) <= 10.0) {
                    emit pointMarkerClicked(m.id);
                    return;
                }
            }
        }
        if (m_showZoneAnnotations) {
            for (const auto &z : m_zoneOverlays) {
                if (!z.visible) continue;
                const double x0 = traceToPixelX(std::clamp(z.startFrac, 0.0, 1.0) * std::max(1, m_traces - 1));
                const double x1 = traceToPixelX(std::clamp(z.endFrac, 0.0, 1.0) * std::max(1, m_traces - 1));
                const double y0 = std::isfinite(z.topTwtMs) ? timeToPixelY(z.topTwtMs) : double(vp.top());
                const double y1 = std::isfinite(z.bottomTwtMs) ? timeToPixelY(z.bottomTwtMs) : double(vp.bottom());
                const QRectF box = QRectF(QPointF(std::min(x0, x1), std::min(y0, y1)),
                                          QPointF(std::max(x0, x1), std::max(y0, y1)));
                if (box.contains(event->pos())) {
                    emit zoneAnnotationClicked(z.id);
                    break;
                }
            }
        }
        updateHoverInfo(event->pos(), /*clicked=*/true);
    }
}

void SeismicSectionCanvas::wheelEvent(QWheelEvent *event) {
    const double delta = event->angleDelta().y();
    if (std::abs(delta) < 1.0)
        return;

    if (event->modifiers() & Qt::ControlModifier) {
        // Ctrl+滚轮：以光标为锚缩放
        const double zoomFactor = std::pow(1.15, delta / 120.0);
        const QPointF anchor = event->position();

        const double anchorTrace = pixelToTrace(anchor.x());
        const double anchorY = (m_orientation == SectionOrientation::TimeSlice)
            ? pixelToInline(anchor.y())
            : pixelToTime(anchor.y());

        m_zoomX = std::clamp(m_zoomX * zoomFactor, 0.12, 64.0);
        m_zoomY = std::clamp(m_zoomY * zoomFactor, 0.12, 64.0);

        m_panX = anchor.x() - m_leftMargin - anchorTrace * m_zoomX;
        if (m_orientation == SectionOrientation::TimeSlice) {
            const double rowIdx = (static_cast<double>(m_inlineMax) - anchorY) / std::max(1, m_inlineMax - m_inlineMin) * std::max(1, m_samples - 1);
            m_panY = anchor.y() - m_topMargin - rowIdx * m_zoomY;
        } else {
            m_panY = anchor.y() - m_topMargin - ((anchorY - m_t0Ms) / m_dtMs) * m_zoomY;
        }

        emit zoomChanged(m_zoomX);
        updateHoverInfo(event->position().toPoint());
        touchDisplay();
        emit userViewportTouched(); // L2：Ctrl+滚轮缩放 = 用户原生导航
        update();
        return;
    }

    // 裸滚轮平移（Shift+滚轮横向）
    const double stepPx = (delta / 120.0) * 48.0;
    if (event->modifiers() & Qt::ShiftModifier) {
        m_panX += stepPx;
    } else {
        m_panY += stepPx;
    }
    updateHoverInfo(event->position().toPoint());
    touchDisplay();
    emit userViewportTouched(); // L2：滚轮平移 = 用户原生导航
    update();
}

void SeismicSectionCanvas::mouseDoubleClickEvent(QMouseEvent *) {
    fitToWindow();
    emit userViewportTouched(); // L2：双击适应窗口 = 用户原生导航
}


void SeismicSectionCanvas::leaveEvent(QEvent *) {
    m_hasHover = false;
    update();
    emit traceHoverLeft();
}

void SeismicSectionCanvas::updateHoverInfo(const QPoint &pos, bool clicked) {
  if (!hasData() || !viewportRect().contains(pos))
    return;

  if (m_orientation == SectionOrientation::TimeSlice) {
    const double trace = pixelToTrace(pos.x());
    const double ilVal = pixelToInline(pos.y());
    const int colIdx =
        std::clamp(static_cast<int>(std::round(trace)), 0, m_traces - 1);
    const double spanIl = std::max(1, m_inlineMax - m_inlineMin);
    const int rowIdx = std::clamp(
        static_cast<int>(std::round((static_cast<double>(m_inlineMax) - ilVal) /
                                    spanIl * std::max(1, m_samples - 1))),
        0, m_samples - 1);

    const float amp =
        (colIdx >= 0 && colIdx < m_traces && rowIdx >= 0 && rowIdx < m_samples)
            ? m_slice.Value(colIdx, rowIdx)
            : 0.0f;

    const double xlVal =
        m_xlineMin + (static_cast<double>(colIdx) / std::max(1, m_traces - 1)) *
                         (m_xlineMax - m_xlineMin);
    const double depth = m_tdModel.TwtMsToDepth(m_currentTimeMs);

    if (clicked)
      emit traceClicked(colIdx, m_currentTimeMs, depth, amp, xlVal, ilVal);
    else
      emit traceHovered(colIdx, m_currentTimeMs, depth, amp, xlVal, ilVal);
    return;
  }

  const double trace = pixelToTrace(pos.x());
  const double twt = pixelToTime(pos.y());
  const int traceIdx =
      std::clamp(static_cast<int>(std::round(trace)), 0, m_traces - 1);
  const int sampleIdx = std::clamp(
      static_cast<int>(std::round((twt - m_t0Ms) / m_dtMs)), 0, m_samples - 1);

  const float amp = (traceIdx >= 0 && traceIdx < m_traces && sampleIdx >= 0 &&
                     sampleIdx < m_samples)
                        ? m_slice.Value(traceIdx, sampleIdx)
                        : 0.0f;

  const double depth = m_tdModel.TwtMsToDepth(twt);

  double mapX = qQNaN(), mapY = qQNaN();
  if (traceIdx < static_cast<int>(m_mapCoords.size())) {
    mapX = m_mapCoords[traceIdx].x;
    mapY = m_mapCoords[traceIdx].y;
  }

  if (clicked)
    emit traceClicked(traceIdx, twt, depth, amp, mapX, mapY);
  else
    emit traceHovered(traceIdx, twt, depth, amp, mapX, mapY);
}

} // namespace seismic
