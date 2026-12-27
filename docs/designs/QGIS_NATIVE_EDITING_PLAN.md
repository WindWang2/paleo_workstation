# QGIS 原版矢量编辑与古地理图数据接口

日期：2026-12-26。基线：master `3ea840c9`。

目标：编图图层和源汇图层都用 QGIS 桌面版的原版编辑工具；编辑成果能存回工程内古地理图库，并登记到 Data_service 的图件接口。

## 1. 现状（读源码得出）

| # | 事实 | 位置 |
|---|---|---|
| 1 | 编辑工具是按 QGIS 行为自写的：选择、加点线面、节点、移动、整形、分割、挖孔、删除。缺旋转、缩放、简化、复制移动、部件、填环、删环、偏移、修剪延伸、反转、分割部件、合并要素、剪贴板、圆弧／流式／形状绘制 | `src/ui/edittools/` |
| 2 | CAD 停靠窗已创建，但一直隐藏，没有打开入口 | `editingtoolbar.cpp` `sharedCadDock` |
| 3 | 源汇会话打开后直接对源、汇两层 `startEditing()`；编辑工具条把它们当作“外部会话”拒绝，全部编辑工具禁用。汇画完后只能删除，源点不能移动 | `sourcesinknativesession.cpp` `attach`；`editingtoolbar.cpp` `updateActionStates` |
| 4 | 汇的数据模型只有一个外环。内环和多部件在读回、存版本、导出时丢失。D61／D62／D63 三张真实图各有 1 个带内环的相面 | `sourcesinksystem.h`；`sourcesinkstore.cpp` `readGpkg` |
| 5 | 缺 `feature_id` 的要素在编辑命令之外补号，补号本身又进撤销栈，撤销后再次补号，用户撤不过去。分割和粘贴会留下重复 `feature_id` | `sourcesinknativesession.cpp` `stampMissingExternalMetadata` |
| 6 | 跨层拓扑要求相邻层也在编辑，但工具条只允许一个图层处于编辑，界面上用不到 | `editingtoolbar.cpp` `startEditing` |
| 7 | 导入的古地理图可以作底图编辑；编辑结果登记为新的 `edited_facies` 资产，不回到原图件 | `mappingworkbench_edit.cpp` |
| 8 | 主程序没有调用 Data_service 的 `findMaps`／`readMap`／`saveMap` | `src/` 全文检索 |

## 2. 原版编辑工具

### 2.1 引入方式

沿用属性表的做法（`vendor/qgis_attribute_table`）：从 QGIS `final-4_2_3`（`b041a18904`，GPL-2.0-or-later）取 `src/app` 原文件放入 `vendor/qgis_editing/`，保留版权头，附 `COPYING` 和 `README.md`。

| 组 | 文件 |
|---|---|
| 节点 | `vertextool/{qgsvertextool,qgslockedfeature,qgsvertexeditor}` |
| 环与部件 | `qgsmaptool{addring,fillring,deletering,addpart,deletepart}` |
| 变形 | `qgsmaptool{movefeature,rotatefeature,scalefeature,simplify,reshape,offsetcurve,reverseline,trimextendfeature}` |
| 分割合并 | `qgsmaptool{splitfeatures,splitparts}`、`qgsmergeattributesdialog`（含 `.ui`） |
| 形状绘制 | `maptools/qgsmaptoolshape*` |
| 公用 | `maptools/qgsavoidintersectionsoperation` |

不引入：点符号旋转与偏移（源方位已有旋转手柄）、倒角圆角、要素阵列、标注、网格。

`QgisApp` 由 `src/qgis/nativeeditinghost.{h,cpp}` 提供同名替身，只实现被引用的入口：`instance`、`cadDockWidget`、`messageBar`、`statusBarIface`、`vectorLayerTools`、`vertexEditor`、`addUserInputWidget`、`mapCanvas`、`pasteFeatures`、信号 `newProject`／`projectRead`。原文件只允许两类改动，逐条记入 README：去掉显式 moc 包含；`QgsVertexTool` 取可写图层时经替身过滤（保留“跨层”开关）。

合并要素、合并属性、复制移动照 `QgisApp` 对应函数移植到替身，注明来源。

### 2.2 手势台账

`src/qgis/editgesturejournal.{h,cpp}` 代替 `topologygesture`。原版工具会在一次手势里写多条命令、多个图层，也会从数值框和节点表提交，所以按撤销栈观察，不改原文件：

- 监听工程内处于编辑的图层的 `editCommandEnded`，把同一轮事件循环内的命令归为一个手势。
- 手势结束时运行守卫。相面分区走现有 `FaciesPartitionEditor::validate`；不通过则撤回整个手势、清掉重做项并说明原因。
- 一个手势含多条命令时，撤销和重做整组进行。任一图层的栈已变化则拒绝，并指出图层。
- 撤销、重做、保存前先同步收口未结束的手势。

### 2.3 编辑会话

- 会话统一由 `QgisEditingService` 开启，服务记录它开启的会话。工具条可以接管服务开启的会话；其他来源的会话仍不接管。
- 普通图层和源汇图层可以同时处于编辑，工具条跟随当前图层，与 QGIS 一致。约束图层和相面副本仍然独占。
- 保存、放弃只作用于当前图层；状态文字注明还有几个图层未保存。切换工程时逐层收尾。
- 源汇图层改为首次写入时才进入编辑。

### 2.4 工具与适用图层

| 工具 | 普通、源汇 | 约束 | 相面副本 |
|---|---|---|---|
| 节点（当前图层／所有图层） | 是 | 当前图层 | 当前图层，强制拓扑 |
| 移动、旋转、缩放、简化、整形、反转、修剪延伸、分割要素 | 是 | 是 | 否，用相面操作 |
| 复制移动、环、部件、偏移、分割部件、合并、剪切复制粘贴 | 是 | 否 | 否；可以复制 |
| 绘制方式：直线、圆弧、流式、贝塞尔、NURBS、形状 | 是 | 用约束页入口 | 直线、流式 |

几何类型和选择条件按 QGIS 的启用规则。禁用时给出原因。图层不支持曲线时按 QGIS 规则转为折线。

`PaleoAddFeatureTool` 改以 `QgsMapToolDigitizeFeature` 为基类。新增开关“绘制后填写属性”，默认关闭。`PaleoVertexTool`、`PaleoMoveTool`、`PaleoReshapeTool`、`PaleoSplitFeatureTool`、`PaleoRingTool` 和节点编辑占位件删除。单击删除及候选菜单保留。

### 2.5 界面

情境工具行（编辑态）：`编辑 · 选择 · 添加▾ · 节点▾ · 移动▾ · 删除▾ · 分割▾ · 合并▾ · 几何▾ · 剪贴板▾ · CAD`，其后是现有相面和源汇菜单。

- 添加▾：点、线、面，分隔，绘制方式，绘制后填写属性。
- 几何▾：旋转、缩放、简化、整形、偏移、反转、修剪延伸，分隔，加环、填环、删环、加部件、删部件。
- CAD：显示高级数字化面板，快捷键 F4。面板和节点表进右侧停靠区；数值输入框放在捕捉条右端。

图标用 QGIS 主题图标，菜单文字用中文源串。

## 3. 源汇

- `SinkFeature` 改为多部件、带内环。`schemaVersion` 升到 3，汇图层为 `MultiPolygon`。读 v1、v2 时自动转换；打开旧工作副本编辑时先升级。
- `feature_id` 在编辑命令内补号，与原操作同一步撤销。编号为空或与现有要素重复时分配新号。撤销、重做期间不补号；仍缺号的在保存前补齐。
- 源、汇图层使用 §2.4 的普通图层工具。源点可移动，汇可改节点、分割、合并、挖孔。
- 新增“从古地理图取汇”：对当前相面图层的选中要素生成汇，保留内环和部件，坐标转到工程网格，名称取相名，并记录来源图件、版本、要素标识和相码。来源图件有新版本时标为“来源已更新”，不自动改几何。

## 4. 古地理图库

`PaleoMapLibrary::storeEdited()`：把已登记的编图版本存入图库。

- 能从版本链找到来源图件时，默认存为该图件的新 `DERIVED` 版本；也可另存为新图件。
- 新版本沿用来源的原件引用和整理策略标记，重复导入同一原件仍判为“内容未变”。
- 当前版本含人工编辑时，“整理三级相”拒绝执行并说明原因，不覆盖人工成果。
- 副本正在编辑或有未完成的登记时，先提示保存。
- 命令 `compose.library.store`，位于“输出▾”。

## 5. Data_service 图件接口

`src/io/areamodelmaps.{h,cpp}` 封装 `findMaps`／`readMap`／`saveMap`，不改子模块。

- **登记：** 图库每个图件的当前版本对应一条 `GeologicalMap`。预览图为渲染的 PNG，来源文件为受管矢量文件，来源位置为图层名，配准状态为 1，配准文件为受管矢量文件自身。路径相对底座目录。
- **身份：** 按来源文件路径里的资产标识找到已有记录并更新，`mapId` 不变。
- **时机：** 导入、存入图库和打开工程后，由后台任务比对并补齐。没有底座库或工程只读时跳过。失败写入日志并提示，不影响图库。
- **读取：** 导入古地理图时可“从数据底座选取”，列出不属于图库的图件，按类型和层位筛选。选中项走现有导入流程，图名和层位取自底座记录。

VDB 沉积相（VDB_504）的文件格式尚未确认，本次不做。

## 6. 验收

| 项 | 通过条件 |
|---|---|
| 原版工具 | §2.4 每个工具从工具条触发、以画布事件完成一次编辑；撤销一次恢复原状 |
| 拓扑 | 两个普通图层共享节点，移动后两层一致；一次撤销同时恢复 |
| 相面 | 造成缝隙的节点手势被撤回，几何和历史长度不变 |
| 源汇 | 汇挖孔、分割、合并后存版本并重开，几何一致；`feature_id` 唯一；可一路撤销到起点 |
| 图库 | 用 D61 图：导入 → 编辑 → 存回 → 重开，图件数不变、版本加一；再次导入原件判为未变 |
| 底座 | 登记后 `findMaps` 能按层位查到；重复同步不新增记录；移动工程目录后路径仍有效 |
| 旧数据 | v2 源汇工程可打开、编辑、保存 |
| 门禁 | 源码门禁和受影响测试通过；浅色与深色截图检查 |
