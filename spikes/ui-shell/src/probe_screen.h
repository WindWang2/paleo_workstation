// P0 探针的抓屏部分：独立线程抓屏 + 降采样比较。
// 用独立线程是因为界面线程被重建工作占住时，仍要看到用户实际看到的画面。
#pragma once

#include <QThread>
#include <QWidget>
#include <QWindow>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <vector>

#include <windows.h>

namespace probe {

constexpr int kCellsX = 48;
constexpr int kCellsY = 32;

inline qint64 nowUs() {
  return std::chrono::duration_cast<std::chrono::microseconds>(
             std::chrono::steady_clock::now().time_since_epoch()).count();
}

struct Frame {
  qint64 us = 0;
  std::array<float, size_t(kCellsX) * kCellsY * 3> px{};
};

// 平均每通道绝对差，0–255。
inline double diff(const Frame &a, const Frame &b) {
  double sum = 0;
  for (size_t i = 0; i < a.px.size(); ++i) sum += std::abs(a.px[i] - b.px[i]);
  return sum / double(a.px.size());
}

// 与中位色相差不超过 8 的格子占比，以及该中位色。接近 1 = 一片纯色。
inline double uniformity(const Frame &f, std::array<int, 3> *color) {
  std::array<float, 3> median{};
  for (size_t c = 0; c < 3; ++c) {
    std::vector<float> v;
    v.reserve(size_t(kCellsX) * kCellsY);
    for (size_t i = c; i < f.px.size(); i += 3) v.push_back(f.px[i]);
    std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
    median[c] = v[v.size() / 2];
  }
  int hit = 0;
  for (size_t i = 0; i < f.px.size(); i += 3)
    hit += std::abs(f.px[i] - median[0]) <= 8 && std::abs(f.px[i + 1] - median[1]) <= 8 &&
           std::abs(f.px[i + 2] - median[2]) <= 8;
  *color = {int(median[0]), int(median[1]), int(median[2])};
  return double(hit) / (kCellsX * kCellsY);
}

class ScreenSampler final : public QThread {
public:
  explicit ScreenSampler(const RECT &r) : m_rect(r) {}
  ~ScreenSampler() override { finish(); }
  void finish() { m_stop = true; wait(); }

  std::vector<Frame> frames;  // finish() 之后才可读
  std::atomic<int> captured{0};
  std::atomic<bool> failed{false};

protected:
  void run() override {
    const int w = m_rect.right - m_rect.left, h = m_rect.bottom - m_rect.top;
    HDC screen = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(screen);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void *bits = nullptr;
    HBITMAP bmp = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = bmp ? SelectObject(mem, bmp) : nullptr;
    if (!bmp) failed = true;
    while (!m_stop && !failed) {
      if (!BitBlt(mem, 0, 0, w, h, screen, m_rect.left, m_rect.top, SRCCOPY)) {
        failed = true;
        break;
      }
      GdiFlush();
      Frame f;
      f.us = nowUs();
      reduce(static_cast<const quint8 *>(bits), w, h, &f);
      frames.push_back(f);
      ++captured;
      QThread::usleep(1000);
    }
    if (old) SelectObject(mem, old);
    if (bmp) DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
  }

private:
  static void reduce(const quint8 *bits, int w, int h, Frame *out) {
    for (int cy = 0; cy < kCellsY; ++cy)
      for (int cx = 0; cx < kCellsX; ++cx) {
        const int x0 = cx * w / kCellsX, x1 = std::max(x0 + 1, (cx + 1) * w / kCellsX);
        const int y0 = cy * h / kCellsY, y1 = std::max(y0 + 1, (cy + 1) * h / kCellsY);
        double b = 0, g = 0, r = 0;
        int n = 0;
        for (int y = y0; y < y1; y += 3)
          for (int x = x0; x < x1; x += 3, ++n) {
            const quint8 *p = bits + (qint64(y) * w + x) * 4;
            b += p[0];
            g += p[1];
            r += p[2];
          }
        float *o = &out->px[(size_t(cy) * kCellsX + cx) * 3];
        o[0] = float(r / n);
        o[1] = float(g / n);
        o[2] = float(b / n);
      }
  }

  RECT m_rect;
  std::atomic<bool> m_stop{false};
};

// content 四边各内缩一成后的物理屏幕矩形，避开圆角、焦点线和标签条。
inline RECT physicalRect(const QWidget *content) {
  const QWidget *top = content->window();
  const HWND hwnd = HWND(top->windowHandle() ? top->windowHandle()->winId() : 0);
  POINT origin{0, 0};
  ClientToScreen(hwnd, &origin);
  const qreal dpr = top->devicePixelRatioF();
  const QPoint p = content->mapTo(top, QPoint(0, 0));
  const int dx = content->width() / 10, dy = content->height() / 10;
  const auto px = [dpr](int v) { return LONG(std::lround(v * dpr)); };
  return {origin.x + px(p.x() + dx), origin.y + px(p.y() + dy),
          origin.x + px(p.x() + content->width() - dx), origin.y + px(p.y() + content->height() - dy)};
}

} // namespace probe
