# 从标准库开始

在 UE 5.8.4 的 DreamGroundDemo 工程打开 `/DreamComputeShader/Examples/PipelineLab/L_SplineStairs` 或 `L_Crowd`。编辑器和运行时共用 `DreamPipelineActor`，由 Actor 的 Pipeline File 决定执行哪份程序。脚本保存在 `Engine/Plugins/Marketplace/DreamComputeShader/Pipelines`，Actor 的 `plugin:` 路径从这个目录解析。自定义脚本可以使用工程相对路径或绝对路径。

## 修改一条样条

选中 **Dream Pipeline Actor**，在 Details 的 **Pipeline** 分类点击 **Open Pipeline File**，即可用文本编辑器打开当前 `Pipeline File`。按钮按加载管线时相同的规则解析 `plugin:`、工程相对路径和绝对路径。在 Windows 上优先使用标准安装位置的 VS Code，其次使用记事本。

在大纲中选中 Dream Pipeline Actor，再选它的 Path 样条组件。拖动一个控制点，或者在 Details 的 Parameters 中覆写标量。使用预设的材质、网格资产，也可通过 Mesh Slots、Material Slots 替换。在视口的 Realtime 开关打开时，编辑器会检测输入与源文件变化。变更核函数会重新编译对应的 GPU 程序；修改连线、事件或线程组也由文本完成。Last Error 保留诊断；修正后自动换用新计划。若更改持久数据布局，在 Details 明确选择 **Reset GPU state and rebuild**。

| 可覆写参数 | 单位 / 用途 |
|---|---|
| Spacing | cm，控制样条段内样本密度。每段最多 Slots Per Segment 个样本。 |
| StairGrade | 坡度绝对值（竖直增量 / 水平增量），默认 0.22。 |
| Width | cm，铺装与两侧栏杆之间的路宽。 |
| LampEvery | 正整数，每隔多少级台阶在左右两侧各放一盏灯，0 关闭两侧灯具。石板不计入序号。 |

样条适配器给每个控制点区间保留一段稳定地址。它用局部弧长表采样发生变化的曲线段，并把差异覆盖的连续区域上传。Samples.xyz 为格段中心，w 为格段长度（0 表示空槽）；Tangents.xyz 为单位弦向，w 为有符号坡度；EndpointSides.xy/zw 为两端横向单位向量。当前预设有 2048 个槽，默认每段 64 槽。超过输入容量会报错。跨段插入控制点可能改变后续段的槽号。

`SplineStairs.dcs` 将坡度分类、铺装、扶手和灯具分开。改 LampEvery 只运行灯具分支。手柄局部移动时，栏杆依赖范围比分类多相邻一格。灯的 GPU 前缀级数更新到与旧序列重新一致处。若上游多一级，灯的编号可一直变化到路径末端。光源预设输出的是可见灯具网格；真实光照可以由宿主另接。

## 运行实体模拟

`Crowd.dcs` 的 init 阶段引用 `SeedCrowd.hlsl` 的完整外部入口，后续两个 tick 阶段使用内嵌 HLSL。Agents 是持久数据，NextState 是当次计算的临时数据，Live 是 GPU 计数。调整 Count 和 Speed 可分别改变有效实例数和运动速度。初始 256 个实例，缓冲容量 16384。Run Simulation 控制自动 tick；测试可调用 StepSimulation 并传固定时间步长。

实例显示使用 UE 的 GPU Scene。每条 DreamInstance 记录含三个 float4：Position.xyz 是组件局部位置，w 大于 0 才显示；Rotation 为 xyzw 四元数；Scale.xyz 为各轴缩放。使用 UI 或 C++ 提供普通 Static Mesh。管线直接把这些记录提交给 GPU 绘制。当前几何采用声明容量和局部包围盒；不会为每个实例创建独立 Actor、游戏物理碰撞或寻路代理。

**取回玩法事件。** 示例声明 `output Laps=events(LapRecords,LapCount,limit=16);`。每个 `LapEvent` 有一个 uint AgentID 和一个 float Angle。当实体跨过一个完整转角时，内核在 GPU 上追加记录。C++ 可订阅 Actor 的 `OnGPUEvent`，也可通过 `RequestNextEvents("Laps")` 请求下一次提交的一个快照。游戏线程收到的包包含通道名、可用记录数、实际交付数、步长和字节数据。无订阅且无单次请求时只在 GPU 上计算。底层 `FDreamPipelineInvocation.Events` 同样支持纯 C++ 回调。读回采用有界暂存区，每实例积压达到上限则向调用方返回错误。

## 让实体响应鼠标

打开 `/DreamComputeShader/Examples/PipelineLab/L_FishSchool`，点击 **Play**，将鼠标缓慢扫过一团鱼。鱼会向指针周围散开，移开后继续按原有规则游动。编辑器的透视视口打开 **Realtime** 也能试。鱼群关卡在 World Settings 选用了 `DreamCursorGameMode`，它让本地玩家可以自由移动光标。已有可见光标的游戏可以沿用自己的控制器。

在 `.dcs` 声明 `param CursorActive : uint = 0;` 即可订阅光标。每次 tick，`DreamPipelineActor` 会为已声明的同名参数提供下列值。把标量绑定到对应的 `hlslfun`，再在 HLSL 中使用它们。

| 输入 | 含义 |
|---|---|
| `CursorActive` | 光标位于可交互视口时为 1。移出视口或在编辑器里拖动摄像机时为 0。 |
| `CursorX / CursorY / CursorZ` | 从指针像素反投影到相机近裁剪面的射线起点，使用 Actor 局部坐标，单位为厘米。 |
| `CursorDirX / CursorDirY / CursorDirZ` | 同一坐标系下的单位方向向量，从相机指向场景。 |

鱼群用每条鱼到这条射线的距离来计算排斥力。默认 `CursorRadius` 为 240 厘米，`CursorStrength` 为 540 厘米/秒²。把强度设为 0 可对照原有轨迹。其他模拟可以复用同一组输入，在自己的 HLSL 中决定响应方式。

## 盆栽生产车间

打开 `/DreamComputeShader/Examples/PipelineLab/L_PlanterWorks` 并点 Play。传送带上预放了不同生长阶段的盆，沿一个盆观察，能看到石子逐个落入、主茎长高、侧枝抽叶，最后枝梢上的花苞张开。C 键或手柄左侧面键切到下一档配方，依次为混种、珊瑚、金黄、丁香。配方只影响接下来进线的盆。按住左 Shift 或右肩键让输送速度变为三倍，松开后恢复。

生产节拍和工位连接在 `PlanterWorks.dcs`，植物形态在 `PlanterBotany.hlsl`。12 个盆位间距 105 厘米，默认速度 55 厘米/秒，约每 1.9 秒出一盆。槽位再次来到入口时会拿到新的生产序号。种子、品种、分枝连接点和盆面石子的局部布局在入线时确定，随后每帧只用输送进度驱动摆放和生长。子枝从正在伸长的父枝起点生长，叶柄和花托也跟随各自的枝条。

- 调节 Actor 的 `BeltSpeed` 可以改变整条线的速度。比较两次生产时，把 `Seed` 设为相同的值，重置管线，并使用相同的时间步与配方输入。
- 改株形时，先看 HLSL 的 `BreedPlant`，它决定成熟后的骨架、石子和着花枝。改萌芽与开花时机看 `GrowBranch`。这两处都支持文本热更新。已经存入 GPU 的基因和骨架会继续随老盆流过产线，重置可立即查看整批新形态。
- 盆器、石子、枝段、叶和三种花冠使用可替换的网格槽。当前实例记录提供位置、旋转和缩放，三种花色通过三个花冠网格输出。为同一花冠逐实例指定任意颜色，将需要扩展实例材质数据。

想看清单盆的石子、叶柄和花托，可以在编辑器大纲中选中相机 **Planter Works | Bloom Detail**，使用 **Pilot** 切到近景。生产线前方操作台的指示块会立即跟随配方切换，成品花色则要等新盆长到开花工位才能看到。

运行 [VerifyPlanterWorks.py](../Scripts/VerifyPlanterWorks.py) 可在独立编辑器的 Play 世界检查出盆、换种、重复生产和部件连接。

## 地面与管线工具

新增 Dream Ground 默认使用 `plugin:Ground.dcs`。Road 和 Shape 在相同脏矩形上按顺序更新跨帧的地面纹理。既有 `.hlsl` 笔刷入口继续可读，可在[地面编辑指南](GroundEditing.md)查看编辑、撤销和资产烘焙。

```powershell
.\Scripts\dcs.ps1 check X:\UnrealEngine\Engine\Plugins\Marketplace\DreamComputeShader\DreamSource\Compute\SplineStairs.dcs
.\Scripts\dcs.ps1 dump X:\UnrealEngine\Engine\Plugins\Marketplace\DreamComputeShader\DreamSource\Compute\Crowd.dcs
```

check 在独立进程中检查 DSL 结构和连接。dump 列出静态执行计划。HLSL 编译和反射一致性在目标 GPU 环境加载时检查。Actor 的 DumpPlan() 也返回最近一次执行的工作范围和关联资源。InspectFloats / InspectIntegers 是显式同步调试快照。详见 PipelineLanguage.md 的语法。
