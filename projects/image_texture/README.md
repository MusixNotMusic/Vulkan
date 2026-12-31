# PBRT 第 10.4 节 图像纹理（`image_texture`）

`image_texture` 项目实现 **PBRT 4th Edition 第 10.4 节 Image Texture** 的完整运行时演示：把一张 1024×1024 程序化装饰瓷砖图像（动态 RGBA8 纹理 + 引擎生成的 11 级 mip 链）按 PBRT 的 `ImageTextureBase / SpectrumImageTexture / MIPMap` 流程进行采样与过滤，并实时对比四种 MIP Map 过滤器与三种 wrap 模式。

- **Point**：按 PBRT 宽度公式选 mip 级别，最近邻取 1 个 texel（块状、级别切换跳变）。
- **Bilinear**：选级别后做 2×2 texel 三角滤波。
- **Trilinear**：相邻两级 mip 分别双线性滤波后按 level 小数部分混合（平滑但掠射角模糊）。
- **EWA（maxAnisotropy = 8）**：由纹理坐标微分向量构造椭圆高斯足迹，短轴定 LOD、长轴各向异性限制 8×，在椭圆范围内按 `exp(-2r²) - exp(-2)` 加权累加 texel，掠射角与球体边缘明显更清晰。
- **Wrap 模式**：`Repeat`（重复平铺）/ `Clamp`（钳制边缘）/ `Black`（越界返回 0，符合 PBRT 4 `WrapMode::{Repeat, Clamp, Black}`）。
- **Scale / Invert**：先乘 `scale`，`ClampZero`，`invert` 时返回 `max(1 - rgb, 0)`，与 PBRT `ImageTextureBase::Evaluate()` 顺序一致。
- **Bump Mapping 地砖（PBRT 10.5.4）**：纹理 **Alpha 通道** 同步生成与图案对齐的高度场（砖缝凹槽、金色边框、棋盘齿圈、浮雕星瓣/花心、圆顶饰点），地面以 FloatTexture 方式三线性采样高度并用 PBRT 前向差分公式扰动法线；键 `B` 可即时切换 Bump ON/OFF 对比。
- **Footprint Debug**：输出 EWA mip level 热力图（蓝 0 → 青 1.5 → 绿 3 → 黄 4.5 → 红 6+），并按各向异性比（长/短轴，最大 8×）混入白色。

## 快速开始

```powershell
# 热重载开发
.\dev.cmd -Project image_texture

# 直接运行
.\build\debug\bin\VulkanFramework.exe --project image_texture

# 指定视图 / wrap / scale / invert 截图
$env:IMAGETEX_VIEW='ewa'       # grid | point | bilinear | trilinear | ewa | debug
$env:IMAGETEX_WRAP='repeat'    # repeat | clamp | black
$env:IMAGETEX_SCALE='1.0'
$env:IMAGETEX_INVERT='0'
$env:IMAGETEX_BUMP='1'          # 1 = 地砖 Bump ON（默认），0 = OFF
.\build\release\bin\VulkanFramework.exe --project image_texture --frames 2 --vsync off --width 1280 --height 800 --screenshot image_texture.tga
Remove-Item Env:IMAGETEX_VIEW,Env:IMAGETEX_WRAP,Env:IMAGETEX_SCALE,Env:IMAGETEX_INVERT,Env:IMAGETEX_BUMP

# Debug validation（可配合上面的环境变量覆盖四种滤镜 / wrap）
.\build\debug\bin\VulkanFramework.exe --project image_texture --frames 2 --vsync off --width 640 --height 400
```

| 按键 | 功能 |
| --- | --- |
| `1` / `2` / `3` / `4` | 单独查看 Point / Bilinear / Trilinear / EWA 8× |
| `0` | 返回 2×2 同场景对比网格（默认，左上 Point、右上 Bilinear、左下 Trilinear、右下 EWA） |
| `5` | Footprint Debug（EWA mip level + 各向异性热力图） |
| `Tab` | 在 网格 → Point → Bilinear → Trilinear → EWA → Debug 间循环 |
| `W` | 循环 wrap 模式：Repeat → Clamp → Black |
| `I` | 切换 invert（`rgb = max(1 - scale·filter, 0)`） |
| `B` | 开关地砖 Bump Mapping（ON 使用 Alpha 高度场扰动法线 / OFF 平坦地砖） |
| `[` / `]` | 降低 / 提高纹理 scale（0.25–1.75，步长 0.125） |
| `R` | 重置视图=网格、wrap=Repeat、scale=1.0、invert=Off、bump=On |

## 场景与 1024×1024 图像纹理

- **图像纹理**：由 `projects/image_texture/src/App.cpp` 的 `evalImageTile()` 逐像素解析生成（多线程，无外部图片），并上传为可无缝平铺的装饰瓷砖图：
  - 米白瓷底 + 细斜向菱格暗纹、深蓝/金/青绿周期边框；
  - 中心青绿圆盘上的 16 瓣金色星芒（带珊瑚色细脉）、内层 8 瓣珊瑚星、奶白/深蓝/金色中心花心；
  - 半径 0.385–0.425 的 **64 格象牙白/深蓝棋盘环**（高密度细节，掠射角处最容易出现混叠与过度模糊）；
  - 四角四分之一圆徽章与四边中点菱饰，在图像边界处可跨 tile 无缝拼接；
  - 调色板以线性光数值生成（引擎图集未使用 sRGB 格式），由 `scene.frag` 统一做 ACES tone mapping。
  - **Alpha 通道 = 高度数据**：与 RGB 图案同步生成的 8-bit 高度场（0.05–0.95），包含砖缝深槽（0.22）、凸起金边（0.68）、凹槽（0.38）、象牙白/深蓝棋盘齿圈交替凸凹（0.67 / 0.41）、浮雕星芒（两层台阶 +0.11 / +0.09）、花心圆顶（0.77 → 0.49 → 0.89）、凸起圆点与菱饰等；高度边缘使用较宽 `hSoft = 0.008` 平滑过渡形成倒角而非单 texel 尖刺。高度与颜色共用同一 GPU mip 链，远处由三线性滤波自动平滑。可通过 `IMAGETEX_DUMP_HEIGHT=height.tga` 导出高度图预览（见 `docs/image_texture_height.png`）。
- **场景（同一相机，解析光线追踪）**：
  - **透视地面**：无限延伸的 `y = 0` 平面，图像纹理以 `scale = 0.70`（每 1.43 m 重复一次）平铺；从前景到地平线产生极强的各向异性压缩，是 Point / Bilinear / Trilinear / EWA 差异最明显的区域；圆台与画框底部有解析接触 AO/阴影。默认开启 **PBRT 10.5.4 Bump Mapping**：由 Alpha 高度数据扰动地面着色法线，使地砖倒角、砖缝与浮雕纹样在掠射主光下呈现立体明暗、镜面高光与缝隙遮蔽（键 `B` 切换 OFF 可对比平坦地砖）。
  - **图像球**：`(-0.70, 0.74, 0.08)`、半径 `0.58` 的球体置于深色金边圆台（半径 0.72、高 0.16）上，使用球面图像映射 `s = atan(x, z)/2π + 0.5`、`t = 1 - acos(y/r)/π`；球心纹理放大、边缘强压缩，光泽清漆 BRDF 带柔和摄影棚反射。
  - **画框面板**：`(0.68, 0.66, -0.28)`、Yaw `-0.20 rad` 的薄 OBB 画框（外半宽 0.66、内图半宽 0.605、厚 0.07），正面内区用平面 UV 显示完整 1024×1024 图像，深色画框配细金边；放大/缩小组合便于直接辨认图像内容与采样质量。
  - **背景**：深蓝渐变 + 柔和背光；HUD 顶部显示标题/当前状态，底部显示当前滤镜原理与按键。
- **2×2 对比网格**：每个象限渲染同一场景（640×400，独立半分辨率视图）；象限内局部像素步长按 `2 ×` 屏幕导数计算，使 LOD 与半分辨率视图匹配。App 叠加中心分隔线与四个暗色标签条（`1 Point`、`2 Bilinear`、`3 Trilinear`、`4 EWA 8×`）。

## PBRT 10.4 实现细节（`shaders/image_texture_scene.glsl`）

### 1. 纹理映射与微分

- 每个表面给出 `(s, t)`（`t` 朝上）及相邻像素切线平面交点求出的 `∂(s,t)/∂x`、`∂(s,t)/∂y`（与 PBRT `TextureMapping2D::Map` 的 `dsdx/dtdx/dsdy/dtdy` 对应）。
- 与 PBRT `SpectrumImageTexture::Evaluate()` 一致：图像查找前翻转 `t`（`st = (s, 1 - t)`），导数同步翻转为 `dst0 = (dsdx, -dtdx)`、`dst1 = (dsdy, -dtdy)`。
- 采样后 `rgb = scale · Filter(...)`，`ClampZero`，`invert` 时 `rgb = max(1 - rgb, 0)`。
- 纹理为 RGBA8：RGB 为颜色，**A 为高度**；`itFilterImage` 返回 `vec4`，颜色通路取 `.rgb` 并按 PBRT 顺序应用 scale/invert，高度通路取 `.a` 并独立做 FloatTexture 三线性采样。

### 2. MIP Map 过滤（`itFilterImage` / `itBilerp` / `itEwa`）

图像为 1024²，共 `Levels = 11` 级（1024…1），级别 `l` 分辨率 `1024 >> l`。

- **Point / Bilinear / Trilinear**：
  ```text
  width = 2 · max(|dst0.x|, |dst0.y|, |dst1.x|, |dst1.y|)
  level = (Levels - 1) + log2(max(width, 1e-8))        // Levels - 1 = 10
  ```
  - `level >= 10`：直接返回顶层 1×1 平均色 texel；
  - 否则 `iLevel = max(0, floor(level))`：
    - Point：`p = round(st · res(iLevel) - 0.5)`（最近邻）；
    - Bilinear：`Image::BilerpChannel` 的 4 texel 三角滤波；
    - Trilinear：`iLevel == 0` 返回 level 0 双线性；否则对 `iLevel` 与 `iLevel + 1` 双线性后按 `level - iLevel` 线性混合。
- **EWA（maxAnisotropy = 8）**：
  ```text
  if |dst0| < |dst1| swap(dst0, dst1)
  longer = |dst0|, shorter = |dst1|
  if shorter·8 < longer && shorter > 0:  dst1 *= longer / (shorter·8);  shorter = longer / 8
  if shorter == 0: 返回 level 0 双线性
  lod = max(0, 10 + log2(shorter));  ilod = floor(lod)
  返回 lerp(EWA(ilod), EWA(ilod+1), lod - ilod)
  ```
  每级 `EWA(level)` 完全按 PBRT 10.4.3：
  ```text
  st_l = st · res(level) - 0.5;    dst_k_l = dst_k · res(level)
  A = dst0.y² + dst1.y² + 1
  B = -2(dst0.x·dst0.y + dst1.x·dst1.y)
  C = dst0.x² + dst1.x² + 1
  invF = 1 / (A·C - B²/4);   A *= invF; B *= invF; C *= invF
  det = 4A·C - B²
  s0 = ceil(st_l.x - 2·sqrt(det·C)/det),  s1 = floor(st_l.x + 2·sqrt(det·C)/det)
  t0 = ceil(st_l.y - 2·sqrt(A·det)/det),  t1 = floor(st_l.y + 2·sqrt(A·det)/det)
  对包围盒内 texel：r² = A·ss² + B·ss·tt + C·tt²，若 r² < 1：
      w = exp(-2r²) - exp(-2)     // 与 PBRT MIPFilterLUT 的 alpha=2 公式一致
      sum += w · Texel(level, tx, ty);  sumW += w
  返回 sum / sumW
  ```
- **Wrap 处理**（`itTexel`）：
  - Repeat：`coord & (res - 1)`（mip 分辨率均为 2 的幂）；
  - Clamp：钳制到 `[0, res-1]`；
  - Black：越界 texel 返回 0（双线性与 EWA 的权重仍保留，因此边缘自然变暗/变黑；与 PBRT `GetChannel` 越界返回 0 的行为一致）。
- **采样方式**：`texelFetch(uTexture, ivec2, level)` 直接读取 GPU 生成的完整 mip 链，不依赖硬件各向异性采样器；因此 Point / Bilinear / Trilinear / EWA 与 wrap 模式均由 shader 精确实现。

### 3. Bump Mapping 地砖（PBRT 10.5.4）

地面参数化为 `s = x·S + 0.17`、`t = z·S + 0.27`（`S = 0.70`），因此 `∂p/∂s = (1/S, 0, 0)`、`∂p/∂t = (0, 0, 1/S)`、几何法线 `n = (0, 1, 0)`。Bump 高度纹理取自同一 1024² RGBA8 纹理的 Alpha 通道（11 级 mip，三线性 FloatTexture 采样，wrap 模式随当前 `W` 设置；`scale`/`invert` 只作用于颜色，不改变几何高度）。

按 PBRT 10.5.4 `BumpMap()` 用前向差分估计位移后的偏导数（`dndu = dndv = 0`）：

```text
du = 0.5·(|∂s/∂x| + |∂s/∂y|)   (若为 0 取 0.0005，上限 0.03)
dv = 0.5·(|∂t/∂x| + |∂t/∂y|)   (若为 0 取 0.0005，上限 0.03)

h0 = height(s, t)
hu = height(s + du, t)
hv = height(s, t + dv)

dHdu = (hu - h0) / du                  // 高度场斜率
dHdv = (hv - h0) / dv

dpdu' = (1/S, 0, 0) + (dHdu · B) · n   // B = IT_BUMP_SCALE = 0.075（归一化高度→世界单位）
dpdv' = (0, 0, 1/S) + (dHdv · B) · n
n'    = normalize(cross(dpdv', dpdu')) // 即 normalize(-S·B·dHdu, 1, -S·B·dHdv)
```

- 高度场由 `evalImageTile()` 在生成颜色的同时写入 RGBA8 的 Alpha：砖缝/边框凹槽、凸起金边、棋盘齿圈交替高齿、双层星芒与花心圆顶、圆点与角花等；`hSoft = 0.008` 的宽过渡带形成平滑倒角，并由 `itFilterHeight()` 按与颜色相同的 PBRT 宽度选级做双线性/三线性高度采样。
- 地面 Bump 法线 `n'` 用于全部光照与反射；同时按局部高度 `h0` 做材质调制：凹槽处反照率 ×0.64–1.0（缝隙遮蔽感更强）、粗糙度 0.55→0.30（凸起釉面更光滑）、环境反射 0.60，使地砖浮雕在掠射主光 `L = normalize(-0.60, 0.58, 0.52)` 下呈现明显高光/阴影对比。
- Bump 默认开启，键 `B` 即时切换 ON/OFF；`IMAGETEX_BUMP=0` 可关闭。关闭时地面使用几何法线 `(0,1,0)` 与粗糙度 0.46，作为平坦对照。
- 说明：这是 PBRT 的 **Bump Mapping**（仅扰动着色法线，不改几何、不做轮廓位移和自阴影射线），并非 10.5.3 的切线空间 Normal Mapping，也不是真实位移网格。

### 4. Debug 视图

- 使用同样的 EWA 轴排序与各向异性钳制计算 `aniso = min(longer/shorter, 8)` 与 `lod = 10 + log2(shorter)`；
- 颜色映射：`0 蓝 → 1.5 青 → 3 绿 → 4.5 黄 → 6+ 红`，并按 `(aniso - 1) / 7` 向白色混合 32%；
- 可直观看到：画框/球心 LOD 低（蓝/青），地面向远处 LOD 升高（绿→黄→红），掠射地面各向异性接近 8× 而发白；非图像材质（圆台、画框）保持深色轮廓作为参照。

## 文件

- `projects/image_texture/src/App.cpp`：1024×1024 装饰瓷砖图程序化生成（多线程）、HUD/网格标签/输入处理、全屏相机 quad 与 overlay 几何。
- `projects/image_texture/CMakeLists.txt`：`fw_add_scene_project(image_texture src/App.cpp)`。
- `shaders/image_texture_scene.glsl`：PBRT 10.4 图像纹理求值（RGBA MIP 链访问、Point/Bilinear/Trilinear/EWA、Wrap、Scale/Invert）、PBRT 10.5.4 地面 Bump Mapping（Alpha 高度 FloatTexture 三线性采样、前向差分扰动法线、粗糙度/缝隙遮蔽调制）、Debug 热力图、解析地面/球/画框场景与解析摄影棚光照。
- `shaders/scene.frag`：`MATERIAL_PBR_IMAGETEX_SCENE = 131072` 与 `#include "image_texture_scene.glsl"` 分支。
- `engine/include/framework/AppApi.h`：`MATERIAL_PBR_IMAGETEX_SCENE = 1u << 17`。
- `projects/projects.manifest`：注册 `image_texture|Image Texture (PBRT Ch.10.4)`。

## 截图

| 2×2 滤镜对比网格（Point / Bilinear / Trilinear / EWA 8×） | EWA 各向异性 8×（solo） |
| --- | --- |
| ![image texture grid](../../docs/image_texture_grid.png) | ![image texture ewa](../../docs/image_texture_ewa.png) |

| Trilinear 三线性（掠射地面模糊） | Footprint Debug 热力图 |
| --- | --- |
| ![image texture trilinear](../../docs/image_texture_trilinear.png) | ![image texture debug](../../docs/image_texture_debug.png) |

| 地砖 Bump 对比（上：Bump OFF 平坦 · 下：Bump ON 浮雕） | Alpha 高度数据（`height.tga` 导出） |
| --- | --- |
| ![image texture bump compare](../../docs/image_texture_bump_compare.jpg) | ![image texture height map](../../docs/image_texture_height.png) |

| Wrap / Invert 对比（左上 Repeat EWA · 右上 Clamp EWA · 左下 Black EWA · 右下 Invert EWA，均 Bump ON） |
| --- |
| ![image texture wrap modes](../../docs/image_texture_wrap_modes.jpg) |

- `docs/image_texture_grid.png`：默认 2×2 网格（Bump ON）；远处地面与球体边缘可见 Point 的块状跳变、Bilinear 的级别带、Trilinear 的掠射模糊与 EWA 的清晰细节。
- `docs/image_texture_ewa.png`：EWA 8× 独立视图（Bump ON）——地面砖纹延伸到地平线仍保留方向性细节，地砖倒角/凹槽在掠射光下呈现浮雕高光与缝隙阴影。
- `docs/image_texture_trilinear.png`：同一帧 Trilinear（Bump ON）——地面中远距离砖纹明显被各向同性 mip 混合抹平。
- `docs/image_texture_debug.png`：Footprint Debug——画框/球心低 LOD（蓝/青），地面由近到远 LOD 升高（青 → 绿 → 黄 → 粉红），各向异性高处以白色混入。
- `docs/image_texture_bump_compare.jpg`：地砖前端局部对比——上为 Bump OFF 平坦着色，下为 Bump ON：棋盘齿圈交替凸凹、金色边框台阶、星瓣浮雕与砖缝凹槽在掠射主光下出现高光/阴影。
- `docs/image_texture_height.png`：由 `IMAGETEX_DUMP_HEIGHT` 导出的 8-bit Alpha 高度场（`build/it_height.tga`）。
- `docs/image_texture_point.png` / `docs/image_texture_bilinear.png`：Point / Bilinear 独立截图。
- `docs/image_texture_wrap_modes.jpg`：Wrap 与 Invert 对比——Clamp 在 UV 越界处拉出边缘色带；Black 越界变黑（极宽 mip 处按 PBRT 顶层平均色返回米白，因此地平线保留一条平均色亮带）；Invert 将图像颜色翻转为青蓝负片。

## 性能与验证

- Release、1280×800、NVIDIA GTX 1650、关闭 VSync，120 帧实测（均开启地砖 Bump，含 2×2 对比网格中各象限独立完整场景）：
  - 2×2 对比网格（Point / Bilinear / Trilinear / EWA 8×）：约 **294 FPS**
  - EWA 8× 独立视图：约 **155 FPS**（最大 8× 各向异性、椭圆内动态 texel 循环 + 3 次高度采样）
  - Trilinear 独立视图：约 **490 FPS**
  - Point 独立视图：约 **546 FPS**
  - Footprint Debug：约 **945 FPS**

  （1024×1024 图像纹理 + Alpha 高度在初始化时多线程生成，随后上传并生成 11 级 mip；首次启动包含 shader/pipeline 驱动编译，缓存启动约 3 秒。）
- Debug validation（640×400，2 帧）覆盖 2×2 网格、Point / Bilinear / Trilinear / EWA、Footprint Debug、Clamp wrap、Black wrap、Invert 与 Bump OFF 共 10 组状态：**0 条 VUID / Validation Error**，全部正常退出。
- 画面验证：网格四象限与 solo 截图的 mip 选择/清晰度差异与 PBRT 算法一致；EWA 在地面掠射角与球体边缘显著优于 Trilinear；Clamp/Black/Invert 行为分别与 PBRT `WrapMode` 和 `SpectrumImageTexture::Evaluate` 的 `ClampZero` 语义一致；Bump ON/OFF 仅改变地面法线与高度材质调制，棋盘齿圈、边框台阶、星瓣与砖缝出现清晰的浮雕高光/缝隙阴影；`--screenshot` 实际回读截图为 `docs/image_texture_*.png`。
