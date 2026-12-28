// 层：视图
#pragma once
#include "domain/paleoexport.h"
#include "../../services/lasdoctypes.h"
#include <QVariantList>
#include <QWidget>
class QComboBox;
class QTableWidget;
class QLabel;
class QPushButton;
namespace WellComposite {
class WellCompositeCanvas;
}
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT WellPredictionPanel : public QWidget {
  Q_OBJECT
public:
  explicit WellPredictionPanel(QWidget *parent = nullptr);
  void setResult(const QString &id, const QVariantList &wells,
                 const QVariantList &schema, bool mock = false);
  void setLog(const LasDoc &log);
  QString layerId() const { return m_layer; }
  void clear();
  void setUndoAvailable(bool available);
  // #1094：只读工程禁用修订、保存、撤销与一览表改相。
  void setProjectReadOnly(bool readOnly);

protected:
  void showEvent(QShowEvent *event) override;
signals:
  void logRequested(const QString &versionId);
  void graphRequested(const QString &layerId);
  void reviseRequested(const QString &wellId, int interval, int code);
  void saveRequested();
  void undoRequested();
  void featureSelected(qint64 featureId);

private:
  void refreshWell();
  void rebuildTracks();
  void rebuildList();
  void syncEditEnabled();
  QString m_layer;
  bool m_projectReadOnly = false;
  bool m_undoAvailable = false;
  bool m_applyReady = false;
  bool m_mock = false;
  QVariantList m_wells, m_schema;
  LasDoc m_log;
  QComboBox *m_well, *m_facies;
  QTableWidget *m_intervals;
  // facies-ux 4：全部井一览，逐行下拉直接改相（改动自动保存到修订副本）。
  QTableWidget *m_list;
  QLabel *m_status;
  QPushButton *m_apply, *m_save, *m_undo;
  WellComposite::WellCompositeCanvas *m_canvas;
};
