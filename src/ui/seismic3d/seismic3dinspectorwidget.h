// 层：视图
#pragma once

#include "domain/paleoexport.h"

#include <QPointer>
#include <QWidget>

#include "seismic3dcolormap.h"
#include "seismic3dtf.h"
#include "domain/seismic/seismichistogram.h"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QSlider;
class QSpinBox;
class QToolButton;
class QVBoxLayout;

namespace seismic {

class Seismic3DViewPanel;

// 全体振幅直方图 + 可拖拽红/蓝裁剪竖线 + 不透明度传递函数折线 + 可点击渐变色带停靠点
class PALEO_DOMAIN_UI_SEISMIC_EXPORT Seismic3DHistogramCanvas : public QWidget {
    Q_OBJECT
public:
    explicit Seismic3DHistogramCanvas(QWidget *parent = nullptr);

    void setStats(const SeismicAmplitudeStats &stats);
    void setClipWindow(float clipMin, float clipMax, bool perSliceMode);
    void setColorMap(const Seismic3DColorMap &cmap);
    void setTransferFunction(const Seismic3DTransferFunction &tf);

signals:
    void clipDragged(float clipMin, float clipMax, bool isMinHandle);
    void transferFunctionEdited(const Seismic3DTransferFunction &tf);
    void colorStopEdited(int index, QRgb color);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

private:
    QRect histRect() const;
    QRect stopBarRect() const;
    float xToValue(float x) const;
    float valueToX(float val) const;
    int hitTfNode(const QPoint &pos) const;
    int hitColorStop(const QPoint &pos) const;
    int hitClipLine(const QPoint &pos) const; // -1 none, 0 min, 1 max

    SeismicAmplitudeStats stats_;
    float clipMin_ = -1.0f;
    float clipMax_ = 1.0f;
    bool perSliceMode_ = false;
    Seismic3DColorMap cmap_;
    Seismic3DTransferFunction tf_;

    enum class DragKind { None, ClipMin, ClipMax, TfNode };
    DragKind dragKind_ = DragKind::None;
    int dragNode_ = -1;
};

// Petrel 风格三维显示与色彩配置器（同时承载于右侧检查器「属性」页与浮层 Popover）
class PALEO_DOMAIN_UI_SEISMIC_EXPORT Seismic3DInspectorWidget : public QWidget {
    Q_OBJECT
public:
    explicit Seismic3DInspectorWidget(QWidget *parent = nullptr);

    void setTargetPanel(Seismic3DViewPanel *panel);
    [[nodiscard]] Seismic3DViewPanel *targetPanel() const { return panel_.data(); }
    void syncFromPanel();

private:
    void buildUi();
    void buildColorSection(QVBoxLayout *root);
    void buildClipSection(QVBoxLayout *root);
    void buildSweepBookmarkSection(QVBoxLayout *root);
    void wireSignals();
    void populateColorMaps();
    void rebuildBookmarks();

    QPointer<Seismic3DViewPanel> panel_;
    QMetaObject::Connection panelConn_;
    QMetaObject::Connection panelDestroyConn_;

    QComboBox *cboColorMap_ = nullptr;
    QLabel *lblCmapKind_ = nullptr;
    QToolButton *btnInvertCmap_ = nullptr;
    QToolButton *btnFlipPolarity_ = nullptr;
    QComboBox *cboTfPreset_ = nullptr;
    Seismic3DHistogramCanvas *histCanvas_ = nullptr;

    QToolButton *btnClipP99_ = nullptr;
    QToolButton *btnClipP98_ = nullptr;
    QToolButton *btnClipP95_ = nullptr;
    QToolButton *btnClipRms3_ = nullptr;
    QToolButton *btnClipSliceMax_ = nullptr;
    QCheckBox *chkSymmetric_ = nullptr;
    QDoubleSpinBox *spinClipMin_ = nullptr;
    QDoubleSpinBox *spinClipMax_ = nullptr;
    QSlider *sliderGain_ = nullptr;
    QLabel *lblGain_ = nullptr;
    QLabel *lblDiag_ = nullptr;

    QComboBox *cboSweepAxis_ = nullptr;
    QSpinBox *spinSweepFps_ = nullptr;
    QToolButton *btnSweepPlay_ = nullptr;
    QToolButton *btnSweepExport_ = nullptr;
    QComboBox *cboBookmarks_ = nullptr;
    QToolButton *btnBmSave_ = nullptr;
    QToolButton *btnBmDel_ = nullptr;
};

} // namespace seismic
