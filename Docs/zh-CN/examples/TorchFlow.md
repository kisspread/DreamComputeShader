# TorchFlow · 二维流体火把

在 DreamGroundDemo 中启用 Show Plugin Content，打开 `/DreamComputeShader/Examples/PipelineLab/L_TorchFlow` 并点击 Play。关卡自带 DreamTorchGameMode，工程的默认地图不变。效果参考 @r4nM4_64 的二维流体火把演示，运行时不依赖视频或火焰序列帧。

本机可直接双击 [PlayTorchFlow.cmd](../../../Scripts/PlayTorchFlow.cmd) 观看循环演示。传入 `edit` 打开编辑器，`play` 进入交互，`grid` 查看 20 支独立火把。脚本使用本机源码版 `<EngineRoot>` 及插件所在的 DreamGroundDemo。

| 输入 | 功能 |
|---|---|
| 空格、R | 切换自动演示、重置为交互视角 |
| 左键拖动 | 移动火芯，松开后回中 |
| 右键拖动、方向键、滚轮 | 环绕和缩放 |
| 按住 A 或 D | 施加横风 |
| B、F | 切换黑底伪彩色流体视图、锁定或恢复面片水平朝向 |
| L、E | 切换无阴影点光源、三维火星 |
| H | 从磁盘重新编译当前火把的 DCS 管线 |

在自动演示的第 11 秒可以看到流体场，第 16 秒可观察侧面的薄片。手动测试时，先按 B 和 F，再用方向键环绕。DepthFade 只柔化与不透明物体的交界。面片俯仰最多跟随 32°，无法提供真实体积的遮挡、绕流和多视角视差。

## 修改管线

[管线](../../../DreamSource/Compute/TorchFlow/TorchFlow.dcomp) 每次 tick 执行一次 256×320 的模拟。中点回溯平流、热源与涡量约束、散度、12 次 Jacobi、投影共 16 个 pass，每个 pass 派发 32×40×N 组，每组 8×8×1 线程，N 为本批的火把数量。宿主以 60 Hz 固定步长累计，必要时通过 ExecuteBatch 一次补最多 4 步。`repeat(6)` 展开为 12 道压力计算。每层独立保存 Flow 和 Pressure。

- [TorchFlow.hlsl](../../../DreamSource/Compute/TorchFlow/TorchFlow.hlsl) 使用完整外部入口。DreamGlobals 的 c0、c1 为派发信息。Wicks 每层一个 float4，按顺序传入时钟、时间步和火芯横纵速度。平流使用 DcsLinearClamp。调整 ForceCS 中的浮力、冷却或涡量系数，保存并按 H。编辑器视口可选中 DreamFluidTorch 点击 Reload DCS。成功后沿用 Flow，重建内部压力历史。编译失败保留上次能运行的程序，查看 Last Pipeline Error 或 Output Log。
- [宿主](../../../Source/DreamComputeShaderExamples/Private/Fire/DreamTorchFlowDCS.cpp) 将 UE 的 RGBA16F Render Target 数组 绑定到 Flow，四通道分别为水平速度、上升速度、热量和烟量。Pressure 为 DCS 管理的 R32F 持久纹理。每支持久纹理约 0.9375 MiB，另有临时资源。火焰材质直接采样 Flow，不需要逐帧读回 CPU。
- [DreamFluidTorch](../../../Source/DreamComputeShaderExamples/Private/Fire/DreamFluidTorch.cpp) 管理随动面片、三维火星与模拟时钟驱动的点光源。运行中只走 DCS 计算路径。20 支场景用 `-game -TorchGrid` 复现，游戏线程在同一世界的 Actor 更新后统一提交每层输入。加 `-TorchSeparate` 以相同精度和同一镜头运行 20 个独立的单层求解器。批量模式在首次 Tick 前调用 `ADreamFluidTorch::BindBatch`，示例限定同一世界、相同更新频率的 1 至 64 支火把。
- [BuildTorchFlow.py](../../../Scripts/Build/BuildTorchFlow.py) 生成关卡及材质。只修改计算着色器时无需运行。修改 Incandescence.hlsl 或 Slate.hlsl 后才需更新嵌入材质的代码。重建会替换该示例生成的材质及带 TorchFlowLabGenerated 标签的对象。

## 验证

[ProfileTorchFlow.ps1](../../../Tools/Performance/ProfileTorchFlow.ps1) 顺序运行独立与批量两种模式，分别采集 12 帧，核对每帧的计算阶段数量与最后一张截图。`Saved/Validation/TorchFlow/BatchComparison.csv` 记录整个 GPU 帧、DCS 管线作用域总和及 WorldTick 范围，后者包含派发和同时段的其他工作。

用已编译的源码编辑器启动 DreamGroundDemo.uproject，传入 `-ExecutePythonScript="插件目录/Tools/Tests/Scenes/VerifyTorchFlow.py"`。脚本进入 PIE，检查纹理尺寸、灯光与显示切换、重载和内容浏览器数据源。结果在 `Saved/Validation/TorchFlow/PIE.json`。独立游戏模式传入 `-benchmark -fps=60 -TorchCheck` 可采集关键帧并自动退出。GPU 分析器中可查找 `Dcs.TorchAdvect` 到 `Dcs.TorchProject`。
