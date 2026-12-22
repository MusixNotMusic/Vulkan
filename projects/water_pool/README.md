# Water Pool — BRDF / BTDF / BSSRDF 水体 PBR 渲染

新增 `water_pool` 场景：一个 8×5 m 的石材甲板泳池，水体在同一着色模型中同时展示 PBR 的三种传输分支：

- **BRDF**：菲涅尔加权 Cook-Torrance GGX 水面反射（太阳高光 + 户外天空环境反射）+ 动画波面法线
- **BTDF**：Snell 折射进入水体、解析追踪泳池马赛克瓷砖池底/池壁、太阳焦散、波长相关 Beer-Lambert 水体吸收、水下直接光/环境光
- **BSSRDF**：水体参与介质的多重散射体积内散射近似（路径/深度相关的青绿色体积辉光，使深处/厚处出现柔和散射与透亮感）

## 启动与操作

```powershell
# 热重载开发
.\dev.cmd -Project water_pool

# 直接运行
.\build\debug\bin\VulkanFramework.exe --project water_pool

# 冒烟截图
.\build\debug\bin\VulkanFramework.exe --project water_pool --frames 10 --no-vsync --screenshot pool.tga
```

| 按键 | 功能 |
| --- | --- |
| `1` | BRDF only：不透明反射水面（GGX 高光 + 天空环境反射，不折射） |
| `2` | BTDF only：只显示折射透射、池底焦散与吸收（无表面反射/BSSRDF） |
| `3` | BRDF + BTDF：菲涅尔反射 + 折射透射，不含体积散射 |
| `S` | BRDF + BTDF + BSSRDF（完整水体，默认） |
| `T` | 光照预设：晴日午后 / 金色黄昏 / 湛蓝晴空 |
| 方向键 | 调整太阳仰角 / 方位角 |
| `[` `]` | 曝光 |
| `Space` | 暂停/继续水面波浪与焦散动画 |
| `U` | 进入 / 离开自由视角（可在水下与水面/岸上之间自由穿越进出） |
| 自由视角 `WASD` / `Q` `E` / `Shift` | `W`/`S` 沿视线方向前后移动（抬头 + W 可直接游出水面）、`A`/`D` 水平平移、`Q`/`E` 世界升降、`Shift` 加速；鼠标拖拽自由环视，滚轮沿视线推拉 |
| 鼠标拖拽 / 滚轮 | 岸上环绕模式：环绕 / 缩放 |
| `O` / `R` | 自动环绕 / 重置 |

调试环境变量：`WP_MODE`（0=BRDF，1=BTDF，2=BRDF+BTDF，3=BSSRDF 完整，默认 3）、`WP_LIGHT`（0..2）、`WP_YAW`、`WP_PITCH`、`WP_DIST`、`WP_EXPO`、`WP_TIME`、`WP_PAUSE`、`WP_FREECAM` / `WP_UNDERWATER`（1=启动即自由视角）、`WP_UYAW`、`WP_UPITCH`、`WP_UPOSX`、`WP_UPOSY`、`WP_UPOSZ`。

## 场景几何与资源

- **泳池布局**（`projects/water_pool/src/App.cpp` 与 `shaders/scene.frag` 常量一致）：
  - 泳池开口 8×5 m（`x ∈ [-4,4]`, `z ∈ [-2.5,2.5]`），水面 `y = -0.10 m`，池底 `y = -1.50 m`（水深 1.4 m）
  - 甲板 `y = 0`，开口略小于水面（3.94×2.44 m 半尺寸），由甲板边缘自然悬挑遮住水面接缝
  - 平铺凸起石材压顶环 `y = 0.024 m`（无外露竖直侧面，避免黑边/缝隙）
  - 水面为一个水平 quad，使用 `MATERIAL_PBR | MATERIAL_PBR_WATER_POOL`；池底/池壁/瓷砖/焦散由着色器解析计算，无需真实水下网格
- **程序化 CC0 资源**（`tools/generate_water_pool_assets.py`，见 `assets/water_pool/ATTRIBUTION.md`）：
  - `deck_base.png`：512² RGBA 暖米色石材甲板 2×2 大瓷砖（sRGB 反照率 + A 通道粗糙度，带填缝线与纹理噪声）
  - `deck_aux.png`：8² RGBA 平面切线空间法线 + metallic=0
  - `pool_sky.png`：1024×512 equirect 户外蓝天渐变（纯渐变，`sky.frag` 实时叠加实际太阳方向辉光）
- 池底马赛克（蓝/青/白/浅灰随机拼花与填缝）、波面法线、焦散全部在 `scene.frag` 中程序化生成。
- **水下视角几何**：`App.cpp` 额外构建池底 `y=-1.50` 与四面池壁 `x=±4` / `z=±2.5`（顶到水面 `y=-0.10`）的水下瓷砖网格，使用 `MATERIAL_PBR | MATERIAL_PBR_POOL_TILES`；从岸上看被不透明水面遮挡，进入水下后直接可见，保证水平/俯视/仰视任何方向都不会看到空洞。

## 着色器实现

新增材质标志 `MATERIAL_PBR_WATER_POOL = 1u << 10`（复用 `MeshDraw` 现有字段，ABI 仍为 v7）：

| 字段 | 水体语义 |
| --- | --- |
| `baseColor.rgb` | 水体吸收/散射颜色（波长相关 Beer-Lambert 吸收） |
| `baseColor.a` | BTDF 折射权重（0/1） |
| `specular` | BRDF 反射权重（0/1） |
| `transmission` | BSSRDF 体积散射权重（0/1） |
| `roughness` | 水面 GGX 高光粗糙度（默认 0.065） |
| `ior` | 水折射率（1.333 → 菲涅尔 F0 ≈ 0.02） |
| `attenuationDistance` | 水体可见吸收深度（默认 1.80 m） |

`shaders/scene.frag` 中新增 `shadePoolWater()` 及辅助函数：

1. **波面法线**：5 组不同频率/方向/相位的解析正弦波叠加，由 `scene.time` 驱动动画；波峰斜率同时扰动反射、折射与焦散。
2. **BRDF 反射**：
   - 反射方向 `R = reflect(-V, N)` 采样 `poolSkyEnvironment()`（与 `pool_sky.png` 对应的蓝天/地平线/暖色光晕 + 太阳圆盘/光晕，乘 `skyTint`）
   - 菲涅尔 `fresnelSchlick(n·v, f0)` 分配反射能量，直接太阳高光使用 GGX `D` + Smith `G` + Schlick `F`
   - BRDF-only 模式使用不透明反射展示形式（增强环境反射权重 + 深水色底），便于单独观察反射与波纹
3. **BTDF 折射**：
   - `refract(-V, N, 1/IOR)` 得到水下折射方向，全反射回退反射方向并保证方向向下
   - `tracePoolInterior()` 解析求交池底平面 `y=-1.5` 与四面池壁 `x=±4` / `z=±2.5`，得到命中点、法线与路径长度
   - `poolTileAlbedo()` 按面朝向投影 UV 并生成 0.25 m 马赛克拼花瓷砖（5 种蓝/青/白/灰绿色 + 填缝线 + 每块亮度扰动）
   - `sigma = -log(waterColor) / attenuationDistance`；视线透射率 `viewT = exp(-sigma * pathLength)`
   - 水下直接光：太阳光穿水路径 `sunPath ≈ 水深 / sunDir.y`，`sunT = exp(-sigma * sunPath * 0.70)`；`poolCaustics()` 生成动态焦散光网叠加到 `tileNDotL`，再加环境光 `ambientUnderwater`
4. **BSSRDF 体积散射**：
   - 沿水中路径估计散射不透明度 `pathFactor = 1 - exp(-sigmaAvg * path * 0.9)`
   - 各向同性/前向散射相位 `scatterPhase` 与环境/太阳散射光 `scatterLight`
   - `inScatter = scatterTint * scatterLight * pathFactor * 0.075` 以 `(1 - Fresnel)` 加入透射项；产生随深度/视角变化的青绿色体积散射、深处瓷砖对比度变柔和的次表面透亮效果
5. **能量合成**：
   - 全模式：`reflection * brdfWeight + (1 - F) * (transmittedTile * btdfWeight + inScatter * bssrdfWeight)`
   - 单独模式按权重关闭对应分支，便于对照 BRDF / BTDF / BSSRDF 的视觉贡献
6. **自由相机：可穿越水面进出，水下看外部世界（`U` 键）**：
   - 自由相机 `y` 范围覆盖池底上方 `-1.34 m` 到水面上方 `3.6 m`；低于甲板高度（`y < 0.10`）时限制在泳池内部防穿墙/穿池底，高于甲板后可在泳池周围更大范围（`x±9.5, z±7.5`）飞行观察；抬升穿过 `y=-0.10` 水面即可从水下进入水上，下潜可重新入水，不受外力/按键跳变
   - 水面着色自动按相机高度切换：`scene.cameraPosition.y < POOL_WATER_Y` 走水面背面分支，否则走水面正面分支；水下时池壁/池底网格直接可见，水上时被不透明水面遮挡
   - 相机进入水体后，`shadePoolWater()` 根据 `scene.cameraPosition.y < POOL_WATER_Y` 走**水面背面**分支：
     - 使用精确内部菲涅尔 `fresnelDielectricInternal(cosI, ior)`：从水射向空气时 `sinT² = ior²(1 - cos²I) >= 1` 即全反射 `F=1`，否则计算 s/p 偏振平均反射率
     - Snell 窗口：`refract(rd, -N, ior)` 得到逃逸到空气中的方向；未全反射时光线通过 `traceOutsidePool()` 看外部世界——穿过泳池开口射向与 `sky.frag` 一致的 `poolSkyEnvironment()`（同一渐变 + 同一动态太阳辉光，不再有烘焙固定方向的假太阳），命中甲板/压顶底面时显示背光石材，掠射角命中水面与甲板之间的池壁瓷砖带时显示干/湿瓷砖
     - 全反射 / 反射分支：`reflect(rd, N)` 向下折回水体，`tracePoolInterior()` 命中池底/池壁后按水下瓷砖光照 + 水体吸收/焦散着色，再叠加 BSSRDF 路径内散射，形成水下环形反射池景
     - 相机到水面的路径（`camDist`）按 `exp(-sigma * camDist)` 做视线吸收，并叠加该路径的 BSSRDF 体积内散射 `camInScatter`；完整模式同时体现 BRDF 内部反射、BTDF 外部折射窗口、BSSRDF 水体路径散射
     - 各模式权重：BRDF only 显示增强的水下反射池景；BTDF only 只显示外部 Snell 窗口（全反射区为黑）；BRDF+BTDF 不含 BSSRDF 散射；`S` 完整模式含相机路径与反射路径的体积散射
   - 水下瓷砖网格由 `shadePoolInterior()` 着色：复用 `poolTileLighting()`（瓷砖拼花、填缝、太阳穿水衰减、动态焦散、环境光）和 `poolVolumeInScatter()`（相机到瓷砖路径的体积散射，按 BSSRDF 权重加入），并乘以 `exp(-sigma * camDist)` 水体视线吸收。**池壁网格已向上延伸到甲板平面 `y=0`**，补上水面 `y=-0.10` 到甲板之间 10 cm 的池壁瓷砖带；该水线以上部分在 `shadePoolInterior()` 中改用 `poolDryTileLighting()`（干/湿瓷砖：普通太阳/环境光 + 水线附近湿润变暗与光泽）着色，不再出现可透视到甲板背面/天空的缺口。
   - **水面进出过渡修复（空气 ↔ 水体）**：
     - 自由相机靠近水面时**自适应近裁剪面**：`near = clamp(0.30 * |eye.y - waterY|, 0.002, 0.05)`，相机贴近水面时水面仍完整可见，不再被近平面裁掉造成天空/池底破洞。
     - **水线保护带**：`keepEyeOffWaterline()` 让自由相机跨越水面时一步越过 `±0.005 m` 薄带（不会停留在带内），配合自适应近裁剪面从数学上避免水面被近平面裁切。
     - 池壁马赛克哈希改用 `round(normal)` 的轴向面法线，避免归一化插值法线的微小抖动让 `hash13` 在调色板阈值附近逐行翻转，消除亮色瓷砖内的水平扫描条纹。
     - `sky.frag` 使用解析方向导数 + `textureGrad()` 采样 equirect 天空，消除经度接缝处由 `dFdx/dFdy` 跳变导致的细缝线；`pool_sky.png` 仅保留纯渐变，太阳辉光全部由实际太阳方向实时计算，Snell 窗口外景与水上真实天空颜色一致。
   - 自由视角控制：鼠标拖拽调整 yaw/pitch；`W`/`S` 沿视线方向（含俯仰）前后移动，`A`/`D` 水平平移，`Q`/`E` 世界升降（`Shift` 加速），滚轮沿视线推拉；`clampFreeCameraPos()` 在甲板高度以下将相机限制在泳池内部、以上放宽到泳池周边观察区，因此可自由游出水面、再潜回水中，且不会穿墙或穿过池外甲板。

## 视觉验证

| 默认完整模式（BRDF + BTDF + BSSRDF） | BRDF only | BRDF + BTDF |
| --- | --- | --- |
| ![water pool](../../docs/water_pool.png) | ![water pool BRDF](../../docs/water_pool_brdf.png) | ![water pool combined](../../docs/water_pool_combined.png) |

| 金色黄昏完整模式 | 水下视角 | 贴近水面（水上 5 mm） | 贴近水面（水下 5 mm） |
| --- | --- | --- | --- |
| ![water pool golden](../../docs/water_pool_golden.png) | ![water pool underwater](../../docs/water_pool_underwater.png) | ![water pool surface above](../../docs/water_pool_surface_above.png) | ![water pool surface under](../../docs/water_pool_surface_under.png) |

已生成并检查对比图：

- `docs/water_pool.png`：默认完整模式（BRDF + BTDF + BSSRDF），晴日午后，水面有太阳高光波纹、池底马赛克与焦散、青绿色体积散射
- `docs/water_pool_brdf.png`：BRDF only，不透明反射水面与波浪高光
- `docs/water_pool_combined.png`：BRDF + BTDF，菲涅尔反射 + 清晰折射池底（对比关闭 BSSRDF 的差异）
- `docs/water_pool_golden.png`：金色黄昏全模式，暖色阳光与水面反射
- `docs/water_pool_underwater.png`：水下相机视角（`WP_FREECAM=1`），仰视可见 Snell 窗口外蓝天/太阳光晕与全反射的瓷砖池壁/池底，BSSRDF 体积散射柔化远处瓷砖
- `docs/water_pool_surface_above.png`：自由相机贴近水面（水面上方 5 mm），可见延伸到甲板的池壁瓷砖带（干/湿渐变）与水面折射，不再出现池壁缺口或近平面破洞
- `docs/water_pool_surface_under.png`：自由相机贴近水面（水面下方 5 mm），可见完整 Snell 窗口、菲涅尔内反射与外景天空（与水上真实天空一致）
- 另外验证了自由相机在水面附近不同方向（水平/仰视/俯视）与池外上方（`WP_UPOSX=5.5, WP_UPOSY=1.2, WP_UPOSZ=4.5`）的视角：水面上下自动切换、无近平面裁切破洞、无池壁缝隙、无瓷砖条纹与天空接缝线

在 Validation Layer 开启下，BRDF / BTDF / 组合 / 完整 + 金色黄昏模式、水下/水面自由相机视角均运行成功（exit 0，无 ERR/VUID）。

## 资源许可

`assets/water_pool/` 下全部纹理为本项目脚本程序化生成，采用 CC0-1.0；无第三方模型、贴图或游戏素材。泳池马赛克、波面、焦散、反射/折射/散射着色器均为本仓库原创实现。

## 相关文件

- 场景源码：`projects/water_pool/src/App.cpp`
- 着色器：`shaders/scene.frag`（`MATERIAL_PBR_WATER_POOL` / `MATERIAL_PBR_POOL_TILES`）与 `shaders/sky.frag`
- 资源与脚本：`assets/water_pool/`、`tools/generate_water_pool_assets.py`
- 框架与完整 App API 文档：[`docs/framework.md`](../../docs/framework.md)
