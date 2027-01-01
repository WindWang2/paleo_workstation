// 层：视图
#pragma once
#include <functional>
#include <utility>
#include <vector>
#include "domain/paleoexport.h"

#include "domain/seismic/seismicsectionobject.h"

#include "ui/paleodialog.h"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;

namespace paleo::seismicobj {

// 地层属性编辑对话框
class PALEO_DOMAIN_UI_SEISMIC_EXPORT SectionStratumEditDialog : public PaleoDialog {
  Q_OBJECT
public:
  explicit SectionStratumEditDialog(const SectionStratumAttribute &initial = {},
                                    QWidget *parent = nullptr);
  SectionStratumAttribute result() const;

private:
  void updateColorPreview();

  SectionStratumAttribute m_seed;
  QLineEdit *m_editName = nullptr;
  QLineEdit *m_editHorizonId = nullptr;
  QLineEdit *m_editTopHorizon = nullptr;
  QLineEdit *m_editBottomHorizon = nullptr;
  QLineEdit *m_editLithology = nullptr;
  QLineEdit *m_editFacies = nullptr;
  QDoubleSpinBox *m_spinAvgTwt = nullptr;
  QDoubleSpinBox *m_spinThicknessMs = nullptr;
  QDoubleSpinBox *m_spinThicknessM = nullptr;
  QPushButton *m_btnColor = nullptr;
  QPlainTextEdit *m_editProperties = nullptr;
  QString m_colorHex;
};

// 特殊点位标注编辑对话框
class PALEO_DOMAIN_UI_SEISMIC_EXPORT SectionPointMarkerEditDialog : public PaleoDialog {
  Q_OBJECT
public:
  explicit SectionPointMarkerEditDialog(const SectionPointMarker &initial = {},
                                        const QStringList &stratumChoices = {},
                                        QWidget *parent = nullptr);
  SectionPointMarker result() const;
  // 追加可选的格架叶子单元（id, unitPath）；供无 FrameworkService 的场景与测试使用。
  void addFrameworkUnitChoice(const QString &unitId, const QString &unitPath);
  // 组装根注册：返回格架叶子单元 (id, unitPath) 列表，视图层不直接依赖格架服务。
  using FrameworkUnitChoiceProvider = std::function<std::vector<std::pair<QString, QString>>()>;
  static void setFrameworkUnitChoiceProvider(FrameworkUnitChoiceProvider provider);

private:
  void updateColorPreview();

  SectionPointMarker m_seed;
  QLineEdit *m_editName = nullptr;
  QComboBox *m_cboCategory = nullptr;
  QDoubleSpinBox *m_spinTraceFrac = nullptr;
  QDoubleSpinBox *m_spinTwtMs = nullptr;
  QDoubleSpinBox *m_spinDepthM = nullptr;
  QDoubleSpinBox *m_spinMapX = nullptr;
  QDoubleSpinBox *m_spinMapY = nullptr;
  QComboBox *m_cboStratum = nullptr;
  QPlainTextEdit *m_editNote = nullptr;
  QCheckBox *m_chkVisible = nullptr;
  QPushButton *m_btnColor = nullptr;
  QString m_colorHex;
  bool m_depthUnknown = false;
  bool m_mapXUnknown = false;
  bool m_mapYUnknown = false;
  QComboBox *m_cboStratUnit = nullptr;
  QLineEdit *m_editStratTop = nullptr;
  QLineEdit *m_editStratBottom = nullptr;
  QDoubleSpinBox *m_spinStratRel = nullptr;
  QLabel *m_lblStratStatus = nullptr;
};

// 剖面对象元信息与平面测线编辑对话框
class PALEO_DOMAIN_UI_SEISMIC_EXPORT SectionPlanarEditDialog : public PaleoDialog {
  Q_OBJECT
public:
  explicit SectionPlanarEditDialog(const SeismicSectionObject &initial = {},
                                   QWidget *parent = nullptr);
  SeismicSectionObject result() const;

private:
  SeismicSectionObject m_seed;
  QLineEdit *m_editName = nullptr;
  QLineEdit *m_editDescription = nullptr;
  QComboBox *m_cboKind = nullptr;
  QSpinBox *m_spinLineIndex = nullptr;
  QLineEdit *m_editSourceVolume = nullptr;
  QLineEdit *m_editCrs = nullptr;
  QLineEdit *m_editWells = nullptr;
  QPlainTextEdit *m_editVertices = nullptr;
};

// 平面画线完成后的一步快速新建确认框
class PALEO_DOMAIN_UI_SEISMIC_EXPORT SectionQuickCreateDialog : public PaleoDialog {
  Q_OBJECT
public:
  explicit SectionQuickCreateDialog(const SeismicSectionObject &seed,
                                    QWidget *parent = nullptr);
  SeismicSectionObject result() const;
  bool openInSplitView() const;

private:
  SeismicSectionObject m_seed;
  QLineEdit *m_editName = nullptr;
  QLineEdit *m_editLineCode = nullptr;
  QCheckBox *m_chkSplitView = nullptr;
};

} // namespace paleo::seismicobj
