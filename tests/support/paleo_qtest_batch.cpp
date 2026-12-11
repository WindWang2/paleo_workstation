// 层：测试壳
#include "paleo_qtest_batch_registry.h"

#include <QHash>

namespace
{
  QHash<QString, PaleoTestBatch::Entry> &entries()
  {
    static QHash<QString, PaleoTestBatch::Entry> value;
    return value;
  }

  QList<QString> &orderedNames()
  {
    static QList<QString> value;
    return value;
  }

  bool &duplicateNames()
  {
    static bool value = false;
    return value;
  }
} // namespace

namespace PaleoTestBatch
{
  void registerTestCase( const QString &name, Entry entry )
  {
    if ( name.isEmpty() || !entry || entries().contains( name ) )
    {
      duplicateNames() = true;
      return;
    }
    entries().insert( name, entry );
    orderedNames().append( name );
  }

  bool hasDuplicateNames()
  {
    return duplicateNames();
  }

  QList<QString> testNames()
  {
    return orderedNames();
  }

  Entry entryFor( const QString &name )
  {
    return entries().value( name, nullptr );
  }
} // namespace PaleoTestBatch
