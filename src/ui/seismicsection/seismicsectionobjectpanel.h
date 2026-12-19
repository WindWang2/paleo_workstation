// 层：视图
#pragma once
#include "domain/paleoexport.h"

#include "domain/seismic/seismicsectionobject.h"

#include <QWidget>

class QAbstractItemView;
class QLabel;
class QPushButton;
class QTabWidget;
class QTableWidget;
class QToolButton;

namespace paleo::seismicobj {

class SeismicSectionObjectController;

// 地震剖面数据对象管理面板：对象列表、剖面与平面测线元信息、地层属性表、点位标注表及双向联动控制。
class PALEO_DOMAIN_UI_SEISMIC_EXPORT SeismicSectionObjectPanel : public QWidget {
  Q_OBJECT
public:
  explicit SeismicSectionObjectPanel(SeismicSectionObjectController *controller,
                                     QWidget *parent = nullptr);

  void refreshAll();
  void setPointPickModeActive(bool active);
  bool isPointPickModeActive() const;
  void setReadOnly(bool readOnly);
  void setMapSyncStatus(const QString &text);

  QString selectedSectionId() const;
  QString selectedMarkerId() const;
  int sectionRowCount() const;
  int stratumRowCount() const;
  int markerRowCount() const;

signals:
  void captureCurrentSectionRequested();
  void mapFocusSectionRequested(const QString &sectionId);
  void mapOverlayVisibleToggled(bool visible);
  void pointPickModeToggled(bool enabled);

private:
  void buildUi();
  void setupObjectToolbar(QLayout *parentLayout);
  void setupMetaTab();
  void setupStrataTab();
  void setupMarkersTab();
  void refreshSectionTable();
  void refreshDetailTabs();
  void refreshMetaSummary(const SeismicSectionObject *sec);
  void refreshStrataTable(const SeismicSectionObject *sec);
  void refreshMarkersTable(const SeismicSectionObject *sec);
  void updateWriteButtons();

  void onCreateSection();
  void onEditSection();
  void onDeleteSection();
  void onAddStratum();
  void onEditStratum();
  void onRemoveStratum();
  void onAddMarker();
  void onEditMarker();
  void onRemoveMarker();
  void onLocateMarker();

  SeismicSectionObjectController *m_ctl = nullptr;
  bool m_readOnly = false;
  bool m_syncing = false;

  QToolButton *m_btnCapture = nullptr;
  QToolButton *m_btnNew = nullptr;
  QToolButton *m_btnEdit = nullptr;
  QToolButton *m_btnOpenSection = nullptr;
  QToolButton *m_btnFocusMap = nullptr;
  QToolButton *m_btnOverlayToggle = nullptr;
  QToolButton *m_btnDelete = nullptr;

  QTableWidget *m_sectionTable = nullptr;
  QTabWidget *m_tabs = nullptr;

  // 元信息与平面几何页
  QTableWidget *m_metaTable = nullptr;
  QLabel *m_lblSyncStatus = nullptr;

  // 地层属性页
  QTableWidget *m_strataTable = nullptr;
  QToolButton *m_btnAddStratum = nullptr;
  QToolButton *m_btnEditStratum = nullptr;
  QToolButton *m_btnDelStratum = nullptr;

  // 点位标注页
  QTableWidget *m_markersTable = nullptr;
  QToolButton *m_btnPickPointMode = nullptr;
  QToolButton *m_btnAddMarker = nullptr;
  QToolButton *m_btnEditMarker = nullptr;
  QToolButton *m_btnLocateMarker = nullptr;
  QToolButton *m_btnDelMarker = nullptr;
};

} // namespace paleo::seismicobj
