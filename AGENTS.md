## UE 5.8 共享计算插件

- DreamComputeShader 和 Compushady 的唯一开发仓库分别在 X:/UnrealEngine/Engine/Plugins/Marketplace/DreamComputeShader 与 X:/UnrealEngine/Engine/Plugins/Marketplace/Compushady。修改和提交在对应仓库进行。项目按名称启用，保留 /DreamComputeShader/ 资产路径和三个模块。
- 不在项目 Plugins 目录复制、精简、联接或用子模块重新安装同名插件。新实验使用 ZerolUe 的共享关卡工作流。构建或安装前从 Marketplace 运行 DreamComputeShader/Scripts/CheckSharedPlugins.ps1，构建后可加 -CheckBuild 与 -EditorLog 核对实际 DLL 位置。引擎插件更新后用 ZerolUe/scripts/Start-ZerolEditor.ps1 -RefreshEngine -BuildOnly，再核验相关宿主。
- Cook 和 Stage 可以产生发布副本。不要在生成物中修改开发源码。

## 验证产物

- 验证结束先核对成片、必要证据和复现脚本，再清理本次产生的逐帧图片、临时构建、Cook / Stage 目录、测试缓存和重复日志。优先流式编码，不长期堆放在 Saved/Validation。
- 按本次任务记录清理范围和磁盘增量。始终跳过目录联接，保护源文件、存档、自动保存、地图回退副本和无法重建的用户资料。
