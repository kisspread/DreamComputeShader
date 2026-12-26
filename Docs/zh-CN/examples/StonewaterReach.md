# 石峡双溪

## 在工坊绘制的河道上使用

构建时同级目录中有 DreamGeology 河流 SDK，且已启用 DreamComputeShaderExamples 时，可在 **地图地形 → 选河流 → 石峡双溪** 切换。原图的水位、河床和岸线由地图图层决定。沿河道和横断面采样得到 192 × 128 的计算域，每条河分别保存水深、流量、泡沫和历史状态。[GuidedReach.dcomp](../../../DreamSource/Compute/GuidedReach.dcomp) 在 `init` 接收河床 `Bed`、目标水深和流速 `Profile`、方向和弯曲度 `Frame`。每次 `tick` 两次调用 [AdvanceWater](../../../DreamSource/Compute/Watershed.hlsl)，把结果写到位移、法线和流速纹理。流速为零时停算，地形编辑改变断面后重新初始化。

工坊的计算域按河长和宽度伸缩，水位向图层设定值回归，适合在固定河道内表现水流。显式闸门、自由漫溢、静态网格障碍物采集和检查点仍请使用下面的独立场景。[地图实现](../../../Source/DreamComputeShaderExamples/Private/Water/DreamGuidedReach.cpp) 共享原示例的求解器和水色计算，使用 [guided_water_material](../../../Scripts/Build/BuildStonewaterReach.py) 生成的 `M_GuidedReachWater`，在较长河道上按世界尺寸添加细波。无需重新生成原关卡。渲染设备验证可用 `DreamWorkshop.Rivers.ShallowFlow`。

## 独立场景

打开 `/DreamComputeShader/Examples/PipelineLab/L_StonewaterReach` 并点 Play。默认画面载入的是在这张河床上实际求解 36 秒后烘入关卡的水态。两股水从不同高程进入河谷，沿岩阶跌落，在闸前汇集；流量大时可经侧滩绕行。打开闸板观察下游水头，再停掉两股泉，比较正在流动的水和退水后留在岩石上的湿痕。

| 操作 | 作用 |
|---|---|
| **1 / 2 / 3 / 4** | 全景、跌水、闸口、下游滩地。滚轮调镜头视角。 |
| **G** | 开关实体闸板，同时切换求解器使用的真实地形高度。 |
| **T / Y** | 开关主泉 / 支泉。Alt + 左键可以搬动支泉。 |
| **D** | 开关下游抽排，Ctrl + 左键可挪动泵的位置。 |
| **L**，**逗号 / 句号** | 开关目标水位控制，或以 25 厘米步长降低 / 升高目标。控制点与泵共用位置，水面低于目标时补水，高于目标时排水。 |
| **点击 / Shift + 点击** | 在地形拾取点局部加水 / 抽水。 |
| **R / B** | 从完全干燥的河床重放 / 载入烘焙起点。干床重放沿用当前泉水和泵的设置。 |
| **P** | 暂停 / 继续演化；暂停期间仍可操作闸门与检查点。 |
| **K / J** | 显式记住 / 恢复水深、水平流量、泡沫、干岸湿痕、收支累计、内置水源设置和闸位。 |
| **Tab** | 从 GPU 取一次当前 tile 列表并描出其边界；再次按键收起，重开才取新快照。H 展开操作说明。 |

在编辑器额外放置 **Dream River Emitter**，可指定所属水域、半径和源强。正的源强加水，负的源强抽水。开启 **Control Level** 后，Actor 在水域局部坐标中的 Z 就是目标水位，移动 Actor 会更新作用范围或目标。预设的两股泉和下游泵以外，管线还可接收 16 个此类 Actor。检查点记录模拟状态，场景来源的独立 Actor 依然使用各自当前的变换与属性。

## 流动与地表

网格为 192 × 128，采样间距 20 厘米。宿主在初始化或手动 **Refresh Captured Terrain** 时向标有 `WatershedBed` 的碰撞三角形做竖直采样，每个位置取最高命中；另存带闸与不带闸的床面。普通演化从 GPU 常驻的高程 Buffer 读取，不会每帧回读水或重新采集整个场景。闸板切换只上传发生变化的各行。地形缺少覆盖会报告位置，保留上一次有效采样。[地形捕获与场景源](../../../Source/DreamComputeShaderExamples/Private/Water/DreamWatershed.cpp)

每格保存水深、两个方向的水平流量和泡沫。GPU 在相邻格面上计算质量与动量通量，处理水从湿区进入干区、阻壁和可选的东边界排水。一个 1/60 秒模拟步有两个流动半步。流速、陡落和水深参与生成泡沫，泡沫随流动传输并衰减。湿痕在退水后慢于水面消退。材质使用真实自由水面高度、法线、速度、泡沫与湿痕来决定哪儿显示水、哪儿只有湿岸。这种二维浅水模型可以贴着陡床表现跌水；飞离悬崖的独立水柱、翻卷与空气夹带需要其他表示。[处理管线](../../../DreamSource/Compute/Watershed.dcomp) · [数值内核](../../../DreamSource/Compute/Watershed.hlsl)

## 稀疏工作组

全域划为 24 × 16 个 tile，每块 8 × 8 个格点。每步扫描 384 个粗块，根据仍有水或湿痕的块、当前水源和一圈邻块，压出 `TileList` 和 GPU `TileCount`。水源处理、两次通量更新和显示逐一执行 `over=groups(TileCount)`，每个实际启动的工作组负责列表中的一个 tile。计数为零时细格求解发出零组，粗块扫描仍会运行。多道 pass 共用计数未改变的间接参数。`DenseMode=1` 强制把 384 个 tile 全列入，同一套公式可用来检查稀疏模式有没有漏掉波前。

## 保存与网格编辑

- **Save Opening Flow** 将当前的高精度水态嵌入此 Actor，保存地图后可在下次打开时接续。交互中的 K / J 是本次会话的精确检查点。改变实际床面并重新采样后，旧地形的检查点会被拒绝。
- **Bake Surface To Static Mesh** 在 `/Game/Dream/Bakes` 生成新的水面资产，网格顶点记录局部表面高度。材质槽 `ReachFlowV1` 标识顶点色编码：R/G 为有符号水平速度，B 为湿润度，A 为泡沫。速度量化步长约 3.15 cm/s。
- 在世界中摆放/旋转编辑后的网格，在河流 Actor 的 **Mesh Sources** 选择这些 Static Mesh Actor，再点 **Restore Surface From Meshes**。没有选择时可直接使用最近一次烘出的网格。工具读取实际网格三角形和组件变换，有重叠时保留最高面，按现有河床重新得出水深。普通未编码网格以静水导入，没有水面覆盖的格点清空。网格往返只携带湿面的有限精度数据，干岸历史和累计收支使用检查点保存。[编辑器网格工具](../../../Source/DreamComputeShaderExamples/Private/Water/ReachWaterMeshLibrary.cpp)

## 与 GPU-PCG 的关系及复验

本案例参考 GPU-PCG 的 `ShallowWater.usf`、`SparseTileDispatch.ush` 和 `ShallowWaterRestore.usf`，在 DreamComputeShader 内独立实现双向水位源、地形上的干湿前沿、紧凑 tile 间接派发、流速/泡沫/湿痕输出以及网格烘焙和复灌。数值公式、材质和演示地形按本工程重建。本工程用显式 CPU 三角碰撞采床，编辑器的网格复灌也在 CPU 重采样，上游则使用场景深度和 GPU 网格光栅化。两套烘焙格式独立。

在专用 D3D12 编辑器使用 Unreal Bridge 执行 [VerifyStonewaterReach.py](../../../Tools/Tests/Scenes/VerifyStonewaterReach.py) 可检查地形、稀疏与全域逐格对照、闸门、水源、收支、湿痕、泡沫和状态恢复。另有 [VerifyReachWaterMesh.py](../../../Tools/Tests/Scenes/VerifyReachWaterMesh.py) 检查可编辑网格往返；两者只在临时世界操作。原生自动化 `DreamComputeShader.Watershed.PlayerControls`、`DreamComputeShader.DCS.GPU.GroupCount` 与 `DreamComputeShader.Watershed.SparseTimings` 分别从游戏视口、GPU 工作组和 GPU 时间戳复验。

### 实机记录

- 独立碰撞探针对照 11 个地点，CPU 读到的地面与上传的 GPU 床高度最大差约 0.00011 厘米；整片高差约 7.61 米。将一块参与捕获的岩石抬高 55 厘米后，19 格床高确实改变。
- 从干地启用双泉，在离散探针的第 6 秒采样时观测到两水汇合，第 18 秒观测到水抵达下游池。累计输入约 19,961 升，计入抽排、出界与薄层消退后的水量残差约 4.7 毫升。用同一检查点对比闸门，2.33 秒时下游指定探区分别为关闸 0 升、开闸 93.38 升。
- 明确比较局部注入的四个时刻，压缩调度用了 16、16、24、31 个 tile。与使用同一算法并强制 384 个 tile 全启动的结果比较，水深、两个流量分量、泡沫及湿岸历史逐格一致。
- 编辑器烘出 9,729 个湿面三角形。在 3,979 个内部样本上，恢复后的水位最大差约 0.000015 厘米，流速最大差约 1.58 厘米/秒。重叠高面、组件旋转与无色普通几何的回灌均经过测试。

RTX 3090 Ti、UE 5.7.3 Development、D3D12。以下是 11 组交替计时的 GPU 图形队列区间中位数，每组连续 12 个固定步，表中折算为每个 1/60 秒模拟步。对照保留同样的 coarse scan、间接派发和数值代码，区别只有列出多少个组。地形捕获、CPU 读回和画面绘制在计时区间之外。

| 场景 | 紧凑调度块数 | 紧凑调度 | 强制全图（384 块） |
|---|---:|---:|---:|
| 干床、关闭所有水源 | 0 | 0.208 ms | 0.207 ms |
| 局部一团水 | 22–23 | 0.181 ms | 0.198 ms |
| 保存的双溪起始水态 | 189 | 0.202 ms | 0.202 ms |

本尺寸下，减少工作组确实减少了细格计算，预设水态的队列耗时却近似相同。读取表格时应保留调度、临时缓冲和 GPU 队列间隙等固定成本。原始分组样本保存在 `Saved/Validation/StonewaterReach/sparse-timings.csv`。
