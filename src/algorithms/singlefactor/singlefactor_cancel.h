// 层：数据
#pragma once

// PR-1.4：取消轮询 cancelled 自 singlefactor_internal.h 析出。
// singlefactor_internal.h 为 sidecar JSON 落盘引入 qgsprocessingalgorithm.h；
// 纯核 support.cpp / partition.cpp 只用 cancelled，改包含本头后不再传递依赖 QGIS，
// 使 paleo_algo_singlefactor_obj 保持纯核边界。

#include "types.h"

namespace paleo::singlefactor
{

/// 取消轮询：Control 带回调才视为取消。
inline bool cancelled( const Control *control )
{
  return control && control->cancelled && control->cancelled();
}

} // namespace paleo::singlefactor
