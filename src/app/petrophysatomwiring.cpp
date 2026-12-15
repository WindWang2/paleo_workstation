// 层：组装根
// app/petrophysatomwiring.cpp — 见 petrophysatomwiring.h。
#include "petrophysatomwiring.h"

#include "../catalog/datacatalog_api.h"
#include "workflow/capabilityhost.h"
#include "workflow/documentsession.h"
#include "workflow/petrophysatomoperation.h"
#include "services/petrophyscapabilityspec.h"

#include <QPointer>

void installPetrophysCurveCapability( paleo::capability::CapabilityHost *host, DataCatalog *catalog,
                                      paleo::document::DocumentSession *document,
                                      const std::function<bool()> &currentBinding )
{
  if( !host )
    return;
  const QPointer<DataCatalog> catalogGuard( catalog );
  const QPointer<paleo::document::DocumentSession> documentGuard( document );
  paleo::petrophys_atom::PetrophysAtomProviders providers;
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
  providers.sourceResolver = [documentGuard]( const paleo::document::SourceRef & ref ) {
    return documentGuard && documentGuard->isOpen() ? documentGuard->source( ref )
                                                    : paleo::document::SourceRecord{};
  };
  host->registerExecutionAdapter( QString::fromLatin1( paleo::petrophys_atom::kCapabilityId ),
                                  paleo::petrophys_atom::petrophysCurveExecutionAdapter( providers ) );
}
