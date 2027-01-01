// 层：视图
#pragma once

#include "domain/paleoexport.h"
#include "qgis/qgisauxiliarylayerhelper.h"

#include "../paleodialog.h"
#include <QString>
#include <QStringList>
#include <QVector>

class DataCatalog;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QSpinBox;
class QTabWidget;
class QgisCanvasController;
class QgisLayerService;
class QgisProjectService;

// 统一「引入辅助 / 参考图层」对话框：
//   1) 本单元推荐参考（同地层格架单元 / 层位的源汇、单因素、古地理图、地震标注点）
//   2) 工程已有图层与资产（支持检索与类别过滤）
//   3) 外部矢量 / 栅格文件（.gpkg / .shp / .geojson / .tif）
//   4) 在线底图切片（XYZ）
// 严格零 Qgs* 符号泄露，底层加载委托 QgisAuxiliaryLayerHelper。
class PALEO_DOMAIN_UI_WELLS_EXPORT LayerTreeAddDialog : public PaleoDialog
{
    Q_OBJECT

  public:
    explicit LayerTreeAddDialog(
        const QVector<QgisAuxiliaryLayerHelper::AuxiliaryCandidate> &candidates,
        QWidget *parent = nullptr);

    QVector<QgisAuxiliaryLayerHelper::AuxiliaryCandidate> selectedCandidates() const;
    QStringList externalFilePaths() const;
    QString externalCustomTitle() const;
    bool hasXyzRequest() const;
    QString xyzTitle() const;
    QString xyzUrl() const;
    int xyzMaxZoom() const;
    bool lockOnAdd() const;

    // 便捷入口：弹窗收集选择并批量叠加到当前工程地图。
    static int promptAndAddLayers(QWidget *parent,
                                  QgisProjectService *projectSvc,
                                  QgisCanvasController *canvasCtl,
                                  QgisLayerService *layerSvc,
                                  DataCatalog *catalog,
                                  const QString &projectDir,
                                  const QString &activeHorizon,
                                  const QString &activeUnitId,
                                  QString *statusOut = nullptr);

  private:
    void buildRecommendedTab(QTabWidget *tabs);
    void buildProjectTab(QTabWidget *tabs);
    void buildExternalTab(QTabWidget *tabs);
    void buildXyzTab(QTabWidget *tabs);
    void refreshProjectList();
    void browseExternalFiles();

    QVector<QgisAuxiliaryLayerHelper::AuxiliaryCandidate> m_candidates;
    QTabWidget *m_tabs = nullptr;
    QListWidget *m_recommendedList = nullptr;
    QLabel *m_recommendedEmpty = nullptr;
    QLineEdit *m_filterEdit = nullptr;
    QComboBox *m_categoryCombo = nullptr;
    QListWidget *m_projectList = nullptr;
    QLineEdit *m_externalPathsEdit = nullptr;
    QLineEdit *m_externalTitleEdit = nullptr;
    QComboBox *m_xyzPresetCombo = nullptr;
    QLineEdit *m_xyzTitleEdit = nullptr;
    QLineEdit *m_xyzUrlEdit = nullptr;
    QSpinBox *m_xyzMaxZoomSpin = nullptr;
    QCheckBox *m_lockCheck = nullptr;
};
