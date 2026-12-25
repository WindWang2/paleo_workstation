// 层：视图
#include "ui/seismicsection/seismicsectionobjectdialogs.h"
#include "ui/notifications/paleonotify.h"
#include "ui/paleotheme.h"
#include <utility>
#include <vector>

#include <QCheckBox>
#include <QColor>
#include <QColorDialog>
#include <QtNumeric>
#include <cmath>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSpinBox>
#include <QVBoxLayout>

namespace paleo::seismicobj {

namespace {

void applyColorSwatch(QPushButton *btn, const QString &hex) {
  if (!btn) return;
  const QColor c(hex);
  const QColor validColor = c.isValid() ? c : PaleoTheme::tokens().primary;
  QPalette pal = btn->palette();
  pal.setColor(QPalette::Button, validColor);
  pal.setColor(QPalette::ButtonText,
               validColor.lightness() < 128 ? PaleoTheme::tokens().onPrimary
                                            : PaleoTheme::tokens().text);
  btn->setPalette(pal);
  btn->setAutoFillBackground(true);
  btn->setText(validColor.name().toUpper());
}

struct PlanarVertexParse {
  QVector<QPair<double, double>> points;
  QStringList badLines;
};

PlanarVertexParse parsePlanarVertices(const QString &text) {
  PlanarVertexParse out;
  const QStringList lines = text.split(QLatin1Char('\n'));
  for (int i = 0; i < lines.size(); ++i) {
    const QString trimmed = lines.at(i).trimmed();
    if (trimmed.isEmpty()) continue;
    const QStringList parts =
        trimmed.split(QRegularExpression(QStringLiteral("[,\\s;]+")), Qt::SkipEmptyParts);
    bool okX = false;
    bool okY = false;
    double x = 0.0;
    double y = 0.0;
    if (parts.size() >= 2) {
      x = parts.at(0).toDouble(&okX);
      y = parts.at(1).toDouble(&okY);
    }
    if (okX && okY)
      out.points.append({x, y});
    else
      out.badLines << QString::number(i + 1);
  }
  return out;
}

} // namespace

SectionStratumEditDialog::SectionStratumEditDialog(const SectionStratumAttribute &initial,
                                                   QWidget *parent)
    : QDialog(parent), m_seed(initial) {
  setWindowTitle(initial.id.isEmpty() ? tr("新增剖面地层属性") : tr("编辑剖面地层属性"));
  const auto &tok = PaleoTheme::tokens();
  m_colorHex = initial.colorHex.trimmed();
  if (m_colorHex.isEmpty()) m_colorHex = tok.success.name();

  auto *root = new QVBoxLayout(this);
  root->setContentsMargins(tok.spacingMd, tok.spacingMd, tok.spacingMd, tok.spacingMd);
  root->setSpacing(tok.spacingSm);

  auto *form = new QFormLayout();
  form->setSpacing(tok.spacingXs);

  m_editName = new QLineEdit(initial.name, this);
  m_editName->setPlaceholderText(tr("例如：K1s1 砂砾岩段"));
  m_editHorizonId = new QLineEdit(initial.horizonId, this);
  m_editTopHorizon = new QLineEdit(initial.topHorizonName, this);
  m_editBottomHorizon = new QLineEdit(initial.bottomHorizonName, this);
  m_editLithology = new QLineEdit(initial.lithology, this);
  m_editFacies = new QLineEdit(initial.facies, this);

  m_spinAvgTwt = new QDoubleSpinBox(this);
  m_spinAvgTwt->setRange(-1000.0, 20000.0);
  m_spinAvgTwt->setDecimals(2);
  m_spinAvgTwt->setSuffix(QStringLiteral(" ms"));
  m_spinAvgTwt->setValue(initial.avgTwtMs);

  m_spinThicknessMs = new QDoubleSpinBox(this);
  m_spinThicknessMs->setRange(0.0, 20000.0);
  m_spinThicknessMs->setDecimals(2);
  m_spinThicknessMs->setSuffix(QStringLiteral(" ms"));
  m_spinThicknessMs->setValue(initial.thicknessMs);

  m_spinThicknessM = new QDoubleSpinBox(this);
  m_spinThicknessM->setRange(0.0, 50000.0);
  m_spinThicknessM->setDecimals(2);
  m_spinThicknessM->setSuffix(QStringLiteral(" m"));
  m_spinThicknessM->setValue(initial.thicknessM);

  m_btnColor = new QPushButton(this);
  updateColorPreview();
  connect(m_btnColor, &QPushButton::clicked, this, [this] {
    const QColor picked = QColorDialog::getColor(QColor(m_colorHex), this, tr("选择地层颜色"));
    if (picked.isValid()) {
      m_colorHex = picked.name();
      updateColorPreview();
    }
  });

  m_editProperties = new QPlainTextEdit(this);
  m_editProperties->setPlaceholderText(tr("扩展属性，每行 key=value，例如：\nporosity=0.14\nnet_gross=0.62"));
  QStringList propLines;
  for (auto it = initial.properties.cbegin(); it != initial.properties.cend(); ++it)
    propLines << QStringLiteral("%1=%2").arg(it.key(), it.value().toString());
  m_editProperties->setPlainText(propLines.join(QLatin1Char('\n')));

  form->addRow(tr("地层名称*"), m_editName);
  form->addRow(tr("层位 ID"), m_editHorizonId);
  form->addRow(tr("顶界面"), m_editTopHorizon);
  form->addRow(tr("底界面"), m_editBottomHorizon);
  form->addRow(tr("岩性"), m_editLithology);
  form->addRow(tr("沉积相"), m_editFacies);
  form->addRow(tr("平均 TWT"), m_spinAvgTwt);
  form->addRow(tr("时间厚度"), m_spinThicknessMs);
  form->addRow(tr("地层厚度"), m_spinThicknessM);
  form->addRow(tr("显示颜色"), m_btnColor);
  form->addRow(tr("扩展属性"), m_editProperties);
  root->addLayout(form);

  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
  connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  root->addWidget(buttons);
}

void SectionStratumEditDialog::updateColorPreview() {
  applyColorSwatch(m_btnColor, m_colorHex);
}

SectionStratumAttribute SectionStratumEditDialog::result() const {
  SectionStratumAttribute out = m_seed;
  out.name = m_editName->text().trimmed();
  out.horizonId = m_editHorizonId->text().trimmed();
  out.topHorizonName = m_editTopHorizon->text().trimmed();
  out.bottomHorizonName = m_editBottomHorizon->text().trimmed();
  out.lithology = m_editLithology->text().trimmed();
  out.facies = m_editFacies->text().trimmed();
  out.avgTwtMs = m_spinAvgTwt->value();
  out.thicknessMs = m_spinThicknessMs->value();
  out.thicknessM = m_spinThicknessM->value();
  out.colorHex = m_colorHex;
  out.properties.clear();
  const QStringList lines = m_editProperties->toPlainText().split(QLatin1Char('\n'), Qt::SkipEmptyParts);
  for (const QString &line : lines) {
    const int eq = line.indexOf(QLatin1Char('='));
    if (eq > 0) {
      const QString key = line.left(eq).trimmed();
      const QString val = line.mid(eq + 1).trimmed();
      if (!key.isEmpty()) out.properties.insert(key, val);
    }
  }
  return out;
}

namespace {
SectionPointMarkerEditDialog::FrameworkUnitChoiceProvider g_unitChoiceProvider;
} // namespace

void SectionPointMarkerEditDialog::setFrameworkUnitChoiceProvider(FrameworkUnitChoiceProvider provider) {
  g_unitChoiceProvider = std::move(provider);
}

SectionPointMarkerEditDialog::SectionPointMarkerEditDialog(const SectionPointMarker &initial,
                                                           const QStringList &stratumChoices,
                                                           QWidget *parent)
    : QDialog(parent), m_seed(initial) {
  setWindowTitle(initial.id.isEmpty() ? tr("新增特殊点位标注") : tr("编辑特殊点位标注"));
  const auto &tok = PaleoTheme::tokens();
  m_colorHex = initial.colorHex.trimmed();
  if (m_colorHex.isEmpty()) m_colorHex = tok.error.name();

  auto *root = new QVBoxLayout(this);
  root->setContentsMargins(tok.spacingMd, tok.spacingMd, tok.spacingMd, tok.spacingMd);
  root->setSpacing(tok.spacingSm);

  auto *form = new QFormLayout();
  form->setSpacing(tok.spacingXs);

  m_editName = new QLineEdit(initial.name, this);
  m_editName->setPlaceholderText(tr("例如：F1 断层断点 / 亮点 A"));

  m_cboCategory = new QComboBox(this);
  m_cboCategory->setEditable(true);
  m_cboCategory->addItems({tr("断层点"), tr("亮点"), tr("构造高点"), tr("井震标定点"), tr("异常点"), tr("自定义")});
  if (!initial.category.isEmpty()) m_cboCategory->setCurrentText(initial.category);

  m_spinTraceFrac = new QDoubleSpinBox(this);
  m_spinTraceFrac->setRange(0.0, 1.0);
  m_spinTraceFrac->setDecimals(4);
  m_spinTraceFrac->setSingleStep(0.02);
  m_spinTraceFrac->setValue(initial.traceFrac);

  m_spinTwtMs = new QDoubleSpinBox(this);
  m_spinTwtMs->setRange(-1000.0, 20000.0);
  m_spinTwtMs->setDecimals(2);
  m_spinTwtMs->setSuffix(QStringLiteral(" ms"));
  m_spinTwtMs->setValue(initial.twtMs);

  m_depthUnknown = !std::isfinite(initial.depthM);
  m_mapXUnknown = !std::isfinite(initial.mapX);
  m_mapYUnknown = !std::isfinite(initial.mapY);

  m_spinDepthM = new QDoubleSpinBox(this);
  m_spinDepthM->setRange(-5000.0, 50000.0);
  m_spinDepthM->setDecimals(2);
  m_spinDepthM->setSuffix(QStringLiteral(" m"));
  m_spinDepthM->setSpecialValueText(tr("未知"));
  m_spinDepthM->blockSignals(true);
  m_spinDepthM->setValue(m_depthUnknown ? m_spinDepthM->minimum() : initial.depthM);
  m_spinDepthM->blockSignals(false);
  connect(m_spinDepthM, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) {
    m_depthUnknown = false;
  });

  m_spinMapX = new QDoubleSpinBox(this);
  m_spinMapX->setRange(-1e12, 1e12);
  m_spinMapX->setDecimals(2);
  m_spinMapX->setSpecialValueText(tr("未知"));
  m_spinMapX->blockSignals(true);
  m_spinMapX->setValue(m_mapXUnknown ? m_spinMapX->minimum() : initial.mapX);
  m_spinMapX->blockSignals(false);
  connect(m_spinMapX, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) {
    m_mapXUnknown = false;
  });

  m_spinMapY = new QDoubleSpinBox(this);
  m_spinMapY->setRange(-1e12, 1e12);
  m_spinMapY->setDecimals(2);
  m_spinMapY->setSpecialValueText(tr("未知"));
  m_spinMapY->blockSignals(true);
  m_spinMapY->setValue(m_mapYUnknown ? m_spinMapY->minimum() : initial.mapY);
  m_spinMapY->blockSignals(false);
  connect(m_spinMapY, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) {
    m_mapYUnknown = false;
  });

  m_cboStratum = new QComboBox(this);
  m_cboStratum->setEditable(true);
  m_cboStratum->addItem(QString());
  m_cboStratum->addItems(stratumChoices);
  m_cboStratum->setCurrentText(initial.stratumName);

  m_editNote = new QPlainTextEdit(this);
  m_editNote->setPlainText(initial.note);

  m_chkVisible = new QCheckBox(tr("在剖面与平面图同步显示该点位"), this);
  m_chkVisible->setChecked(initial.visible);

  m_btnColor = new QPushButton(this);
  updateColorPreview();
  connect(m_btnColor, &QPushButton::clicked, this, [this] {
    const QColor picked = QColorDialog::getColor(QColor(m_colorHex), this, tr("选择标注颜色"));
    if (picked.isValid()) {
      m_colorHex = picked.name();
      updateColorPreview();
    }
  });

  form->addRow(tr("点位名称*"), m_editName);
  form->addRow(tr("点位类别"), m_cboCategory);
  form->addRow(tr("剖面位置比例 (0-1)"), m_spinTraceFrac);
  form->addRow(tr("双程走时 TWT"), m_spinTwtMs);
  form->addRow(tr("估算深度"), m_spinDepthM);
  form->addRow(tr("平面坐标 X"), m_spinMapX);
  form->addRow(tr("平面坐标 Y"), m_spinMapY);
  form->addRow(tr("所属地层"), m_cboStratum);

  m_lblStratStatus = new QLabel(this);
  // 手动指定格架单元：下拉列出格架叶子单元（显示 unitPath）。
  m_cboStratUnit = new QComboBox(this);
  m_cboStratUnit->setObjectName(QStringLiteral("spmStratUnitCombo"));
  m_cboStratUnit->addItem(tr("（不指定）"), QString());
  {
    if (g_unitChoiceProvider) {
      const auto choices = g_unitChoiceProvider();
      for (const auto &c : choices)
        m_cboStratUnit->addItem(c.second.isEmpty() ? c.first : c.second, c.first);
    }
    if (!initial.strat.unitId.isEmpty()) {
      int idx = m_cboStratUnit->findData(initial.strat.unitId);
      if (idx < 0) {
        m_cboStratUnit->addItem(initial.strat.unitId, initial.strat.unitId);
        idx = m_cboStratUnit->count() - 1;
      }
      m_cboStratUnit->setCurrentIndex(idx);
    }
  }
  m_editStratTop = new QLineEdit(initial.strat.topHorizonName, this);
  m_editStratBottom = new QLineEdit(initial.strat.bottomHorizonName, this);
  m_spinStratRel = new QDoubleSpinBox(this);
  m_spinStratRel->setRange(0.0, 1.0);
  m_spinStratRel->setDecimals(3);
  m_spinStratRel->setSingleStep(0.05);
  if (std::isfinite(initial.strat.relativePosition))
    m_spinStratRel->setValue(initial.strat.relativePosition);
  else
    m_spinStratRel->setValue(0.0);
  {
    QString status = tr("未绑定");
    if (initial.strat.mode == StratBindingMode::Auto)
      status = initial.strat.stale ? tr("自动 · 待复核") : tr("自动");
    else if (initial.strat.mode == StratBindingMode::Manual)
      status = initial.strat.stale ? tr("手动 · 待复核") : tr("手动");
    m_lblStratStatus->setText(status);
  }
  form->addRow(tr("格架绑定状态"), m_lblStratStatus);
  form->addRow(tr("格架单元"), m_cboStratUnit);
  form->addRow(tr("上界面"), m_editStratTop);
  form->addRow(tr("下界面"), m_editStratBottom);
  form->addRow(tr("相对位置 (0顶-1底)"), m_spinStratRel);

  form->addRow(tr("标注颜色"), m_btnColor);
  form->addRow(tr("地质备注"), m_editNote);
  form->addRow(QString(), m_chkVisible);
  root->addLayout(form);

  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
  connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  root->addWidget(buttons);
}

void SectionPointMarkerEditDialog::addFrameworkUnitChoice(const QString &unitId, const QString &unitPath) {
  if (!m_cboStratUnit || unitId.isEmpty() || m_cboStratUnit->findData(unitId) >= 0) return;
  m_cboStratUnit->addItem(unitPath.isEmpty() ? unitId : unitPath, unitId);
}

void SectionPointMarkerEditDialog::updateColorPreview() {
  applyColorSwatch(m_btnColor, m_colorHex);
}

SectionPointMarker SectionPointMarkerEditDialog::result() const {
  SectionPointMarker out = m_seed;
  out.name = m_editName->text().trimmed();
  out.category = m_cboCategory->currentText().trimmed();
  out.traceFrac = m_spinTraceFrac->value();
  out.twtMs = m_spinTwtMs->value();
  // 未知值保持 NaN，避免 spinbox 展示用的占位值污染数据。
  if (m_depthUnknown) {
    out.depthM = qQNaN();
  } else {
    out.depthM = m_spinDepthM->value();
    out.depthSource = DepthSource::Manual;
  }
  out.mapX = m_mapXUnknown ? qQNaN() : m_spinMapX->value();
  out.mapY = m_mapYUnknown ? qQNaN() : m_spinMapY->value();
  // 用户只改了剖面位置时，清空平面坐标，交给控制器按 Section 域重算。
  if (!qFuzzyCompare(out.traceFrac, m_seed.traceFrac)) {
    const bool mapEdited = !m_mapXUnknown && !m_mapYUnknown &&
                           (out.mapX != m_seed.mapX || out.mapY != m_seed.mapY);
    if (!mapEdited) {
      out.mapX = qQNaN();
      out.mapY = qQNaN();
    }
  }
  out.stratumName = m_cboStratum->currentText().trimmed();
  out.note = m_editNote->toPlainText().trimmed();
  out.visible = m_chkVisible->isChecked();
  out.colorHex = m_colorHex;
  {
    const QString unitId = m_cboStratUnit->currentData().toString().trimmed();
    const QString top = m_editStratTop->text().trimmed();
    const QString bottom = m_editStratBottom->text().trimmed();
    // touched 必须比较控件值与 seed 是否真的变化：Auto 绑定本就填了
    // top/bottom/unitId，仅改名称/备注不得静默降级成 Manual 并清 stale。
    const double relNow = m_spinStratRel->value();
    const bool relChanged = std::isfinite(m_seed.strat.relativePosition)
                                ? !qFuzzyCompare(relNow, m_seed.strat.relativePosition)
                                : relNow > 0.0;
    const bool touched = unitId != m_seed.strat.unitId ||
                         top != m_seed.strat.topHorizonName ||
                         bottom != m_seed.strat.bottomHorizonName || relChanged;
    if (touched) {
      out.strat = m_seed.strat;
      out.strat.mode = StratBindingMode::Manual;
      out.strat.stale = false;
      out.strat.unitId = unitId;
      out.strat.unitPath = unitId.isEmpty() ? QString() : m_cboStratUnit->currentText();
      out.strat.topHorizonName = top;
      out.strat.bottomHorizonName = bottom;
      out.strat.relativePosition = m_spinStratRel->value();
      if (!unitId.isEmpty() && out.stratumName.isEmpty()) out.stratumName = unitId;
    }
  }
  return out;
}

SectionPlanarEditDialog::SectionPlanarEditDialog(const SeismicSectionObject &initial,
                                                 QWidget *parent)
    : QDialog(parent), m_seed(initial) {
  setWindowTitle(initial.id.isEmpty() ? tr("新建地震剖面对象") : tr("编辑地震剖面对象与平面测线"));
  const auto &tok = PaleoTheme::tokens();

  auto *root = new QVBoxLayout(this);
  root->setContentsMargins(tok.spacingMd, tok.spacingMd, tok.spacingMd, tok.spacingMd);
  root->setSpacing(tok.spacingSm);

  auto *form = new QFormLayout();
  form->setSpacing(tok.spacingXs);

  m_editName = new QLineEdit(initial.name, this);
  m_editName->setPlaceholderText(tr("例如：Inline 108 关键剖面"));
  m_editDescription = new QLineEdit(initial.description, this);

  m_cboKind = new QComboBox(this);
  m_cboKind->addItem(tr("Inline 测线"), static_cast<int>(SectionKind::Inline));
  m_cboKind->addItem(tr("Crossline 测线"), static_cast<int>(SectionKind::Crossline));
  m_cboKind->addItem(tr("任意线 / 折线剖面"), static_cast<int>(SectionKind::ArbitraryLine));
  m_cboKind->addItem(tr("连井地震剖面"), static_cast<int>(SectionKind::WellLine));
  m_cboKind->addItem(tr("时间切片"), static_cast<int>(SectionKind::TimeSlice));
  const int kindIdx = m_cboKind->findData(static_cast<int>(initial.profile.kind));
  if (kindIdx >= 0) m_cboKind->setCurrentIndex(kindIdx);

  m_spinLineIndex = new QSpinBox(this);
  m_spinLineIndex->setRange(-1, 10000000);
  m_spinLineIndex->setValue(initial.profile.lineIndex);

  m_editSourceVolume = new QLineEdit(initial.profile.sourceVolumePath, this);
  m_editCrs = new QLineEdit(initial.planar.crs, this);
  m_editCrs->setPlaceholderText(tr("留空默认工程局部坐标系，或填 EPSG:xxxx"));
  m_editWells = new QLineEdit(initial.profile.wellIds.join(QStringLiteral(", ")), this);
  m_editWells->setPlaceholderText(tr("逗号分隔的关联井名/ID"));

  m_editVertices = new QPlainTextEdit(this);
  m_editVertices->setPlaceholderText(tr("平面测线顶点列表，每行 X, Y（至少 2 个点），例如：\n500.0, 1200.0\n2500.0, 1800.0"));
  QStringList ptLines;
  for (const auto &pt : initial.planar.polyline) {
    ptLines << QStringLiteral("%1, %2").arg(QString::number(pt.first, 'f', 3),
                                            QString::number(pt.second, 'f', 3));
  }
  m_editVertices->setPlainText(ptLines.join(QLatin1Char('\n')));

  form->addRow(tr("剖面名称*"), m_editName);
  form->addRow(tr("说明备注"), m_editDescription);
  form->addRow(tr("剖面类型"), m_cboKind);
  form->addRow(tr("线号 / 切片序号"), m_spinLineIndex);
  form->addRow(tr("源地震体路径"), m_editSourceVolume);
  form->addRow(tr("平面坐标系"), m_editCrs);
  form->addRow(tr("关联井位"), m_editWells);
  form->addRow(tr("平面测线坐标点"), m_editVertices);
  root->addLayout(form);

  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
  connect(buttons, &QDialogButtonBox::accepted, this, [this] {
    const QStringList bad = parsePlanarVertices(m_editVertices->toPlainText()).badLines;
    if (!bad.isEmpty()) {
      PaleoNotify::warning(this, tr("平面测线坐标"),
                           tr("以下行无法解析为 X, Y，请改正后再确定：%1")
                               .arg(bad.join(QStringLiteral(", "))));
      return;
    }
    accept();
  });
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  root->addWidget(buttons);
}

SeismicSectionObject SectionPlanarEditDialog::result() const {
  SeismicSectionObject out = m_seed;
  out.name = m_editName->text().trimmed();
  out.description = m_editDescription->text().trimmed();
  out.profile.kind = static_cast<SectionKind>(m_cboKind->currentData().toInt());
  out.profile.lineIndex = m_spinLineIndex->value();
  out.profile.sourceVolumePath = m_editSourceVolume->text().trimmed();
  out.profile.wellIds.clear();
  const QStringList rawWells =
      m_editWells->text().split(QRegularExpression(QStringLiteral("[,;\\s]+")), Qt::SkipEmptyParts);
  for (const QString &w : rawWells) out.profile.wellIds.append(w.trimmed());

  out.planar.crs = m_editCrs->text().trimmed();
  out.planar.polyline = parsePlanarVertices(m_editVertices->toPlainText()).points;
  out.planar.recomputeMetrics();
  return out;
}

SectionQuickCreateDialog::SectionQuickCreateDialog(const SeismicSectionObject &seed,
                                                   QWidget *parent)
    : QDialog(parent), m_seed(seed) {
  setWindowTitle(tr("新建地震剖面"));
  setObjectName(QStringLiteral("sectionQuickCreateDialog"));
  const auto &tok = PaleoTheme::tokens();
  auto *root = new QVBoxLayout(this);
  root->setContentsMargins(tok.spacingMd, tok.spacingMd, tok.spacingMd, tok.spacingMd);
  root->setSpacing(tok.spacingSm);

  auto *form = new QFormLayout();
  form->setSpacing(tok.spacingXs);

  m_editName = new QLineEdit(seed.name, this);
  m_editName->setObjectName(QStringLiteral("quickSectionNameEdit"));
  m_editName->setPlaceholderText(tr("例如：HZ19 井震联测"));
  m_editName->selectAll();
  form->addRow(tr("剖面名称"), m_editName);

  m_editLineCode = new QLineEdit(seed.lineCode, this);
  m_editLineCode->setObjectName(QStringLiteral("quickSectionLineCodeEdit"));
  m_editLineCode->setPlaceholderText(QStringLiteral("A-A'"));
  form->addRow(tr("测线代号"), m_editLineCode);
  root->addLayout(form);

  const double km = seed.planar.totalLengthM / 1000.0;
  const QString summaryText =
      tr("长度 %1 km · 方位 %2° · 顶点 %3 个 · 吸附井 %4 口")
          .arg(QString::number(km, 'f', 2))
          .arg(QString::number(seed.planar.azimuthDeg, 'f', 0))
          .arg(seed.planar.polyline.size())
          .arg(seed.profile.wellIds.size());
  auto *summary = new QLabel(summaryText, this);
  PaleoTheme::styleMutedCaption(summary);
  root->addWidget(summary);

  m_chkSplitView = new QCheckBox(tr("创建后以「左地图 + 右剖面」分屏打开"), this);
  m_chkSplitView->setObjectName(QStringLiteral("quickSectionSplitCheck"));
  m_chkSplitView->setChecked(true);
  root->addWidget(m_chkSplitView);

  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
  if (auto *ok = buttons->button(QDialogButtonBox::Ok)) {
    ok->setText(tr("创建剖面"));
    ok->setDefault(true);
  }
  connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  root->addWidget(buttons);

  setMinimumWidth(tok.spacingLg * 15);
  m_editName->setFocus();
}

SeismicSectionObject SectionQuickCreateDialog::result() const {
  SeismicSectionObject out = m_seed;
  const QString nm = m_editName->text().trimmed();
  if (!nm.isEmpty()) out.name = nm;
  const QString code = m_editLineCode->text().trimmed();
  if (!code.isEmpty()) {
    out.lineCode = code;
    const int dash = code.indexOf(QLatin1Char('-'));
    if (dash > 0 && dash + 1 < code.size()) {
      out.planar.startLabel = code.left(dash).trimmed();
      out.planar.endLabel = code.mid(dash + 1).trimmed();
    }
  }
  return out;
}

bool SectionQuickCreateDialog::openInSplitView() const {
  return m_chkSplitView && m_chkSplitView->isChecked();
}

} // namespace paleo::seismicobj
