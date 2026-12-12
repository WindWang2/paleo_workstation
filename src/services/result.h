// 层：数据
#pragma once

// #982 批2：Result<T> canonical 位置下沉到 domain（最叶数据层）。
// catalog 若直接 include services/result.h 会形成 catalog⇄services 模块环；
// 保留本转发头是为了 #1176 已落地的 workflow 调用面与测试零迁移。
#include "../domain/result.h"
