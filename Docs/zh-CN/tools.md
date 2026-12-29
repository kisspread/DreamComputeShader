# CLI、检查面板与 Dream MCP

独立的 `.skill/dcs.ps1` 支持明确传入 -Project 和 -EngineRoot，也能从当前目录、DREAM_MCP_PROJECT、引擎关联和安装路径查找。使用 Windows PowerShell 7.2 或更高版本。旧的 Scripts/dcs.ps1 入口仍可调用。

```powershell
./.skill/dcs.ps1 info
./.skill/dcs.ps1 check -All -Project $project
./.skill/dcs.ps1 lookup DCS3004 -Project $project
./.skill/dcs.ps1 inspect plugin:Basics/Hello.dcomp -Project $project -Offset 64 -Count 1 -Json
./.skill/dcs.ps1 preview plugin:Basics/Ripple.dcomp -Project $project -Steps 30
./.skill/dcs.ps1 profile plugin:Basics/Ripple.dcomp -Project $project -Steps 64 -Json
```

CLI 返回 0 表示操作完成，1 表示源文件错误，2 表示宿主或参数问题。`compare` 成功后还要读取 `data.equal` 判断结果是否一致。`-All` 只用于检查。成功时默认清理临时请求、报告及日志，预览图片会留在工程的 Saved/DreamMCP/artifacts。`-KeepLog` 保留本次日志。

## 十二个动作

| 动作 | 用途 |
|---|---|
| info | 查看版本和可用能力。CLI 可离线调用 |
| check | 静态检查资源、类型、触发器、输出和外部文件 |
| dump | 查看完整的执行计划与端口映射 |
| lookup | 查关键字、编译器诊断编号或管线的实际符号 |
| diagnostics | 检查当前源文件，同一进程内可返回与该版本相符的设备错误 |
| compile | 真正编译 HLSL 并核验资源反射，不执行算法 |
| preview | 查看纹理、缓冲区折线或实例 XY 分布 |
| inspect | 按偏移和记录数查看数据，纹理数组可选择切片 |
| step | 用指定步数推进隔离实例 |
| reset | 复位具名 MCP 会话。CLI 每次启动一个新进程 |
| compare | 逐字节比较两次执行结果，或与另一份兼容源码对照 |
| profile | 分别报告提交、等待和 GPU 时间戳区间 |

在本机的 [dream-mcp](https://github.com/TypeDreamMoon/dream-mcp) 里选择显式启用本插件的项目，使用 `dream_workspace status` 确认发现 `dream_compute`。服务端补充 help 和 reference，核心动作由 UE 提供。MCP 工具的例子如下。

```json
{"action":"step","args":{"file":"plugin:Basics/Ripple.dcomp","session":"pool","steps":30}}
```

同一进程再次使用 pool 调用 inspect 或 preview 时，默认不会额外推进。源代码变更后需要显式 reset。最多保留四个会话。会话不触碰当前关卡的 Actor。检查、预览和计时应在可信的文件中执行。涉及宿主纹理、外部数据和脏区的程序请在真实关卡中运行。

端点仅监听本机，拒绝浏览器 Origin 请求，每次请求都需要令牌。不要提交 Saved/DreamMCP 内的发现文件。可以在项目设置禁用端点，或用 -NoDreamMCP 启动。

## 计数器和实例历史的显存验证

D3D12 下，每个管线实例的持久计数器在共享缓冲中占用独立的连续区间。着色器仍按单个 uint 读写，原有 .dcomp 和外部 HLSL 无需修改。同一计算阶段读写不同计数器时，读端使用临时快照。临时计数器保持原有生命周期，其他 RHI 仍单独分配计数器。

每个实例输出组件有独立的 6 个 uint 历史记录。不同管线实例的记录可以共享一页。每页 64 KiB 可放 1,638 份历史记录及对应的间接调度参数。固定数量的输出直接使用 Shader 参数，场景写入从历史记录读取更新范围。复用位置时首次写入会重置历史。C++ 侧读取计数器建议用 FindSRV_RenderThread。直接取得底层缓冲时，需按 GetBufferOffset_RenderThread 返回的字节偏移读取，见 [RDG 示例](../api/index.md)。

运行 [RHI 回归](../contributing/testing.md) 后查看 index.json 中的 PackedStorage。该测试同时保留旧分配方式的对照缓冲，向 D3D12 查询 4 个计数器和 22 份实例历史合并前后的分配大小。进程显存还会受堆复用、在途命令、临时资源和其他编辑器分配影响。

## 间接调度和绘制性能

同一批次中的间接调度共享参数缓冲。计数器、线程组宽度和容量相同时可以复用命令，上传或改写计数器会使对应命令失效。临时计数器在每次调用时重新计算。D3D12 优先在切线缓冲尾部放置绘制命令。剩余空间不足时，跨管线的多个网格按 32 字节对齐共享独立参数页。如果全局只有一个网格需要独立绘制参数，仍需分配一页。

运行 Windows D3D12 的 All 回归，查看 DreamComputeShader.Indirect.Costs 的 DCS_GPU 和 DCS_ALLOC 记录。Prepare22 计时 22 个固定实例输出的准备阶段，Publish8 计时 8 个网格的发布阶段，均不含最终光栅化。Indirect64Queue 测量 32 次调用共 64 个交替调度。Arch24 两项在同一进程交替测试独立和内嵌绘制参数。队列时间戳包含提交空隙，比较时需留意显卡频率和其他进程的负载。

## 跨管线实例的 GPU 数据页

D3D12 上，每个实例的持久计数器按连续区间分配，区间长度向上取到 2 的幂。相同区间大小的实例共用 64 KiB 页。新页整体清零，回收的区间只清零自身。临时计数器、普通状态缓冲和纹理继续使用原有分配方式。历史页可容纳 1,638 个输出，独立绘制参数页可容纳 2,048 条命令。最后一个持有者释放后，缓冲返回 RDG 池。

C++ 调用方要保留所属的渲染状态直到排队的操作完成。仅持有底层缓冲引用不能保留其中的区间。按字节偏移读写计数器，禁止整页清零。

Windows D3D12 下运行 All 预设，在 DreamComputeShader.Pages.Scale 中查看 DCS_PAGES 记录。测试先保留 128 个独立实例，再扩展至 1,024 个，按 GPU 地址去重后统计 D3D12 持久缓冲分配量。每个实例有两个计数器、一份实例历史和一份无法内嵌的网格绘制命令。预热三轮后采样 15 轮，单位为微秒。tick_queue 包含逐实例提交的空隙，prepare 和 publish 分别计时实例准备和网格发布，不含光栅化。计时结束后逐实例回读核对。PageReuse 测试覆盖有渲染工作排队时的释放、区间复用、相邻实例隔离和跨页分配。

运行 Pages.Scale 时可给 D3D12 编辑器加 -DcsPagePair，在同一进程交替测量两种布局。private_prepare 和 private_publish 使用相同的几何和 Shader，给每个实例分配独立的计数、历史和绘制缓冲。这组对照只比较两段 GPU 工作，显存汇总不包含临时创建的对照缓冲。

## 跨独立管线统一提交

在游戏线程把同一批变化的实例收集成 TArray<FDreamPipelineCall>，每个实例加入一次调用，通过 FDreamPipelineGPU::ExecuteTogether(MoveTemp(Calls), Error) 提交。道路网格和河岸分块已使用此路径。调用方需保证实例地址在函数返回前稳定。不同程序可以一起提交，同一渲染状态在一组内只能出现一次。同一实例的多步计算仍用 ExecuteBatch。单独调用 Execute 会立即提交，现有 .dcomp 不用修改。详见 [C++ 调用示例](../api/index.md)。

游戏线程会先校验所有成员。校验失败时错误中给出从零开始的成员下标，不会提交半组任务。渲染期间的资源失效仍需检查日志。每组使用一条渲染命令，按每张图最多 256 个实例分段，并按预计临时资源和图规模提前拆分。独立实例最后一次写计数时可以按页合并上限检查，然后发布网格。中间步骤读取、外部纹理和异步事件会保留各自原来的顺序。

Windows D3D12 上运行 DreamComputeShader.Pages.Scale。DCS_SUBMIT 记录同一进程内交替测得的两条路径，预热三轮后各采样 15 次。cpu_game 是游戏线程打包与提交，cpu_render_span 是渲染线程两条标记命令间的耗时，gpu_queue 是 GPU 队列时间戳区间，cpu_to_gpu_complete 是从开始提交到测试栅栏完成的墙钟时间。后三项都可能包含等待，四项存在重叠，不能相加。

开发测试编辑器可以用 -DcsJobsPerGraph=32 改变每张图的实例上限，范围 1 到 256。-DcsGraphTimes 额外回放七轮，在每张图前后加时间戳。DCS_GRAPHS 报告图数量与各图耗时之和，排除了图与图之间的空隙，额外的标记会影响很小的图。

## 同构 Kernel 跨实例合并派发

继续使用 ExecuteTogether 即可启用自动合并。让同一编译模板创建的实例相邻提交，可以提高命中率。D3D12 下，同一程序、同一末尾直接计算步骤、同一范围大小的内联缓冲计算可按 2、4 或 8 个实例合并。派发的 Z 维选择不同实例，原程序仍看到原来的线程编号、起点、范围、标量参数和缓冲视图。首次命中可能需要编译额外的着色器变体，之后复用。

不满一组的尾部、外部 HLSL 入口、间接调度、纹理和采样器、异步事件、混合读写计数页或变体不可用时沿用原路径。更早的步骤保留原有顺序。PC D3D12 SM6 还可以独立合并网格发布，每次最多三个相同规格、绘制参数布局兼容的网格。顶点和法线未变化时，每次最多八个网格只更新索引与绘制命令。外部 HLSL 生成的网格也能使用发布优化。

开发编辑器运行 DreamComputeShader.Pages.Scale，加 -DcsFusionPair -DcsGraphTimes 在同一进程交替比较已批量提交但未合并派发的路径和自动合并路径。DCS_SUBMIT 记录耗时，DCS_FUSION 记录派发次数，DCS_GRAPHS 记录额外回放的图内时间。默认只改变计数，另加 -DcsFullMesh 会逐实例更新 8,192 个顶点和法线。-DcsNoMeshFusion 关闭网格合并，-DcsNoFusion 同时关闭两项。计时排除首次编译和最终光栅化。
