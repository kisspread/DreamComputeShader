# DreamComputeShader

面向 UE 5.7.3 / Win64 / D3D12 的 GPU 计算管线插件。用独立的 `.dcs` 编排资源、事件、计算阶段和实例输出。计算代码支持内嵌 HLSL 和外部 HLSL 入口。

- [样条铺装、台阶、栏杆与灯具](Pipelines/SplineStairs.dcs)
- [跨帧实体模拟与游戏事件](Pipelines/Crowd.dcs)
- [地面笔刷](Pipelines/Ground.dcs)
- [DSL 语言规范](Docs/PipelineLanguage.md)

本插件依赖 Compushady 与 UE 内置的 ProceduralMeshComponent。完整示例工程、可用的依赖组合和语言指南见 [DreamComputeShaderDemo](https://github.com/kisspread/DreamComputeShaderDemo)。
