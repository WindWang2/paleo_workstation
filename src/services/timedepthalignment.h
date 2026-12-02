// 层：数据
#pragma once
#include <QStringList>
#include <QVariantMap>
#include <functional>
class DataCatalog;
namespace paleo {
QVariantMap timeDepthAlignmentOptions(DataCatalog *catalog,const QStringList &wellIds,QString *error);
// A successful SDK write may return a warning if the Catalog projection needs reopen recovery.
bool saveTimeDepthAlignment(DataCatalog *catalog,const QVariantMap &selection,QString *error);
// 时深口径确认后重建井上地震层位道：井上的 '地震层位'/'地震小层' 道与 '地震层位标志层'
// 是导入期按当时口径物化的，口径变了不会自己变。这里发布方案新修订并把物化后未被修改
// 的生成道原地刷新（道 id 不变）。只依赖工程路径，可在工作线程执行；summary 收
// matchedWells / refreshedTracks / tdPointsDropped / warnings 等摘要。
bool refreshSeismicStratigraphyTracks(const QString &projectDir,QString *error,
                                      const std::function<bool()> &cancelled={},
                                      QVariantMap *summary=nullptr);
}
