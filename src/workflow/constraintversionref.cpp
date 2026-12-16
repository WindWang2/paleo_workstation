// 层：功能
#include "constraintanalysisidentity.h"

#include "../catalog/datacatalog.h"

namespace paleo::constraint_identity {

QString resolveManagedVersionRef( DataCatalog *catalog, const QString &reference ){
  const QString ref = reference.trimmed();
  if( ref.isEmpty() || !catalog )
    return {};
  if( ref.startsWith( QStringLiteral( "catalog:" ) ) )
  {
    const QString id = ref.mid( 8 );
    return catalog->versionById( id ).id == id ? id : QString();
  }
  // 层键精确匹配：版本 extra 的 manifest_layer_id / layer_id 与引用一致。
  // 只认当前版本（消费的是「现在仍指向的」受管产物，不把历史候选全算父）。
  for( const auto &asset : catalog->assets() )
  {
    const auto v = catalog->currentVersion( asset.id );
    if( v.id.isEmpty() )
      continue;
    if( v.extra.value( QStringLiteral( "manifest_layer_id" ) ).toString() == ref ||
        v.extra.value( QStringLiteral( "layer_id" ) ).toString() == ref )
      return v.id;
  }
  return {};
}

} // namespace paleo::constraint_identity
