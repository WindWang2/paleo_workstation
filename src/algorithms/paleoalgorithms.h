// 层：数据
#pragma once
#include "domain/algorithmspeccontract.h"

#include <qgsprocessingalgorithm.h>
#include <qgsprocessingprovider.h>
#include <qgsrectangle.h>

#include <QVector>

#include <functional>
#include <memory>

class QgsGeometry;
class QgsGeos;

namespace paleo::processing
{
// Processing 实现工厂保持既有所有权约定：PaleoProvider::loadAlgorithms 将
// 结果直接交给 addAlgorithm()。绑定表定义在 algorithms/processingspecs.cpp，
// 声明放在既有 QGIS 面向头内，避免 spec 元数据头重新暴露 Qgs 类型。
using AlgorithmFactory = std::function<QgsProcessingAlgorithm *()>;

struct AlgorithmBinding
{
  AlgorithmSpec spec;
  AlgorithmFactory create;
};

// 静态绑定表（注册顺序即 provider 中算法顺序）。
const QVector<AlgorithmBinding> &bindings();
} // namespace paleo::processing

// #986 Processing spec-driven 算法的共享基类：initAlgorithm 由 algorithms/processingspecs.cpp
// 的 AlgorithmSpec 投影生成。声明留在既有算法公共头内，不把生成机制作为新的
// 公共头边界外泄；数值 processAlgorithm 仍由各算法自身实现。
class PaleoSpecDrivenAlgorithm : public QgsProcessingAlgorithm
{
  public:
    void initAlgorithm( const QVariantMap &configuration = QVariantMap() ) override;

  protected:
    bool initAlgorithmFromSpec( const AlgorithmSpec &spec, QString *error );
};

namespace paleo::algorithms
{
// IDW 凸包裁剪的逐格点 point-in-polygon 判定（实现见 paleoalgorithms.cpp）。
// 旧实现逐格点调 QgsGeometry::contains( x, y )：每次都新建一个未 prepare 的
// QgsGeos（整个凸包重新转 GEOS）再 GEOSContains。这里只转换一次并
// prepareGeometry()，之后走 GEOSPreparedContains——同一个 GEOS 精确谓词
//（prepared 只加索引，不改判定；边界点同样判 false），裁剪掩码逐格一致，
// tst_algorithms 逐点/逐格对照旧 API 断言。
class PreparedHull
{
  public:
    explicit PreparedHull( const QgsGeometry &hull );
    ~PreparedHull();
    PreparedHull( const PreparedHull & ) = delete;
    PreparedHull &operator=( const PreparedHull & ) = delete;
    bool isValid() const { return static_cast<bool>( mGeos ); }
    // 与 QgsGeometry::contains( double x, double y ) 同语义；无效凸包判 false。
    bool contains( double x, double y ) const;

  private:
    std::unique_ptr<QgsGeos> mGeos;
};
} // namespace paleo::algorithms

// algorithms/ — production Paleo Processing algorithms (C++ only, no Python).
// Registered on PaleoProvider (id "paleo"), distinct from the spikes provider.

// CELL_SIZE × 输入范围 → 输出网格维度的公共守卫（ConstraintIDW /
// welldist / distance_transform 三引擎同口径）。维度超出 int 或像元总数
// 超出 1 亿上限（与 io/horizonbinner 的 kMaxCellCount 同口径）时抛
// QgsProcessingException——防 double→int 截断 UB 与整网格前置分配失控
//（极小 CELL_SIZE 触发的 OOM/bad_alloc 不被转成 Processing 错误的问题，
// Issue #33 的算法侧同款）。
namespace PaleoAlgoGuards
{
  // 三引擎共享上限。约束 IDW 另用更紧的 400 万像元（与单因素入口同档），
  // 不得把下面这个共享上限改小。
  inline constexpr qint64 kSharedMaxCellCount = 100'000'000;
  inline constexpr qint64 kConstraintIdwMaxCells = 4LL * 1024 * 1024;

  struct GridDims
  {
    int cols = 0;
    int rows = 0;
  };
  // maxCells 默认仍是三引擎共享的 1 亿。约束 IDW 传入 kConstraintIdwMaxCells。
  GridDims gridDimsForExtent( const QgsRectangle &extent, double cellSize,
                              qint64 maxCells = kSharedMaxCellCount );

  // 与 ConstraintIDWAlgorithm 成图域同一外扩：每边 10%，零宽轴至少一格。
  inline QgsRectangle paddedGridExtent( const QgsRectangle &raw, double cellSize )
  {
    const double xPad = raw.width() > 0.0 ? raw.width() * 0.1 : cellSize;
    const double yPad = raw.height() > 0.0 ? raw.height() * 0.1 : cellSize;
    return QgsRectangle( raw.xMinimum() - xPad, raw.yMinimum() - yPad,
                         raw.xMaximum() + xPad, raw.yMaximum() + yPad );
  }

  // 地理 CRS 的单位告警文案（度 ≠ 米）。算法不因此拒绝——行为保持兼容
  //（历史数据/测试即用 4326 直算），原因态经 Processing feedback 透出。
  QString geographicCrsWarning( const QString &crsIdentifier );
}

// ConstraintIDW: IDW interpolation of point z-values honoring typed constraint
// line geometries (C1 semantics, 'type' column of the ConstraintStore layer):
//   · break_line — hard barrier: ROI hull contribution + grid-reachability
//     blocking (a cell only interpolates from samples on its side of the
//     barrier; barrier cells become nodata; detours around barrier ends are
//     honored at cell resolution);
//   · direction_line — anisotropy axis: length-weighted mean direction θ,
//     effective distance d² = u²/r² + v²·r² (u along θ, v across, r=ANISO_RATIO)
//     elongating the surface along the supply direction; no clip, no barrier;
//   · other/missing type — legacy convex-hull ROI clip only (pre-C1 behavior).
// Params: INPUT (points, z-field), CONSTRAINTS (lines), FACIES_CODE (int),
//         CELL_SIZE (double), ANISO_RATIO (double, optional, default 2.0),
//         OUTPUT (raster destination).
class ConstraintIDWAlgorithm : public PaleoSpecDrivenAlgorithm
{
  public:
    QString name() const override { return QStringLiteral("paleo_constraint_idw"); }
    QString displayName() const override { return QStringLiteral("Paleo: Constraint IDW"); }
    QString group() const override { return QStringLiteral("Single factor"); }
    QString groupId() const override { return QStringLiteral("singlefactor"); }
    QString shortHelpString() const override;
    ConstraintIDWAlgorithm *createInstance() const override { return new ConstraintIDWAlgorithm(); }
    QVariantMap processAlgorithm(const QVariantMap &parameters, QgsProcessingContext &context,
                                 QgsProcessingFeedback *feedback) override;
};

// FaciesFusion: fuse N single-facies rasters into one coded facies raster.
// Priority order = parameter order; cell takes value of highest-priority
// raster whose cell is non-null/nonzero.
// Params: INPUTS (multiple rasters), OUTPUT.
class FaciesFusionAlgorithm : public PaleoSpecDrivenAlgorithm
{
  public:
    QString name() const override { return QStringLiteral("paleo_facies_fusion"); }
    QString displayName() const override { return QStringLiteral("Paleo: Facies Fusion"); }
    QString group() const override { return QStringLiteral("Composition"); }
    QString groupId() const override { return QStringLiteral("composition"); }
    QString shortHelpString() const override;
    FaciesFusionAlgorithm *createInstance() const override { return new FaciesFusionAlgorithm(); }
    QVariantMap processAlgorithm(const QVariantMap &parameters, QgsProcessingContext &context,
                                 QgsProcessingFeedback *feedback) override;
};

// GeologicalSmoothing: majority-filter a coded raster (mode in 3x3 window),
// preserving coded values (no interpolation across facies codes).
// Params: INPUT (raster), PASSES (int), OUTPUT.
class GeologicalSmoothingAlgorithm : public PaleoSpecDrivenAlgorithm
{
  public:
    QString name() const override { return QStringLiteral("paleo_geological_smoothing"); }
    QString displayName() const override { return QStringLiteral("Paleo: Geological Smoothing"); }
    QString group() const override { return QStringLiteral("Composition"); }
    QString groupId() const override { return QStringLiteral("composition"); }
    QString shortHelpString() const override;
    GeologicalSmoothingAlgorithm *createInstance() const override { return new GeologicalSmoothingAlgorithm(); }
    QVariantMap processAlgorithm(const QVariantMap &parameters, QgsProcessingContext &context,
                                 QgsProcessingFeedback *feedback) override;
};

// IsopachAlgorithm: thickness = top − base over two structural surface rasters
// in elevation-positive-upward convention (e.g. TVDSS where top > base gives
// positive thickness). For depth-positive-downward rasters (positive TVD/MD/TWT
// where base > top), pass the deeper surface as INPUT_TOP and shallower surface
// as INPUT_BASE (or negate both surfaces) to obtain positive thickness.
// Where either input is nodata the output is nodata; a NEGATIVE_TO_NODATA flag
// optionally clamps inverted (base above top) cells to nodata.
// Params: INPUT_TOP, INPUT_BASE (rasters, same grid), NEGATIVE_TO_NODATA (bool),
//         OUTPUT (raster destination).
class IsopachAlgorithm : public PaleoSpecDrivenAlgorithm
{
  public:
    QString name() const override { return QStringLiteral("paleo_isopach"); }
    QString displayName() const override { return QStringLiteral("Paleo: Isopach (thickness)"); }
    QString group() const override { return QStringLiteral("Single factor"); }
    QString groupId() const override { return QStringLiteral("singlefactor"); }
    QString shortHelpString() const override;
    IsopachAlgorithm *createInstance() const override { return new IsopachAlgorithm(); }
    QVariantMap processAlgorithm(const QVariantMap &parameters, QgsProcessingContext &context,
                                 QgsProcessingFeedback *feedback) override;
};

// FaciesPolygonize — §36 raster → editable facies polygons.
// Recode → SMOOTH 3×3 majority passes（椒盐去噪）→ absorb parts under
// MIN_CELLS / MIN_FRACTION（同相中位数连通域占比，非整幅有效像元）/ MIN_AREA on the grid → GDALPolygonize → dissolve →
// GEOS coverage simplify (each shared edge once) → boundary-graph rebuild so
// both faces reference the same arc → BOUNDARY_SMOOTH Chaikin corner-cutting
// per arc (junction nodes fixed, coverage stays intact) → optional constraint
// conflation.
// Params: INPUT (raster), SMOOTH, MIN_CELLS, MIN_FRACTION, MIN_AREA, SIMPLIFY,
//         BOUNDARY_SMOOTH, SNAP_TOLERANCE, ANGLE_TOLERANCE, CONSTRAINTS (optional
//         lines/polygons/points), OUTPUT (vector).
class FaciesPolygonizeAlgorithm : public PaleoSpecDrivenAlgorithm
{
  public:
    QString name() const override { return QStringLiteral("paleo_facies_polygonize"); }
    QString displayName() const override { return QStringLiteral("Paleo: Facies polygons"); }
    QString group() const override { return QStringLiteral("Composition"); }
    QString groupId() const override { return QStringLiteral("composition"); }
    QString shortHelpString() const override;
    FaciesPolygonizeAlgorithm *createInstance() const override { return new FaciesPolygonizeAlgorithm(); }
    QVariantMap processAlgorithm(const QVariantMap &parameters, QgsProcessingContext &context,
                                 QgsProcessingFeedback *feedback) override;
};

// PaleoWellDistance — welldist 单因素核（T11）：输出栅格每格值 = 该格中心
// 到最近井点的精确欧氏距离（INPUT 的 CRS 单位）。网格 = 输入范围四边外扩
// 10%（与 ConstraintIDW 同一约定；退化轴补一格防零宽）。精确直算
// O(rows*cols*points)——井点规模（工区级几十~几百口）下毫秒到秒级，不做
// cell-snake 近似；大点集的空间索引/两遍 EDT 是文档化优化路径。
// 契约为草案（paleo:paleo_welldist）——单因素注册表（singlefactordef/
// algoparamschema，编图方向所有）尚未翻转 processingAlgId；参数面无 FIELD
// （距离不需要属性值）。
// Params: INPUT (wells point layer), CELL_SIZE (double), OUTPUT (raster).
class PaleoWellDistanceAlgorithm : public PaleoSpecDrivenAlgorithm
{
  public:
    QString name() const override { return QStringLiteral("paleo_welldist"); }
    QString displayName() const override { return QStringLiteral("Paleo: Well distance"); }
    QString group() const override { return QStringLiteral("Single factor"); }
    QString groupId() const override { return QStringLiteral("singlefactor"); }
    QString shortHelpString() const override;
    PaleoWellDistanceAlgorithm *createInstance() const override { return new PaleoWellDistanceAlgorithm(); }
    QVariantMap processAlgorithm(const QVariantMap &parameters, QgsProcessingContext &context,
                                 QgsProcessingFeedback *feedback) override;
};

// PaleoDistanceTransform — welldist 单因素的绕障距离引擎（C5；id/参数面按
// SingleFactorContracts::welldistEngineId() 冻结契约）：无 CONSTRAINTS 时
// 逐格精确欧氏距离（与 paleo_welldist 同口径）；CONSTRAINTS 含 break_line
// 时为 8 邻接 Dijkstra 栅格路径距离（边权 1/√2 格，井格多源起 0；屏障格与
// 无路可达格 → nodata）。direction_line/无 type 的约束线对距离面不参与
// （与 ConstraintIDW 的 typed 语义一致）。
// Params: INPUT (wells point layer), CONSTRAINTS (lines, optional),
//         CELL_SIZE (double), OUTPUT (raster destination).
class PaleoDistanceTransformAlgorithm : public PaleoSpecDrivenAlgorithm
{
  public:
    QString name() const override { return QStringLiteral("paleo_distance_transform"); }
    QString displayName() const override { return QStringLiteral("Paleo: Distance transform"); }
    QString group() const override { return QStringLiteral("Single factor"); }
    QString groupId() const override { return QStringLiteral("singlefactor"); }
    QString shortHelpString() const override;
    PaleoDistanceTransformAlgorithm *createInstance() const override { return new PaleoDistanceTransformAlgorithm(); }
    QVariantMap processAlgorithm(const QVariantMap &parameters, QgsProcessingContext &context,
                                 QgsProcessingFeedback *feedback) override;
};

// MinimumCurvature — 连续曲率张力样条网格化（Smith & Wessel 1990 / GMT
// surface 族，实现在 mincurvature.cpp，核在 gridsolver.h）。散点 → 平滑
// 曲面栅格；数据点约束在数据点位（Briggs/GMT 语义，非格内均值冻结）。
// CONSTRAINTS 的 break_line 为硬屏障（typed C1 词面，作输入消费）；其
// 它 type 对网格化无语义。输出栅格带 QC 元数据（张力/迭代数/收敛标记/
// 距数据距离统计）。网格规模守卫走 PaleoAlgoGuards（Issue #33 口径）。
// Params: INPUT (points), FIELD, CONSTRAINTS (lines, optional), TENSION
//         (double [0,1), default 0.25), MAX_SWEEPS (int, optional),
//         CELL_SIZE (double), OUTPUT (raster destination).
class MinimumCurvatureAlgorithm : public PaleoSpecDrivenAlgorithm
{
  public:
    QString name() const override { return QStringLiteral("paleo_min_curvature"); }
    QString displayName() const override { return QStringLiteral("Paleo: Minimum curvature gridding"); }
    QString group() const override { return QStringLiteral("Single factor"); }
    QString groupId() const override { return QStringLiteral("singlefactor"); }
    QString shortHelpString() const override;
    MinimumCurvatureAlgorithm *createInstance() const override { return new MinimumCurvatureAlgorithm(); }
    QVariantMap processAlgorithm(const QVariantMap &parameters, QgsProcessingContext &context,
                                 QgsProcessingFeedback *feedback) override;
};

// Production provider — replaces the spikes provider for real algorithms.
class PaleoProvider : public QgsProcessingProvider
{
  public:
    QString id() const override { return QStringLiteral("paleo"); }
    QString name() const override { return QStringLiteral("Paleo Workbench"); }
    void loadAlgorithms() override;
};
