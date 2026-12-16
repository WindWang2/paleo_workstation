// 层：数据
#include "constraintbarriers_grid.h"

#include <algorithm>
#include <cmath>

namespace paleo::algorithms
{

void supercoverPolylineCells( const QVector<QPointF> &vertices, double originX, double originYTop,
                              double pixelWidth, double pixelHeight, int cols, int rows,
                              const std::function<void( int, int )> &visit )
{
  if ( cols <= 0 || rows <= 0 || !( pixelWidth > 0.0 ) || !( pixelHeight < 0.0 ) || !visit )
    return;
  const double gridRight = originX + static_cast<double>( cols ) * pixelWidth;
  const double gridBottom = originYTop + static_cast<double>( rows ) * pixelHeight;
  // 空间判定契约（P1，pr457-closure）：「触及计算域」与计划侧
  // polylineTouchesRect 同为闭矩形；落在右/下边界上的点 clamp 进最后一列/行
  // 格——贴边屏障影响边缘格，不是域外。
  const auto colOf = [&]( double x ) {
    return std::clamp( static_cast<int>( std::floor( ( x - originX ) / pixelWidth ) ), 0, cols - 1 );
  };
  const auto rowOf = [&]( double y ) {
    return std::clamp( static_cast<int>( std::floor( ( y - originYTop ) / pixelHeight ) ), 0, rows - 1 );
  };
  // Liang–Barsky 裁剪到闭矩形（就地收缩 a/b；返回是否与域相交）。
  const auto clipToGrid = [&]( QPointF &a, QPointF &b ) {
    double t0 = 0, t1 = 1;
    const double dx = b.x() - a.x(), dy = b.y() - a.y();
    const double p[4] = { -dx, dx, -dy, dy };
    const double q[4] = { a.x() - originX, gridRight - a.x(), a.y() - gridBottom, originYTop - a.y() };
    for ( int i = 0; i < 4; ++i )
    {
      if ( p[i] == 0 )
      {
        if ( q[i] < 0 )
          return false;
        continue;
      }
      const double t = q[i] / p[i];
      if ( p[i] < 0 )
        t0 = std::max( t0, t );
      else
        t1 = std::min( t1, t );
      if ( t0 > t1 )
        return false;
    }
    const QPointF originalA = a, originalB = b;
    a = QPointF( originalA.x() + ( originalB.x() - originalA.x() ) * t0,
                 originalA.y() + ( originalB.y() - originalA.y() ) * t0 );
    b = QPointF( originalA.x() + ( originalB.x() - originalA.x() ) * t1,
                 originalA.y() + ( originalB.y() - originalA.y() ) * t1 );
    return true;
  };
  for ( int i = 1; i < vertices.size(); ++i )
  {
    QPointF a = vertices.at( i - 1 ), b = vertices.at( i );
    if ( !clipToGrid( a, b ) )
      continue;
    // supercover 整数误差项遍历：标记线段途经的全部格。穿格点（角点）时先跨
    // 竖格线再跨横格线——途经格链 (c,r)→(c+dc,r)→(c+dc,r+dr) 保持 4-连通
    // （屏障距离场不可对角穿透，45°/陡斜线不留对角漏格）；只触角点的另一侧格
    // (c,r+dr) 保持自由——贴墙探测格不因擦角被封。
    int c = colOf( a.x() ), r = rowOf( a.y() );
    const int cEnd = colOf( b.x() ), rEnd = rowOf( b.y() );
    const int dc = ( cEnd > c ) ? 1 : ( cEnd < c ? -1 : 0 );
    const int dr = ( rEnd > r ) ? 1 : ( rEnd < r ? -1 : 0 );
    const int dx = std::abs( cEnd - c ), dy = std::abs( rEnd - r );
    int err = dx - dy;
    visit( c, r );
    while ( c != cEnd || r != rEnd )
    {
      const int e2 = 2 * err;
      const bool stepX = ( c != cEnd ) && ( e2 > -dy || r == rEnd );
      const bool stepY = ( r != rEnd ) && ( e2 < dx || c == cEnd );
      if ( stepX )
      {
        c += dc;
        err -= dy;
        visit( c, r );
      }
      if ( stepY )
      {
        r += dr;
        err += dx;
        visit( c, r );
      }
      if ( !stepX && !stepY )
        break; // 防御：不推进即退出，避免异常输入死循环
    }
  }
}

} // namespace paleo::algorithms
