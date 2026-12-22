# 打包与性能验收

## 发布插件

从完整、干净的 Git 工作区运行 `Tools/Packaging/Build-DcsPlugin.ps1`。提供 EngineRoot 和新的 Output 目录。工具按跟踪文件准备输入，跳过 Git 数据库、现有编译和缓存。UAT 在独立的临时构建宿主中生成包。发布过滤表保留源码、旧笔刷、重定向、文档、命令行、参考资料和第三方许可。Compushady 需要单独安装。

发布包还保留了 `Tests/Corpus` 和 `Tests/Expected`，用于复现命令行和编辑器诊断测试。这两个目录独立于用户源码根目录，不随游戏暂存。打包工具会按文件核对所有输入和输出，单独检查由 UAT 重写的插件描述。解压后可以从插件根目录运行 `python -B Tools/Tests/check_public_files.py`，检查手册链接和示例。

## 发布游戏

当前版本使用目标设备上的 HLSL 编译和反射。运行时会读取明文源码，不能把它当作源码保护方案。默认收集工程和本插件源码根里的 .dcomp、.hlsl 与 .hlsli。其他插件应在自己的 Build.cs 中声明运行时依赖。动态材质和网格也要在工程的烹饪范围内。

只需要特定管线时，先打印清单，再写入配置。以下示例只选 Crowd 和它引用的外部 HLSL。

```powershell
./Tools/Packaging/New-DcsStageList.ps1 -Project $project -Source plugin:Crowd.dcomp
./Tools/Packaging/New-DcsStageList.ps1 -Project $project -Source plugin:Crowd.dcomp -OutFile Config/DreamComputeStage.txt
```

工程路径相对 .uproject 所在目录。静态扫描无法推断运行时动态选择的路径，需要显式列出。调整运行时依赖后重新构建游戏目标。旧的 Ground 笔刷始终单独暂存。清单只控制文本文件，不能代替 UE 对资产引用的烹饪检查。

## 分开测量

先预热，记录 GPU、渲染后端、分辨率和工作量。比较同一台机器、相同输入和时钟的多轮数据。profile 的声明资源字节数不包含驱动分配、对齐或渲染额外成本。GPU 时间戳测量整批 tick 的区间，可能包含排队空隙，排除初始化、读回和图片编码。画面级性能需要另测。水体录像用的固定 30 fps 只规定模拟时钟。

完整自动化在专用编辑器里执行。Quick 覆盖语言和语料，RHI 需要真实渲染设备，All 还会切换关卡、运行 PIE 和检查界面操作。每次按名称核对测试报告。详细命令见[测试指南](../contributing/testing.md)。
