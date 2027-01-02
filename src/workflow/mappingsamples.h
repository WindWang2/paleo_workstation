// 层：功能
#pragma once

#include "../domain/timedeptool.h"
#include "../services/projectdata.h"
#include <gdal.h>
#include <cmath>
#include <limits>

// Validation and the publication gate must use identical depth/point/cell rules.
namespace MappingSamples
{
  class ResidualInputs {
  public:
    ResidualInputs(const ProjectDataFacade &data,const QString &horizon,const std::function<bool()> &cancelled={});
    QVector<WellTop> tops(const QString &well,QString &error) const;
    QVector<TdSample> timeDepth(const QString &well,bool &mdOnly,QString &error) const;
  private:
    const ProjectDataFacade &m_data;
    ProjectDataFacade::InterpretationPlan m_plan;
    std::function<bool()> m_cancelled;
    bool m_pinned=false;
    QString m_error,m_targetReference;
    QHash<QString,QVector<WellTop>> m_tops;
  };

  // TD 表 → TIME(ms)：走数据底座的 TimeDepthTool（plan §3：文件顺序、不排序、
  // 不外推）。分层 TVD 有效时查 TVD 列；TVD 空（-99999）改用 MD 对 MD 列。
  // TdResult.status 区分 无时深表/超出时深表/时深表无序，文案经
  // TimeDepthTool::reasonText() 取——剖面标层与残差共用这一个结果。
  inline TimeDepthTool::TdResult timeForTop( const QVector<TdSample> &td, const WellTop &top, bool mdOnly=false )
  {
    TimeDepthTool::TdResult none; // status=NoTable
    if ( td.isEmpty() )
      return none;
    TimeDepthTable table;
    table.rows.reserve( td.size() );
    for ( const TdSample &s : td )
    {
      TdRow row;
      row.timeMs = s.timeMs;
      row.tvd = s.tvd;
      row.md = s.md;
      row.hasTvd = !qIsNaN( s.tvd ); // NaN 透传 -99999/缺列 → 不进插值
      row.hasMd = !qIsNaN( s.md );
      table.rows.append( row );
    }
    if ( !mdOnly && !qIsNaN( top.tvd ) )
      return TimeDepthTool::interpolateTimeMs( table, top.tvd, /*useMd=*/false );
    if ( !qIsNaN( top.md ) ) // 分层 TVD 空 → MD 对 TD 的 MD 列兜底（plan §3）
      return TimeDepthTool::interpolateTimeMs( table, top.md, /*useMd=*/true );
    return none; // 分层两个深度都没有 → 按无时深表处理
  }

  // 井/分层的采样点：分层 X/Y 优先，缺省退井口。
  inline void pickSamplePoint( const ProjectWell &well, const WellTop *top, double *x, double *y )
  {
    if ( top && std::isfinite( top->x ) && std::isfinite( top->y ) )
    {
      *x = top->x;
      *y = top->y;
    }
    else
    {
      *x = well.surfaceX;
      *y = well.surfaceY;
    }
  }

  // 包含像元采样：左闭右开；恰在外边界上时归末像元（x==xmax→最后一列，
  // y==ymin→最后一行）。返回值区分三种结局——网外/空道/数值——
  // 前两种不算数值残差（autoplan §5C）。
  enum class SampleOutcome
  {
    Ok,
    Outside,
    Nodata,
  };

  inline SampleOutcome sampleRasterAt( GDALDatasetH ds, double x, double y, double *out )
  {
    if ( !ds || !std::isfinite( x ) || !std::isfinite( y ) )
      return SampleOutcome::Outside;
    double gt[6] = { 0, 0, 0, 0, 0, 0 };
    GDALGetGeoTransform( ds, gt );
    if ( gt[1] == 0.0 || gt[5] == 0.0 )
      return SampleOutcome::Outside; // 退化仿射：无像元可定
    const int cols = GDALGetRasterXSize( ds );
    const int rows = GDALGetRasterYSize( ds );
    if ( cols <= 0 || rows <= 0 )
      return SampleOutcome::Outside;
    const double xmax = gt[0] + gt[1] * cols;
    const double ymin = gt[3] + gt[5] * rows;
    // 恰在外边界 → 末像元。不取逐位相等：调用方若由 xmin+cols*dx 反推
    // xmax，浮点可能差 1 ULP——按 1 ULP 容差归边（audit #35 附注）。
    const double ulpX =
        std::nextafter( xmax, std::numeric_limits<double>::infinity() ) - xmax;
    const double ulpY =
        std::nextafter( ymin, std::numeric_limits<double>::infinity() ) - ymin;
    // 先在 double 域判界再转 int：超 int 范围的浮点转整是 UB（UBSan 报错）。
    double cf = std::floor( ( x - gt[0] ) / gt[1] );
    double rf = std::floor( ( y - gt[3] ) / gt[5] );
    if ( cf == cols && qAbs( x - xmax ) <= ulpX )
      cf = cols - 1; // 恰在外边界 → 最后一列
    if ( rf == rows && qAbs( y - ymin ) <= ulpY )
      rf = rows - 1; // 恰在外边界 → 最后一行
    if ( !( cf >= 0.0 && cf < double( cols ) && rf >= 0.0 && rf < double( rows ) ) )
      return SampleOutcome::Outside;
    const int col = static_cast<int>( cf );
    const int row = static_cast<int>( rf );
    if ( GDALGetRasterCount( ds ) < 1 )
      return SampleOutcome::Nodata;
    GDALRasterBandH band = GDALGetRasterBand( ds, 1 );
    if ( !band )
      return SampleOutcome::Nodata;
    float v = 0.0f;
    if ( GDALRasterIO( band, GF_Read, col, row, 1, 1, &v, 1, 1, GDT_Float32, 0, 0 ) != CE_None )
      return SampleOutcome::Nodata;
    int hasNodata = 0;
    const double nodata = GDALGetRasterNoDataValue( band, &hasNodata );
    // #165：像元按 GDT_Float32 读出，nodata 元数据是 double——先钳到 float
    // 精确比较（1e-6 容差对大数本来就失效）。
    if ( std::isnan( v ) || ( hasNodata && v == static_cast<float>( nodata ) ) )
      return SampleOutcome::Nodata;
    if ( out )
      *out = v;
    return SampleOutcome::Ok;
  }

} // namespace MappingSamples
