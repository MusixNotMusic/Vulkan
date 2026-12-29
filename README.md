# Vulkan Multi-Project · Solar System · Volumetric Clouds · RDR2-Style Clouds · PBR / DSDF / BVH Ray Tracing

原生 **Win32 + Vulkan 1.3** 的多项目实时渲染演示与混合热重载框架：共享 `engine_core`、`shaders/` 与 `assets/`，每个场景编译为独立 DLL（或独立 exe），由统一 runner 加载并支持 Shader / C++ 热重载。

> **文档入口**：本 README 只保留总览、快速开始与项目索引；每个项目的玩法、控制、原理、性能、截图与验证详见各自 **`projects/<id>/README.md`**；框架、渲染管线、App ABI、热更新、命令行、打包与排错详见 **[`docs/framework.md`](docs/framework.md)**。

## 项目预览

| 太阳系 | 鲸鱼女孩 PBR | PBR 体积云 |
| --- | --- | --- |
| [![solar system](docs/screenshot.png)](projects/solar_system/README.md) | [![whale girl](docs/whale_girl.png)](projects/whale_girl/README.md) | [![volumetric clouds](docs/volumetric_clouds.png)](projects/volumetric_clouds/README.md) |

| RDR2 风格体积云 + 物理大气 | DSDF 玻璃杯 | BVH 实时光线追踪展厅 |
| --- | --- | --- |
| [![rdr2 clouds](docs/rdr2_clouds.png)](projects/rdr2_clouds/README.md) | [![glass cup](docs/glass_cup.png)](projects/glass_cup/README.md) | [![bvh scene](docs/bvh_scene.png)](projects/bvh_scene/README.md) |

| PBR 第 8 章采样对比（64 SPP） | 4 SPP 噪声对比 | Sobol 单独查看 | MIS 单独查看 |
| --- | --- | --- | --- |
| [![pbr sampling](docs/pbr_sampling.png)](projects/pbr_sampling/README.md) | [![pbr sampling 4 spp](docs/pbr_sampling_4spp.jpg)](projects/pbr_sampling/README.md) | [![pbr sampling Sobol solo](docs/pbr_sampling_solo_sobol.jpg)](projects/pbr_sampling/README.md) | [![pbr sampling MIS solo](docs/pbr_sampling_solo_mis.jpg)](projects/pbr_sampling/README.md) |

## 项目列表

| 项目 ID | 类型 | 内容简介 | 详细文档 |
| --- | --- | --- | --- |
| `solar_system`（默认） | DLL | 太阳 + 8 行星 + 月球、开普勒椭圆轨道、解析软阴影/土星环阴影、文字标注 | [`projects/solar_system/README.md`](projects/solar_system/README.md) |
| `scene_template` | DLL | 最小场景模板：旋转地球纹理方块，演示 App 导出接口与热重载 | [`projects/scene_template/README.md`](projects/scene_template/README.md) |
| `volumetric_clouds` | DLL | WDAS 真实云密度 3D 纹理、Beer-Lambert、HG 相位、太阳步进自阴影 | [`projects/volumetric_clouds/README.md`](projects/volumetric_clouds/README.md) |
| `rdr2_clouds` | DLL | RDR2 风格程序化体积云 + CPU 双层天气模拟 + Hillaire EGSR 2020 物理大气与物理 LUT 空气透视 | [`projects/rdr2_clouds/README.md`](projects/rdr2_clouds/README.md) |
| `rdr2_clouds_v2` | DLL | RDR2 云 v2：半分辨率时域重投影 + 历史累积、线性 HDR、高层卷云、调试视图 | [`projects/rdr2_clouds_v2/README.md`](projects/rdr2_clouds_v2/README.md) |
| `stanford_dragon` | DLL | 斯坦福龙 PBR：BRDF 反射 + BTDF 透射/厚度衰减/色散 + BSSRDF 次表面散射 | [`projects/stanford_dragon/README.md`](projects/stanford_dragon/README.md) |
| `water_pool` | DLL | 石材甲板泳池：BRDF 水面反射 + BTDF 折射/马赛克/焦散 + BSSRDF 体积散射，可穿越水面 | [`projects/water_pool/README.md`](projects/water_pool/README.md) |
| `glass_cup` | DLL | DSDF 狄拉克δ分布玻璃杯：胡桃木桌、白墙与单扇窗、平行阳光光斑/杯影/焦散、棋盘瓷砖地面 | [`projects/glass_cup/README.md`](projects/glass_cup/README.md) |
| `bvh_scene` | DLL | BVH 实时光追展厅：运行时 SAH BVH + 可切换 DDA/Octree/VDB/SDF 对比加速结构、152 图元/31 材质/6 光源、NEE 软阴影、反射/折射/全反射 | [`projects/bvh_scene/README.md`](projects/bvh_scene/README.md) |
| `pbr_sampling` | DLL | PBR Book 第 8 章单场景采样对比：同一 Cornell 房间/相机/预算下 4×2 并排渲染 Uniform / Stratified / Halton / Sobol / Hammersley / Cosine / NEE / MIS 八种策略（含采样类型字段 T0–T7、solo 视图与 1–64 SPP） | [`projects/pbr_sampling/README.md`](projects/pbr_sampling/README.md) |
| `whale_girl` | DLL | 鲸鱼女孩 PBR 棋盘舞台：151k 三角形蒙皮模型、63 骨骼、228 帧动作、骨架叠加 | [`projects/whale_girl/README.md`](projects/whale_girl/README.md) |

所有场景项目注册在 [`projects/projects.manifest`](projects/projects.manifest)；截图统一位于 [`docs/`](docs/)，各项目 README 内嵌了对应截图。

## 框架特性

- **混合多项目架构**：`engine_core` 静态库 + 场景 DLL + 独立 exe；`--project <id>` 选择项目，`--list-projects` 查看全部。
- **Shader 热重载 + C++ 场景 DLL 热重载**：保存代码/着色器不重启窗口；编译失败保留上一份可用管线/DLL。
- **Vulkan 1.3 自包含渲染器**：dynamic rendering、2 frames in flight、4× MSAA、ACES tone mapping、WIC 2D/3D/H2D1/动态纹理、GDI 中文文字与碰撞避让；无 GLFW/GLM/stb/ImGui 依赖。
- **现代渲染专题**：GGX PBR 与法线贴图、体积云与物理大气、BRDF/BTDF/BSSRDF、DSDF 多界面玻璃光线追踪、SAH BVH 与 DDA/Octree/VDB/SDF 对比加速结构实时光线追踪、PBR Book 第 8 章单场景多采样策略（含 Halton/Sobol/Hammersley 低差异序列）实时对比。
- **完整工程链**：CMake/Ninja、Debug validation、Release 打包脚本（含运行库、`vulkan-1.dll`、`glslc.exe` 与全部场景资源）。
- **可复现资源**：程序化生成脚本 + 第三方资产署名与许可证清单。

## 环境要求

| 依赖 | 要求 |
| --- | --- |
| 系统 | Windows 10 / 11 x64 |
| 编译器 | Visual Studio 2022，安装 “使用 C++ 的桌面开发” |
| 构建 | CMake ≥ 3.24、Ninja |
| Vulkan | Vulkan SDK ≥ 1.3（自带 `glslc`），设置 `VULKAN_SDK` |
| GPU | Vulkan 1.3 + dynamic rendering；推荐支持 4× MSAA |
| Shell | PowerShell 5.1+ / CMD；或 Git for Windows 的 Git Bash（`./dev.sh`） |

验证环境：Vulkan SDK 1.4.321.1、MSVC 19.38、NVIDIA GTX 1650 / 576.52。

## 快速开始

```powershell
# 热重载开发（默认 solar_system）
.\dev.cmd
.\dev.cmd -Project solar_system
.\dev.cmd -Project scene_template
.\dev.cmd -Project volumetric_clouds
.\dev.cmd -Project rdr2_clouds
.\dev.cmd -Project rdr2_clouds_v2
.\dev.cmd -Project whale_girl
.\dev.cmd -Project stanford_dragon
.\dev.cmd -Project water_pool
.\dev.cmd -Project glass_cup
.\dev.cmd -Project bvh_scene
.\dev.cmd -Project pbr_sampling
```

```powershell
# 构建（默认 Debug）/ Release / 构建并运行
.\build.cmd
.\build.cmd -Run
.\build.cmd -Run --project bvh_scene
.\tools\build.ps1 -Config release -Run --project bvh_scene

# 直接运行已构建产物
.\build\debug\bin\VulkanFramework.exe --project bvh_scene

# 查看全部已注册项目
.\build\debug\bin\VulkanFramework.exe --list-projects
```

Git Bash：

```bash
./dev.sh --project scene_template
./build.sh -Config release
./run.sh --frames 60
```

`dev.cmd -Project <id>` 会定位 Visual Studio 环境、configure/build、启动 runner 并监听 `projects/<id>/src`，保存后自动重编 DLL 并热切换。生成产物位于 `build/debug/bin/`（`VulkanFramework.exe`、`<id>.dll`、`shaders/`、`assets/`）。

## 多项目架构与开发

- 场景 DLL 入口：`fwAppInfo` / `fwAppInit` / `fwAppFrame` / `fwAppShutdown`（C ABI，`FW_APP_ABI_VERSION = 7`）。
- 新增场景项目：创建 `projects/<id>/src/App.cpp`、`CMakeLists.txt`（`fw_add_scene_project(<id> src/App.cpp)`）并在 `projects/projects.manifest` 增加 `<id>|Display Name`；项目详细文档放在 `projects/<id>/README.md`。
- 独立 exe：可通过 `EngineOptions::builtinApp` / `fw::AppEntryPoints` 直接链接 `engine_core` 构建，详见 [`docs/framework.md`](docs/framework.md#新增一个独立-exe-项目)。
- 完整架构说明、App API / 材质 flags / 体积云与 PBR 字段、渲染管线、纹理格式、热更新边界与扩展示例：[`docs/framework.md`](docs/framework.md)。

## 常用命令行

```powershell
VulkanFramework.exe --project <id>           # 选择场景项目（默认 solar_system）
VulkanFramework.exe --list-projects          # 列出 projects/projects.manifest 中的项目
VulkanFramework.exe --project bvh_scene --frames 6 --vsync off --width 1280 --height 800 --screenshot out.tga
VulkanFramework.exe --project glass_cup --shader-dir .\shaders --assets .\assets
VulkanFramework.exe --help                   # 全部参数
```

完整参数、`--app`、`--no-validation` 等见 [`docs/framework.md#命令行`](docs/framework.md#命令行)。

## 打包发布

```powershell
.\package.cmd                 # 或 ./package.sh
```

输出 `dist/VulkanSolarSystem-win64/` 与 `dist/VulkanSolarSystem-win64.zip`（含 Release runner、全部场景 DLL、`shaders/`、`assets/`、`glslc.exe`、`vulkan-1.dll`、VC++ 运行库、`start*.cmd` 与署名文件）。完整说明见 [`docs/framework.md#打包发布`](docs/framework.md#打包发布)。

## 文档索引

| 文档 | 内容 |
| --- | --- |
| [`docs/framework.md`](docs/framework.md) | 多项目架构、环境与构建、资源许可、目录结构、渲染管线、热更新、App 接口（ABI v7）、扩展建议、命令行、打包、FAQ、验证、完整 Credits |
| [`projects/<id>/README.md`](projects/solar_system/README.md) | 每个场景的启动/控制/实现原理/性能/截图/验证/相关文件（见上方项目列表） |
| [`packaging/THIRD_PARTY_NOTICES.txt`](packaging/THIRD_PARTY_NOTICES.txt) | 发布包完整第三方许可证与署名 |
| [`assets/textures/ATTRIBUTION.md`](assets/textures/ATTRIBUTION.md) 等 | 各资源目录的来源与修改说明 |

## 资源与许可摘要

- **太阳系纹理**：Solar System Scope / INOVE — **CC BY 4.0**（详见 `assets/textures/ATTRIBUTION.md`）。
- **WDAS 体积云密度**：**Walt Disney Animation Studios Cloud Data Set** © 2017 Disney Enterprises, Inc. — **CC BY-SA 3.0**；参考照片 Kevin Udy — **CC BY-SA 3.0**（详见 `assets/disney_cloud/ATTRIBUTION.md`）。
- **鲸鱼女孩（大肥鱼 v2）**：[azwosile/DeepSeek-whale-girl-3D](https://github.com/azwosile/DeepSeek-whale-girl-3D) — 角色模型/贴图/动作 **CC BY-NC-SA 4.0**（仅限非商用，相同方式共享；源仓库代码 MIT）；舞台资源程序化 CC0（详见 `assets/whale_girl/ATTRIBUTION.md`）。
- **RDR2 云与物理大气**：运行时天气模拟、3D 噪声与大气 LUT 均为原创/程序化生成（**CC0**），无游戏素材；实现思路参考 SIGGRAPH 2019 与 EGSR 2020 论文，与 Rockstar / Take-Two / Epic Games 无关。
- **斯坦福龙 / 泳池 / 玻璃杯 / BVH 展厅 / PBR 采样对比**：模型与资源署名见 `assets/stanford_dragon/ATTRIBUTION.md`、`assets/water_pool/ATTRIBUTION.md`、`assets/glass_cup/ATTRIBUTION.md`；程序化与原创实现采用 **CC0**。
- 其余项目（场景模板、BVH 展厅等）的几何与着色器为仓库原创实现，无第三方模型或贴图。

完整署名、许可证链接与修改说明见 [`docs/framework.md#credits`](docs/framework.md#credits) 与 [`packaging/THIRD_PARTY_NOTICES.txt`](packaging/THIRD_PARTY_NOTICES.txt)。
