// 层：视图
#pragma once

#include "../domain/paleoexport.h"
#include "../workflow/sourcesinkworkflow.h"

#include <QDialog>
#include <QSet>
#include <QString>
#include <QVector>

class QCheckBox;
class QComboBox;
class QDialogButtonBox;
class QDoubleSpinBox;
class QLineEdit;
class QPushButton;
class QTreeWidget;

namespace SourceSink
{

// 批量从工程地震剖面标注点引入源点的选择对话框（纯视图，无 Qgs* 依赖）。
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT SourceSinkMarkerImportDialog : public QDialog
{
  Q_OBJECT
  public:
    explicit SourceSinkMarkerImportDialog( const QVector<SeismicMarkerSeed> &candidates,
                                           const QSet<QString> &alreadyLinkedKeys,
                                           const QString &activeUnitId = QString(),
                                           QWidget *parent = nullptr );

    QVector<SeismicMarkerSeed> selectedSeeds() const;
    double defaultAzimuthDeg() const;
    void setAllVisibleChecked( bool checked );
    int visibleRowCount() const;

    static QString originKey( const QString &sectionId, const QString &markerId );

  private:
    void populateSections();
    void populateRows();
    void applyFilters();
    void updateButtonState();

    QVector<SeismicMarkerSeed> m_candidates;
    QSet<QString> m_alreadyLinkedKeys;
    QString m_activeUnitId;

    QComboBox *m_sectionCombo = nullptr;
    QLineEdit *m_filterEdit = nullptr;
    QCheckBox *m_hideLinkedCheck = nullptr;
    QTreeWidget *m_tree = nullptr;
    QDoubleSpinBox *m_azimuthSpin = nullptr;
    QPushButton *m_selectAllBtn = nullptr;
    QPushButton *m_clearAllBtn = nullptr;
    QDialogButtonBox *m_buttons = nullptr;
};

} // namespace SourceSink
