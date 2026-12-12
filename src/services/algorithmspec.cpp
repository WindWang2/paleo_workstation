// 层：数据
// services/algorithmspec.cpp — 见 algorithmspec.h；静态登记表（algo-atom P0/P0-fill）。
#include "algorithmspec.h"
#include "../algorithms/processingspecs.h"

#include <QCoreApplication>

void appendAtomicPilotSpecs(QVector<AlgorithmSpec> *specs);
void appendPythonAlgorithmSpecs(QVector<AlgorithmSpec> *specs);
void appendUnitOnnxSpec(QVector<AlgorithmSpec> *specs); // I2：unit.onnx_predict（algorithmspec_unitonnx.cpp）
namespace paleo::geostat_atom { void appendGeostatAtomAlgorithmSpecs(QVector<AlgorithmSpec> *specs); }
namespace paleo::petrophys_atom { void appendPetrophysCurveSpec(QVector<AlgorithmSpec> *specs); } // J1：native:petrophysics_curve
namespace paleo::trace_inversion_atom { void appendTraceRelativeInversionSpec(QVector<AlgorithmSpec> *specs); } // K1：native:trace_relative_inversion
namespace paleo::synthetic_atom { void appendSyntheticTraceSpec(QVector<AlgorithmSpec> *specs); } // L1：native:well_synthetic_trace
namespace paleo::curve_expr_atom { void appendCurveExpressionSpec(QVector<AlgorithmSpec> *specs); } // M4：native:curve_expression
namespace paleo::well_cluster { void appendWellClusterSpec(QVector<AlgorithmSpec> *specs); } // M1：native:well_cluster_model

namespace
{

AlgoPort port( const QString &id, const QString &kind, bool required = true,
               bool hidden = false, const QString &geometryHint = QString(),
               const QString &role = QString() )
{
  AlgoPort p;
  p.id = id;
  p.kind = kind;
  p.required = required;
  p.hidden = hidden;
  p.geometryHint = geometryHint;
  p.role = role;
  return p;
}

AlgorithmParamField paramInt( const QString &key, const QString &label, int def,
                              bool hasMin = false, double minV = 0, bool hasMax = false,
                              double maxV = 0 )
{
  AlgorithmParamField f;
  f.key = key;
  f.label = label.isEmpty() ? key : label;
  f.type = AlgorithmParamField::Int;
  f.defaultValue = def;
  f.hasMin = hasMin;
  f.minValue = minV;
  f.hasMax = hasMax;
  f.maxValue = maxV;
  return f;
}

AlgorithmParamField paramDouble( const QString &key, const QString &label, double def,
                                 bool hasMin = false, double minV = 0, bool hasMax = false,
                                 double maxV = 0, int decimals = 2 )
{
  AlgorithmParamField f;
  f.key = key;
  f.label = label.isEmpty() ? key : label;
  f.type = AlgorithmParamField::Double;
  f.defaultValue = def;
  f.hasMin = hasMin;
  f.minValue = minV;
  f.hasMax = hasMax;
  f.maxValue = maxV;
  f.decimals = decimals;
  return f;
}

AlgorithmParamField paramKey( const QString &key, AlgorithmParamField::Type type =
                                                     AlgorithmParamField::Double )
{
  AlgorithmParamField f;
  f.key = key;
  f.label = key;
  f.type = type;
  return f;
}

AlgorithmSpec ordinaryKrigingSpec()
{
  AlgorithmSpec s;
  s.id = QStringLiteral( "geostat:ordinary_kriging" );
  s.displayName = QStringLiteral( "Geostat: Ordinary Kriging" );
  s.engine = QStringLiteral( "native_cpp" );
  s.complete = true;
  s.inputs = {
    port( QStringLiteral( "SAMPLES" ), QStringLiteral( "table" ), true ), // 样本点表（编排侧组装）
  };
  s.outputs = {
    port( QStringLiteral( "OUTPUT" ), QStringLiteral( "raster" ) ),
    port( QStringLiteral( "VARIANCE" ), QStringLiteral( "raster" ), false ),
  };
  s.params = {
    paramInt( QStringLiteral( "MAX_POINTS" ), QString(), 16, true, 1, true, 64 ),
    paramInt( QStringLiteral( "MIN_POINTS" ), QString(), 4, true, 1 ),
    paramDouble( QStringLiteral( "SEARCH_RADIUS" ), QString(), 0.0, true, 0 ),
    paramKey( QStringLiteral( "VARIOGRAM_MODEL" ), AlgorithmParamField::String ),
    paramDouble( QStringLiteral( "NUGGET" ), QString(), 0.0 ),
    paramDouble( QStringLiteral( "SILL" ), QString(), 1.0 ),
    paramDouble( QStringLiteral( "RANGE" ), QString(), 1.0 ),
  };
  return s;
}

AlgorithmSpec hztrackSectionSpec()
{
  AlgorithmSpec s;
  s.id = QStringLiteral( "hztrack:track_section" );
  s.displayName = QStringLiteral( "Horizon Track: Section" );
  s.engine = QStringLiteral( "native_cpp" );
  s.complete = true;
  s.inputs = {
    port( QStringLiteral( "SECTION" ), QStringLiteral( "table" ), true ), // float 缓冲由编排持有
    port( QStringLiteral( "SEED" ), QStringLiteral( "scalar" ), true ),
    port( QStringLiteral( "COHERENCE" ), QStringLiteral( "table" ), false ),
  };
  s.outputs = {
    port( QStringLiteral( "PICKS" ), QStringLiteral( "table" ) ),
  };
  s.params = {
    paramInt( QStringLiteral( "WINDOW_SAMPLES" ), QString(), 24, true, 4 ),
    paramInt( QStringLiteral( "MAX_SEARCH_SAMPLES" ), QString(), 12, true, 1 ),
    paramDouble( QStringLiteral( "CORRELATION_THRESHOLD" ), QString(), 0.6, true, 0, true, 1 ),
    paramDouble( QStringLiteral( "COHERENCE_THRESHOLD" ), QString(), 0.0, true, 0, true, 1 ),
    paramInt( QStringLiteral( "DIP_HISTORY_PICKS" ), QString(), 0, true, 0 ),
  };
  return s;
}


AlgorithmSpec hztrackPropagateSpec()
{
  AlgorithmSpec s;
  s.id = QStringLiteral( "hztrack:propagate_volume" );
  s.displayName = QStringLiteral( "Horizon Track: Propagate Volume" );
  s.engine = QStringLiteral( "native_cpp" );
  s.complete = true;
  s.inputs = {
    port( QStringLiteral( "VOLUME" ), QStringLiteral( "table" ), true ),
    port( QStringLiteral( "SEEDS" ), QStringLiteral( "table" ), true ),
  };
  s.outputs = {
    port( QStringLiteral( "PICKS" ), QStringLiteral( "table" ) ),
  };
  s.params = {
    paramInt( QStringLiteral( "WINDOW_SAMPLES" ), QString(), 24, true, 4 ),
    paramInt( QStringLiteral( "MAX_SEARCH_SAMPLES" ), QString(), 12, true, 1 ),
    paramDouble( QStringLiteral( "CORRELATION_THRESHOLD" ), QString(), 0.6, true, 0, true, 1 ),
    paramInt( QStringLiteral( "MAX_INLINE_STEP" ), QString(), 0, true, 0 ),
    paramInt( QStringLiteral( "DIP_HISTORY_PICKS" ), QString(), 0, true, 0 ),
  };
  return s;
}

AlgorithmSpec inversionBandlimitSpec()
{
  AlgorithmSpec s;
  s.id = QStringLiteral( "inversion:bandlimited" );
  s.displayName = QStringLiteral( "Inversion: Bandlimited" );
  s.engine = QStringLiteral( "native_cpp" );
  s.complete = true;
  s.inputs = {
    port( QStringLiteral( "TRACE" ), QStringLiteral( "table" ), true ),
    port( QStringLiteral( "WAVELET" ), QStringLiteral( "table" ), false ),
  };
  s.outputs = {
    port( QStringLiteral( "IMPEDANCE" ), QStringLiteral( "table" ) ),
  };
  s.params = {
    paramDouble( QStringLiteral( "SAMPLE_INTERVAL_MS" ), QString(), 1.0, true, 0.0001 ),
  };
  return s;
}


AlgorithmSpec sgsSpec()
{
  AlgorithmSpec s;
  s.id = QStringLiteral( "geostat:sgs" );
  s.displayName = QStringLiteral( "Geostat: Sequential Gaussian Simulation" );
  s.engine = QStringLiteral( "native_cpp" );
  s.complete = true;
  s.inputs = {
    port( QStringLiteral( "SAMPLES" ), QStringLiteral( "table" ), true ),
  };
  s.outputs = {
    port( QStringLiteral( "OUTPUT" ), QStringLiteral( "raster" ) ), // mean
    port( QStringLiteral( "STD" ), QStringLiteral( "raster" ), false ),
    port( QStringLiteral( "MEMBERS" ), QStringLiteral( "table" ), false ), // member path list
  };
  s.params = {
    paramInt( QStringLiteral( "REALIZATIONS" ), QString(), 4, true, 1, true, 64 ),
    paramInt( QStringLiteral( "SEED" ), QString(), 42 ),
    paramInt( QStringLiteral( "MAX_POINTS" ), QString(), 16, true, 1, true, 64 ),
    paramDouble( QStringLiteral( "SEARCH_RADIUS" ), QString(), 0.0, true, 0 ),
    paramKey( QStringLiteral( "VARIOGRAM_MODEL" ), AlgorithmParamField::String ),
  };
  return s;
}

AlgorithmSpec ordinaryCokrigingSpec()
{
  AlgorithmSpec s;
  s.id = QStringLiteral( "geostat:ordinary_cokriging" );
  s.displayName = QStringLiteral( "Geostat: Ordinary Co-Kriging" );
  s.engine = QStringLiteral( "native_cpp" );
  s.complete = true;
  s.inputs = {
    port( QStringLiteral( "SAMPLES" ), QStringLiteral( "table" ), true ),
    port( QStringLiteral( "SECONDARY" ), QStringLiteral( "table" ), true ),
  };
  s.outputs = {
    port( QStringLiteral( "OUTPUT" ), QStringLiteral( "raster" ) ),
    port( QStringLiteral( "VARIANCE" ), QStringLiteral( "raster" ), false ),
  };
  s.params = {
    paramInt( QStringLiteral( "MAX_PRIMARY" ), QString(), 16, true, 1, true, 64 ),
    paramInt( QStringLiteral( "MAX_SECONDARY" ), QString(), 16, true, 1, true, 64 ),
    paramDouble( QStringLiteral( "SEARCH_RADIUS" ), QString(), 0.0, true, 0 ),
    paramDouble( QStringLiteral( "CROSS_CORRELATION" ), QString(), 0.0, true, -1, true, 1 ),
    paramKey( QStringLiteral( "VARIOGRAM_MODEL" ), AlgorithmParamField::String ),
  };
  return s;
}

AlgorithmSpec faciesSynthesizeSpec()
{
  AlgorithmSpec s;
  s.id = QStringLiteral( "faciesmapping:synthesize" );
  s.displayName = QStringLiteral( "Facies Mapping: Synthesize Regions" );
  s.engine = QStringLiteral( "native_cpp" );
  s.complete = true;
  s.inputs = {
    port( QStringLiteral( "REGIONS" ), QStringLiteral( "table" ), true ),
    port( QStringLiteral( "SOURCES" ), QStringLiteral( "table" ), true ),
  };
  s.outputs = {
    port( QStringLiteral( "SYNTHESIS" ), QStringLiteral( "table" ) ),
  };
  s.params = {
    paramDouble( QStringLiteral( "ASSIGN_THRESHOLD" ), QString(), 0.5, true, 0, true, 1 ),
    paramInt( QStringLiteral( "MIN_VOTES" ), QString(), 1, true, 0 ),
  };
  return s;
}

AlgorithmSpec inversionSparseSpikeSpec()
{
  AlgorithmSpec s;
  s.id = QStringLiteral( "inversion:sparse_spike" );
  s.displayName = QStringLiteral( "Inversion: Sparse Spike" );
  s.engine = QStringLiteral( "native_cpp" );
  s.complete = true;
  s.inputs = {
    port( QStringLiteral( "TRACE" ), QStringLiteral( "table" ), true ),
    port( QStringLiteral( "WAVELET" ), QStringLiteral( "table" ), false ),
  };
  s.outputs = {
    port( QStringLiteral( "IMPEDANCE" ), QStringLiteral( "table" ) ),
  };
  s.params = {
    paramDouble( QStringLiteral( "SAMPLE_INTERVAL_MS" ), QString(), 1.0, true, 0.0001 ),
    paramDouble( QStringLiteral( "LAMBDA" ), QString(), 0.1, true, 0 ),
    paramInt( QStringLiteral( "MAX_ITERATIONS" ), QString(), 100, true, 1 ),
  };
  return s;
}

AlgorithmSpec wellsitingCoverageSpec()
{
  AlgorithmSpec s;
  s.id = QStringLiteral( "wellsiting:diagnose_coverage" );
  s.displayName = QStringLiteral( "Well Siting: Diagnose Coverage" );
  s.engine = QStringLiteral( "native_cpp" );
  s.complete = true;
  s.inputs = {
    port( QStringLiteral( "DOMAIN" ), QStringLiteral( "vector" ), true, false, QStringLiteral( "polygon" ) ),
    port( QStringLiteral( "WELLS" ), QStringLiteral( "vector" ), true, false, QStringLiteral( "point" ) ),
  };
  s.outputs = {
    port( QStringLiteral( "REPORT" ), QStringLiteral( "table" ) ),
  };
  s.params = {
    paramDouble( QStringLiteral( "TARGET_SPACING" ), QString(), 0.0, true, 0 ),
  };
  return s;
}

const QVector<AlgorithmSpec> &baseSpecTable()
{
  static const QVector<AlgorithmSpec> kSpecs = {
    // P4 native_cpp
    ordinaryKrigingSpec(),
    sgsSpec(),
    ordinaryCokrigingSpec(),
    hztrackSectionSpec(),
    hztrackPropagateSpec(),
    inversionBandlimitSpec(),
    inversionSparseSpikeSpec(),
    faciesSynthesizeSpec(),
    wellsitingCoverageSpec(),
  };
  return kSpecs;
}

const QVector<AlgorithmSpec> &allSpecs()
{
  static const QVector<AlgorithmSpec> kSpecs = [] {
    // #986：12 个 Processing 条目与 provider/工厂绑定同表；这里不再复制定义。
    QVector<AlgorithmSpec> specs = paleo::processing::specs();
    for ( const AlgorithmSpec &spec : baseSpecTable() )
      specs.append( spec );
    ::appendAtomicPilotSpecs(&specs);
    ::appendPythonAlgorithmSpecs(&specs);
    ::appendUnitOnnxSpec(&specs);
    // I1 地统计原子：geostat v2 精确契约（agent 面；v1 保持 UI 语义）。
    paleo::geostat_atom::appendGeostatAtomAlgorithmSpecs(&specs);
    // J1 原生测井岩石物理曲线原子：native:petrophysics_curve v1（闭合八公式 + 显式常数）。
    paleo::petrophys_atom::appendPetrophysCurveSpec(&specs);
    // K1 原生单道相对阻抗反演原子：native:trace_relative_inversion v1（bandlimited / sparse_spike）。
    paleo::trace_inversion_atom::appendTraceRelativeInversionSpec(&specs);
    // L1 原生井曲线合成地震记录原子：native:well_synthetic_trace v1。
    paleo::synthetic_atom::appendSyntheticTraceSpec(&specs);
    // M4 受管测井曲线受限表达式计算原子：native:curve_expression v1。
    paleo::curve_expr_atom::appendCurveExpressionSpec(&specs);
    // M1 原生多曲线聚类模型原子：native:well_cluster_model v1（KMeans / 对角 GMM / predict）。
    paleo::well_cluster::appendWellClusterSpec(&specs);
    return specs;
  }();
  return kSpecs;
}

} // namespace

bool AlgorithmSpecRegistry::knows( const QString &algorithmId )
{
  for ( const AlgorithmSpec &s : allSpecs() )
  {
    if ( s.id == algorithmId )
      return true;
  }
  return false;
}

AlgorithmSpec AlgorithmSpecRegistry::spec( const QString &algorithmId )
{
  for ( const AlgorithmSpec &s : allSpecs() )
  {
    if ( s.id == algorithmId )
      return s;
  }
  return {};
}

AlgorithmSpec AlgorithmSpecRegistry::specAtVersion( const QString &algorithmId, int contractVersion )
{
  for ( const AlgorithmSpec &s : allSpecs() )
  {
    if ( s.id == algorithmId && s.contractVersion == contractVersion )
      return s;
  }
  return {};
}

QStringList AlgorithmSpecRegistry::knownIds()
{
  QStringList ids;
  for ( const AlgorithmSpec &s : allSpecs() )
    ids.append( s.id );
  return ids;
}

QVector<AlgorithmSpec> AlgorithmSpecRegistry::allSpecsProjection()
{
  return allSpecs();
}

QStringList AlgorithmSpecRegistry::completeIds()
{
  QStringList ids;
  for ( const AlgorithmSpec &s : allSpecs() )
  {
    if ( s.complete )
      ids.append( s.id );
  }
  return ids;
}

QString AlgorithmSpecRegistry::portSummaryText( const QString &algorithmId )
{
  const AlgorithmSpec s = spec( algorithmId );
  if ( s.id.isEmpty() )
    return {};
  QStringList ins;
  QStringList outs;
  for ( const AlgoPort &p : s.inputs )
  {
    if ( p.hidden )
      continue;
    ins.append( QStringLiteral( "%1(%2)" ).arg( p.id, p.kind ) );
  }
  for ( const AlgoPort &p : s.outputs )
    outs.append( QStringLiteral( "%1(%2)" ).arg( p.id, p.kind ) );
  QStringList lines;
  if ( !ins.isEmpty() )
    lines.append( QCoreApplication::translate( "AlgorithmSpec", "输入：%1" )
                      .arg( ins.join( QStringLiteral( ", " ) ) ) );
  if ( !outs.isEmpty() )
    lines.append( QCoreApplication::translate( "AlgorithmSpec", "输出：%1" )
                      .arg( outs.join( QStringLiteral( ", " ) ) ) );
  return lines.join( QLatin1Char( '\n' ) );
}

