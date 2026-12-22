# 石匠拱墙

在内容浏览器启用 **Show Plugin Content**，打开 `/DreamComputeShader/Examples/PipelineLab/L_ArchWorkshop`，点击 **Play**。墙宽 11.2 米、高 4.65 米、厚 1.15 米。起始拱洞半径为 1.3 米。先按 **O** 封墙，再开洞并切到侧面，能看见新生成的洞壁和拱腹。

| 操作 | 结果 |
|---|---|
| O | 切换实心墙和贯通拱洞，改变顶点与索引数。 |
| + / −，← / → | 每次将洞口半径改变 20 厘米，或将洞口中心平移 45 厘米。 |
| B | 开洞时，让墙身中部沿厚度方向弯曲 32 厘米，再按恢复。封墙后只保留长方体角点。 |
| 1 / 2 / 3 | 正面、斜侧面、背面镜头。 |
| V | GPU 根据当前三角形测量表面积、封闭体积和面数。HUD 显示上一次请求的结果，改形后再按 V 可重新测量。 |

## 把自己的几何接入 UE

```text
state Positions  : buffer<float4>(capacity=1100);
state Normals    : buffer<float4>(capacity=1100);
state Indices    : buffer<uint>(capacity=1664);
state IndexCount : counter(of=Indices);
output Wall = triangle_mesh(Stone, Positions, Normals, Indices, IndexCount);
```

把声明放进自己的管线，在计算 pass 中写入四个资源。顶点使用 Actor 局部坐标，单位为厘米。位置和法线各用前三个分量，两个 w 分量分别提供材质 UV0 的 U、V。每三个索引构成一个三角形，例如六个有效索引可画两个三角形。每个输出绑定一个材质槽，在 Actor 的 **Material Slots** 指定 `Stone`，并把 **Local Bounds Extent** 设到足以包住所有形变的位置。多个材质段可以共享顶点流，分别声明索引和输出。[语言规范](../../PipelineLanguage.md#gpu-三角网格)

拱墙示例的计算分工如下。

1. 改洞口半径、中心、开关或分段数时，`CountGeometry` 计算有效数，`CutAperture` 生成表面、两端和洞壁，并保存原始顶点与三角形索引。生成规则是为这个拱形写的解析几何。[管线声明](../../../DreamSource/Compute/ArchWorkshop.dcomp) · [几何生成与测量](../../../DreamSource/Compute/ArchMasonry.hlsl)
2. 单改弯曲量时，`BendStone` 从原始位置计算形变，`RebuildNormals` 读取形变后的位置和既有索引重算法线。恢复弯曲量可以回到原形，索引仍然相同。
3. 发布到场景时，RDG 在 GPU 上把顶点数据整理为 UE 的绘制格式，写入索引缓冲和间接绘制参数。场景代理把它们交给 UE 光栅化。源缓冲继续保留，下一道计算可以直接读取。C++ 渲染消费者可以通过组件的 `GetMeshSource()` 取得源缓冲的名称及持有其生命周期的状态。[发布 Shader](../../../Shaders/Private/PackTriangles.usf) · [组件接口](../../../Source/DreamComputeShader/Public/DreamTriangleMeshComponent.h)
4. 按 V 时，独立的 `SurveySolid` 读取当前顶点、索引与计数。CPU 异步取回一条 16 字节的测量记录。平时绘制、开洞、移动和弯曲都无须把网格读回 CPU。[输入与测量结果显示](../../../Source/DreamComputeShaderExamples/Private/Geometry/DreamArchGameMode.cpp)

## 实测与适用范围

在 UE 5.7.3、Win64、D3D12 SM6 下，实心墙有 12 个三角形，体积为 59.892 立方米。默认开洞后有 228 个三角形，体积为 52.2134 立方米，与按 24 段圆弧计算的值吻合。正反向深度采样都能穿过洞口。单独弯曲时，实际渲染深度最多移动 32 厘米。[拱墙几何与深度验证](../../../Tools/Tests/Scenes/VerifyArchWorkshop.py) · [通用绘制、计数与法线验证](../../../Tools/Tests/Scenes/VerifyTriangleMeshRender.py)

在 RTX 3090 Ti 上，默认拱墙重新生成并发布的 GPU 图形队列用时为 0.0650 毫秒，单独发布为 0.0558 毫秒。每个值取 9 组的中位数，每组连续更新 24 次。测量范围到绘制缓冲就绪为止，场景绘制、编译与诊断读回另计。顶点打包会遍历预分配的顶点容量。评估大网格时应按自己的峰值容量和更新频率复测。[计时实现](../../../Source/DreamComputeShader/Private/Tests/DreamTriangleMeshTimingTest.cpp)

当前实现面向动态光栅网格，支持场景光照和单套 UV。投射阴影、逐顶点形变运动矢量、硬件光追、Nanite、碰撞、导航和静态网格烘焙均需单独接入。验证覆盖编辑器与 PIE。如果工程按地图清单打包，需要把本关卡的包路径加入清单。
