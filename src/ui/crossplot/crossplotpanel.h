// 层：视图
#pragma once
#include "domain/paleoexport.h"
#include "domain/faciesclassification.h"
#include "ui/paleotheme_tokens.h"
#include <QImage>
#include <QPixmap>
#include <QWidget>
class QComboBox;
class QListWidget;
class QLabel;
class QPushButton;
class QProgressBar;
class QSpinBox;
class QCheckBox;
class QDoubleSpinBox;
namespace paleo::crossplot {
class PALEO_DOMAIN_UI_WELLS_EXPORT CrossplotCanvas : public QWidget {
  Q_OBJECT
public:
  explicit CrossplotCanvas(QWidget *parent = nullptr);
  void setFrame(const PlotFrame &);
  void setSelection(const QVector<int> &);
  QRectF plotRect() const;
signals:
  void lassoRequested(const QVector<QPointF> &vertices);
  void pointRequested(QPointF point);

protected:
  void paintEvent(QPaintEvent *) override;
  void mousePressEvent(QMouseEvent *) override;
  void mouseMoveEvent(QMouseEvent *) override;
  void mouseReleaseEvent(QMouseEvent *) override;
  void changeEvent(QEvent *) override;

private:
  QPointF normalized(QPointF) const;
  void densityImage();
  // 主题代次比对：隐藏子控件收不到 ApplicationPaletteChange，位图缓存与
  // 密度图会留着旧主题配色——绘制前按 currentTheme() 比对失效。
  void invalidateThemeCaches();
  // #557：非手势内容全量渲染（背景/轴/密度图/散点/选点，不含橡皮筋）——
  // 缓存直绘共用同一函数，同输入逐像素一致。
  void renderPlot(QPainter &);
  PlotFrame m_frame;
  QVector<int> m_selected;
  QVector<QPointF> m_gesture;
  QPointF m_start;
  bool m_dragging = false, m_box = false;
  QImage m_density;
  // 密度图 / 位图缓存构建时的主题（PaleoTheme::Theme）：切换后与
  // currentTheme() 不符即重建，防隐藏期切主题留下旧配色。
  PaleoTheme::Theme m_cacheTheme = PaleoTheme::Theme::Light;
  // #557：整幅位图缓存——手势（框选/套索）期间 paintEvent 只 blit 缓存 +
  // 重画橡皮筋，鼠标 move 不再逐点重绘散点；随 setFrame/setSelection/主题
  // 切换置脏，尺寸或 DPR 变化在重建时就地检出。
  QPixmap m_plotCache;
  bool m_cacheDirty = true;
};
class PALEO_DOMAIN_UI_WELLS_EXPORT CrossplotPanel : public QWidget {
  Q_OBJECT
public:
  explicit CrossplotPanel(QWidget *parent = nullptr);
  void setSources(const QVector<SourceChoice> &);
  void setDimensions(const QStringList &names);
  void setFrame(const PlotFrame &);
  void setSelection(const Selection &, const QStringList &names);
  void setBusy(bool busy);
  void setProgress(int percent);
  void setMessage(const QString &);
  void setClassified(bool available, const QVector<qint64> &counts = {});
  Axes axes() const;
  // 持久化用：有尚未落到下拉框的恢复请求时返回该 X/Y/Z，否则同 axes()。
  Axes axesForState() const;
  // 恢复已保存的轴索引（与 axes() 同口径）。维度未灌入时先记住，
  // setDimensions 后再落。维度已在但索引越界 → false，下拉框不动。
  bool restoreAxes(int x, int y, int z);
  // 当前面板参数快照（run/train 共用同一组装口径；selection 仅分类用）。
  ClassificationOptions options() const;
  CrossplotCanvas *canvas() const { return m_canvas; }
signals:
  void samplesRequested(const QStringList &sourceIds);
  void axesRequested(const paleo::crossplot::Axes &);
  void lassoRequested(const QVector<QPointF> &);
  void pointRequested(QPointF);
  void classifyRequested(const paleo::crossplot::ClassificationOptions &);
  void writeRequested();
  void cancelRequested();
  void assignLabelRequested(const QString &className);
  void clearTrainingRequested();
  void trainRequested();
  void methodChanged();
  // 训练相关参数（CV 折数 / kNN 近邻）变更：范围与 validateTrainingSet 下限
  // 耦合（cvFolds ≥ 2、knnNeighbors ≥ 1；另受 QDA 每类维度+1、LDA 自由度
  // 约束），controller 收到后重算训练可用态。
  void paramsChanged();

public slots:
  // 训练按钮三态：enabled=false 时 tooltip=reason（空态禁用先例同
  // constraintpage 分支式文案）；enabled=true 时 reason 留空或附 warnings 摘要
  // （非阻断）。监督族运行按钮的禁用原因只按此口径分流：!enabled 取 reason，
  // enabled 但未训练落固定文案——warnings 摘要绝不冒充禁用原因。
  void setTrainingState(bool enabled, const QString &reason);
  void setTrainingSummary(const QString &summary);
  // 训练质量展示（CV 混淆矩阵 + 每类 precision/recall + warnings，只读；
  // 禁「准确率」字样）。空 report = 清空。
  void setTrainingQuality(const QVariantMap &report);
  // 已训练且与当前方法/标注匹配（controller 依 workflow 门禁语义下发）；
  // 监督族的运行按钮要求「训练态可用且已训练」二者兼备。
  void setModelTrained(bool trained);

private:
  void updateMethodParams();
  bool axisIndicesFit(int x, int y, int z) const;
  bool applySavedAxes(bool notify);
  QListWidget *m_sources;
  QComboBox *m_x, *m_y, *m_z, *m_method;
  QSpinBox *m_k, *m_class;
  QDoubleSpinBox *m_yaw, *m_pitch;
  QCheckBox *m_standardize;
  CrossplotCanvas *m_canvas;
  QLabel *m_stats, *m_message, *m_classes;
  QProgressBar *m_progress;
  QPushButton *m_load, *m_run, *m_write, *m_cancel;
  // 标注区（自由词套索标注）：类名输入 + 标注/清除 + 训练按钮与摘要。
  QComboBox *m_className;
  QPushButton *m_assign, *m_clearTraining, *m_train;
  QLabel *m_trainingSummary, *m_quality;
  // 方法相关参数：SOM 原型网格、kNN 近邻、监督 CV 折数、伴生掩膜阈值。
  // 掩膜阈值为百分数整型 spin（5–95 ↔ 0.05–0.95，步 5 ↔ 0.05，默认 50 ↔
  // 0.5）——域口径 [0,1] 由 options() 除 100 落定；不增 QDoubleSpinBox
  // （既有 yaw/pitch 计数契约）。
  QSpinBox *m_somWidth, *m_somHeight, *m_knnK, *m_cvFolds, *m_maskThreshold;
  QVector<QPointF> m_lasso;
  bool m_busy = false, m_haveSamples = false, m_classified = false;
  // 训练态（controller 经 setTrainingState/setModelTrained 下发；视图只记
  // 状态不判断）：m_trainEnabled = 当前方法+样本+标注 validate 通过；
  // m_modelTrained = 模型新鲜且与方法匹配。监督族运行按钮要求二者兼备
  // （无监督族不参与者两态，恒可用）。
  bool m_trainEnabled = false, m_modelTrained = false;
  QString m_trainReason;
  // restoreAxes 在维度到达前记住的 X/Y/Z（z 与 axes().z 同口径，-1 = 二维）。
  bool m_hasSavedAxes = false;
  int m_savedAxisX = 0, m_savedAxisY = 1, m_savedAxisZ = -1;
  // busy 对偶 tooltip 备份（控件, 常态 tooltip）：setBusy 忙/闲切换时统一
  // 换「任务进行中」/还原，参照 m_train/m_cancel 写法。
  QList<QPair<QWidget *, QString>> m_tooltips;
};
} // namespace paleo::crossplot
