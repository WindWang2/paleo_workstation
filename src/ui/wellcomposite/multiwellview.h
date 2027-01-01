// 层：视图
#pragma once
#include "domain/paleoexport.h"

#include "ui/paleodialog.h"
#include <QWidget>

#include <QList>
#include <QPair>
#include <QStringList>
#include <QVector>

#include "wellcompositepanel.h"

class QListWidget;
class QLabel;

// ui/wellcomposite/multiwellview — D5.x 多井对比容器
//
//   D5.1 双井并排（锁步深度滚动可开关 = D2.9 视口同步锁）
//   D5.2 四井 2×2 网格
//   D5.3 同名标志层连线（correlation line 绘制与开关）
//   D5.4 基准面校平：任选标志层作 datum，各井滚动对齐使该标志层同高显示
//   D5.5 井选择器（测区 A1–A20 + 参考井勾选）
//   D5.6 对比模板（井集+道集配置存/取，走 WellCompositeStore sidecar）
//   D5.7 井间层段厚度差表（delta table 侧栏文本）
//
// 容器持有 0–4 个 WellCompositePanel 槽位 + 透明 overlay 绘 correlation 线。

namespace WellComposite
{

class WellSelectionDialog;

// Persistent crosswell link display geometry (stratigraphy-web/crosswell-links/v1
// consumption). The workflow resolver converts document links into this plain
// view struct; the overlay draws them instead of same-name marker matching
// whenever a well pair carries any persistent links. Depths are MD per well,
// matching the panel canvases' marker depth domain.
struct CorrelationLinkDisplay
{
  double leftMd = 0.0;
  double rightMd = 0.0;
  QString name;          // display identity
  QString status;        // review | confirmed
  QString source;        // algorithm | manual
  QString level;         // L3 | L4 | local
  double controlOffset = 0.0; // manual routing bend, fraction of gap width
  bool dangling = false; // endpoint object deleted — warn, never silently drop
  QString linkId;        // persistent object id (edit back-reference)
};

// Persistent links for one adjacent well pair (document well ids).
struct CorrelationLinkSet
{
  qlonglong leftWellId = 0;
  qlonglong rightWellId = 0;
  QVector<CorrelationLinkDisplay> links;
};

class PALEO_DOMAIN_UI_WELLS_EXPORT MultiWellView : public QWidget
{
  Q_OBJECT

public:
  enum class LayoutMode
  {
    Single,
    Dual, // 1×2
    Quad, // 2×2
    Row   // 任意井数横排，外层可用 QScrollArea
  };

  explicit MultiWellView(QWidget *parent = nullptr);
  ~MultiWellView() override;

  void setLayoutMode(LayoutMode mode);
  LayoutMode layoutMode() const { return m_mode; }

  // 占据槽位（槽位数 = 模式容量；返回槽位号，超容量替换末位）
  int setPanel(int slot, WellCompositePanel *panel);
  WellCompositePanel *panelAt(int slot) const;
  int panelCount() const;
  int slotCount() const { return int(m_panels.size()); }
  void clearPanels();
  void setDisplayDepthRange(double top, double bottom);
  QPair<double, double> displayDepthRange() const;
  double displayOffset(const WellCompositePanel *panel) const;
  void setDatumMarker(const QString &name) { m_datumMarker = name; }

  // D5.1/D2.9 锁步滚动开关
  void setLinkScroll(bool link);
  bool linkScroll() const { return m_linkScroll; }

  // D5.3 correlation lines 开关
  void setShowCorrelationLines(bool on);
  bool showCorrelationLines() const { return m_showCorrelation; }

  // 持久连井连接（crosswell-links/v1）：按文档井 id 对键控。任一井对存
  // 在持久连接时，overlay 对该井对只画持久连接（数据模型权威），不再回
  // 退同名标志层匹配；无持久连接的井对保持 legacy 行为。空数组 = 清除。
  void setCorrelationLinkSets(const QVector<CorrelationLinkSet> &sets);
  void clearCorrelationLinkSets() { setCorrelationLinkSets({}); }
  // 查询某井对的持久连接（overlay 绘制/测试观察）；无 → nullptr。
  const CorrelationLinkSet *correlationLinkSet(qlonglong leftWellId,
                                               qlonglong rightWellId) const;

  // 连井编辑模式（模态）：开启后 overlay 捕获鼠标——从一口井道内拖入相邻
  // 井道创建人工连接；拖到既有连接附近横向拖动调整 controlOffset 弯折；
  // 右键连接弹菜单。模式期间面板自身的鼠标交互暂停（overlay 盖住），
  // 退出即恢复透明穿透。默认关闭。
  void setLinkEditMode(bool on);
  bool linkEditMode() const { return m_linkEditMode; }
  // 同名标志层连线对（测试观察）：((井A, 名), (井B, 名)) 屏幕连线由 overlay 画
  QVector<QPair<QString, QString>> correlationPairs() const;

  // D5.4 datum 校平：各井滚动使其同名标志层对齐到视口 40% 高度
  bool alignToDatum(const QString &markerName);
  QString datumMarker() const { return m_datumMarker; }
  void clearDatum();

  // D5.5 井选择（容器只接结果；选择对话框由壳/测试打开）
  void setAvailableWells(const QStringList &wells);
  QStringList availableWells() const { return m_availableWells; }
  void setSelectedWells(const QStringList &wells);
  QStringList selectedWells() const { return m_selectedWells; }

  // D5.7 厚度差表文本（井 × 相邻标志层段厚度；TSV）
  QString deltaTableText() const;

signals:
  void layoutModeChanged(LayoutMode mode);
  void linkScrollChanged(bool link);
  void linkEditModeChanged(bool on);
  // 连井编辑手势产物（深度为各井 MD）。对象捕捉/写入由壳层编排——
  // overlay 只报几何事实，不碰文档模型。
  void manualLinkDragged(qlonglong leftWell, double leftMd,
                         qlonglong rightWell, double rightMd);
  void linkBendDragged(const QString &linkId, double controlOffset);
  void linkMenuRequested(const QString &linkId, const QPoint &globalPos);

private slots:
  void onPanelViewportChanged(double top, double bottom, double span);

protected:
  void resizeEvent(QResizeEvent *event) override;

private:
  int capacity() const;
  void relayout();
  WellCompositePanel *panelForSender(QObject *sender) const;

  LayoutMode m_mode = LayoutMode::Single;
  bool m_linkScroll = true;
  bool m_showCorrelation = true;
  QString m_datumMarker;
  QStringList m_availableWells;
  QStringList m_selectedWells;
  QList<WellCompositePanel *> m_panels; // 槽位数组（可含 nullptr）
  QVector<CorrelationLinkSet> m_linkSets; // 持久连井连接（键 = 文档井 id 对）
  bool m_linkEditMode = false;
  // D.8 当前布局在用的占位标签（relayout 每轮重建，旧标签出布局后即删）
  QList<QLabel *> m_placeholders;
  QWidget *m_overlay = nullptr;
  bool m_syncingScroll = false;

  friend class MultiWellOverlayPainter; // overlay 绘制访问
};

// D5.5 井选择对话框：复选列表（测区井 + 参考井分区标注琥珀/蓝语义 D7.10）
class PALEO_DOMAIN_UI_WELLS_EXPORT WellSelectionDialog : public PaleoDialog
{
  Q_OBJECT

public:
  // wells: 全部可选井；referenceWells 标注为参考井（分区显示）
  WellSelectionDialog(const QStringList &wells, const QStringList &referenceWells,
                      const QStringList &initialSelection, QWidget *parent = nullptr);

  QStringList selectedWells() const { return m_selected; }

  // 测试钩子
  void toggleWell(const QString &name, bool checked);

private:
  QStringList m_wells;
  QStringList m_referenceWells;
  QStringList m_selected;
  class QListWidget *m_list = nullptr;
};

} // namespace WellComposite
