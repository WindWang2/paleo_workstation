// 层：组装根
// app/wellclusterwiring.cpp — 见 wellclusterwiring.h。
#include "wellclusterwiring.h"

#include "../catalog/datacatalog_api.h"
#include "workflow/capabilityhost.h"
#include "workflow/documentsession.h"
#include "workflow/wellclusteroperation.h"

#include <QPointer>

void installWellClusterCapability( paleo::capability::CapabilityHost *host, DataCatalog *catalog,
                                   paleo::document::DocumentSession *document, const std::function<bool()> &currentBinding )
{
  if( !host )
    return;
  const QPointer<DataCatalog> catalogGuard( catalog );
  const QPointer<paleo::document::DocumentSession> documentGuard( document );
  paleo::well_cluster::WellClusterProviders providers;
  providers.alive = [catalogGuard, documentGuard, currentBinding, catalog, document]() {
    if( !currentBinding() )
      return false;
    if( catalog && !catalogGuard )
      return false;
    if( document && !documentGuard )
      return false;
    return true;
  };
  providers.catalog = [catalogGuard]() { return catalogGuard.data(); };
  providers.document = [documentGuard]() { return documentGuard.data(); };
  providers.sourceResolver = [documentGuard]( const paleo::document::SourceRef &ref ) {
    return documentGuard && documentGuard->isOpen() ? documentGuard->source( ref ) : paleo::document::SourceRecord{};
  };
  host->registerExecutionAdapter( QString::fromLatin1( paleo::well_cluster::kCapabilityId ),
                                  paleo::well_cluster::wellClusterExecutionAdapter( providers ) );
}
