# FireRing · 圆环与桶火

在 DreamGroundDemo 中打开 `/DreamComputeShader/Examples/PipelineLab/L_FireRing`，点 Play 进入交互。也可双击 [PlayFireRing.cmd](../../../Scripts/PlayFireRing.cmd) 自动播放 19.3 秒演示。脚本接受 `play` 与 `edit` 参数，分别进入交互与编辑器。示例参考 @r4nM4_64 的圆环与火焰视频，场景与模拟均在本地运行。

## 观察气流

| 操作 | 效果 |
|---|---|
| 空格 / R | 自动演示与手动模式切换 / 重置为手动模式 |
| 左键拖动 | 在当前相机平面内移动圆环 |
| Shift + 左键拖动 / Q、E | 改变环的朝向 / 绕水平轴倾斜 |
| 滚轮 / Shift + 滚轮 | 沿面片的水平法向推拉圆环 / 缩放镜头 |
| 右键拖动 / 方向键 | 环绕观察 |
| B / F | 查看气体与白色截面轮廓 / 锁定或恢复面片朝向 |
| C | 切换圆环对流体的影响，模型始终可见 |
| 按住 A 或 D | 向侧面吹风 |
| H | 重新加载 DCS 管线，错误显示在 Actor 的 Last Pipeline Error 中 |

先按 B，然后转动圆环观察白色轮廓。将一个截面放到喷流上方，气流会从金属管壁两侧通过。按 C 保持相同构图、移除边界条件，再观察上方烟柱。滚轮可将整个圆环移出模拟平面，截面会消失。按 F 并用方向键绕看，可以看到真正的燃烧区域只有一层。

## 实现

- [DreamFireRing.cpp](../../../Source/DreamComputeShaderExamples/Private/Fire/DreamFireRing.cpp) 每步上传四条 float4，分别包含圆环中心和开关、轴和时钟、线速度和风、角速度和固定时间步。位置与姿态在补步时插值，物体速度在变换至面片坐标系之前计算，单纯旋转镜头不会增加物体速度。
- [FireRing.hlsl](../../../DreamSource/Compute/FireRing/FireRing.hlsl) 在面片上求圆环的有符号距离。主半径 27 cm，管半径 7.5 cm。表面速度为平移速度加角速度与相对位置的叉积。Cut 的 R 通道存储距离，GB 为速度在面片内的两个分量。调试显示和求解器采样同一张 Cut 纹理。
- [FireRing.dcomp](../../../DreamSource/Compute/FireRing/FireRing.dcomp) 每个 60 Hz 固定步在 352×416 网格上依次执行切片、回溯平流、浮力与热源、散度、8 对压力迭代、速度投影，共 21 道计算。Gas 与 Cut 使用 RGBA16F，压力为 R32F。DcsLinearClamp 防止边界从对面卷入。固体内不保留热量和烟量，近壁速度移除进入固体的法向分量。该方法近似无穿透边界，快速运动和掠过面片时受离散网格与时间步限制。
- 表面网格、地面和点光源属于三维场景。火焰与烟是二维模拟。当前做单向耦合，圆环会推动气体，气体不会推动圆环。地面采用桶底软遮蔽，圆环不向地面投射动态阴影。焦点位于世界原点的桶口，示例按单位缩放设计。

## 验证

- 运行 UE 自动化测试 `DreamComputeShader.FireRing.MovingTorusSlice`。该测试调用实际的 SliceCS 并读回 4 个坐标的值，检查环孔、双壁、离面距离、旋转和平移速度及禁用后的截面。
- 编辑器参数 `-ExecutePythonScript="插件目录/Tools/Tests/Scenes/VerifyFireRing.py"` 验证 PIE、显示开关、重载与位姿更新。该脚本会启动并结束 PIE。
- 独立游戏模式在该地图加 `-benchmark -fps=60 -RingCheck` 生成 11 张关键帧并退出。再加 `-RingNoObstacle` 可得到相同时间和相机轨迹的无碰撞对照。输出位于 `Saved/Validation/FireRing`。
- [BuildFireRing.py](../../../Scripts/Build/BuildFireRing.py) 用于重建此关卡和生成材质。默认替换带 FireRingGenerated 标签的对象，`-RingMaterialsOnly` 保留关卡布局。修改求解器本身只需按 H。
