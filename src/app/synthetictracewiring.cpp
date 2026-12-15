// 层：组装根
// app/synthetictracewiring.cpp — 见 synthetictracewiring.h。
#include "synthetictracewiring.h"

#include "../catalog/datacatalog_api.h"
#include "services/synthetictracecapabilityspec.h"
#include "workflow/capabilityhost.h"
#include "workflow/documentsession.h"
#include "workflow/synthetictraceoperation.h"

#include <QPointer>

void installSyntheticTraceCapability( paleo::capability::CapabilityHost *host, DataCatalog *catalog,
                                      paleo::document::DocumentSession *document,
                                      const std::function<bool()> &currentBinding )
{
  if( !host )
    return;
  const QPointer<DataCatalog> catalogGuard( catalog );
  const QPointer<paleo::document::DocumentSession> documentGuard( document );
  paleo::synthetic_atom::SyntheticTraceProviders providers;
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
    return documentGuard && documentGuard->isOpen() ? documentGuard->source( ref )
                                                    : paleo::document::SourceRecord{};
  };
  host->registerExecutionAdapter(
      QString::fromLatin1( paleo::synthetic_atom::kCapabilityId ),
      paleo::synthetic_atom::syntheticTraceExecutionAdapter( providers ) );
}
