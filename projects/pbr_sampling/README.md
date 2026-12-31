# PBR Book 第 8 章单场景采样对比（`pbr_sampling`）

新增 `pbr_sampling` 场景：**同一个解析式检查棋盘画廊、同一相机、同一材质与灯光、同一采样预算**，在一个画面内以 4×2 网格并排渲染 8 种 PBR Book 第 8 章采样/低差异序列/重要性采样策略的结果，直观对比噪声、收敛速度与 MIS 的作用。

- 渲染入口：`shaders/scene.frag` 新增材质标志 `MATERIAL_PBR_SAMPLING_SCENE`（`1u << 14`，ABI v7 不变），通过 `#include "sampling_scene.glsl"` 调用 GPU 路径追踪器。
- 项目代码：`projects/pbr_sampling/src/App.cpp` 仅负责固定场景相机、4×2/单图布局、全屏相机 quad、底部 HUD 条与文字；**完全解析求交，不加载任何外部模型、贴图或动态数据纹理**。
- 默认截图使用 64 SPP；实时交互默认 16 SPP，`N` 可切换 1 / 4 / 16 / 64 SPP。

## 启动与操作

```powershell
# 热重载开发
.\dev.cmd -Project pbr_sampling

# 直接运行
.\build\debug\bin\VulkanFramework.exe --project pbr_sampling

# 文档截图（64 SPP 4×2 总览）
$env:SAMPLE_SPP='64'
.\build\release\bin\VulkanFramework.exe --project pbr_sampling --frames 2 --vsync off --width 1280 --height 800 --screenshot pbr_sampling.tga

# 单独查看 Sobol / MIS
$env:SAMPLE_VIEW='4'; $env:SAMPLE_SPP='64'   # Sobol
$env:SAMPLE_VIEW='8'; $env:SAMPLE_SPP='64'   # MIS

# Debug validation
.\build\debug\bin\VulkanFramework.exe --project pbr_sampling --frames 2 --vsync off --width 640 --height 400
```

| 按键 | 功能 |
| --- | --- |
| `1`–`8` | 单独放大查看第 1–8 种采样策略（与总览使用同一场景与相机） |
| `0` / `Tab` | 返回 4×2 对比总览 |
| `N` | 循环 SPP：1 → 4 → 16 → 64 |
| `Space` | 换一组采样种子（`seed += 7919`），观察随机/低差异序列噪声变化 |
| `R` | 重置总览、16 SPP、seed 1337 |

调试 / 截图环境变量：`SAMPLE_SPP`（1/4/16/64）、`SAMPLE_SEED`、`SAMPLE_VIEW`（`grid` / `0` / `1`..`8`）。

## 固定场景

场景完全在 `shaders/sampling_scene.glsl` 中解析求交，无几何缓冲、无 BVH、无数据纹理：

- 房间：`x ∈ [-1, 1]`，`y ∈ [0, 2]`，`z ∈ [-1, 1]`，前面开口；左墙红 `(0.68, 0.10, 0.08)`、右墙绿 `(0.08, 0.52, 0.20)`、后墙暖色灰泥 + 下部护墙板/木饰条。
- 地面：0.5 m 棋盘瓷砖（暖石材 `(0.80, 0.77, 0.70)` / 深板岩 `(0.14, 0.18, 0.25)`），漫反射；棋盘格与彩色墙面提供清晰的间接色溢/噪声对比。
- 面光源：天花板矩形 `center = (0, 1.995, -0.22)`、半尺寸 `(0.56, 0.52)`、面积 `4·0.56·0.52`；发光辐亮度 `(10.8, 10.0, 8.9)`，周围带深色灯框。
- 三个解析球体：
  - **哑光陶瓷球**：中心 `(-0.43, 0.43, -0.16)`，半径 `0.43`，反照率 `(0.84, 0.81, 0.75)`；
  - **金色光泽球**：中心 `(0.43, 0.35, 0.20)`，半径 `0.35`，`F0 = (0.98, 0.76, 0.38)`，余弦幂次 Phong 反射瓣 `p = 220`；
  - **镜面铬球**：中心 `(0.02, 0.17, 0.58)`，半径 `0.17`，`F0 = (0.90, 0.94, 0.99)`，理想镜面反射（δ-BSDF）。
- 最大路径长度：`SAMP_MAX_BOUNCES = 2` 次表面散射 + 终点命中（最多 3 段路径）；所有 tile 使用相同路径长度与相同 SPP。
- 相机固定：`eye = (0, 0.92, 3.60)`，`target = (0, 0.94, -0.20)`，垂直 FOV 42°；4×2 网格中每个 tile 用自身宽高比（`tileW / tileH`，1280×800 时约 0.874）构造投影，App 为整屏提交一张相机前全屏 quad，shader 通过 `scene.inverseViewProj` 对每个 tile 的局部 NDC 生成完全相同的场景相机射线。
- 镜面球处理：铬球为 δ 反射，BSDF 采样直接确定反射方向并按 `F0` 加权；NEE（方法 6）不在镜面顶点采样光源，镜面反射命中面光源时按完整发光计入（`prevSpecular` 标记），MIS（方法 7）同样不重复加权，保证各策略对同一场景一致收敛。

## 八种采样策略与采样类型字段（对应第 8 章）

App 的 `MethodInfo` 中每个采样项均带有显式 `SamplingType samplingType` 枚举与 `samplingTypeLabel` 字段，显示在 tile 顶部标题、单独查看标题与底部 HUD：

| 采样类型字段 | Tile | 策略 | 实现要点 |
| --- | --- | --- | --- |
| `T0`（均匀半球随机） | 1 | **Uniform Random** | 漫反射顶点用均匀半球采样（`z = u1`，`pdf = 1/(2π)`，权重 `2·albedo·cosθ`）；纯 BSDF 路径追踪，不显式采样面光源。 |
| `T1`（分层抖动） | 2 | **Stratified / Jittered** | 对每个 2D 维度按 `m×m`（`m = √SPP`）分层，层内用哈希抖动；仍为均匀半球 BSDF 采样，路径权重同 Tile 1。体现 PBR 8.3.1。 |
| `T2`（低差异 Halton） | 3 | **Halton (2,3)** | 每对维度使用 Halton 素数基（`2,3`、`5,7`、…），`Φ_b(n)` 采用反位进制展开，并在每像素加 Cranley–Patterson 旋转；均匀半球 BSDF 采样（8.3.2）。 |
| `T3`（Sobol 低差异） | 4 | **Sobol (Gray-code)** | 标准 2D Sobol Gray-code 递推 + 预计算方向数 `V0/V1[0..7]`（`V0` = `0x80000000 >> k`；`V1` = `0x80000000, 0xC0000000, 0xA0000000, 0xF0000000, 0x88000000, 0xCC000000, 0xAA000000, 0xFF000000`）；`g = n ^ (n>>1)`，对 `g` 置位方向数做 XOR，24-bit 小数转 float，再按像素加 CP 旋转。均匀半球 BSDF 采样（8.3.2）。 |
| `T4`（Hammersley 低差异） | 5 | **Hammersley** | `(i/N, radicalInverseBase2(i))`（`i = 0..SPP-1`）+ 每像素 CP 旋转；均匀半球 BSDF 采样（8.3.2）。 |
| `T5`（余弦加权半球） | 6 | **Cosine Hemisphere** | 漫反射顶点按余弦加权半球采样（`r = √u1, z = √(1-u1)`，`pdf = cosθ/π`，权重直接为 `albedo`）；纯 BSDF 路径追踪。金色光泽球使用自身余弦幂次反射瓣采样，铬球使用镜面反射。 |
| `T6`（面光源 NEE） | 7 | **Area Light NEE** | 每个非镜面着色顶点显式均匀采样面积光源（`pdf_ω = (1/A)·d²/cosθ_L`），遮挡射线检查可见性，用漫反射 BRDF 或高光反射瓣求值；间接光用余弦加权 / 高光瓣 BSDF 继续路径，BSDF 射线命中光源时不重复计入。 |
| `T7`（MIS 平衡启发式） | 8 | **MIS (Balance Heuristic)** | 在 NEE 与 BSDF 采样之间使用平衡启发式：NEE 样本权重 `p_light / (p_light + p_bsdf)`，BSDF 射线命中光源时权重 `p_bsdf / (p_bsdf + p_light)`；同时处理面积光的高光反射，显著降低噪声。 |

### Sobol 采样器实现要点

```glsl
vec2 sampSobol2D(int index) {
    uint n = uint(max(index, 0));       // standard Sobol point n = 0..SPP-1
    uint g = n ^ (n >> 1u);             // Gray code
    uint x = 0u, y = 0u;
    for (int k = 0; k < 8; ++k) {
        if ((g & (1u << uint(k))) != 0u) {
            x ^= SAMP_SOBOL_V0[k];      // 0x80000000 >> k
            y ^= SAMP_SOBOL_V1[k];      // Joe-Kuo 2D direction numbers
        }
    }
    return vec2(float(x >> 8u), float(y >> 8u)) * (1.0 / 16777216.0);
}
```

- 采用经典的 **Gray-code Sobol**：`g = n ^ (n >> 1)`，坐标是 `g` 置位对应方向数的异或和；n=0 为原点，n=1..63 构成 64 点低差异集。
- 方向数 `V1[0..7]` 与 SciPy `scipy.stats.qmc.Sobol(2, scramble=False)` 前 64 点逐一核对，最大坐标误差 **0.0**。
- `sampSample2D` 在 Sobol 点集上对每个像素/每个维度对加 `sampRandom` 的 Cranley–Patterson 旋转（`fract(v + rotation)`），保持低差异性质并消除不同像素间的规则复制；`Space` 改变 seed 即改变旋转量。
- 每个 2D 维度对（每次 bounce）复用 2D Sobol 方向数并施加独立 CP 旋转；对 64 SPP 以内有效（`n < 128`）。
- Hammersley 使用 `v = sampRadicalInverse(sampleIdx, 2)`（与 Halton 共享反位进制函数）。

公共实现细节：

- 每像素 / 每样本使用 PCG 风格整数哈希 `sampHash` + `sampRandom`，seed 来自 `pc.roughness`，`Space` 改变 seed；所有 tile 使用相同 SPP 与同一固定相机，因此可以直接横向比较。
- 金色光泽球反射算子：在理想镜面方向周围按余弦幂次分布采样，`pdf = (p+1)/(2π)·cos^pθ`（`p = 220`）；BSDF 采样权重 `F0`，NEE 求值使用 `f·cos = F0·pdf`，使 BSDF 与光源采样可在同一套 MIS 权重下组合。
- 主循环每次最多 64 个样本（动态循环，避免编译期展开）；`SPP = 1/4/16/64` 对应 1×1 / 2×2 / 4×4 / 8×8 分层。

## 画面布局

- 4×2 网格：每格顶部 7.5% 为深色标题条（shader 内混合），显示采样类型与策略名；格子间有深色分隔线。
- 屏幕底部 8.5% 为半透明深色 HUD 条（`MATERIAL_UNLIT | MATERIAL_OVERLAY`），显示标题、当前 SPP/seed/采样类型与操作提示；单独查看时顶部标题显示当前策略与详细说明。
- tile 内相机投影使用 tile 宽高比，所有 tile 内容与透视完全一致；相机距离针对 4×2 竖长 tile 调整为 `z=3.60`，红/绿侧墙、棋盘地面、面光源与三个球体均完整入画。
- 全部文字使用引擎 GDI 文字渲染；共 11 条 overlay（8 个 tile 标签 + 3 行 HUD），低于 12 条上限。

## 渲染接入与热重载

- `engine/include/framework/AppApi.h`：新增 `MATERIAL_PBR_SAMPLING_SCENE = 1u << 14`，**ABI 版本保持 v7**，未改变任何结构体布局。
- `shaders/scene.frag`：新增常量 `MATERIAL_PBR_SAMPLING_SCENE = 16384`，在 `main()` 的材质分支最前判断：
  - `pc.baseColor.a` = SPP（1..64）
  - `pc.specular` = 视图模式（0 = 4×2 总览，1..8 = 单独策略）
  - `pc.roughness` = 采样 seed
- `shaders/sampling_scene.glsl`：解析房间/棋盘地面/面光源/三球求交、RNG / 分层 / Halton / Sobol / Hammersley、半球 / 余弦 / 高光瓣采样、NEE/MIS 路径积分器与 `samplingShadeScene()`；无 `uTexture` 读取。
- `ShaderCompiler` 新增 `.glsl` include 监听：修改 `sampling_scene.glsl`（或既有 `atmosphere_common.glsl`）会触发所有 shader 阶段重编译，`F5` 仍可强制全量重编译；失败时保留旧管线。
- `projects/projects.manifest` 新增 `pbr_sampling|PBR Sampling (Chapter 8)`；`CMakeLists` 使用现有 `fw_add_scene_project` 自动注册 DLL；发布包自动生成 `start-pbr_sampling.cmd`。

## 截图

| 64 SPP 4×2 总览（文档主图） | 4 SPP 低采样噪声对比 |
| --- | --- |
| ![pbr sampling](../../docs/pbr_sampling.png) | ![pbr sampling 4 spp](../../docs/pbr_sampling_4spp.jpg) |

| 单独查看：Sobol (Gray-code) 64 SPP | 单独查看：MIS (Balance Heuristic) 64 SPP |
| --- | --- |
| ![pbr sampling Sobol solo](../../docs/pbr_sampling_solo_sobol.jpg) | ![pbr sampling MIS solo](../../docs/pbr_sampling_solo_mis.jpg) |

- `docs/pbr_sampling.png`：64 SPP 4×2 总览（1280×800，Release）——红/绿墙、棋盘地面、哑光/金色光泽/镜面铬球；上排 T0 Uniform / T1 Stratified / T2 Halton / T3 Sobol，下排 T4 Hammersley / T5 Cosine / T6 NEE / T7 MIS。
- `docs/pbr_sampling_4spp.jpg`：4 SPP 低采样对比——暴力采样策略明显颗粒化，NEE/MIS 已较平滑。
- `docs/pbr_sampling_solo_sobol.jpg`：单独查看 Sobol 64 SPP 全分辨率画面（标题显示 `采样类型 T3 Sobol 低差异`）。
- `docs/pbr_sampling_solo_mis.jpg`：单独查看 MIS 64 SPP 全分辨率画面。

## 性能与验证

实测环境：Release、1280×800、NVIDIA GTX 1650、关闭 VSync、`--frames 120`，从 App 加载完成到最后一帧截图计时：

| SPP | 耗时（120 帧） | FPS |
| ---: | ---: | ---: |
| 1 | 0.26 s | **≈ 455 FPS** |
| 16（默认） | 2.02 s | **≈ 60 FPS** |
| 64（文档截图） | 7.16 s | **≈ 17 FPS** |

- 相比此前三角网格 + BVH 版本（默认 16 SPP 约 10 FPS），全解析场景去除数据纹理读取与数千三角形 BVH 遍历，默认 16 SPP 提升到约 **60 FPS**（约 6×）；场景细节（红/绿墙、棋盘地面、双反射球 + 镜面铬球）也更丰富。
- 首次启动包含 shader/pipeline 驱动编译（约 20 秒），后续缓存启动约 2–3 秒。
- Debug validation（Khronos validation，640×400，2 帧）覆盖：4×2 总览 SPP 1/16/64、单独查看 1–8（含 Sobol / Hammersley 64 SPP、NEE / MIS 64 SPP）、不同 seed，共 12 组配置 **0 条 VUID / Validation Error**。
- Sobol 正确性：GPU 方向数与 SciPy 无加扰 2D Sobol 前 64 点完全一致（最大坐标误差 0.0）；CP 旋转后保持每像素低差异集。
- 收敛性抽查：单独查看 64 SPP 的 NEE 与 MIS 两幅 1280×800 图像，去除顶部标题条与底部 HUD 后平均绝对像素差 **0.0060**（约 0.60%，p95 = 0.0235），均值分别为 `(0.3273, 0.3157, 0.2606)` 与 `(0.3259, 0.3145, 0.2601)`，说明两种重要性采样/MIS 估计一致。
- 4 SPP 总览中 T0–T5 噪声明显、T6/T7 已较平滑；64 SPP 总览中 T1 分层 / T2 Halton / T3 Sobol / T4 Hammersley 比 T0 均匀随机更平滑，T7 MIS 在金色球高光、铬球反射路径与间接光上最干净。

## 相关文件

- `projects/pbr_sampling/src/App.cpp`
- `projects/pbr_sampling/CMakeLists.txt`
- `projects/pbr_sampling/README.md`
- `shaders/sampling_scene.glsl`
- `shaders/scene.frag`（`MATERIAL_PBR_SAMPLING_SCENE` 分支与 `#include "sampling_scene.glsl"`）
- `engine/include/framework/AppApi.h`（`MATERIAL_PBR_SAMPLING_SCENE`、字段映射说明）
- `engine/src/ShaderCompiler.{h,cpp}`（`.glsl` include 热重载监听）
