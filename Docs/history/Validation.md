# DreamComputeShader v0.1 验证记录

2026-11-28，在 Windows、源码版 UE 5.7.3、RTX 3090 Ti、D3D12 SM6 上完成。验证实例使用 15 FPS 上限。以下是已运行的项目测试。

| 验证 | 实际结果 |
|---|---|
| Editor 构建 | DreamGroundDemoEditor Win64 Development 构建成功，包含 DreamComputeShader 和 DreamComputeShaderEditor 模块 |
| 视口输入 | `DreamComputeShader.Editor.ViewportStroke` 经过真实关卡视口的按下、移动和释放入口，笔迹覆盖两端和中点，角落的道路权重保持为零 |
| 数值笔刷 | 中心抬高 28 cm，压低后为 21 cm，整平目标为 21 cm；道路权重从 1 擦到 0.75 |
| 边缘与拾取 | 17×17 地面最末格叠加两笔达到 22 cm，范围外为零，垂直射线命中高度 22 cm |
| 快速撤销 | 两笔连续释放后立即撤销，采样值为 3 cm，重做为 6 cm |
| HLSL 顺序与热更新 | 加 3 再乘 2 得 6；切换 HLSL 后得到 15，同时间戳、同文件长度的二次编辑得到 23；故意引入编译错误，沿用上一版得到 31 |
| 保存与导出 | 回读完成前保存再重开，最后一笔为 12 cm；独立 17×17 烘焙网格有 289 个顶点，最大 Z 为 31 cm，拒绝覆盖同名导出 |
| 演示地图 | 257×257 网格烘焙得到 66,049 个顶点，重开后检测到 671.262 cm 的山坡和 0.987 的道路权重。分别从地面 Actor 和独立 StaticMeshActor 渲染并查看了预览 |
| Unreal Bridge | 在本机环回地址建立就绪连接，读取启动地图 L_DreamGround、场景里的 Dream Ground、烘焙材质槽和示例资产，随后通过 exec-file 发起数值回归 |
| Unreal Insights | 单次自动化笔画的渲染线程 wall time 中，DreamBrushDispatch 为 0.262 ms，排入快照拷贝为 0.718 ms；此数据用于确认路径，不是 GPU 耗时基准 |

## 复验

从项目根目录运行 `./Scripts/RunVerification.ps1`。脚本通过本机注册的引擎打开独立测试进程，运行真实 D3D12 测试，然后退出。数值脚本在 /Game/Dream 中创建唯一命名的临时地图和网格，完成后只清理本次创建的资产。现有未提交的笔触由显式保存或立即撤销路径按需等待。编辑器验证结束时会退出该测试进程。

视口用例可在独立测试编辑器中运行 `Automation RunTests DreamComputeShader.Editor.ViewportStroke`。对应的证据：

- `Saved/Validation/ground.json`：22 项数值及行为检查
- `Saved/Validation/ViewportAutomation/index.json`：视口输入测试报告
- `Saved/Validation/ViewportStroke.utrace` 和 `ViewportBrushTimers.csv`：原始追踪与计时导出
- `Saved/Validation/bridge-inspection.json`：Bridge 实时查询原始回复
- `Saved/Validation/demo.json`、`preview.json` 和 `PreviewBaked.png`：示例构建、重开与烘焙对照
- [规则地面编辑预览](../../Images/Preview.png)

编辑器自定义笔刷限制、数据保存时机、可移植依赖等见项目 README。
