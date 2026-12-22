# PBR 体积云：WDAS Cloud 真实云模型（Volumetric Clouds）

`volumetric_clouds`：基于 **Walt Disney Animation Studios（WDAS）Cloud Data Set** 的真实云密度三维数据（250×170×307 R8 + mip 链）实时体积渲染，演示 Beer-Lambert 消光、双叶 Henyey-Greenstein 相位、太阳方向步进自阴影、多重散射近似与 4 个光照预设。

## 启动与操作

```powershell
# 热重载开发
.\dev.cmd -Project volumetric_clouds

# 直接运行
.\build\debug\bin\VulkanFramework.exe --project volumetric_clouds

# 冒烟测试 / 截图
.\build\debug\bin\VulkanFramework.exe --project volumetric_clouds --frames 60 --vsync off --screenshot clouds.tga
```

| 输入 | 功能 |
| --- | --- |
| 鼠标左键拖拽 | 环绕相机 |
| 滚轮 | 缩放（7 - 20 km） |
| `W` / `A` / `S` / `D` | 平移观察点 |
| `Q` / `E` | 降低 / 抬高观察点 |
| `Shift` | 加速平移/升降 |
| 方向键 `↑` `↓` | 调整太阳仰角 |
| 方向键 `←` `→` | 调整太阳方位角 |
| `[` / `]` | 降低 / 提高曝光 |
| `-` / `=` | 降低 / 提高云密度（消光系数） |
| `1` - `4` | 晴日 / 柔光 / 逆光 / 夕照 |
| `V` | 循环画质（低 160×10 / 中 320×20 / 高 448×28；主步数 × 太阳步数） |
| `Space` | 自动环绕开/关 |
| `R` | 重置相机、预设与画质 |

## 云模型与渲染

- **真实数据**：云体密度直接来自 **Walt Disney Animation Studios（WDAS）Cloud Data Set** 的 `wdas_cloud_eighth.vdb`（第八分辨率变体；官方完整 VDB 约 2.9 GB）。许可证 **CC BY-SA 3.0**（© 2017 Disney Enterprises, Inc.），参考照片 Kevin Udy（CC BY-SA 3.0）。
- **复现流程**：
  - `tools/download_disney_cloud.py` 通过 HTTP Range 读取官方 2.8 GiB ZIP 的中央目录，只下载选定成员到 `build/disney_cloud_src/`；
  - `tools/convert_disney_cloud.py` 用 OpenVDB Python 读取 `density` 网格，裁剪到 active 包围盒 `(-131,-41,-179)..(118,128,127)`，写出 250×170×307、`sqrt(density)` 8-bit 编码的 R8 体积文件（`V3D1` 头 + 12.44 MiB 数据，x 最快）。
  - 转换环境可用 `micromamba create -p build/vdb_env -c conda-forge python=3.11 openvdb numpy` 创建，再运行 `micromamba run -p build/vdb_env python tools\convert_disney_cloud.py`。
- **引擎 3D 纹理**：`fw::TEXTURE_VOLUME` / `TextureCache::loadVolumeFromFile` 创建 `VK_IMAGE_TYPE_3D`、`VK_FORMAT_R8_UNORM` 纹理，CPU 生成盒式滤波 mip 链（`TEXTURE_VOLUME` 支持 `V3D1` R8 与 `V4D1` RGBA8）。
- **体积渲染（`shaders/cloud.frag`）**：
  - 在模型世界包围盒（x -4..4 km，y 0.7..6.14 km，z -4.912..4.912 km，32 m/体素）内 ray-march；先与紧致包围椭球求交，直接跳过约 41% 不命中云体的天空光线，并把命中光线的步进区间收紧到椭球弦长；
  - 固定步中采样避免逐像素 dither 在旋转时产生“沸腾”噪点；
  - Beer-Lambert 消光 + front-to-back 能量守恒积分；
  - 双叶 Henyey-Greenstein 相位 + 银边前向散射瓣；
  - 每个有密度采样点向太阳做 20 步（中画质）二次步进自阴影，并用 4 阶光学深度指数和近似多次散射，避免云体内部死黑；
  - 主光线在 `textureLod(..., 0.0)` 采样 mip 0 保留第八分辨率细节；太阳阴影步进在 `LOD 1.5` 采样预过滤密度，避免薄高密度壳层的盐粒状阴影噪声；
  - 深蓝天空背景由 `cloud.frag` 解析生成（钴蓝到地平线浅蓝渐变，低太阳时地平线带暖色晚霞）；ACES tone mapping。
- **预设与画质**：4 个预设 **晴日 / 柔光 / 逆光 / 夕照**；方向键调节太阳仰角/方位角，`[` `]` 曝光，`-` `=` 密度；3 档画质 **低 160×10 / 中 320×20 / 高 448×28**。
- **HUD**：显示 WDAS / Disney / CC BY-SA 3.0 / Kevin Udy 署名与当前预设/画质/密度信息。

## 尺度说明

体积云案例直接使用真实 WDAS 云模型：250×170×307 体素，每体素 32 m，世界包围盒 x -4..4 km、y 0.7..6.14 km、z -4.912..4.912 km；默认相机距云约 9.4 km。密度来自 eighth 分辨率变体，转换时只做裁剪与编码、未改变云体形状。深蓝天空背景为解析生成（不含海面/地平线）。辐射传输参数（消光系数、HG 各向异性、多散射权重）为实时可交互展示做了调校，不是 Hyperion 离线路径追踪的逐项复刻，也不是气象模式输出。

## 性能

默认中画质（320×20）在 1280×800、GTX 1650、Debug、关闭 VSync 下约 **95 FPS**（Release 更高）；Release 中画质同样明显更高。

## 资源与许可

- `assets/disney_cloud/wdas_cloud_eighth_density.r8v` — 由 WDAS Cloud Data Set 的 `wdas_cloud_eighth.vdb` 转换的 250×170×307 R8 三维密度纹理（12.44 MiB）。
  - 原数据 **© 2017 Disney Enterprises, Inc.**，**CC BY-SA 3.0**（https://creativecommons.org/licenses/by-sa/3.0/）；
  - 参考照片 **Kevin Udy**，Colorado Clouds Blog（https://coclouds.com/436/cumulus/2012-07-26/），同为 **CC BY-SA 3.0**；
  - 来源仓库：https://github.com/datalad-datasets/disneyanimation-cloud ；官方归档：https://assets.disneyanimation.com/wdas_cloud.zip （`wdas_cloud/README.txt`）；
  - 修改说明：仅提取 `density` 网格、裁剪到 active voxel 包围盒并做 `sqrt` 8-bit 编码（`V3D1` 头）；适配后的体积文件按相同 CC BY-SA 3.0 许可分发。完整署名与许可链接：`assets/disney_cloud/ATTRIBUTION.md`。
- 天空背景、辐射传输着色器与 HUD 为本项目原创实现（`shaders/cloud.frag`、`projects/volumetric_clouds/src/App.cpp`）。

## 截图

![volumetric clouds](../../docs/volumetric_clouds.png)

## 验证

- Debug / Release 运行通过（Khronos validation 无 VUID 错误）。
- WDAS `wdas_cloud_eighth_density.r8v` 三维纹理加载为 250×170×307 R8 volume（含 mip 链），3D 纹理通过 validation 无错误。
- 4 个预设（晴日 / 柔光 / 逆光 / 夕照）、`V` 画质循环（低 160×10 / 中 320×20 / 高 448×28）、`[` `]` 曝光、`-` `=` 密度实测有效。
- 默认中画质 1280×800 GTX 1650 Debug 关闭 VSync 约 95 FPS。
- 旋转抖动优化：Debug validation 下 1200 次鼠标拖拽消息连续环绕约 19 秒（HUD 数值逐帧变化、产生上千条动态文字纹理）：约 95 FPS，0 次 `Texture limit` / `Could not upload a text texture`，0 条 VUID / Validation Error；主光线固定步中采样（无逐像素 dither 闪烁），包围椭球跳过约 41% 天空像素。
- 太阳自阴影步进在主光线 LOD 0 细节与 LOD 1.5 预过滤阴影之间取得平衡，无早期 eighth 分辨率的盐粒噪声。

## 相关文件

- 场景源码：`projects/volumetric_clouds/src/App.cpp`
- 着色器：`shaders/cloud.frag`
- 资源与转换脚本：`assets/disney_cloud/`、`tools/download_disney_cloud.py`、`tools/convert_disney_cloud.py`
- 框架与完整 App API 文档：[`docs/framework.md`](../../docs/framework.md)
