// 层：数据
#include "previewdoc.h"

// #977：独立小 TU 守住 previewdoc.cpp 的 file-budget 冻结值。
CatalogQuery PreviewDocService::catalogQuery() const
{
  return CatalogQuery(catalog());
}
