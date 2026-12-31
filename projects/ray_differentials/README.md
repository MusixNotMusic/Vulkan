# PBRT 第 10 章 · 镜面反射与透射的射线微分（`ray_differentials`）

新增 `ray_differentials` 项目：在一个解析式“纹理画廊”中实时渲染**镜面铬球反射**与**电介质玻璃球反射/折射**，让每条光线携带 PBRT Chapter 10 的**射线微分（Ray Differential）**，并把它转换为纹理 UV 梯度驱动 `textureGrad` 的 mip 过滤。可实时切换：

- **ON**：射线微分经过镜面反射与玻璃菲涅耳反射 / Snell 折射传递，纹理按射线足迹自动选择 mip → 反射与折射中的细密图案平滑、无摩尔纹。
- **OFF**：不做微分传递，直接固定 `LOD 0` 采样 → 镜面球、玻璃球中的微棋盘与远处墙面出现明显锯齿/摩尔纹。
- **Footprint Debug**：把射线微分的 UV 足迹换算为每像素 mip LOD 热力图（蓝 0 → 红 6+），直观看到反射/透射/球体边缘的微分变化。
- **EWA 筛选纹理函数 `rdFilteredTexture()`**：显式各向异性 MIP 筛选——用足迹椭圆短轴确定 mip LOD，沿长轴做最多 8 个高斯加权 `textureLod` 抽样（最大各向异性比 8:1），在高曲率反射/折射与掠射角处比硬件 `textureGrad`（各向同性取最大梯度）保留更多沿长轴方向的细节。

## 启动与操作

```powershell
# 热重载开发
.\dev.cmd -Project ray_differentials

# 直接运行
.\build\debug\bin\VulkanFramework.exe --project ray_differentials

# 文档截图
$env:RAYDIFF_MODE='on'    # 或 off / debug
.\build\release\bin\VulkanFramework.exe --project ray_differentials --frames 2 --vsync off --width 1280 --height 800 --screenshot ray_diff.tga

# Debug validation
.\build\debug\bin\VulkanFramework.exe --project ray_differentials --frames 2 --vsync off --width 640 --height 400
```

| 按键 | 功能 |
| --- | --- |
| `1` | 开启射线微分（ON，硬件 `textureGrad`，默认） |
| `2` | 关闭射线微分（固定 LOD 0） |
| `3` | Footprint Debug 热力图 |
| `4` | EWA 各向异性筛选纹理函数 `rdFilteredTexture()` |
| `Tab` | 在 ON / OFF / Debug / EWA 间循环 |
| `R` | 重置为 ON |

环境变量：`RAYDIFF_MODE=on|off|debug|ewa`（或 `0|1|2|3`）。

## 场景

全部为解析求交，无外部模型、无 BVH：

- 房间：`x ∈ [-1.6, 1.6]`，`y ∈ [0, 2.4]`，`z ∈ [-2.0, 2.6]`，相机在房间内部 `(0, 1.02, 2.30)` 看向 `(0, 0.88, -0.65)`，FOV 42°。
- 墙面 / 地面 / 天花板：重复的 **512×512 装饰棋盘纹理**（动态 RGBA8 纹理 + 引擎生成 10 级 mip）：4×4 艺术装饰瓷砖，每块瓷砖中心菱形内嵌 **4 px 微棋盘**与金色/深色描边；低 LOD 时细节丰富易产生锯齿，高 LOD 正确过滤后平滑。
- 天花板中央：发光矩形面板（`x ∈ [-0.75, 0.75]`，`z ∈ [-1.25, 0.55]`），在镜面与玻璃反射中可见。
- 铬镜球：中心 `(-0.62, 0.46, -0.45)`，半径 `0.46`，`F0 = (0.90, 0.93, 0.98)`，理想镜面 δ 反射。
- 玻璃球：中心 `(0.64, 0.40, -0.02)`，半径 `0.40`，`IOR = 1.5`，精确电介质 Fresnel 反射 + Snell 折射（含全反射、内部出射与多次内部反射分支，最大路径深度 4）；透射带轻微冷色 `(0.88, 0.95, 1.0)`。
- 简单方向光 + 环境项 + 球底接触 AO 做确定性照明；无蒙特卡洛噪声，因此 ON/OFF 差异完全来自纹理过滤。

## 射线微分实现（`shaders/raydiff_scene.glsl`）

每条光线状态 `RdRay` 保存原点/方向及两个微分邻居：
`(o, d)`, `(o + dxO, d + dxD)`, `(o + dyO, d + dyD)`，分别对应屏幕 X / Y 方向相邻像素的光线。

### 1. 相机射线微分
- 主光线由 `scene.inverseViewProj` 反投影 `vUV` 得到。
- 相邻像素射线由 `vUV + dFdx(vUV)`、`vUV + dFdy(vUV)` 反投影得到；针孔相机 `dxO = dyO = 0`，`dxD = rd_x - rd`，`dyD = rd_y - rd`。

### 2. 表面点微分（PBRT `ComputeDifferentials` 等价）
微分光线与表面切平面求交：
```
dp = dO + t·dD + Δt·d
n·dp = 0  ⇒  Δt = -n·(dO + t·dD) / (n·d)
```
实现为 `rdSurfaceDiff()`。球面法线微分一阶近似：
```
dn = (dp - n·(n·dp)) / radius
```
实现为 `rdSphereNormalDiff()`。平面墙/地面 `dn = 0`。

### 3. 镜面反射微分
镜面反射方向 `R = d - 2(d·n)n`；对入射方向和法线同时求微分：
```
dR = dD - 2[(dD·n + d·dn)n + (d·n)dn]
```
出射光线 `(p + R·ε, R)` 的微分：
- origin differential = 表面点微分 `dp`
- direction differential = 上式的 `dR`

铬球直接按 `F0` 加权继续追踪。

### 4. 镜面透射（折射）微分
法线 `N` 朝向入射侧（`N·d < 0`），`eta = eta_i / eta_t`：
```
c = N·d
T = eta·d - (eta·c + sqrt(1 - eta²(1-c²)))·N
```
对 `d` 与 `N` 微分：
```
dc = dN·d + N·dD
ct = sqrt(1 - eta²(1-c²))
dct = eta²·c·dc / ct
dT = eta·dD - (eta·dc + dct)·N - (eta·c + ct)·dN
```
实现中对每条微分射线 `X/Y` 分别计算 `dcX/dcY`、`dctX/dctY`、`dTX/dTY`。全反射（`k = 1 - eta²(1-c²) <= 0`）时只保留反射分支。

玻璃球使用精确 Fresnel 权重分裂：
- 反射分支权重 `F`，方向 `R` 与反射微分；
- 透射分支权重 `1 - F`，方向 `T` 与折射微分（乘玻璃色调）；
- 显式栈（24 槽）管理分支，最大深度 4；射线在球内命中另一侧表面时使用二次方程远根（`rdIntersectSphere` 在 `t₁ ≤ 0` 时取 `t₂`）。

### 5. 纹理足迹与 mip 过滤
对命中点 `p` 与微分点 `p + dpx` / `p + dpy` 分别计算铺设 UV（`rdRoomUv`）：
```
duvdx = uv(p + dpx) - uv(p)
duvdy = uv(p + dpy) - uv(p)
```
- **ON**：`textureGrad(uTexture, uv, duvdx, duvdy)`，引擎动态纹理带 10 级 mip，硬件按 UV 梯度选择 mip 级别（各向同性 LOD 取最大梯度）。
- **OFF**：`textureLod(uTexture, uv, 0.0)`，不依赖微分，镜面反射/折射中快速变化的 UV 直接采样最高分辨率导致锯齿/摩尔纹。
- **EWA**：`rdFilteredTexture(uv, duvdx, duvdy)`（见下节）。
- **Debug**：`lod = log2(max(‖duvdx‖, ‖duvdy‖) × 512)`，热力图映射：蓝（LOD≈0）→ 绿 → 黄 → 红（LOD≥6）。可见铬球/玻璃球轮廓、折射聚焦与高曲率处微分显著增大。

### 6. 筛选纹理函数 `rdFilteredTexture()`（各向异性 EWA 风格）

位于 `shaders/raydiff_scene.glsl`，只依赖射线微分得到的 UV 梯度，不依赖屏幕导数：

```glsl
vec3 rdFilteredTexture(vec2 uv, vec2 duvdx, vec2 duvdy) {
    vec2 d0 = duvdx * 512.0;              // texel-space footprint vectors
    vec2 d1 = duvdy * 512.0;
    // 1) |d0| >= |d1|: longer vector = major axis, shorter = minor axis
    // 2) minorEff = max(minorLen, majorLen / 8.0)  (clamp anisotropy to 8:1)
    // 3) lod = clamp(log2(max(minorEff, 1.0)), 0.0, 9.0)
    // 4) taps = ceil(majorLen / 2^lod) in [1..8]
    // 5) for each tap t in [-0.5, 0.5]:
    //      off = majorDir * majorLen * t / 512
    //      w   = exp(-2 * (2t)^2)            (Gaussian EWA-like kernel)
    //      acc += w * textureLod(uTexture, uv + off, lod)
    // 6) return acc / weightSum
}
```

- 小足迹（`majorLen <= 1.25` texel）直接 `textureLod 0` 双线性放大。
- 长宽比超过 8:1 时提高 LOD，保证最多 8 个抽样仍覆盖整个椭圆足迹。
- 与 `textureGrad`（取最大梯度 → 各向同性 LOD）相比，在玻璃球边缘折射压缩/镜面球掠射拉伸等强各向异性区域，长轴方向的瓷砖边线更清晰，同时短轴方向仍由 mip 正确过滤，无 OFF 模式摩尔纹。
- 实测 EWA 模式 1280×800 Release 约 **407 FPS**（相比 ON 模式 455 FPS 仅为多抽头采样开销）。

## 工程接入

- `engine/include/framework/AppApi.h`：新增材质标志 `MATERIAL_PBR_RAYDIFF_SCENE = 1u << 15`（ABI v7 不变，不改结构体布局）；`textureId` 绑定 512×512 动态图案纹理，`specular` = 0 ON / 1 OFF / 2 Debug / 3 EWA 各向异性筛选。
- `shaders/scene.frag`：新增常量 `MATERIAL_PBR_RAYDIFF_SCENE = 32768` 与 `#include "raydiff_scene.glsl"`，在 `main()` 分支最前调用 `raydiffShadeScene()`。
- `projects/ray_differentials/src/App.cpp`：CPU 生成 512×512 RGBA8 装饰瓷砖图案，经 `EngineApi::createDynamicTexture2D` 上传（自动生成 mip 链）；处理按键、HUD 和全屏相机 quad。
- `projects/projects.manifest`：新增 `ray_differentials|Ray Differentials (PBRT Ch.10)`。
- `ShaderCompiler` 已支持 `.glsl` include 热重载监听。

## 截图

| ON：射线微分 + textureGrad mip 过滤 | OFF：无微分，固定 LOD 0（锯齿/摩尔纹） |
| --- | --- |
| ![ray differentials on](../../docs/ray_differentials_on.png) | ![ray differentials off](../../docs/ray_differentials_off.png) |

| Footprint Debug：微分 mip-LOD 热力图 | EWA 筛选纹理函数 `rdFilteredTexture()` |
| --- | --- |
| ![ray differentials debug](../../docs/ray_differentials_debug.jpg) | ![ray differentials ewa](../../docs/ray_differentials_ewa.png) |

| OFF / ON 并排对比 |
| --- |
| ![ray differentials compare](../../docs/ray_differentials_compare.jpg) |

- `docs/ray_differentials_on.png`：ON 模式 1280×800 截图——铬球反射与玻璃球折射/反射中的细密棋盘纹理均平滑过滤，金色菱形与瓷砖边框保留清晰轮廓。
- `docs/ray_differentials_off.png`：OFF 模式（LOD 0）——镜面球与玻璃球高曲率反射/折射区域的 4 px 棋盘出现明显锯齿、闪烁纹理与摩尔纹；远处墙面也更锐利但走样。
- `docs/ray_differentials_debug.jpg`：Footprint Debug 热力图——背景平面 LOD 低（蓝/青），球面轮廓、折射聚焦与曲面反射区域 LOD 升高（黄/红）。
- `docs/ray_differentials_ewa.png`：EWA 筛选纹理模式——`rdFilteredTexture()` 短轴定 LOD + 长轴高斯多抽头，保留玻璃球与镜面球各向异性足迹下的长轴纹理细节。
- `docs/ray_differentials_compare.jpg`：同一帧 OFF（左）/ ON（右）并排对比。

## 性能与验证

- Release、1280×800、NVIDIA GTX 1650、关闭 VSync：ON 模式 120 帧 0.26 s 约 **455 FPS**；EWA 筛选纹理模式 120 帧 0.30 s 约 **407 FPS**（全解析求交 + 分支玻璃/镜面追踪，无路径采样噪声）。
- 首次启动包含 shader/pipeline 驱动编译，后续缓存启动约 2–3 秒。
- Debug validation（640×400，2 帧）覆盖 ON / OFF / Debug / EWA 四种模式：**0 条 VUID / Validation Error**。
- 画面验证：ON 中镜面球/玻璃球内的 4 px 微棋盘与细线平滑连续；OFF 中同区域出现明显混叠与摩尔纹；Debug 热力图显示球体边缘与折射聚焦处 LOD 从蓝/绿升高到黄/红；EWA 模式边缘保持平滑且长轴方向纹线比 `textureGrad` 更清晰。

## 相关文件

- `projects/ray_differentials/src/App.cpp`
- `projects/ray_differentials/CMakeLists.txt`
- `shaders/raydiff_scene.glsl`
- `shaders/scene.frag`（`MATERIAL_PBR_RAYDIFF_SCENE` 分支与 include）
- `engine/include/framework/AppApi.h`（`MATERIAL_PBR_RAYDIFF_SCENE`、字段映射）
