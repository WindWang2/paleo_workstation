// 层：功能
#pragma once
#include <QString>
#include <QtGlobal>
class DataCatalog;
struct CatalogEntity;
namespace paleo::assetassociation {
struct Change {
  QString assetId, entityId, role;
  quint64 expectedSequence = 0;
  int sourceLink = -1; // -1 添加；其他值更改这条现有关联。
  bool primary = false;
};
bool apply(DataCatalog *catalog, const Change &change, QString *error = nullptr);
// #977：资料页链接对话框及其撤销记录（datalist_table）、实体面板在既无命令服务也无
// 撤销栈时的兜底新建（entitypanel_crud）经这组门面写 catalog——视图层不得直接调
// DataCatalog 写面（tools/check_catalog_writes.py 看守全部写方法）。逐参转发、不附加
// 校验：身份寻址与 catalog 在世判断由调用方完成，拒绝原因原样经 error 返回。
bool addEntity(DataCatalog *catalog, const CatalogEntity &entity, QString *error = nullptr);
bool attachLink(DataCatalog *catalog, int index, const QString &entityId, QString *error = nullptr);
bool setLinkUnresolved(DataCatalog *catalog, int index, QString *error = nullptr);
bool setLinkPrimary(DataCatalog *catalog, int index, QString *error = nullptr);
}
