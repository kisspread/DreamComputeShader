# 地面编辑器与旧 HLSL 笔刷接口

UE 5.8.4 · Windows · D3D12 / SM6

独立的规则地面编辑器。一笔可以画道路、擦道路、堆高、压低或整平，结果能保存在关卡中，也能导出为 Static Mesh。管线默认使用 `plugin:Ground.dcomp`。用户自定义的笔刷会在下一笔开始前重新检查，也可以手动重新加载。

![示例地面](../../../Images/Preview.png)

## 打开与操作

1. 双击 `DreamGroundDemo.uproject`。打开地图 `/DreamComputeShader/Examples/L_DreamGround`，其中 包含一块 64 m × 64 m 的地面，已用真实笔刷画过道路和山坡。要新建空白地面，可在 Place Actors 中搜索 **Dream Ground**。
2. 在 Outliner 选中 **Dream Ground**。在 Details 的 Dream Ground 工具区选 **Start brush**，左键拖动落笔，松开结束一笔。拖动时按 Esc 放弃当前笔画，空闲时按 Esc 返回选择模式。Alt 或鼠标右键用于视口导航。
3. `Brush Mode` 可选 Paint Road、Erase Road、Raise、Lower、Flatten。`Brush Radius` 使用厘米。画路、擦路和整平的 `Brush Strength` 取 0–1，抬高和压低取每次笔触中心的厘米数，例如 25。整平的基准高度取按下位置。Ctrl+Z / Ctrl+Y 撤销和重做。
4. 点 **Bake Static Mesh…**，选择新的 /Game 资产路径。地形高度落实到顶点，路权重写入顶点色 R，资产带 UV、法线和切线。本工程另附已烘焙的 `/DreamComputeShader/Examples/SM_DreamGround_Example`。
5. 若想保留这张示例图，可复制地图后再保存自己的地面。CPU 侧查询 `GetHeightAt`、`GetRoadAt` 返回已提交的格点值，`IsBusy` 可用于等待当前笔触提交。

## 在 Dream Workshop 中操作

编译编辑器时，若相邻目录已安装 DreamWorkshop 及其 SDK，启用工作台即可在工具库搜索 **地形笔刷**。从参数面板选择已有高度场，或点 **新建目标** 在视图焦点创建地面。使用 Blender 风格键位时，按 **S → 1.5 → Enter** 可将半径调整为原来的 1.5 倍。按 Esc 放弃调整。

编辑器中的笔画在松开左键时提交。绘制途中按 Esc、丢失焦点或保存关卡会丢弃未提交的草稿。之前已提交的笔画即使还在等待 GPU 回读，也会保留。两次提交之间的取消不会产生额外的撤销记录。

## 使用旧版 HLSL 笔刷文件

新建地面默认读取独立 DSL `plugin:Ground.dcomp`。如需试用旧接口，可将 [Ground.hlsl](../../../Brushes/Ground.hlsl) 复制到工程的 `Brushes` 目录，再在 Brush File 填 `Brushes/Ground.hlsl`。旧接口的最小高度笔刷只需要一个函数。修改 HLSL 后可以按 **Reload HLSL** 查看编译结果；编译失败会显示诊断，已经能用的笔刷仍可继续工作。

```hlsl
float EditHeight(float oldHeight, float brushWeight, float amountCm)
{
    return oldHeight + brushWeight * brushWeight * amountCm;
}
```

多阶段版本使用同一个文件内的声明。每个入口返回当前位置的新值，`state.x` 是高度厘米，`state.y` 是道路权重。阶段按声明顺序运行，后一道读取前一道的结果。

```hlsl
// @dream pass MyRoad
// @dream pass MyHeight

float2 MyRoad(float2 state, DreamBrush b)
{
    float w = saturate(b.Weight * b.Strength);
    if (b.Mode == 0) state.y = lerp(state.y, 1.0, w);
    if (b.Mode == 1) state.y = lerp(state.y, 0.0, w);
    return state;
}

float2 MyHeight(float2 state, DreamBrush b)
{
    if (b.Mode == 2) state.x += b.Weight * b.Strength;
    if (b.Mode == 3) state.x -= b.Weight * b.Strength;
    if (b.Mode == 4) state.x = lerp(state.x, b.TargetHeight, saturate(b.Weight * b.Strength));
    return state;
}
```

`DreamBrush` 还提供 `Cell`、`Center`、`Radius`（以格点为单位）。框架提供 HLSL 入口、线程编号、边缘检查和资源绑定。默认高级管线为 PaintRoad → Sculpt。每个笔触按局部矩形派发 8×8 的二维线程组，再检查圆形范围。每帧按输入顺序提交积累的笔触，重叠绘制保持顺序。

## 当前实现范围

- v0.1 提供具名、顺序执行的逐格点 HLSL pass 和固定的高度／路权重资源契约。v0.2 的通用资源和执行计划见 [独立 DSL 规范](../../PipelineLanguage.md)。
- 编辑时材质从跨帧保留的 RGBA32F 纹理读取高度和道路权重，以顶点位移显示形状。编辑器使用已提交高度场拾取笔刷。松手后异步回读本笔的脏矩形。显式保存、需要最新地面的整平以及立即撤销可等待未完成提交。
- 导出时生成真实网格。实时预览地面没有游戏物理碰撞。默认道路精度与格距有关，Grid Size 支持 2–1025。
- 目标环境是本机 UE 5.8.4 Win64 的编辑器。发布包与其他 RHI／引擎版本需分别验证。

## 工程结构与依赖

- `Engine/Plugins/Marketplace/DreamComputeShader` 为主插件，包含运行时 GPU 后端、地面 Actor、可移植的默认笔刷和材质，以及编辑器模式和烘焙接口。
- `Engine/Plugins/Marketplace/Compushady` 使用上游 CompushadyUnreal 提交 `c3ef833` 的源码及其第三方依赖，保留随附 LICENSE 和第三方许可文件。Dream 用其 C++ 编译和反射 API 获得 RHI Shader，在 UE RDG 中执行。
- `Plugins/UnrealBridge` 为演示工程的本地编辑器开发工具，可通过上游子模块中的 `Plugins/UnrealBridge/.claude/skills/unreal-bridge/scripts/bridge.py` 连接运行中的编辑器。主插件自身只声明 Compushady 与 ProceduralMeshComponent。
- [插件脚本目录](../../../Scripts) 包含材质与样例地图生成、D3D12 回归和场景截图脚本。生成示例地图会检查同名资产，避免覆盖现有地图。
- [实施计划](../../history/ImplementationPlan.md) 记录主要取舍。[验证记录](../../history/Validation.md) 记录实际检查。
