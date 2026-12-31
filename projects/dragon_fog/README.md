# PBRT 第 11.1 节 Volume Scattering Processes · 斯坦福龙 xyzrgb（聚光灯穿雾）

`dragon_fog` 项目把 **PBRT 4th Edition 11.1 Volume Scattering Processes** 做成一幅可 360° 环绕观察的实时场景：**Dragon Illuminated by a Spotlight through Fog**。一尊用户提供的 **斯坦福龙 `xyzrgb_dragon.obj`**（124,943 有效顶点 / 249,882 三角形，Y-up 四足站立姿态）立于雕花石质圆台，下方为**黑白棋盘格大理石地面**；暖色聚光灯穿过充满参与介质（雾）的暗色展厅，形成可见的体积光柱；龙体遮挡光束产生 **3D 体积软阴影**，雾对相机光路与灯光路径产生 **Beer–Lambert 透射衰减**，同时通过单次散射与环境多次散射近似发光。

![dragon fog lit](../../docs/dragon_fog_lit.png)

## 操作

| 输入 | 功能 |
| --- | --- |
| 鼠标左键拖拽 | 360° 环绕旋转（水平 Yaw 无限制，俯仰约 −6°–66°） |
| 滚轮 | 缩放（距离 3.4–9.5 m） |
| `Space` | 自动环绕 开 / 关（默认开启，慢速 0.10 rad/s） |
| `1` / `2` / `3` | 视图：最终合成（透射 + 单次散射）/ 仅单次体积散射 / 关闭雾（清晰空气） |
| `V` | 循环切换上述三种视图 |
| `B` | 雾开 / 关（最终视图 ↔ 关闭雾） |
| `M` | 龙材质：鎏金青铜 / 象牙瓷 / 青玉 |
| `G` | 雾密度：薄雾 ×0.55 / 适中 ×1.00 / 浓雾 ×1.65 |
| `P` | 双叶 HG 后向散射瓣 `g`：−0.28 / 0.00 / +0.45 |
| 方向键 | 移动聚光灯：左右改变方位角，上下改变仰角（0.35–1.00 rad） |
| `[` / `]` | 降低 / 提高曝光 |
| `R` | 重置相机、材质、密度、相位、聚光灯、曝光与视图 |
| `F5` / `F6` | 重编译 shader / 重载场景 DLL |

环境变量（脚本截图与回归验证）：

```powershell
$env:DRAGONFOG_YAW='0.45'         # 相机方位角（弧度）
$env:DRAGONFOG_PITCH='0.15'       # 相机俯仰角
$env:DRAGONFOG_DISTANCE='5.0'     # 相机距离（m）
$env:DRAGONFOG_AUTOROT='0'        # 0 关闭自动旋转
$env:DRAGONFOG_VIEW='final'       # final | scatter | off（也可 0/1/2）
$env:DRAGONFOG_FOG='1'            # 0 等价于关闭雾
$env:DRAGONFOG_MATERIAL='bronze'  # bronze | porcelain | jade
$env:DRAGONFOG_DENSITY='1.0'      # 雾密度倍率（0.15–3.0）
$env:DRAGONFOG_EXPOSURE='1.15'    # 曝光
$env:DRAGONFOG_SPOT_AZ='1.25'     # 聚光灯方位角（弧度）
$env:DRAGONFOG_SPOT_EL='0.92'     # 聚光灯仰角（0.35–1.0）
$env:DRAGONFOG_SPOT_INT='170'     # 聚光灯辐射强度
$env:DRAGONFOG_PHASE_G='-0.28'    # 双叶 HG 后向瓣 g（-0.85–0.85）
$env:DRAGONFOG_STEPS='48'         # 主光线体积步数（24–96）
.\build\release\bin\VulkanFramework.exe --project dragon_fog
Remove-Item Env:DRAGONFOG_*
```

Debug validation：

```powershell
.\build\debug\bin\VulkanFramework.exe --project dragon_fog --frames 2 --vsync off --width 640 --height 400
```

## 场景构成

- **斯坦福龙 xyzrgb**：`assets/xyzrgb_dragon/xyzrgb_dragon.model`（DRG1），由用户提供的经典 Stanford 扫描 `xyzrgb_dragon.obj` 经 `tools/import_xyzrgb_dragon.py` 离线转换（`assets/xyzrgb_dragon/ATTRIBUTION.md`）：124,943 有效顶点（移除 123 个未引用顶点）；249,882 三角形。原始 OBJ 为 **Y-up**（四足站立姿态，头朝 +X）且无顶点法线/UV/顶点色：保持 Y-up 不变，统一缩放至 X 长度 2.20 m，XZ 居中、底面位于 y=0，并重新计算面积加权平滑顶点法线；模型局部范围 x∈[−1.10, 1.10]、y∈[0, 0.9879]、z∈[−0.7318, 0.7318]，最大 XZ 半径 1.137 m，抬高 `0.16 m` 放在圆台顶面。
- **雕花石质圆台**：半径 `1.42 m`、高 `0.16 m`、顶部半径 `1.36 m`、38° 倒角；侧面 58 道垂直凹槽，顶面大理石纹 + 两道黄铜嵌环（`r = 1.30 m`、`r = 0.90 m`）。
- **棋盘格大理石地面**：0.60 m 方格抛光棋盘格（深黑/象牙大理石交替），每格带大理石脉络与随机明暗微差、细缝勾缝、边缘倒角与圆台接触遮蔽；粗糙度约 0.16–0.21，高光聚光灯下呈现暖色象牙/深黑对比。
- **暗蓝画廊背景**：`assets/dragon_fog/gallery_sky.png`（1024×512 equirect，由 `tools/build_dragon_fog_sky.py` 生成）提供冷色渐变、地平线雾带、聚光灯方向的暖色大气辉光与两根微弱壁柱光带。
- **聚光灯**：默认位于距目标 `(0, 0.72, 0)` 半径 `6 m` 的球面上（方位 `1.25 rad`、仰角 `0.92 rad`，约 `(3.45, 5.49, 1.15)`），光锥内半角 `8.5°`、外半角 `14.5°`（`smoothstep` 软边），辐射强度 `170`，颜色 `(1.00, 0.76, 0.50)`，按距离平方反比衰减。方向键可实时改变聚光灯方位/仰角。
- **参与介质（雾）**：`σ_t = 0.075 · densityScale · density(p)`（单位 1/m）；单次散射反照率 `σ_s/σ_t = 0.94`（吸收 `σ_a = 0.06·σ_t`）；密度 = 高度衰减 `mix(1.22, 0.56, smoothstep(0, 6 m, y))` × 缓慢漂移的 2 层 3D 噪声雾絮（随时间演化），均值约 0.95。雾域盒 `(-6.5, 0, -6.5) .. (6.5, 6, 6.5)`。

## Volume Scattering Processes 实现

着色器 `shaders/dragon_fog_scene.glsl`（被 `scene.frag` include，材质标志 `MATERIAL_PBR_DRAGONFOG_SCENE` / `MATERIAL_PBR_DRAGONFOG_FOG`）。

### 1. 吸收、散射与发射

- **吸收**：`σ_a(p) = (1 − 0.94) · σ_t(p)`，通过消光系数降低透射率与散射能量。
- **外散射 / 消光**：`σ_t(p) = σ_a(p) + σ_s(p)`。
- **发射（聚光灯）**：在雾采样点 `p`，聚光灯方向 `L = normalize(lightPos − p)`，辐射亮度
  `Li(p) = lightColor · intensity · spotFalloff(dot(−L, spotDir)) / (|lightPos − p|² + 0.30)`，
  其中 `spotFalloff = smoothstep(cos 14.5°, cos 8.5°, …)`。
- **散射**：`σ_s(p) = 0.94 · σ_t(p)`。

### 2. 光束透射率（Beer–Lambert）

相机 - 表面路径：

```text
Tr(ro, p) = exp( -∫ σ_t(q) ds ) ≈ exp( -σ_t_avg · |p - ro| )
```

- 雾中主光线积分：每个步进样本 `transmittance *= exp(-σ_t(p) · dt)`，主样本 48 步（`DRAGONFOG_STEPS` 可调 24–96），使用 IGN 抖动抑制条带。
- 表面着色：`dragonfogShadeScene()` 用 4 个中点噪声样本近似相机路径积分，把龙 / 圆台 / 地面辐亮度乘以 `Tr(ro, p)`；关闭雾时 `Tr = 1`。
- 灯光到样本路径：`T_light ≈ exp(-σ_t(p) · d_light · 0.70)`（局部消光近似，光柱上方雾更薄），强度随路径指数衰减。

### 3. 单次散射积分

```text
Ls(ro, rd) = ∫ Tr(ro, p) · σ_s(p) · p(rd, L) · Li(p) · V(p) · T_light(p) dt
```

- `V(p)`：3D SDF 软体积阴影。从 `p` 沿 `L` 用 `dfDragonShadow()` 做球面步进，`res = min(res, 5.5 · d / t)` 估算软半影；若光线进入 `sdf > 0`（龙体内部）则 `V = 0`。先做 1.25 m 膨胀包围盒射线测试，完全错过龙体半影区时直接返回 1。
- **双叶 Henyey–Greenstein 相函数**：

```text
p(cosθ, g) = 0.62 · HG(cosθ, g) + 0.38 · HG(cosθ, 0.55)
HG(cosθ, g) = (1 - g²) / (4π · (1 + g² - 2g·cosθ)^1.5)
cosθ = dot(L, rd)   // 入射行进方向 -L 与出射向相机方向 -rd 的夹角
```

  默认 `g = -0.28`（后向散射瓣）：相机位于聚光灯一侧时也能看到明亮的雾中光柱（类似雾中车灯）；第二瓣 `+0.55` 为前向散射，反向环绕到聚光灯背后时出现更亮的逆光光晕。按 `P` 可在 `g = -0.28 / 0.00 / +0.45` 间切换。

- **多次散射近似**：最终视图额外叠加 `vec3(0.007, 0.011, 0.020) · (1 − Tr_camera)` 的低亮度冷色雾环境光，模拟展厅其余漫反射与多次散射填充；在「仅单次体积散射」视图与聚光灯锥体外不启用该填充。锥体外只使用平滑高度密度，不做噪声与阴影步进（性能优化，且不影响可见光柱）。

### 4. 相机射线步进

`dragonfogShadeFog()` 以加法混合全屏四边形（`MATERIAL_TRANSPARENT | MATERIAL_ADDITIVE | MATERIAL_PBR_DRAGONFOG_FOG`，关闭深度写入、保留深度测试，绘制在所有不透明几何之后）执行：

1. 从相机位置到四边形交点求相机射线 `rd`，裁剪到雾域盒 `[tNear, tFar]`；
2. 求不透明终点 `tHit`：地面 `y = 0`；若命中半径 `1.36 m` 的圆台顶面则取 `y = 0.16`；再对龙体 SDF 做 22 次球面步进，命中后取更近的龙表面前表面；
3. 在 `[tNear, tHit]` 均匀步进 48 个样本，逐样本累积透射率与单次散射；若样本在聚光灯锥内，再计算密度噪声、SDF 软阴影、相函数与灯光透射率。

加法混合叠加在不透明场景之上；表面已预先乘以 `Tr(ro, p)`，因此最终颜色满足 `L = Tr · L_surface + Ls`。

> 说明：本场景计算的是 **单次体积散射**（加经验性多次散射填充），不是多次散射随机游走 / 光子映射；不包含发射介质（如火焰）或折射率变化的非均匀介质。

## 3D SDF 体数据（`dragon_sdf.v3d`）

`assets/dragon_fog/dragon_sdf.v3d` 由 `tools/build_dragon_sdf.py` 离线构建：

- 从 `xyzrgb_dragon.model` 表面按面积加权采样 1,200,000 个点，构建 `scipy.spatial.cKDTree`；
- 网格 **128×68×96**（体素约 1.9×1.7×1.8 cm），包围盒 `(-1.22, -0.06, -0.86) .. (1.22, 1.12, 0.86)`（Y-up 模型局部空间，世界空间再加 `y = 0.16`）；
- 体素中心最近表面距离 → 闭合表面壳层 → 连通域泛洪填充得到实体内部 → 高斯平滑 → 有符号距离（**龙体内部为正**，外部为负），归一化到 `[-0.15, +0.15] m`，以 8-bit 存入 **V3D1** 格式（R8 3D 纹理，带 mip 链）；
- 着色器 `uCloudVolume`（scene-set binding 1，`sampler3D`）采样 `textureLod(..., 0.0)`，解码 `sdf = r · 0.30 − 0.15`。

用途：

- **体积阴影**：雾样本朝聚光灯方向球面步进；
- **雾中终点**：相机射线进入龙体 SDF 即停止积分（避免光柱错误覆盖龙体或穿透到龙后方）；
- **SDF 环境遮蔽**：沿法线 3 个半径（3.5 / 8.5 / 17 cm）采样，压暗龙身褶皱与圆台接触处；
- **自阴影**：龙表面朝聚光灯 16 步软阴影追踪（同样使用 1.25 m 膨胀盒提前剔除）。

![dragon fog sdf](../../docs/dragon_fog_sdf.jpg)

> SDF 的 8-bit 精度为 1.2 mm（0.30/255），体素约 1.7–1.9 cm；它只用于软阴影/命中/遮蔽，不参与龙体表面求交，轮廓由 249,882 三角形栅格化 + 4× MSAA 绘制。

## 龙体与圆台材质

龙体使用 `MATERIAL_PBR | MATERIAL_PBR_DRAGONFOG_SCENE` 栅格绘制。`xyzrgb_dragon.obj` 扫描不含 UV 贴图，因此 `textureId = 0`（1×1 白图），着色器改用世界空间 3D 噪声生成程序化 patina（铜锈/砂眼起伏）：

```text
pn  = dfNoise3(p · (4.3, 5.1, 4.7) + (1.7, 3.1, 5.3))
pn2 = dfNoise3(p · (11.0, 12.5, 10.8) + (−3.2, 1.4, 7.6))
patina = smoothstep(0.30, 0.78, 0.62·pn + 0.38·pn2)
crease = texLum · mix(0.83, 1.0, patina)      // texLum = 1（白图）
detail = smoothstep(0.78, 0.99, crease)
albedo = tint · mix(0.74, 1.04, detail)
rough  = clamp(rough + (1 − detail) · 0.14, 0.07, 0.68)
```

金属度工作流 GGX（D / Smith G / Schlick F）：

| 预设 | 基础色 tint | metallic | 粗糙度 | 次表面近似 |
| --- | --- | --- | --- | --- |
| 0 鎏金青铜（默认） | `(0.96, 0.67, 0.28)` | `1.0` | `0.25`（折痕 +0.14） | — |
| 1 象牙瓷 | `(0.90, 0.87, 0.81)` | `0.0`（F0=0.04） | `0.19` | 包裹漫反射 + 背向透光 ×0.20 |
| 2 青玉 | `(0.15, 0.43, 0.35)` | `0.12` | `0.22` | 包裹漫反射 + 背向透光 ×0.42 |

- 聚光灯直接光：`dfEvalBRDF(...) · Li · V(p)`；
- 环境：冷色解析摄影棚环境（背侧软箱 + 顶条 + 暖色地面反射）与 `pbrSkyAmbient/pbrGroundAmbient` 半球环境光；
- 轮廓：冷色掠射 Fresnel 边缘光 + SDF AO；
- 圆台与地面：圆台为独立程序化石材（大理石纹、垂直凹槽、黄铜嵌环金属材质），地面为 0.60 m 黑白/象牙棋盘格大理石（逐格石纹、勾缝、倒角与接触遮蔽，抛光高光）；两者同样使用聚光灯直接光 + SDF 阴影 + 解析环境反射 + 接触 AO；
- 表面辐亮度最后乘以相机路径雾透射率 `Tr(ro, p)`。

## 视图模式

| 视图 | 说明 |
| --- | --- |
| **1 Final（最终合成）** | 不透明表面（带雾透射率）+ 加法体积雾（单次散射 + 多次散射冷色填充） |
| **2 Scatter only（仅单次体积散射）** | 表面强制输出黑色剪影，天空乘以 0，关闭多次散射填充；只保留雾中单次散射光柱与 SDF 体积阴影，直观展示吸收/散射/相函数/阴影 |
| **3 Fog off（关闭雾）** | 不加体积雾、表面不透射衰减、天空正常显示；清晰空气中的聚光灯龙与圆台对照 |

## 截图

| 最终合成（默认相机） | 仅单次体积散射（光柱 + 体积阴影） |
| --- | --- |
| ![dragon fog lit](../../docs/dragon_fog_lit.png) | ![dragon fog scatter](../../docs/dragon_fog_scatter.png) |

| 关闭雾（清晰空气对照） | 反向环绕视角 |
| --- | --- |
| ![dragon fog nofog](../../docs/dragon_fog_nofog.png) | ![dragon fog rear](../../docs/dragon_fog_rear.png) |

| 近景：青铜浮雕与材质细节 | 前向散射视角（g=+0.45，反向环绕） |
| --- | --- |
| ![dragon fog close](../../docs/dragon_fog_close.png) | ![dragon fog forward](../../docs/dragon_fog_forward.png) |

| 材质：鎏金青铜 / 象牙瓷 / 青玉 |
| --- |
| ![dragon fog materials](../../docs/dragon_fog_materials.jpg) |

| 四状态对比：Final / Scatter only / Fog off / Forward-scatter rear |
| --- |
| ![dragon fog compare](../../docs/dragon_fog_compare.jpg) |

- `docs/dragon_fog_lit.png`：默认相机（Yaw 0.45、Pitch 0.15、距离 5.0 m、FOV 40°），鎏金青铜、雾密度 ×1.00、聚光灯 170 cd。
- `docs/dragon_fog_scatter.png`：同相机「仅单次体积散射」——黑色龙剪影、可见光柱与 SDF 软体积阴影。
- `docs/dragon_fog_nofog.png`：同相机「关闭雾」对照——清晰空气中无体积光柱与雾衰减。
- `docs/dragon_fog_rear.png`：反向环绕（Yaw 3.25、Pitch 0.18、距离 5.2 m）展示 360° 可旋转空间与光柱。
- `docs/dragon_fog_close.png`：近景（Yaw 0.35、Pitch 0.10、距离 3.6 m）展示 xyzrgb 龙鳞片/须角/爪部浮雕、棋盘格地面与圆台黄铜嵌环。
- `docs/dragon_fog_porcelain.png` / `docs/dragon_fog_jade.png`：象牙瓷与青玉材质。
- `docs/dragon_fog_forward.png`：反向逆光视角（Yaw 4.30、Pitch 0.16、距离 5.2 m）+ `DRAGONFOG_PHASE_G=0.45`，前向散射增强光柱。
- `docs/dragon_fog_materials.jpg`：三材质对比；`docs/dragon_fog_compare.jpg`：四状态对比；`docs/dragon_fog_sdf.jpg`：SDF 三向切片。

## 性能与验证

- Release、1280×800、NVIDIA GTX 1650、关闭 VSync、120 帧实测（主光线 48 步 + 2 层噪声 + 双叶 HG + 16 步 SDF 软阴影 + 4× MSAA）：
  - Final（鎏金青铜，默认相机）：约 **66 FPS**
  - Scatter only：约 **80 FPS**
  - Fog off：约 **217 FPS**
  - Final ×1.65 浓雾：约 **67 FPS**

  （首次运行编译 `scene.frag` 约 55 秒；缓存 shader_cache 后启动约 3.2 秒；雾噪声只在聚光灯锥体内计算，锥体外使用解析高度密度，SDF 阴影带膨胀盒剔除；龙体 249,882 三角形栅格化 + 4× MSAA 开销很小。）
- Debug validation（Khronos validation layer 启用，640×400，2 帧）覆盖 6 组状态：Lit / Scatter / Fog off / 反向环绕 + 象牙瓷 / 青玉 + 浓雾 + 侧视角 / 前向相位 g=+0.45：**0 条 VUID / Validation Error**，全部正常退出。
- 画面验证：鼠标拖拽 360° 环绕、滚轮缩放、自动旋转、方向键移动聚光灯、`M` 材质、`G` 密度、`P` 相位、`[`/`]` 曝光、三种视图；`--screenshot` 实际回读画面与 `docs/dragon_fog_*.png` 一致；`dist/VulkanSolarSystem-win64.zip` 解压后 `start-dragon_fog.cmd` / `VulkanFramework.exe --project dragon_fog` 冒烟通过。

## 文件

- `projects/dragon_fog/src/App.cpp`：DRG1 龙模型加载、圆台网格、场景/雾/聚光灯状态、轨道相机与输入、HUD、环境变量与材质标志/推送常量绑定。
- `projects/dragon_fog/CMakeLists.txt`：`fw_add_scene_project(dragon_fog src/App.cpp)`。
- `shaders/dragon_fog_scene.glsl`：3D SDF 采样/阴影、参与介质密度、双叶 HG 相函数、体积光线步进、PBRT 11.1 透射与单次散射积分、龙/圆台/地面材质、三种视图。
- `shaders/scene.frag`：`MATERIAL_PBR_DRAGONFOG_SCENE = 524288`、`MATERIAL_PBR_DRAGONFOG_FOG = 1048576` 常量、include 与分支。
- `engine/include/framework/AppApi.h`：新增两个材质标志与字段说明；`FW_APP_ABI_VERSION` 保持 7。
- `engine/src/Renderer.cpp`：`FrameOutput::volumeAuxTextureId` 不论云是否启用都绑定到 scene-set binding 1（供本项目的 SDF 体积使用；`rdr2_clouds` 行为不变）。
- `assets/xyzrgb_dragon/xyzrgb_dragon.model`：由用户提供的 Stanford `xyzrgb_dragon.obj` 转换的 DRG1 模型（124,943 顶点 / 249,882 三角形，Y-up、长 2.20 m、平滑法线）。
- `assets/xyzrgb_dragon/ATTRIBUTION.md`：该扫描模型的来源、许可与修改说明。
- `assets/dragon_fog/dragon_sdf.v3d`：128×68×96 R8 V3D1 有符号距离场（由 Y-up `xyzrgb_dragon.model` 生成）。
- `assets/dragon_fog/gallery_sky.png`：1024×512 sRGB equirect 画廊背景。
- `assets/dragon_fog/ATTRIBUTION.md`：SDF/天空派生资源署名与许可说明。
- `tools/import_xyzrgb_dragon.py`：OBJ → DRG1 转换脚本（顶点压缩、坐标旋转/缩放/居中、平滑法线）。
- `tools/build_dragon_sdf.py`：SDF 生成脚本（numpy + scipy + Pillow），支持 `--src/--dst/--preview`。
- `tools/build_dragon_fog_sky.py`：画廊 equirect 背景生成脚本。

## 资源与许可

- **Stanford Dragon（`xyzrgb_dragon.obj`）**：来自用户提供的经典 Stanford 龙扫描；原始模型由 Stanford 3D Scanning Repository（Stanford University Computer Graphics Laboratory）发布，引用 Brian Curless & Marc Levoy, *A Volumetric Method for Building Complex Models from Range Images*, SIGGRAPH 1996；使用条款见 <http://graphics.stanford.edu/data/3Dscanrep/>。本项目使用 `tools/import_xyzrgb_dragon.py` 将其离线转换为 `assets/xyzrgb_dragon/xyzrgb_dragon.model`（DRG1，移除未引用顶点、转为 Y-up、缩放/居中、生成平滑法线），详见 `assets/xyzrgb_dragon/ATTRIBUTION.md`。
- **`dragon_sdf.v3d`**：由 `tools/build_dragon_sdf.py` 从上述转换模型离线派生的有符号距离体积，按 CC0-1.0 发布；`gallery_sky.png` 由 `tools/build_dragon_fog_sky.py` 程序化生成（CC0）。
- **着色器、体绘制、SDF 构建、圆台几何与 HUD**：本仓库原创实现（CC0），算法主题参考 *Physically Based Rendering: From Theory to Implementation* 第 11.1 节公开描述，未包含书籍代码或素材；与 Stanford University / PBRT 作者无关联或背书关系。原有的 `stanford_dragon` 项目与 `assets/stanford_dragon/` 未改动。
