// 层：视图
#pragma once
#include "domain/paleoexport.h"

#include "ui/paleodialog.h"
#include <QEvent>
#include <QPair>
#include <QString>
#include <QVector>

#include <memory>

class QPainter;
class QRectF;

#include <QList>

#include "wellcompositestore.h"

// ui/wellcomposite/depthtools — 深度交互工具集（D2.1/D2.7/D2.11/D2.12/D6.3）
//
// 纯函数（吸附/步长/读数/单位换算）+ Ctrl+G 跳深度对话框。
// 画布与面板共用；无状态、可单测。

class QDoubleSpinBox;
class QLabel;

namespace WellComposite
{

namespace DepthTools
{

// 深度刻度线（标志层/marker）便捷别名
using MarkerLine = QPair<double, QString>;

// nice 步长序列（与标尺道一致）：0.5 → 1000
double niceStepFor(double pxPerMeter, double minPixelSpacing = 36.0);

// D2.1 深度吸附：优先标志层线（距离 ≤ 阈值米），其次整刻度网格。
// snapToMarkers/snapToGrid 可分别关断；都不开或无命中返回原值。
double snapDepth(double rawDepth, const QVector<MarkerLine> &markers,
                 double thresholdMeters, bool snapToMarkers, bool snapToGrid,
                 double gridStep);

// D2.11 最近标志层名（距离在 maxDistanceMeters 内才返回非空；出参给距离）
QString nearestMarkerName(double depth, const QVector<MarkerLine> &markers,
                          double maxDistanceMeters, double *distanceOut = nullptr);

// D2.11 读数条文本：大深度 + 最近标志层。depth 为米；feetDisplay 只换显示。
QString readoutText(double depth, const QVector<MarkerLine> &markers, bool feetDisplay = false);

// D2.12 gap 段：相邻标志层间距 > thresholdMeters 的 (top,bottom,name1,name2) 列表
struct GapSegment
{
  double top = 0.0;
  double bottom = 0.0;
  QString upperMarker;
  QString lowerMarker;
  double span = 0.0;
};
QVector<GapSegment> gapSegments(const QVector<MarkerLine> &markers, double thresholdMeters);

// D6.3 单位换算（显示层换算，数据不动）
constexpr double kMetersPerFoot = 0.3048;
inline double metersToFeet(double m) { return m / kMetersPerFoot; }
inline double feetToMeters(double ft) { return ft * kMetersPerFoot; }
QString formatDepth(double depthMeters, bool feetDisplay);
inline QString formatDepthWithUnit(double depthMeters, bool feetDisplay)
{
  return formatDepth(depthMeters, feetDisplay)
         + (feetDisplay ? QStringLiteral(" ft") : QStringLiteral(" m"));
}

// D2.6 书签管理（列表操作；持久化走 WellCompositeStore）
int addBookmark(QList<DepthBookmark> *bookmarks, const QString &name, double depth);
bool removeBookmark(QList<DepthBookmark> *bookmarks, const QString &name);

// D2.3 钉注管理
int addPin(QList<DepthPin> *pins, double depth, const QString &text);
bool removePinAt(QList<DepthPin> *pins, int index);
bool updatePinText(QList<DepthPin> *pins, int index, const QString &text);

} // namespace DepthTools

// 右键删除钉注：交给面板，按添加/编辑同一路径写入 sidecar。
class PinDeleteEvent : public QEvent
{
public:
  explicit PinDeleteEvent(int index)
    : QEvent(eventType()), m_index(index)
  {
  }

  int index() const { return m_index; }

  static QEvent::Type eventType()
  {
    static const int id = QEvent::registerEventType();
    return static_cast<QEvent::Type>(id);
  }

private:
  int m_index = -1;
};

// D2.7 Ctrl+G 跳深度对话框：输入深度（当前单位制），带范围校验提示
class PALEO_DOMAIN_UI_WELLS_EXPORT GotoDepthDialog : public PaleoDialog
{
  Q_OBJECT

public:
  explicit GotoDepthDialog(double minDepth, double maxDepth, double currentDepth,
                           bool feetDisplay = false, QWidget *parent = nullptr);

  double selectedDepth() const { return m_depth; }

public slots:
  void accept() override;

private:
  double m_minDepth;
  double m_maxDepth;
  bool m_feetDisplay;
  double m_depth;
  QDoubleSpinBox *m_spin = nullptr;
  QLabel *m_lblHint = nullptr;

  friend class GotoDepthDialogTestAccess;
};

class WellTrack;

// 深度道切到 ft 时：刻度数字按英尺画，y 仍与米制道对齐。其它道原样绘制。
void paintBodyRespectingDepthUnit(QPainter &painter, const std::shared_ptr<WellTrack> &track,
                                  const QRectF &body, double topMeters, double bottomMeters,
                                  double pxPerMeter);

// 英尺显示时去掉深度道标题末尾的「(m)」，避免画成「深度 (m) (ft)」。
// 改过标题时返回 true，调用方画完道头后 setTitle(*savedTitle)。
bool prepareFeetDepthTitle(const std::shared_ptr<WellTrack> &track, QString *savedTitle);

} // namespace WellComposite
