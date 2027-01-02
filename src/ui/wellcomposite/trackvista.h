// 层：视图
#pragma once

#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>
#include <limits>

#include "domain/wellcompositemodel.h"
#include "domain/wellvista_palette.h"
#include "wellcompositetrack.h"

// ui/wellcomposite/trackvista — ResForm Vista 扩展专用测井道族（10 类）
//   缺源数据时一律绘制诚实的缺失提示框（列出所需曲线助记符），不造假数据。

namespace WellComposite
{

void paintVistaMissingState(QPainter &painter, const QRectF &bodyRect,
                            const QString &trackTitle,
                            const QStringList &requiredMnemonics);

// 11. 高程 / TVD / TVDSS / 井斜道 (ElevationTrack)
class ElevationTrack : public WellTrack
{
public:
  explicit ElevationTrack(const QString &title = QString(), qreal width = 68.0);
  TrackType type() const override { return TrackType::Elevation; }
  QString title() const override { return m_title; }
  qreal width() const override { return m_width; }
  void setWidth(qreal w) override { m_width = w; }

  void setKbElevation(double kb) { m_kbElevation = kb; }
  double kbElevation() const { return m_kbElevation; }
  void setMdTvdSamples(const QVector<QPair<double, double>> &samples) { m_mdTvdSamples = samples; }
  QVector<QPair<double, double>> mdTvdSamples() const { return m_mdTvdSamples; }
  void setDevCurve(const CurveData &dev) { m_devCurve = dev; }
  CurveData devCurve() const { return m_devCurve; }
  double tvdAtMd(double md) const;

  QString trackToolTip(double depth) const override;
  void paintHeader(QPainter &painter, const QRectF &headerRect, double currentDepth) override;
  void paintBody(QPainter &painter, const QRectF &bodyRect,
                 double topDepth, double bottomDepth, double pxPerMeter) override;

private:
  qreal m_width = 68.0;
  double m_kbElevation = std::numeric_limits<double>::quiet_NaN();
  QVector<QPair<double, double>> m_mdTvdSamples;
  CurveData m_devCurve;
};

// 12. 层序与旋回组合道 (SequenceCycleTrack)
class SequenceCycleTrack : public WellTrack
{
public:
  explicit SequenceCycleTrack(const QString &title = QString(), qreal width = 82.0);
  TrackType type() const override { return TrackType::SequenceCycle; }
  QString title() const override { return m_title; }
  qreal width() const override { return m_width; }
  void setWidth(qreal w) override { m_width = w; }

  void setSequences(const QVector<FormationInterval> &seq) { m_sequences = seq; }
  QVector<FormationInterval> sequences() const { return m_sequences; }
  void setCycles(const QVector<SymbolItem> &cycles) { m_cycles = cycles; }
  QVector<SymbolItem> cycles() const { return m_cycles; }

  QString trackToolTip(double depth) const override;
  void paintHeader(QPainter &painter, const QRectF &headerRect, double currentDepth) override;
  void paintBody(QPainter &painter, const QRectF &bodyRect,
                 double topDepth, double bottomDepth, double pxPerMeter) override;

private:
  qreal m_width = 82.0;
  QVector<FormationInterval> m_sequences;
  QVector<SymbolItem> m_cycles;
};

// 13. 矿物流体体积解释道 (VolumetricTrack, 0-100%)
class VolumetricTrack : public WellTrack
{
public:
  explicit VolumetricTrack(const QString &title = QString(), qreal width = 135.0);
  TrackType type() const override { return TrackType::Volumetric; }
  QString title() const override { return m_title; }
  qreal width() const override { return m_width; }
  void setWidth(qreal w) override { m_width = w; }

  void computeFromCurves(const QVector<CurveData> &pool,
                         const VistaPetrophys::PetroParams &params);
  void setSamples(const QVector<VistaPetrophys::PetroSample> &samples) { m_samples = samples; }
  QVector<VistaPetrophys::PetroSample> samples() const { return m_samples; }
  VistaPetrophys::PetroParams params() const { return m_params; }
  QStringList missingCurves() const { return m_missingCurves; }

  QString trackToolTip(double depth) const override;
  void paintHeader(QPainter &painter, const QRectF &headerRect, double currentDepth) override;
  void paintBody(QPainter &painter, const QRectF &bodyRect,
                 double topDepth, double bottomDepth, double pxPerMeter) override;

private:
  qreal m_width = 135.0;
  QVector<VistaPetrophys::PetroSample> m_samples;
  VistaPetrophys::PetroParams m_params;
  QStringList m_missingCurves;
};

// 14. 测井解释结论道 (PayConclusionTrack)
class PayConclusionTrack : public WellTrack
{
public:
  enum class PayFluid { Oil, Gas, OilWater, Water, Dry };
  struct PayZone
  {
    float topDepth = 0.0f;
    float bottomDepth = 0.0f;
    PayFluid fluid = PayFluid::Oil;
    QString layerNo;
    QString label;
    bool derived = false;
  };

  explicit PayConclusionTrack(const QString &title = QString(), qreal width = 82.0);
  TrackType type() const override { return TrackType::PayConclusion; }
  QString title() const override { return m_title; }
  qreal width() const override { return m_width; }
  void setWidth(qreal w) override { m_width = w; }

  void populateFromWellData(const ComprehensiveWellData &data,
                            const QVector<VistaPetrophys::PetroSample> &petro = {});
  void setZones(const QVector<PayZone> &zones) { m_zones = zones; }
  QVector<PayZone> zones() const { return m_zones; }

  QString trackToolTip(double depth) const override;
  void paintHeader(QPainter &painter, const QRectF &headerRect, double currentDepth) override;
  void paintBody(QPainter &painter, const QRectF &bodyRect,
                 double topDepth, double bottomDepth, double pxPerMeter) override;

private:
  qreal m_width = 82.0;
  QVector<PayZone> m_zones;
};

// 15. 气测录井全烃组分道 (GasChromatographTrack, 0.01-100% log)
class GasChromatographTrack : public WellTrack
{
public:
  explicit GasChromatographTrack(const QString &title = QString(), qreal width = 140.0);
  TrackType type() const override { return TrackType::GasChromatograph; }
  QString title() const override { return m_title; }
  qreal width() const override { return m_width; }
  void setWidth(qreal w) override { m_width = w; }

  void populateFromCurves(const QVector<CurveData> &pool);
  QVector<CurveData> curves() const { return m_curves; }
  void setCurves(const QVector<CurveData> &curves) { m_curves = curves; }

  QString trackToolTip(double depth) const override;
  void paintHeader(QPainter &painter, const QRectF &headerRect, double currentDepth) override;
  void paintBody(QPainter &painter, const QRectF &bodyRect,
                 double topDepth, double bottomDepth, double pxPerMeter) override;

private:
  qreal m_width = 140.0;
  QVector<CurveData> m_curves;
};

// 16. 岩心离散物性杆状道 (StickPlotTrack)
class StickPlotTrack : public WellTrack
{
public:
  explicit StickPlotTrack(const QString &title = QString(), qreal width = 112.0);
  TrackType type() const override { return TrackType::StickPlot; }
  QString title() const override { return m_title; }
  qreal width() const override { return m_width; }
  void setWidth(qreal w) override { m_width = w; }

  void populateFromCurves(const QVector<CurveData> &continuous,
                          const QVector<CurveData> &discrete);
  QVector<CurveData> series() const { return m_series; }
  void setSeries(const QVector<CurveData> &series) { m_series = series; }

  QString trackToolTip(double depth) const override;
  void paintHeader(QPainter &painter, const QRectF &headerRect, double currentDepth) override;
  void paintBody(QPainter &painter, const QRectF &bodyRect,
                 double topDepth, double bottomDepth, double pxPerMeter) override;

private:
  qreal m_width = 112.0;
  QVector<CurveData> m_series;
};

// 17. 试油/射孔/MDT测试道 (WellTestTrack)
class WellTestTrack : public WellTrack
{
public:
  explicit WellTestTrack(const QString &title = QString(), qreal width = 108.0);
  TrackType type() const override { return TrackType::WellTest; }
  QString title() const override { return m_title; }
  qreal width() const override { return m_width; }
  void setWidth(qreal w) override { m_width = w; }

  void populateFromWellData(const ComprehensiveWellData &data);
  QVector<SymbolItem> markers() const { return m_markers; }
  QVector<TextInterval> callouts() const { return m_callouts; }
  void setData(const QVector<SymbolItem> &markers, const QVector<TextInterval> &callouts)
  {
    m_markers = markers;
    m_callouts = callouts;
  }

  QString trackToolTip(double depth) const override;
  void paintHeader(QPainter &painter, const QRectF &headerRect, double currentDepth) override;
  void paintBody(QPainter &painter, const QRectF &bodyRect,
                 double topDepth, double bottomDepth, double pxPerMeter) override;

private:
  qreal m_width = 108.0;
  QVector<SymbolItem> m_markers;
  QVector<TextInterval> m_callouts;
};

// 18. 电成像 FMI 伪彩道 (BoreholeImageTrack)
class BoreholeImageTrack : public WellTrack
{
public:
  explicit BoreholeImageTrack(const QString &title = QString(), qreal width = 145.0);
  TrackType type() const override { return TrackType::BoreholeImage; }
  QString title() const override { return m_title; }
  qreal width() const override { return m_width; }
  void setWidth(qreal w) override { m_width = w; }

  void populateFromCurves(const QVector<CurveData> &pool);
  QVector<CurveData> channels() const { return m_channels; }
  void setChannels(const QVector<CurveData> &ch) { m_channels = ch; }
  bool dynamicNorm() const { return m_dynamicNorm; }
  void setDynamicNorm(bool on) { m_dynamicNorm = on; }
  bool thermalPalette() const { return m_thermalPalette; }
  void setThermalPalette(bool on) { m_thermalPalette = on; }

  QString trackToolTip(double depth) const override;
  void paintHeader(QPainter &painter, const QRectF &headerRect, double currentDepth) override;
  void paintBody(QPainter &painter, const QRectF &bodyRect,
                 double topDepth, double bottomDepth, double pxPerMeter) override;

private:
  qreal m_width = 145.0;
  QVector<CurveData> m_channels;
  bool m_dynamicNorm = false;
  bool m_thermalPalette = false;
};

// 19. 地层倾角蝌蚪图道 (TadpoleTrack)
class TadpoleTrack : public WellTrack
{
public:
  explicit TadpoleTrack(const QString &title = QString(), qreal width = 110.0);
  TrackType type() const override { return TrackType::Tadpole; }
  QString title() const override { return m_title; }
  qreal width() const override { return m_width; }
  void setWidth(qreal w) override { m_width = w; }

  void populateFromCurves(const QVector<CurveData> &pool);
  CurveData dipCurve() const { return m_dipCurve; }
  CurveData azimCurve() const { return m_azimCurve; }
  void setCurves(const CurveData &dip, const CurveData &azim)
  {
    m_dipCurve = dip;
    m_azimCurve = azim;
  }

  QString trackToolTip(double depth) const override;
  void paintHeader(QPainter &painter, const QRectF &headerRect, double currentDepth) override;
  void paintBody(QPainter &painter, const QRectF &bodyRect,
                 double topDepth, double bottomDepth, double pxPerMeter) override;

private:
  qreal m_width = 110.0;
  CurveData m_dipCurve;
  CurveData m_azimCurve;
};

// 20. 声波全波列变密度 VDL 道 (WaveformVdlTrack)
class WaveformVdlTrack : public WellTrack
{
public:
  explicit WaveformVdlTrack(const QString &title = QString(), qreal width = 145.0);
  TrackType type() const override { return TrackType::WaveformVdl; }
  QString title() const override { return m_title; }
  qreal width() const override { return m_width; }
  void setWidth(qreal w) override { m_width = w; }

  void populateFromCurves(const QVector<CurveData> &pool);
  QVector<CurveData> channels() const { return m_channels; }
  void setChannels(const QVector<CurveData> &ch) { m_channels = ch; }
  float gain() const { return m_gain; }
  void setGain(float g) { m_gain = qBound(0.2f, g, 5.0f); }

  QString trackToolTip(double depth) const override;
  void paintHeader(QPainter &painter, const QRectF &headerRect, double currentDepth) override;
  void paintBody(QPainter &painter, const QRectF &bodyRect,
                 double topDepth, double bottomDepth, double pxPerMeter) override;

private:
  qreal m_width = 145.0;
  QVector<CurveData> m_channels;
  float m_gain = 1.0f;
};

} // namespace WellComposite
