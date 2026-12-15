// 层：组装根
// app/traceinversionwiring.cpp — 见 traceinversionwiring.h。
#include "traceinversionwiring.h"

#include "../catalog/datacatalog_api.h"
#include "services/traceinversioncapabilityspec.h"
#include "workflow/capabilityhost.h"
#include "workflow/documentsession.h"
#include "workflow/traceinversionoperation.h"

#include <QPointer>

void installTraceInversionCapability( paleo::capability::CapabilityHost *host, DataCatalog *catalog,
                                      paleo::document::DocumentSession *document,
                                      const std::function<bool()> &currentBinding )
{
  if( !host )
    return;
  const QPointer<DataCatalog> catalogGuard( catalog );
  const QPointer<paleo::document::DocumentSession> documentGuard( document );
  paleo::trace_inversion_atom::TraceInversionProviders providers;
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
  providers.sourceResolver = [documentGuard]( const paleo::document::SourceRef &ref ) {
    return documentGuard && documentGuard->isOpen() ? documentGuard->source( ref )
                                                    : paleo::document::SourceRecord{};
  };
  host->registerExecutionAdapter(
      QString::fromLatin1( paleo::trace_inversion_atom::kCapabilityId ),
      paleo::trace_inversion_atom::traceRelativeInversionExecutionAdapter( providers ) );
}
