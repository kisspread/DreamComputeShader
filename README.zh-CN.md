# DreamComputeShader

[English](README.md) · [中文指南](Docs/zh-CN/index.md) · [语言规范](Docs/PipelineLanguage.md) · [示例关卡](Docs/zh-CN/examples/index.md) · [参与贡献](CONTRIBUTING.zh-CN.md)

在一份 `.dcomp` 里声明 GPU 资源、事件、计算阶段和场景输出。多个装置可以共享编译结果，各自保留状态。游戏决定何时推进模拟，渲染系统消费网格实例、三角形和纹理，CPU 可以按需订阅有界事件。

![两个储水罐、实时遥测屏与水流收集装置](Images/Waterworks.png)

图为 ZerolUe 工程中的联合示例 Dream Waterworks。界面由 DreamGUI 提供，材质由 DreamShader 生成，DreamFX 生成接触水滴，DreamSimulation 维护库存，DCS 负责近场水体和显示纹理。独立安装 DCS 只需要 Compushady 和 UE 内置的 ProceduralMeshComponent。

本项目由 kisspread 与贡献者独立维护，兼容 DreamSource 布局和 Dream MCP 协议 1。

## 五分钟上手

实测环境为 **UE 5.8.4、Win64、D3D12、SM6**。从 Git 安装时先准备 Git LFS。把 [Compushady](https://github.com/rdeioris/CompushadyUnreal/tree/c3ef8337c8bbaa9da538d37b405966dee71c98de) 和本插件放在同一套引擎的 Marketplace 目录，在工程中显式启用 DreamComputeShader，构建完整的 Editor 目标。详见[安装指南](Docs/zh-CN/getting-started/installation.md)。

1. 从编辑器的 **工具 → Dream Compute** 打开检查面板，选择 `Plugin.DreamComputeShader:Basics/Ripple.dcomp`。
2. 查看 Plan，点击 Compile HLSL，选择 30 步并点击 Preview。蓝色纹理上应有一圈向外扩散的波纹。
3. 点击 New example，把当前内联管线复制到工程的 `DreamSource/Compute/`。编辑自己的文件后再次预览。
4. 选择 `Basics/Hello.dcomp` 学习缓冲区，或者在内容浏览器中开启引擎内容和插件内容，进入 `/DreamComputeShader/Examples/PipelineLab/L_Crowd`。播放后修改 Count 和 Speed，观察运动实体的数量和速度。

![在引擎内检查状态资源和预览波纹](Images/Inspector.png)

也能从插件根目录直接调用 PowerShell 7.2+。将 `$project` 设为自己的工程文件路径。

```powershell
./.skill/dcs.ps1 check plugin:Basics/Hello.dcomp -Project $project
./.skill/dcs.ps1 dump plugin:Crowd.dcomp -Project $project
./.skill/dcs.ps1 inspect plugin:Basics/Hello.dcomp -Project $project -Offset 64 -Count 1 -Json
./.skill/dcs.ps1 preview plugin:Basics/Ripple.dcomp -Project $project -Steps 30
```

最后一个缓冲区元素应为 128。`check` 做静态校验，`compile` 在真实渲染设备上编译和反射。预览与数值检查会在独立实例上运行可信的 GPU 程序。需要场景输入的示例应在对应关卡内验收。

## 继续阅读

- [样条、实例、按键、事件和热重载](Docs/zh-CN/getting-started/PipelineQuickstart.md)
- [语言规范](Docs/PipelineLanguage.md) · [实例绘制](Docs/zh-CN/runtime/InstanceOutput.md) · [地面编辑与烘焙](Docs/zh-CN/runtime/GroundEditing.md)
- [命令和 MCP](Docs/zh-CN/tools.md) · [打包和性能](Docs/zh-CN/packaging.md) · [错误编号](Docs/diagnostics/index.md)
- [全部示例](Docs/zh-CN/examples/index.md) · [水箱](Docs/zh-CN/examples/Cistern.md) · [三维流体](Docs/zh-CN/examples/Tide.md)
- [MIT 许可](LICENSE) · [第三方声明](THIRD_PARTY.md) · [更新记录](CHANGELOG.md)
