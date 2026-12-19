// 层：视图
#pragma once

#include "domain/paleoexport.h"

#include <QPoint>
#include <QRect>
#include <QString>
#include <QWidget>

// Zero-animation QPainter overlay rendering center overlay vs 4-edge split drop zones.
class PALEO_DOMAIN_UI_WELLS_EXPORT DragSplitOverlay final : public QWidget {
  Q_OBJECT
public:
  enum class DropZone {
    None,
    CenterOverlay,
    SplitLeft,
    SplitRight,
    SplitTop,
    SplitBottom,
  };

  explicit DragSplitOverlay(QWidget *parent = nullptr);

  static DropZone hitTest(const QRect &bounds, const QPoint &pos);

  void setPreview(DropZone zone, bool compatible, const QString &caption);
  void clearPreview();

  DropZone zone() const { return m_zone; }
  bool isCompatible() const { return m_compatible; }

protected:
  void paintEvent(QPaintEvent *event) override;

private:
  QRect zoneRect(const QRect &bounds) const;

  DropZone m_zone = DropZone::None;
  bool m_compatible = true;
  QString m_caption;
};
