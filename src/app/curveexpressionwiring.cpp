// 层：组装根
// app/curveexpressionwiring.cpp — 见 curveexpressionwiring.h。
#include "curveexpressionwiring.h"

#include "../catalog/datacatalog_api.h"
#include "services/curveexpressioncapabilityspec.h"
#include "workflow/capabilityhost.h"
#include "workflow/curveexpressionoperation.h"
#include "workflow/documentsession.h"

#include <QPointer>

void installCurveExpressionCapability( paleo::capability::CapabilityHost *host, DataCatalog *catalog,
                                      paleo::document::DocumentSession *document,
                                      const std::function<bool()> &currentBinding )
{
  if( !host )
    return;
  const QPointer<DataCatalog> catalogGuard( catalog );
  const QPointer<paleo::document::DocumentSession> documentGuard( document );
  paleo::curve_expr_atom::CurveExpressionProviders providers;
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
  host->registerExecutionAdapter( QString::fromLatin1( paleo::curve_expr_atom::kCapabilityId ),
                                  paleo::curve_expr_atom::curveExpressionExecutionAdapter( providers ) );
}
