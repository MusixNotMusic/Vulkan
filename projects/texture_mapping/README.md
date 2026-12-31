# PBRT 第 10 章 纹理坐标生成 · 四种映射场景（`texture_mapping`）

`texture_mapping` 项目把 PBRT Chapter 10 的四种纹理坐标生成方式做成 **四个互相独立的场景**：每个场景都有不同的物体、不同的材质、不同的纹理内容和不同的 UV 映射方式，不再共用同一张棋盘校准图。按 `1`–`4` 切换：

| 场景 | 映射 | 物体与材质 | 纹理与映射特征 |
| --- | --- | --- | --- |
| 1 | **UVMapping** | 艺术装饰瓷砖立方体（Yaw 32°） | 6 块各不相同的瓷砖组成 3×2 面图集，六个面各自显式映射到一块 0..1 瓷砖 |
| 2 | **PlanarMapping** | 青花瓷瓶（解析 SDF 瓶形 + 釉面瓷） | 青花团花图案沿 `-Z` 投影到 `XY` 平面；正面 1:1，瓶身两侧与轮廓被拉伸 |
| 3 | **SphericalMapping** | 抛光胡桃木球（真实木纹颜色 + 清漆高光） | 2048×1024 程序化胡桃木纹按 `θ / φ` 球面包裹；赤道 2:1 拉伸、两极汇聚 |
| 4 | **CylindricalMapping** | 复杂八角摩卡壶（拉丝不锈钢 + 黑色手柄/旋钮 + 黄铜安全阀） | 八角壶身/壶盖使用柱面映射包裹拉丝钢纹理；含手柄、壶嘴、壶盖、旋钮与安全阀 |

所有几何、纹理与光照均由 `shaders/texmapping_scene.glsl` 与 `projects/texture_mapping/src/App.cpp` 解析式生成，不使用任何外部模型或贴图。

## 快速开始

```powershell
# 热重载开发
.\dev.cmd -Project texture_mapping

# 直接运行
.\build\debug\bin\VulkanFramework.exe --project texture_mapping

# 指定场景截图（TEXMAPPING_MODE = uv | planar | spherical | cylindrical）
$env:TEXMAPPING_MODE='cylindrical'
.\build\release\bin\VulkanFramework.exe --project texture_mapping --frames 2 --vsync off --width 1280 --height 800 --screenshot tm_moka.tga
Remove-Item Env:TEXMAPPING_MODE

# Debug validation（四种场景均可单独覆盖）
.\build\debug\bin\VulkanFramework.exe --project texture_mapping --frames 2 --vsync off --width 640 --height 400
```

| 按键 | 功能 |
| --- | --- |
| `1` | Scene 1 · UVMapping（艺术瓷砖立方体，默认） |
| `2` | Scene 2 · PlanarMapping（青花瓷瓶） |
| `3` | Scene 3 · SphericalMapping（胡桃木球） |
| `4` | Scene 4 · CylindricalMapping（拉丝不锈钢摩卡壶） |
| `Tab` | 在四个场景间循环 |
| `R` | 重置为 UVMapping |

环境变量：`TEXMAPPING_MODE=uv|planar|spherical|cylindrical`（或 `0|1|2|3`）。

## 公共场景与 2048×2048 材质图集

- **摄影棚**：深蓝渐变背景 + 柔和背光；1 m 棋盘砖地面与细网格线；圆台（半径 `0.92 m`、高 `0.16 m`、金色包边 + 接触 AO）。统一相机 `(0, 1.46, 3.72)` 看向 `(0, 0.83, 0)`，垂直 FOV 38°，四个场景构图一致。
- **单张 2048×2048 动态 RGBA8 图集**（`EngineApi::createDynamicTexture2D` 上传，GPU 生成 12 级 mip，repeat 采样，图集缝隙填充深海军蓝避免 mip 渗色）：

| 图集区域 | 像素尺寸 | 内容 |
| --- | --- | --- |
| 上半部 | 2048×1024 | **胡桃木纹**（2:1 等距柱状比例，球面经/纬方向角分辨率一致） |
| 左下 | 1024×1024 | **青花瓷图案**（白瓷底 + 钴蓝莲瓣团花 + 边饰圆点） |
| 右下上部 | 1024×336 | **拉丝不锈钢**（横向拉丝 + 纵向色带 + 磨损/细划痕） |
| 右下下部 | 1024×688 | **3×2 瓷砖面图集**：6 块 320×320 艺术装饰瓷砖（太阳放射、青色菱格、金色人字纹、同心靶环、斜条纹、马赛克） |

- **CPU 程序化生成**：`buildAtlasTexture()` 用多线程并行绘制木纹、金属、青花瓷与 6 块瓷砖（瓷砖与花瓣边缘带解析抗锯齿 / 2×2 超采样），初始化进度在日志中输出 `2048x2048 atlas texture ... (12 mips)`。
- **采样坐标**：所有面板在 shader 中留有 4 px 内缩矩形（`TM_RECT_WOOD / TM_RECT_METAL / TM_RECT_PORCELAIN / tmTileRect()`），`textureGrad` 的梯度按面板尺寸缩放，避免跨面板渗色。纹理 V 方向遵循 Vulkan `row 0 = v = 0`，各映射显式翻转竖直方向以保持图案正立。

## 四个场景的坐标映射与材质

### 1. UVMapping · 艺术装饰瓷砖立方体

- 物体：中心 `(0, 0.73, 0)`、半边长 `0.57`、绕 Y 轴旋转 `0.56 rad ≈ 32.1°` 的立方体，slab 解析求交，最近面确定法线并旋转回世界空间。
- 六个面各自使用显式 `0..1` UV，并通过 `tmCubeTile(face)` 选到图集中不同的小瓷砖（3×2 图集，每块 312×312 采样区）：
  - `+Z` 正面 → Tile 0 珊瑚色太阳放射；`-X` 左面 → Tile 5 彩色马赛克；`+Y` 顶面 → Tile 2 人字纹；
  - 其余背面/右面/底面分别使用 Tile 3 靶环、Tile 1 青色菱格、Tile 4 斜条纹。
- 面内 UV 公式（`h = 0.57`，`lp` 为立方体局部坐标）：

```text
+Z: u = 0.5 + x/(2h),  v = 0.5 - y/(2h)
-Z: u = 0.5 - x/(2h),  v = 0.5 - y/(2h)
+X: u = 0.5 - z/(2h),  v = 0.5 - y/(2h)
-X: u = 0.5 + z/(2h),  v = 0.5 - y/(2h)
+Y: u = 0.5 + x/(2h),  v = 0.5 + z/(2h)
-Y: u = 0.5 + x/(2h),  v = 0.5 - z/(2h)
```

- 效果：每个面完整显示一块不同图案的瓷砖（带深蓝/金色包边），随立方体一起旋转，无投影畸变，与另外三个场景明显不同。

### 2. PlanarMapping · 青花瓷瓶

- 物体：由解析 SDF 构造的经典瓷瓶（底部稍内收的圈足、饱满瓶腹、收肩、瓶颈、外撇瓶口，并用平滑布尔和减去瓶口内腔），随后以瓶底 `y = 0.16` 为基准整体放大 `1.15×`；使用包围球 + 96 步球面追踪求交，四面体差分求法线。
- 将命中点沿 `-Z` 投影到 `XY` 平面（`S = 0.65`，`CY = 0.815`）：

```text
u = 0.5 + x / (2S) = 0.5 + x / 1.30
v = 0.5 - (y - CY) / (2S) = 0.5 - (y - 0.815) / 1.30
```

- 左下 **青花瓷面板** 设计为以 `(0.5, 0.5)` 为中心的团花：中心花蕊、三层 8 瓣莲瓣（浅蓝/钴蓝渐变 + 白色叶脉与描边）、外圈莲瓣、连珠纹、双弦纹与四角蓝色圆点；图案缩放到面板中心 86%，使外圈恰好贴合瓶身最大轮廓。
- 效果：正面中心的花团保持圆形、蓝白层次清晰；越靠近瓶身两侧和轮廓，`z` 被忽略后图案在水平方向被拉伸（外圈弦纹与角部圆点沿轮廓拉长），直观体现平面投影的局限；同时展示釉面瓷的 GGX 高光与柔和环境反射，瓶口内腔压暗。

### 3. SphericalMapping · 真实木色胡桃木球

- 物体：中心 `(0, 0.84, 0)`、半径 `0.68` 的解析球体，放在圆台上。
- 球面坐标（`q = normalize(p - center)`）：

```text
θ = acos(clamp(q.y, -1, 1))
φ = atan(q.x, q.z)
u = fract(φ / 2π + 0.5)      // u = 0.5 朝向 +Z（相机），接缝在背面 -Z
v = θ / π                    // 北极 v = 0，南极 v = 1
```

- **胡桃木面板（2048×1024）** 全部由确定性的 value noise / fBm 生成：
  - 低频域扭曲 + 生长轮带 `band = 6.8·v + 0.35·u + 1.05·w1 + 0.20·w2`，窄深色晚材线 `pow(1 - wave, 3)` 与宽浅色早材区域；
  - 两处木节：围绕节疤的平滑纹理弯曲与同心环核心；
  - 沿纹理方向的细纤维条纹（`fbm` 高频拉长）、稀疏深色导管孔、明亮纤维的淡金色光泽；
  - 真实木色调色板：从深胡桃木 `(0.020, 0.007, 0.0028)`、红棕 `(0.148, 0.058, 0.022)` 到暖金棕 `(0.400, 0.205, 0.090)` 的 6 段线性色带。
- 材质使用 GGX PBR（中等粗糙度 `0.46`、弱清漆环境反射 `0.22`、`F0 = 0.035`），保留柔和清漆高光而不遮盖木纹。
- 效果：球体正面呈现连续胡桃木纹与木节，颜色为真实木色；赤道附近 360° 经度对应 `u`、180° 纬度对应 `v`，因此球面纹理在赤道呈 2:1 水平拉伸，两极经线汇聚、纹理收缩；接缝位于背面不可见。

### 4. CylindricalMapping · 复杂八角摩卡壶

- 物体：参考经典意大利八角摩卡壶造型，完全由解析凸多面体 / OBB / 圆柱构造（`tmIntersectMoka()`），先通过包围球快速剔除背景像素：
  - **八角锥台**（`tmIntersectOctFrustum`，8 个 45° 侧面 + 上下盖凸多面体求交）：下壶体、深色腰部隔圈、上壶体、壶口环、倾斜壶盖、黑色旋钮底座与旋钮；
  - **黑色棱角手柄**：3 个绕 Z 轴旋转的 OBB（上连接臂、外侧握把、下连接臂，`tmObbTest`）；
  - **壶嘴**：上壶口右侧的三角棱柱（5 个半空间裁剪，`tmClipPlane / tmConvexHit`）；
  - **黄铜安全阀**：下壶正面偏左的 Z 向圆柱（`tmIntersectCylinderZ`），端面按半径做中心亮金/外圈暗铜渐变。
- **柱面映射**（只对不锈钢拉丝纹理材质采样）：

```text
u = fract(atan(p.x, p.z) / 2π + 0.5)
v = clamp((1.31 - p.y) / (1.31 - 0.15), 0, 1)
```

  壶身与壶盖共享同一柱面坐标系：`u` 沿竖直中轴环绕 360°，正面 `+Z` 处 `u = 0.5`，接缝在背面；`v` 按整壶高度归一化。拉丝钢面板以 `1024×336` 映射到整壶高度，八角每个刻面显示相邻的一段连续纹理，拉丝纹路随刻面折转并在正前方清晰可见。
- **PBR 材质**：
  - 壶身/壶盖/壶嘴：金属度 1，`F0` 取拉丝钢贴图颜色，粗糙度按贴图亮度在 `0.16–0.32` 间变化；解析摄影棚环境反射（中性灰蓝底色 + 大面光 + 高光柔光箱）让各刻面呈现不同的银灰明暗与拉丝条纹；
  - 手柄/旋钮：黑色塑料（极低反照率 + 低反射强度 + 锐利高光）；腰部隔圈：深色金属；安全阀：黄铜金属。
- 效果：壶身呈银灰拉丝不锈钢质感，八角刻面有清晰明暗面，黑色手柄、黑色旋钮、右侧壶嘴、深色腰圈与金色安全阀均清晰可辨，是一个与另外三场景完全不同的复杂柱面映射物体。

## 纹理足迹过滤与渲染

- **PBRT 表面微分**：主射线命中物体后，用 `inverseViewProj` 构造屏幕右/下相邻像素射线，与命中点的局部切平面求交得到 `dp`（`tmNeighborPoint`，长度上限 0.35 m），再把 `hit.p + dp` 代入对应映射函数求 UV 差 `duvdx / duvdy`，调用 `textureGrad(uTexture, atlasUv, atlasDiffDx, atlasDiffDy)`。这样球面轮廓、瓶身侧面、摩卡壶刻面等压缩足迹处能自动选到合适 mip，无固定 LOD 0 锯齿；平面/曲面都统一使用该机制。
- **2×2 旋转网格超采样**：由于几何全部在片元着色器内解析光线追踪（全屏 quad），每个屏幕像素取 4 个子采样偏移 `(-0.375,-0.125)/(0.125,-0.375)/(0.375,0.125)/(-0.125,0.375)` 后在线性 HDR 空间平均，保证物体轮廓与刻面边缘干净（随后由 `scene.frag` 统一做 ACES tone mapping）。
- **PBR 光照**：`tmShadePbr` 使用 GGX 法线分布 + Schlick-GGX 几何项 + Fresnel-Schlick，主光方向 `normalize(-0.42, 0.84, 0.50)`，配合半球环境光、冷色补光与解析摄影棚环境反射；地面/圆台仍使用确定性着色与圆台 AO。
- **材质映射**（ABI v7，不改结构体布局）：`quad.materialFlags = MATERIAL_PBR | MATERIAL_PBR_TEXMAPPING_SCENE`，`quad.textureId` = 2048×2048 动态图集，`quad.specular` = 场景索引 `0..3`。

## 文件

- `projects/texture_mapping/src/App.cpp`：2048×2048 图集程序化生成（胡桃木 / 拉丝钢 / 青花瓷 / 6 块瓷砖）、HUD 文本、输入与相机/全屏 quad。
- `projects/texture_mapping/CMakeLists.txt`：`fw_add_scene_project(texture_mapping src/App.cpp)`。
- `shaders/texmapping_scene.glsl`：四个场景的解析求交（立方体 / 瓷瓶 SDF / 球 / 摩卡壶多图元）、UV 映射、足迹微分 `textureGrad`、PBR 与摄影棚环境、2×2 超采样。
- `shaders/scene.frag`：`MATERIAL_PBR_TEXMAPPING_SCENE = 65536` 与 `#include "texmapping_scene.glsl"` 分支。
- `engine/include/framework/AppApi.h`：`MATERIAL_PBR_TEXMAPPING_SCENE = 1u << 16`。
- `projects/projects.manifest`：注册 `texture_mapping|Texture Mapping (PBRT Ch.10)`。

## 截图

| Scene 1 · UVMapping（艺术瓷砖立方体） | Scene 2 · PlanarMapping（青花瓷瓶） |
| --- | --- |
| ![texture mapping uv](../../docs/texture_mapping_uv.png) | ![texture mapping planar](../../docs/texture_mapping_planar.png) |

| Scene 3 · SphericalMapping（胡桃木球） | Scene 4 · CylindricalMapping（拉丝钢摩卡壶） |
| --- | --- |
| ![texture mapping spherical](../../docs/texture_mapping_spherical.png) | ![texture mapping cylindrical](../../docs/texture_mapping_cylindrical.png) |

| 四场景总览（左上 UV → 右上 Planar → 左下 Spherical → 右下 Cylindrical） |
| --- |
| ![texture mapping compare](../../docs/texture_mapping_compare.jpg) |

- `docs/texture_mapping_uv.png`：六面各显示不同艺术瓷砖的立方体，显式 UV 无畸变。
- `docs/texture_mapping_planar.png`：青花瓷瓶 + 平面投影团花，正面清晰、两侧拉伸。
- `docs/texture_mapping_spherical.png`：真实木色胡桃木球，木纹与木节连续，赤道拉伸/两极汇聚。
- `docs/texture_mapping_cylindrical.png`：拉丝不锈钢八角摩卡壶，黑色手柄/旋钮、壶嘴与黄铜安全阀。
- `docs/texture_mapping_compare.jpg`：2×2 并排总览。

## 性能与验证

- Release、1280×800、NVIDIA GTX 1650、关闭 VSync，120 帧实测：
  - UVMapping（艺术瓷砖立方体）：约 **498 FPS**
  - PlanarMapping（青花瓷瓶 SDF 光线步进）：约 **237 FPS**
  - SphericalMapping（胡桃木球）：约 **478 FPS**
  - CylindricalMapping（摩卡壶多图元 + 拉丝钢）：约 **202 FPS**

  （全部包含 2×2 旋转网格超采样；图集仅初始化时生成一次，约 1 秒；首次启动含 shader/pipeline 驱动编译，之后缓存启动约 3.5–4 秒。）
- Debug validation（640×400，2 帧）覆盖 UV / Planar / Spherical / Cylindrical 四个场景：**0 条 VUID / Validation Error**，全部正常退出。
- 画面验证：四个场景的物体、材质与纹理内容互不相同；UV 立方体六个面各用不同瓷砖；青花瓷瓶平面投影固定、瓶口内腔压暗；胡桃木球呈现真实木色与连续木纹（无人工棋盘格）；摩卡壶刻面、手柄、旋钮、壶嘴与黄铜阀均清晰且拉丝钢纹理环绕可见；`--screenshot` 实际回读截图为 `docs/texture_mapping_*.png`。
