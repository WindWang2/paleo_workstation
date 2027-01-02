// 层：功能
#include "metadata/managedpath.h"
#include "algorithms/inversion/lowfreq.h"
#include "algorithms/inversion/wavelet.h"
#include "algorithms/inversion/volume.h"
#include "inversionworkflow.h"
#include "inversionnative.h"
#include "services/seismicdataaccess.h"

#include "../domain/seismic/timedepthmodel.h"
#include "../io/segyreader.h"
#include "../services/parallelfor.h"
#include "../services/seismictaskservice.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QThread>
#include <QUuid>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <utility>

namespace paleo::inv {
namespace {
// PW-024：反演峰值内存上限（流式读写落地前的保守闸门；同 SGS/LIS 的预算口径）。
constexpr double kInversionMaxPeakBytes = 6.0 * double(1ull << 30);

using paleo::inversion::LowFreqModelInput;
using paleo::inversion::LowFreqWellTrace;
using paleo::inversion::WaveletExtractOptions;

bool setError(QString *error, const QString &text)
{
    if (error)
        *error = text;
    return false;
}

bool externalSourceMatches(const InversionWorkflow::InversionJob &job)
{
    const QFileInfo file(job.req.seismicPath);
    return file.isFile() && file.size() == job.spatialEvidence.value(QStringLiteral("sourceBytes")).toLongLong() &&
           file.lastModified().toMSecsSinceEpoch() == job.spatialEvidence.value(QStringLiteral("sourceModifiedMs")).toLongLong();
}

QVariantList surveyCorners(const SegyGeometry &geometry)
{
    QVariantList corners;
    for (int i = 0; i < 4; ++i) {
        corners.append(geometry.cornerX[i]);
        corners.append(geometry.cornerY[i]);
    }
    return corners;
}

qint32 regularAxisStep(const QVector<qint32> &axis)
{
    if (axis.size() < 2)
        return 1;
    const qint64 step = qint64(axis[1]) - axis[0];
    return step > std::numeric_limits<qint32>::max() ? 0 : qint32(step);
}

bool axisMatchesPrepared(const QVector<qint32> &axis, int count, qint32 first, qint32 step)
{
    if (axis.size() != count)
        return false;
    for (int i = 0; i < count; ++i)
        if (axis[i] != qint64(first) + qint64(i) * step)
            return false;
    return true;
}

// 井曲线 → 层界面反射系数尖峰（TWT）。与 computeSyntheticSeismogram 同口径：
// 公共深度轴并集、Z=ρ·(1e6/DT)、r=(Z2−Z1)/(Z2+Z1)、界面 TWT 取顶底深度中点。
std::vector<paleo::inversion::ReflSpike> reflectivitySpikes(
    const std::vector<double> &acDepthsM, const std::vector<float> &acUsPerM,
    const std::vector<double> &denDepthsM, const std::vector<float> &denValues,
    const seismic::TimeDepthModel &td,bool preserveMissing)
{
    // 深度轴预处理：过滤非有限深度、按深度排序并合并同深点（LAS 允许递减
    // DEPT 且坏/空深度列会变 NaN）；与 synthetictrace::prepareCurveAxis 同口径。
    const auto prepare = [](const std::vector<double> &rawDepths, const std::vector<float> &rawValues) {
        std::vector<std::pair<double, float>> pairs;
        const size_t n = std::min(rawDepths.size(), rawValues.size());
        pairs.reserve(n);
        for (size_t i = 0; i < n; ++i)
            if (std::isfinite(rawDepths[i]))
                pairs.emplace_back(rawDepths[i], rawValues[i]);
        std::stable_sort(pairs.begin(), pairs.end(),
                         [](const auto &a, const auto &b) { return a.first < b.first; });
        std::pair<std::vector<double>, std::vector<float>> axis;
        for (const auto &p : pairs) {
            if (!axis.first.empty() && !(p.first > axis.first.back()))
                continue;
            axis.first.push_back(p.first);
            axis.second.push_back(p.second);
        }
        return axis;
    };
    const auto ac = prepare(acDepthsM, acUsPerM);
    const auto den = prepare(denDepthsM, denValues);
    std::vector<double> depths = ac.first;
    depths.insert(depths.end(), den.first.begin(), den.first.end());
    std::sort(depths.begin(), depths.end());
    depths.erase(std::unique(depths.begin(), depths.end()), depths.end());
    auto interp = [preserveMissing](const std::vector<double> &xs, const std::vector<float> &ys,
                     double x) -> double {
        if (xs.size() != ys.size() || xs.empty())
            return std::numeric_limits<double>::quiet_NaN();
        if(preserveMissing&&(x<xs.front()||x>xs.back()))return std::numeric_limits<double>::quiet_NaN();
        if (x <= xs.front())
            return ys.front();
        if (x >= xs.back())
            return ys.back();
        const auto it = std::upper_bound(xs.begin(), xs.end(), x);
        const size_t hi = size_t(it - xs.begin());
        if (hi == 0 || hi >= xs.size())
            return std::numeric_limits<double>::quiet_NaN();
        const size_t lo = hi - 1;
        if(x==xs[lo])return ys[lo];
        const double span = xs[hi] - xs[lo];
        if (!(span > 0.0))
            return ys[lo];
        const double f = (x - xs[lo]) / span;
        return double(ys[lo]) + f * (double(ys[hi]) - double(ys[lo]));
    };
    std::vector<paleo::inversion::ReflSpike> spikes;
    double zPrev = std::numeric_limits<double>::quiet_NaN();
    double dPrev = 0.0;
    for (double d : depths) {
        const double dt = interp(ac.first, ac.second, d);
        const double density = interp(den.first, den.second, d);
        if (!(dt > 1e-6) || !(density > 0.0) || !std::isfinite(dt) || !std::isfinite(density)){
            if(preserveMissing)zPrev=std::numeric_limits<double>::quiet_NaN();
            continue;
        }
        const double z = density * (1e6 / dt);
        if (std::isfinite(zPrev)) {
            const double denom = z + zPrev;
            const double r = std::fabs(denom) > 1e-9 ? (z - zPrev) / denom : 0.0;
            const double twt = td.DepthToTwtMs(0.5 * (d + dPrev));
            if (std::isfinite(twt) && std::fabs(r) > 1e-6)
                spikes.push_back({twt, float(r)});
        }
        zPrev = z;
        dPrev = d;
    }
    return spikes;
}


// 采样道头拟合测网仿射 x = ax + bx·il + cx·xl / y = ay + by·il + cy·xl。
// 不用 SegyGeometry 角点——cornerSlot 按中点比较分槽，奇数线数测网的中线
// 道会覆盖真角点（实测 3×3 的 slot3 = (inlMax, xlineMid)），方向 21 在飞
// 不改 segyreader，这里自拟合。规则测网下最小二乘即精确解。
struct SurveyAffine
{
    bool ok = false;
    QString reason;
    double ax = 0, bx = 0, cx = 0;
    double ay = 0, by = 0, cy = 0;
    double inlineMin = 0, inlineMax = 0;
    double xlineMin = 0, xlineMax = 0;
};

SurveyAffine fitSurveyAffine(const QString &path, qint64 traceCount)
{
    SurveyAffine f;
    const int samples = int(std::min<qint64>(48, std::max<qint64>(4, traceCount)));
    std::vector<double> il, xl, x, y;
    for (int k = 0; k < samples; ++k) {
        const qint64 idx = traceCount > 1
                               ? qint64(std::llround(double(k) * double(traceCount - 1) /
                                                     double(samples - 1)))
                               : 0;
        const seismic::SeismicTraceHeaderInfo h =
            seismic::SeismicTaskService::readTraceHeader(path, int(idx));
        if (!h.ok || !(std::fabs(h.cdpX) > 0.0) || !(std::fabs(h.cdpY) > 0.0))
            continue;
        il.push_back(h.inlineNo);
        xl.push_back(h.xlineNo);
        x.push_back(h.cdpX);
        y.push_back(h.cdpY);
    }
    if (int(il.size()) < 4)
    {
        f.reason = QStringLiteral("可用带坐标道头不足 4 个（无法拟合测网仿射）");
        return f;
    }
    // 3 参数最小二乘（法方程 3×3 高斯消元）；il/xl 中心化改病态。
    double mIl = 0, mXl = 0;
    for (size_t i = 0; i < il.size(); ++i)
    {
        mIl += il[i];
        mXl += xl[i];
    }
    mIl /= double(il.size());
    mXl /= double(xl.size());
    auto solve3 = [](std::vector<double> a, std::vector<double> b, double *out) {
        for (int col = 0; col < 3; ++col)
        {
            int piv = col;
            for (int r = col + 1; r < 3; ++r)
                if (std::fabs(a[size_t(r * 3 + col)]) > std::fabs(a[size_t(piv * 3 + col)]))
                    piv = r;
            if (std::fabs(a[size_t(piv * 3 + col)]) < 1e-12)
                return false;
            if (piv != col)
                for (int c = 0; c < 3; ++c)
                    std::swap(a[size_t(piv * 3 + c)], a[size_t(col * 3 + c)]);
            std::swap(b[size_t(piv)], b[size_t(col)]);
            for (int r = col + 1; r < 3; ++r)
            {
                const double fac = a[size_t(r * 3 + col)] / a[size_t(col * 3 + col)];
                for (int c = col; c < 3; ++c)
                    a[size_t(r * 3 + c)] -= fac * a[size_t(col * 3 + c)];
                b[size_t(r)] -= fac * b[size_t(col)];
            }
        }
        for (int r = 2; r >= 0; --r)
        {
            double acc = b[size_t(r)];
            for (int c = r + 1; c < 3; ++c)
                acc -= a[size_t(r * 3 + c)] * out[c];
            out[r] = acc / a[size_t(r * 3 + r)];
        }
        return true;
    };
    double s11 = 0, s12 = 0, s22 = 0, sx1 = 0, sx2 = 0, sy1 = 0, sy2 = 0, mx = 0, my = 0;
    for (size_t i = 0; i < il.size(); ++i)
    {
        il[i] -= mIl;
        xl[i] -= mXl;
        s11 += il[i] * il[i];
        s12 += il[i] * xl[i];
        s22 += xl[i] * xl[i];
        mx += x[i];
        my += y[i];
    }
    mx /= double(x.size());
    my /= double(y.size());
    for (size_t i = 0; i < il.size(); ++i)
    {
        sx1 += il[i] * (x[i] - mx);
        sx2 += xl[i] * (x[i] - mx);
        sy1 += il[i] * (y[i] - my);
        sy2 += xl[i] * (y[i] - my);
    }
    const std::vector<double> nmat = {s11, s12, 0, s12, s22, 0, 0, 0, 1};
    double xcoef[3] = {0, 0, 0};
    double ycoef[3] = {0, 0, 0};
    if (!solve3(nmat, {sx1, sx2, 0}, xcoef) || !solve3(nmat, {sy1, sy2, 0}, ycoef))
    {
        f.reason = QStringLiteral("测网仿射拟合奇异（inline/crossline 线号共线）");
        return f;
    }
    f.bx = xcoef[0];
    f.cx = xcoef[1];
    f.by = ycoef[0];
    f.cy = ycoef[1];
    f.ax = mx - f.bx * mIl - f.cx * mXl;
    f.ay = my - f.by * mIl - f.cy * mXl;
    f.inlineMin = *std::min_element(il.begin(), il.end()) + mIl;
    f.inlineMax = *std::max_element(il.begin(), il.end()) + mIl;
    f.xlineMin = *std::min_element(xl.begin(), xl.end()) + mXl;
    f.xlineMax = *std::max_element(xl.begin(), xl.end()) + mXl;
    f.ok = true;
    return f;
}

// TWT 散样曲线重采样到体时间网格（线性插值，窗外 NaN）。
std::vector<float> resampleToGrid(const std::vector<double> &twt, const std::vector<float> &imp,
                                  double t0Ms, double dtMs, int nS)
{
    std::vector<float> out(size_t(nS), std::numeric_limits<float>::quiet_NaN());
    if (twt.size() != imp.size() || twt.size() < 2 || !std::is_sorted(twt.begin(), twt.end()))
        return out;
    for (int i = 0; i < nS; ++i) {
        const double t = t0Ms + double(i) * dtMs;
        if (t < twt.front() || t > twt.back())
            continue;
        const auto it = std::upper_bound(twt.begin(), twt.end(), t);
        if (it == twt.begin() || it == twt.end())
            continue;
        const size_t hi = size_t(it - twt.begin());
        const size_t lo = hi - 1;
        const double f = (t - twt[lo]) / (twt[hi] - twt[lo]);
        out[size_t(i)] = float(double(imp[lo]) + f * (double(imp[hi]) - double(imp[lo])));
    }
    return out;
}

} // namespace

// ---- 子波作业 ----------------------------------------------------------------

QByteArray InversionWorkflow::waveletJson(const WaveletJob& job) {
    return paleo::inversion::waveletToJson(job.wavelet,QJsonObject::fromVariantMap(job.spatialEvidence));
}

bool InversionWorkflow::prepareWaveletJob(const WaveletJobRequest &req, WaveletJob *job,
                                          QString *error) const
{
    if (!job)
        return setError(error, QStringLiteral("job 为空"));
    job->prepared = false;
    job->ok = false;
    job->error.clear();
    job->spatialEvidence.clear();
    job->req = req;
    if (req.acDepthsM.size() != req.acUsPerM.size() || req.acDepthsM.size() < 2 ||
        req.denDepthsM.size() != req.denValues.size() || req.denDepthsM.size() < 2)
        return setError(error, QStringLiteral("AC/DEN 曲线无效（深度/值等长且 ≥2 采样）"));
    if (req.tdDepthM.size() != req.tdTimeMs.size() || req.tdDepthM.size() < 2)
        return setError(error, QStringLiteral("时深表缺失或无效（反演是时间域运算，缺时深不装懂）"));
    if (req.seismicPath.isEmpty() || !QFile::exists(req.seismicPath))
        return setError(error, QStringLiteral("地震体路径无效: %1").arg(req.seismicPath));
    if (!(req.waveletLengthMs >= 16.0))
        return setError(error, QStringLiteral("子波长度过短（≥16 ms）"));
    if(req.requireTrajectory&&req.trajectory.size()<2)
        return setError(error,QStringLiteral("需要真实沿井轨迹，不能使用井口替代"));
    if(req.requireTrajectory&&req.projectDirectory.isEmpty())
        return setError(error,QStringLiteral("沿井估计需要工区 DataService 来源"));
    if(!req.projectDirectory.isEmpty()){
        const auto valid=[](const std::vector<double>& axis){
            for(size_t i=0;i<axis.size();++i)if(!std::isfinite(axis[i])||(i&&axis[i]<=axis[i-1]))return false;return true;
        };
        if(!valid(req.acDepthsM)||!valid(req.denDepthsM)||!valid(req.tdDepthM)||!valid(req.tdTimeMs))
            return setError(error,QStringLiteral("沿井子波输入需要有限且严格递增的 MD/TWT 轴"));
    }

    seismic::TimeDepthModel td;
    std::vector<seismic::TdPoint> points;
    points.reserve(req.tdDepthM.size());
    for (size_t i = 0; i < req.tdDepthM.size(); ++i)
        points.push_back({req.tdDepthM[i], req.tdTimeMs[i]});
    td.setPoints(points);

    job->spikes = reflectivitySpikes(req.acDepthsM, req.acUsPerM, req.denDepthsM, req.denValues, td,!req.projectDirectory.isEmpty());
    if (job->spikes.size() < 2)
        return setError(error, QStringLiteral("反射系数尖峰不足 2 个（曲线/时深配合无法定子波）"));
    job->prepared = true;
    return true;
}

bool InversionWorkflow::computeWaveletJob(WaveletJob *job, const std::function<bool()> &cancelled,
                                          const std::function<void(double)> &progress) const
{
    if (!job)
        return false;
    job->ok = false;
    job->error.clear();
    if (!job->prepared)
        return setError(&job->error, QStringLiteral("子波作业未 prepare"));
    if (cancelled && cancelled())
        return setError(&job->error, QStringLiteral("已取消"));
    if (progress) progress(0.1);

    if(!job->req.projectDirectory.isEmpty())return computeRegisteredWavelet(job,cancelled,progress);
    if(double(QFileInfo(job->req.seismicPath).size())>kInversionMaxPeakBytes/3.)
        return setError(&job->error,QStringLiteral("外部地震文件超过旧读口预算，请先登记到工区 DataService 沿井取样"));

    SegyReader reader;
    QString openErr;
    if (!reader.open(job->req.seismicPath, &openErr))
        return setError(&job->error, QStringLiteral("打开地震体失败: %1").arg(openErr));
    if (progress)
        progress(0.4);

    // 测网仿射（采样道头拟合）：井位 → 连续 (IL, XL) 线号解 → 就近线。
    const SurveyAffine aff = fitSurveyAffine(job->req.seismicPath, reader.traceCount());
    if (!aff.ok)
        return setError(&job->error, aff.reason);
    const double det = aff.bx * aff.cy - aff.by * aff.cx;
    if (std::fabs(det) < 1e-12)
        return setError(&job->error, QStringLiteral("测网几何退化 det=%1 bx=%2 by=%3 cx=%4 cy=%5 n=%6").arg(det).arg(aff.bx).arg(aff.by).arg(aff.cx).arg(aff.cy).arg(aff.inlineMin));
    const double dx = job->req.wellX - aff.ax;
    const double dy = job->req.wellY - aff.ay;
    const double ilF = (dx * aff.cy - dy * aff.cx) / det;
    const double xlF = (aff.bx * dy - aff.by * dx) / det;
    const qint32 ilClamped = qint32(std::clamp(std::llround(ilF),
                                               qint64(qint32(aff.inlineMin)),
                                               qint64(qint32(aff.inlineMax))));
    const qint32 xlClamped = qint32(std::clamp(std::llround(xlF),
                                               qint64(qint32(aff.xlineMin)),
                                               qint64(qint32(aff.xlineMax))));
    job->nearestTraceNote = QStringLiteral("井旁道 inline %1 / crossline %2（井位连续解 IL %3 XL %4）")
                                .arg(ilClamped)
                                .arg(xlClamped)
                                .arg(ilF, 0, 'f', 1)
                                .arg(xlF, 0, 'f', 1);

    QVector<SegyTrace> line;
    QString lineErr;
    if (!reader.readInline(ilClamped, &line, &lineErr) || line.isEmpty())
        return setError(&job->error, QStringLiteral("读取井旁测线失败: %1").arg(lineErr));
    const SegyTrace *best = nullptr;
    for (const SegyTrace &t : line) {
        if (!best || std::abs(t.xlineNo - xlClamped) < std::abs(best->xlineNo - xlClamped))
            best = &t;
    }
    if (!best)
        return setError(&job->error, QStringLiteral("井旁测线无道"));
    if (progress)
        progress(0.7);

    const double dtMs = best->sampleIntervalUs > 0 ? best->sampleIntervalUs / 1000.0
                                                   : reader.sampleIntervalUs() / 1000.0;
    const double t0Ms = std::isfinite(best->startTimeMs) ? best->startTimeMs : 0.0;
    const int wlSamples = std::max(3, int(std::lround(job->req.waveletLengthMs / dtMs)) | 1);
    const paleo::inversion::WaveletExtractResult r = paleo::inversion::extractWavelet(
        best->samples.constData(), best->samples.size(), t0Ms, dtMs,
        job->spikes.data(), int(job->spikes.size()), -0.5 * (wlSamples - 1) * dtMs, wlSamples,
        WaveletExtractOptions{});
    if (!r.ok)
        return setError(&job->error, QStringLiteral("子波提取失败: %1")
                                         .arg(QString::fromStdString(r.reason)));
    job->wavelet = r.wavelet;
    job->fitCorrelation = r.fitCorrelation;
    job->ok = true;
    if (progress)
        progress(1.0);
    return true;
}

QString InversionWorkflow::publishWaveletJob(const WaveletJob &job, DerivedAssetRegistrar &registrar,
                                             QString *error) const
{
    if (!job.ok) {
        setError(error, job.error.isEmpty() ? QStringLiteral("子波作业未成功") : job.error);
        return QString();
    }
    if (!registrar.isBound()) {
        setError(error, QStringLiteral("派生产物登记未绑定 catalog"));
        return QString();
    }

    const QString name = job.req.displayName.isEmpty()
                             ? QStringLiteral("子波·%1").arg(job.req.wellId)
                             : job.req.displayName;
    QString stageErr;
    const DerivedStaging staging =
        registrar.stage(QStringLiteral("wavelet"), name, QStringLiteral("wavelet.json"), &stageErr);
    if (!staging.isValid()) {
        setError(error, stageErr);
        return QString();
    }

    QVariantMap extra=job.spatialEvidence;
    extra.insert(QStringLiteral("wellId"), job.req.wellId);
    extra.insert(QStringLiteral("method"), QStringLiteral("wiener-ls"));
    extra.insert(QStringLiteral("fitCorrelation"), job.fitCorrelation);
    extra.insert(QStringLiteral("dominantFreqHz"), job.wavelet.dominantFreqHz());
    extra.insert(QStringLiteral("sampleIntervalMs"), job.wavelet.sampleIntervalMs);
    extra.insert(QStringLiteral("t0Ms"), job.wavelet.t0Ms);
    extra.insert(QStringLiteral("amplitudeScale"), job.wavelet.amplitudeScale);
    extra.insert(QStringLiteral("lengthSamples"), job.wavelet.sampleCount());
    extra.insert(QStringLiteral("spikeCount"), int(job.spikes.size()));
    extra.insert(QStringLiteral("sourceSeismic"), job.req.seismicPath);
    extra.insert(QStringLiteral("nearestTrace"), job.nearestTraceNote);
    const QByteArray body = paleo::inversion::waveletToJson(job.wavelet, QJsonObject::fromVariantMap(job.spatialEvidence));
    QFile file(staging.absolutePath);
    if (!file.open(QIODevice::WriteOnly)) {
        setError(error, QStringLiteral("wavelet.json 写入失败: %1").arg(staging.absolutePath));
        return QString();
    }
    const qint64 wrote = file.write(body);
    const bool writeOk = wrote == static_cast<qint64>(body.size());
    // close() 成功会清掉 error()，flush 失败必须在 close 前记下（同属性体）。
    const bool flushOk = writeOk && file.flush();
    file.close();
    if (!writeOk || !flushOk || file.error() != QFileDevice::NoError) {
        setError(error, QStringLiteral("wavelet.json 写入失败: %1").arg(staging.absolutePath));
        return QString();
    }

    const QStringList parents = job.req.parentVersionId.isEmpty()
                                    ? QStringList()
                                    : QStringList{job.req.parentVersionId};
    const QString source = job.req.sourceUri.isEmpty()
                               ? QStringLiteral("wavelet:%1").arg(job.req.wellId)
                               : job.req.sourceUri;
    QString commitErr;
    if (!registrar.commit(staging, parents, source, extra, &commitErr)) {
        setError(error, commitErr);
        return QString();
    }
    return staging.versionId;
}

// ---- 体反演作业 --------------------------------------------------------------

bool InversionWorkflow::prepareInversionJob(const InversionJobRequest &req, InversionJob *job,
                                            QString *error) const
{
    if (!job)
        return setError(error, QStringLiteral("job 为空"));
    job->prepared = false;
    job->ok = false;
    job->error.clear();
    job->spatialEvidence.clear();
    job->req = req;
    job->dataServiceSource = false;
    job->hasLowFreq=false;job->lowFreq={};
    if (req.method != QStringLiteral("bandlimited") && req.method != QStringLiteral("sparse"))
        return setError(error, QStringLiteral("method 必须为 bandlimited 或 sparse"));
    if (req.seismicPath.isEmpty() || !QFile::exists(req.seismicPath))
        return setError(error, QStringLiteral("地震体路径无效: %1").arg(req.seismicPath));
    if (!(req.lowCutHz > 0.0))
        return setError(error, QStringLiteral("lowCutHz 必须 > 0"));
    if (req.maxThreads < 0)
        return setError(error, QStringLiteral("maxThreads 必须 >= 0"));

    paleo::inversion::Wavelet wavelet = req.wavelet;
    if (!req.hasWaveletValue) {
        if (req.waveletPath.isEmpty() || !QFile::exists(req.waveletPath))
            return setError(error,
                            QStringLiteral("子波文件无效: %1（先提取子波，不留暗兜底）")
                                .arg(req.waveletPath));
        QFile f(req.waveletPath);
        if (!f.open(QIODevice::ReadOnly))
            return setError(error, QStringLiteral("子波文件不可读: %1").arg(req.waveletPath));
        QString jsonErr;
        if (!paleo::inversion::waveletFromJson(f.readAll(), &wavelet, nullptr, &jsonErr))
            return setError(error, QStringLiteral("子波文件解析失败: %1").arg(jsonErr));
    }
    if (wavelet.isEmpty())
        return setError(error, QStringLiteral("子波为空"));

    if(!req.projectDirectory.isEmpty())return prepareRegisteredInversion(req,wavelet,job,error);
    // Even without candidate wells, a registered native volume must never fall
    // through to the legacy whole-file SegyReader allocation.
    paleo::SeismicDataAccess registered;
    if(!registered.open(req.seismicPath,error))return false;
    if(registered.registered()){
        auto resolved=req;resolved.projectDirectory=registered.projectDirectory();
        paleo::data::SeismicVolume volume;std::string detail;
        if(!registered.volume(volume,detail))return setError(error,QString::fromStdString(detail));
        resolved.timeReference=QString::fromStdString(volume.sampling.timeReference);job->req=resolved;
        return prepareRegisteredInversion(resolved,wavelet,job,error);
    }
    for(const auto& well:req.lowFreqWells)if(well.requireTrajectory)
        return setError(error,QStringLiteral("空间井约束需要工区 DataService 反演"));
    const QFileInfo externalSource(req.seismicPath);
    if(double(externalSource.size())>kInversionMaxPeakBytes/3.)
        return setError(error,QStringLiteral("外部地震文件超过旧读口预算，请先登记到工区 DataService 流式反演"));

    job->spatialEvidence.insert(QStringLiteral("sourceBytes"), externalSource.size());
    job->spatialEvidence.insert(QStringLiteral("sourceModifiedMs"), externalSource.lastModified().toMSecsSinceEpoch());
    SegyReader reader;
    QString openErr;
    if (!reader.open(req.seismicPath, &openErr))
        return setError(error, QStringLiteral("打开地震体失败: %1").arg(openErr));
    const QVector<qint32> ils = reader.inlineNumbers();
    const QVector<qint32> xls = reader.crosslineNumbers();
    job->nIl = ils.size();
    job->nXl = xls.size();
    job->nS = reader.samplesPerTrace();
    job->dtMs = reader.sampleIntervalUs() / 1000.0;
    const SegyGeometry g = reader.geometry();
    job->spatialEvidence.insert(QStringLiteral("sourceCorners"), surveyCorners(g));
    job->t0Ms = g.startTimeMs;
    job->inlineMin = ils.isEmpty() ? 0 : ils.front();
    job->inlineStep = regularAxisStep(ils);
    job->xlineMin = xls.isEmpty() ? 0 : xls.front();
    job->xlineStep = regularAxisStep(xls);
    if (job->nIl < 1 || job->nXl < 1 || job->nS < 16 || !(job->dtMs > 0.0))
        return setError(error, QStringLiteral("地震体网格无效（IL/XL/采样轴）"));
    // PW-144：体头与低频网格都按 min + idx*step 定位；线号不等距（抽稀/缺线）
    // 时第一个缺口之后的坐标全错——如实拒绝，不静默错位。
    for (int i = 2; i < ils.size(); ++i)
        if (qint64(ils.at(i)) - ils.at(i - 1) != job->inlineStep)
            return setError(error, QStringLiteral("主测线号不等距（%1→%2，步长应为 %3），暂不支持不规则测网")
                                       .arg(ils.at(i - 1)).arg(ils.at(i)).arg(job->inlineStep));
    for (int j = 2; j < xls.size(); ++j)
        if (qint64(xls.at(j)) - xls.at(j - 1) != job->xlineStep)
            return setError(error, QStringLiteral("联络测线号不等距（%1→%2，步长应为 %3），暂不支持不规则测网")
                                       .arg(xls.at(j - 1)).arg(xls.at(j)).arg(job->xlineStep));
    if (job->inlineStep == 0 || job->xlineStep == 0)
        return setError(error, QStringLiteral("测线号步长超出支持范围"));
    // PW-024：内存闸门。峰值 ≈ 全部输入道 + 输出体 + 落盘 blob（输入道在写 blob
    // 前释放，故按 2 份体计），超过上限直接拒绝而不是被 OOM 杀进程。
    {
        const double cells = double(job->nIl) * double(job->nXl) * double(job->nS);
        const double peakBytes = cells * sizeof(float) * 2.0 + double(reader.traceCount()) * job->nS * sizeof(float);
        const double limit = kInversionMaxPeakBytes;
        if (peakBytes > limit)
            return setError(error, QStringLiteral("地震体过大：反演预计峰值内存 %1 GiB，超过上限 %2 GiB（请先裁剪工区/时窗）")
                                       .arg(peakBytes / double(1ull << 30), 0, 'f', 1)
                                       .arg(limit / double(1ull << 30), 0, 'f', 1));
    }
    if (std::fabs(wavelet.sampleIntervalMs - job->dtMs) > 1e-9)
        return setError(error, QStringLiteral("子波采样间隔 %1 ms 与体 %2 ms 不一致（先重采样子波）")
                                   .arg(wavelet.sampleIntervalMs)
                                   .arg(job->dtMs));
    job->wavelet = wavelet;

    // 低频模型（井曲线重采样到体网格；无井 → 带限口径，如实记）。
    job->hasLowFreq = !req.lowFreqWells.empty();
    if (job->hasLowFreq) {
        LowFreqModelInput in;
        in.t0Ms = job->t0Ms;
        in.dtMs = job->dtMs;
        in.nIl = job->nIl;
        in.nXl = job->nXl;
        in.nS = job->nS;
        const SurveyAffine aff = fitSurveyAffine(req.seismicPath, reader.traceCount());
        if (!aff.ok)
            return setError(error, aff.reason);
        // 仿射系数是每单位线号的；网格步是每索引步（线号步长乘回），
        // 原点取 (inlineMin, xlineMin) 格心的坐标。
        in.originX = aff.ax + aff.bx * job->inlineMin + aff.cx * job->xlineMin;
        in.originY = aff.ay + aff.by * job->inlineMin + aff.cy * job->xlineMin;
        in.ilStepX = aff.bx * job->inlineStep;
        in.ilStepY = aff.by * job->inlineStep;
        in.xlStepX = aff.cx * job->xlineStep;
        in.xlStepY = aff.cy * job->xlineStep;
        in.lowCutHz = req.lowCutHz;
        for (const LowFreqWellInput &w : req.lowFreqWells) {
            LowFreqWellTrace t;
            t.x = w.x;
            t.y = w.y;
            t.impedance = resampleToGrid(w.twtMs, w.impedance, job->t0Ms, job->dtMs, job->nS);
            in.wells.push_back(std::move(t));
        }
        in.horizons = req.horizons;
        const auto built = paleo::inversion::lowFreqImpedance(in);
        if (!built.ok)
            return setError(error, QStringLiteral("低频模型构建失败: %1")
                                       .arg(QString::fromStdString(built.reason)));
        job->lowFreq = built;
    }
    job->prepared = true;
    return true;
}

bool InversionWorkflow::computeInversionJob(InversionJob *job,
                                            const std::function<bool()> &cancelled,
                                            const std::function<void(double)> &progress,
                                            QThreadPool *workerPool) const
{
    if (!job)
        return false;
    // A completed volume belongs to its publishing caller. This run only owns its new scratch directory.
    job->tempVolumePath.clear();
    job->processedTraces = job->failedTraces = job->decodeFailedTraces = 0;
    job->meanResidualEnergyRatio = job->meanLowFreqVarianceFraction = 0.0;
    job->spatialEvidence.remove(QStringLiteral("firstTraceFailure"));
    job->ok = false;
    job->error.clear();
    if (!job->prepared)
        return setError(&job->error, QStringLiteral("反演作业未 prepare"));
    if (cancelled && cancelled())
        return setError(&job->error, QStringLiteral("已取消"));
    // 生产 worker 由 PaleoTaskService 标记所属池；显式参数优先（测试/诊断可给
    // 本地池）。两路反演都只能借这一个池，池外/无池调用自然本地退化。
    QThreadPool *parallelPool = workerPool ? workerPool : paleo::tasks::currentWorkerPool();
    if(job->dataServiceSource)return computeRegisteredInversion(job,parallelPool,cancelled,progress);

    const auto sourceChanged = QStringLiteral("地震来源或网格在准备后发生变化，请重新准备反演");
    if (!externalSourceMatches(*job))
        return setError(&job->error, sourceChanged);
    SegyReader reader;
    QString openErr;
    SegyOptions options;
    options.cancel = cancelled;
    if (!reader.open(job->req.seismicPath, &openErr, &options))
        return setError(&job->error, QStringLiteral("打开地震体失败: %1").arg(openErr));
    const auto ils = reader.inlineNumbers();
    const auto xls = reader.crosslineNumbers();
    if (!axisMatchesPrepared(ils, job->nIl, job->inlineMin, job->inlineStep) ||
        !axisMatchesPrepared(xls, job->nXl, job->xlineMin, job->xlineStep) ||
        reader.samplesPerTrace() != job->nS || reader.sampleIntervalUs() / 1000.0 != job->dtMs ||
        reader.geometry().startTimeMs != job->t0Ms ||
        surveyCorners(reader.geometry()) != job->spatialEvidence.value(QStringLiteral("sourceCorners")).toList())
        return setError(&job->error, sourceChanged);
    SegyReadReport readReport; QVector<SegyTrace> traces = reader.traces(&options, &readReport);
    if (cancelled && cancelled())
        return setError(&job->error, QStringLiteral("已取消"));
    if (!externalSourceMatches(*job))
        return setError(&job->error, sourceChanged);
    const int decodeFailedTraces = static_cast<int>(readReport.failedTraceOffsets.size()); // 解码丢道计入失败（WF-08-F01）
    if (traces.isEmpty() && decodeFailedTraces == 0)
        return setError(&job->error, QStringLiteral("地震体无道"));
    if (progress)
        progress(0.1);

    QHash<qint32, int> ilToIdx;
    QHash<qint32, int> xlToIdx;
    for (int i = 0; i < ils.size(); ++i) ilToIdx.insert(ils.at(i), i);
    for (int j = 0; j < xls.size(); ++j) xlToIdx.insert(xls.at(j), j);

    const int nIl = job->nIl;
    const int nXl = job->nXl;
    const int nS = job->nS;
    const bool sparse = job->req.method == QStringLiteral("sparse");
    std::vector<float> volume(size_t(nIl) * size_t(nXl) * size_t(nS),
                              std::numeric_limits<float>::quiet_NaN());

    // PW-143：同一 (IL,XL) 的重复道（合并后的 SEG-Y 常见）会让两个线程并发写
    // 同一输出切片（数据竞争）。分块前去重：每格只取第一条，重复数如实入头。
    std::vector<int> work;
    work.reserve(size_t(traces.size()));
    int duplicateTraces = 0;
    {
        QSet<qint64> seenCells;
        for (int ti = 0; ti < traces.size(); ++ti) {
            const int ilIdx = ilToIdx.value(traces.at(ti).lineNo, -1);
            const int xlIdx = xlToIdx.value(traces.at(ti).xlineNo, -1);
            if (ilIdx >= 0 && xlIdx >= 0) {
                const qint64 cell = qint64(ilIdx) * nXl + xlIdx;
                if (seenCells.contains(cell)) {
                    ++duplicateTraces;
                    continue;
                }
                seenCells.insert(cell);
            }
            work.push_back(ti);
        }
    }

    std::atomic<int> done{0};
    std::atomic<int> failed{0};
    std::atomic<bool> aborted{false};
    std::mutex progressMutex;
    const int total = int(work.size());
    const int idealThreads = QThread::idealThreadCount();
    const int autoWorkers = std::max(1, std::min(4, idealThreads > 0 ? idealThreads : 4));
    // review M3：显式 maxThreads 也夹到硬件并发（未知时按 4）。#976 后它只是
    // parallelFor 分区/借调 lane 上限：池忙时调用线程兜底，绝不裸开侧线程。
    const int hwCap = std::max(1, std::min(64, idealThreads > 0 ? idealThreads : 4));
    const int maxWorkers = job->req.maxThreads > 0
                               ? std::min(hwCap, job->req.maxThreads)
                               : autoWorkers;

    // 分区局部聚合（parallelFor 返回后合并），避免跨 lane 浮点累加竞态。part 是
    // 固定分区号而不是线程号；哪条 lane 执行该分区不影响统计分组顺序。
    std::vector<double> sumStat(size_t(maxWorkers), 0.0);
    std::vector<QString> firstFailures(static_cast<size_t>(maxWorkers));
    auto invertRange = [&](int part, int t0i, int t1i) {
        std::vector<float> lowScratch;
        for (int ti = t0i; ti < t1i && !aborted.load(std::memory_order_relaxed); ++ti) {
            if (cancelled && cancelled()) {
                aborted.store(true, std::memory_order_relaxed);
                return;
            }
            const SegyTrace &tr = traces.at(work[size_t(ti)]);
            const int ilIdx = ilToIdx.value(tr.lineNo, -1);
            const int xlIdx = xlToIdx.value(tr.xlineNo, -1);
            QString failure;
            bool ok = false;
            // #1393：道头轴 ≠ 作业时间轴的道按失败计——异轴道不得当成功（子波路径同口径）。
            const bool axisBad=(tr.sampleIntervalUs>0&&std::fabs(double(tr.sampleIntervalUs)/1000.0-job->dtMs)>1e-6)
                ||(std::isfinite(tr.startTimeMs)&&std::fabs(tr.startTimeMs-job->t0Ms)>1e-6);
            if(axisBad)failure=QStringLiteral("道头延迟/采样间隔与作业时间轴不一致");else if (ilIdx >= 0 && ilIdx < nIl && xlIdx >= 0 && xlIdx < nXl && tr.samples.size() >= nS) {
                float *dst = volume.data() + (size_t(ilIdx) * size_t(nXl) + size_t(xlIdx)) * size_t(nS);
                double statistic = 0.0;
                ok = invertImpedanceTrace(*job, ilIdx, xlIdx, tr.samples.constData(), lowScratch,
                                          dst, statistic, failure);
                if (ok)
                    sumStat[size_t(part)] += statistic;
            }
            if (!ok) {
                failed.fetch_add(1, std::memory_order_relaxed);
                auto &first = firstFailures[size_t(part)];
                if (first.isEmpty())
                    first = failure.isEmpty() ? QStringLiteral("地震道长度或网格索引不符") : failure;
            }
            const int d = done.fetch_add(1, std::memory_order_relaxed) + 1;
            if (progress && (d % 64 == 0 || d == total)) {
                std::lock_guard<std::mutex> lock(progressMutex);
                progress(0.1 + 0.85 * double(d) / double(total));
            }
        }
    };

    // parallelFor 自己等待所有已借 lane，并把 lane/借调异常在调用线程重抛；
    // 这里沿用旧裸线程栈的口径，把首个异常转成作业失败而不是让进程 terminate。
    try {
        paleo::tasks::parallelFor(parallelPool, total, maxWorkers, invertRange);
    } catch (const std::exception &e) {
        return setError(&job->error, QStringLiteral("反演工作线程异常：%1")
                                         .arg(QString::fromLocal8Bit(e.what())));
    } catch (...) {
        return setError(&job->error, QStringLiteral("反演工作线程异常：未知异常"));
    }
    for (double v : sumStat) {
        if (sparse)
            job->meanResidualEnergyRatio += v;
        else
            job->meanLowFreqVarianceFraction += v;
    }
    if (aborted.load())
        return setError(&job->error, QStringLiteral("已取消"));
    if (progress) progress(0.97);
    if (cancelled && cancelled())
        return setError(&job->error, QStringLiteral("已取消"));
    // PW-024：输入道不再需要，写 blob 前释放（峰值从 3 份降到 2 份体）。
    traces = QVector<SegyTrace>();

    job->decodeFailedTraces = decodeFailedTraces; job->processedTraces = done.load() + decodeFailedTraces; job->failedTraces = failed.load() + decodeFailedTraces;
    const auto first = std::find_if(firstFailures.begin(), firstFailures.end(),
                                    [](const QString &message) { return !message.isEmpty(); });
    if (first != firstFailures.end())
        job->spatialEvidence.insert(QStringLiteral("firstTraceFailure"), *first);
    const int succeeded = job->processedTraces - job->failedTraces;
    if (succeeded == 0)
        return setError(&job->error, QStringLiteral("%1 道均未产生有效阻抗：%2").arg(job->processedTraces)
                                     .arg(job->spatialEvidence.value(QStringLiteral("firstTraceFailure")).toString()));
    if (sparse)
        job->meanResidualEnergyRatio /= double(succeeded);
    else
        job->meanLowFreqVarianceFraction /= double(succeeded);

    // 体头 + 临时落盘（发布时经 commitExternal 拷进受管目录）。
    QJsonObject header;
    header.insert(QStringLiteral("nIl"), nIl);
    header.insert(QStringLiteral("nXl"), nXl);
    header.insert(QStringLiteral("nS"), nS);
    header.insert(QStringLiteral("t0Ms"), job->t0Ms);
    header.insert(QStringLiteral("dtMs"), job->dtMs);
    header.insert(QStringLiteral("inlineMin"), double(job->inlineMin));
    header.insert(QStringLiteral("inlineStep"), double(job->inlineStep));
    header.insert(QStringLiteral("xlineMin"), double(job->xlineMin));
    header.insert(QStringLiteral("xlineStep"), double(job->xlineStep));
    header.insert(QStringLiteral("method"), job->req.method);
    header.insert(QStringLiteral("lowCutHz"), job->req.lowCutHz);
    header.insert(QStringLiteral("hasLowFreq"), job->hasLowFreq);
    header.insert(QStringLiteral("lowFreqLayersUsed"), job->lowFreq.layersUsed);
    header.insert(QStringLiteral("waveletDominantHz"), job->wavelet.dominantFreqHz());
    // 振幅标定口径（#141）：子波资产自带 amplitudeScale 时反演按其把道振幅换成
    // 反射系数；旧资产/解析子波无标定，结果如实标 amplitudeCalibrated=false。
    header.insert(QStringLiteral("amplitudeCalibrated"), job->wavelet.amplitudeScale > 0.0);
    header.insert(QStringLiteral("amplitudeScale"),
                  job->wavelet.amplitudeScale > 0.0 ? job->wavelet.amplitudeScale : 1.0);
    header.insert(QStringLiteral("failedTraces"), job->failedTraces); header.insert(QStringLiteral("decodeFailedTraces"), job->decodeFailedTraces);
    header.insert(QStringLiteral("duplicateTraces"), duplicateTraces); // PW-143
    header.insert(QStringLiteral("sourceSeismic"), job->req.seismicPath);
    header.insert(QStringLiteral("frequencyBand"),
                  QStringLiteral("低频模型 0–%1Hz + 地震带限（不含带外高频，如实口径）")
                      .arg(job->req.lowCutHz));
    if (sparse) {
        header.insert(QStringLiteral("lambdaUsed"), job->req.lambda);
        header.insert(QStringLiteral("maxIterations"), job->req.maxIterations);
    }

    auto scratch = paleo::managedpath::temporaryDirectory(job->req.projectDirectory, QStringLiteral("paleo-inv"));
    if (!scratch) return setError(&job->error, QStringLiteral("反演暂存目录创建失败"));
    const QString outputPath = scratch->filePath(QStringLiteral("impedance.iimp"));
    QFile out(outputPath);
    if (!out.open(QIODevice::WriteOnly))
        return setError(&job->error, QStringLiteral("临时体写入失败: %1").arg(outputPath));
    const QByteArray blob = paleo::inversion::writeImpedanceVolumeBlob(volume, header);
    if (out.write(blob) != blob.size() || !out.flush())
        return setError(&job->error, QStringLiteral("临时体写入不完整"));
    out.close();
    if (cancelled && cancelled())
        return setError(&job->error, QStringLiteral("已取消"));
    if (!externalSourceMatches(*job))
        return setError(&job->error, sourceChanged);
    scratch->setAutoRemove(false); // publishing owns the completed volume

    job->tempVolumePath = outputPath;
    job->ok = true;
    if (progress)
        progress(1.0);
    return true;
}

InversionWorkflow::PublishResult InversionWorkflow::publishInversionJob(
    const InversionJob &job, DerivedAssetRegistrar &registrar, QString *error) const
{
    PublishResult result;
    if (!job.ok)
    {
        result.error = job.error.isEmpty() ? QStringLiteral("反演作业未成功") : job.error;
        setError(error, result.error);
        return result;
    }
    if (!registrar.isBound())
    {
        result.error = QStringLiteral("派生产物登记未绑定 catalog");
        setError(error, result.error);
        return result;
    }
    // #976：prepare 时记下的工程目录与登记器当前目录不一致，说明结果要写进另一个工程。
    if (!job.req.projectDirectory.isEmpty() &&
        QDir::cleanPath(job.req.projectDirectory) != QDir::cleanPath(registrar.projectDir()))
    {
        result.error = QStringLiteral("工程已切换，旧反演结果已丢弃");
        setError(error, result.error);
        return result;
    }
    const QString name = job.req.displayName.isEmpty()
                             ? QStringLiteral("波阻抗体·%1").arg(job.req.method)
                             : job.req.displayName;
    QString stageErr;
    const DerivedStaging staging = registrar.stage(
        QStringLiteral("impedance_volume"), name, QStringLiteral("impedance.iimp"), &stageErr);
    if (!staging.isValid())
    {
        result.error = stageErr;
        setError(error, result.error);
        return result;
    }

    if (!paleo::inversion::readImpedanceVolumeHeader(job.tempVolumePath, &result.volumeHeader, &result.error)) {
        setError(error, result.error); return result;
    }
    const QStringList parents = registrar.parentVersionIdsFor(job.req.parentPaths);
    QVariantMap extra=job.spatialEvidence;
    extra.insert(QStringLiteral("provenance_schema_version"), 1);
    extra.insert(QStringLiteral("method"), job.req.method);
    extra.insert(QStringLiteral("lowCutHz"), job.req.lowCutHz);
    extra.insert(QStringLiteral("hasLowFreq"), job.hasLowFreq);
    extra.insert(QStringLiteral("lowFreqLayersUsed"), job.lowFreq.layersUsed);
    extra.insert(QStringLiteral("nIl"), job.nIl);
    extra.insert(QStringLiteral("nXl"), job.nXl);
    extra.insert(QStringLiteral("nS"), job.nS);
    extra.insert(QStringLiteral("t0Ms"), job.t0Ms);
    extra.insert(QStringLiteral("dtMs"), job.dtMs);
    extra.insert(QStringLiteral("inlineMin"), double(job.inlineMin));
    extra.insert(QStringLiteral("inlineStep"), double(job.inlineStep));
    extra.insert(QStringLiteral("xlineMin"), double(job.xlineMin));
    extra.insert(QStringLiteral("xlineStep"), double(job.xlineStep));
    extra.insert(QStringLiteral("processedTraces"), job.processedTraces);
    extra.insert(QStringLiteral("failedTraces"), job.failedTraces);
    extra.insert(QStringLiteral("decodeFailedTraces"), job.decodeFailedTraces);
    extra.insert(QStringLiteral("waveletDominantHz"), job.wavelet.dominantFreqHz());
    extra.insert(QStringLiteral("frequencyBand"),
                 QStringLiteral("低频模型 0–%1Hz + 地震带限（不含带外高频，如实口径）")
                     .arg(job.req.lowCutHz));
    if (job.req.method == QStringLiteral("sparse"))
    {
        extra.insert(QStringLiteral("lambdaUsed"), job.req.lambda);
        extra.insert(QStringLiteral("maxIterations"), job.req.maxIterations);
        extra.insert(QStringLiteral("meanResidualEnergyRatio"), job.meanResidualEnergyRatio);
    }
    else
    {
        extra.insert(QStringLiteral("meanLowFreqVarianceFraction"), job.meanLowFreqVarianceFraction);
    }
    const QString source = job.req.sourceUri.isEmpty()
                               ? QStringLiteral("inversion:%1").arg(job.req.seismicPath)
                               : job.req.sourceUri;
    QString commitErr;
    if (!registrar.commitExternal(staging, job.tempVolumePath, parents, source, extra, &commitErr))
    {
        result.error = commitErr;
        setError(error, result.error);
        return result;
    }
    result.ok = true;
    result.versionId = staging.versionId;
    result.relativePath = staging.relativePath;
    return result;
}

void InversionWorkflow::reclaimTempVolume(const QString &tempVolumePath)
{
    // C-4（full-audit-20261021）：受管发布（commitExternal 拷贝进工程）后/
    // 失败收尾时由编排方调用——目录名只认 paleo-inv- 前缀（computeInversionJob
    // 的生成口径），防误删。
    if (tempVolumePath.isEmpty())
        return;
    const QFileInfo info(tempVolumePath);
    if (!info.dir().dirName().startsWith(QStringLiteral("paleo-inv-")))
        return;
    QDir(info.dir()).removeRecursively();
}

} // namespace paleo::inv
