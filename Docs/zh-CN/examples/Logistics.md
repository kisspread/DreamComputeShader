# Logistics · 离开工厂后继续生产

这是独立的生产网络实验。双击 [PlayLogistics.cmd](../../../Scripts/PlayLogistics.cmd) 复用现有 DreamGroundDemo、引擎 Entry 空地图和 Cistern 材质。命令行参数 `cpu` 仅在 CPU 上运行物流，`large` 启用 65,536 站对照。默认 4,096 站，同时用 CPU、DCS 计算，CPU 持有显示所用的库存。正式游戏可按负载选择单一路径。

## 操作

- 按 1 到 31 号站，等几秒让传送带送达，再按 Tab 离开。右上角显示 REMOTE，站点的网格组件已销毁。再次按 Tab 回来，观察离开期间的出货数。A / D 移动，方向键和滚轮调整相机。
- 按 2 到 32 号站。按 X 切断第 1 供电区，32 号站的本地设备停止，31 号站仍能向它送水和空桶，直到对应的缓冲区满。再次按 X 恢复。
- 按 C 停止或恢复外部取货，按 F 开关取水。空格切换每组的可用工位数，依次为 24、8、0、32。指示灯显示当前是否获准工作。
- 默认对照模式下按 V，显式读回 DCS 全部状态并与 CPU 比较。该操作会等待 GPU，仅用于检查。常规运行没有逐步读回。

## 共享规则

每 250 ms 结算一次。每个站向下一站泵入来自外部水源的水，并向下一站输送外部提供的空桶。每个空桶占一个传送带槽，经过 8 次获准移动才能进入下游缓冲区。每站使用 20 L 水和 1 个空桶灌装 1 桶，成品仓和空桶缓冲区各有 8 个位置。取货开启时每两个时间步最多取走 1 桶。在一个时间步内，设备只用步初库存，刚到货的物品下步才能消耗。目标满仓时，源端不发送，因此在途物品不会丢失。

[CPU 模型](../../../Source/DreamComputeShaderExamples/Private/Logistics/DreamLogistics.cpp) 和 [GPU 实现](../../../DreamSource/Compute/Logistics/Logistics.hlsl) 使用相同整数规则。[DCS 管线](../../../DreamSource/Compute/Logistics/Logistics.dcomp) 每步三道计算。第一道按 32 站为一组汇总用电申请，用轮转次序分配有限运行名额。第二道每个线程只写自己的站点，由冻结的上游订单取入流。第三道单独推进时钟。用水和包装分别校验以下不变量。

```text
初始水量 + 累计抽水 = 水箱库存 + 20 × (成品库存 + 已取走桶数)
累计提供空桶 = 带上桶数 + 空桶缓存 + 成品库存 + 已取走桶数
```

[观察模式](../../../Source/DreamComputeShaderExamples/Private/Logistics/DreamLogisticsDemo.cpp) 的 GameMode 持有时钟与数据。相机只看一条测试走廊，站心间隔 36 m，观察焦点进入 5.9 m 内创建网格，离开 8.1 m 外释放。最多显示一个站点。水箱水位按 3000 L 容量的占比绘制。远处仍逐站更新，空间切换不会搬移或重置库存。程序运行期间有效，退出后不保存。

## 复验

在本机源码编辑器载入 DreamGroundDemo 的 `/Engine/Maps/Entry`。自动化测试使用 `-ExecCmds="Automation RunTests DreamComputeShader.Logistics;Quit"` 与 `-TestExit="Automation Test Queue Empty"`。另用 `-nullrhi` 单跑 `DreamComputeShader.Logistics.Headless`，无需 D3D12。入口是 EditorContext 测试，不加 -game。

| 测试 | 覆盖 |
|---|---|
| Headless | 传输延迟、两区停电与恢复、满仓、轮转公平性、65536 站 240 步的全局水量与桶数 |
| Parity | 1、31、32、37、128、2051 站，变更供电、取货、供水、部分停电，逐字段核对多个检查点 |
| Scale | 每组 16 步预热，64 步采样，分别测 CPU、GPU 提交与图形队列时间，末尾检查全部站点 |

独立游戏模式启动 `/Engine/Maps/Entry?game=/Script/DreamComputeShaderExamples.DreamLogisticsMode`，传入 `-game -LogisticsCheck -LogisticsCompare -benchmark -fps=60 -RenderOffscreen` 复验往返、断电和库存。检查日志中的 LOGISTICS_RETURN 和 LOGISTICS_PARITY。截图和 Timing.csv 在宿主 Saved/Validation/Logistics。

## 适用范围

这是环状、单入单出的规则网络。每 32 站共享一份供电额度，每站操作成本相同；没有按真实功率、电压、管径、泵扬程或液体混合建模。管线按 65,536 站预留缓冲区，三个站点数组共 4 MiB，另有 1 个时钟。累计计数使用 uint32，长期世界应扩成 64 位或按周期归档。实测不含模型创建、渲染、网络复制、读回和存档。这里测的是运行中的无近景生产，尚未实现 World Partition 资产流送、多人服务器、任意分流合流或者离线追算。

扩展到建造游戏时，建议将稳定 ID、拓扑修改和库存保存在与站点 Actor 分离的世界服务。管网按连通域划分，供电按电网分配功率；合流先按目标剩余容量仲裁，随后同时提交双方账目。区域切换只影响显示。对外泄漏应先从网络扣除，再交给近景浅水区或远处的积水库存。恢复近景时按地形和总体积重建水面，避免把同一批水计入两层。
