# DreamComputeShader

面向 UE 5.8.4 / Win64 / D3D12 的 GPU 计算管线插件。用独立的 `.dcs` 编排资源、事件和计算阶段。绘制时可以使用已有网格的实例，也可以把计算生成的顶点、法线和索引直接接入 UE。计算代码支持内嵌 HLSL 和外部 HLSL 入口。

本机使用引擎级安装。DCS 和 Compushady 各自独立维护在 X:/UnrealEngine/Engine/Plugins/Marketplace。项目直接启用 DreamComputeShader，编辑器浏览资产时勾选 Show Engine Content 和 Show Plugin Content。插件脚本默认使用 X:/MyUnreal/DreamComputeShader 作为示例宿主，可通过 DCS_DEMO_ROOT 覆盖。

本插件依赖 Compushady 与 UE 内置的 ProceduralMeshComponent。示例需要 Win64 D3D12 SM6。可直接打开 [DreamComputeShaderDemo](https://github.com/kisspread/DreamComputeShaderDemo) 中已配置依赖的工程。

## 运行示例

在内容浏览器开启 **Show Plugin Content**，进入 **Dream Compute Shader → Examples**，打开关卡并按 Play。标为编辑工具的示例也可以在编辑器视口使用。

| 场景 | 源文件 | 可试的修改 |
|---|---|---|
| `/DreamComputeShader/Examples/PipelineLab/L_SplineStairs` | [SplineStairs.dcs](DreamSource/Compute/SplineStairs.dcs) | 拖动样条，平处铺石、陡处出台阶和双侧扶手。把 LampEvery 从 5 改成 3，可单独重排灯具。 |
| `/DreamComputeShader/Examples/PipelineLab/L_Crowd` | [Crowd.dcs](DreamSource/Compute/Crowd.dcs) · [SeedCrowd.hlsl](DreamSource/Compute/SeedCrowd.hlsl) | 运行逐帧模拟，调 Speed 与 Count。实体状态保留在 GPU，绘制消费实例缓冲与有效计数。 |
| `/DreamComputeShader/Examples/PipelineLab/L_FishSchool` | [FishSchool.dcs](DreamSource/Compute/FishSchool.dcs) | 点击 Play，将鼠标扫过鱼群。附近的鱼会散开，移开后继续合群。`CursorRadius` 和 `CursorStrength` 控制鼠标作用的半径和强度。`Separation`、`Alignment` 和 `Cohesion` 分别控制鱼之间的避让、对齐与聚群。 |
| `/DreamComputeShader/Examples/PipelineLab/L_PlanterWorks` | [PlanterWorks.dcs](DreamSource/Compute/PlanterWorks.dcs) · [PlanterBotany.hlsl](DreamSource/Compute/PlanterBotany.hlsl) | 温室输送线持续出盆。点击 Play，按 C 切换混种、珊瑚、金黄、丁香四种配方。观察随后入线的盆怎样铺石、抽枝、长叶、开花。按住左 Shift 可让生产线以三倍速运行。手柄使用左侧面键、右肩键。 |
| `/DreamComputeShader/Examples/L_DreamGround` | [Ground.dcs](DreamSource/Compute/Ground.dcs) | 画路、擦路、抬高、压低、整平及烘焙 Static Mesh。新地面默认走 DSL，旧 HLSL 笔刷仍能加载。 |
| `/DreamComputeShader/Examples/PipelineLab/L_MedievalTown` | [MedievalTown.dcs](DreamSource/Compute/MedievalTown.dcs) · [城镇操作与生成规则](Docs/MedievalTown.md) | Play 中按 1/2/3 拖出路、墙或房排，4 选择整段。把路从一岸画到另一岸观察桥、桥墩与引道。 |
| `/DreamComputeShader/Examples/PipelineLab/L_RiverMarket` | [Villagers.dcs](DreamSource/Compute/Villagers.dcs) · [操作与验证](Docs/RiverMarket.md) | 点选过桥的村民，按 B 关闭主桥，看同一人改走上游桥。N 招募，X 让选中的人离场。 |
| `/DreamComputeShader/Examples/PipelineLab/L_WeaversWeir` | [浅水](DreamSource/Compute/ShallowBasin.dcs) · [布料](DreamSource/Compute/WindCloth.dcs) · [操作与验证](Docs/WeaversWeir.md) | 点击洗染池观察水波穿过导流口；按住空格使织物受风、碰到陶球，松手观察回落。1/2/3 切换总览、水池和布料镜头。 |
| `/DreamComputeShader/Examples/PipelineLab/L_StonewaterReach` | [山溪求解](DreamSource/Compute/Watershed.dcs) · [操作与复刻范围](Docs/StonewaterReach.md) | 双泉汇流、岩阶跌水、闸前蓄水和湿滩。按 G 开闸，T / Y 控制水源，R 从干地放水，Tab 检查活跃 tile。 |
| `/DreamComputeShader/Examples/PipelineLab/L_Cistern` | [Cistern.dcs](DreamSource/Compute/Cistern/Cistern.dcs) · [水箱、锅盆与浅水](Docs/Cistern.md) | 空格开关阀门，左键移动小盆，F 补水，D 排水，G 更换接水布局，Enter 自动演示。 |
| `/DreamComputeShader/Examples/PipelineLab/L_FireRing` | [FireRing.dcs](DreamSource/Compute/FireRing/FireRing.dcs) · [圆环与桶火](Docs/FireRing.md) | 左键移动，Shift + 左键旋转，滚轮调深度。B 显示流体截面，C 切换阻挡，空格播放演示。 |
| `/DreamComputeShader/Examples/PipelineLab/L_TorchFlow` | [TorchFlow.dcs](DreamSource/Compute/TorchFlow/TorchFlow.dcs) · [计算着色器](DreamSource/Compute/TorchFlow/TorchFlow.hlsl) · [使用说明](Docs/TorchFlow.md) | 单支和 20 支共用半精度分层管线。Play 后按空格自动演示。左键拖动火把，右键环绕，B 显示流体场，F 锁定面片朝向，H 重载管线。 |
| `/DreamComputeShader/Examples/PipelineLab/L_ArchWorkshop` | [拱墙管线](DreamSource/Compute/ArchWorkshop.dcs) · [网格接法与验证](Docs/ArchWorkshop.md) | 按 O 开关石墙拱洞，用左右键移动洞口，从背面看穿墙体。B 让墙身弯曲，V 直接从当前几何测量表面积与体积。 |

### 跨区物流实验

运行 [PlayLogistics.cmd](Scripts/PlayLogistics.cmd)，按 Tab 离开与返回站点。4,096 个站按 4 Hz 更新库存，当前观察位置只构建一套近景组件。按 V 显式核对 CPU 与 DCS 全网状态。[操作及验证](Docs/Logistics.md) · [管线](DreamSource/Compute/Logistics/Logistics.dcs)

### 体积云计算示例

[Cloud Surfing 管线](DreamSource/Compute/CloudSurfing/README.md) 用同一份 `.dcs` 编排五个计算阶段，读取二维天气图和三个带 mip 的 `UVolumeTexture`，依次完成大气查找、云光线步进与时域重投影，输出可供 UE 材质合成的云层。示例附带从上游源码烘焙纹理的脚本和宿主资源绑定说明。

### 试一次源码热更新

1. 在样条地图选择带有 Path 的 **Dream Pipeline Actor**，查看 Pipeline File 和 Last Work。建议把预设拷到工程自建目录，通过 Pipeline File 指向副本。
2. 修改 `SplineStairs.dcs` 中 ClassifySlope 对应算法（本预设的入口名为 `Classify`），或者更改它的每组线程数。保存后编辑器在实时模式中检测改动。源码或绑定出错时 Last Error 可查看诊断，上次成功的管线继续显示。
3. 修改资源连线、增减计算阶段或将同一份实例数据交给新的网格槽，均可在文本内完成。更改持久 Buffer 的数据布局时，用 Details 中的 **Reset GPU state and rebuild** 明确重新初始化。
4. `Scripts/dcs.ps1 check <文件>` 检查管线源码；换成 `dump` 可以查看生成的执行计划。设备端的 HLSL 编译与渲染通过实际加载验证。

[使用指南](Docs/PipelineQuickstart.md) · [语言规范](Docs/PipelineLanguage.md) · [地面操作和烘焙](Docs/GroundEditing.md) · [计划与变更](Docs/PipelineImplementationPlan.md) · [验证记录](Docs/PipelineValidation.md)

## 各层的职责

- **语言前端**解析、检查并生成类型化计划。独立于 DreamShader 插件，参考了 DreamShader 公开的 pass、HLSL 正文与诊断设计。Compushady 提供运行时编译与反射。
- **GPU 执行器**将计划提交给 RDG，处理资源访问、局部工作域、GPU counter 的间接派发、资源更新和持久状态。元素计数、线程组数和绘制实例数各自有明确用途。
- **运行时和编辑器工具**提供样条采样、固定步进、GPU 实例、规则网格和地面编辑。[运行时头文件](Source/DreamComputeShader/Public) · [编辑器工具](Source/DreamComputeShaderEditor/Public)
- **示例代码**位于 `DreamComputeShaderExamples`。可以从地形采样、路网输入，或水面网格恢复入手阅读。各关卡的 GameMode、操作面板和玩法规则也在这个模块中。[示例头文件](Source/DreamComputeShaderExamples/Public) · [实现](Source/DreamComputeShaderExamples/Private)
- **开发与验证**用 UE 自动化和真实 D3D12 编辑器验证，也可以借助示例工程自带的 Unreal Bridge。Compushady 固定到上游提交 `c3ef833`，保留 MIT 与第三方许可。GPU-PCG 的局部更新与常驻资源作为设计参照。

## 从示例接入 C++

自己的模块可以在 `Build.cs` 依赖 `DreamComputeShader`，通过 `ADreamPipelineActor::GatherSceneInputs` 上传命名 Buffer 和脏范围，或通过 `BindSimulationResources` 给管线绑定现成的 GPU 纹理。需要继承或直接调用下面的参考实现时，再加上 `DreamComputeShaderExamples` 依赖。

| 要接入的数据 | 参考实现 |
|---|---|
| 场景物件、笔划与局部重建 | [DreamMedievalTown.cpp](Source/DreamComputeShaderExamples/Private/Town/DreamMedievalTown.cpp) 将场景记录变成五组输入，更新发生变化的区间。 |
| 路网、状态事件与选中实体 | [DreamTownTraffic.cpp](Source/DreamComputeShaderExamples/Private/Town/DreamTownTraffic.cpp) 按版本上传路线，选中或退场时读取一条反馈。 |
| 地形、动态外部纹理与状态恢复 | [DreamWatershed.cpp](Source/DreamComputeShaderExamples/Private/Water/DreamWatershed.cpp) 将场景采样、闸门、水源与同一套管线连接。 |

## 脚本

[示例与验证脚本](Scripts) 可从 UE 的 Python 控制台以绝对路径运行，也可以通过 Unreal Bridge 的 exec-file 执行。生成阶段依赖 UE 的 Python Editor Script Plugin、Editor Scripting Utilities 和 Geometry Script。随插件发布的地图与资产可以直接打开。截图和测试结果写入当前项目的 Saved/Validation。

## 本机共享安装校验

在插件根目录用 PowerShell 7 执行以下命令。脚本只检查插件搜索目录，排除未参与加载的 Cook 和 Stage 副本。可用 -ProjectRoot 指定新的宿主目录。

```powershell
.\Scripts\CheckSharedPlugins.ps1 -CheckBuild
.\Scripts\CheckSharedPlugins.ps1 -CheckBuild -EditorLog X:\UnrealEngine\ZerolGames\ZerolUe\Saved\Logs\ZerolUe.log
```
