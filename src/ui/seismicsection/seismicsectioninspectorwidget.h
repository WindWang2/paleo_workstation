// 层：视图
#pragma once

#include "domain/paleoexport.h"

#include <QPointer>
#include <QString>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;

namespace paleo::seismicobj {
class SeismicSectionObjectController;
}

namespace seismic {

// 嵌入右侧统一「检查器」的地震剖面对象属性与就地编辑面板：
// 1. 剖面元信息（编号/名称/端标/平面显隐 + 定位/投影 3D/从层位刷新）
// 2. 地层属性表（新增/删除）
// 3. 当前选中的点位标注或区间标注就地编辑
class PALEO_DOMAIN_UI_SEISMIC_EXPORT SeismicSectionInspectorWidget final : public QWidget {
  Q_OBJECT
public:
  explicit SeismicSectionInspectorWidget(
      paleo::seismicobj::SeismicSectionObjectController *controller,
      QWidget *parent = nullptr);
  ~SeismicSectionInspectorWidget() override = default;

  void setSectionId(const QString &sectionId);
  QString effectiveSectionId() const;
  void setReadOnly(bool readOnly);
  void refresh();

signals:
  void focusSectionOnMapRequested(const QString &sectionId);
  void projectTo3DRequested(const QString &sectionId);
  void refreshStrataFromHorizonsRequested(const QString &sectionId);
  void publishGisLayerRequested();
  void exportGeoJsonCsvRequested(const QString &sectionId);
  void exportPresentationRequested(const QString &sectionId);
  void markAsEvidenceRequested(const QString &sectionId, const QString &markerId);

private:
  void buildMetaSection(QWidget *parent);
  void buildStrataSection(QWidget *parent);
  void buildSelectionSection(QWidget *parent);
  void refreshMeta(const QString &secId);
  void refreshStrata(const QString &secId);
  void refreshSelectionEditor(const QString &secId);
  void applyMetaEdits();
  void onAddStratum();
  void onRemoveStratum();
  void applyMarkerEdits();
  void applyZoneEdits();
  void deleteSelectedAnnotation();
  void updateWriteState();

  QPointer<paleo::seismicobj::SeismicSectionObjectController> m_controller;
  QString m_explicitSectionId;
  bool m_readOnly = false;
  bool m_syncing = false;

  // Meta fields
  QLineEdit *m_editLineCode = nullptr;
  QLineEdit *m_editName = nullptr;
  QLineEdit *m_editStartLabel = nullptr;
  QLineEdit *m_editEndLabel = nullptr;
  QCheckBox *m_chkVisibleOnMap = nullptr;
  QLabel *m_lblStats = nullptr;
  QPushButton *m_btnSaveMeta = nullptr;
  QPushButton *m_btnLocateMap = nullptr;
  QPushButton *m_btnProject3D = nullptr;
  QPushButton *m_btnRefreshHorizons = nullptr;
  QPushButton *m_btnPublishGis = nullptr;
  QPushButton *m_btnExportGeoJson = nullptr;
  QPushButton *m_btnExportPresentation = nullptr;

  // Strata table
  QTableWidget *m_strataTable = nullptr;
  QPushButton *m_btnAddStratum = nullptr;
  QPushButton *m_btnDelStratum = nullptr;

  // In-place marker/zone editor
  QLabel *m_lblEmptyAnnotation = nullptr;
  QWidget *m_markerBox = nullptr;
  QLineEdit *m_editMarkerName = nullptr;
  QComboBox *m_cboMarkerCategory = nullptr;
  QComboBox *m_cboMarkerShape = nullptr;
  QLineEdit *m_editMarkerNote = nullptr;
  QLabel *m_lblMarkerEvidence = nullptr;
  QLabel *m_lblMarkerStrat = nullptr;
  QPushButton *m_btnApplyMarker = nullptr;
  QPushButton *m_btnLocateMarker = nullptr;
  QPushButton *m_btnMarkEvidence = nullptr;
  QPushButton *m_btnDelMarker = nullptr;
  QString m_editingMarkerId;

  QWidget *m_zoneBox = nullptr;
  QLineEdit *m_editZoneName = nullptr;
  QComboBox *m_cboZoneCategory = nullptr;
  QLineEdit *m_editZoneNote = nullptr;
  QLabel *m_lblZoneRange = nullptr;
  QPushButton *m_btnApplyZone = nullptr;
  QPushButton *m_btnDelZone = nullptr;
  QString m_editingZoneId;
};

} // namespace seismic
