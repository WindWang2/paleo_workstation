// 层：视图
#include "vistatemplates.h"

#include "trackvista.h"

#include <QCoreApplication>

namespace WellComposite::TrackOps
{
namespace
{
QString vtTr(const char *s)
{
  return QCoreApplication::translate("WellComposite::VistaTemplates", s);
}

std::shared_ptr<CurveTrack> buildLithoCurveTrack(const QVector<CurveData> &pool)
{
  auto t = std::make_shared<CurveTrack>(vtTr("岩性曲线"), 160.0);
  if (const CurveData *gr = VistaPetrophys::findCurveByAliases(
          pool, {QStringLiteral("GR"), QStringLiteral("CGR"), QStringLiteral("GAMMA")}))
  {
    CurveData c = *gr;
    c.minScale = 0.0f;
    c.maxScale = 150.0f;
    c.isLogarithmic = false;
    c.color = VistaPalette::grPen();
    c.penWidth = 1.4f;
    if (c.unit.isEmpty())
      c.unit = QStringLiteral("API");
    t->addCurve(c);
    t->setFillMode(CurveFillMode::GrSandShale);
    t->setBaselineValue(75.0f);
  }
  if (const CurveData *sp = VistaPetrophys::findCurveByAliases(pool, {QStringLiteral("SP")}))
  {
    CurveData c = *sp;
    c.minScale = -100.0f;
    c.maxScale = 40.0f;
    c.color = VistaPalette::spPen();
    c.penStyle = Qt::DashLine;
    c.penWidth = 1.2f;
    if (c.unit.isEmpty())
      c.unit = QStringLiteral("mV");
    t->addCurve(c);
  }
  if (const CurveData *cali = VistaPetrophys::findCurveByAliases(
          pool, {QStringLiteral("CALI"), QStringLiteral("CAL")}))
  {
    CurveData c = *cali;
    c.minScale = 6.0f;
    c.maxScale = 16.0f;
    c.color = VistaPalette::caliPen();
    c.penStyle = Qt::DotLine;
    c.penWidth = 1.1f;
    if (c.unit.isEmpty())
      c.unit = QStringLiteral("in");
    t->addCurve(c);
  }
  return t;
}

std::shared_ptr<CurveTrack> buildResistivityTrack(const QVector<CurveData> &pool)
{
  auto t = std::make_shared<CurveTrack>(vtTr("电阻率"), 160.0);
  const auto addRes = [&](const QStringList &aliases, const QColor &col, Qt::PenStyle st, float w) {
    if (const CurveData *src = VistaPetrophys::findCurveByAliases(pool, aliases))
    {
      CurveData c = *src;
      c.minScale = 0.2f;
      c.maxScale = 2000.0f;
      c.isLogarithmic = true;
      c.color = col;
      c.penStyle = st;
      c.penWidth = w;
      if (c.unit.isEmpty())
        c.unit = QStringLiteral("Ω·m");
      t->addCurve(c);
    }
  };
  addRes({QStringLiteral("RT"), QStringLiteral("RLLD"), QStringLiteral("RD"),
          QStringLiteral("ILD"), QStringLiteral("AT90"), QStringLiteral("LLD")},
         VistaPalette::rtPen(), Qt::SolidLine, 1.5f);
  addRes({QStringLiteral("RXO"), QStringLiteral("RMLL"), QStringLiteral("MSFL"),
          QStringLiteral("AT10")},
         VistaPalette::rxoPen(), Qt::DashLine, 1.2f);
  addRes({QStringLiteral("RI"), QStringLiteral("RLLS"), QStringLiteral("RS"),
          QStringLiteral("ILM"), QStringLiteral("AT30")},
         VistaPalette::riPen(), Qt::DotLine, 1.1f);
  if (t->curveCount() >= 2)
    t->setFillMode(CurveFillMode::RtRxoInvasion);
  return t;
}

std::shared_ptr<CurveTrack> buildPorosityTrack(const QVector<CurveData> &pool)
{
  auto t = std::make_shared<CurveTrack>(vtTr("三孔隙度"), 160.0);
  if (const CurveData *den = VistaPetrophys::findCurveByAliases(
          pool, {QStringLiteral("DEN"), QStringLiteral("ZDEN"), QStringLiteral("RHOB")}))
  {
    CurveData c = *den;
    c.minScale = 1.95f;
    c.maxScale = 2.95f;
    c.isLogarithmic = false;
    c.color = VistaPalette::denPen();
    c.penWidth = 1.4f;
    if (c.unit.isEmpty())
      c.unit = QStringLiteral("g/cm³");
    t->addCurve(c);
  }
  if (const CurveData *cnl = VistaPetrophys::findCurveByAliases(
          pool, {QStringLiteral("CNL"), QStringLiteral("CNCF"), QStringLiteral("NPHI")}))
  {
    CurveData c = *cnl;
    bool fraction = true;
    for (float v : c.values)
    {
      if (std::isfinite(v) && std::abs(v) > 1.5f)
      {
        fraction = false;
        break;
      }
    }
    c.minScale = fraction ? 0.45f : 45.0f;
    c.maxScale = fraction ? -0.15f : -15.0f;
    c.isLogarithmic = false;
    c.color = VistaPalette::cnlPen();
    c.penStyle = Qt::DashLine;
    c.penWidth = 1.3f;
    if (c.unit.isEmpty())
      c.unit = fraction ? QStringLiteral("v/v") : QStringLiteral("%");
    t->addCurve(c);
  }
  if (const CurveData *ac = VistaPetrophys::findCurveByAliases(
          pool, {QStringLiteral("AC"), QStringLiteral("DT"), QStringLiteral("DTC")}))
  {
    CurveData c = *ac;
    c.minScale = 140.0f;
    c.maxScale = 40.0f;
    c.color = VistaPalette::acPen();
    c.penStyle = Qt::DotLine;
    c.penWidth = 1.1f;
    if (c.unit.isEmpty())
      c.unit = QStringLiteral("μs/ft");
    t->addCurve(c);
  }
  if (t->curveCount() >= 2)
    t->setFillMode(CurveFillMode::DenCnlCrossover);
  return t;
}

std::shared_ptr<CurveTrack> buildPetroTrack(const QVector<CurveData> &pool,
                                            const VistaPetrophys::PetroParams &petro)
{
  auto t = std::make_shared<CurveTrack>(vtTr("物性解释"), 155.0);
  const QVector<CurveData> synth = VistaPetrophys::synthesizePetroCurves(pool, petro);
  t->setCurves(synth);
  if (synth.isEmpty())
    t->setWindowStatus(vtTr("需要: GR, DEN/CNL/AC, RT"));
  return t;
}

std::shared_ptr<DepthScaleTrack> makeDepth(const QString &ratio)
{
  auto d = std::make_shared<DepthScaleTrack>(64.0);
  if (!ratio.isEmpty())
    d->setScaleRatio(ratio);
  return d;
}

std::shared_ptr<ElevationTrack> makeElevation(const QVector<CurveData> &pool, double kb)
{
  auto e = std::make_shared<ElevationTrack>(vtTr("高程/井斜"), 68.0);
  e->setKbElevation(kb);
  if (const CurveData *dev = VistaPetrophys::findCurveByAliases(
          pool, {QStringLiteral("DEV"), QStringLiteral("DEVI"), QStringLiteral("INC")}))
    e->setDevCurve(*dev);
  return e;
}

std::shared_ptr<VolumetricTrack> makeVolumetric(const QVector<CurveData> &pool,
                                                const VistaPetrophys::PetroParams &petro)
{
  auto v = std::make_shared<VolumetricTrack>(vtTr("矿物流体体积"), 135.0);
  v->computeFromCurves(pool, petro);
  return v;
}

std::shared_ptr<PayConclusionTrack> makePay(const ComprehensiveWellData &data,
                                            const QVector<VistaPetrophys::PetroSample> &samples)
{
  auto p = std::make_shared<PayConclusionTrack>(vtTr("解释结论"), 82.0);
  p->populateFromWellData(data, samples);
  return p;
}

} // namespace

void injectTrackData(const std::shared_ptr<WellTrack> &track, const TrackSpec &spec,
                     const ComprehensiveWellData &data,
                     const VistaPetrophys::PetroParams &petro, double kbElevation)
{
  if (!track)
    return;
  const QVector<CurveData> pool = combinedCurvePool(data.continuousCurves, data.discreteCurves);

  if (spec.typeId == QLatin1String("sand_group"))
  {
    if (auto ft = std::dynamic_pointer_cast<FormationTrack>(track))
    {
      ft->setSource(FormationTrack::FormationSource::SandGroup);
      ft->setIntervals(data.sandIntervals);
    }
    return;
  }
  if (spec.typeId == QLatin1String("curve_res"))
  {
    if (auto ct = std::dynamic_pointer_cast<CurveTrack>(track))
    {
      auto src = buildResistivityTrack(pool);
      ct->setCurves(src->curves());
      ct->setFillMode(src->fillMode());
    }
    return;
  }
  if (spec.typeId == QLatin1String("curve_por"))
  {
    if (auto ct = std::dynamic_pointer_cast<CurveTrack>(track))
    {
      auto src = buildPorosityTrack(pool);
      ct->setCurves(src->curves());
      ct->setFillMode(src->fillMode());
    }
    return;
  }
  if (spec.typeId == QLatin1String("curve_petro"))
  {
    if (auto ct = std::dynamic_pointer_cast<CurveTrack>(track))
    {
      auto src = buildPetroTrack(pool, petro);
      ct->setCurves(src->curves());
    }
    return;
  }

  switch (track->type())
  {
  case TrackType::Formation:
  {
    auto ft = std::static_pointer_cast<FormationTrack>(track);
    if (ft->source() == FormationTrack::FormationSource::Sequence)
      ft->setIntervals(data.sequenceIntervals);
    else if (ft->source() == FormationTrack::FormationSource::SandGroup)
      ft->setIntervals(data.sandIntervals);
    else
      ft->setIntervals(data.formationIntervals);
    break;
  }
  case TrackType::Lithology:
    std::static_pointer_cast<LithologyTrack>(track)->setIntervals(data.lithologyIntervals);
    break;
  case TrackType::Text:
    std::static_pointer_cast<TextTrack>(track)->setIntervals(data.textIntervals);
    break;
  case TrackType::Core:
    std::static_pointer_cast<CoreTrack>(track)->setBarrels(data.coreBarrels);
    break;
  case TrackType::Image:
    std::static_pointer_cast<ImageTrack>(track)->setItems(data.images);
    break;
  case TrackType::Symbol:
    std::static_pointer_cast<SymbolTrack>(track)->setItems(data.symbolItems);
    break;
  case TrackType::StratigraphyCompound:
  {
    auto st = std::static_pointer_cast<StratigraphyCompoundTrack>(track);
    if (!data.stratigraphyIntervals.isEmpty())
      st->setIntervals(data.stratigraphyIntervals);
    else
      st->autoDeriveStratigraphy(data.formationIntervals, data.minDepth, data.maxDepth);
    break;
  }
  case TrackType::FaciesCompound:
    std::static_pointer_cast<FaciesCompoundTrack>(track)->setIntervals(data.faciesIntervals);
    break;
  case TrackType::Curve:
    injectCurvesFromWellData(*std::static_pointer_cast<CurveTrack>(track), spec, data);
    break;
  case TrackType::Elevation:
  {
    auto et = std::static_pointer_cast<ElevationTrack>(track);
    if (std::isfinite(kbElevation))
      et->setKbElevation(kbElevation);
    if (const CurveData *dev = VistaPetrophys::findCurveByAliases(
            pool, {QStringLiteral("DEV"), QStringLiteral("DEVI"), QStringLiteral("INC")}))
      et->setDevCurve(*dev);
    break;
  }
  case TrackType::SequenceCycle:
  {
    auto sq = std::static_pointer_cast<SequenceCycleTrack>(track);
    sq->setSequences(data.sequenceIntervals);
    sq->setCycles(data.symbolItems);
    break;
  }
  case TrackType::Volumetric:
    std::static_pointer_cast<VolumetricTrack>(track)->computeFromCurves(pool, petro);
    break;
  case TrackType::PayConclusion:
    std::static_pointer_cast<PayConclusionTrack>(track)->populateFromWellData(
        data, VistaPetrophys::evaluateFromPool(pool, petro));
    break;
  case TrackType::GasChromatograph:
    std::static_pointer_cast<GasChromatographTrack>(track)->populateFromCurves(pool);
    break;
  case TrackType::StickPlot:
    std::static_pointer_cast<StickPlotTrack>(track)->populateFromCurves(
        data.continuousCurves, data.discreteCurves);
    break;
  case TrackType::WellTest:
    std::static_pointer_cast<WellTestTrack>(track)->populateFromWellData(data);
    break;
  case TrackType::BoreholeImage:
    std::static_pointer_cast<BoreholeImageTrack>(track)->populateFromCurves(pool);
    break;
  case TrackType::Tadpole:
    std::static_pointer_cast<TadpoleTrack>(track)->populateFromCurves(pool);
    break;
  case TrackType::WaveformVdl:
    std::static_pointer_cast<WaveformVdlTrack>(track)->populateFromCurves(pool);
    break;
  case TrackType::DepthScale:
    break;
  }
}

QVector<VistaTemplateInfo> vistaTemplateCatalog()
{
  return {
      {QStringLiteral("default"), vtTr("标准默认视图"),
       vtTr("深度 / 地层 / 岩性 / 三曲线 / 沉积相 / 层序")},
      {QStringLiteral("vista_four_prop"), vtTr("ResForm 四性关系综合图"),
       vtTr("高程 / 地层 / 岩性 / GR+SP+CALI / 电阻率 / 三孔隙度 / 物性 / 体积 / 解释结论")},
      {QStringLiteral("vista_standard_geo"), vtTr("地质分层与沉积相图"),
       vtTr("地层系统 / 层序旋回 / 岩性 / 常规曲线 / 沉积相 / 取心照片")},
      {QStringLiteral("vista_mudlog_test"), vtTr("录井气测与试油完井图"),
       vtTr("常规曲线 / 气测全烃组分 / 取心 / 岩心杆状 / 解释结论 / 试油射孔")},
      {QStringLiteral("vista_special_log"), vtTr("特殊测井专题图 (FMI/倾角/VDL)"),
       vtTr("常规参考曲线 / 电成像 FMI / 地层倾角蝌蚪 / 声波变密度 VDL")},
      {QStringLiteral("vista_all_tracks"), vtTr("ResForm 全道型总览图 (20道)"),
       vtTr("完整展示全部 20 类井道，缺数据专用道如实提示")},
  };
}

QList<std::shared_ptr<WellTrack>> vistaTemplateTracks(
    const QString &templateId, const ComprehensiveWellData &data,
    const QString &scaleRatio, const VistaPetrophys::PetroParams &petro,
    double kbElevation)
{
  if (templateId.isEmpty() || templateId == QLatin1String("default"))
    return defaultLayoutTracks(data, scaleRatio);

  const QVector<CurveData> pool = combinedCurvePool(data.continuousCurves, data.discreteCurves);
  const auto stratTrack = [&]() {
    auto st = std::make_shared<StratigraphyCompoundTrack>(vtTr("地层系统"), 145.0);
    if (!data.stratigraphyIntervals.isEmpty())
      st->setIntervals(data.stratigraphyIntervals);
    else
      st->autoDeriveStratigraphy(data.formationIntervals, data.minDepth, data.maxDepth);
    return st;
  };
  const auto formTrack = [&]() {
    auto f = std::make_shared<FormationTrack>(vtTr("地层分层"), 75.0);
    f->setIntervals(data.formationIntervals);
    return f;
  };
  const auto sandTrack = [&]() {
    auto s = std::make_shared<FormationTrack>(vtTr("砂层组"), 66.0);
    s->setSource(FormationTrack::FormationSource::SandGroup);
    s->setIntervals(data.sandIntervals);
    return s;
  };
  const auto lithoTrack = [&]() {
    auto l = std::make_shared<LithologyTrack>(vtTr("岩性"), 90.0);
    l->setIntervals(data.lithologyIntervals);
    return l;
  };
  const auto faciesTrack = [&]() {
    auto fc = std::make_shared<FaciesCompoundTrack>(vtTr("沉积相"), 180.0);
    fc->setIntervals(data.faciesIntervals);
    return fc;
  };
  const auto seqTrack = [&]() {
    auto sq = std::make_shared<SequenceCycleTrack>(vtTr("层序/旋回"), 82.0);
    sq->setSequences(data.sequenceIntervals);
    sq->setCycles(data.symbolItems);
    return sq;
  };
  const auto coreTrack = [&]() {
    auto c = std::make_shared<CoreTrack>(vtTr("取心数据"), 65.0);
    c->setBarrels(data.coreBarrels);
    return c;
  };
  const auto imageTrack = [&]() {
    auto im = std::make_shared<ImageTrack>(vtTr("岩心照片"), 110.0);
    im->setItems(data.images);
    return im;
  };
  const auto textTrack = [&]() {
    auto tx = std::make_shared<TextTrack>(vtTr("地质描述"), 120.0);
    tx->setIntervals(data.textIntervals);
    return tx;
  };
  const auto symTrack = [&]() {
    auto sy = std::make_shared<SymbolTrack>(vtTr("符号道"), 48.0);
    sy->setItems(data.symbolItems);
    return sy;
  };

  QList<std::shared_ptr<WellTrack>> tracks;
  tracks << makeDepth(scaleRatio);

  if (templateId == QLatin1String("vista_four_prop"))
  {
    auto vol = makeVolumetric(pool, petro);
    tracks << makeElevation(pool, kbElevation) << stratTrack() << formTrack();
    if (!data.sandIntervals.isEmpty())
      tracks << sandTrack();
    tracks << lithoTrack() << buildLithoCurveTrack(pool) << buildResistivityTrack(pool)
           << buildPorosityTrack(pool) << buildPetroTrack(pool, petro) << vol
           << makePay(data, vol->samples());
    if (!data.faciesIntervals.isEmpty())
      tracks << faciesTrack();
    return tracks;
  }

  if (templateId == QLatin1String("vista_standard_geo"))
  {
    tracks << stratTrack() << formTrack() << seqTrack() << lithoTrack()
           << buildLithoCurveTrack(pool) << buildResistivityTrack(pool)
           << buildPorosityTrack(pool) << faciesTrack();
    if (!data.coreBarrels.isEmpty())
      tracks << coreTrack();
    if (!data.images.isEmpty())
      tracks << imageTrack();
    return tracks;
  }

  if (templateId == QLatin1String("vista_mudlog_test"))
  {
    auto gas = std::make_shared<GasChromatographTrack>(vtTr("气测录井"), 140.0);
    gas->populateFromCurves(pool);
    auto stick = std::make_shared<StickPlotTrack>(vtTr("岩心物性"), 112.0);
    stick->populateFromCurves(data.continuousCurves, data.discreteCurves);
    auto wt = std::make_shared<WellTestTrack>(vtTr("试油/射孔"), 108.0);
    wt->populateFromWellData(data);
    tracks << formTrack() << lithoTrack() << buildLithoCurveTrack(pool)
           << buildResistivityTrack(pool) << gas << coreTrack() << stick
           << makePay(data, VistaPetrophys::evaluateFromPool(pool, petro))
           << wt << textTrack();
    return tracks;
  }

  if (templateId == QLatin1String("vista_special_log"))
  {
    auto fmi = std::make_shared<BoreholeImageTrack>(vtTr("电成像 FMI"), 145.0);
    fmi->populateFromCurves(pool);
    auto tad = std::make_shared<TadpoleTrack>(vtTr("地层倾角"), 110.0);
    tad->populateFromCurves(pool);
    auto vdl = std::make_shared<WaveformVdlTrack>(vtTr("声波变密度 VDL"), 145.0);
    vdl->populateFromCurves(pool);
    tracks << makeElevation(pool, kbElevation) << formTrack() << lithoTrack()
           << buildLithoCurveTrack(pool) << buildResistivityTrack(pool)
           << fmi << tad << vdl
           << makePay(data, VistaPetrophys::evaluateFromPool(pool, petro));
    return tracks;
  }

  // vista_all_tracks — 完整 20 类井道总览
  auto vol = makeVolumetric(pool, petro);
  auto gas = std::make_shared<GasChromatographTrack>(vtTr("气测录井"), 140.0);
  gas->populateFromCurves(pool);
  auto stick = std::make_shared<StickPlotTrack>(vtTr("岩心物性"), 112.0);
  stick->populateFromCurves(data.continuousCurves, data.discreteCurves);
  auto wt = std::make_shared<WellTestTrack>(vtTr("试油/射孔"), 108.0);
  wt->populateFromWellData(data);
  auto fmi = std::make_shared<BoreholeImageTrack>(vtTr("电成像 FMI"), 145.0);
  fmi->populateFromCurves(pool);
  auto tad = std::make_shared<TadpoleTrack>(vtTr("地层倾角"), 110.0);
  tad->populateFromCurves(pool);
  auto vdl = std::make_shared<WaveformVdlTrack>(vtTr("声波变密度 VDL"), 145.0);
  vdl->populateFromCurves(pool);

  tracks << makeElevation(pool, kbElevation)
         << stratTrack() << formTrack() << sandTrack() << seqTrack()
         << lithoTrack() << faciesTrack()
         << buildLithoCurveTrack(pool) << buildResistivityTrack(pool)
         << buildPorosityTrack(pool) << buildPetroTrack(pool, petro)
         << vol << makePay(data, vol->samples())
         << gas << coreTrack() << stick << wt
         << fmi << tad << vdl << imageTrack() << symTrack() << textTrack();
  return tracks;
}

} // namespace WellComposite::TrackOps
