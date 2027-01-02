// 层：视图
#include "wellcompositepanel.h"

#include "editsession.h"
#include "hiddentrackbar.h"
#include "trackops.h"
#include "trackregistry.h"
#include "trackvista.h"
#include "wellheaderbanner.h"

#include <QBoxLayout>

namespace WellComposite
{

void WellCompositePanel::initVistaExtensions()
{
  auto *rootLay = qobject_cast<QBoxLayout *>(layout());
  if (!rootLay || m_wellHeaderBanner)
    return;

  m_wellHeaderBanner = new WellHeaderBanner(this);
  m_wellHeaderBanner->setVisible(!m_wholeWellPreview);
  const int canvasIdx = m_canvas ? rootLay->indexOf(m_canvas) : -1;
  if (canvasIdx >= 0)
    rootLay->insertWidget(canvasIdx, m_wellHeaderBanner);
  else
    rootLay->insertWidget(0, m_wellHeaderBanner);

  if (m_canvas)
  {
    const auto refresh = [this] {
      refreshWellHeaderBanner();
      emit tracksLayoutChanged();
    };
    connect(m_canvas, &WellCompositeCanvas::trackOrderChanged, this, refresh);
    connect(m_canvas, &WellCompositeCanvas::trackWidthChanged, this, refresh);
    connect(m_canvas, &WellCompositeCanvas::trackVisibilityChanged, this, refresh);
    connect(m_canvas, &WellCompositeCanvas::trackRemoved, this, refresh);
    connect(m_canvas, &WellCompositeCanvas::scaleRatioChanged, this,
            [this](const QString &) { refreshWellHeaderBanner(); });
    connect(m_canvas, &WellCompositeCanvas::zoomChanged, this,
            [this](double) { refreshWellHeaderBanner(); });
  }
  connect(this, &WellCompositePanel::wellLoaded, this, [this](const QString &) {
    refreshWellHeaderBanner();
    emit tracksLayoutChanged();
  });
  connect(this, &WellCompositePanel::faciesDataChanged, this,
          [this](const ComprehensiveWellData &) {
            refreshWellHeaderBanner();
            emit tracksLayoutChanged();
          });

  refreshWellHeaderBanner();
}

void WellCompositePanel::applyChartTemplate(const QString &templateId)
{
  if (!m_canvas)
    return;
  const QString effectiveId = templateId.trimmed().isEmpty()
                                  ? QStringLiteral("default")
                                  : templateId.trimmed();
  m_chartTemplateId = effectiveId;
  const ComprehensiveWellData doc = m_editSession ? m_editSession->document() : m_data;
  const QString ratio = m_scaleCombo ? m_scaleCombo->currentText() : QStringLiteral("1:500");
  auto tracks = TrackOps::vistaTemplateTracks(effectiveId, doc, ratio, m_petroParams);
  for (const auto &t : m_canvas->tracks())
  {
    if (t && (!t->documentTrackId().isEmpty() ||
              t == m_predictionTrack || t == m_confidenceTrack ||
              m_dominantTracks.contains(t)))
      tracks << t;
  }
  m_canvas->setTracks(tracks);
  m_canvas->setScaleRatio(ratio);
  m_canvas->setDepthUnitLabel(m_depthFeet ? QStringLiteral("ft") : QString());
  m_canvas->setHighContrast(m_highContrast);
  refreshTwtLabels();
  m_canvas->syncScrollBars();
  m_canvas->updateAll();
  if (m_hiddenBar)
    m_hiddenBar->setTracks(currentSpecs());
  updateDefaultLayoutButton();
  refreshWellHeaderBanner();
  emit tracksLayoutChanged();
  emit chartTemplateChanged(m_chartTemplateId);
}

int WellCompositePanel::addTrackByTypeId(const QString &typeId)
{
  if (!m_canvas)
    return -1;
  auto &reg = TrackRegistry::instance();
  const auto *entry = reg.entry(typeId);
  if (!entry)
    return -1;

  TrackSpec spec;
  spec.typeId = typeId;
  spec.title = reg.displayName(typeId);
  spec.width = entry->defaultWidth;
  spec.visible = true;
  spec.printIncluded = true;

  auto track = reg.createTrack(spec);
  if (!track)
    return -1;
  const ComprehensiveWellData doc = m_editSession ? m_editSession->document() : m_data;
  TrackOps::injectTrackData(track, spec, doc, m_petroParams);
  m_canvas->addTrack(track);
  m_canvas->syncScrollBars();
  m_canvas->updateAll();
  if (m_hiddenBar)
    m_hiddenBar->setTracks(currentSpecs());
  onTrackOrderOrWidthChanged();
  refreshWellHeaderBanner();
  emit tracksLayoutChanged();
  return m_canvas->trackCount() - 1;
}

void WellCompositePanel::setWellHeaderVisible(bool visible)
{
  if (m_wellHeaderBanner)
    m_wellHeaderBanner->setVisible(visible);
  refreshWellHeaderBanner();
}

bool WellCompositePanel::isWellHeaderVisible() const
{
  return m_wellHeaderBanner && !m_wellHeaderBanner->isHidden();
}

void WellCompositePanel::setPetroParams(const VistaPetrophys::PetroParams &params)
{
  m_petroParams = params;
  if (!m_canvas)
    return;
  const ComprehensiveWellData doc = m_editSession ? m_editSession->document() : m_data;
  const QVector<CurveData> pool = TrackOps::combinedCurvePool(doc.continuousCurves, doc.discreteCurves);
  const auto samples = VistaPetrophys::evaluateFromPool(pool, m_petroParams);
  for (const auto &t : m_canvas->tracks())
  {
    if (!t)
      continue;
    if (t->type() == TrackType::Volumetric)
      std::static_pointer_cast<VolumetricTrack>(t)->computeFromCurves(pool, m_petroParams);
    else if (t->type() == TrackType::PayConclusion)
      std::static_pointer_cast<PayConclusionTrack>(t)->populateFromWellData(doc, samples);
  }
  m_canvas->updateAll();
}

void WellCompositePanel::refreshWellHeaderBanner()
{
  if (!m_wellHeaderBanner)
    return;
  WellHeaderInfo info;
  info.wellName = m_wellName;
  info.x = m_data.x;
  info.y = m_data.y;
  info.minDepth = m_canvas ? m_canvas->minDepth() : m_data.minDepth;
  info.maxDepth = m_canvas ? m_canvas->maxDepth() : m_data.maxDepth;
  info.scaleRatio = m_canvas ? m_canvas->scaleRatio() : scaleComboText();
  info.curveCount = m_data.continuousCurves.size() + m_data.discreteCurves.size();
  info.formationCount = m_data.formationIntervals.size();
  info.trackCount = m_canvas ? m_canvas->trackCount() : 0;
  info.visibleTrackCount = m_canvas ? m_canvas->visibleTrackCount() : 0;
  info.depthFeet = m_depthFeet;
  info.referenceWell = m_referenceWell;
  info.templateTitle = tr("标准默认视图");
  for (const auto &tpl : TrackOps::vistaTemplateCatalog())
  {
    if (tpl.id == m_chartTemplateId)
    {
      info.templateTitle = tpl.title;
      break;
    }
  }
  m_wellHeaderBanner->setInfo(info);
}

} // namespace WellComposite
