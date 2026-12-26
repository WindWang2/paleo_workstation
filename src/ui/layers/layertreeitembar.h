// 层：视图
#pragma once

#include "domain/paleoexport.h"
#include "qgis/qgisauxiliarylayerhelper.h"

#include <QString>
#include <QWidget>

class QComboBox;
class QLabel;
class QSlider;
class QToolButton;

// 图层树底部紧凑控制栏（2 行，跟随当前选中图层）：
// 不透明度 / 混合模式 / 只读锁定 / 编辑磁吸参与 / 固定伴生参考层。
// 严格保持零 Qgs* 符号泄露，所有底层操作由宿主经 QgisAuxiliaryLayerHelper 执行。
class PALEO_DOMAIN_UI_WELLS_EXPORT LayerTreeItemBar : public QWidget
{
    Q_OBJECT

  public:
    explicit LayerTreeItemBar(QWidget *parent = nullptr);

    void setLayerState(const QString &layerKey,
                       const QgisAuxiliaryLayerHelper::LayerControlState &state);
    QString currentLayerKey() const { return m_layerKey; }

  signals:
    void opacityChanged(const QString &layerKey, int percent);
    void blendModeChanged(const QString &layerKey, int compositionModeInt);
    void lockToggled(const QString &layerKey, bool locked);
    void snapToggled(const QString &layerKey, bool enabled);
    void pinCompanionRequested(const QString &layerKey);

  private:
    QString m_layerKey;
    QSlider *m_opacitySlider = nullptr;
    QLabel *m_opacityValue = nullptr;
    QComboBox *m_blendCombo = nullptr;
    QToolButton *m_lockButton = nullptr;
    QToolButton *m_snapButton = nullptr;
    QToolButton *m_pinButton = nullptr;
};
