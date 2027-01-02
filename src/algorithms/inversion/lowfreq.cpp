// 层：数据
#include "lowfreq.h"
#include "inversion_internal.h"

// 低频模型实现。IDW 为 inversion 内薄实现（井距 0 精确命中、无半径截断）；
// 不复用 singlefactor 的 PreparedInput/autos 面——那套携带单因子参数语义，
// 会把反演测试耦合到因子夹具（轮0 口径，见 ledger）。

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

namespace paleo::inversion
{

// 中心移动平均：见 lowfreq.h 注释（lowCut 频段语义的公共低通核）。
void lowCutMovingAverage(const float *x, int n, int half, float *out)
{
  for (int i = 0; i < n; ++i)
  {
    const int lo = std::max(0, i - half);
    const int hi = std::min(n - 1, i + half);
    double sum = 0.0;
    int cnt = 0;
    for (int k = lo; k <= hi; ++k)
    {
      if (std::isfinite(x[k]))
      {
        sum += double(x[k]);
        ++cnt;
      }
    }
    out[i] = cnt > 0 ? float(sum / double(cnt)) : kNan;
  }
}

namespace
{

bool movingCell(const LowFreqModelInput& in,double x,double y,int* il,int* xl){
  if(!std::isfinite(x)||!std::isfinite(y))return false;
  const double dx=x-in.originX,dy=y-in.originY;
  const double det=in.ilStepX*in.xlStepY-in.ilStepY*in.xlStepX;
  if(!std::isfinite(det))return false;
  double a=0,b=0;
  if(std::abs(det)>1e-12){a=(dx*in.xlStepY-dy*in.xlStepX)/det;b=(in.ilStepX*dy-in.ilStepY*dx)/det;}
  else {
    const bool alongInline=in.nIl>1;const double vx=alongInline?in.ilStepX:in.xlStepX,vy=alongInline?in.ilStepY:in.xlStepY;
    const double length2=vx*vx+vy*vy;
    if(length2<=1e-12){if(std::hypot(dx,dy)>1e-6)return false;}
    else {const double f=(dx*vx+dy*vy)/length2;if(std::abs(dx*vy-dy*vx)>length2*.5)return false;if(alongInline)a=f;else b=f;}
  }
  if(!std::isfinite(a)||!std::isfinite(b))return false;
  if(a<-.5||a>in.nIl-.5||b<-.5||b>in.nXl-.5)return false;
  *il=std::clamp(int(std::llround(a)),0,in.nIl-1);*xl=std::clamp(int(std::llround(b)),0,in.nXl-1);return true;
}

double cellCenterX(const LowFreqModelInput &in, int il, int xl)
{
  return in.originX + double(il) * in.ilStepX + double(xl) * in.xlStepX;
}

double cellCenterY(const LowFreqModelInput &in, int il, int xl)
{
  return in.originY + double(il) * in.ilStepY + double(xl) * in.xlStepY;
}

// 离格中心最近的格：非退化仿射用逆变换取整 + 3×3 邻域精查（O(1)），
// 退化（行列共线/单行单列）退回一维投影或逐格扫描。
int safeClampGridIndex(double v, int count)
{
  if (!std::isfinite(v) || count <= 1)
    return 0;
  const double clamped = std::clamp(v, 0.0, static_cast<double>(count - 1));
  return static_cast<int>(std::llround(clamped));
}

void nearestCell(const LowFreqModelInput &in, double x, double y, int *il, int *xl)
{
  if (in.nIl <= 0 || in.nXl <= 0 || !std::isfinite(x) || !std::isfinite(y))
  {
    *il = 0;
    *xl = 0;
    return;
  }
  const double dx = x - in.originX;
  const double dy = y - in.originY;
  const double det = in.ilStepX * in.xlStepY - in.ilStepY * in.xlStepX;
  const double dot = in.ilStepX * in.xlStepX + in.ilStepY * in.xlStepY;
  const double ilLen2 = in.ilStepX * in.ilStepX + in.ilStepY * in.ilStepY;
  const double xlLen2 = in.xlStepX * in.xlStepX + in.xlStepY * in.xlStepY;
  const bool orthogonal = ilLen2 > 0.0 && xlLen2 > 0.0 && (dot * dot) <= 1e-12 * ilLen2 * xlLen2;
  if (orthogonal && std::abs(det) > 1e-12)
  {
    const double a = (dx * in.xlStepY - dy * in.xlStepX) / det;
    const double b = (in.ilStepX * dy - in.ilStepY * dx) / det;
    if (std::isfinite(a) && std::isfinite(b))
    {
      const int i0 = safeClampGridIndex(a, in.nIl);
      const int j0 = safeClampGridIndex(b, in.nXl);
      int bestIl = i0, bestXl = j0;
      double best = std::numeric_limits<double>::infinity();
      for (int di = -1; di <= 1; ++di)
        for (int dj = -1; dj <= 1; ++dj)
        {
          const int i = i0 + di, j = j0 + dj;
          if (i < 0 || i >= in.nIl || j < 0 || j >= in.nXl)
            continue;
          const double ex = cellCenterX(in, i, j) - x;
          const double ey = cellCenterY(in, i, j) - y;
          const double d2 = ex * ex + ey * ey;
          if (d2 < best)
          {
            best = d2;
            bestIl = i;
            bestXl = j;
          }
        }
      *il = bestIl;
      *xl = bestXl;
      return;
    }
  }
  // 单行/单列：沿唯一非零步长投影取整。
  const bool singleIl = in.nIl == 1;
  const bool singleXl = in.nXl == 1;
  if (singleIl || singleXl)
  {
    const double sx = singleXl ? in.ilStepX : in.xlStepX;
    const double sy = singleXl ? in.ilStepY : in.xlStepY;
    const double len2 = sx * sx + sy * sy;
    const double f = len2 > 1e-12 ? (dx * sx + dy * sy) / len2 : 0.0;
    if (singleXl)
    {
      *il = safeClampGridIndex(f, in.nIl);
      *xl = 0;
    }
    else
    {
      *il = 0;
      *xl = safeClampGridIndex(f, in.nXl);
    }
    return;
  }
  int bestIl = 0;
  int bestXl = 0;
  double best = std::numeric_limits<double>::infinity();
  for (int i = 0; i < in.nIl; ++i)
  {
    for (int j = 0; j < in.nXl; ++j)
    {
      const double ex = cellCenterX(in, i, j) - x;
      const double ey = cellCenterY(in, i, j) - y;
      const double d2 = ex * ex + ey * ey;
      if (d2 < best)
      {
        best = d2;
        bestIl = i;
        bestXl = j;
      }
    }
  }
  *il = bestIl;
  *xl = bestXl;
}

// 横向 IDW：vals[i] 配 wells[i] 的 xy；query 在 (x,y)。d=0 精确命中；
// 全缺失 → NaN。无有限值时返回 quiet NaN。
float idwAt(const std::vector<LowFreqWellTrace> &wells, const std::vector<float> &vals,
            double x, double y, double power)
{
  double num = 0.0;
  double den = 0.0;
  bool exact = false;
  float exactVal = kNan;
  for (std::size_t m = 0; m < wells.size(); ++m)
  {
    if (!std::isfinite(vals[m])||!std::isfinite(wells[m].x)||!std::isfinite(wells[m].y))
      continue;
    const double dx = wells[m].x - x;
    const double dy = wells[m].y - y;
    const double d2 = dx * dx + dy * dy;
    if (d2 == 0.0)
    {
      exact = true;
      exactVal = vals[m];
      break;
    }
    const double w = 1.0 / std::pow(d2, power * 0.5);
    num += w * double(vals[m]);
    den += w;
  }
  if (exact)
    return exactVal;
  return den > 0.0 ? float(num / den) : kNan;
}

// 层位平均 TWT（有限格均值；全缺 → NaN）。
double horizonMeanTwt(const HorizonTwtGrid &h)
{
  double sum = 0.0;
  int cnt = 0;
  for (float v : h.twtMs)
  {
    if (std::isfinite(v))
    {
      sum += double(v);
      ++cnt;
    }
  }
  return cnt > 0 ? sum / double(cnt) : std::numeric_limits<double>::quiet_NaN();
}

} // namespace

LowFreqModelResult lowFreqImpedance(const LowFreqModelInput &input)
{
  LowFreqModelResult r;
  if (input.nIl <= 0 || input.nXl <= 0 || input.nS < 8 || !(input.dtMs > 0.0))
  {
    r.reason = "体网格无效（nIl/nXl/nS/dtMs）";
    return r;
  }
  if (!(input.lowCutHz > 0.0) || !(input.idwPower > 0.0))
  {
    r.reason = "lowCutHz/idwPower 必须 > 0";
    return r;
  }
  if (input.wells.empty())
  {
    r.reason = "无井阻抗曲线";
    return r;
  }
  const std::size_t nCells = std::size_t(input.nIl) * std::size_t(input.nXl);
  for (const LowFreqWellTrace &w : input.wells)
  {
    if (int(w.impedance.size()) != input.nS)
    {
      r.reason = "井曲线长度与体时间网格不一致";
      return r;
    }
    if((!w.xSamples.empty()||!w.ySamples.empty())&&
       (int(w.xSamples.size())!=input.nS||int(w.ySamples.size())!=input.nS)){
      r.reason="井轨迹坐标长度与体时间网格不一致";return r;
    }
  }
  for (const HorizonTwtGrid &h : input.horizons)
  {
    if (h.twtMs.size() != nCells)
    {
      r.reason = "层位网格尺寸与体网格不一致: " + h.name;
      return r;
    }
  }

  // 公共头（回填给逐格合成用）。
  r.t0Ms = input.t0Ms;
  r.dtMs = input.dtMs;
  r.nIl = input.nIl;
  r.nXl = input.nXl;
  r.nS = input.nS;
  r.originX = input.originX;
  r.originY = input.originY;
  r.ilStepX = input.ilStepX;
  r.ilStepY = input.ilStepY;
  r.xlStepX = input.xlStepX;
  r.xlStepY = input.xlStepY;
  r.idwPower = input.idwPower;
  r.lowCutHz = input.lowCutHz;

  const int half = std::max(1, int(std::lround(1000.0 / input.lowCutHz / input.dtMs * 0.5)));
  const int nWin = 2 * half + 1;
  r.smoothingWindowMs = double(nWin - 1) * input.dtMs;

  // 有效层位（平均 TWT 有限）按深度升序；全缺的丢弃。
  std::vector<HorizonTwtGrid> sorted;
  sorted.reserve(input.horizons.size());
  for (const HorizonTwtGrid &h : input.horizons)
  {
    if (std::isfinite(horizonMeanTwt(h)))
      sorted.push_back(h);
  }
  std::sort(sorted.begin(), sorted.end(), [](const HorizonTwtGrid &a, const HorizonTwtGrid &b) {
    return horizonMeanTwt(a) < horizonMeanTwt(b);
  });
  const int nB = int(sorted.size());   // 边界数
  const int nL = nB + 1;               // 层数

  if (nB == 0)
  {
    // ---- 回退：全局趋势（井曲线低通后横向 IDW） ---------------------------
    r.layersUsed = 0;
    r.smoothedWells = input.wells;
    std::vector<float> bufA(std::size_t(input.nS));
    for (LowFreqWellTrace &w : r.smoothedWells)
    {
      // 缺失样（含直井）平滑前剔除、平滑后恢复 NaN，避免被邻样均值伪造。
      const bool moving = !w.xSamples.empty();
      std::vector<unsigned char> valid(std::size_t(input.nS), 0);
      for (int i = 0; i < input.nS; ++i)
        valid[std::size_t(i)] = std::isfinite(w.impedance[std::size_t(i)]) && (!moving ||
            (std::isfinite(w.xSamples[std::size_t(i)]) && std::isfinite(w.ySamples[std::size_t(i)])));
      for (int i = 0; i < input.nS; ++i) if (!valid[std::size_t(i)]) w.impedance[std::size_t(i)] = kNan;
      lowCutMovingAverage(w.impedance.data(), input.nS, half, bufA.data());
      w.impedance = bufA;
      for (int i = 0; i < input.nS; ++i) if (!valid[std::size_t(i)]) w.impedance[std::size_t(i)] = kNan;
    }
    r.ok = true;
    return r;
  }

  // ---- 层模式 -------------------------------------------------------------
  r.layersUsed = nL;
  r.boundaries = std::move(sorted);
  r.boundaryMeanTwt.assign(std::size_t(nB), 0.0);
  for (int b = 0; b < nB; ++b)
    r.boundaryMeanTwt[std::size_t(b)] = horizonMeanTwt(r.boundaries[std::size_t(b)]);

  // 每口井的所属格（层位 TWT 在该格取层间窗）。
  const std::size_t nW = input.wells.size();
  std::vector<int> wellIl(nW), wellXl(nW);
  for (std::size_t m = 0; m < nW; ++m)
    if(input.wells[m].xSamples.empty())nearestCell(input, input.wells[m].x, input.wells[m].y, &wellIl[m], &wellXl[m]);

  // 井 × 层均值：窗 = 该井格上的层位边界 TWT（缺格回退层位平均 TWT）。
  std::vector<float> wellLayer(nW * std::size_t(nL), kNan);
  std::vector<double> wellLayerX(nW*size_t(nL),NAN),wellLayerY(nW*size_t(nL),NAN);
  for (std::size_t m = 0; m < nW; ++m)
  {
    const auto& well=input.wells[m];
    if(!well.xSamples.empty()){
      std::vector<double> sums(size_t(nL),0),xs(size_t(nL),0),ys(size_t(nL),0);
      std::vector<int> counts(size_t(nL),0);
      for(int i=0;i<input.nS;++i){
        int il=0,xl=0;const auto index=size_t(i);const double x=well.xSamples[index],y=well.ySamples[index];
        if(!std::isfinite(well.impedance[index])||!movingCell(input,x,y,&il,&xl))continue;
        const auto c=size_t(il)*size_t(input.nXl)+size_t(xl);const double time=input.t0Ms+i*input.dtMs;
        int layer=0;double previous=-INFINITY;bool complete=true;
        for(size_t bi=0;bi<r.boundaries.size();++bi){double b=r.boundaries[bi].twtMs[c];
          if(!std::isfinite(b))b=r.boundaryMeanTwt[bi];if(!std::isfinite(b)||b<=previous){complete=false;break;}if(time>b)++layer;previous=b;} // #1377 缺失回退层平均 TWT（直井同口径），不丢有限样
        if(!complete)continue;
        sums[size_t(layer)]+=well.impedance[index];xs[size_t(layer)]+=x;ys[size_t(layer)]+=y;++counts[size_t(layer)];
      }
      for(int l=0;l<nL;++l)if(counts[size_t(l)]>0){const auto k=m*size_t(nL)+size_t(l);const double count=counts[size_t(l)];
        wellLayer[k]=float(sums[size_t(l)]/count);wellLayerX[k]=xs[size_t(l)]/count;wellLayerY[k]=ys[size_t(l)]/count;}
      continue;
    }
    for(int l=0;l<nL;++l){wellLayerX[m*size_t(nL)+size_t(l)]=well.x;wellLayerY[m*size_t(nL)+size_t(l)]=well.y;}
    const std::size_t cell = std::size_t(wellIl[m]) * std::size_t(input.nXl) +
                             std::size_t(wellXl[m]);
    // #417：固定 tops[64]/bots[64] 换动态分配——64 层上限是数组尺寸的人为
    // 约束，层位再多也不该栈越界或硬拒绝；逐格层位交叉同定向井分支跳过。
    const std::size_t layerCount = std::size_t(nL);
    std::vector<double> tops(layerCount, std::numeric_limits<double>::quiet_NaN());
    std::vector<double> bots(layerCount);
    for (int b = 0; b < nB; ++b)
    {
      const float v = r.boundaries[std::size_t(b)].twtMs[cell]; const double bnd = std::isfinite(v) ? double(v) : r.boundaryMeanTwt[std::size_t(b)];
      if (!std::isfinite(bnd) || (b > 0 && bnd <= tops[std::size_t(b)])) break; tops[std::size_t(b + 1)] = bnd;
    }
    tops[0] = -std::numeric_limits<double>::infinity();
    bots[nL - 1] = std::numeric_limits<double>::infinity();
    for (int l = 0; l + 1 < nL; ++l)
      bots[std::size_t(l)] = tops[std::size_t(l + 1)];
    for (int l = 0; l < nL && std::isfinite(tops[std::size_t(nB)]); ++l)
    {
      double sum = 0.0;
      int cnt = 0;
      for (int i = 0; i < input.nS; ++i)
      {
        const float z = input.wells[m].impedance[std::size_t(i)];
        if (!std::isfinite(z))
          continue;
        const double t = input.t0Ms + double(i) * input.dtMs;
        if (t > tops[std::size_t(l)] && t <= bots[std::size_t(l)])
        {
          sum += double(z);
          ++cnt;
        }
      }
      if (cnt > 0)
        wellLayer[m * std::size_t(nL) + std::size_t(l)] = float(sum / double(cnt));
    }
  }

  // 每格每层横向 IDW（全缺井层的全局回退：所有井该层均值的有限平均）。
  std::vector<float> globalLayer(std::size_t(nL), kNan);
  for (int l = 0; l < nL; ++l)
  {
    double sum = 0.0;
    int cnt = 0;
    for (std::size_t m = 0; m < nW; ++m)
    {
      const float v = wellLayer[m * std::size_t(nL) + std::size_t(l)];
      if (std::isfinite(v))
      {
        sum += double(v);
        ++cnt;
      }
    }
    if (cnt > 0)
      globalLayer[std::size_t(l)] = float(sum / double(cnt));
  }

  r.layerImpedance.assign(nCells * std::size_t(nL), kNan);
  std::vector<float> vals(nW);
  std::vector<LowFreqWellTrace> anchors(nW);
  for (int il = 0; il < input.nIl; ++il)
  {
    for (int xl = 0; xl < input.nXl; ++xl)
    {
      const double cx = cellCenterX(input, il, xl);
      const double cy = cellCenterY(input, il, xl);
      const std::size_t cell = std::size_t(il) * std::size_t(input.nXl) + std::size_t(xl);
      for (int l = 0; l < nL; ++l)
      {
        for (std::size_t m = 0; m < nW; ++m)
        {const auto k=m*size_t(nL)+size_t(l);vals[m]=wellLayer[k];anchors[m].x=wellLayerX[k];anchors[m].y=wellLayerY[k];}
        float v = idwAt(anchors, vals, cx, cy, input.idwPower);
        if (!std::isfinite(v))
          v = globalLayer[std::size_t(l)]; // 无井控层的全局趋势回退
        r.layerImpedance[cell * std::size_t(nL) + std::size_t(l)] = v;
      }
    }
  }

  r.ok = true;
  return r;
}

void lowFreqTraceAt(const LowFreqModelResult &m, int il, int xl, float *out)
{
  const int n = m.nS;
  if (!out)
    return; // 无输出缓冲：无值可写——守卫分支不得解引用空指针
  if (!m.ok || n <= 0 || il < 0 || il >= m.nIl || xl < 0 || xl >= m.nXl)
  {
    for (int i = 0; i < n; ++i)
      out[i] = kNan;
    return;
  }
  const std::size_t cell = std::size_t(il) * std::size_t(m.nXl) + std::size_t(xl);

  if (m.layersUsed == 0)
  {
    // 回退模式：格心 IDW 低通井曲线。
    const double cx = m.originX + double(il) * m.ilStepX + double(xl) * m.xlStepX;
    const double cy = m.originY + double(il) * m.ilStepY + double(xl) * m.xlStepY;
    for (int i = 0; i < n; ++i)
    {
      double num = 0.0;
      double den = 0.0;
      bool exact = false;
      float exactVal = kNan;
      for (const LowFreqWellTrace &w : m.smoothedWells)
      {
        const float v = w.impedance[std::size_t(i)];
        if (!std::isfinite(v))
          continue;
        const double wx=w.xSamples.empty()?w.x:w.xSamples[size_t(i)];
        const double wy=w.ySamples.empty()?w.y:w.ySamples[size_t(i)];
        if(!std::isfinite(wx)||!std::isfinite(wy))continue;
        const double dx = wx - cx;
        const double dy = wy - cy;
        const double d2 = dx * dx + dy * dy;
        if (d2 == 0.0)
        {
          exact = true;
          exactVal = v;
          break;
        }
        const double wt = 1.0 / std::pow(d2, m.idwPower * 0.5);
        num += wt * double(v);
        den += wt;
      }
      out[i] = exact ? exactVal : (den > 0.0 ? float(num / den) : kNan);
    }
    return;
  }

  // 层模式：分段常数 → 平滑（窗 = smoothingWindowMs 折算，边缘缩窗）。
  const int nL = m.layersUsed;
  const int nB = nL - 1;
  std::vector<float> raw(std::size_t(n), kNan);
  // #417：固定 tops[64]/bots[64] 换动态分配——layersUsed 来自结果结构体，
  // 超 64 层的模型在此处原样栈越界（无任何闸）。
  const std::size_t layerCount = std::size_t(nL);
  std::vector<double> tops(layerCount);
  std::vector<double> bots(layerCount);
  for (int b = 0; b < nB; ++b)
  {
    const float v = m.boundaries[std::size_t(b)].twtMs[cell];
    tops[std::size_t(b + 1)] =
        std::isfinite(v) ? double(v) : m.boundaryMeanTwt[std::size_t(b)];
  }
  tops[0] = -std::numeric_limits<double>::infinity();
  bots[std::size_t(nL) - 1] = std::numeric_limits<double>::infinity();
  for (int l = 0; l + 1 < nL; ++l)
    bots[std::size_t(l)] = tops[std::size_t(l + 1)];
  for (int i = 0; i < n; ++i)
  {
    const double t = m.t0Ms + double(i) * m.dtMs;
    for (int l = 0; l < nL; ++l)
    {
      if (t > tops[std::size_t(l)] && t <= bots[std::size_t(l)])
      {
        raw[i] = m.layerImpedance[cell * std::size_t(nL) + std::size_t(l)];
        break;
      }
    }
  }
  // smoothingWindowMs = 2·half·dt（见 lowFreqImpedance），反解 half。
  const int half = std::max(1, int(std::lround(m.smoothingWindowMs / m.dtMs * 0.5)));
  lowCutMovingAverage(raw.data(), n, half, out);
}

} // namespace paleo::inversion
