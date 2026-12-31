# PBR 体积云：WDAS Cloud 真实云模型（Volumetric Clouds）

`volumetric_clouds`：基于 **Walt Disney Animation Studios（WDAS）Cloud Data Set** 的真实云密度三维数据（250×170×307 R8 + mip 链）实时体积渲染，演示 **Beer–Lambert 消光（外散射）**、**可独立调节的内散射 / 外散射系数**、双叶 Henyey–Greenstein 相位、太阳方向步进自阴影、多重散射近似、**内部云体排放 Emission 场景**（体积自发光核心 + 对周围云体的内部散射照明）与 4 个光照预设。

![volumetric clouds](../../docs/volumetric_clouds.png)

## 启动与操作

```powershell
# 热重载开发
.\dev.cmd -Project volumetric_clouds

# 直接运行
.\build\debug\bin\VulkanFramework.exe --project volumetric_clouds

# 冒烟测试 / 截图
.\build\release\bin\VulkanFramework.exe --project volumetric_clouds --frames 60 --vsync off --screenshot clouds.tga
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
| `-` / `=` | 降低 / 提高云密度（0.05–2.50，步进 0.05；**降低密度可让内部中心 Emission 散射而出**） |
| `Z` / `X` | **内散射系数 σs ×0.10（范围 0.20–2.00）** |
| `F` / `G` | **外散射（消光）系数 σt ×0.10（范围 0.20–2.00）** |
| `O` / `P` | **内部排放 Emission −0.15 / +0.15（范围 0.00–4.00）** |
| `M` | **切换内部排放调色板：熔金琥珀 / 青蓝等离子 / 紫晶雷暴** |
| `1` - `4` | 晴日 / 柔光 / 逆光 / 夕照（同时切换密度、曝光、太阳、散射与排放预设） |
| `V` | 循环画质（低 160×10 / 中 320×20 / 高 448×28；主步数 × 太阳步数） |
| `H` | **隐藏 / 显示全部文字叠加面板**（标题、参数、操作提示、署名）；隐藏后画面无任何文字遮挡，便于观赏或干净截图 |
| `Space` | 自动环绕开/关 |
| `R` | 重置相机、预设与画质（不改变文字面板显示状态） |

HUD 第一行显示当前预设、密度、曝光、太阳仰角、**内散射 ×**、**外散射 ×** 与相机高度；第二行显示画质、步进、**内部排放 Emission ×数值（调色板）** 与散射模型。按 `H` 可一键隐藏整个文字面板，再按一次恢复。

环境变量（用于脚本截图 / 回归验证）：

```powershell
$env:CLOUD_PRESET='0'         # 0 晴日 / 1 柔光 / 2 逆光 / 3 夕照
$env:CLOUD_INSCATTER='1.0'    # 内散射系数倍率（0.20–2.00）
$env:CLOUD_OUTSCATTER='1.0'   # 外散射/消光系数倍率（0.20–2.00）
$env:CLOUD_EMISSION='1.0'     # 内部排放强度（0.0–4.0）
$env:CLOUD_EMISSION_MODE='0'  # 0/amber 熔金琥珀 / 1/cyan 青蓝等离子 / 2/violet 紫晶雷暴
$env:CLOUD_DENSITY='0.22'     # 基础密度（0.05–2.50；降低后中心 Emission 更易散射而出）
$env:CLOUD_EXPOSURE='1.0'     # 曝光（0.50–2.00）
$env:CLOUD_SUN_EL='0.72'      # 太阳仰角（rad）
$env:CLOUD_SUN_AZ='-0.85'     # 太阳方位角（rad）
$env:CLOUD_QUALITY='1'        # 0 低 / 1 中 / 2 高
$env:CLOUD_YAW='0.20'         # 相机方位角
$env:CLOUD_PITCH='-0.08'      # 相机俯仰角
$env:CLOUD_DIST='9400'        # 相机距离（m）
$env:CLOUD_AUTOROT='0'        # 自动环绕 开/关
$env:CLOUD_HUD='0'            # 0 = 启动即隐藏全部文字面板（等同按 H），1 = 显示
.\build\release\bin\VulkanFramework.exe --project volumetric_clouds
Remove-Item Env:CLOUD_*
```

## 内散射 / 外散射数值设置

`shaders/cloud.frag` 把消光与散射拆成两个独立可调系数（基础消光 `EXTINCTION = 0.013 m⁻¹`，`density(p)` 为 WDAS 体积密度）：

```text
σt(p) = EXTINCTION · density(p) · densityScale · outScatter          // 外散射/消光
σs(p) = 0.98 · EXTINCTION · density(p) · densityScale · inScatter    // 内散射
ω0    = clamp(0.98 · inScatter / outScatter, 0, 3)                  // 有效单次散射反照率

T_step = exp(-σt · dt)
L_step = (1 - T_step) · ω0 · (L_sun_direct + L_ambient + L_internal_emission)
```

- **内散射 `inScatter`**（`Z/X`，默认 ×1.00）：放大云体对太阳、天空环境光与内部排放光的散射贡献；提高后云体更亮、更通透。
- **外散射 / 消光 `outScatter`**（`F/G`，默认 ×1.00）：同时作用于相机路径步进透射率 `exp(-σt dt)`、太阳自阴影光学深度与内部排放光阴影；提高后云体更致密、阴影更深、光衰减更强。
- 默认 `inScatter = outScatter = 1.00` 时 `ω0 = 0.98`，与原先 `albedo = 0.98` 的体渲染行为一致；`Emission = 0` 可完全关闭排放场景回到原体积云。
- 物理上单次散射反照率应 ≤ 1（`inScatter ≤ outScatter`）；着色器为便于演示将 `ω0` 上限钳制到 3.0，二者可独立调节。

![in/out scattering comparison](../../docs/volumetric_clouds_scatter.jpg)

## 内部排放 Emission 场景（内部云体光照）

`cloud.frag` 在云体内部增加了一个随时间呼吸/闪烁的发光核心，同时实现 **体积自发光** 与 **内部光源对周围云体的散射照明**：

- **核心位置与尺度**：**云体内部中心** —— WDAS 体积的密度加权质心 `(-40, 2890, 280) m`，半径 `900 m`。核心位于云体深处：高密度（如 ×1.00）时光学厚度大，排放被云体遮蔽；降低密度（`-` 键 / `CLOUD_DENSITY`，低至 0.05）或降低外散射后，光学厚度下降到 0.5–2 左右，中心 Emission 便能散射出来并照亮周围云壁。
- **体积排放**（`emissionShape`）：白热高斯核心 + 柔光晕 + 6 组随时间演化的等离子/余烬丝状扰动；沿相机路径按前向积分累积
  `L_emit = ∫ T(t) · emitHot · Emission · pulse(t) · shape(p) · 0.18 dt`（`emitHot = palette(0.32)`，更深的暖金/青蓝/紫红色相）。
- **内部云体光照**（`EMIT_LIGHT_LUM = 5.5e7`，软化半径² `5.2e5`，作用范围 `3500 m`）：在距核心 3500 m 内的云体采样点，把核心视为内部点光源
  `L_core = Emission · pulse · emitColor · LUM / (d² + soften)`，乘以 HG 相位 `0.68·HG(0.28) + 0.32·HG(-0.18)` 与沿 `p → 核心` 的 4 步粗粒度云体透射率（LOD 2.4）；再乘以局部 `ω0` 并随相机路径散射积分，使核心**照亮周围云体内部与云壁**，而不仅是一个叠加光斑。
- **呼吸 / 闪烁**：`pulse = 0.86 + 0.14·sin(2.1t + 1.6·sin(0.73t))`；紫晶雷暴调色板叠加 `0.84 + 0.16·sin(7.3t + 1.8·sin(2.9t))` 的雷电闪烁。
- **调色板**（`M` 循环）：
  - `0` **熔金琥珀**：`(1.00, 0.21, 0.02) → (1.00, 0.66, 0.20)`（默认晴日）
  - `1` **青蓝等离子**：`(0.00, 0.42, 1.00) → (0.42, 0.86, 1.00)`
  - `2` **紫晶雷暴**：`(0.52, 0.06, 1.00) → (0.92, 0.42, 1.00)`
- **性能隔离**：直射排放仅在核心 2.5 倍半径内做三角函数丝状计算；内部散射光与 4 步阴影只在距核心 3500 m 的云样本上求值，不影响天空与远区云体。

![density vs emission](../../docs/volumetric_clouds_density.jpg)

上图（晴日预设、Emission ×1.00、内/外散射 ×1.00）展示密度对内部排放的影响：×1.00 时中心核心被高密度云体遮蔽；×0.50 时光学厚度降低开始透出；×0.25 时中心 Emission 散射照亮云体；×0.10 时内部光芒明显散射而出。

![emission modes](../../docs/volumetric_clouds_emission.jpg)

`CloudSettings` 字段复用（ABI 保持 v7，无结构体变化）：

| App 字段 | `cloud.frag` 含义 |
| --- | --- |
| `cloud.coverage` → `cloudShape.x` | 内散射系数倍率 `inScatter` |
| `cloud.density` → `cloudShape.y` | 基础密度倍率 |
| `cloud.baseAltitude` → `cloudShape.z` | 内部排放强度 `Emission`（0–4） |
| `cloud.topAltitude` → `cloudShape.w` | 排放调色板索引（0/1/2） |
| `cloud.wind` → `cloudLook.x` | 外散射/消光系数倍率 `outScatter` |
| `cloud.silver` → `cloudLook.w` | 前向银边散射权重 |
| `cloud.steps` / `cloud.lightSteps` | 主光线 / 太阳阴影步数 |

## 云模型与渲染

- **真实数据**：云体密度直接来自 **Walt Disney Animation Studios（WDAS）Cloud Data Set** 的 `wdas_cloud_eighth.vdb`（第八分辨率变体；官方完整 VDB 约 2.9 GB）。许可证 **CC BY-SA 3.0**（© 2017 Disney Enterprises, Inc.），参考照片 Kevin Udy（CC BY-SA 3.0）。
- **复现流程**：
  - `tools/download_disney_cloud.py` 通过 HTTP Range 读取官方 2.8 GiB ZIP 的中央目录，只下载选定成员到 `build/disney_cloud_src/`；
  - `tools/convert_disney_cloud.py` 用 OpenVDB Python 读取 `density` 网格，裁剪到 active 包围盒 `(-131,-41,-179)..(118,128,127)`，写出 250×170×307、`sqrt(density)` 8-bit 编码的 R8 体积文件（`V3D1` 头 + 12.44 MiB 数据，x 最快）。
  - 转换环境可用 `micromamba create -p build/vdb_env -c conda-forge python=3.11 openvdb numpy` 创建，再运行 `micromamba run -p build/vdb_env python tools\convert_disney_cloud.py`。
- **引擎 3D 纹理**：`fw::TEXTURE_VOLUME` / `TextureCache::loadVolumeFromFile` 创建 `VK_IMAGE_TYPE_3D`、`VK_FORMAT_R8_UNORM` 纹理，CPU 生成盒式滤波 mip 链（`TEXTURE_VOLUME` 支持 `V3D1` R8 与 `V4D1` RGBA8）。
- **体积渲染（`shaders/cloud.frag`）**：
  - 在模型世界包围盒（x -4..4 km，y 0.7..6.14 km，z -4.912..4.912 km，32 m/体素）内 ray-march；先与紧致包围椭球求交，直接跳过约 41% 不命中云体的天空光线，并把命中光线的步进区间收紧到椭球弦长；
  - 固定步中采样避免逐像素 dither 在旋转时产生“沸腾”噪点；主步数随 `densityScale × outScatter` 自适应缩放（低密度/低消光时约 40% 标称步数，低密度 Emission 视图仍保持交互帧率）；
  - Beer-Lambert 消光（外散射 `outScatter`）+ front-to-back 能量守恒积分；内散射 `inScatter` 控制散射能量；
  - 双叶 Henyey-Greenstein 相位 + 银边前向散射瓣；
  - 每个有密度采样点向太阳做 20 步（中画质）二次步进自阴影，并用 4 阶光学深度指数和近似多次散射，避免云体内部死黑；
  - 内部排放核心：体积自发光 + 4 步粗粒度阴影的内部点光源散射照明（见上节）；
  - 主光线在 `textureLod(..., 0.0)` 采样 mip 0 保留第八分辨率细节；太阳阴影步进在 `LOD 1.5` 采样预过滤密度，避免薄高密度壳层的盐粒状阴影噪声；
  - 深蓝天空背景由 `cloud.frag` 解析生成（钴蓝到地平线浅蓝渐变，低太阳时地平线带暖色晚霞）；ACES tone mapping。

## 预设与画质

4 个预设同时设置光照与内部排放；任何 `[ ] - = Z X F G O P M` 调整会将预设标为“自定义”：

| 预设 | 密度 | 曝光 | 太阳仰角 / 方位角 | 内散射 | 外散射 | Emission / 调色板 |
| --- | --- | --- | --- | --- | --- | --- |
| 1 晴日 | 0.22 | 1.00 | 41.3° / −48.7° | ×1.00 | ×1.00 | ×1.00 熔金琥珀 |
| 2 柔光 | 0.22 | 0.98 | 25.8° / −8.6° | ×1.05 | ×1.00 | ×1.60 青蓝等离子 |
| 3 逆光 | 0.26 | 0.98 | 18.3° / 214.9° | ×1.15 | ×1.05 | ×1.50 紫晶雷暴 |
| 4 夕照 | 0.24 | 1.00 | 10.3° / −37.2° | ×1.00 | ×1.05 | ×1.20 熔金琥珀 |

预设使用较低密度（0.22–0.26），使位于云体内部中心的 Emission 核心在启动时即可散射出来；按 `=` 提高密度到 ≈1.00 时核心会被云体遮蔽，再按 `-` 降低密度（最低 0.05）会重新明亮地散射而出。

3 档画质：**低 160×10 / 中 320×20 / 高 448×28**（主步数 × 太阳阴影步数）。主光线步数会按 `densityScale × outScatter` 自动调节（低密度/低消光时降到标称值的约 40%，保持画质同时避免低密度全步进导致掉帧）。

![presets](../../docs/volumetric_clouds_presets.jpg)

## 尺度说明

体积云案例直接使用真实 WDAS 云模型：250×170×307 体素，每体素 32 m，世界包围盒 x -4..4 km、y 0.7..6.14 km、z -4.912..4.912 km；默认相机距云约 9.4 km。密度来自 eighth 分辨率变体，转换时只做裁剪与编码、未改变云体形状。深蓝天空背景为解析生成（不含海面/地平线）。辐射传输参数（消光系数、HG 各向异性、多散射权重）为实时可交互展示做了调校，不是 Hyperion 离线路径追踪的逐项复刻，也不是气象模式输出；内散射/外散射与内部排放核心为新增的可交互演示场景。

## 性能

Release、1280×800、NVIDIA GTX 1650、关闭 VSync、120 帧实测（默认中画质 320×20）：

- 默认（Emission ×1.00，密度 0.22）：约 **69 FPS**
- 关闭内部排放（Emission 0）：约 **82 FPS**
- 高画质（448×28，Emission ×1.00）：约 **44 FPS**

## 资源与许可

- `assets/disney_cloud/wdas_cloud_eighth_density.r8v` — 由 WDAS Cloud Data Set 的 `wdas_cloud_eighth.vdb` 转换的 250×170×307 R8 三维密度纹理（12.44 MiB）。
  - 原数据 **© 2017 Disney Enterprises, Inc.**，**CC BY-SA 3.0**（https://creativecommons.org/licenses/by-sa/3.0/）；
  - 参考照片 **Kevin Udy**，Colorado Clouds Blog（https://coclouds.com/436/cumulus/2012-07-26/），同为 **CC BY-SA 3.0**；
  - 来源仓库：https://github.com/datalad-datasets/disneyanimation-cloud ；官方归档：https://assets.disneyanimation.com/wdas_cloud.zip （`wdas_cloud/README.txt`）；
  - 修改说明：仅提取 `density` 网格、裁剪到 active voxel 包围盒并做 `sqrt` 8-bit 编码（`V3D1` 头）；适配后的体积文件按相同 CC BY-SA 3.0 许可分发。完整署名与许可链接：`assets/disney_cloud/ATTRIBUTION.md`。
- 天空背景、辐射传输着色器（含内/外散射解耦、内部排放核心与内部散射照明）与 HUD 为本项目原创实现（`shaders/cloud.frag`、`projects/volumetric_clouds/src/App.cpp`），CC0。

## 截图

| 默认：Emission ×1.00 熔金琥珀 |
| --- |
| ![volumetric clouds](../../docs/volumetric_clouds.png) |

| 隐藏文字面板后的纯净画面（`H` 隐藏，`CLOUD_HUD=0`） |
| --- |
| ![volumetric clouds clean](../../docs/volumetric_clouds_clean.png) |

| 内部排放调色板与开关（Off / 熔金 / 青蓝 / 紫晶） |
| --- |
| ![emission modes](../../docs/volumetric_clouds_emission.jpg) |

| 云密度对内部 Emission 的影响（×1.00 遮蔽 → ×0.10 散射而出） |
| --- |
| ![density vs emission](../../docs/volumetric_clouds_density.jpg) |

| 内散射 / 外散射数值对照（×0.50 与 ×1.80） |
| --- |
| ![scattering controls](../../docs/volumetric_clouds_scatter.jpg) |

| 四个预设（晴日 / 柔光 / 逆光 / 夕照） |
| --- |
| ![presets](../../docs/volumetric_clouds_presets.jpg) |

## 验证

- Debug / Release 干净构建通过，Khronos validation 无 VUID 错误。
- WDAS `wdas_cloud_eighth_density.r8v` 三维纹理加载为 250×170×307 R8 volume（含 mip 链），3D 纹理通过 validation 无错误。
- Debug validation（Khronos validation 启用，640×400，2 帧）覆盖 6 组状态：默认晴日（中心 Emission ×1.00）/ Emission 0 / 低密度 0.10 + Emission ×1.4（内部光芒散射而出）/ 青蓝等离子 / 逆光紫晶预设 / 柔光 + `CLOUD_HUD=0`：**0 条 VUID / Validation Error**，全部正常退出。
- 交互实测有效：`H` 隐藏/显示文字叠加面板（`CLOUD_HUD=0` 启动隐藏，截图中无任何标题/参数/操作/署名文字遮挡）、`Z/X` 内散射、`F/G` 外散射、`O/P` 排放、`M` 调色板、4 个预设、`V` 画质、`[ ]` 曝光、`- =` 密度、`Space` 自动环绕；所有设置同步显示于 HUD；`--screenshot` 实际回读画面与 `docs/volumetric_clouds*.png/jpg` 一致。
- 太阳自阴影步进在主光线 LOD 0 细节与 LOD 1.5 预过滤阴影之间取得平衡，无早期 eighth 分辨率的盐粒噪声。

## 相关文件

- 场景源码：`projects/volumetric_clouds/src/App.cpp`（新按键、预设、环境变量、HUD 与 `CloudSettings` 字段复用）
- 着色器：`shaders/cloud.frag`（内外散射解耦、Emission 体积核心与内部云体光照）
- 资源与转换脚本：`assets/disney_cloud/`、`tools/download_disney_cloud.py`、`tools/convert_disney_cloud.py`
- 框架与完整 App API 文档：[`docs/framework.md`](../../docs/framework.md)
