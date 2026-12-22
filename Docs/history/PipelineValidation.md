# DreamComputeShader v0.2 验证记录

## UE 5.8.4 迁移验证（2026-11-30）

Win64 源码引擎，RTX 3090 Ti，D3D12 SM6。编辑器目标编译通过，游戏目标下的 DreamGroundDemo、DreamComputeShader、DreamComputeShaderExamples 和 Compushady 运行时模块也已编译。验收使用 15 FPS 的编辑器和 PIE。

- 22 项 UE 原生功能测试通过，涵盖 DSL、GPU 调度与状态、拱墙、鱼群输入、城镇笔刷等。报告保存在工程的 `Saved/Validation/UE584/Native/index.json`。
- 13 组编辑器与场景回归通过，涵盖样条、地面、实例与索引绘制、盆栽车间、城镇、浅水、布料和静态网格导出。相同文件大小和时间戳下修改 DSL 后，编辑器自动载入了新算法，GPU 结果随之变化。各项数值保存在 `Saved/Validation/UE584/details.json`。

## UE 5.7.3 初版验收矩阵

2026-11-28。主工程 DreamGroundDemo，UE 5.7.3 源码构建，RTX 3090 Ti，D3D12 SM6。常规检查 15 FPS。发布运行时 DLL 的 SHA-256 为 `073273e0fc3adfc133495b38a2fa6ab03274b3a97dab57321a982b74d7b56a28`。

| 要求 | 实测证据 |
|---|---|
| 语言、入口与源码诊断 | Ground、SplineStairs、Crowd 三份独立 check/dump exit 0。语言原生套件 3/3；错误的临时资源读在文件 11 行 9 列报错，命令行返回 1。见 `Saved/Validation/DCS/LanguageVerification.json` 和同目录 .plan.txt。 |
| 有限计数、类型化记录与线程布局 | D3D12 测试覆盖请求 0、1、63、64、65，超容量截至 73；同一逐元素算法将 64 线程组改成 32 后数据正确。外部原始 HLSL 使用组内共享内存和同步屏障，实现自行控制尾组；声明组尺寸与反射不一致时报告错误。见 `DCS/FinalCompute/index.json`。 |
| 冻结插件后扩展 | 编辑器中生成全新的 .dcomp 与外部 .hlsl，增加临时 Buffer 和两道 pass，又给现有实例 Buffer 增加一个场景输出。状态值在兼容改动之间延续。文件大小和时间戳均保持不变的正文修改也通过普通编辑器 tick 自动应用。无效 HLSL 沿用旧版；改持久资源 ABI 要求显式重置。前后 DLL 哈希相同。见 `Saved/Validation/pipelines.json`。 |
| 样条增量更新 | 参考输入生成 21 块石板、32 级台阶、6 盏灯。局部移动时铺装处理 [6,136)，扶手处理 [5,137)，灯具 GPU 实测工作范围 [6,136)。扶手相邻端点误差约 0.0000051 cm。 |
| 必要的跨段传播 | 保持控制点数量，给上游恰好多加一级。远段台阶内容保持逐字相同，灯位的全局相位发生变化；该步灯具 GPU 工作范围扩展至 [0,391)。只改 LampEvery 时执行灯具分支，独立重建结果与增量结果匹配。 |
| 编辑生命周期 | 跨坡度阈值、插点、连续三个变形请求、缩短样条同时改灯距、撤销、保存重开，与从空状态全量重建逐项比较七种输出、类别及序号。退役槽位清除。 |
| GPU 到场景 | 场景深度捕获验证独立位置、非均匀缩放、稀疏隐藏、数量缩至 1、0、再次增长和 90° 旋转。计数从 3 缩至 1 时无需重写保留的前缀；已初始化的输出把全量通知夹至有效数。见 `Saved/Validation/instance-render.json`。 |
| GPU 到 gameplay | 10,000 个有效实体更新并写入实例区。无订阅时没有 CPU 事件交付；显式请求后在游戏线程得到 16 条 8 字节记录，源队列有 128 条可用。真实 PIE 世界中有 416 个活动实例，相位随游戏时间变化，并收到事件。见 `Saved/Validation/pipeline-play.json`。 |
| 事件积压 | 每实例 128 个待交付请求后，新请求返回队列满，拒绝的提交未改变 GPU 状态；排空并重试，拿到值为 129 的记录。见 `Saved/Validation/DCS/EventPressure.json`。 |
| 地面保留与迁移 | 23 项地面行为回归通过，包括默认 .dcomp、旧 HLSL、立即撤销、坏代码回退、脏区回读、带未完成笔触保存和静态网格导出。真实关卡视口按下、移动、释放测试通过。见 `Saved/Validation/DCS/FinalGround.json` 与 `FinalCompute/index.json`。 |
| 可直接打开的工程 | 在主编辑器中通过 Unreal Bridge 查到默认地图 L_SplineStairs、样条宿主和 L_Crowd。两份最终地图均在主工程重新加载、实际渲染并截图。记录在 `Saved/Validation/DCS/MainBridge.json` 和 `Saved/Validation/pipeline-demos.json`。 |

## 复验入口

后续双侧灯具验收使用同一运行中的 D3D12 编辑器。按钮打开了 VS Code 中 Actor 实际引用的 `SplineStairs.dcomp`。更新该 DSL 并重新初始化新增的持久状态后，示例关卡的 12 个点位生成 12 对灯具，每对灯具相距 184 cm。此次 DSL 更新前后运行时与编辑器 DLL 哈希均一致。管线回归共通过 46 项，包括对称位置、灯距变化、关闭两侧灯具和全量重建对拍。

- 通过 `Scripts/dcs.ps1 check|dump <path>` 复验编译前端。
- 在专用测试编辑器、启用 D3D12 的情况下，通过 Unreal Bridge 的 `exec-file` 调用 [VerifyPipelines.py](../../Tools/Tests/Scenes/VerifyPipelines.py)、[VerifyPipelinePlay.py](../../Tools/Tests/Scenes/VerifyPipelinePlay.py) 或 [VerifyInstanceRender.py](../../Tools/Tests/Scenes/VerifyInstanceRender.py)。这些脚本会切换关卡，并在完成后退出测试编辑器。
- 地面数值检查可用 `Scripts/RunVerification.ps1`。UE 原生测试过滤串分别为 `DreamComputeShader.Language`、`DreamComputeShader.DCS.GPU`、`DreamComputeShader.Editor.ViewportStroke`。
- `DREAM_PIPELINE_PREVIEW_ONLY=1` 环境变量让 [BuildPipelineDemos.py](../../Scripts/Build/BuildPipelineDemos.py) 重开现有示例并生成截图。准备恢复工程内容时，应保留自己的编辑。
- `Saved/Validation/DCS` 中保留 Insights 原始轨迹和导出。本文列出的实例数、写入范围和帧间行为属于正确性检查；不同机器、地图规模与图形配置的吞吐量需要分别测量。

## 实现界限

样条使用分段固定槽位和局部弧长近似。一次编辑中的多个离散改动目前会归并成一个连续区间，可能包含中间的未改样本。灯具放置由 GPU 计数决定计算区间；没有明确几何写入区间的间接输出，在发布到 GPU Scene 时使用保守的有效范围。计算阶段范围与最终场景写入量应分别查看。实例渲染使用宿主指定的局部包围盒。地面查询返回已提交快照，独立实例不自动附带物理、寻路或逐 Actor 生命周期。CPU 事件记录的槽位分配与算法由 HLSL 明确定义，异步结果受容量、交付上限和 GPU 完成次序约束。
