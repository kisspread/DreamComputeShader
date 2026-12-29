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

D3D12 下，每个管线实例的持久计数器共用一块缓冲。着色器仍按单个 uint 读写，原有 .dcomp 和外部 HLSL 无需修改。同一计算阶段读写不同计数器时，读端使用临时快照。临时计数器保持原有生命周期，其他 RHI 仍单独分配计数器。

每个实例输出组件有独立的 6 个 uint 历史记录。同一管线实例内，最多 2,730 份记录共用一页 64 KiB 的缓冲。复用位置时首次写入会重置历史。C++ 侧读取计数器建议用 FindSRV_RenderThread。直接取得底层缓冲时，需按 GetBufferOffset_RenderThread 返回的字节偏移读取，见 [RDG 示例](../api/index.md)。

运行 [RHI 回归](../contributing/testing.md) 后查看 index.json 中的 PackedStorage。该测试同时保留旧分配方式的对照缓冲，向 D3D12 查询 4 个计数器和 22 份实例历史合并前后的分配大小。进程显存还会受堆复用、在途命令、临时资源和其他编辑器分配影响。
