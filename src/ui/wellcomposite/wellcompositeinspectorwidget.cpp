// 层：视图
#include "wellcompositeinspectorwidget.h"

#include "hiddentrackbar.h"
#include "services/workspace/viewdescriptor.h"
#include "trackops.h"
#include "trackregistry.h"
#include "ui/host/ipaleoview.h"
#include "ui/paleotheme.h"
#include "ui/workspacedockdocuments.h"
#include "ui/workspace/viewoutlinehost.h"
#include "ui/workspace/workspaceinspectorpanel.h"
#include "wellcompositecanvas.h"
#include "wellcompositepanel.h"
#include "wellcompositetrack.h"
#include "wellcompositeview.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QSpinBox>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace WellComposite
{
namespace
{
QString wcInspTr(const char *s)
{
  return QCoreApplication::translate("WellComposite::WellCompositeInspectorWidget", s);
}

QLabel *makeSectionLabel(const QString &text, QWidget *parent)
{
  auto *lbl = new QLabel(text, parent);
  PaleoTheme::styleSectionTitle(lbl);
  return lbl;
}
} // namespace

WellCompositeInspectorWidget::WellCompositeInspectorWidget(QWidget *parent)
  : QWidget(parent)
{
  setObjectName(QStringLiteral("wellCompositeInspectorExtension"));
  buildUi();
  wireSignals();
}

void WellCompositeInspectorWidget::buildUi()
{
  const auto &tok = PaleoTheme::tokens();
  auto *root = new QVBoxLayout(this);
  root->setContentsMargins(0, tok.spacingXs, 0, 0);
  root->setSpacing(tok.spacingSm);

  buildTemplateSection(root);
  buildTrackSection(root);
  buildPetroSection(root);
  root->addStretch(1);
}

void WellCompositeInspectorWidget::buildTemplateSection(QVBoxLayout *root)
{
  const auto &tok = PaleoTheme::tokens();
  root->addWidget(makeSectionLabel(tr("图件模板与图头"), this));

  auto *form = new QFormLayout();
  form->setContentsMargins(0, 0, 0, 0);
  form->setSpacing(tok.spacingXs);

  m_cboTemplate = new QComboBox(this);
  m_cboTemplate->setObjectName(QStringLiteral("cboWcTemplate"));
  for (const auto &tpl : TrackOps::vistaTemplateCatalog())
  {
    m_cboTemplate->addItem(tpl.title, tpl.id);
    m_cboTemplate->setItemData(m_cboTemplate->count() - 1, tpl.description, Qt::ToolTipRole);
  }
  form->addRow(tr("模板"), m_cboTemplate);

  m_chkHeader = new QCheckBox(tr("显示工程井头框"), this);
  m_chkHeader->setObjectName(QStringLiteral("chkWcWellHeader"));
  form->addRow(QString(), m_chkHeader);

  m_chkFeet = new QCheckBox(tr("英尺深度单位 (ft)"), this);
  m_chkFeet->setObjectName(QStringLiteral("chkWcDepthFeet"));
  form->addRow(QString(), m_chkFeet);

  m_btnAddTrack = new QToolButton(this);
  m_btnAddTrack->setObjectName(QStringLiteral("btnWcInspAddTrack"));
  m_btnAddTrack->setText(tr("＋ 新增图道"));
  m_btnAddTrack->setToolTip(tr("按分类添加新的 ResForm Vista 井道"));
  m_btnAddTrack->setPopupMode(QToolButton::InstantPopup);
  PaleoTheme::styleToolButton(m_btnAddTrack);
  auto *menu = new QMenu(m_btnAddTrack);
  const auto addGroup = [this, menu](const QString &title, const QStringList &ids) {
    QMenu *sub = menu->addMenu(title);
    const auto &reg = TrackRegistry::instance();
    for (const QString &id : ids)
    {
      if (!reg.contains(id))
        continue;
      QAction *a = sub->addAction(reg.displayName(id));
      connect(a, &QAction::triggered, this, [this, id] {
        if (m_panel)
          m_panel->addTrackByTypeId(id);
      });
    }
  };
  addGroup(tr("地层与深度道"), {QStringLiteral("elevation"), QStringLiteral("strat"),
                                QStringLiteral("formation"), QStringLiteral("sand_group"),
                                QStringLiteral("sequence"), QStringLiteral("litho"),
                                QStringLiteral("facies")});
  addGroup(tr("测井曲线道"), {QStringLiteral("curve"), QStringLiteral("gr"),
                              QStringLiteral("curve_res"), QStringLiteral("curve_por"),
                              QStringLiteral("discrete")});
  addGroup(tr("岩石物理与解释"), {QStringLiteral("curve_petro"), QStringLiteral("volumetric"),
                                  QStringLiteral("pay"), QStringLiteral("symbol"),
                                  QStringLiteral("text")});
  addGroup(tr("录井与测试道"), {QStringLiteral("gas"), QStringLiteral("core"),
                              QStringLiteral("stick"), QStringLiteral("welltest"),
                              QStringLiteral("image")});
  addGroup(tr("特殊成像道"), {QStringLiteral("fmi"), QStringLiteral("tadpole"),
                              QStringLiteral("vdl")});
  m_btnAddTrack->setMenu(menu);
  form->addRow(QString(), m_btnAddTrack);

  root->addLayout(form);
}

void WellCompositeInspectorWidget::buildTrackSection(QVBoxLayout *root)
{
  const auto &tok = PaleoTheme::tokens();
  root->addWidget(makeSectionLabel(tr("当前图道属性"), this));

  auto *form = new QFormLayout();
  form->setContentsMargins(0, 0, 0, 0);
  form->setSpacing(tok.spacingXs);

  m_cboTrack = new QComboBox(this);
  m_cboTrack->setObjectName(QStringLiteral("cboWcActiveTrack"));
  form->addRow(tr("图道"), m_cboTrack);

  auto *flagsRow = new QHBoxLayout();
  flagsRow->setContentsMargins(0, 0, 0, 0);
  flagsRow->setSpacing(tok.spacingSm);
  m_chkVisible = new QCheckBox(tr("显示"), this);
  m_chkPrint = new QCheckBox(tr("打印导出"), this);
  flagsRow->addWidget(m_chkVisible);
  flagsRow->addWidget(m_chkPrint);
  form->addRow(QString(), flagsRow);

  m_spinWidth = new QSpinBox(this);
  m_spinWidth->setRange(40, 360);
  m_spinWidth->setSuffix(QStringLiteral(" px"));
  form->addRow(tr("道宽"), m_spinWidth);
  root->addLayout(form);

  m_curveBox = new QWidget(this);
  auto *cForm = new QFormLayout(m_curveBox);
  cForm->setContentsMargins(0, 0, 0, 0);
  cForm->setSpacing(tok.spacingXs);

  m_cboFillMode = new QComboBox(m_curveBox);
  m_cboFillMode->setObjectName(QStringLiteral("cboWcFillMode"));
  m_cboFillMode->addItem(tr("无填充"), static_cast<int>(CurveFillMode::None));
  m_cboFillMode->addItem(tr("GR 砂泥岩基线"), static_cast<int>(CurveFillMode::GrSandShale));
  m_cboFillMode->addItem(tr("左基线填充"), static_cast<int>(CurveFillMode::LeftBaseline));
  m_cboFillMode->addItem(tr("右基线填充"), static_cast<int>(CurveFillMode::RightBaseline));
  m_cboFillMode->addItem(tr("井径扩径填充"), static_cast<int>(CurveFillMode::CaliBitWashout));
  m_cboFillMode->addItem(tr("密度-中子交会"), static_cast<int>(CurveFillMode::DenCnlCrossover));
  m_cboFillMode->addItem(tr("深浅电阻率侵入"), static_cast<int>(CurveFillMode::RtRxoInvasion));
  cForm->addRow(tr("充填"), m_cboFillMode);

  m_spinBaseline = new QDoubleSpinBox(m_curveBox);
  m_spinBaseline->setRange(-500.0, 5000.0);
  m_spinBaseline->setDecimals(1);
  cForm->addRow(tr("基线"), m_spinBaseline);

  m_chkWrap = new QCheckBox(tr("超界折返绘制"), m_curveBox);
  cForm->addRow(QString(), m_chkWrap);

  m_cboGrid = new QComboBox(m_curveBox);
  m_cboGrid->addItem(tr("无网格"), 0);
  m_cboGrid->addItem(tr("稀疏 (2 等分)"), 1);
  m_cboGrid->addItem(tr("标准 (4 等分)"), 2);
  m_cboGrid->addItem(tr("加密 (10 等分)"), 3);
  cForm->addRow(tr("网格"), m_cboGrid);

  root->addWidget(m_curveBox);

  m_btnDetailCfg = new QPushButton(tr("打开测井道详细配置…"), this);
  m_btnDetailCfg->setToolTip(tr("打开完整的曲线合并/解散/重排管理对话框"));
  root->addWidget(m_btnDetailCfg);
}

void WellCompositeInspectorWidget::buildPetroSection(QVBoxLayout *root)
{
  const auto &tok = PaleoTheme::tokens();
  root->addWidget(makeSectionLabel(tr("岩石物理体积参数 (Archie)"), this));

  auto *form = new QFormLayout();
  form->setContentsMargins(0, 0, 0, 0);
  form->setSpacing(tok.spacingXs);

  const auto makeSpin = [this](double lo, double hi, double step, int dec) {
    auto *s = new QDoubleSpinBox(this);
    s->setRange(lo, hi);
    s->setSingleStep(step);
    s->setDecimals(dec);
    return s;
  };
  m_spinGrMin = makeSpin(0.0, 150.0, 1.0, 1);
  m_spinGrMax = makeSpin(30.0, 300.0, 1.0, 1);
  m_spinRw = makeSpin(0.005, 5.0, 0.01, 3);
  m_spinM = makeSpin(1.0, 3.5, 0.05, 2);
  m_spinN = makeSpin(1.0, 3.5, 0.05, 2);

  form->addRow(tr("GR 砂基值"), m_spinGrMin);
  form->addRow(tr("GR 泥基值"), m_spinGrMax);
  form->addRow(tr("水电阻率 Rw"), m_spinRw);
  form->addRow(tr("胶结指数 m"), m_spinM);
  form->addRow(tr("饱和指数 n"), m_spinN);
  root->addLayout(form);
}

void WellCompositeInspectorWidget::wireSignals()
{
  connect(m_cboTemplate, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
    if (m_syncing || !m_panel || idx < 0)
      return;
    m_panel->applyChartTemplate(m_cboTemplate->itemData(idx).toString());
  });
  connect(m_chkHeader, &QCheckBox::toggled, this, [this](bool on) {
    if (!m_syncing && m_panel)
      m_panel->setWellHeaderVisible(on);
  });
  connect(m_chkFeet, &QCheckBox::toggled, this, [this](bool on) {
    if (!m_syncing && m_panel)
    {
      m_panel->setDepthUnitFeet(on);
      m_panel->refreshWellHeaderBanner();
    }
  });
  connect(m_cboTrack, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
    if (!m_syncing)
      syncTrackControls();
  });
  connect(m_chkVisible, &QCheckBox::toggled, this, [this](bool on) {
    if (m_syncing || !m_panel || !m_panel->canvas())
      return;
    const int idx = m_cboTrack->currentData().toInt();
    auto *cv = m_panel->canvas();
    if (idx < 0 || idx >= cv->trackCount())
      return;
    if (on)
      cv->restoreTrackVisibility(idx);
    else
    {
      cv->tracks().at(idx)->setVisible(false);
      cv->syncScrollBars();
      cv->updateAll();
      if (m_panel->hiddenBar())
        m_panel->hiddenBar()->setTracks(
            [&] {
              QList<TrackSpec> specs;
              for (const auto &t : cv->tracks())
                specs << TrackRegistry::instance().captureSpec(t);
              return specs;
            }());
      m_panel->refreshWellHeaderBanner();
      m_panel->notifyTracksLayoutChanged();
    }
  });
  connect(m_chkPrint, &QCheckBox::toggled, this, [this](bool on) {
    if (m_syncing || !m_panel || !m_panel->canvas())
      return;
    const int idx = m_cboTrack->currentData().toInt();
    if (idx >= 0 && idx < m_panel->canvas()->trackCount())
      m_panel->canvas()->tracks().at(idx)->setPrintIncluded(on);
  });
  connect(m_spinWidth, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int w) {
    if (m_syncing || !m_panel || !m_panel->canvas())
      return;
    const int idx = m_cboTrack->currentData().toInt();
    auto *cv = m_panel->canvas();
    if (idx >= 0 && idx < cv->trackCount())
    {
      cv->tracks().at(idx)->setWidth(static_cast<qreal>(w));
      cv->syncScrollBars();
      cv->updateAll();
    }
  });
  const auto applyCurveProps = [this] {
    if (m_syncing || !m_panel || !m_panel->canvas())
      return;
    const int idx = m_cboTrack->currentData().toInt();
    auto *cv = m_panel->canvas();
    if (idx < 0 || idx >= cv->trackCount())
      return;
    if (auto ct = std::dynamic_pointer_cast<CurveTrack>(cv->tracks().at(idx)))
    {
      ct->setFillMode(static_cast<CurveFillMode>(m_cboFillMode->currentData().toInt()));
      ct->setBaselineValue(static_cast<float>(m_spinBaseline->value()));
      ct->setWrapAround(m_chkWrap->isChecked());
      ct->setGridDensity(m_cboGrid->currentData().toInt());
      cv->updateAll();
    }
  };
  connect(m_cboFillMode, QOverload<int>::of(&QComboBox::currentIndexChanged), this, applyCurveProps);
  connect(m_spinBaseline, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, applyCurveProps);
  connect(m_chkWrap, &QCheckBox::toggled, this, applyCurveProps);
  connect(m_cboGrid, QOverload<int>::of(&QComboBox::currentIndexChanged), this, applyCurveProps);
  connect(m_btnDetailCfg, &QPushButton::clicked, this, [this] {
    if (m_panel)
      m_panel->triggerConfigCurves();
  });

  const auto petroChanged = [this] {
    if (!m_syncing)
      applyPetroParams();
  };
  for (auto *s : {m_spinGrMin, m_spinGrMax, m_spinRw, m_spinM, m_spinN})
    connect(s, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, petroChanged);
}

WellCompositePanel *WellCompositeInspectorWidget::targetPanel() const
{
  return m_panel.data();
}

void WellCompositeInspectorWidget::setTargetPanel(WellCompositePanel *panel)
{
  if (m_panel == panel)
  {
    syncFromPanel();
    return;
  }
  QObject::disconnect(m_layoutConn);
  QObject::disconnect(m_templateConn);
  QObject::disconnect(m_destroyConn);
  m_panel = panel;
  if (m_panel)
  {
    m_layoutConn = connect(m_panel, &WellCompositePanel::tracksLayoutChanged,
                           this, &WellCompositeInspectorWidget::syncFromPanel);
    m_templateConn = connect(m_panel, &WellCompositePanel::chartTemplateChanged,
                             this, &WellCompositeInspectorWidget::syncFromPanel);
    m_destroyConn = connect(m_panel, &QObject::destroyed, this, [this] {
      m_panel.clear();
      setEnabled(false);
    });
  }
  setEnabled(!m_panel.isNull());
  syncFromPanel();
}

void WellCompositeInspectorWidget::syncFromPanel()
{
  if (!m_panel)
  {
    setEnabled(false);
    return;
  }
  setEnabled(true);
  QScopedValueRollback<bool> guard(m_syncing, true);

  const int tplIdx = m_cboTemplate->findData(m_panel->currentChartTemplateId());
  if (tplIdx >= 0)
    m_cboTemplate->setCurrentIndex(tplIdx);
  m_chkHeader->setChecked(m_panel->isWellHeaderVisible());
  m_chkFeet->setChecked(m_panel->depthUnitFeet());

  const auto pp = m_panel->petroParams();
  m_spinGrMin->setValue(pp.grMin);
  m_spinGrMax->setValue(pp.grMax);
  m_spinRw->setValue(pp.rw);
  m_spinM->setValue(pp.m);
  m_spinN->setValue(pp.n);

  const int prevTrack = m_cboTrack->currentData().toInt();
  m_cboTrack->clear();
  if (auto *cv = m_panel->canvas())
  {
    const auto tracks = cv->tracks();
    for (int i = 0; i < tracks.size(); ++i)
    {
      const auto &t = tracks.at(i);
      if (!t)
        continue;
      m_cboTrack->addItem(QStringLiteral("%1. %2").arg(i + 1).arg(t->title()), i);
    }
    const int focus = cv->focusTrackIndex();
    const int target = (focus >= 0 && focus < tracks.size())
                           ? focus
                           : (prevTrack >= 0 && prevTrack < tracks.size() ? prevTrack : 0);
    const int comboIdx = m_cboTrack->findData(target);
    if (comboIdx >= 0)
      m_cboTrack->setCurrentIndex(comboIdx);
  }
  syncTrackControls();
}

void WellCompositeInspectorWidget::syncTrackControls()
{
  QScopedValueRollback<bool> guard(m_syncing, true);
  if (!m_panel || !m_panel->canvas())
  {
    m_curveBox->setVisible(false);
    return;
  }
  const int idx = m_cboTrack->currentData().toInt();
  const auto tracks = m_panel->canvas()->tracks();
  if (idx < 0 || idx >= tracks.size() || !tracks.at(idx))
  {
    m_curveBox->setVisible(false);
    return;
  }
  const auto &t = tracks.at(idx);
  m_chkVisible->setChecked(t->isVisible());
  m_chkPrint->setChecked(t->isPrintIncluded());
  m_spinWidth->setValue(qRound(t->width()));

  if (auto ct = std::dynamic_pointer_cast<CurveTrack>(t))
  {
    m_curveBox->setVisible(true);
    const int fIdx = m_cboFillMode->findData(static_cast<int>(ct->fillMode()));
    if (fIdx >= 0)
      m_cboFillMode->setCurrentIndex(fIdx);
    m_spinBaseline->setValue(ct->baselineValue());
    m_chkWrap->setChecked(ct->wrapAround());
    const int gIdx = m_cboGrid->findData(ct->gridDensity());
    if (gIdx >= 0)
      m_cboGrid->setCurrentIndex(gIdx);
  }
  else
  {
    m_curveBox->setVisible(false);
  }
}

void WellCompositeInspectorWidget::applyPetroParams()
{
  if (!m_panel)
    return;
  VistaPetrophys::PetroParams p = m_panel->petroParams();
  p.grMin = m_spinGrMin->value();
  p.grMax = qMax(p.grMin + 5.0, m_spinGrMax->value());
  p.rw = m_spinRw->value();
  p.m = m_spinM->value();
  p.n = m_spinN->value();
  m_panel->setPetroParams(p);
}

void wireWellCompositeLiveOutline(ViewOutlineHost *host, WorkspaceDockDocuments *docs, QObject *ctx)
{
  using namespace paleo::workspace;
  if (!host || host->property("paleo.wcOutlineWired").toBool())
    return;
  host->setProperty("paleo.wcOutlineWired", true);

  QPointer<WorkspaceDockDocuments> safeDocs(docs);
  const auto resolveActiveWc = [safeDocs]() -> WellCompositePanel * {
    if (!safeDocs)
      return nullptr;
    if (auto *v = qobject_cast<WellCompositeView *>(safeDocs->currentDocumentContent()))
      return v->panel();
    for (const QString &name : safeDocs->documentNames()) {
      if (auto *v = qobject_cast<WellCompositeView *>(safeDocs->documentContent(name)))
        return v->panel();
    }
    return nullptr;
  };

  host->registerLiveOutline(QString::fromLatin1(ViewTypeIds::kWellComposite),
                            [resolveActiveWc](QTreeWidget *tree) {
    auto *p = resolveActiveWc();
    if (!p || !p->canvas())
      return;
    const QString well = p->wellName().isEmpty() ? wcInspTr("未命名井") : p->wellName();
    auto *summary = new QTreeWidgetItem(
        tree, QStringList{wcInspTr("%1 · %2").arg(well, p->canvas()->scaleRatio())});
    summary->setFlags(summary->flags() & ~Qt::ItemIsEditable);
    summary->setExpanded(true);

    const auto tracks = p->canvas()->tracks();
    const auto &reg = TrackRegistry::instance();
    for (int i = 0; i < tracks.size(); ++i)
    {
      const auto &t = tracks.at(i);
      if (!t)
        continue;
      const QString tid = TrackRegistry::typeIdForEnum(t->type());
      const QString label = QStringLiteral("[%1] %2 (%3)")
                                .arg(i + 1)
                                .arg(t->title(), reg.displayName(tid));
      auto *item = new QTreeWidgetItem(summary, QStringList{label});
      item->setData(0, Qt::UserRole + 1, QStringLiteral("wc:trk:%1").arg(i));
      item->setFlags((item->flags() & ~Qt::ItemIsEditable) | Qt::ItemIsUserCheckable);
      item->setCheckState(0, t->isVisible() ? Qt::Checked : Qt::Unchecked);
    }
  });

  QObject::connect(host, &ViewOutlineHost::outlineItemCheckedChanged, ctx,
                   [resolveActiveWc](const QString &typeId, const QString &key, bool on) {
    if (typeId != QLatin1String(ViewTypeIds::kWellComposite) ||
        !key.startsWith(QLatin1String("wc:trk:")))
      return;
    auto *p = resolveActiveWc();
    if (!p || !p->canvas())
      return;
    bool ok = false;
    const int idx = key.mid(7).toInt(&ok);
    if (!ok || idx < 0 || idx >= p->canvas()->trackCount())
      return;
    if (on)
    {
      p->canvas()->restoreTrackVisibility(idx);
    }
    else
    {
      p->canvas()->tracks().at(idx)->setVisible(false);
      p->canvas()->syncScrollBars();
      p->canvas()->updateAll();
      if (p->hiddenBar())
      {
        QList<TrackSpec> specs;
        for (const auto &t : p->canvas()->tracks())
          specs << TrackRegistry::instance().captureSpec(t);
        p->hiddenBar()->setTracks(specs);
      }
      p->refreshWellHeaderBanner();
      p->notifyTracksLayoutChanged();
    }
  });
}

void syncWellCompositeInspector(WorkspaceInspectorPanel *inspectorPanel,
                                paleo::workspace::IPaleoView *activeView)
{
  if (!inspectorPanel)
    return;
  using namespace paleo::workspace;
  auto *wcInsp = inspectorPanel->findChild<WellCompositeInspectorWidget *>(
      QStringLiteral("wellCompositeInspectorExtension"));
  if (!wcInsp)
  {
    wcInsp = new WellCompositeInspectorWidget(inspectorPanel);
    wcInsp->setObjectName(QStringLiteral("wellCompositeInspectorExtension"));
    inspectorPanel->registerViewExtensionWidget(
        QString::fromLatin1(ViewTypeIds::kWellComposite), wcInsp);
  }
  auto *wcView = qobject_cast<WellCompositeView *>(activeView ? activeView->widget() : nullptr);
  wcInsp->setTargetPanel(wcView ? wcView->panel() : nullptr);
}

} // namespace WellComposite
