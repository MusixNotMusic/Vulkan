# 框架与开发文档（Vulkan Multi-Project Framework）

本文档汇总多项目框架、构建与运行、渲染管线、App C ABI（v7）、热重载、命令行、打包发布、排错与完整署名。各场景的玩法、场景细节、性能与截图见各自项目目录下的 README：

| 项目 | 详细文档 |
| --- | --- |
| 太阳系 `solar_system` | [`projects/solar_system/README.md`](../projects/solar_system/README.md) |
| 场景模板 `scene_template` | [`projects/scene_template/README.md`](../projects/scene_template/README.md) |
| PBR 体积云 `volumetric_clouds` | [`projects/volumetric_clouds/README.md`](../projects/volumetric_clouds/README.md) |
| RDR2 云 + 物理大气 `rdr2_clouds` | [`projects/rdr2_clouds/README.md`](../projects/rdr2_clouds/README.md) |
| RDR2 云 v2 `rdr2_clouds_v2` | [`projects/rdr2_clouds_v2/README.md`](../projects/rdr2_clouds_v2/README.md) |
| 斯坦福龙 PBR `stanford_dragon` | [`projects/stanford_dragon/README.md`](../projects/stanford_dragon/README.md) |
| 泳池水体 PBR `water_pool` | [`projects/water_pool/README.md`](../projects/water_pool/README.md) |
| DSDF 玻璃杯 `glass_cup` | [`projects/glass_cup/README.md`](../projects/glass_cup/README.md) |
| BVH 实时光追展厅 `bvh_scene` | [`projects/bvh_scene/README.md`](../projects/bvh_scene/README.md) |
| PBR 第 8 章采样对比 `pbr_sampling` | [`projects/pbr_sampling/README.md`](../projects/pbr_sampling/README.md) |
| PBRT 第 10 章射线微分 `ray_differentials` | [`projects/ray_differentials/README.md`](../projects/ray_differentials/README.md) |
| PBRT 第 10 章纹理坐标生成 `texture_mapping` | [`projects/texture_mapping/README.md`](../projects/texture_mapping/README.md) |
| PBRT 第 10.4 节图像纹理 `image_texture` | [`projects/image_texture/README.md`](../projects/image_texture/README.md) |
| PBRT 第 10.5.4 节 Bump 地砖大厅 `bump_floor` | [`projects/bump_floor/README.md`](../projects/bump_floor/README.md) |
| PBRT 第 11.1 节体积散射 `dragon_fog` | [`projects/dragon_fog/README.md`](../projects/dragon_fog/README.md) |
| 鲸鱼女孩 PBR `whale_girl` | [`projects/whale_girl/README.md`](../projects/whale_girl/README.md) |

## 多项目架构

- 共享 `engine_core` 静态库（窗口、Vulkan、纹理、文字、渲染、热重载）、`shaders/` 与 `assets/`。
- 场景项目编译为独立 DLL（`solar_system.dll`、`scene_template.dll`、`volumetric_clouds.dll`、`rdr2_clouds.dll`、`rdr2_clouds_v2.dll`、`whale_girl.dll`、`stanford_dragon.dll`、`water_pool.dll`、`glass_cup.dll`、`bvh_scene.dll`、`pbr_sampling.dll`、`ray_differentials.dll`、`texture_mapping.dll`、`image_texture.dll`、`bump_floor.dll`、`dragon_fog.dll`），由统一 runner（`VulkanFramework.exe --project <id>`）选择并热重载。
- 引擎同时支持通过 `EngineOptions::builtinApp` / `fw::AppEntryPoints` 将场景代码直接链接进独立 exe（不走 DLL 与热重载）。
- 新项目只需增加源码、`CMakeLists.txt` 和 `projects/projects.manifest` 条目，不需要改引擎。
- Debug 默认启用 Khronos validation。

### 启动不同项目

```powershell
# 默认项目
VulkanFramework.exe

# 列出全部已注册项目（id / 名称 / DLL）
VulkanFramework.exe --list-projects

# 运行指定项目
VulkanFramework.exe --project solar_system
VulkanFramework.exe --project scene_template
VulkanFramework.exe --project volumetric_clouds
VulkanFramework.exe --project rdr2_clouds
VulkanFramework.exe --project rdr2_clouds_v2
VulkanFramework.exe --project whale_girl
VulkanFramework.exe --project stanford_dragon
VulkanFramework.exe --project water_pool
VulkanFramework.exe --project glass_cup
VulkanFramework.exe --project bvh_scene
VulkanFramework.exe --project pbr_sampling
VulkanFramework.exe --project ray_differentials
VulkanFramework.exe --project texture_mapping
VulkanFramework.exe --project image_texture
VulkanFramework.exe --project bump_floor
VulkanFramework.exe --project dragon_fog
```

场景项目注册在 `projects/projects.manifest`：

```
solar_system|Solar System
scene_template|Scene Template
volumetric_clouds|Volumetric Clouds
whale_girl|Whale Girl PBR Stage
rdr2_clouds|Atmospheric Clouds (RDR2-Style)
rdr2_clouds_v2|Atmospheric Clouds v2 (RDR2-Style, Temporal)
stanford_dragon|Stanford Dragon BRDF/BTDF PBR
water_pool|Water Pool BRDF/BTDF/BSSRDF PBR
glass_cup|DSDF Glass Cup (Dirac Delta BRDF/BTDF)
bvh_scene|BVH Ray-Traced Gallery (Lights / Multi-Object)
pbr_sampling|PBR Sampling (Chapter 8)
ray_differentials|Ray Differentials (PBRT Ch.10)
texture_mapping|Texture Mapping (PBRT Ch.10)
image_texture|Image Texture (PBRT Ch.10.4)
bump_floor|Bump Floor (PBRT Ch.10.5.4)
dragon_fog|Dragon Fog (PBRT Ch.11 Volumetric)
```

第一项是默认项目。项目 DLL 与 runner 放在同一目录，通过 `--project <id>` 加载；也可以 `--app <path>` 直接指定 DLL。

### 新增一个场景项目

1. 创建 `projects/<id>/src/App.cpp`，实现 `fwAppInfo` / `fwAppInit` / `fwAppFrame` / `fwAppShutdown`。
2. 创建 `projects/<id>/CMakeLists.txt`：
   ```cmake
   fw_add_scene_project(<id>
       src/App.cpp
   )
   ```
3. 在 `projects/projects.manifest` 增加一行：
   ```
   <id>|Display Name
   ```
4. 重新 configure/build（`build.cmd` 会自动重新运行 CMake）。
5. 启动：`VulkanFramework.exe --project <id>`。
6. 热重载：`.\dev.cmd -Project <id>` 或 `./dev.sh --project <id>`。
7. 项目详细文档放在 `projects/<id>/README.md`。

项目之间共享 `engine_core`、`shaders/`、`assets/` 和渲染器；如果需要完全不同的渲染管线，可创建独立 exe 并链接 `engine_core`。

### 新增一个独立 exe 项目

1. 创建 `projects/<name>/main.cpp`，定义场景函数并组装：
   ```cpp
   const fw::AppEntryPoints entry = {
       &appInfo, &appInit, &appFrame, &appShutdown,
   };
   EngineOptions options;
   options.builtinApp = &entry;
   Engine engine;
   engine.init(options);
   engine.run();
   ```
2. 创建 `projects/<name>/CMakeLists.txt`：
   ```cmake
   add_executable(<Name> main.cpp)
   target_link_libraries(<Name> PRIVATE engine_core)
   fw_stage_runtime(<Name>)
   ```
3. 在顶层 `CMakeLists.txt` 增加 `add_subdirectory(projects/<name>)`。
4. 重新 configure/build 后运行 `<Name>.exe`。

独立 exe 可以直接使用 `engine_core` 的高层 Engine/Renderer，也可以只使用底层 `VulkanContext`、`Window`、`TextureCache` 等类编写自己的渲染器（需要自行管理管线）。

### 项目类型

| 类型 | 产物 | 适合 |
| --- | --- | --- |
| 场景 DLL | `<id>.dll` | 复用当前场景渲染器、热重载、快速迭代 |
| 独立 exe | `<Name>.exe` | 自定义渲染管线/入口，或工具程序 |

### 通用热键

| 输入 | 功能 |
| --- | --- |
| `Esc` | 退出 |
| `F5` | 强制重新编译全部 shader 并重建管线 |
| `F6` | 强制重新加载当前场景项目 DLL（独立 exe 无效果） |

其余各项目控制见对应 `projects/<id>/README.md`。太阳系 HUD 显示当前聚焦天体的真实数据；标题栏显示 App 名称、GPU、FPS、热重载次数。

## 环境要求与构建

| 依赖 | 要求 |
| --- | --- |
| 系统 | Windows 10 / 11 x64 |
| 编译器 | Visual Studio 2022，安装 “使用 C++ 的桌面开发” |
| 构建 | CMake ≥ 3.24、Ninja |
| Vulkan | Vulkan SDK ≥ 1.3（自带 `glslc`），设置 `VULKAN_SDK` |
| GPU | Vulkan 1.3 + dynamic rendering；推荐支持 4× MSAA |
| Shell | PowerShell 5.1+ / CMD；或 Git for Windows 的 Git Bash（`./dev.sh`） |

验证环境：Vulkan SDK 1.4.321.1、MSVC 19.38、NVIDIA GTX 1650 / 576.52。

只构建 / 手动运行：

```powershell
.\build.cmd
.\build.cmd -Run
.\build.cmd -Run --project scene_template
.\tools\build.ps1 -Config release -Run
```

生成：

```
build/debug/bin/VulkanFramework.exe
build/debug/bin/solar_system.dll
build/debug/bin/scene_template.dll
build/debug/bin/volumetric_clouds.dll
build/debug/bin/rdr2_clouds.dll
build/debug/bin/rdr2_clouds_v2.dll
build/debug/bin/whale_girl.dll
build/debug/bin/stanford_dragon.dll
build/debug/bin/water_pool.dll
build/debug/bin/glass_cup.dll
build/debug/bin/bvh_scene.dll
build/debug/bin/pbr_sampling.dll
build/debug/bin/ray_differentials.dll
build/debug/bin/texture_mapping.dll
build/debug/bin/image_texture.dll
build/debug/bin/bump_floor.dll
build/debug/bin/dragon_fog.dll
build/debug/bin/shaders/
build/debug/bin/assets/textures/
build/debug/bin/shader_cache/
```

`dev.cmd` 会：

1. 自动定位 Visual Studio 环境并 configure/build；
2. 启动 runner，并传入 `--project <id>`；
3. 监听 `projects/<id>/src`，保存 `App.cpp` 后自动编译对应的项目 DLL；引擎约 1 秒内热切换；
4. 关闭窗口后停止监听。

> PowerShell 执行策略受限时使用 `dev.cmd` / `build.cmd`，已带 `-ExecutionPolicy Bypass`。

如果习惯 Visual Studio，可直接“打开文件夹”（VS 的 CMake 集成），或：

```powershell
cmake -S . -B build/vs -G "Visual Studio 17 2022" -A x64
cmake --build build/vs --config Debug
```

### Git Bash / MSYS2

```bash
./dev.sh                                  # 默认 solar_system
./dev.sh --project scene_template         # 第二个场景项目
./dev.sh --project scene_template --frames 180
./build.sh                                # Debug 构建（全部项目）
./run.sh                                  # 构建并运行默认项目
./build.sh -Config release
./build/debug/bin/VulkanFramework.exe --project solar_system --frames 180
```

这些脚本只是用 `cygpath` 转换路径后调用现有 PowerShell 工具链，无需额外安装依赖（Git for Windows 自带 `powershell.exe` 和 `cygpath`）。

> 如果从压缩包/非 git 方式复制后提示 `Permission denied`：`chmod +x dev.sh build.sh run.sh`，或用 `bash dev.sh` 启动。

## 纹理、资源与版权

纹理位于 `assets/textures/`，体积云密度数据位于 `assets/disney_cloud/`，鲸鱼女孩模型与 PBR 贴图位于 `assets/whale_girl/`，其余项目资源位于各自 `assets/<project>/`。完整许可证说明同时见 `packaging/THIRD_PARTY_NOTICES.txt` 与各 `assets/*/ATTRIBUTION.md`。

**太阳系** — 来源 **Solar System Scope**：

- https://www.solarsystemscope.com/textures/
- 作者：INOVE / Solar System Scope
- 许可证：**CC BY 4.0**（https://creativecommons.org/licenses/by/4.0/）
- 完整文件列表与说明：`assets/textures/ATTRIBUTION.md`

**WDAS Cloud 体积云**：

- `assets/disney_cloud/wdas_cloud_eighth_density.r8v` — 由 WDAS Cloud Data Set 的 `wdas_cloud_eighth.vdb` 转换的 250×170×307 R8 三维密度纹理（12.44 MiB）。原数据 **© 2017 Disney Enterprises, Inc.**，**CC BY-SA 3.0**（https://creativecommons.org/licenses/by-sa/3.0/）；参考照片 **Kevin Udy**，Colorado Clouds Blog（https://coclouds.com/436/cumulus/2012-07-26/），同为 **CC BY-SA 3.0**。
- 来源仓库：https://github.com/datalad-datasets/disneyanimation-cloud ；官方归档：https://assets.disneyanimation.com/wdas_cloud.zip （`wdas_cloud/README.txt`）。
- 修改说明：仅提取 `density` 网格、裁剪到 active voxel 包围盒并做 `sqrt` 8-bit 编码（`V3D1` 头）；适配后的体积文件按相同 CC BY-SA 3.0 许可分发。完整署名与许可链接：`assets/disney_cloud/ATTRIBUTION.md`。
- 天空背景、辐射传输着色器（含内/外散射独立系数、内部 Emission 体积发光核心与云体内部散射照明）与 HUD 为本项目原创实现（`shaders/cloud.frag`、`projects/volumetric_clouds/src/App.cpp`），CC0。

**RDR2 风格体积云 + 物理大气** — 运行时云层形态与 2D 天气图由 `projects/rdr2_clouds/src/WeatherSimulation.{h,cpp}` 在 CPU 上实时演化（双层气压/风/水汽/云水反馈模拟，128×128 RGBA8 ping-pong 动态纹理 + GPU mip 链），`assets/rdr2_clouds/{shape_noise.v4d, detail_noise.v4d}` 由 `tools/generate_rdr2_cloud_assets.py` 程序化生成（NumPy 周期 Perlin / Worley，CC0）；`assets/rdr2_clouds/weather.png` / `weather_preview.jpg` 保留为同一脚本生成的静态程序化参考/基线（运行时不再加载）；`assets/rdr2_clouds/atmosphere_lut.h2d` 由 `tools/generate_atmosphere_luts.py` 按 EGSR 2020 论文的 Earth 大气参数生成（透射率 / 多次散射 LUT，CC0），均不含任何游戏素材或第三方数据；实现思路参考 SIGGRAPH 2019 演讲 *Creating the Atmospheric World of Red Dead Redemption 2: A Complete and Integrated Solution*（F. Bauer, Rockstar Games）与 EGSR 2020 论文 *A Scalable and Production Ready Sky and Atmosphere Rendering Technique*（S. Hillaire），与 Rockstar / Take-Two / Epic Games 无关。

**鲸鱼女孩（大肥鱼 v2）** — 来源 [azwosile/DeepSeek-whale-girl-3D](https://github.com/azwosile/DeepSeek-whale-girl-3D)：

- `assets/whale_girl/fish2.model` — 由 `大肥鱼第二版/装配/FISH2_rig_r002.blend` 导出的蒙皮网格、63 骨骼与 `FISH2_posetest_jog` 动作采样（`tools/export_whale_girl_model.py`）。
- `assets/whale_girl/whale_{body,outfit,parts}_{base,aux}.png` — 由 `FISH2_body_tex_f004.png` 及 `大肥鱼第二版/生成模型/` 的 Tripo PBR 贴图组降采样并打包（`tools/pack_whale_girl_textures.py`）。
- `assets/whale_girl/{checker_base,checker_aux,shadow_blob,studio_sky}.png` — 棋盘舞台的程序化背景资源，由 `tools/generate_whale_girl_backdrop.py` 生成（CC0，无第三方素材）。
- 许可：角色图像、模型、贴图与 Blender 工程采用 **CC BY-NC-SA 4.0**（仅限非商用，相同方式共享；源仓库代码为 MIT）；改编后的模型/贴图按相同许可分发，详见 `assets/whale_girl/ATTRIBUTION.md`。项目名称不代表 DeepSeek、Tripo 或 Blender 官方背书。`whale_girl` 的 HUD 内也会显示署名。

**斯坦福龙** — 模型与贴图来自 Khronos glTF Sample Assets `DragonAttenuation`（Stanford Graphics Library 模型许可 + CC0-1.0；元数据 CC BY 4.0），由 `tools/import_stanford_dragon.py` 离线转换；舞台资源为程序化 CC0。详见 `assets/stanford_dragon/ATTRIBUTION.md`。

**dragon_fog 的经典 Stanford 龙扫描** — 用户提供的 `xyzrgb_dragon.obj`（原始模型：Stanford 3D Scanning Repository，Stanford University Computer Graphics Laboratory，<http://graphics.stanford.edu/data/3Dscanrep/>；引用 Curless & Levoy, SIGGRAPH 1996）由 `tools/import_xyzrgb_dragon.py` 离线转换为 `assets/xyzrgb_dragon/xyzrgb_dragon.model`（移除 123 个未引用顶点、保持原始 Y-up、缩放至 2.20 m、面积加权平滑法线）；`assets/dragon_fog/dragon_sdf.v3d` 由 `tools/build_dragon_sdf.py` 从该模型派生（CC0），`gallery_sky.png` 由 `tools/build_dragon_fog_sky.py` 生成（CC0）。详见 `assets/xyzrgb_dragon/ATTRIBUTION.md` 与 `assets/dragon_fog/ATTRIBUTION.md`。

**泳池水体** — `assets/water_pool/` 下全部纹理由 `tools/generate_water_pool_assets.py` 程序化生成，CC0-1.0；无第三方模型、贴图或游戏素材。详见 `assets/water_pool/ATTRIBUTION.md`。

**玻璃杯 DSDF** — `assets/glass_cup/` 下 `studio_env.png`、`table_wood.png` 由 `tools/generate_glass_cup_assets.py` 程序化生成，CC0；DSDF 多界面光线追踪器、解析玻璃杯/水体/胡桃木桌、白墙/单窗/棋盘瓷砖/窗外庭院为 `shaders/scene.frag` 与 `projects/glass_cup/src/App.cpp` 的原创实现。详见 `assets/glass_cup/ATTRIBUTION.md`。

**BVH 实时光线追踪展厅** — 全部场景几何、材质、光源、SAH BVH 构建、BVH 数据纹理打包与 GPU 光线追踪均为 `projects/bvh_scene/src/App.cpp` 与 `shaders/scene.frag` 的原创运行时实现，不使用任何外部模型或贴图，CC0。

应用 HUD 内也会显示对应来源。需要重新下载/重建资源：

```powershell
.\tools\download_textures.ps1        # 太阳系纹理
python tools\download_disney_cloud.py  # 按 Range 下载 WDAS 选定文件到 build/disney_cloud_src
micromamba run -p build/vdb_env python tools\convert_disney_cloud.py  # 需要 OpenVDB Python，重建 .r8v
# 已存在则跳过；-Force 覆盖
```

`convert_disney_cloud.py` 的转换环境可用 conda-forge 创建：
`micromamba create -p build/vdb_env -c conda-forge python=3.11 openvdb numpy`。

纹理通过 Windows Imaging Component (WIC) 解码，无需 stb_image；sRGB 纹理在 GPU 上生成完整 mipmap 链，远景不会闪烁。体积云 R8 体积文件由引擎校验 `V3D1` 头后上传为 3D 纹理，并在 CPU 端生成完整盒式滤波 mip 链（`TEXTURE_VOLUME`）。

## 目录结构

```
├─ engine/
│  ├─ include/framework/
│  │  ├─ AppApi.h            # 引擎 <-> 场景项目 C ABI + AppEntryPoints
│  │  └─ Math.h              # Vec3 / Mat4（列主序）与 4x4 求逆
│  └─ src/                   # engine_core 静态库
│     ├─ Engine.*            # 主循环、场景项目/内建项目调度、资源目录
│     ├─ Window.*            # Win32 窗口与输入
│     ├─ VulkanContext.*     # device / queue / 内存 / immediate commands
│     ├─ Swapchain.*         # swapchain、深度、MSAA color/depth、重建
│     ├─ Renderer.*          # UBO、纹理、管线、阴影数据、MSAA、文字/场景绘制
│     ├─ TextureCache.*      # WIC 2D 图片 + H2D1 RGBA16F LUT + R8/RGBA8 3D 体积 + 动态 RGBA8 2D 纹理（ping-pong 上传/GPU mip 链）、描述符缓存
│     ├─ TextRenderer.*      # GDI 文字栅格化、标签/HUD 布局、碰撞避让
│     ├─ ImageIO.*           # WIC 解码为 RGBA8
│     ├─ ShaderCompiler.*    # glslc、mtime 轮询、错误回退
│     ├─ HotModule.*         # 项目 DLL 原子热切换
│     └─ FileWatcher.*       # DLL mtime 防抖
├─ runner/main.cpp           # VulkanFramework.exe：--project 选择场景 DLL
├─ projects/
│  ├─ projects.manifest      # 场景项目注册表（id|显示名）
│  ├─ solar_system/          # 太阳系场景 DLL（README.md 为详细文档，下同）
│  ├─ scene_template/        # 第二示例场景 DLL
│  ├─ volumetric_clouds/     # PBR 体积云场景 DLL
│  ├─ rdr2_clouds/           # RDR2 风格程序化体积云 + 双层天气模拟 + EGSR 2020 物理大气场景 DLL（src/App.cpp、src/WeatherSimulation.{h,cpp}）
│  ├─ rdr2_clouds_v2/        # RDR2 体积云 v2：时域重投影 + 半分辨率历史累积 + 线性 HDR 合成 + 调试视图场景 DLL
│  ├─ stanford_dragon/       # 斯坦福龙 PBR：BRDF 反射 + BTDF 折射/厚度衰减/色散场景 DLL
│  ├─ water_pool/            # 泳池水体 PBR：BRDF 反射 + BTDF 折射/焦散/吸收 + BSSRDF 体积散射场景 DLL
│  ├─ glass_cup/             # DSDF 玻璃杯：狄拉克δ反射/折射 + 多界面路径 + 色散/吸收场景 DLL
│  ├─ bvh_scene/             # BVH 实时光线追踪展厅：运行时 SAH BVH + 可切换 DDA/Octree/VDB/SDF 对比加速结构 + 多物体/多光源 + 反射/折射/软阴影场景 DLL
│  ├─ pbr_sampling/          # PBR Book 第 8 章单场景采样对比：4×2 网格 / 单图查看 Uniform、Stratified、Halton、Sobol、Hammersley、Cosine、NEE、MIS 八种策略
│  ├─ ray_differentials/     # PBRT 第 10 章镜面反射与透射射线微分：纹理画廊 + 镜面铬球/电介质玻璃球，ON/OFF/Debug/EWA 对比
│  ├─ texture_mapping/       # PBRT 第 10 章纹理坐标生成：UVMapping / PlanarMapping / SphericalMapping / CylindricalMapping 四个独立场景
│  ├─ image_texture/         # PBRT 第 10.4 节图像纹理：Point / Bilinear / Trilinear / EWA 8× 过滤 + wrap/scale/invert + Footprint Debug + Bump 地砖
│  ├─ bump_floor/            # PBRT 第 10.5.4 节 Bump Mapping 多层地砖大厅：三层平台 + 环带 + 板岩广场、可 360° 环绕相机、柔和阴影、光照/高度/法线视图
│  ├─ dragon_fog/            # PBRT 第 11.1 节体积散射：斯坦福龙 xyzrgb（用户 OBJ 转换）+ 雕花石台 + 聚光灯穿雾（Beer–Lambert 透射、双叶 HG 单次散射、3D SDF 体积软阴影、三材质与三视图）
│  └─ whale_girl/            # 鲸鱼女孩 PBR 棋盘舞台 + 动画骨架场景 DLL
├─ cmake/
│  ├─ ProjectHelpers.cmake   # fw_add_scene_project / fw_stage_runtime
│  └─ ProjectRegistry.h.in   # 生成项目注册头文件
├─ shaders/
│  ├─ scene.vert / scene.frag    # 行星、环、轨道、光照、阴影、ACES；GGX PBR + 法线贴图 + 云密度/云海雾气融合；ABI v7 透射材质 BRDF+BTDF（折射/色散/Beer-Lambert 厚度衰减/棚拍环境与地面追踪）；MATERIAL_PBR_WATER_POOL 水体 PBR+BSSRDF；MATERIAL_PBR_GLASS_DSDF 玻璃杯 DSDF；MATERIAL_PBR_BVH_SCENE BVH 实时光线追踪展厅（`-DBVH_ACCEL_VARIANT=N` 同时编译 `scene_accel1..4.frag` 特化管线：DDA / Octree / VDB / SDF）；MATERIAL_PBR_SAMPLING_SCENE 引入 PBR 第 8 章单场景多采样策略对比；MATERIAL_PBR_TEXMAPPING_SCENE 引入纹理坐标生成四场景；MATERIAL_PBR_IMAGETEX_SCENE 引入 PBRT 10.4 图像纹理过滤；MATERIAL_PBR_BUMPFLOOR_SCENE 引入 PBRT 10.5.4 多层 Bump 地砖大厅；MATERIAL_PBR_DRAGONFOG_SCENE / MATERIAL_PBR_DRAGONFOG_FOG 引入 PBRT 11.1 聚光灯穿雾体积散射场景
│  ├─ sampling_scene.glsl        # PBR Book Ch.8 单场景采样对比路径追踪器（被 scene.frag include：解析检查棋盘画廊/面光源/哑光+金色光泽+镜面三球、PCG 哈希、分层、Halton/Sobol/Hammersley、余弦/高光瓣、NEE、MIS）
│  ├─ raydiff_scene.glsl         # PBRT Ch.10 射线微分：解析纹理画廊、镜面反射/玻璃透射微分传递、textureGrad mip 足迹、On/Off/Footprint Debug/EWA 各向异性筛选
│  ├─ texmapping_scene.glsl      # PBRT Ch.10 纹理坐标生成：UVMapping 六面瓷砖立方体 / PlanarMapping SDF 青花瓷瓶 / SphericalMapping 胡桃木纹球 / CylindricalMapping 八角摩卡壶（拉丝钢 + 手柄/壶嘴/黄铜阀）+ PBR、2×2 超采样与 textureGrad 足迹过滤
│  ├─ image_texture_scene.glsl   # PBRT Ch.10.4 图像纹理：texelFetch 访问 11 级 RGBA mip 链（RGB 颜色 + Alpha 高度），Point / Bilinear / Trilinear / EWA 8× 椭圆高斯过滤、Repeat/Clamp/Black wrap、scale/invert、Ch.10.5.4 前向差分 Bump Mapping 地砖、Footprint Debug 与透视地面/图像球/画框场景
│  ├─ bump_floor_scene.glsl      # PBRT Ch.10.5.4 Bump Mapping 多层地砖大厅：双图集（颜色 + R高度/G缝隙/B粗糙度/A金属度）、三层旋转 OBB 平台 + 环带 + 板岩广场、前向差分法线、4-tap 软阴影、金属度 PBR、光照/高度/法线视图与 2×2 超采样
│  ├─ dragon_fog_scene.glsl      # PBRT Ch.11.1 体积散射：128×68×96 R8 SDF 体积软阴影/自阴影/AO 与相机命中、高度 + 2 层噪声雾密度、双叶 Henyey–Greenstein 相函数、48 步抖动体积光线步进、Beer–Lambert 相机/灯光透射、龙/圆台/黑白棋盘格大理石地面 GGX PBR、三材质与 Final/Scatter/Fog-off 视图
│  ├─ sky.vert / sky.frag        # 星空/天空纹理 + 太阳辉光 + 可调 skyTint 色调
│  ├─ cloud.frag                 # WDAS 体积云：3D 纹理采样、Beer-Lambert、HG 相位、太阳步进、深蓝天空背景；独立内散射 σs / 外散射 σt 系数与内部 Emission 发光核心 + 内部散射照明
│  ├─ rdr2_clouds.frag           # RDR2 风格程序化体积云 + 物理大气（动态天气图 + 云型高度梯度 + 3D 噪声 + 球壳云层 + 棋盘地面 + 物理 LUT 空气透视 + 透射率/天空视图/多次散射 LUT）
│  ├─ sky_view_lut.frag          # 动态物理 Sky-View LUT（192×108 RGBA16F，Rayleigh/Mie/臭氧散射 + 遮挡/透射率）
│  ├─ atmosphere_common.glsl     # 共享大气参数/介质/相位函数/LUT 参数化（Hillaire 2020）
│  ├─ cloud_composite.frag       # 半分辨率云目标的全分辨率地面感知 Catmull-Rom 双三次上采样合成（带符号距离键 alpha）
│  ├─ rdr2_clouds_v2.frag        # RDR2 体积云 v2 原始半分辨率 pass：帧序号抖动 + 线性 HDR + 距离键输出
│  ├─ rdr2_clouds_v2_temporal.frag # v2 时域解析：重投影、历史拒绝、3×3 邻域钳制、累积混合、调试视图
│  ├─ rdr2_clouds_v2_composite.frag # v2 全分辨率合成：Catmull-Rom 上采样 + 曝光/ACES（调试模式旁路）
│  └─ text.vert / text.frag      # 文字 billboard
├─ assets/textures/          # 2K 行星纹理 + ATTRIBUTION.md
├─ assets/disney_cloud/      # WDAS 云密度三维纹理（.r8v）+ ATTRIBUTION.md
├─ assets/rdr2_clouds/       # 程序化云与大气资源：shape_noise.v4d、detail_noise.v4d、atmosphere_lut.h2d、weather.png / weather_preview.jpg 静态参考基线
├─ assets/whale_girl/        # 鲸鱼女孩蒙皮模型 fish2.model + PBR 贴图对 + 棋盘/天空/阴影程序化资源 + ATTRIBUTION.md
├─ assets/stanford_dragon/   # 斯坦福龙 DragonAttenuation（stanford_dragon 项目用）：dragon.model (DRG1) + 厚度/表面贴图 + 舞台资源 + ATTRIBUTION.md
├─ assets/xyzrgb_dragon/     # 用户提供的 xyzrgb_dragon.obj 转换的 DRG1 模型（dragon_fog 项目用，124,943 顶点 / 249,882 三角形）+ ATTRIBUTION.md
├─ assets/dragon_fog/        # 128×68×96 R8 有符号距离场 dragon_sdf.v3d（由 Y-up xyzrgb 龙派生）+ 1024×512 画廊背景 gallery_sky.png + ATTRIBUTION.md
├─ assets/water_pool/        # 泳池石材甲板贴图 + equirect 户外天空程序化资源 + ATTRIBUTION.md
├─ assets/glass_cup/         # 玻璃杯 DSDF 场景：环境反射 equirect 贴图 + 胡桃木纹贴图（程序化 CC0）+ ATTRIBUTION.md
├─ tools/
│  ├─ build.ps1 / dev.ps1     # dev.ps1 支持 -Project
│  ├─ vs-env.ps1
│  ├─ download_textures.ps1
│  ├─ download_disney_cloud.py # Range 下载 WDAS VDB/参考文件
│  ├─ convert_disney_cloud.py # OpenVDB 密度 → .r8v 体积
│  ├─ export_whale_girl_model.py    # Blender 导出 FISH2_rig_r002 → fish2.model
│  ├─ pack_whale_girl_textures.py   # Tripo/FISH2 PBR 贴图 → base/aux 打包
│  ├─ generate_whale_girl_backdrop.py # 棋盘底/法线/接触阴影/渐变天空 → PNG
│  ├─ import_stanford_dragon.py       # Khronos DragonAttenuation GLB → DRG1 模型 + 厚度贴图/舞台资源
│  ├─ import_xyzrgb_dragon.py         # 用户提供 xyzrgb_dragon.obj → DRG1（保持原始 Y-up、移除未引用顶点、缩放居中、面积加权平滑法线）
│  ├─ build_dragon_sdf.py            # xyzrgb_dragon.model → 128×68×96 R8 SDF 体积 dragon_sdf.v3d（numpy/scipy/Pillow）
│  ├─ build_dragon_fog_sky.py        # 暗色画廊 equirect 背景 gallery_sky.png（numpy/Pillow）
│  ├─ generate_water_pool_assets.py   # 泳池石材甲板贴图 + equirect 户外天空 → PNG
│  ├─ generate_glass_cup_assets.py    # 玻璃杯场景 equirect 环境反射贴图 + 胡桃木纹贴图 → PNG
│  ├─ generate_rdr2_cloud_assets.py   # 128³ Perlin-Worley 形状 + 64³ Worley 细节 → v4d（并生成静态天气图参考 weather.png）
│  ├─ generate_atmosphere_luts.py     # EGSR 2020 Earth 大气透射率 / 多次散射 LUT → atmosphere_lut.h2d
│  └─ package_release.ps1     # 多项目发布包
├─ packaging/                 # 发布包 README / third-party notices
├─ docs/                      # 截图 + framework.md（框架与开发文档）+ 各项目详细文档位于 projects/<id>/README.md
├─ CMakeLists.txt / CMakePresets.json
├─ dev.cmd / build.cmd        # Windows 命令提示符
├─ package.cmd                # Windows 打包
├─ dev.sh / build.sh / run.sh / package.sh # Git Bash / MSYS2
└─ dist/                      # 生成的发布包（.gitignore）
```

## 渲染管线

### 场景数据

每帧 App 提供：

```cpp
fw::FrameOutput {
    viewProj, cameraPosition;
    lightPosition, lightIntensity, lightColor;
    ambientColor, exposure;
    skyTextureId;
    volumeAuxTextureId;   // 可选第二张 3D 体积（有效时始终绑定到 scene-set binding 1：dragon_fog 的龙 SDF、rdr2_clouds 的 Worley 细节噪声；云关闭时也生效）
    weatherTextureId;     // ABI v5: 动态 2D 天气图 textureId（RGBA8 repeat + mip 链，绑定 scene-set binding 4；0 回退白图）
    CloudSettings cloud;  // 体积云：enabled / variant(0=WDAS cloud.frag, 1=RDR2 rdr2_clouds.frag) / halfRes(RDR2 半分辨率+双三次合成) / coverage / density / base-topAltitude / wind / noiseScale / detail / silver / steps / lightSteps / atmosphereLutTextureId(物理大气 LUT 图集)
    pbrSkyAmbient, pbrGroundAmbient;          // ABI v4: PBR 半球环境光（天空/地面反弹）
    cloudMistHeight/Thickness/Strength;       // ABI v4: PBR 局部云海雾面（仅启用云时生效，whale_girl 不使用）
    skyTint;                                  // ABI v4: 天空/星空纹理通道的乘法色调（默认白色）
    meshCount + MeshDraw[];
    labelCount + LabelDraw[];
    overlayCount + OverlayText[];
    ringCenter/Normal/Inner/Outer/ShadowStrength;  // 土星
}
```

- 所有矩阵列主序，直接匹配 GLSL。
- 每个 `MeshDraw`：顶点/索引、`model`、纹理 id、材质 flags、base color、specular/emissive/roughness、metallic（ABI v4，PBR 金属度倍率；`MATERIAL_PBR_BVH_SCENE` 下复用为加速结构选择 0..4，Renderer 据此切换 `scene_accel1..4.frag` 编译期特化管线；`MATERIAL_PBR_SAMPLING_SCENE` 下 `baseColor.a` = SPP，`specular` = 0 总览 / 1..8 单独策略，`roughness` = 采样 seed；`MATERIAL_PBR_RAYDIFF_SCENE` 下 `textureId` = 512×512 图案动态纹理，`specular` = 0 射线微分 ON / 1 OFF（LOD 0）/ 2 Footprint Debug / 3 各向异性筛选函数 rdFilteredTexture；`MATERIAL_PBR_TEXMAPPING_SCENE` 下 `textureId` = 2048×2048 动态材质图集（上半 2048×1024 胡桃木纹、左下 1024×1024 青花瓷图案、右下 1024×336 拉丝钢 + 3×2 六块 320×320 瓷砖），`specular` = 0 UVMapping（瓷砖立方体）/ 1 PlanarMapping（青花瓷瓶）/ 2 SphericalMapping（胡桃木球）/ 3 CylindricalMapping（摩卡壶）；`MATERIAL_PBR_IMAGETEX_SCENE` 下 `textureId` = 1024×1024 装饰瓷砖图像纹理（11 级 mip），`specular` = 0 2×2 对比网格 / 1 Point / 2 Bilinear / 3 Trilinear / 4 EWA 8× / 5 Footprint Debug，`roughness` = wrap（0 Repeat / 1 Clamp / 2 Black），`metallic` = scale，`emissive` = invert 标志；`MATERIAL_PBR_BUMPFLOOR_SCENE` 下 `textureId` = 2048×2048 颜色图集（经 `attachAuxTexture` 绑定 2048×2048 辅助数据图集到 `uAuxTexture`，R 高度 / G 缝隙遮蔽 / B 粗糙度 / A 金属度），`specular` = 视图 0 光照 / 1 Height / 2 Normal，`roughness` = Bump 开关；`MATERIAL_PBR_DRAGONFOG_SCENE` 下 `textureId` = 龙反照率贴图（`specular` = 0 龙 / 1 地面 / 2 圆台，`roughness` = 龙材质 0 青铜 / 1 象牙瓷 / 2 青玉，`metallic` = 视图 0 Final / 1 Scatter only / 2 Fog off，`transmission` = 雾密度倍率）；`MATERIAL_PBR_DRAGONFOG_FOG` 全屏加法 quad 下 `specular` = 视图，`roughness` = 雾密度倍率，`emissive` = 双叶 HG 后向瓣 g，`transmission` = 体积步数；聚光灯位置 = `lightPosition.xyz`、颜色 = `lightColor`、辐射强度 = `cloudMistStrength`（scene.pbrFog.z））、阴影球（center + radius）。
- 顶点布局：`position + normal + color + uv`（44 bytes）。
- 每帧最多 64 个 mesh、32 个世界标签、12 行 HUD、16 个阴影球。
- 轨道用程序生成的扁平 ribbon 三角形（512 段），避免线段宽度限制。
- 体积云由全屏 sky pass 绘制：`cloud.enabled != 0` 且 `cloud.variant == 0` 时用 `cloud.frag`（绑定 `skyTextureId` 指向的 3D R8 密度纹理，带 mip 链）；`cloud.variant == 1` 时用 `rdr2_clouds.frag`（set 1 binding 0 = `skyTextureId` 指向的 RGBA 形状体积；scene-set binding 1 = `volumeAuxTextureId` 指向的 RGBA 细节体积；scene-set binding 2 = 引擎每帧渲染的动态 Sky-View LUT；scene-set binding 3 = `cloud.atmosphereLutTextureId` 指向的静态 RGBA16F 大气 LUT 图集；scene-set binding 4 = `weatherTextureId` 指向的动态 RGBA8 天气图，set 1 binding 1 不再使用）；`cloud.variant == 2` 时使用 `rdr2_clouds_v2.frag` + `rdr2_clouds_v2_temporal.frag` + `rdr2_clouds_v2_composite.frag`；`cloud.enabled = 0` 时使用普通 `sky.frag`。
- `volumetric_clouds` 不提交任何 mesh，只输出全屏体积云与 HUD 文字；深蓝天空背景与晚霞色带直接由 `cloud.frag` 生成（`H` 或 `CLOUD_HUD=0` 隐藏全部文字叠加面板）；`cloudShape.x`（内散射 σs 倍率）、`cloudLook.x`（外散射/消光 σt 倍率）、`cloudShape.z`（内部 Emission 强度）与 `cloudShape.w`（排放调色板 0 熔金 / 1 青蓝 / 2 紫晶）驱动内部发光核心的体积排放与对周围云体的内部散射照明（核心位于云体密度加权质心 `EMIT_CENTER=(-40,2890,280)`、半径 900 m、作用范围 3500 m、4 步粗粒度阴影；高密度时内部排放被遮蔽，降低密度到 0.05–0.25 或降低外散射后可从内部中心散射而出；主步数随 `densityScale×outScatter` 自适应缩放）。
- `rdr2_clouds` 同样不提交任何 mesh：App 每帧步进 CPU 双层天气模拟（10 Hz，ping-pong 更新两张动态 128×128 RGBA8 天气图）并通过 `weatherTextureId` 传入；先由 `sky_view_lut.frag` 将物理天空渲染到 192×108 RGBA16F Sky-View LUT，再由全屏 pass 解析绘制球壳体积云、物理天空/太阳、海平面棋盘星球地面与物理 LUT 空气透视；默认按海拔自动选择分辨率（低于 6.3 km 全分辨率，高于 6.6 km `halfRes = 1` 半分辨率 + 双三次合成）。
- `whale_girl` 在同一帧提交：棋盘地面（1 个 `MATERIAL_PBR` quad，程序化棋盘贴图平铺）+ 3 个 `MATERIAL_PBR` 角色网格（身体 / 女仆装 / 鱼尾配件，CPU 蒙皮后的动态顶点）+ 1 个 `MATERIAL_UNLIT | MATERIAL_TRANSPARENT` 接触阴影 quad + 可选的 `MATERIAL_UNLIT | MATERIAL_OVERLAY` 骨架叠加网格；**不启用**体积云（`cloud.enabled = 0`），仅用 `sky.frag` 渐变天空 + 平行光太阳 + 半球环境光的常规 PBR 光照。

### 每帧流程

1. 等待 frame fence、acquire swapchain image。
2. 上传 App 顶点/索引到 per-frame host-visible buffer。
3. 更新 UBO：viewProj、逆矩阵、相机、太阳、曝光、阴影球、环参数、云参数、PBR 环境光与云雾参数；更新 scene-set binding 2（动态 Sky-View LUT）、binding 3（静态大气 LUT 图集）与 binding 4（App 传入的 `weatherTextureId` 动态天气图，0 回退白图），并把内部 1×1×1 空体积或 `volumeAuxTextureId` 写入 scene-set binding 1。
4. 生成文字纹理/屏幕四边形；GDI 结果按字符串缓存。
5. 录制作业：
   - 布局转换 → dynamic rendering（清屏 + 清 4× MSAA 深度）
   - （RDR2 云）先渲染 192×108 动态 Sky-View LUT 并转换为 `SHADER_READ_ONLY`；半分辨率时在 `RGBA16F` 离屏目标执行 `rdr2_clouds.frag` pass（或 v2 的 raw → temporal resolve），再转换为 `SHADER_READ_ONLY`
   - 全屏 sky pass（`skyTextureId != 0` 时星空 + 太阳辉光）、全屏 WDAS cloud pass（`variant == 0`）或 RDR2 云 pass（`variant == 1/2`）
   - opaque 行星/太阳/PBR 角色 → transparent 轨道/环/HUD 衬底 → additive 云层 → overlay（骨架叠加，关闭深度测试）
   - 文字 pass（4× MSAA，alpha blend）
   - resolve 到 swapchain → present（`--screenshot` 时先拷贝到回读缓冲并写出 32 位 TGA）
6. 提交、present；处理 out-of-date/suboptimal。

### 纹理

- `TextureCache` 按绝对路径缓存；App 热重载不会重复上传。
- `EngineApi::loadTexture(relativePath, flags)` 从 assets 目录解析。
- flags：`fw::TEXTURE_SRGB`、`fw::TEXTURE_CLAMP`、`fw::TEXTURE_VOLUME`（3D 体积）；`.h2d` 原始 RGBA16F 2D LUT 由 magic `H2D1` 自动识别。
- 2D 纹理上传使用 immediate command buffer；mipmap 用 `vkCmdBlitImage` 生成；失败回退到白色纹理。
- `TEXTURE_VOLUME` 支持两种体素头：`V3D1` + 紧致 R8 体素（x 最快、y、z）→ `VK_IMAGE_TYPE_3D`/`R8_UNORM`（WDAS 云密度）；`V4D1` + 紧致 RGBA8 体素 → `VK_IMAGE_TYPE_3D`/`R8G8B8A8_UNORM`（RDR2 形状 128³ 与细节 64³ 噪声）。校验尺寸后 CPU 生成盒式滤波 mip 链（按通道数逐通道降采样）并逐级上传；未加 `TEXTURE_CLAMP` 时使用 repeat 采样器，平铺 3D 噪声无缝循环。`cloud.frag` / `rdr2_clouds.frag` 用 `sampler3D` + `textureLod` 按距离选 mip 采样。
- 原始 RGBA16F 2D 纹理（`H2D1` 头：magic + uint32 宽高 + 紧致 half float RGBA 行，row 0 = v=0）由 `TextureCache::loadRgba16fFromFile` 识别并上传为 `VK_FORMAT_R16G16B16A16_SFLOAT`（`TEXTURE_CLAMP` 线性采样），用于 RDR2 物理大气的静态透射率/多次散射 LUT 图集 `atmosphere_lut.h2d`。
- 文字纹理单独生成 alpha 掩膜（RGB 白色），线性采样 + clamp。
- ABI v4：TextureCache 的 set 1 描述符集扩展为两个采样绑定（binding 0 基础贴图，binding 1 默认白图）。`EngineApi::attachAuxTexture` 把辅助贴图写入基础贴图的 binding 1，`MATERIAL_PBR` 用同一套管线布局同时采样 base（sRGB 反照率 + 粗糙度 alpha）与 aux（法线 + 金属度 alpha）；同时创建一个 1×1×1 空体积纹理；`FrameOutput::volumeAuxTextureId` 非 0 时无论云是否启用都绑定到 scene-set binding 1（`dragon_fog` 的龙 SDF、`rdr2_clouds` 的细节噪声），否则回退该空体积，保证描述符类型匹配。
- scene-set 描述符布局扩展为 5 个绑定：binding 0 Scene UBO、binding 1 3D 体积、binding 2 动态 Sky-View LUT（192×108 RGBA16F，`Renderer` 内部资源，默认白图回退）、binding 3 静态大气 LUT 图集（`CloudSettings::atmosphereLutTextureId`，初值 0 回退白图）、binding 4 动态 2D 天气图（ABI v5 新增；`FrameOutput::weatherTextureId`，每帧由 `bindSceneLuts()` 更新，初值 0 回退白图）；合成描述符集复用该布局并把未用绑定初始化为白图。`sky_view_lut.frag` 仅使用 binding 0 与 binding 3。
- 动态 2D 纹理（ABI v5）：`TextureCache::createDynamicTexture2D` 创建 `RGBA8_UNORM` 2D 图像（mip 级数 = `floor(log2(max(w,h)))+1`、repeat 采样器、`TRANSFER_DST | TRANSFER_SRC | SAMPLED`）并立即把初始像素排入上传队列；`queueDynamicTextureUpdate` 拷贝像素到 host-visible staging buffer，`recordPendingUploads()` 在当前帧命令缓冲中完成 base mip 上传、`vkCmdBlitImage` mip 链生成与 `SHADER_READ_ONLY` 转换，staging buffer 按 frames-in-flight 延迟销毁。`rdr2_clouds` 用两张 128×128 纹理 ping-pong，避免读写冲突并让 `textureLod` 在远距离正确预过滤天气覆盖/云型；`bvh_scene` 用 256×256 纹理存放打包后的 BVH/图元/材质/灯光数据（基础区 texel 0..4095）与当前选中的对比加速结构数据（texel 4096..65535，240 KiB：DDA/Octree/VDB/SDF 四份 CPU 预构建区域按需合并），在切换光照预设或加速结构时整体/部分重新上传。
- PBR 法线贴图不依赖顶点切线：`scene.frag` 用 `dFdx/dFdy` 的 cotangent frame 将切线空间法线转到世界空间；环境光由 `pbrSkyAmbient` / `pbrGroundAmbient` 半球插值 + 反射方向环境近似 + 粗糙度衰减得到。
- 云雾融合（`scene.frag` 的 `cloudFogAt`，仅在 `cloud.enabled != 0` 时生效；`volumetric_clouds` 可用，新的 `whale_girl` 棋盘舞台关闭它）：(1) 若片元位于 WDAS 云体内（同一 3D 密度纹理），向相机方向累积 10 步光学深度并混入与 `cloud.frag` 一致的多重散射云色；(2) 在 `cloudMistHeight` 附近用 4 阶 fbm 生成流动的 billow 云面，9 步积分局部消光。
- `sky.frag` 的采样颜色与太阳辉光乘以 `skyTint`（`FrameOutput::skyTint`，默认 `1,1,1` 不影响其他场景）；`whale_girl` 的夕照/逆光预设据此把天空调成暖橙/紫灰暮色。
- `--screenshot <path>` 在最后一帧（`--frames N` 的第 N 帧，或无限模式第 61 帧）把 swapchain 图像拷贝到 host-visible 缓冲并写出 32 位 TGA（swapchain 增加 `TRANSFER_SRC` 用途）。
- 动态 HUD 文字纹理使用上限 128 条的 LRU 缓存；淘汰条目通过 `releaseTexture()` 交给 `TextureCache` 延迟 2 帧（等对应 fence 完成）再销毁并复用槽位；新文字纹理由 `recordPendingUploads()` 直接录进当前帧命令缓冲上传，不再在录制中途做阻塞的 immediate 上传/等待。相机旋转时 HUD 数值持续变化也不会耗尽 512 纹理池或产生同步卡顿。
- 每帧 overlay 上限 12 条（`FW_MAX_OVERLAYS_PER_FRAME`）；需要描边/阴影的文字需把描边条数与前景条数一并计入。

### 阴影 / 遮挡

- `scene.frag` 的 `sunVisibility()` 对场景中的球体逐一遍历：
  - 计算片元到太阳的射线上，是否被另一个球体阻挡；
  - 用 `smoothstep` 生成柔和半影；
  - 结果作用于漫反射、高光、轮廓光和自阴影。
- 土星环阴影：
  - 射线与环平面求交，得到径向位置；
  - 在 inner/outer 之间生成环带条纹，乘到 `visibility`；
  - 结果在土星表面形成真实感环形阴影。
- 4× MSAA + D32 深度提供几何遮挡与干净边缘。
- 各项目的专用材质另有着色器内阴影/光追实现：`water_pool` 的池内折射/焦散、`glass_cup` 的窗格平行阳光光斑与杯影/焦散、`bvh_scene` 的 BVH 阴影射线与 NEE 软阴影等，详见各自项目 README。

### 颜色

- swapchain 使用 `B8G8R8A8_SRGB`。
- 纹理采样为线性；光照在 HDR 数值域叠加。
- ACES tone map + exposure（`ambient.w`）。
- 文字使用 UI 颜色，单独做 sRGB→linear 后 alpha blend，不参与场景 tone map。

## 热更新

### Shader 热重载

- 启动时 `ShaderCompiler` 用 `glslc` 编译 `shaders/`（`--target-env=vulkan1.3 -g`），SPIR-V 缓存到 `bin/shader_cache/`；编译 `scene.frag` 时额外以 `-DBVH_ACCEL_VARIANT=1..4` 生成 `scene_accel1..4.frag` 特化变体（DDA / Octree / VDB / SDF，供 `bvh_scene` 按 `MeshDraw::metallic` 选择管线）。
- 每 0.4 秒轮询源文件 mtime，只编译变化的文件。
- 共享 GLSL include 文件（`*.glsl`，如 `atmosphere_common.glsl`、`sampling_scene.glsl`）也会被轮询；include 变化时重编译所有 shader 阶段，保证只修改 include 文件也能触发热重载。
- 任一场景/天空/体积云/文字 shader 成功编译 → `vkDeviceWaitIdle` → 重建全部 graphics pipeline（含 `scene_accel1..4.frag` 特化管线；缺失/失败时 `bvh_scene` 回退默认 `scene.frag` 管线）。
- 编译失败不会覆盖上一份可用 SPIR-V，旧管线继续使用；窗口标题显示 `SHADER ERROR`。
- `F5` 强制全量重编译。

### C++ 场景项目热重载

- 场景项目位于 `projects/<id>/src`，编译为 `<id>.dll`。
- `tools/dev.ps1 -Project <id>` / `dev.sh --project <id>` 监听对应项目目录，保存后构建目标 `<id>`。
- 引擎监听项目 DLL mtime（300ms 防抖）：
  1. 复制 DLL 到 `bin/hot_modules/Project_<token>.dll`；
  2. `LoadLibrary` + `fwAppInit`；
  3. 成功后调用旧模块 `fwAppShutdown` + `FreeLibrary`；
  4. 失败保留旧模块。
- 纹理和 Vulkan 资源归引擎所有，项目 DLL 只产生 CPU 数据，因此热切换安全。
- **项目状态会重置**（相机、时间、选中行星）。需要持久状态请自行序列化。
- 使用 `builtinApp` 将场景直接链接进独立 exe 时，不经过 DLL 与热重载；F6 不生效，修改后需要重新编译 exe。

### 边界

- App 中不要创建 Vulkan 对象；不要跨 DLL 边界抛异常。
- 不要在模块中起线程，除非 `fwAppShutdown` 完整清理。
- `MeshDraw`/`LabelDraw` 中的指针只在 `fwAppFrame` 调用期间有效；引擎立即拷贝。
- 修改 `engine/` 或 `AppApi.h` 需要重启；新增源文件后需要重新 configure。

## App 接口（ABI v7）

场景项目 DLL 导出：

```cpp
FW_APP_EXPORT const fw::AppInfo* fwAppInfo();
FW_APP_EXPORT bool fwAppInit(const fw::EngineApi* api, void** outState);
FW_APP_EXPORT void fwAppFrame(void* state, const fw::FrameInfo* info, fw::FrameOutput* out);
FW_APP_EXPORT void fwAppShutdown(void* state);
```

独立 exe 可以直接链接同一套函数，并用 `AppEntryPoints` 交给引擎：

```cpp
const fw::AppEntryPoints entryPoints = {
    &fwAppInfo, &fwAppInit, &fwAppFrame, &fwAppShutdown,
};

EngineOptions options;
options.builtinApp = &entryPoints;
Engine engine;
engine.init(options);
engine.run();
```

纹理加载：

```cpp
uint32_t earth = api->loadTexture(api->user, "textures/2k_earth_daymap.jpg", fw::TEXTURE_SRGB);
uint32_t ring  = api->loadTexture(api->user, "textures/2k_saturn_ring_alpha.png",
                                  fw::TEXTURE_SRGB | fw::TEXTURE_CLAMP);
uint32_t cloud = api->loadTexture(api->user, "disney_cloud/wdas_cloud_eighth_density.r8v",
                                  fw::TEXTURE_CLAMP | fw::TEXTURE_VOLUME);

// ABI v4：PBR 材质贴图对（base = sRGB 反照率 + 粗糙度 A；aux = 法线 + 金属度 A）
uint32_t base = api->loadTexture(api->user, "whale_girl/whale_body_base.png",
                                 fw::TEXTURE_SRGB | fw::TEXTURE_CLAMP);
uint32_t aux  = api->loadTexture(api->user, "whale_girl/whale_body_aux.png", fw::TEXTURE_CLAMP);
uint32_t pbrTexture = api->attachAuxTexture(api->user, base, aux);  // 返回 base
```

材质 flags：

| flag | 含义 |
| --- | --- |
| `MATERIAL_UNLIT` | 不参与光照（太阳、轨道、骨架叠加） |
| `MATERIAL_TRANSPARENT` | 透明混合，深度写关闭 |
| `MATERIAL_RING` | 双面环片光照 |
| `MATERIAL_ADDITIVE` | 加法混合（地球云层） |
| `MATERIAL_RECEIVES_RING_SHADOW` | 接收环平面阴影（土星） |
| `MATERIAL_PBR` | Cook-Torrance GGX 金属度-粗糙度 PBR；textureId 需经 `attachAuxTexture` 绑定辅助贴图；`pc.roughness` / `pc.metallic` 为贴图通道倍率 |
| `MATERIAL_PBR_TRANSMISSIVE` / `MATERIAL_PBR_BTDF_ONLY` / `MATERIAL_PBR_BSSRDF` | 透射型 PBR / 仅透射项 / 次表面散射（`stanford_dragon`，使用 ABI v7 透射字段与厚度贴图） |
| `MATERIAL_PBR_WATER_POOL` / `MATERIAL_PBR_POOL_TILES` | 泳池水体 BRDF/BTDF/BSSRDF 水面与水下瓷砖（`water_pool`） |
| `MATERIAL_PBR_GLASS_DSDF` | 程序化 DSDF 玻璃杯室内场景（`glass_cup`）：相机前全屏 quad；`uTexture` = equirect 环境反射贴图，`uAuxTexture` = 胡桃木纹（木桌/护墙板/地板）；`baseColor.rgb/a` = 水体吸收色/水位，`specular` = 0 完整 / 1 仅 δ-BRDF / 2 仅 δ-BTDF，`transmission` = 水体散射，`ior` = 玻璃折射率，`attenuationDistance` = 水体吸收距离，`dispersion` = 色散强度 |
| `MATERIAL_PBR_BVH_SCENE` | BVH 实时光线追踪展厅（`bvh_scene`）：相机前全屏 quad；`uTexture` = App 运行时构建并上传的 256×256 RGBA8 动态数据纹理（基础区 texel 0..4095 为 BVH 节点/图元/材质/灯光；加速区 texel 4096..65535 为当前加速结构数据）；`specular` = 渲染模式（0 完整光追当前加速结构 / 1 仅直接光+软阴影 / 2 逐图元暴力遍历对比），`baseColor.a` = 超采样数（1–4），`roughness` = 阴影质量（0 性能 1 tap 无球灯阴影 / 1 均衡 2 taps 无球灯阴影 / 2 画质 4 taps + 球灯阴影），`metallic` = 加速结构选择（0 SAH BVH / 1 DDA 均匀网格 / 2 Octree / 3 VDB 稀疏网格 / 4 SDF 球追踪），Renderer 据此选择 `scene.frag` 或 `scene_accel1..4.frag` 特化管线 |
| `MATERIAL_PBR_SAMPLING_SCENE` | PBR Book 第 8 章单场景采样对比（`pbr_sampling`）：相机前全屏 quad（`uTexture` 仅用默认白图，不加载外部资源）；`sampling_scene.glsl` 解析追踪固定检查棋盘画廊（红/绿侧墙、棋盘瓷砖地面、天花板面光源、哑光陶瓷球 + 金色光泽球 + 镜面铬球），并把画面分成 4×2 网格（或单图）分别运行 Uniform Random / Stratified / Halton / Sobol / Hammersley / Cosine Hemisphere / Area Light NEE / MIS (Balance) 八种同预算路径追踪；`baseColor.a` = SPP（1/4/16/64），`specular` = 0 总览或 1..8 单独查看，`roughness` = 采样 seed |
| `MATERIAL_PBR_RAYDIFF_SCENE` | PBRT 第 10 章镜面反射与透射射线微分（`ray_differentials`）：相机前全屏 quad；`uTexture` = 512×512 装饰瓷砖图案动态 RGBA8 纹理（带 10 级 mip，repeat 采样）；`raydiff_scene.glsl` 解析追踪纹理房间 + 天花板面光源 + 镜面铬球 + IOR 1.5 电介质玻璃球；射线微分经表面切平面、镜面反射 `dR` 公式、Snell 折射 `dT` 公式传递，ON 模式用 `textureGrad` 按 UV 足迹 mip 过滤，OFF 模式固定 `textureLod 0` 对比，Debug 模式输出 mip-LOD 热力图；`specular` = 0 ON（textureGrad）/ 1 OFF（LOD 0）/ 2 Debug / 3 EWA 各向异性筛选 |
| `MATERIAL_PBR_TEXMAPPING_SCENE` | PBRT 第 10 章纹理坐标生成（`texture_mapping`）：相机前全屏 quad；`uTexture` = 2048×2048 动态 RGBA8 材质图集（12 级 mip，repeat 采样；上半 2048×1024 胡桃木纹、左下 1024×1024 青花瓷图案、右下 1024×336 拉丝钢 + 3×2 六块 320×320 瓷砖）；`texmapping_scene.glsl` 解析绘制共享摄影棚与圆台，按 `specular` 切换四个独立材质场景——0 UVMapping（Yaw 32° 立方体，六个面各自采样一块不同艺术瓷砖、显式 0..1 UV）/ 1 PlanarMapping（SDF 青花瓷瓶，沿 `-Z` 投影到 XY 平面：`u = 0.5 + x/1.30`、`v = 0.5 - (y-0.815)/1.30`）/ 2 SphericalMapping（胡桃木纹球体：`θ = acos(y/r)`、`φ = atan(x,z)`、`u = fract(φ/2π+0.5)`、`v = θ/π`，接缝在背面）/ 3 CylindricalMapping（八角摩卡壶：壶身/壶盖/壶嘴拉丝不锈钢 `u = fract(φ/2π+0.5)`、`v = (1.31-y)/1.16`，黑色 OBB 手柄与旋钮、深色腰圈、黄铜安全阀）；统一 GGX PBR + 解析摄影棚环境反射、相邻像素切线平面足迹 `textureGrad` 与 2×2 旋转网格超采样 |
| `MATERIAL_PBR_IMAGETEX_SCENE` | PBRT 第 10.4 节图像纹理 + 10.5.4 Bump 地砖（`image_texture`）：相机前全屏 quad；`uTexture` = 1024×1024 装饰瓷砖图像动态 RGBA8 纹理（RGB 图案 + **Alpha 高度场**，11 级 mip）；`image_texture_scene.glsl` 解析追踪透视瓷砖地面（`scale=0.70` 重复平铺）、球面图像球 + 圆台、画框面板；用 `texelFetch` 访问 mip 链按 PBRT 10.4 实现 Width 选级 Point/Bilinear/Trilinear 与椭圆高斯 EWA（`maxAnisotropy=8`、`exp(-2r²)-exp(-2)` 权重、长短轴钳制）；地面按 PBRT 10.5.4 `BumpMap()` 对 Alpha 高度做前向差分（`du/dv = 0.5(|∂st/∂x|+|∂st/∂y|)`、`dpdu'/dpdv'` 加高度斜率×`IT_BUMP_SCALE`、`n' = normalize(cross(dpdv', dpdu'))`）并调节凹槽遮蔽与粗糙度；`specular` = 0 2×2 对比网格 / 1 Point / 2 Bilinear / 3 Trilinear / 4 EWA / 5 Footprint Debug，`roughness` = wrap（Repeat/Clamp/Black），`metallic` = scale，`emissive` = invert，`transmission` = 地砖 Bump 开关（>0.5 启用）；支持键 `W/I/B/[]/R` 与 `IMAGETEX_VIEW/WRAP/SCALE/INVERT/BUMP` 环境变量、`IMAGETEX_DUMP_HEIGHT` 导出高度图 |
| `MATERIAL_PBR_BUMPFLOOR_SCENE` | PBRT 第 10.5.4 节 Bump Mapping 复杂多层地砖大厅（`bump_floor`）：相机前全屏 quad；`uTexture` = 2048×2048 颜色图集（2×2 四块 1024² 可平铺面板：罗盘花纹 / 棋盘大理石 / 边饰线脚 / 板岩马赛克，12 级 mip），`uAuxTexture`（`attachAuxTexture`）= 对齐的 2048×2048 数据图集（R 高度 / G 缝隙遮蔽 / B 粗糙度 / A 金属度）；`bump_floor_scene.glsl` 解析追踪无限板岩广场、4.0–5.4 m 边饰环带（带 5.4 m / 4.10 m 黄铜嵌条）与三层方形 OBB 平台（Tier1 8 m 棋盘 / Tier2 5.6 m 旋转 45° 罗盘瓷砖 / Tier3 2.8 m 单块巨型徽章，高 0.14 m/级，立面边饰线脚）；按 PBRT 10.5.4 前向差分 `dpdu'/dpdv'` 扰动着色法线（分面切向与振幅），金属度 GGX PBR + 4-tap 跨台阶软阴影 + 接触 AO + 缝隙遮蔽/粗糙度调制，2×2 旋转网格超采样；`specular` = 0 Lit / 1 Height / 2 Normal，`roughness` = Bump 开关；App 提供鼠标拖拽 360° 环绕、滚轮缩放、Space 自动旋转、`B`/`1-3`/`V`/`R` 与 `BUMPFLOOR_*` 环境变量 |
| `MATERIAL_PBR_DRAGONFOG_SCENE` | PBRT 第 11.1 节 Volume Scattering Processes（`dragon_fog`）：不透明栅格几何 —— 249,882 三角形的斯坦福龙 `xyzrgb_dragon.obj` 转换模型（Y-up、无 UV 贴图，`textureId = 0` 白图 + 世界空间 3D 噪声程序化 patina；`uTexture` 路径仍兼容可选折痕贴图）、雕花石质圆台与 0.60 m 黑白/象牙棋盘格大理石地面（逐格脉络、勾缝、倒角、抛光高光）；`specular` = 0 龙 / 1 地面 / 2 圆台，`roughness` = 龙材质 0 鎏金青铜 / 1 象牙瓷 / 2 青玉，`metallic` = 视图 0 Final / 1 Scatter only（表面黑色剪影）/ 2 Fog off，`transmission` = 雾密度倍率；`dragon_fog_scene.glsl` 提供 GGX 金属/电介质 PBR + 象牙瓷/青玉包裹漫反射次表面近似 + 解析冷色棚拍环境、4 样本相机路径 Beer–Lambert 雾透射率、圆台/地面程序化石材与黄铜嵌环、SDF 自阴影与环境遮蔽；共享 `scene.lightPosition.xyz` 聚光灯位置、`lightColor` 颜色、`scene.pbrFog.z`（`cloudMistStrength`）辐射强度；`FrameOutput::skyTextureId` = `dragon_fog/gallery_sky.png`，`volumeAuxTextureId` = `dragon_fog/dragon_sdf.v3d`（128×68×96 R8 SDF 体积，Y-up 局部包围盒 `(-1.22,-0.06,-0.86)..(1.22,1.12,0.86)` m） |
| `MATERIAL_PBR_DRAGONFOG_FOG` | `dragon_fog` 加法全屏体积雾 pass（`MATERIAL_TRANSPARENT | MATERIAL_ADDITIVE | MATERIAL_PBR_DRAGONFOG_FOG`）：`dragon_fog_scene.glsl` 中 `dragonfogShadeFog()` 以 48 步 IGN 抖动光线步进裁剪到雾域盒，终点为地面/圆台顶面或龙体 SDF 首个命中；逐样本累积相机透射率 `exp(-σt dt)` 与单次散射 `Tr·σs·p(cosθ,g)·Li·V·T_light dt`，其中 `σt = 0.075·densityScale·density`、单次散射反照率 0.94、双叶 HG `0.62·HG(g)+0.38·HG(+0.55)`、`V` 为 16 步 SDF 软体积阴影（1.25 m 膨胀盒 + 半影 `5.5d/t`）、灯光透射率按局部消光近似；Final 视图额外叠加 `DF_FOG_AMBIENT·(1−Tr)` 多次散射填充；`specular` = 视图，`roughness` = 雾密度倍率，`emissive` = 后向瓣 g，`transmission` = 步数；App 提供鼠标拖拽 360° 环绕、滚轮缩放、自动旋转、方向键移动聚光灯，`1/2/3`/`V` 视图、`B` 雾开关、`M` 材质、`G` 密度、`P` 相位、`[ ]` 曝光、`R` 重置与 `DRAGONFOG_*` 环境变量 |
| `MATERIAL_OVERLAY` | 屏幕叠加：关闭深度测试/写入、alpha 混合，最后绘制（骨架叠加、HUD 面板） |

标签/HUD：

```cpp
out->labels[out->labelCount++] = {position, color, 22.0f, "地球 Earth"};
out->overlays[out->overlayCount++] = {"太阳系模拟", 0.025f, 0.03f, 26.0f, color};
```

体积云（`CloudSettings`）：

```cpp
// ---- variant 0: WDAS 真实云密度（cloud.frag）--------------------------------
// wdas_cloud_eighth_density.r8v：V3D1 头 + 250×170×307 sqrt 编码 R8 密度
out->skyTextureId = cloudVolume;       // fw::TEXTURE_CLAMP | fw::TEXTURE_VOLUME
out->cloud.enabled = 1;
out->cloud.variant = 0;                // 默认值；WDAS 云 shader 使用固定模型包围盒
out->cloud.coverage = 1.0f;            // 内散射 σs 系数倍率（inScatter）
out->cloud.density = 1.0f;             // 基础密度/消光倍率
out->cloud.wind = 1.0f;                // 外散射/消光 σt 系数倍率（outScatter）
out->cloud.baseAltitude = 1.0f;        // 内部 Emission 强度（0..4）
out->cloud.topAltitude = 0.0f;         // Emission 调色板（0 熔金 / 1 青蓝 / 2 紫晶）
out->cloud.silver = 1.0f;              // 银边前向散射权重
out->cloud.steps = 320.0f;             // 主光线步数（中画质）
out->cloud.lightSteps = 20.0f;         // 太阳方向阴影步数

// ---- variant 1: RDR2 风格程序化云 + 物理大气（rdr2_clouds.frag）---------------
uint32_t shape  = api->loadTexture(api->user, "rdr2_clouds/shape_noise.v4d", fw::TEXTURE_VOLUME);
uint32_t detail = api->loadTexture(api->user, "rdr2_clouds/detail_noise.v4d", fw::TEXTURE_VOLUME);
uint32_t atmoLut = api->loadTexture(api->user, "rdr2_clouds/atmosphere_lut.h2d", fw::TEXTURE_CLAMP); // 透射率 + 多次散射 LUT
// ABI v5：CPU 双层天气模拟输出 128×128 RGBA8 天气图（R 覆盖 / G 云型 / B 湿度 / A 风切变），
// 用两张动态纹理 ping-pong（线性 repeat + GPU mip 链）；首帧上传初始像素。
uint32_t weatherA = api->createDynamicTexture2D(api->user, 128, 128, weatherPixels);
uint32_t weatherB = api->createDynamicTexture2D(api->user, 128, 128, weatherPixels);
api->updateDynamicTexture2D(api->user, activeWeather, nextPixels); // 每 0.1 s 模拟步进后更新非当前采样槽
out->skyTextureId = shape;             // set 1 binding 0 = 128³ RGBA 形状噪声
out->volumeAuxTextureId = detail;      // scene-set binding 1 = 64³ RGBA 细节噪声
out->weatherTextureId = activeWeather; // scene-set binding 4 = 动态天气图（0 回退白图）
out->cloud.enabled = 1;
out->cloud.variant = 1;
out->cloud.atmosphereLutTextureId = atmoLut; // scene-set binding 3 = 静态大气 LUT（默认白图回退）
out->cloud.coverage = 0.85f;           // 全局云量倍率（乘在模拟天气图 R 通道）
out->cloud.density = 1.0f;             // 消光倍率（App 再乘云型预设倍率）
out->cloud.baseAltitude = 1200.0f;     // 云壳底海拔（米，按云型预设）
out->cloud.topAltitude = 5200.0f;      // 云壳顶海拔（米，按云型预设）
out->cloud.wind = 1.0f;                // 细节噪声缓慢演化倍率
out->cloud.noiseScale = 1.0f / 85000.0f; // 天气图世界平铺尺度（85 km，128² 模拟网格）
out->cloud.detail = 1.0f;              // 高频侵蚀倍率（着色器内按高度 13%→25% 包络）
out->cloud.silver = 1.0f;              // 银边前向散射权重
out->cloud.steps = 56.0f;              // 主步数（中画质）
out->cloud.lightSteps = 12.0f;         // 太阳自阴影步数（中画质）
out->cloud.halfRes = 0;                // 0 = 全分辨率；1 = 半分辨率 RGBA16F + cloud_composite.frag 地面感知双三次合成（App 按海拔自动切换）
// 引擎内部：每帧自动渲染 192×108 Sky-View LUT 并绑定到 scene-set binding 2；物理 LUT 空气透视在着色器内完成

// ---- variant 2: RDR2 云 v2（半分辨率时域重投影 + 历史累积，见 projects/rdr2_clouds_v2/README.md）
```

PBR 环境光、云雾与天空色调（ABI v4 的 `FrameOutput` 字段）：

```cpp
out->pbrSkyAmbient[3]    = {0.15f, 0.27f, 0.52f};  // 天空半球辐照度（PBR 环境光）
out->pbrGroundAmbient[3] = {0.44f, 0.46f, 0.50f};  // 地面/云海反弹辐照度
out->skyTint[3]          = {1.0f, 1.0f, 1.0f};     // sky.frag 天空纹理的乘法色调（whale_girl 夕照转暖）
// 以下云雾融合字段仅在 cloud.enabled != 0 时由 scene.frag 使用（whale_girl 不开启）：
out->cloudMistHeight     = 6121.25f;               // 局部云面高度（世界 Y，米）
out->cloudMistThickness  = 0.85f;                  // 云面过渡厚度
out->cloudMistStrength   = 0.95f;                  // 雾气强度（<= 0 关闭）
// 对应 MeshDraw：materialFlags |= fw::MATERIAL_PBR; roughness = 1.0f; metallic = 1.0f;
// 骨架叠加：materialFlags = fw::MATERIAL_UNLIT | fw::MATERIAL_OVERLAY; baseColor.a 为透明度
```

`FW_APP_ABI_VERSION` 为 7：

- v4 新增：`MeshDraw::metallic`、`MATERIAL_PBR` / `MATERIAL_OVERLAY`、`FrameOutput` 的 PBR 环境光、云雾字段、`skyTint`、`volumeAuxTextureId`、`CloudSettings::variant`、`EngineApi::attachAuxTexture`、物理大气 `CloudSettings::atmosphereLutTextureId`；
- v5 新增：`FrameOutput::weatherTextureId`（scene-set binding 4 动态 2D 天气图）与 `EngineApi::createDynamicTexture2D` / `updateDynamicTexture2D` 动态纹理上传接口；
- v6 扩展 `CloudSettings` 时域字段（v2 时域重投影/历史累积）；
- v7 新增 `MeshDraw` 透射字段 `transmission` / `ior` / `thicknessScale` / `attenuationDistance` / `dispersion` / `transmissionRoughness` 及材质标志 `MATERIAL_PBR_TRANSMISSIVE` / `MATERIAL_PBR_BTDF_ONLY` / `MATERIAL_PBR_BSSRDF` / `MATERIAL_PBR_WATER_POOL` / `MATERIAL_PBR_POOL_TILES` / `MATERIAL_PBR_GLASS_DSDF` / `MATERIAL_PBR_BVH_SCENE` / `MATERIAL_PBR_SAMPLING_SCENE` / `MATERIAL_PBR_RAYDIFF_SCENE` / `MATERIAL_PBR_TEXMAPPING_SCENE` / `MATERIAL_PBR_IMAGETEX_SCENE` / `MATERIAL_PBR_BUMPFLOOR_SCENE` / `MATERIAL_PBR_DRAGONFOG_SCENE` / `MATERIAL_PBR_DRAGONFOG_FOG`；`MATERIAL_PBR_BVH_SCENE` 复用 `MeshDraw::metallic` 作为加速结构选择（0..4），`MATERIAL_PBR_SAMPLING_SCENE` 复用 `specular`/`roughness`/`baseColor.a`（视图/seed/SPP），`MATERIAL_PBR_RAYDIFF_SCENE` 使用 `textureId` + `specular`（ON/OFF/Debug/EWA），`MATERIAL_PBR_TEXMAPPING_SCENE` 使用 `textureId` + `specular`（UV/Planar/Spherical/Cylindrical），`MATERIAL_PBR_IMAGETEX_SCENE` 使用 `textureId` + `specular`（视图）+ `roughness`（wrap）+ `metallic`（scale）+ `emissive`（invert）+ `transmission`（Bump 开关），`MATERIAL_PBR_BUMPFLOOR_SCENE` 使用 `textureId`（颜色图集 + `attachAuxTexture` 数据图集）+ `specular`（视图）+ `roughness`（Bump 开关），`MATERIAL_PBR_DRAGONFOG_SCENE` 使用 `textureId`（龙贴图；0 为地面/圆台）+ `specular`（网格类型）+ `roughness`（龙材质）+ `metallic`（视图）+ `transmission`（雾密度），`MATERIAL_PBR_DRAGONFOG_FOG` 使用 `specular`（视图）+ `roughness`（雾密度）+ `emissive`（HG g）+ `transmission`（步数），聚光灯强度经 `cloudMistStrength` 传入 `scene.pbrFog.z`，未新增结构体字段或改变布局。

修改 `AppApi.h` / `engine/` 后所有场景 DLL（以及任何链接 `engine_core` 的独立 exe）需要一起重新编译。矩阵、光照、阴影球、环参数和云参数见 `engine/include/framework/AppApi.h`。

## 扩展建议

1. **PBR / 法线贴图**（已实现，见 `MATERIAL_PBR`）：后续可加显式顶点切线、预滤波环境贴图（split-sum IBL）与屏幕空间接触阴影。
2. **阴影**：当前 `whale_girl` 用椭圆 blob 接触阴影；可进一步增加平行光 shadow map 让角色/裙摆投影到棋盘地面，或给棋盘平面加平面反射。
3. **Bloom / 后处理**：场景改成 HDR offscreen，做 bright-pass + blur + composite；太阳辉光目前由 sky shader 模拟。
4. **行星大气散射**：为地球/气态巨行星增加 Fresnel 大气壳。
5. **真实星历**：用 J2000 根数或 NASA SPICE 替换当前压缩轨道；注意尺度。
6. **卫星系统**：木星/土星卫星、多环系统。
7. **UI**：接入 ImGui 或自绘面板，显示详细天体资料。
8. **资源系统**：将 App 的每帧顶点数据改成引擎侧 mesh handle，减少重复拷贝。

## 命令行

```
VulkanFramework.exe [options]

  --project <id>        场景项目 id（默认 solar_system）
  --list-projects       列出 projects/projects.manifest 中的项目
  --width <pixels>      客户区宽度（默认 1280）
  --height <pixels>     客户区高度（默认 800）
  --vsync <on|off>      垂直同步（默认 on）
  --no-vsync
  --no-validation       关闭 validation
  --frames <count>      渲染 N 帧后退出（冒烟测试）
  --screenshot <path>   将最后一帧写出为 32 位 TGA 截图
  --shader-dir <path>   覆盖 shader 源目录
  --assets <path>       覆盖 assets 目录
  --app <path>          直接指定项目 DLL，覆盖 --project
  --help
```

常用冒烟测试：

```powershell
.\build\debug\bin\VulkanFramework.exe --project solar_system --frames 180 --vsync off
.\build\debug\bin\VulkanFramework.exe --project scene_template --frames 60 --vsync off
.\build\debug\bin\VulkanFramework.exe --project volumetric_clouds --frames 60 --vsync off
.\build\debug\bin\VulkanFramework.exe --project rdr2_clouds --frames 24 --vsync off --screenshot rdr2.tga
.\build\debug\bin\VulkanFramework.exe --project whale_girl --frames 60 --vsync off --screenshot whale.tga
.\build\debug\bin\VulkanFramework.exe --project glass_cup --frames 12 --vsync off
.\build\debug\bin\VulkanFramework.exe --project bvh_scene --frames 2 --vsync off
.\build\debug\bin\VulkanFramework.exe --project pbr_sampling --frames 2 --vsync off
.\build\debug\bin\VulkanFramework.exe --project ray_differentials --frames 2 --vsync off
.\build\debug\bin\VulkanFramework.exe --project texture_mapping --frames 2 --vsync off
.\build\debug\bin\VulkanFramework.exe --project image_texture --frames 2 --vsync off
.\build\debug\bin\VulkanFramework.exe --project bump_floor --frames 2 --vsync off
.\build\debug\bin\VulkanFramework.exe --project dragon_fog --frames 2 --vsync off
```

## 打包发布

生成可直接分发的 Windows x64 便携包：

```powershell
.\package.cmd
```

Git Bash：

```bash
./package.sh
```

输出：

```
dist/
├─ VulkanSolarSystem-win64/          # 解压即用的文件夹
│  ├─ VulkanFramework.exe
│  ├─ solar_system.dll
│  ├─ scene_template.dll
│  ├─ volumetric_clouds.dll
│  ├─ rdr2_clouds.dll
│  ├─ rdr2_clouds_v2.dll
│  ├─ whale_girl.dll
│  ├─ stanford_dragon.dll
│  ├─ water_pool.dll
│  ├─ glass_cup.dll
│  ├─ bvh_scene.dll
│  ├─ pbr_sampling.dll
│  ├─ ray_differentials.dll
│  ├─ texture_mapping.dll
│  ├─ image_texture.dll
│  ├─ bump_floor.dll
│  ├─ dragon_fog.dll
│  ├─ shaders/ assets/
│  ├─ glslc.exe vulkan-1.dll
│  ├─ MSVCP140.dll VCRUNTIME140*.dll
│  ├─ start.cmd start-*.cmd README.txt
│  └─ THIRD_PARTY_NOTICES.txt ...
├─ VulkanSolarSystem-win64.zip       # 分发包
└─ SHA256SUMS.txt
```

发布包已经包含：

- Release 构建的 runner + 全部场景项目 DLL
- GLSL shader + 在线纹理 + 各项目资源
- `glslc.exe`（Shader 热重载，不需要 Vulkan SDK）
- `vulkan-1.dll`（app-local loader）
- VC++ 运行库（不需要安装 VC++ Redistributable）
- 每个项目的 `start-<id>.cmd`、中文 README、第三方许可证说明

解压后双击 `start.cmd`（默认太阳系）或 `start-scene_template.cmd` / `start-volumetric_clouds.cmd` / `start-rdr2_clouds.cmd` / `start-rdr2_clouds_v2.cmd` / `start-whale_girl.cmd` / `start-stanford_dragon.cmd` / `start-water_pool.cmd` / `start-glass_cup.cmd` / `start-bvh_scene.cmd` / `start-pbr_sampling.cmd` / `start-ray_differentials.cmd` / `start-texture_mapping.cmd` / `start-image_texture.cmd` / `start-bump_floor.cmd` / `start-dragon_fog.cmd`；目标机器仍需要支持 Vulkan 1.3 的显卡驱动。

> 发布包目录需要可写（会创建 `shader_cache/`、`hot_modules/`）。
> 不要只拷贝 exe；整个 `VulkanSolarSystem-win64` 文件夹一起分发。

## 常见问题

**为什么纹理不显示 / 全是白球？**
确认 `assets/textures/` 文件存在（或运行下载脚本），并检查控制台是否输出 `[texture] ...` 日志。WIC 需要 COM 初始化；引擎已处理。

**Git Bash 中无法执行 `./dev.sh`**
请使用 Git for Windows 自带的 Git Bash（不是 WSL 的 `/bin/bash`），确认 `powershell.exe` 可用。若提示 `Permission denied`，执行 `chmod +x dev.sh build.sh run.sh` 或使用 `bash dev.sh`。`cygpath` 用于把 `/e/...` 路径转换成 PowerShell 可识别的 `E:\...` 路径。

**启动时出现 Epic / EOS Overlay 的 loader JSON 错误**
机器上 Epic Online Services 的隐式 Vulkan layer 注册项指向了不存在的文件；与项目无关，可删除对应注册表项或忽略。

**修改项目代码没有热切换**
请通过 `dev.cmd -Project <id>` 启动，或手动 `cmake --build --target <id>`；也可以按 `F6` 强制重载。构建失败时旧模块继续运行。使用 `builtinApp` 的独立 exe 需要重新编译。

**修改 Shader 后报错**
看控制台 glslc 输出；旧管线会继续渲染。修复保存后约 0.5 秒自动恢复，或按 `F5`。

**FPS 只有 60**
默认 VSync；用 `--vsync off`。4× MSAA 在 4K 下开销明显，可在 `Swapchain::chooseSampleCount` 调整。

**行星大小/距离不真实**
是有意的可视化压缩，见 [`projects/solar_system/README.md`](../projects/solar_system/README.md#尺度说明)。

## 验证情况

- Debug / Release 干净构建通过，`/W4` 无警告。
- 多项目冒烟测试通过（Khronos validation 无错误，仅环境自带的 Epic EOS loader JSON 噪声）：
  - `VulkanFramework.exe --project solar_system`
  - `VulkanFramework.exe --project scene_template`
  - `VulkanFramework.exe --project volumetric_clouds`
  - `VulkanFramework.exe --project rdr2_clouds`
  - `VulkanFramework.exe --project rdr2_clouds_v2`
  - `VulkanFramework.exe --project stanford_dragon`
  - `VulkanFramework.exe --project water_pool`
  - `VulkanFramework.exe --project glass_cup`
  - `VulkanFramework.exe --project bvh_scene`
  - `VulkanFramework.exe --project pbr_sampling`
  - `VulkanFramework.exe --project ray_differentials`
  - `VulkanFramework.exe --project texture_mapping`
  - `VulkanFramework.exe --project image_texture`
  - `VulkanFramework.exe --project bump_floor`
  - `VulkanFramework.exe --project dragon_fog`
  - `VulkanFramework.exe --project whale_girl`
- Shader 自动重编译（含 `.glsl` include 变化触发重编译）、编译失败回退、修复恢复。
- 场景项目 DLL 自动构建/热切换；`scene_template` 实测热重载成功（`App module reloaded (#1)`）。
- 窗口缩放（MSAA resources + swapchain 重建）。
- 4× MSAA；土星环阴影、行星近景、地球/月球、轨道标签实际截图验证。
- 体积云、RDR2 云/物理大气、RDR2 云 v2、斯坦福龙、泳池水体、DSDF 玻璃杯、BVH 实时光追展厅、PBR 第 8 章单场景采样对比、PBRT 第 10 章射线微分、纹理坐标生成、PBRT 10.4 图像纹理、可旋转 Bump 地砖大厅、聚光灯穿雾体积散射 Dragon Fog 与鲸鱼女孩的专项验证细节分别见各项目 README（`projects/<id>/README.md`），均包含 Debug validation 覆盖与 `--screenshot` 实际回读截图。
- Git Bash：`./build.sh`、`./dev.sh --project scene_template --frames 60`、`./run.sh --frames 60` 均通过。
- `dist/VulkanSolarSystem-win64.zip` 解压到独立临时目录后启动通过：
  - `start.cmd`（太阳系）
  - `start-scene_template.cmd`
  - `start-volumetric_clouds.cmd`（WDAS Cloud，加载包内 `assets/disney_cloud/wdas_cloud_eighth_density.r8v`；默认含 Emission 内部发光核心，`Z/X` 内散射、`F/G` 外散射、`O/P` 排放、`M` 调色板）
  - `start-rdr2_clouds.cmd` / `start-rdr2_clouds_v2.cmd`（RDR2 云，加载包内 `assets/rdr2_clouds/`）
  - `start-stanford_dragon.cmd` / `start-water_pool.cmd` / `start-glass_cup.cmd`（各自 `assets/<project>/`）
  - `start-bvh_scene.cmd`（场景与 BVH 运行时程序化生成）
  - `start-pbr_sampling.cmd`（PBR Book 第 8 章单场景多采样策略对比，无外部资源）
  - `start-ray_differentials.cmd`（PBRT 第 10 章镜面反射与透射射线微分，动态生成 512×512 图案纹理）
  - `start-texture_mapping.cmd`（PBRT 第 10 章纹理坐标生成四场景：瓷砖立方体 / 青花瓷瓶 / 胡桃木球 / 拉丝钢摩卡壶，动态生成 2048×2048 材质图集）
  - `start-image_texture.cmd`（PBRT 第 10.4 节图像纹理 + 10.5.4 Bump 地砖：1024×1024 装饰瓷砖图 RGB + Alpha 高度场 + 11 级 mip，Point/Bilinear/Trilinear/EWA 8× 对比、wrap/scale/invert、Footprint Debug 与 Alpha 高度前向差分 Bump Mapping）
  - `start-bump_floor.cmd`（PBRT 第 10.5.4 节 Bump 多层地砖大厅：可 360° 拖拽旋转/滚轮缩放/自动旋转，三层平台 + 环带 + 板岩广场，双 2048² 图集高度/缝隙/粗糙度/金属度，光照/高度/法线视图）
  - `start-dragon_fog.cmd`（PBRT 第 11.1 节体积散射：Y-up 斯坦福龙 `xyzrgb_dragon` + 雕花圆台 + 黑白棋盘格大理石地面 + 聚光灯穿雾，128×68×96 R8 SDF 体积软阴影/自阴影/AO，双叶 HG 单次散射与 Beer–Lambert 透射，Final / 仅单次散射 / 关雾视图；加载包内 `assets/xyzrgb_dragon/xyzrgb_dragon.model`、`assets/dragon_fog/dragon_sdf.v3d` 与 `gallery_sky.png`）
  - `start-whale_girl.cmd`（鲸鱼女孩 PBR 棋盘舞台，加载包内 `assets/whale_girl/`）
  - 使用包内 `glslc.exe`、app-local `vulkan-1.dll`，冒烟无错误。

## Credits

- Textures: [Solar System Scope](https://www.solarsystemscope.com/textures/) / INOVE — **CC BY 4.0**.
- Volumetric cloud density: **Walt Disney Animation Studios Cloud Data Set** © 2017 Disney Enterprises, Inc. — **CC BY-SA 3.0** (https://creativecommons.org/licenses/by-sa/3.0/). Reference photograph by **Kevin Udy**, Colorado Clouds Blog — **CC BY-SA 3.0**. Converted to an R8 volume by `tools/convert_disney_cloud.py`; see `assets/disney_cloud/ATTRIBUTION.md`.
- Whale Girl (大肥鱼 v2) character model, PBR textures and `FISH2_posetest_jog` action: [azwosile/DeepSeek-whale-girl-3D](https://github.com/azwosile/DeepSeek-whale-girl-3D) — **CC BY-NC-SA 4.0** (non-commercial, share-alike; source repository code is MIT). Adapted into `assets/whale_girl/` by `tools/export_whale_girl_model.py` and `tools/pack_whale_girl_textures.py`; see `assets/whale_girl/ATTRIBUTION.md`.
- Whale Girl stage backdrop (`checker_base.png`, `checker_aux.png`, `shadow_blob.png`, `studio_sky.png`): procedurally generated by `tools/generate_whale_girl_backdrop.py` — **CC0**.
- RDR2-style cloud model: implementation inspired by the SIGGRAPH 2019 talk *Creating the Atmospheric World of Red Dead Redemption 2: A Complete and Integrated Solution* (Fabian Bauer, Rockstar Games; cloud architecture building on Horizon Zero Dawn's volumetric cloud model). No game assets are used: the runtime 2D weather map is generated live by the project's original CPU two-layer simulation (`projects/rdr2_clouds/src/WeatherSimulation.{h,cpp}`), and `assets/rdr2_clouds/` (128³ Perlin-Worley shape noise, 64³ Worley detail noise, plus a static reference weather map) is procedurally generated by `tools/generate_rdr2_cloud_assets.py` — **CC0**. Not affiliated with or endorsed by Rockstar Games or Take-Two Interactive.
- Physical sky and atmosphere model: implementation of *A Scalable and Production Ready Sky and Atmosphere Rendering Technique* (Sébastien Hillaire, EGSR 2020 / Computer Graphics Forum 39(4)) using the paper's Earth atmospheric coefficients (Rayleigh/Mie/ozone), transmittance LUT, multiple-scattering LUT and dynamic Sky-View LUT. `assets/rdr2_clouds/atmosphere_lut.h2d` is generated by `tools/generate_atmosphere_luts.py` from those published parameters — **CC0**, no third-party data included. Not affiliated with or endorsed by Epic Games.
- Stanford Dragon / DragonAttenuation (`stanford_dragon` project): Khronos glTF Sample Assets (Stanford Graphics Library license + CC0-1.0 for model assets; metadocumentation CC BY 4.0), adapted by `tools/import_stanford_dragon.py`; stage assets procedurally generated (CC0); see `assets/stanford_dragon/ATTRIBUTION.md`.
- Stanford Dragon `xyzrgb_dragon.obj` (`dragon_fog` project): classic Stanford Dragon scan from the Stanford 3D Scanning Repository, Stanford University Computer Graphics Laboratory (<http://graphics.stanford.edu/data/3Dscanrep/>; Brian Curless and Marc Levoy, *A Volumetric Method for Building Complex Models from Range Images*, SIGGRAPH 1996); user-supplied OBJ converted offline by `tools/import_xyzrgb_dragon.py` into `assets/xyzrgb_dragon/xyzrgb_dragon.model` (123 unused vertices removed, kept in its native Y-up orientation, scaled to 2.20 m, smooth normals computed); see `assets/xyzrgb_dragon/ATTRIBUTION.md`. Not affiliated with or endorsed by Stanford University.
- Water Pool assets (`assets/water_pool/deck_base.png`, `deck_aux.png`, `pool_sky.png`): procedurally generated by `tools/generate_water_pool_assets.py` — **CC0**; see `assets/water_pool/ATTRIBUTION.md`.
- Glass cup DSDF scene assets (`assets/glass_cup/studio_env.png`, `assets/glass_cup/table_wood.png`): procedurally generated by `tools/generate_glass_cup_assets.py` with NumPy and Pillow — **CC0**. The DSDF multi-interface ray tracer, analytic glass cup/water, three-plank walnut table, white plaster walls with white paneled wainscot/trim, black & white beveled checkerboard tile floor, single white-framed window, procedural garden view and ray-traced parallel sunlight patches / capsule shadow / caustics are original implementations in `shaders/scene.frag` and `projects/glass_cup/src/App.cpp`.
- BVH ray-traced gallery scene (`bvh_scene`): the geometry, materials, lights, SAH BVH builder, BVH data-texture packing, GPU traversal/ray tracer and HUD are original implementations in `projects/bvh_scene/src/App.cpp` and `shaders/scene.frag` — no third-party assets; dedicated to the public domain under **CC0**.
- PBR Book Chapter 8 sampling comparison (`pbr_sampling`): the analytic Cornell-style room, area light, spheres, RNG/low-discrepancy sequences, hemisphere/cosine/phong-lobe transformations, NEE/MIS integrators, GPU path tracer and HUD are original implementations in `projects/pbr_sampling/src/App.cpp` and `shaders/sampling_scene.glsl` — no external models or textures; dedicated to the public domain under **CC0**. Implementation follows the sampling and importance-sampling techniques described in *Physically Based Rendering: From Theory to Implementation*, Chapter 8 (no book assets or code are included).
- PBRT Chapter 10 ray differentials demo (`ray_differentials`): the analytic texture gallery, 512×512 CPU pattern texture, mirror sphere reflection differential propagation, glass sphere Fresnel reflection / Snell refraction differential propagation, textureGrad mip filtering and footprint debug heat-map are original implementations in `projects/ray_differentials/src/App.cpp` and `shaders/raydiff_scene.glsl` — no external models or textures; dedicated to the public domain under **CC0**. Implementation follows the ray-differential propagation and texture filtering techniques described in *Physically Based Rendering: From Theory to Implementation*, Chapter 10 (no book assets or code are included).
- PBRT Chapter 10 texture coordinate generation demo (`texture_mapping`): the analytic studio/pedestal, 2048×2048 CPU procedural atlas (walnut wood grain, blue-and-white porcelain medallion, brushed stainless steel, six art-deco ceramic tiles), six-tile explicit-UV ceramic cube, SDF porcelain vase with planar projection, walnut wood sphere with spherical mapping, octagonal moka pot (frustums, OBB handle, prism spout, brass safety valve, cylindrical brushed-steel mapping), GGX PBR with analytic studio environment, neighbor-pixel UV footprint `textureGrad` filtering, 2×2 supersampling and HUD are original implementations in `projects/texture_mapping/src/App.cpp` and `shaders/texmapping_scene.glsl` — no external models or textures; dedicated to the public domain under **CC0**. Implementation follows the texture coordinate generation techniques described in *Physically Based Rendering: From Theory to Implementation*, Chapter 10 (no book assets or code are included).
- PBRT Chapter 10.4 image texture + 10.5.4 bump mapping demo (`image_texture`): the 1024×1024 CPU ornamental-tile image with aligned alpha height field, 11-level RGBA mip evaluation, Point / Bilinear / Trilinear filters, EWA elliptical Gaussian filtering with maxAnisotropy 8, Repeat / Clamp / Black wrap modes, scale / invert evaluation, PBRT forward-difference bump mapping on the floor tiles (height FloatTexture sampling, perturbed dpdu/dpdv normals, cavity darkening and roughness modulation), footprint debug heat-map, analytic floor/orb/framed-panel studio scene, GGX shading and HUD are original implementations in `projects/image_texture/src/App.cpp` and `shaders/image_texture_scene.glsl` — no external models or textures; dedicated to the public domain under **CC0**. Implementation follows the image-texture, MIP-map filtering and bump-mapping techniques described in *Physically Based Rendering: From Theory to Implementation*, Chapter 10.4 and 10.5.4 (no book assets or code are included).
- PBRT Chapter 10.5.4 bump-mapped multi-tier floor hall (`bump_floor`): the two 2048×2048 CPU procedural atlases (colour: rosette / marble checker / border molding / slate mosaic; aux: height / cavity / roughness / metallic), analytic infinite plaza + border ring + three oriented tiled platforms, per-face tangent frames, forward-difference bump mapping, 4-tap soft box shadows, contact AO, metallic GGX shading, orbit camera (drag / wheel / auto-rotate), Lit/Height/Normal views, 2×2 supersampling and HUD are original implementations in `projects/bump_floor/src/App.cpp` and `shaders/bump_floor_scene.glsl` — no external models or textures; dedicated to the public domain under **CC0**. Implementation follows the bump-mapping techniques described in *Physically Based Rendering: From Theory to Implementation*, Chapter 10.5.4 (no book assets or code are included).
- PBRT Chapter 11.1 volume scattering processes demo (`dragon_fog`): the 3D signed-distance dragon volume (128×68×96 R8, generated offline from the Y-up converted Stanford `xyzrgb_dragon.obj` mesh by `tools/build_dragon_sdf.py`), the dark-gallery equirect backdrop (`tools/build_dragon_fog_sky.py`), analytic plinth and 0.60 m black/ivory checkerboard marble floor, ray-marched inhomogeneous fog with Beer–Lambert transmittance, two-lobe Henyey–Greenstein single scattering, 3D SDF soft volumetric shadows, SDF self-shadowing/AO, procedural patina, porcelain/jade subsurface approximation, orbit camera, spotlight controls and Final / Scatter-only / Fog-off views are original implementations in `projects/dragon_fog/src/App.cpp` and `shaders/dragon_fog_scene.glsl` — no external models or textures beyond the attributed Stanford `xyzrgb_dragon` asset; dedicated to the public domain under **CC0**. Implementation follows the volume-scattering techniques described in *Physically Based Rendering: From Theory to Implementation*, Chapter 11.1 (no book assets or code are included).
- Vulkan SDK, glslang/glslc.
- 本项目的窗口、数学、文本栅格化、渲染和热重载代码均为自包含实现，无 GLFW/GLM/stb/ImGui 依赖。
