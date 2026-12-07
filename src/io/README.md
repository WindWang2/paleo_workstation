# io 模块边界

`src/io` 只负责：

- 格式解析与写出（SEG-Y、LAS/LIS/DLIS、GeoJSON、GPKG 要素交换等）；
- 导入编排：staging catalog、journal、受管文件落位；
- 与文件/路径/缓存相关的数据访问适配。

以下职责不在 io：

- **约束 GPKG 持久化**：`src/metadata/constraintstore.{h,cpp}`，与 project/manifest/version store 同属持久化层；
- **资产/版本/链接注册表**：`src/catalog`；
- **工程与 SQLite 元数据**：`src/metadata`；
- **业务任务编排与发布**：`src/workflow`。

`DataImportService` 仍可协调 catalog/metadata，但必须通过 staging/journal 合约，不得把 GPKG schema、资产注册或版本发布逻辑下沉为 io 的隐式状态。新增解析器放 `src/io`；新增持久化 store 放 `src/metadata`；新增业务发布语义放 `src/workflow`。
