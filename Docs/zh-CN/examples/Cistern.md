# Cistern · 建造游戏的储水、泄流与浮物

在已有的 DreamGroundDemo 中打开 `/DreamComputeShader/Examples/PipelineLab/L_Cistern`，点击 Play。双击 [PlayCistern.cmd](../../../Scripts/PlayCistern.cmd) 会自动演示开阀、接水、漫流、漂移、关阀和重开，18 秒后留在交互模式。脚本也接受 `play`、`bank`、`spill`、`edit`，依次进入手动、20 台同屏、移开主锅直接放水和关卡编辑。可以通过 DCS_DEMO_ROOT 和 DCS_ENGINE_ROOT 选择示例宿主与引擎。

## 动手验证

| 输入 | 观察重点 |
|---|---|
| 空格或点击主水箱的红色手轮 | 开关阀门。阀门有行程，已经离开喷嘴的水会继续下落 |
| 1、2、3 | 阀门目标开度 25%、50%、100%。开度改变有效面积，水头决定射速 |
| F | 打开或关闭供水管补水。初始为有限水箱。补水在收支表中独立记账 |
| D | 启停右后方的排水格栅。只抽走附近已经流到地漏的水 |
| 左键拖动 | 移动三个小容器，改变它们接水的位置。大锅有固定支座 |
| G | 换一套布局并重置水量。大锅让开主射流，水直接打到地面 |
| 右键拖动或方向键、滚轮、V | 环绕、远近缩放、切换近景 |
| P、R、H、L、Enter | 暂停、重置、开关仪表、重载 DCS、开关自动演示 |

用 G 切到直排布局后按空格。先看空碗被前沿带走，再将小盆拖到射流落点，等它装入水后比较移动。试完按 F 维持供水，打开 D，观察局部排水和波纹。20 台模式的阀门联动，仪表只显示主箱的液位和流量。编辑器中可选中 Dream Cistern Lab 调整 Valve、Supply、Drain，Tank Count 在首次初始化时读取。

## 模型与取舍

每个水箱仅保留体积、阀门开度、出流速度和尺寸。一个区域共享地面网格。CPU 维护全部参与玩法的水量，DCS 消费快照生成细节，不在每帧回读 GPU。原有 [织染工坊](WeaversWeir.md) 和 [石峡双溪](StonewaterReach.md) 仍分别适合水池扰动和大地形流动。建造场景中容器随时可能挪动、蓄水和改变重量，因此这里为小尺度平底区域单独保留了可查询的 CPU 模型。

### 储罐与空中水柱

[水量与运动](../../../Source/DreamComputeShaderExamples/Private/Cistern/DreamCisternModel.cpp) 使用厘米、秒、升和千克。主箱内底面积 130×156 cm²，初始水柱高 148 cm，共 3001.44 L。出水口中心高出箱底 19 cm，半径 8 cm。大气连通时取水面高于出口中心的高度 h，射速约为 0.87√(2gh)，体积流量为 0.79 × 开度 × 出口面积 × 射速。0.87 与 0.79 是表现和流量调校参数，未经真实装置标定。计算依据见 [MIT OpenCourseWare 排空实验](https://ocw.mit.edu/courses/res-12-001-topics-in-fluid-dynamics-fall-2024/mitres_12_001_f24_appendix.pdf#page=8) 与 [OpenStax 伯努利方程应用](https://openstax.org/books/college-physics-2e/pages/12-3-the-most-general-applications-of-bernoullis-equation)。

水面降到出口中心就断流，约有 385.32 L 无法靠这个侧阀排出。启用供水后主箱上限为 90 L/s 的外部补水。每个物理步按实际流量扣减，生成携带体积和速度的水段。重力决定水段位置。穿过容器开口后，继续落到内壁或液面，再把水量转给容器。主锅和小盆都能二次溢流。同一份水可经过多次接取，因此累计接水与溢流计数不参加库存求和。

```text
初始水量 + 外部供水
  = 各箱剩余 + 空中水段 + 所有容器内水量 + 地面水量 + 地漏排走 + 越界溢出
```

### 地面和物体

[地面浅水](../../../Source/DreamComputeShaderExamples/Private/Cistern/DreamFloodGrid.cpp) 在 6.4×4 m 平底托盘上使用 128×80 个 5 cm 单元。每条边只存一份带符号流量，流出与相邻格流入共用同一数值。先更新压力梯度和阻力，再按出水格的可用水量缩放出流。参考 [de Almeida 等人的局部惯性方法](https://agupubs.onlinelibrary.wiley.com/doi/10.1029/2011WR011570)。这里加入游戏用途的限流、速度上限与阻尼，未对真实洪水数据校准。边缘超过 20 cm 的部分独立记入越界损失。

容器内腔近似圆台，底半径是开口半径的 75%。根据容积反求水位。根据[浮力与排水体积的关系](https://openstax.org/books/university-physics-volume-1/pages/14-4-archimedes-principle-and-buoyancy)，用自重加内部水重估计维持漂浮所需的吃水深度。水浅时保留触底摩擦，浮起后趋向局部流速。外部水位越过口沿可从地面积水反向进水。水箱支脚和固定锅底在网格中占有固体区域。移动容器采用阻力、近似浮力、圆形限位和液面裁切，不回写精确排水体积或船尾波。未实现翻覆、任意凹网格、密封气腔、完整刚体碰撞或多层楼板间的水路。

### 画面与性能

[图形管线](../../../DreamSource/Compute/Cistern/Cistern.dcomp) 使用两道计算，把 128×80 的水深、流速和泡沫重建到 256×160。第一道平流泡沫和湿痕，第二道输出法线、细波、可见性和水面高度。三张持久 RGBA16F 纹理共 0.9375 MiB，两张临时纹理共 0.625 MiB。每次活动上传约 160 KiB，另有 CPU 网格、几何和引擎资源。根据速度与入水能量生成最多 176 个装饰性飞沫，泡沫和这些水滴不重复计量。溢水汇成四个方向的水帘，速度与分配系数是近似；自由落体和落点交接仍由同一水量模型更新。技术参考 [Chentanez 与 Müller 的高度场与喷溅联合模拟](https://matthias-research.github.io/pages/publications/hfFluid.pdf)。本例使用程序化高光和透明混合，未做光线追踪折射。

- 物理固定 60 Hz，每帧最多补 6 步，超出时间记录为 DroppedSeconds。干地关阀不更新模拟。关闭后先走完在途水，等待流场稳定再休眠。开启地漏且已有地面水时保持更新。
- 20 台测试把 1 个主箱和 19 个线性尺寸为 31% 的辅助箱放在同一托盘。各箱分别计量，每个喷口有独立轨迹，水面重建只做一次。三种配置都包含模型绘制。单箱和多箱的相机取景不同，20 台干地与开阀才是同取景对照。
- 实际建造地图建议按连续地面、楼层和水路连通性划分区域。远处使用节点库存和累计过流量，近处才分配浅水网格。落水点需要按空间索引寻找可接水容器。楼板洞口用带流量上限的转移边连接。切换精度时传递体积和平均流量，保留未到达的水段。多个独立湿区、干湿区交接和镜头切换需要另外压测。

## 验收记录

本地 UE 5.8.4 Development Editor、Ryzen 9 5950X、RTX 3090 Ti、D3D12 SM6，1920×1080、100% 屏幕比例、离屏游戏模式。活动场景先推进 10 秒使水域铺开。每种工况记录 300 帧和 12 次 ProfileGPU，固定模拟时间步，未同时录制视频。以下均为毫秒。

| 工况 | 水体 Actor 更新中位 / P95 | 整帧时间中位 / P95 | 整帧 GPU 中位 | DCS 水面中位 |
|---|---:|---:|---:|---:|
| 20 台关阀干地 | 0.0002 / 0.0005 | 4.55 / 6.85 | 3.88 | 无派发 |
| 1 台放水 | 0.61 / 0.78 | 4.55 / 6.65 | 3.95 | 0.02 |
| 20 台放水 | 0.82 / 1.04 | 4.90 / 6.84 | 4.18 | 0.02 |

Actor 更新是游戏线程在 Cistern Tick 内的计时，包含水量、网格、飞沫与提交，不含所有引擎工作。整帧时间来自 UE CSV 的 FrameTime。GPU 列来自 ProfileGPU，记录精度 0.01 ms。各列可能并行，不能直接相加。20 台活动状态最慢帧 8.96 ms，未丢模拟步。按 60 FPS 的 16.67 ms 作为暂定验收线。本次没有测试低端 GPU、不同地图、打包版本或完整游戏。

单箱持续放水约 15 秒，大锅、浅盆和铜锅分别蓄水 129.04、16.72、18.83 L。黄碗漂移 174.57 cm，最大抬升 2.50 cm。测试期间每 30 步抽查的最大水量误差约 1.0×10⁻¹¹ L。该误差说明内部收支一致，不能代表现实流量预测精度。

## 复验

1. 从源码版编辑器运行自动化过滤器 `DreamComputeShader.Cistern`，含地面收支、波传播与障碍、容器和浮力、共享区四项测试。
2. 编辑器命令行加 `-ExecutePythonScript="插件目录/Tools/Tests/Scenes/VerifyCistern.py"`，检查 PIE、补水、停止、重置、热重载和资产访问。
3. 运行 [ProfileCistern.ps1](../../../Tools/Performance/ProfileCistern.ps1)，随后运行 [ReadCisternFrames.py](../../../Tools/Performance/ReadCisternFrames.py) 提取 CSV。结果位于宿主 `Saved/Validation/Cistern` 的 `Performance.csv` 和 `FrameSummary.csv`。
4. `-game -CisternCheck -benchmark -fps=60` 采集演示关键帧并退出。加 `-CisternBypass` 可检查直接冲击地面的对照。生成脚本 [BuildCistern.py](../../../Scripts/Build/BuildCistern.py) 只用于重建此示例，运行会替换生成材质和带 CisternGenerated 标签的对象。
