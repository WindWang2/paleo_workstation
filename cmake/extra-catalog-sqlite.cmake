# goal/catalog-sqlite — catalog 持久层换 SQLite（内存模型与查询 API 不变）。
# 方向 99 拆分：主 TU（open 编排/迁移/恢复）+ _schema（连接/DDL/事务）+
# _crud（upsert/delete/meta 写）+ _json（JSON 编解码/四表装载）；共享助手
# 在 catalogstore_internal.h（paleo::catalog_detail）。
target_sources(paleo_store_obj PRIVATE
  src/catalog/catalogstore.cpp
  src/catalog/catalogstore_schema.cpp
  src/catalog/catalogstore_crud.cpp
  src/catalog/catalogstore_json.cpp
  src/catalog/catalogstore_publications.cpp)

# #980 第二批：8 个 catalog/store QTest 共享一个 runner；ctest 名称、逐项进程、
# 输出文件、沙箱与 label 不变，只是不再重复链接 8 份 paleo_store 静态闭包。
# 合并资格已审计：测试类名唯一；同名 helper（如 uniqueConn）都在 anonymous
# namespace；无 QFINDTESTDATA/applicationFilePath/源码路径夹具依赖。catalog.sqlite
# 相关测试集中登记在此，零散旧注册（data-foundation/test-deepening 段）不再重复链接。
add_paleo_test_batch(tst_catalog_store_batch
  MODULE store
  LIBS paleo_store
  TESTS
    tst_catalog
    tst_catalog_catalogindex
    tst_catalog_integrity
    tst_catalogquery
    tst_catalogroles
    tst_catalogstore
    tst_datacatalog_sqlite
    tst_publication_receipt
  SOURCES
    tests/catalog/tst_catalog.cpp
    tests/catalog/tst_catalog_catalogindex.cpp
    tests/catalog/tst_catalog_integrity.cpp
    tests/catalog/tst_catalogquery.cpp
    tests/catalog/tst_catalogroles.cpp
    tests/catalog/tst_catalogstore.cpp
    tests/catalog/tst_datacatalog_sqlite.cpp
    tests/catalog/tst_publication_receipt.cpp)
