# Tide · 三维水槽实验

[参考演示](https://x.com/zivnadav/status/2132523127326306730)来自 Nadav Ziv。这个实验使用自己写的 DCS 管线和解析几何来研究相似的水体行为。没有引入原视频素材或作者的代码。旧的 ShallowBasin、Cistern、Verdant 仍各自独立。

## 打开关卡

使用本机源码版 UE 5.8 和已有的 DreamGroundDemo.uproject。双击 [PlayTide.cmd](../../../Scripts/PlayTide.cmd) 自动巡航。加参数 `play` 进入单侧溃坝手动模式，`edit` 打开编辑器。也可以在内容浏览器中显示插件内容，打开 `/DreamComputeShader/Examples/PipelineLab/L_Tide` 再播放。编辑器静止预览只展示初始蓄水状态。

| 按键 | 用途 |
| --- | --- |
| 1 | 单侧水柱溃坝，观察绕柱、撞壁和回卷 |
| 2 | 摇摆水槽，水箱坐标系中的重力方向连续变化 |
| 3 | 两侧水墙同时释放，在中间碰撞形成向上水幕 |
| 4 | 绿水浮艇。W/S 前进与倒车，A/D 控制转向，松开后恢复自动驾驶 |
| 鼠标左键 | 在静水位投影附近施加一次局部冲量，激起水花 |
| Q / E | 按住施加额外倾斜，松开后平滑复位 |
| 右键拖动、滚轮 | 旋转与缩放。推近到距离小于 38 个网格单位时，光学机位进入槽内，抬头可观察水面内反射。退远即可退出 |
| F、C | 分别开关白水和焦散的显示，不改变主流体状态 |
| 空格、R、T、H | 暂停、重放当前实验、切换每 6.5 秒巡航、隐藏操作提示 |

## DreamSFX 实时水声

在 DreamGroundDemo 中播放本关卡，声音随粒子运动变化。通过右键和滚轮改变听音方向与距离，潜入水面后高频衰减，空格暂停时声音淡出。F 只改变光学显示。命令行 `-TideNoAudio` 关闭本示例的声音及其采样。独立安装 DCS 的工程可以不安装 DreamSFX。

宿主订阅 `ADreamTide::OnAcoustics` 后，每三个模拟步最多提交一次 `listen`。它从 204,800 个主粒子中固定抽样 32,768 个，汇总运动能量、速度突变、含气量和能量中心。独立白水提供累计的飞沫发射、落水和气泡上浮次数。相机按光学坐标变换在求解网格上查询局部密度。每包回传三条 uint4 和一个计数器，按 72 Hz 推进时约 1.22 KiB/s 的有效载荷，最多四包在途。暂停、换场、重置时作废旧回调。GPU 回读异步完成，音频响应会受渲染和混音缓冲延迟影响。

声音方向由能量中心近似，多个浪峰可互相抵消。水下滤波取自单点密度。这里没有求解声波传播、遮挡或多声源反射。更多接线和验证方式见宿主工程的 `DSFX/Tide` 和 `Scripts/VerifyTideAudio.py`。

### 摇摆水槽

使用 `PlayTide.cmd slosh` 直接进入第 2 个场景，持续摇晃。每次声音采样在两端各取 60 cm 的范围，统计流向端壁的速度和沿壁上冲的速度，退水时降低权重。两个值复用动力浮艇的回读字段。宿主把左右端的能量交给独立的 `tide.slosh` 声音图，按观察方向投影声像。浪头靠近端壁时出现重音，水退开后才允许再次触发。可用 Q/E 改变倾角，或用鼠标激浪观察变化。

### 动力浮艇

第四个场景在螺旋桨后方读取九个网格单元，结合艇速、相对水速和局部水量生成尾流强度。强度与艇尾坐标占用原有回读包的两个预留字段。宿主据此定位低频翻滚、叶片调制和高频水雾。其余三个场景的 wake 保持为零。

## 计算路径

- [DreamTide.cpp](../../../Source/DreamComputeShaderExamples/Private/Tide/DreamTide.cpp) 把输入和固定时间步打包给 DCS，按 72 Hz 推进，每帧最多 4 步。短时卡顿后保留未执行的步数，逐帧追赶，最多积压半秒，防止长暂停之后无限追赶。相机、输入、暂停和场景重置由 UE 处理。主循环不将粒子从 GPU 回读到 CPU。
- [Tide.dcomp](../../../DreamSource/Compute/Tide/Tide.dcomp) 分离 reset、solve、surface、按需采样的 listen 和仅诊断时启用的 audit。每个求解步先清空网格，再做粒子到网格、散度计算、20 次 Jacobi 压力迭代、速度修正、浮艇和网格到粒子传递。每个绘制帧只重建一次体积与焦散。
- [Tide.hlsl](../../../DreamSource/Compute/Tide/Tide.hlsl) 使用 204,800 个固定数量的三维粒子和 80 × 40 × 40 的同位网格，质量、动量通过固定点原子加法累积。流体用混合 FLIP/PIC 更新，稀疏的飞溅粒子在重力下运动。碰撞、近表面速度及螺旋桨影响粒子含气量，泡沫随粒子移动并衰减。含气量用于驱动独立白水的发射。
- 体积重建将粒子投到 160 × 80 × 80 的密度场，滤波后把 80 层数据打包到 1600 × 640 纹理。焦散根据局部密度梯度折射入射光，再把能量累积到 480 × 240 池底纹理。这是单方向、单次折射近似，悬空水幕会优先使用最上层表面。
- [Lens.hlsl](../../../DreamSource/Compute/Tide/Lens.hlsl) 在 UE 材质中沿相机射线遍历密度场，定位空气与水的界面。计算菲涅耳反射、折射、全内反射、按光程吸收、水中泡沫和喷雾，最多追踪三段路径。水箱、立柱、浮艇与摄影棚按解析几何求交。启动脚本在本进程中启用 FXAA，减少这类材质里高速水花的时间累积残影。

## 帧时间、稀疏求解和白水

- **帧时间**　默认启动脚本将上限设为 120 FPS，保持 FXAA 和 100% 分辨率比例。DX12 离屏运行时，渲染线程依次写入三个 GPU 完成标记，复用槽位之前只等最旧的未完成标记。这样可以在没有正常窗口呈现的情况下限制队列积压。普通窗口沿用 UE 的呈现同步。命令行 `-TideUnpaced` 只关闭该离屏保护，适用于同一版本的对照测试。
- **稀疏压力计算**　散度阶段把全槽划成 2,000 个 8 × 4 × 2 的区块。每个工作组只把有液体的区块写入 GPU 列表，DCS 的 `groups(UsedBlocks)` 通过间接调度把同一张列表用于 20 轮压力迭代和速度修正。散度计算同时记录六个相邻单元的液体掩码。干区清空旧压力和速度修正，防止退水后遗留数据。网格地址和存储保持固定，粒子投射、网格分类、散度与光学重建仍覆盖全域。`-TideDense` 强制派发全部区块以核对结果。
- **独立白水**　[Whitewater.hlsl](../../../DreamSource/Compute/Tide/Whitewater.hlsl) 使用 32,768 个固定槽位，每个槽位维护位置、速度、三态标识与寿命。飞沫受重力和空气阻力作用，入水时按密度与冲击速度转为泡沫或气泡。泡沫跟随表面，气泡随流体上浮，浮出后重新变成泡沫。粒子从主流体读取速度和密度，不参与压力求解或改变主流体质量。光学重建用三个饱和 10 位通道合并白水，极端争用时允许舍弃部分光学贡献。`F` 只切换显示，`-TideNoSecondary` 关闭独立白水的演化与发射。
- **存储预算**　模糊中间缓冲从 float4 缩为 float2，焦散查询只需要一个 float 密度值。按声明容量计算，两项共节省 19.53 MiB。白水的粒子状态和光学分箱另占约 4.91 MiB。RDG 可复用中间存储，真实显存峰值需通过工具单独测量。

## 适用范围

水槽约为 8 × 4 × 4 米。场景固定在世界原点。当前材质使用包围相机的立方体作为射线入口，渲染的是独立实验场景，未接入任意 UE 场景几何或 Chaos。不能直接把这个 Actor 复制到其他地图来淹没真实关卡里的物体。浮艇从四个采样点获取浮力和水流，通过近似船体和螺旋桨向流体施力，支持平移、升沉和偏航，未解算独立俯仰和横滚。船体外观与碰撞代理有差异。极端冲击、贴壁或超近距离可看到网格和体积采样痕迹。这里优先验证单个近景水体，暂未与 Dream Simulation 的库存守恒系统连接。

## 修改和验证

在插件目录使用 PowerShell 7。连续帧测量脚本还需 Python 3，统计使用标准库。各命令独立执行，避免两个 GPU 测试同时运行。

```powershell
pwsh -File Tools/Performance/VerifyTideGPU.ps1
pwsh -File Tools/Performance/MeasureTideFrames.ps1 -Mode Paced
pwsh -File Tools/Performance/MeasureTideFrames.ps1 -Mode Unpaced
pwsh -File Tools/Performance/MeasureTideFrames.ps1 -Mode Target120
pwsh -File Tools/Performance/ProfileTide.ps1
pwsh -File Tools/Performance/ProfileTide.ps1 -Dense
pwsh -File Tools/Performance/ProfileTide.ps1 -NoSecondary
```

- [VerifyTideGPU.ps1](../../../Tools/Performance/VerifyTideGPU.ps1) 对每种模式运行四个场景，每 36 个模拟步异步读取一条 64 字节报告。比较所有主粒子的位置、速度、含气量的 32 位汇总校验值和湿单元数量，检查越界、非有限值、三种状态及其转换。校验值相同不代表逐字节证明。正常运行不请求诊断数据。
- [MeasureTideFrames.ps1](../../../Tools/Performance/MeasureTideFrames.ps1) 使用离屏、正常时间、无垂直同步的 1440p 游戏进程。Paced 和 Unpaced 均不锁帧，Target120 只改变帧率上限。[SummarizeTide.py](../../../Tools/Performance/SummarizeTide.py) 对齐引擎日志和帧记录，剔除首轮预热和末尾不完整的巡航。若高端 GPU 在采集帧数内未跑完两轮，增大 `-Frames`。脚本输出逐帧记录、汇总和原始 UE CSV 的路径日志。

- 编辑 Tide.hlsl 或 Tide.dcomp 后重新进入播放。修改 Lens.hlsl 后，使用编辑器的 `-ExecutePythonScript` 执行 [BuildTide.py](../../../Scripts/Build/BuildTide.py)，加 `-TideMaterialsOnly` 只重建材质。省略该参数会重建带 TideGenerated 标签的关卡 Actor。
- [VerifyTide.py](../../../Tools/Tests/Scenes/VerifyTide.py) 在编辑器内启动 PIE，检查插件、材质、观察相机、场景切换、倾斜与暂停。这个测试检查状态，光学效果需结合关键帧查看。
- [ProfileTide.ps1](../../../Tools/Performance/ProfileTide.ps1) 在 2560 × 1440 下按 72 Hz 固定时间步测四个场景。记录 GPU 整帧、求解以及重建和焦散。逐像素光学材质在整帧中，未计入重建。采样有干扰，基准步长也不等于真实帧率。
- 测试结果保留在工程的 `Saved/Validation/Tide` 下。独立游戏参数 `-TideCheck -benchmark -fps=30` 会保存关键帧，`-TideFilm -benchmark -fps=30` 会写出 780 张 PNG，普通观看无需开启。
