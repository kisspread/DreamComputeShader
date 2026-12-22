# 安装与第一个示例

目标版本为 UE 5.8.4 源码版，Win64、D3D12、SM6。需要对应的 C++ 编译工具链。命令行工具使用 PowerShell 7.2 以上版本。使用 Git 克隆时安装 Git LFS，确认 .uasset 和 .umap 都已下载。

在引擎的 `Engine/Plugins/Marketplace` 下各安装一份 DreamComputeShader 和 [Compushady](https://github.com/rdeioris/CompushadyUnreal/tree/c3ef8337c8bbaa9da538d37b405966dee71c98de)，保留后端提供的 DXC 运行库。在已有工程中添加以下插件项，保留其他默认插件。

```json
{ "Name": "DreamComputeShader", "Enabled": true }
```

构建完整 Editor 目标并打开工程。不要手改 BuildId。工程和引擎中重复安装同名插件可能使编辑和实际运行使用不同的代码。

## 第一个程序

1. 在工具菜单打开 Dream Compute，选择 `Plugin.DreamComputeShader:Basics/Hello.dcomp`。
2. 点击 Plan，找到一个 65 项的 float 缓冲区和一个 32 线程的内核。第三组只有一个有效元素。
3. 点击 Compile HLSL，再点击 Inspect。前几个数值应为 0、2、4、6。
4. 选择 `Basics/Ripple.dcomp`，点击 Preview 查看 30 步的波纹。点击 New example 创建一份属于工程的管线，修改颜色后再次预览。

## 源码位置

项目设置中的 Dream Source → Compute 管理目录、自动重载和本机 MCP 开关。缺省目录是 `DreamSource/Compute/`。启用的插件也可以在自己的同名目录提供管线。输入 `Plugin.DreamSimulation:Verdant/Verdant.dcomp` 可以指定提供方。旧的 `plugin:Crowd.dcomp` 指向 DCS 自带的 Crowd。

`.dcomp` 和外部 HLSL 应一起进入版本管理。`Saved/DreamMCP` 中含本机发现信息和令牌，不要提交。旧版的 DCS 管线位置和内容挂载名仍然兼容，详见[迁移说明](../../guides/compatibility.md)。
