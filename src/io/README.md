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

## 解析 / 持久化读面（#1027 第一批）

`// io 角色：解析|持久化|导入编排` 是 io 内部的角色声明；声明为「解析」的文件不得 include 导入编排或持久化适配头（由 `tools/check_layering.py` 机械检查）。

井曲线/井表读面分成两层：

- `welllogread.h` / `wellfileparsers.h` 是纯格式解析门面：只按源文件字节解析，不知道 catalog、Data_service native model 或工程绑定；
- `projectwelllogread.h` / `wellfileread.h` 是工程内持久化感知读门面：先查 committed native model 绑定，损坏如实失败；未绑定的外部/遗留文件才回落纯解析。

带 catalog `nativeModel` 绑定的 committed native object，其曲线/表数据读取仍遵守 Data_service 的来源身份核验：外链源漂移时数据读取失败，不静默继续给旧快照，也不回退 RAW 掩盖。导入编排检查候选源文件时使用纯解析门面——候选字节是输入事实；只有工程数据消费面才把 committed native model 当作持久化事实。

解析器的大对象分配审计存放在 `largeallocationaudit.{h,cpp}`；`CacheBudgetManager` 只保留兼容转发。解析器不再为一条审计遥测反向依赖缓存预算/逐出基础设施。
