# PBR Book 第 8 章单场景采样对比（`pbr_sampling`）

新增 `pbr_sampling` 场景：**同一个 Cornell 风格房间（陈设斯坦福龙网格模型）、同一相机、同一材质与灯光、同一采样预算**，在一个画面内以 4×2 网格并排渲染 8 种 PBR Book 第 8 章采样/低差异序列/重要性采样策略的结果，直观对比噪声、收敛速度与 MIS 的作用。

- 渲染入口：`shaders/scene.frag` 新增材质标志 `MATERIAL_PBR_SAMPLING_SCENE`（`1u << 14`，ABI v7 不变），通过 `#include "sampling_scene.glsl"` 调用 GPU 路径追踪器。
- 项目代码：`projects/pbr_sampling/src/App.cpp` 负责固定场景相机、4×2/单图布局、全屏相机 quad、底部 HUD 条与文字，并在初始化时读取 `assets/stanford_dragon/dragon.model`，在 CPU 上完成聚类简化与 BVH 构建后打包上传为 512×512 RGBA8 动态数据纹理（无外部贴图文件）。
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

房间墙体与面光源仍在 `shaders/sampling_scene.glsl` 中解析求交；中心几何体为斯坦福龙三角网格，通过打包在动态数据纹理中的 BVH 加速求交：

- 房间：`x ∈ [-1, 1]`，`y ∈ [0, 2]`，`z ∈ [-1, 1]`，前面开口；左墙红 `(0.66, 0.12, 0.09)`、右墙绿 `(0.10, 0.50, 0.18)`、后墙/天花/地面中性漫反射。
- 面光源：天花板矩形 `center = (0, 1.995, -0.22)`、半尺寸 `(0.56, 0.52)`、面积 `4·0.56·0.52`；发光辐亮度 `(10.8, 10.0, 8.9)`，同时是天花板上的可见光源。
- 斯坦福龙（替代原解析漫反射球 / 光泽反射球）：
  - 源模型：`assets/stanford_dragon/dragon.model`（DRG1 格式，76,809 顶点 / 91,216 三角形，高 1.55 m，底部 y = 0）。
  - 网格简化：App 初始化时按 `44×32×20` 空间网格聚类合并顶点、重算平滑法线并去重三角形，得到 **4,108 顶点 / 8,814 三角形**；缩放 `0.64`、z 偏移 `-0.10`，底面落于 `y = 0`，包围盒 `x ∈ [-0.706, 0.706]`、`y ∈ [0, 0.995]`、`z ∈ [-0.418, 0.218]`（与 `sampling_scene.glsl` 中 `SAMP_DRAGON_BBOX_*` 一致）。
  - 材质：金色光泽 F0 `(0.96, 0.74, 0.38)`，余弦幂次 Phong 反射瓣 `p = 36`（约 11° 模糊，比原镜面球更宽，使龙身轮廓与间接光反射可读），保留与 BSDF 采样 / NEE / MIS 的同一套高光权重，便于对比噪声差异。
  - 加速结构：CPU 中位切分 BVH（叶节点 ≤ 4 三角形，共 **5,339 节点**），采用 DFS 前序布局与 escape 索引进行**无栈遍历**（避免 Intel 驱动把动态索引局部数组溢出到 local memory）；节点每节点 4 texels（包围盒 6×u16 + 2×u16 子节点/escape/叶子计数），三角形每三角形 9 texels（9 位置 + 9 法线，共 18×u16）。
  - 数据纹理：512×512 RGBA8 动态 2D 纹理（`uTexture`，仅 `texelFetch`）；texel 0 存节点数/三角形数，节点从 texel 16 起（最多 8192 节点），三角形从 texel 32784 起。每次求交先做解析根包围盒剔除，未进入龙包围盒的射线（含大部分阴影射线）不访问数据纹理；`sampVisible` 遮挡测试同样对龙模型求交。
- 最大路径长度：`SAMP_MAX_BOUNCES = 2` 次表面散射 + 终点命中（最多 3 段路径）；所有 tile 使用相同路径长度与相同 SPP。
- 相机固定：`eye = (0, 0.92, 3.60)`，`target = (0, 0.94, -0.20)`，垂直 FOV 42°；4×2 网格中每个 tile 用自身宽高比（`tileW / tileH`，1280×800 时约 0.874）构造投影，App 为整屏提交一张相机前全屏 quad，shader 通过 `scene.inverseViewProj` 对每个 tile 的局部 NDC 生成完全相同的场景相机射线。

## 八种采样策略与采样类型字段（对应第 8 章）

App 的 `MethodInfo` 中每个采样项均带有显式 `SamplingType samplingType` 枚举与 `samplingTypeLabel` 字段，显示在 tile 顶部标题、单独查看标题与底部 HUD：

| 采样类型字段 | Tile | 策略 | 实现要点 |
| --- | --- | --- | --- |
| `T0`（均匀半球随机） | 1 | **Uniform Random** | 漫反射顶点用均匀半球采样（`z = u1`，`pdf = 1/(2π)`，权重 `2·albedo·cosθ`）；纯 BSDF 路径追踪，不显式采样面光源。 |
| `T1`（分层抖动） | 2 | **Stratified / Jittered** | 对每个 2D 维度按 `m×m`（`m = √SPP`）分层，层内用哈希抖动；仍为均匀半球 BSDF 采样，路径权重同 Tile 1。体现 PBR 8.3.1。 |
| `T2`（低差异 Halton） | 3 | **Halton (2,3)** | 每对维度使用 Halton 素数基（`2,3`、`5,7`、…），`Φ_b(n)` 采用反位进制展开，并在每像素加 Cranley–Patterson 旋转；均匀半球 BSDF 采样（8.3.2）。 |
| `T3`（Sobol 低差异） | 4 | **Sobol (Gray-code)** | 标准 2D Sobol Gray-code 递推 + 预计算方向数 `V0/V1[0..7]`（`V0` = `0x80000000 >> k`；`V1` = `0x80000000, 0xC0000000, 0xA0000000, 0xF0000000, 0x88000000, 0xCC000000, 0xAA000000, 0xFF000000`）；`g = n ^ (n>>1)`，对 `g` 置位方向数做 XOR，24-bit 小数转 float，再按像素加 CP 旋转。均匀半球 BSDF 采样（8.3.2）。 |
| `T4`（Hammersley 低差异） | 5 | **Hammersley** | `(i/N, radicalInverseBase2(i))`（`i = 0..SPP-1`）+ 每像素 CP 旋转；均匀半球 BSDF 采样（8.3.2）。 |
| `T5`（余弦加权半球） | 6 | **Cosine Hemisphere** | 漫反射顶点按余弦加权半球采样（`r = √u1, z = √(1-u1)`，`pdf = cosθ/π`，权重直接为 `albedo`）；纯 BSDF 路径追踪。金龙使用自身余弦幂次反射瓣采样。 |
| `T6`（面光源 NEE） | 7 | **Area Light NEE** | 每个着色顶点显式均匀采样面积光源（`pdf_ω = (1/A)·d²/cosθ_L`），遮挡射线检查可见性，用漫反射 BRDF 或高光反射瓣求值；间接光用余弦加权 / 高光瓣 BSDF 继续路径，BSDF 射线命中光源时不重复计入。 |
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

- 采用经典的 **Gray-code Sobol** 生成：`g = n ^ (n >> 1)`，坐标是 `g` 置位对应方向数的异或和；n=0 为原点，n=1..63 构成 64 点低差异集。
- 方向数 `V1[0..7]` 与 SciPy `scipy.stats.qmc.Sobol(2, scramble=False)` 前 64 点逐一核对，最大坐标误差 **0.0**（CPU 侧用同一公式对比验证）。
- `sampSample2D` 在 Sobol 点集上对每个像素/每个维度对加 `sampRandom` 的 Cranley–Patterson 旋转（`fract(v + rotation)`），保持低差异性质并消除不同像素间的规则复制；`Space` 改变 seed 即改变旋转量。
- 每个 2D 维度对（每次 bounce）复用 2D Sobol 方向数并施加独立 CP 旋转；对 64 SPP 以内有效（`n < 128`）。
- Hammersley 使用 `v = sampRadicalInverse(sampleIdx, 2)`（与 Halton 共享反位进制函数）。

公共实现细节：

- 每像素 / 每样本使用 PCG 风格整数哈希 `sampHash` + `sampRandom`，seed 来自 `pc.roughness`，`Space` 改变 seed；所有 tile 使用相同 SPP 与同一固定相机，因此结果可以直接横向比较。
- 金龙的反射算子：在理想镜面方向周围按余弦幂次分布采样，`pdf = (p+1)/(2π)·cos^pθ`（`p = 36`）；BSDF 采样权重 `F0`，NEE 求值使用 `f·cos = F0·pdf`，使 BSDF 与光源采样可在同一套 MIS 权重下组合；金龙遮挡由同一 BVH 处理，阴影射线同样检查龙模型。
- 主循环每次最多 64 个样本（动态循环，避免编译期展开）；`SPP = 1/4/16/64` 对应 1×1 / 2×2 / 4×4 / 8×8 分层。

## 画面布局

- 4×2 网格：每格顶部 7.5% 为深色标题条（shader 内混合），显示采样类型与策略名；格子间有深色分隔线。
- 屏幕底部 8.5% 为半透明深色 HUD 条（`MATERIAL_UNLIT | MATERIAL_OVERLAY`），显示标题、当前 SPP/seed/采样类型与操作提示；单独查看时顶部标题显示当前策略与详细说明。
- tile 内相机投影使用 tile 宽高比，所有 tile 内容与透视完全一致；相机距离针对 4×2 竖长 tile 调整为 `z=3.60`，房间充满画面且金龙、面光源与墙面色溢完整可见。
- 全部文字使用引擎 GDI 文字渲染；共 11 条 overlay（8 个 tile 标签 + 3 行 HUD），低于 12 条上限。

## 渲染接入与热重载

- `engine/include/framework/AppApi.h`：新增 `MATERIAL_PBR_SAMPLING_SCENE = 1u << 14`，**ABI 版本保持 v7**，未改变任何结构体布局。
- `shaders/scene.frag`：新增常量 `MATERIAL_PBR_SAMPLING_SCENE = 16384`，在 `main()` 的材质分支最前判断：
  - `pc.baseColor.a` = SPP（1..64）
  - `pc.specular` = 视图模式（0 = 4×2 总览，1..8 = 单独策略）
  - `pc.roughness` = 采样 seed
- `shaders/sampling_scene.glsl`：房间解析求交、斯坦福龙 BVH 数据纹理遍历（`sampBvhTexel` / `sampIntersectDragon`）、RNG / 分层 / Halton / Sobol / Hammersley、半球 / 余弦 / 高光瓣采样、NEE/MIS 路径积分器与 `samplingShadeScene()`。
- `projects/pbr_sampling/src/App.cpp`：初始化时通过 `EngineApi::createDynamicTexture2D` 上传 512×512 RGBA8 龙 BVH 数据纹理并赋给全屏 quad 的 `textureId`（即 scene-set `uTexture`）；模型加载或打包失败时记录错误并退出初始化。
- `ShaderCompiler` 新增 `.glsl` include 监听：修改 `sampling_scene.glsl`（或既有 `atmosphere_common.glsl`）会触发所有 shader 阶段重编译，`F5` 仍可强制全量重编译；失败时保留旧管线。
- `projects/projects.manifest` 新增 `pbr_sampling|PBR Sampling (Chapter 8)`；`CMakeLists` 使用现有 `fw_add_scene_project` 自动注册 DLL；发布包自动生成 `start-pbr_sampling.cmd`。

## 截图

| 64 SPP 4×2 总览（文档主图） | 4 SPP 低采样噪声对比 |
| --- | --- |
| ![pbr sampling](../../docs/pbr_sampling.png) | ![pbr sampling 4 spp](../../docs/pbr_sampling_4spp.jpg) |

| 单独查看：Sobol (Gray-code) 64 SPP | 单独查看：MIS (Balance Heuristic) 64 SPP |
| --- | --- |
| ![pbr sampling Sobol solo](../../docs/pbr_sampling_solo_sobol.jpg) | ![pbr sampling MIS solo](../../docs/pbr_sampling_solo_mis.jpg) |

- `docs/pbr_sampling.png`：64 SPP 4×2 总览（1280×800，Release）——上排 T0 Uniform / T1 Stratified / T2 Halton / T3 Sobol，下排 T4 Hammersley / T5 Cosine / T6 NEE / T7 MIS；可看到 Tile 1–6 的 Monte Carlo 噪声/分层/低差异分布差异，以及 Tile 7 NEE / Tile 8 MIS 的干净软阴影、色溢与金龙反射高光。
- `docs/pbr_sampling_4spp.jpg`：4 SPP 低采样对比——暴力采样策略明显颗粒化，NEE/MIS 已较平滑。
- `docs/pbr_sampling_solo_sobol.jpg`：单独查看 Sobol 64 SPP 全分辨率画面（标题显示 `采样类型 T3 Sobol 低差异`）。
- `docs/pbr_sampling_solo_mis.jpg`：单独查看 MIS 64 SPP 全分辨率画面。

## 性能与验证

实测环境：Release、1280×800、Intel Iris Xe Graphics（集成显卡）、关闭 VSync、4×2 总览、从 App 初始化完成到最后一帧计时（含每帧 BVH 光线追踪）：

| SPP | 帧数 | 耗时 | FPS |
| ---: | ---: | ---: | ---: |
| 1 | 120 | 4.33 s | **≈ 27.7 FPS** |
| 16（默认） | 30 | 14.49 s | **≈ 2.1 FPS** |
| 64（文档截图） | 10 | 24.56 s | **≈ 0.4 FPS** |

- 斯坦福龙三角网格 + BVH 遍历相比解析球体显著增加每光线成本；在集成显卡上实时交互建议使用 1 / 4 SPP（`N` 切换），64 SPP 适合静帧/截图；独立显卡会明显更快。
- 首次启动包含 shader/pipeline 驱动编译：Intel Iris Xe 上 `scene.frag` 冷编译（8 个 scene 管线）实测约 3–4 分钟，随后驱动缓存命中启动约 9 秒；修改 scene / sampling shader 会再次触发冷编译。
- Debug validation（Khronos validation，640×400，2 帧）覆盖：4×2 总览 SPP 1/4/16/64、单独查看 1–8（各 64 SPP，含 Sobol / Hammersley / NEE / MIS），共 12 组配置 **0 条 VUID / Validation Error**。
- Sobol 正确性：GPU 方向数与 SciPy 无加扰 2D Sobol 前 64 点完全一致（最大坐标误差 0.0）；CP 旋转后保持每像素低差异集。
- 收敛性抽查：单独查看 64 SPP 的 NEE 与 MIS 两幅 1280×800 图像，去除顶部标题条与底部 HUD 后平均绝对像素差 **约 0.0052**（约 0.52%，p95 ≈ 0.0235），RGB 均值分别约 `(0.233, 0.225, 0.210)` 与 `(0.234, 0.226, 0.210)`，说明两种重要性采样/MIS 估计一致。
- 4 SPP 总览中 T0–T5 噪声明显、T6/T7 已平滑；64 SPP 总览中 T1 分层 / T2 Halton / T3 Sobol / T4 Hammersley 比 T0 均匀随机更平滑，T7 MIS 在金龙高光、轮廓与间接光上最干净。

## 相关文件

- `projects/pbr_sampling/src/App.cpp`
- `projects/pbr_sampling/CMakeLists.txt`
- `projects/pbr_sampling/README.md`
- `shaders/sampling_scene.glsl`
- `shaders/scene.frag`（`MATERIAL_PBR_SAMPLING_SCENE` 分支与 `#include "sampling_scene.glsl"`）
- `engine/include/framework/AppApi.h`（`MATERIAL_PBR_SAMPLING_SCENE`、字段映射说明）
- `engine/src/ShaderCompiler.{h,cpp}`（`.glsl` include 热重载监听）
