# 示例关卡与操作

先设置 DCS_DEMO_ROOT 指向示例项目，或从插件根目录运行 git config --local dcs.demoRoot <宿主路径>。使用自己的项目时直接打开关卡即可。

在内容浏览器开启 **Show Plugin Content**，进入 **Dream Compute Shader → Examples**，打开关卡并按 Play。标为编辑工具的示例也可以在编辑器视口使用。

| 场景 | 源文件 | 可试的修改 |
|---|---|---|
| `/DreamComputeShader/Examples/PipelineLab/L_SplineStairs` | [SplineStairs.dcomp](../../../DreamSource/Compute/SplineStairs.dcomp) | 拖动样条，平处铺石、陡处出台阶和双侧扶手。把 LampEvery 从 5 改成 3，可单独重排灯具。 |
| `/DreamComputeShader/Examples/PipelineLab/L_Crowd` | [Crowd.dcomp](../../../DreamSource/Compute/Crowd.dcomp) · [SeedCrowd.hlsl](../../../DreamSource/Compute/SeedCrowd.hlsl) | 运行逐帧模拟，调 Speed 与 Count。实体状态保留在 GPU，绘制消费实例缓冲与有效计数。 |
| `/DreamComputeShader/Examples/PipelineLab/L_FishSchool` | [FishSchool.dcomp](../../../DreamSource/Compute/FishSchool.dcomp) | 点击 Play，将鼠标扫过鱼群。附近的鱼会散开，移开后继续合群。`CursorRadius` 和 `CursorStrength` 控制鼠标作用的半径和强度。`Separation`、`Alignment` 和 `Cohesion` 分别控制鱼之间的避让、对齐与聚群。 |
| `/DreamComputeShader/Examples/PipelineLab/L_PlanterWorks` | [PlanterWorks.dcomp](../../../DreamSource/Compute/PlanterWorks.dcomp) · [PlanterBotany.hlsl](../../../DreamSource/Compute/PlanterBotany.hlsl) | 温室输送线持续出盆。点击 Play，按 C 切换混种、珊瑚、金黄、丁香四种配方。观察随后入线的盆怎样铺石、抽枝、长叶、开花。按住左 Shift 可让生产线以三倍速运行。手柄使用左侧面键、右肩键。 |
| `/DreamComputeShader/Examples/L_DreamGround` | [Ground.dcomp](../../../DreamSource/Compute/Ground.dcomp) | 画路、擦路、抬高、压低、整平及烘焙 Static Mesh。新地面默认走 DSL，旧 HLSL 笔刷仍能加载。 |
| `/DreamComputeShader/Examples/PipelineLab/L_MedievalTown` | [MedievalTown.dcomp](../../../DreamSource/Compute/MedievalTown.dcomp) · [城镇操作与生成规则](../../../Docs/zh-CN/examples/MedievalTown.md) | Play 中按 1/2/3 拖出路、墙或房排，4 选择整段。把路从一岸画到另一岸观察桥、桥墩与引道。 |
| `/DreamComputeShader/Examples/PipelineLab/L_RiverMarket` | [Villagers.dcomp](../../../DreamSource/Compute/Villagers.dcomp) · [操作与验证](../../../Docs/zh-CN/examples/RiverMarket.md) | 点选过桥的村民，按 B 关闭主桥，看同一人改走上游桥。N 招募，X 让选中的人离场。 |
| `/DreamComputeShader/Examples/PipelineLab/L_WeaversWeir` | [浅水](../../../DreamSource/Compute/ShallowBasin.dcomp) · [布料](../../../DreamSource/Compute/WindCloth.dcomp) · [操作与验证](../../../Docs/zh-CN/examples/WeaversWeir.md) | 点击洗染池观察水波穿过导流口；按住空格使织物受风、碰到陶球，松手观察回落。1/2/3 切换总览、水池和布料镜头。 |
| `/DreamComputeShader/Examples/PipelineLab/L_StonewaterReach` | [山溪求解](../../../DreamSource/Compute/Watershed.dcomp) · [操作与复刻范围](../../../Docs/zh-CN/examples/StonewaterReach.md) | 双泉汇流、岩阶跌水、闸前蓄水和湿滩。按 G 开闸，T / Y 控制水源，R 从干地放水，Tab 检查活跃 tile。 |
| `/DreamComputeShader/Examples/PipelineLab/L_Cistern` | [Cistern.dcomp](../../../DreamSource/Compute/Cistern/Cistern.dcomp) · [水箱、锅盆与浅水](../../../Docs/zh-CN/examples/Cistern.md) | 空格开关阀门，左键移动小盆，F 补水，D 排水，G 更换接水布局，Enter 自动演示。 |
| `/DreamComputeShader/Examples/PipelineLab/L_FireRing` | [FireRing.dcomp](../../../DreamSource/Compute/FireRing/FireRing.dcomp) · [圆环与桶火](../../../Docs/zh-CN/examples/FireRing.md) | 左键移动，Shift + 左键旋转，滚轮调深度。B 显示流体截面，C 切换阻挡，空格播放演示。 |
| `/DreamComputeShader/Examples/PipelineLab/L_TorchFlow` | [TorchFlow.dcomp](../../../DreamSource/Compute/TorchFlow/TorchFlow.dcomp) · [计算着色器](../../../DreamSource/Compute/TorchFlow/TorchFlow.hlsl) · [使用说明](../../../Docs/zh-CN/examples/TorchFlow.md) | 单支和 20 支共用半精度分层管线。Play 后按空格自动演示。左键拖动火把，右键环绕，B 显示流体场，F 锁定面片朝向，H 重载管线。 |
| `/DreamComputeShader/Examples/PipelineLab/L_ArchWorkshop` | [拱墙管线](../../../DreamSource/Compute/ArchWorkshop.dcomp) · [网格接法与验证](../../../Docs/zh-CN/examples/ArchWorkshop.md) | 按 O 开关石墙拱洞，用左右键移动洞口，从背面看穿墙体。B 让墙身弯曲，V 直接从当前几何测量表面积与体积。 |
| /DreamComputeShader/Examples/PipelineLab/L_Tide | [Tide.dcomp](../../../DreamSource/Compute/Tide/Tide.dcomp) · [水槽与白水](Tide.md) | 稀疏压力求解与白水粒子，F 切换可见性。 |

### 工坊草甸

在工坊的自然地形上靠近草坡，观察草根、风摆和岸边碎石。切换割草、清除和季节，检查编辑器与游戏近景。[草层接口和验证](Meadow.md) · [计算管线](../../../DreamSource/Compute/Meadow.dcomp)

### 工坊河岸

在梦境工坊绘制地图河流，观察两岸碎石、芦苇、草丛和矮柳的分布。主石和岸上岩体由 GPU 生成索引网格。[河岸数据和验证](RiverBanks.md) · [计算管线](../../../DreamSource/Compute/RiverBanks.dcomp)

### 工坊路网

在道路交汇处拖动控制点，观察转角铺装和双侧路缘如何随角度和宽度重新生成。[路网数据和验证](RoadMesh.md) · [计算管线](../../../DreamSource/Compute/RoadMesh.dcomp)

### 跨区物流实验

运行 [PlayLogistics.cmd](../../../Scripts/PlayLogistics.cmd)，按 Tab 离开与返回站点。4,096 个站按 4 Hz 更新库存，当前观察位置只构建一套近景组件。按 V 显式核对 CPU 与 DCS 全网状态。[操作及验证](../../../Docs/zh-CN/examples/Logistics.md) · [管线](../../../DreamSource/Compute/Logistics/Logistics.dcomp)

### 体积云计算示例

[Cloud Surfing 管线](../../../DreamSource/Compute/CloudSurfing/README.md) 用同一份 `.dcomp` 编排五个计算阶段，读取二维天气图和三个带 mip 的 `UVolumeTexture`，依次完成大气查找、云光线步进与时域重投影，输出可供 UE 材质合成的云层。示例附带从上游源码烘焙纹理的脚本和宿主资源绑定说明。

### 试一次源码热更新

1. 在样条地图选择带有 Path 的 **Dream Pipeline Actor**，查看 Pipeline File 和 Last Work。建议把预设拷到工程自建目录，通过 Pipeline File 指向副本。
2. 修改 `SplineStairs.dcomp` 中 ClassifySlope 对应算法（本预设的入口名为 `Classify`），或者更改它的每组线程数。保存后编辑器在实时模式中检测改动。源码或绑定出错时 Last Error 可查看诊断，上次成功的管线继续显示。
3. 修改资源连线、增减计算阶段或将同一份实例数据交给新的网格槽，均可在文本内完成。更改持久 Buffer 的数据布局时，用 Details 中的 **Reset GPU state and rebuild** 明确重新初始化。
4. `.skill/dcs.ps1 check <文件> -Project <宿主.uproject>` 检查管线源码；换成 `dump` 可以查看生成的执行计划。设备端的 HLSL 编译与渲染通过实际加载验证。

[使用指南](../../../Docs/zh-CN/getting-started/PipelineQuickstart.md) · [语言规范](../../../Docs/PipelineLanguage.md) · [地面操作和烘焙](../../../Docs/zh-CN/runtime/GroundEditing.md) · [计划与变更](../../../Docs/history/PipelineImplementationPlan.md) · [验证记录](../../../Docs/history/PipelineValidation.md)
