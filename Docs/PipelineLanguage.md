# Dream Compute Pipeline Language

`.dcs` 是 UTF-8 管线源码。一个文件定义一个 `pipeline`。宿主提供事件、输入、脏区和场景槽，编译器校验连接并生成有序执行计划，后端将计划实例化为 UE RDG pass。GPU 算法可以放在三引号正文内，也可以来自独立 HLSL 文件。普通注释只供阅读。

## 最小例子

```text
pipeline Offset {
    input Samples : buffer<float4>(capacity=65);
    state Result : buffer<float4>(capacity=65);
    param Lift : float = 10;

    hlslfun OffsetZ {
        threads=(32,1,1);
        read InPosition : buffer<float4>;
        write OutPosition : buffer<float4>;
        param Amount : float;
        hlsl="""
            float4 p = InPosition[Index];
            p.z += Amount;
            OutPosition[Index] = p;
        """;
    }

    on changed(path, lift) {
        pass Adjust {
            run=OffsetZ;
            over=range(DirtySamples);
            InPosition=Samples;
            OutPosition=Result;
            Amount=Lift;
        }
    }
}
```

宿主发送 `changed` 并标记 `path` 或 `lift` 时，`Adjust` 处理 `DirtySamples` 中受影响的元素。若连续区间为 [18, 51)，它包含 33 个元素，32 线程一组时会发两组。生成的内核入口处理尾组边界并为用户正文提供实际索引。正在使用的状态 Buffer 会保留未触及元素。

## 声明

| 形式 | 用途 |
|---|---|
| `input Samples : buffer<float4>(capacity=4096);` | 由 C++ 场景适配器上传或提供的只读数据。 |
| `state Agents : buffer<Agent>(capacity=10000);` | 管线实例拥有的跨次执行数据。实例首次创建时状态需要初始化。 |
| `temp Work : buffer<float4>(capacity=4096);` | 单次触发期间传递中间结果，读取前必须在该次执行中有可达的写入。 |
| `state Height : texture2d<float>(size=(257,257));` | 有固定尺寸的二维数据纹理。 |
| `state Dye : texture2d<half4>(size=(256,320));` | 16 位浮点通道存储，32 位浮点计算。 |
| `state Flow : texture2darray<half4>(size=(256,320,batch));` | 每个实例使用一层，第三维也可写明确的正整数。 |
| `input Wicks : buffer<float4>(capacity=batch);` | 每个数组层对应一条输入记录。 |
| `state Surface : texture2d<float4>(size=external);` | 要求宿主绑定现有的可写纹理，实际尺寸来自绑定资源。 |
| `input Weather : texture2d<float4>(size=external);` | 从宿主提供的 `UTexture2D` 或二维 Render Target 读取。 |
| `input Density : texture3d<float4>(size=external);` | 从宿主提供的 `UVolumeTexture` 读取体素及当前可用的 mip。 |
| `state Count : counter(of=Agents);` | 一个 GPU uint 元素计数，与具名 Buffer 的容量绑定。 |
| `param StepHeight : float = 15;` | 实例可覆盖的标量，支持 float、int、uint。 |
| `action FastBelt = held(LeftShift, Gamepad_RightShoulder);` | 将多个 UE 数字按键映射为同一个 uint 动作，供 tick 中的 HLSL 端口使用。 |
| `record Agent { float4 Position; float4 Velocity; }` | 命名的 StructuredBuffer 记录。字段为 32 位标量或向量，以声明顺序组成记录。 |
| `output Stones = instances(MeshSlot, Steps, Count);` | 将持久 `buffer<DreamInstance>` 与可选持久计数绑定到场景适配器的网格槽。缺省计数取 Buffer 容量。 |
| `output Bricks = instances(BrickMesh, BricksOut, per_site=48);` | 一个输入位置最多拥有 48 个连续实例槽。对位置区间 [2, 5) 的写入会使 GPU Scene 更新实例行 [96, 240)。有计数器时放在 `per_site` 前。默认每位置一行。 |
| `output Wall = triangle_mesh(Stone, Points, Normals, Indices, IndexCount);` | 用常驻的局部坐标、法线和三角形索引绘制一个材质段。首项为 Actor 的 Material Slots 键，最后一项为 GPU 产生的有效索引数。 |
| `output Hits = events(HitRecords, HitCount, limit=64);` | 供 CPU 显式请求的限量快照。数据须为持久 Buffer，计数器须为该 Buffer 的持久 `counter(of=HitRecords)`。上限以记录个数计，须在 1 与容量之间。 |

动作名可以直接连到 `hlslfun` 的 `uint` 端口。例如在车间里，`action NextCultivar = pressed(C, Gamepad_FaceButton_Left);` 同时接受键盘 C 与手柄左侧面键。`pressed` 和 `released` 分别累计各绑定键的按下、松开次数。下一次成功的模拟 tick 消费这个计数，两次快速点按可以得到 2。`held` 在任意一个绑定键按住时为 1，全部松开后为 0。按键使用 UE 的数字键名，修改文件即可重新绑定。本地 Play/游戏从第一个本地玩家接收输入。编辑器预览默认提供 0，可在 Actor 的 Parameters 里覆盖动作值做单步调试。

`DreamInstance` 固定为三行 `float4`，共 48 字节。Position.xyz 为位置，Position.w 为可见标记；Rotation 为 xyzw 四元数；Scale.xyz 为缩放。导出阶段和计算阶段共用该 ABI。

### GPU 三角网格

```text
state Points : buffer<float4>(capacity=4096);
state Normals : buffer<float4>(capacity=4096);
state Indices : buffer<uint>(capacity=12288);
state IndexCount : counter(of=Indices);
output Wall = triangle_mesh(Stone, Points, Normals, Indices, IndexCount);
```

把这段声明放在 `pipeline` 内。生成 pass 写入 `Points[i].xyz`（局部厘米）、`Normals[i].xyz`（单位法线）、索引和有效数。每三个连续索引组成一个三角形。位置和法线须具有相同容量，`IndexCount` 须绑定到本输出的索引 Buffer。UE 材质的 UV0 取自 `float2(Points[i].w, Normals[i].w)`。后续 pass 可以直接读这些流，也可以先加工几何，再把结果流接到输出。

在 Actor 的 Material Slots 里为 `Stone` 指定表面材质，设置能覆盖所有生成结果的 Local Bounds Extent，单位为厘米。渲染器按 GPU 计数提交完整三角形，有效数会截到索引容量并向下取 3 的倍数。例如容量为 7、计数为 7 时绘制 2 个三角形。生成器应遵循 UE 的三角形绕序。每个已用顶点都需要写入有效数据；任意索引超出顶点容量时，发布步骤会把该三角形的三个索引全部置零，使之退化。多个 `triangle_mesh` 声明可以共享顶点/法线流，分别绑定各自的索引、计数与材质。兼容布局的重载会保留几何状态，删除输出会移除对应的渲染组件。

C++ 宿主可以派生 `ADreamPipelineActor`，在 `GatherSceneInputs` 填充具名结构化输入、`Changed` 键与半开区间对应的 `Spans`（起点和数量）。在整图重载时重送有效记录，在删减输入时清空退休的行。城镇示例用五个输入流，把结构解算与实例展开分开。

普通 Buffer 支持 float / int / uint 和它们的 2、3、4 分量向量、自定义记录、DreamInstance。纹理类型支持 int 标量和 float / uint 的 1、2、4 分量。容量是可分配元素数，`counter` 保存 GPU 决定的有效数。当有效数驱动派发时，执行器负责按容量限制、生成间接参数和尾组检查。输入计数 / 状态是数据，调度组数与绘制参数是独立的 GPU 命令参数。

## hlslfun 与资源绑定

结构化 Buffer 在 HLSL 中调用 `GetDimensions(count, stride)` 时返回声明的容量和字节步长。该容量同样约束可写视图，计数器具有一个可寻址元素。河市示例据此在满员时拒绝新增村民。

- `read` 声明只读资源，`write` 声明写入，`readwrite` 声明同一道 pass 对同一资源的读写。重复绑定同一资源时仅允许全为只读。
- `param` 声明标量。每道 pass 都必须显式绑定内核的全部端口；参数名、Buffer 类型、纹理维度和元素类型在绑定阶段校验。
- 内嵌正文用 `threads=(X,Y,Z);` 配置单组布局。各维度须为正整数，Win64 D3D12 每组乘积最多 1024，Z 至多 64。当前维度组合的硬件支持由实际编译后端决定。
- 每个合法逻辑线程可以使用 `Index`、`Cell`、`Id`、`ActiveCount`。正文模式由框架生成入口和边界检查，适合逐元素计算。`readwrite` 逐格独立更新需要保持同一 pass 中各次调用负责的写入地址唯一。邻域读与写可使用不同的输入和输出步骤。
- 完整外部入口用 `source=file("Bounds.hlsl"); entry=ReduceBoundsCS;`。路径相对 .dcs 文件所在目录，依赖文件内容也参加程序哈希。外部入口使用它自己的 `[numthreads]`，可选的 `threads=(...)` 是对编译结果的断言。完整入口自行处理边界，尤其是含组内屏障的算法。
- 源码错误保留导入文件信息；内嵌正文的源行号传递给后端，可将编译错误定位到 .dcs 行。

### 外部纹理资产

把 `input Density : texture3d<float4>(size=external);` 连接到 `read Volume : texture3d<float4>;`，并在 `BindSimulationResources` 中通过 `Invocation.ExternalVolumeTextures.Add(TEXT("Density"), VolumeTexture);` 提供已创建渲染资源的 `UVolumeTexture`。普通二维资产使用 `Invocation.ExternalInputTextures.Add(TEXT("Weather"), WeatherTexture);`。每次提交都要提供所声明的外部纹理，二维 Render Target 仍通过 `Invocation.ExternalTextures` 绑定。

体纹理端口使用 HLSL 的 `Texture3D<T>`，可以 `Volume.Load(int4(x, y, z, mip))`，也可以 `Volume.SampleLevel(DcsLinearWrap, uvw, lod)`。`DcsLinearWrap` 在三轴循环寻址，并在线性插值体素和相邻 mip 后返回结果，二维纹理也可共用。内嵌正文可以直接使用它。另一种采样器 `DcsLinearClamp` 将越界坐标限制在边缘，适合流体平流。外部 HLSL 只使用其中一个采样器时，将使用的采样器声明在 `register(s0)`。同一入口同时使用两者时，Wrap 放在 `s0`，Clamp 放在 `s1`。按编译后实际使用的采样器确定槽位。内嵌正文可以直接用这两个名字。`Volume.GetDimensions(mip, width, height, depth, levels)` 返回绑定视图的实际尺寸和 mip 数。体积输入使用具名的其它派发资源、`fixed(x,y,z)` 或 `one` 确定工作范围。

资产的 float 端口支持归一化与浮点纹理格式。整数端口使用对应的整数像素格式。采样遵循 UE 资产的 sRGB 设置和当前驻留的 mip，存储数值场时使用线性纹理资产。

## 半精度存储与分层派发

二维纹理和二维纹理数组支持 `half`、`half2` 与 `half4`，对应 R16F、RG16F 与 RGBA16F。声明和端口的精度必须匹配。外部 HLSL 仍然声明 `Texture2D<float4>` 或 `RWTexture2DArray<float4>` 等浮点视图。硬件写入时舍入，取样后按 float 运算。Buffer、记录、体积输入、标量参数保持原有类型。

用 `DreamPipelineLanguage::CompileFile(Path, Plan, Error, N)` 或 `CompileText(Path, Text, Plan, Error, N)` 指定编译时批量大小。省略 N 时使用 1。只有 `capacity=batch` 和数组第三维使用这个值，显式层数不受影响。改变持久资源层数会改变布局，重建实例时需重新绑定输出。每轴最大 16384，层数 1 至 2048，单资源小于 2 GiB，还须符合当前 RHI 限制。

数组的 `over=elements(Flow)` 覆盖宽、高、层数，内嵌正文可用 `Id.z` 取层、`Index` 读取连续展平索引。外部入口用 `SV_DispatchThreadID.z` 取层，裁剪尾组。数组按声明分配，也可通过 `Invocation.ExternalTextureArrays.Add(TEXT("Flow"), Target)` 绑定同尺寸同格式的 `UTextureRenderTarget2DArray`。写目标需启用 UAV，初始化要清除所有层时，在 Init 之前打开 `bTargetArraySlicesIndependently`。数组不接受 `size=external`。同一层的空间邻域取样用 `float3(uv, Id.z)`，层与层之间不会插值。

## 事件、范围和状态

事件体内的 `repeat(N)` 将一组 pass 按顺序在编译时展开。以 [TorchFlow](../DreamSource/Compute/TorchFlow/TorchFlow.dcs) 的压力迭代为例，每轮先写 Scratch，再写回 Pressure。

```text
repeat(6) {
    pass A { run=Relax; over=elements(Flow); DivIn=Div; PressureIn=Pressure; ScalarOut=Scratch; }
    pass B { run=Relax; over=elements(Flow); DivIn=Div; PressureIn=Scratch; ScalarOut=Pressure; }
}
```

执行计划依次生成 A_0、B_0、A_1、B_1，直至 B_5。展开后仍按每道 pass 校验临时数据流和绑定。次数必须是 1 到 1024 的整数字面量，循环体至少有一道 pass，不能嵌套，单条管线展开后限 4096 道 pass。

`on init { ... }`、`on tick { ... }`、`on stroke { ... }` 和 `on changed(path, spacing) { ... }` 均为具名事件。宿主显式触发相应名称。`changed` 可带一组关注键，任一相关键改变即可执行。多个 pass 依源文件顺序安排；不同事件的临时资源互相隔离。只监听 `changed(path)` 的生产者无法保证在单独的 `changed(spacing)` 调用中已经提供数据，编译器会指出这种连接。

| over | 范围 |
|---|---|
| `one` | 一个逻辑元素。 |
| `fixed(x,y,z)` | 固定逻辑范围，允许 0。 |
| `elements(Resource)` | Buffer 的元素容量，纹理的二维尺寸，或 GPU counter 决定的有效数。 |
| `groups(Counter)` | GPU counter 决定工作组数，每个组完整执行自己的线程布局。在 8×8 的核上，计数 3 会发 3 组共 192 个线程。将 `SV_GroupID.x` 索引到活跃块列表，可把组映射到稀疏的二维/三维区域。 |
| `range(DirtySamples)` | 宿主提供的一维范围。 |
| `rect(BrushRect)` | 宿主提供的二维格点范围。 |
| `range(DirtySamples,1)` / `rect(BrushRect,1)` | 两端 / 四边各扩大一格，裁至实际工作范围。 |

当前接口用明确的前后两个持久状态或工作 Buffer 表达帧之间的计算。例如一阶段读旧状态写新状态，下一阶段把结果发布到渲染所读的 Buffer。同一管线可以保留多份独立实例，每份各自拥有其缓冲与参数。

`groups` 的内嵌正文可读 `GroupId`、`GroupThreadId`（uint3）、`GroupLane`（uint）和 `ActiveCount`（有效组数）。`Index` 是按组展平的线程索引。间接命令的 X 维取钳制后的计数、Y/Z 均为 1；每组的 `numthreads` 可以是多维的。多道 pass 使用同一未改写的计数与换算宽度时共用间接参数。写计数后会重新生成参数。完整外部入口直接使用 HLSL 系统语义。宿主 Actor 的 `RunCustomEvent(name)` 可触发例如 `on restore` 的自定义事件，初始化、逐帧和输入更新继续使用各自的现有入口。

当 `elements` 以 `UTexture2D` 资产为范围，或 `rect` 需要根据资产裁剪时，渲染线程使用同一提交所绑定的 SRV 尺寸来派发。纹理流送替换资源后，着色器和派发会一起使用新尺寸。提交诊断将此类范围标记为 `asset SRV`。

Actor 的 `FixedStepHz` 为 0 时沿用显示帧时间。正数表示按固定步长累计推进；没有 CPU 事件订阅或单次读回请求时，宿主把同一帧的多个子步作为一个 RDG 图提交。按下/松开计数在首个子步消费，按住状态传给每个子步。`MaxCatchUpSteps` 限制单帧补步数，超出部分由 `DroppedSimulationSeconds` 记录。`StepSimulation(dt)` 保持“一次显式步进”的语义。

`ADreamGridSurface` 为规则网格提供 `SurfaceOffset` 与 `SurfaceNormal` 两个持久纹理，分别支持 `texture2d<float4>` 和 `texture2d<half4>`。使用相同的固定纹理尺寸，网格顶点数将跟随管线声明。在 init 和 tick 中写入局部位移、局部法线，材质可在同一 GPU 上采样。`CellSize` 须与求解器使用的厘米尺度一致。自定义宿主可以在 `BindSimulationResources` 给任意事件提供所需的外部纹理。

## 检查与执行计划

```powershell
.\Scripts\dcs.ps1 dump X:\UnrealEngine\Engine\Plugins\Marketplace\DreamComputeShader\DreamSource\Compute\SplineStairs.dcs
```

从示例工程根目录运行。脚本根据 `.uproject` 的引擎关联调用 `DreamPipeline` commandlet，将日志和计划写入 `Saved/DCS`。返回 0 表示文本和资源连接校验成功，1 表示编译诊断，2 表示参数或输出路径错误。dump 中可看到各资源的容量/步长、事件、实际端口映射、内核组尺寸、工作范围和场景输出。运行时 Shader 字节码和 RHI 接口仍需用目标设备验证。

布局哈希记录跨次调用的资源格式、容量和记录字段。公式、线程组尺寸、网格槽、输出绑定的变化会更新程序哈希，并保留布局兼容的 GPU 数据。例如已有实例可以同时接入两个不同的显示输出，模拟仍从当前帧继续。程序哈希包含整份 .dcs 和引用的外部 HLSL；改变持久资源记录的含义（即使字节数相同）会改变布局哈希，调用者需要显式重建或迁移。解释失败时保留已有的执行计划。

## 与 DreamShader 的关系

DreamShader 的 pass / read / write 分工和映射回源码行号的体验是设计参照。本版词法解析、语义校验和执行计划实现位于 DreamComputeShader 模块中，安装要求见工程 README。
