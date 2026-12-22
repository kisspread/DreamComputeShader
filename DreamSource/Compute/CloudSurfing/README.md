# Cloud Surfing

`CloudSurfing.dcomp` 在 Win64 D3D12 上调度大气查找表和逐像素体积云光线步进。它使用 Lumaris 的 Cloud Surfing 经典云层和卷云，沿太阳方向采样体积密度，计算多阶散射，并将云的散射与透射率写入一张纹理。源版本为 `3a86fb12e9c078fe390b53e751409460f8a959d6`。[上游源码](https://github.com/Aureliengmz/cloud-surfing/tree/3a86fb12e9c078fe390b53e751409460f8a959d6) · [MIT 许可](LICENSE.CloudSurfing.txt)

## 纹理输入

CloudDrift 实验在 `/Game/CloudDrift` 提供下列纹理。继续使用这组数据可保留 `CloudSurfing.hlsl` 中按原始噪声实测的均值和对比度。

| 管线输入 | UE 资产 | 格式和尺寸 |
| --- | --- | --- |
| `Weather` | `T_CloudSurfWeather` | 线性 RGBA8 的 1024 × 1024 `UTexture2D` |
| `Shape` | `VT_CloudSurfShape` | 线性 RGBA8 的 128³ `UVolumeTexture` |
| `Worley` | `VT_CloudSurfWorley` | 线性 RGBA8 的 64³ `UVolumeTexture` |
| `Detail` | `VT_CloudSurfDetail` | 线性 RGBA8 的 128³ `UVolumeTexture` |

重建数据时，在该版本的上游检出目录获取 `index.html`，用插件自带的 [烘焙脚本](../../../Scripts/Build/bake_cloud_surfing.py) 执行原版的 `FS_WEATHER`、`FS_SHAPE`、`FS_DET` 和 `FS_STATS`。脚本接收 `index.html` 路径及输出目录，依赖 `moderngl`、`numpy` 和 OpenGL 3.3 上下文。CloudDrift 的 `Scripts/build_scene.py` 从项目 `Saved/CloudSurfingBake` 导入天气图和体积图集，设置 `CLOUD_DRIFT_REIMPORT=1` 可重新导入。天气图应保持最高 mip 常驻（Never Stream），以免流送降级改变云场。独立宿主可导入同一组 TGA，使用 128、64、128 像素的方形切片重建对应体纹理，保留 RGBA 通道，关掉 sRGB 和虚拟纹理，为体纹理生成 `SimpleAverage` mip。采样由 `DcsLinearWrap` 插值并循环寻址。

## 宿主调用

用 `FDreamPipelineGPU::LoadFile` 加载 `CloudSurfing.dcomp`。每次提交时，通过 `ExternalInputTextures` 绑定 `Weather`，通过 `ExternalVolumeTextures` 绑定 `Shape`、`Worley`、`Detail`。通过 `ExternalTextures` 绑定五张同尺寸、带 UAV 的线性 Render Target。

| 名称 | 格式 | 内容 |
| --- | --- | --- |
| `CloudRaw` | `PF_A32B32G32R32F` | 当前帧的散射 RGB 和透射率 A |
| `CloudFrame` | `PF_A32B32G32R32F` | 当前帧重投影与滤波后的输出 |
| `PreviousCloud` | `PF_A32B32G32R32F` | 上次提交的 `CloudFrame` |
| `CloudDepth` | `PF_R32_FLOAT` | 消光加权的视线距离（米），0 表示无深度 |
| `PreviousDepth` | `PF_R32_FLOAT` | 上次提交的 `CloudDepth` |

将连续 11 个 `float4` 上传为 `ViewData`。前向、右向和上向使用相互正交的单位向量，投影偏移单独传入。

| 行 | XYZ | W |
| --- | --- | --- |
| 0 | UE 世界相机位置，单位米 | 覆盖率，范围 0–1 |
| 1 | 相机前向单位向量 | 水平半视场角的正切 |
| 2 | 相机右向单位向量 | 垂直半视场角的正切 |
| 3 | 相机上向单位向量 | 已经过的秒数 |
| 4 | 指向太阳的 UE 世界单位向量 | 0 |
| 5 | 上一帧相机位置，单位米 | 历史有效时为 1，重置时为 0 |
| 6 | 上一帧前向单位向量 | 上一帧水平半视场角的正切 |
| 7 | 上一帧右向单位向量 | 上一帧垂直半视场角的正切 |
| 8 | 上一帧上向单位向量 | 逐帧递增的采样索引，抖动每 64 帧循环 |
| 9 | 当前投影偏移 X、Y 和上一帧投影偏移 X | 上一帧投影偏移 Y |
| 10 | 上一帧秒数、已积累的历史帧数、0 | 0 |

第 9 行的投影偏移取自 UE 无抖动视图投影的 `M[2][0]` 和 `M[2][1]`。首次提交 `init`，生成透射率和多阶散射查找表。每帧更新 `ViewData` 后提交 `tick`，它依次更新天空辐亮度查找表、对云层步进、重投影历史。合成 `CloudFrame` 后，将本帧颜色和深度用作下帧历史，并交换两张对应的写入纹理。初次绘制、切镜、切换预设、调整分辨率或视场角时将历史标为无效，并把累计帧数归零。

`CloudFrame.rgb` 为积分后的线性 HDR 散射，`.a` 为剩余透射率，清透像素是 `(0, 0, 0, 1)`。宿主把云的散射转换为场景辐亮度单位，以 `SceneColor * CloudFrame.a + CloudFrame.rgb * RadianceScale` 合成，再做色调映射。

## 移植范围

云场使用原版的天气覆盖率、塔状云包络、噪声侵蚀和曲面云层。步进保留密度边界细化、远近太阳采样和大气透射，按 CloudDrift 的海面高度裁剪。滤波沿用原版逐帧变化的像素抖动、3 × 3 边缘感知权重和局部方差夹取。这里以深度检查和双线性重采样取得历史颜色，并补偿水平风移。宿主控制云层输出分辨率，浏览器版另有天气最大值金字塔和自适应分辨率。CloudDrift 提供天空背景、海面和色调映射。原版的可选高积云层和夜间月光属于浏览器版的扩展模式。
