// 层：测试壳
#pragma once

#include <QList>
#include <QString>

namespace PaleoTestBatch
{
  // 一个条目对应一个 QTest 测试类。Entry 只在被选中执行时构造测试对象；
  // 未选中的条目除一次函数指针登记外没有夹具副作用。
  using Entry = int (*)( int argc, char **argv );

  void registerTestCase( const QString &name, Entry entry );
  bool hasDuplicateNames();
  QList<QString> testNames();
  Entry entryFor( const QString &name );
} // namespace PaleoTestBatch
