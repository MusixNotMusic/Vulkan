# Vulkan Multi-Project · Solar System · Terrain Forest · Volumetric Clouds · Whale Girl PBR · Hot-Reload Framework

![solar system](docs/screenshot.png)

原生 **Win32 + Vulkan 1.3** 的多项目演示：太阳系模拟、程序化地形森林、基于 WDAS 真实云数据集的 PBR 体积云、鲸鱼女孩 PBR 渲染演示（棋盘地面 + 动画骨架），同时是一套**混合多项目**框架：

- 在线纹理地图（2K，Sun / 八大行星 / 月球 / 土星环 / 银河星空）
- 实时开普勒轨道、行星自转、地月系统、土星环
- 文字标注行星与轨道，HUD 显示选中天体资料
- 太阳视角的解析软阴影 + 土星环平面阴影 + 深度遮挡
- 4× MSAA、sRGB、ACES tone mapping、太阳辉光、镜头级相机对焦
- **程序化地形森林场景**：高度场地形、766 棵树、岩石、海水、程序化天空
- **PBR 体积云案例**：基于 **Walt Disney Animation Studios Cloud Data Set** 真实云密度数据（250×170×307 R8 三维纹理 + mip 链）；Beer-Lambert 消光、双叶 Henyey-Greenstein 相位、太阳方向步进自阴影、多重散射近似、深蓝天空背景
- **鲸鱼女孩 PBR 渲染演示（棋盘地面 + 动画骨架）**：从开源项目 [azwosile/DeepSeek-whale-girl-3D](https://github.com/azwosile/DeepSeek-whale-girl-3D) 的 `FISH2_rig_r002.blend` 导出蒙皮模型（151,217 tris / 63 骨骼 / 228 帧动作）；CPU 线性混合蒙皮 + 全骨骼叠加可视化；**Cook-Torrance GGX PBR**（反照率 + 法线 + 粗糙度 + 金属度贴图），普通平行光太阳 + 半球环境光 + ACES 色调映射；角色站在 **240 m 重复棋盘平面** 上（程序化 PBR 棋盘贴图、柔和接触阴影、程序化渐变天空；**不做体积渲染**）
- **共享 engine_core + 多个场景 DLL + 独立 exe** 的混合架构
- **Shader 热重载 + 多项目 C++ 热重载**，改代码/改 Shader 不重启

![terrain forest](docs/terrain_forest.png)

![volumetric clouds](docs/volumetric_clouds.png)

![whale girl](docs/whale_girl.png)

| 地球与月球 | 土星与环阴影 |
| --- | --- |
| ![earth](docs/earth.png) | ![saturn](docs/saturn.png) |

---

## 特性

### 太阳系
- Sun + 8 行星 + Moon，真实相对轨道周期、偏心率、轨道倾角、轴向倾角。
- 开普勒方程求解椭圆轨道（牛顿迭代），不是简单的圆周运动。
- 行星自转、土星环、地球云层（additive）、月球绕地。
- 行星半径/轨道距离做了可视化压缩，详见“尺度说明”。

### 查看每个行星
- 数字键 `1`-`8` 直接对焦，`0` 对焦太阳，`Tab` 循环切换。
- **鼠标左键点击行星**也可以选中。
- 自动构图：相机平滑移动到目标附近，并从向阳侧观察，避免太阳闯入近景。
- 相机平滑跟随运动中的行星，近景会自动锁紧跟踪避免拖影。
- 滚轮缩放、鼠标拖拽自由环绕。

### 地形森林
- 程序化 160 m × 160 m 高度场地形，200 × 200 网格，FBM + ridged noise + 径向衰减。
- 766 棵低多边形松树/阔叶树（固定种子），全部合并到一个 mesh，一次 draw call。
- 树影、岩石、山顶裸岩、岸边沙地烘焙进顶点色；海水使用径向顶点色渐变。
- 程序化 equirect 天空纹理 + 太阳方向辉光；Grass004 草地纹理平铺。
- 鼠标拖拽环绕、滚轮缩放、`WASD` 平移、`Shift` 加速、`Space` 自动环绕、`R` 重置。
- 树木数量由运行时地形过滤决定，HUD 显示实际计数（默认种子 766 棵）。

### PBR 体积云：WDAS Cloud 真实云模型
- 云体密度直接来自 **Walt Disney Animation Studios（WDAS）Cloud Data Set** 的 `wdas_cloud_eighth.vdb`（第八分辨率变体；官方完整 VDB 约 2.9 GB）。数据许可证为 **CC BY-SA 3.0**（© 2017 Disney Enterprises, Inc.），参考照片 Kevin Udy（CC BY-SA 3.0）。
- 复现流程：`tools/download_disney_cloud.py` 通过 HTTP Range 读取官方 2.8 GiB ZIP 的中央目录，只下载选定成员到 `build/disney_cloud_src/`；`tools/convert_disney_cloud.py` 用 OpenVDB Python 读取 `density` 网格，裁剪到 active 包围盒 `(-131,-41,-179)..(118,128,127)`，写出 250×170×307、`sqrt(density)` 8-bit 编码的 R8 体积文件（`V3D1` 头 + 12.44 MiB 数据，x 最快）。
- 引擎新增原生 **3D 纹理**支持：`fw::TEXTURE_VOLUME` / `TextureCache::loadVolumeFromFile` 创建 `VK_IMAGE_TYPE_3D`、`VK_FORMAT_R8_UNORM` 纹理，并在上传时生成盒式滤波 mip 链。
- 体积渲染（`shaders/cloud.frag`）：在模型世界包围盒（x -4..4 km，y 0.7..6.14 km，z -4.912..4.912 km，32 m/体素）内 ray-march；先与紧致的包围椭球求交，直接跳过约 41% 不命中云体的天空光线，并把命中光线的步进区间收紧到椭球弦长以减少步进开销；固定步中采样避免逐像素 dither 在旋转时产生“沸腾”噪点。Beer-Lambert 消光 + front-to-back 能量守恒积分；双叶 Henyey-Greenstein 相位 + 银边前向散射瓣；每个有密度采样点向太阳做 20 步（中画质）二次步进自阴影，并用 4 阶光学深度指数和近似多次散射，避免云体内部死黑。
- 细节与去噪：主光线在 `textureLod(..., 0.0)` 采样 mip 0 保留第八分辨率细节；太阳阴影步进在 `LOD 1.5` 采样预过滤密度，避免薄高密度壳层造成的盐粒状阴影噪声。
- 深蓝天空背景由 `cloud.frag` 解析生成（钴蓝到地平线浅蓝渐变，参考 Hyperion 参考图色调；低太阳时地平线带暖色晚霞）；ACES tone mapping。
- 4 个预设：**晴日 / 柔光 / 逆光 / 夕照**；方向键调节太阳仰角/方位角，`[` `]` 调曝光，`-` `=` 调密度。
- 3 档画质：低 **160×10** / 中 **320×20** / 高 **448×28**（主步进 × 太阳步数）；默认中画质在 1280×800、GTX 1650、Debug、关闭 VSync 下约 **95 FPS**（Release 更高）。
- HUD 显示 WDAS / Disney / CC BY-SA 3.0 / Kevin Udy 署名；完整归属与修改说明见 `assets/disney_cloud/ATTRIBUTION.md`。

### 鲸鱼女孩 PBR 渲染演示（棋盘地面 + 动画骨架）
- 模型来自开源仓库 [azwosile/DeepSeek-whale-girl-3D](https://github.com/azwosile/DeepSeek-whale-girl-3D)（CC BY-NC-SA 4.0，仅限非商用）：由 `FISH2_rig_r002.blend` 导出 8 个蒙皮子网格（151,217 三角形、63 根骨骼、每顶点 4 权重）与 `FISH2_posetest_jog` 动作的 228 帧（24 fps）采样，见 `tools/export_whale_girl_model.py`。
- **标准光照（不做体积渲染）**：场景关闭体积云（`cloud.enabled = 0`，不加载 WDAS 云体积）；角色站在原点处 240 m × 240 m 的棋盘平面上，使用**普通平行光太阳**（`lightPosition` 位于相机 + 太阳方向 × 500 km）+ **半球环境光**（天空顶光 + 棋盘地面反弹光，随太阳仰角变暖）+ ACES 色调映射；背景为程序化 equirect 渐变天空（`sky.frag`，`skyTint` 随日落转暖），脚下有随风向偏移的柔和椭圆接触阴影，模型正常落地站立。
- **棋盘舞台**：单 quad 平面 + 512² 程序化棋盘 PBR 贴图对（2×2 格，0.35 m/格，UV 平铺至 240 m，mip 链自动消摩尔纹），浅灰/深灰蓝两色格带不同粗糙度（0.62 / 0.52）；平面走 `MATERIAL_PBR` 管线，与角色共享同一套 GGX 光照。贴图、天空、阴影遮罩由 `tools/generate_whale_girl_backdrop.py` 生成（CC0）。
- **动画与骨架**：CPU 线性混合蒙皮（每帧 155k 渲染顶点）；默认 `2` 待机（角色原地站立，程序化呼吸/摆尾/发丝摆动，脚不离开地面）；`1` 播放 `FISH2_posetest_jog` 动作（24 fps）、`3` 绑定姿势 A-pose；`K` 显示/隐藏骨架叠加层（63 根骨骼按部位着色：脊柱青、手臂绿、腿琥珀、发丝粉、鱼尾紫）与 8 个骨骼文字标签（头/胸/腰/双手/双脚/鱼尾），叠层使用无深度测试混合管线，可透视角色单独观察。
- **PBR**：`MATERIAL_PBR` 管线使用 GGX 法线分布 + Smith 几何项 + Schlick 菲涅尔的金属度-粗糙度模型；基础贴图（sRGB 反照率 + A 通道粗糙度）与辅助贴图（切线空间法线 + A 通道金属度）通过 `attachAuxTexture` 绑定到同一个 set 1 描述符集；法线贴图用屏幕导数构造 cotangent frame（顶点不含切线）；太阳辐射与体积云共用 `SUN_ENERGY = 12.5` 与 ACES。
- **光照预设**：`4`-`7` 晴日 / 柔光 / 逆光 / 夕照（调整太阳仰角、方位角、曝光、环境光与天空色偏），方向键调整太阳仰角/方位角，`[` `]` 调整曝光；拖拽环绕角色、滚轮缩放（1.15–12 m）、`O` 自动环绕、`Space` 暂停动画、`R` 重置。
- Release、1280×800、GTX 1650、关闭 VSync 实测约 163 FPS（600 帧 ≈ 3.7 s）。
- 角色贴图由 Tripo PBR 贴图组与 `FISH2_body_tex_f004.png` 经 `tools/pack_whale_girl_textures.py` 降采样到 2048² 并打包为 `base` / `aux` 两张 RGBA；署名与修改说明见 `assets/whale_girl/ATTRIBUTION.md`，HUD 同步显示。

### 文字标注
- 每个行星中文 + 英文名称，3D 锚点投影到屏幕。
- 每条轨道有轨道名称（如水星轨道、土星轨道）。
- 文字使用 GDI 运行时栅格化，纹理缓存，支持中文与高 DPI。
- 屏幕空间碰撞避让：标签不会互相覆盖，也会避开 HUD。
- 标签带柔和阴影；选中行星/轨道使用金色高亮。
- 轨道在近距离自动淡出，避免粗大的轨道带横穿行星特写。

### 材质、光照、阴影
- WIC 解码 JPG/PNG；sRGB 纹理 + GPU 生成 mipmap。
- Blinn-Phong 漫反射/高光 + 相机补光 + 轮廓光 + 环境光。
- **解析球体阴影**：太阳是点光源，对每个片元检测其他球体是否遮挡，得到日食/月食级别的柔和本影与半影；无 shadow map 分辨率限制。
- **土星环阴影**：射线与环平面求交，按径向环带生成柔和条纹阴影投在土星表面。
- **深度遮挡**：4× MSAA 深缓冲，行星、环、轨道之间正确遮挡。
- 天空球/星空 + 太阳辉光在 sky shader 中完成；ACES tone mapping。

### 工程
- Vulkan 1.3 dynamic rendering、2 frames in flight、每帧动态顶点/索引缓冲。
- Shader 运行时 `glslc` 编译；错误保留上一个可用管线。
- **混合架构**：
  - `engine_core` 静态库：窗口、Vulkan、纹理、文字、渲染、热重载。
  - 场景项目编译为独立 DLL（`solar_system.dll`、`scene_template.dll`、`terrain_forest.dll`、`volumetric_clouds.dll`、`whale_girl.dll`），由统一 runner 通过 `--project` 选择并热重载。
  - 独立 exe 项目（`StandaloneDemo.exe`）通过公共 `AppEntryPoints` 内建场景，链接 `engine_core`，不走 DLL。
- 新项目只需增加源码和 manifest 条目，不需要改引擎。
- Debug 默认启用 Khronos validation。

---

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

---

## 快速开始

```powershell
.\dev.cmd                              # 默认项目：solar_system
.\dev.cmd -Project scene_template      # 第二个场景项目
.\dev.cmd -Project terrain_forest      # 地形森林
.\dev.cmd -Project volumetric_clouds   # PBR 体积云
.\dev.cmd -Project whale_girl          # 鲸鱼女孩 PBR 渲染演示（棋盘地面 + 动画骨架）
```

`dev.cmd` 会：

1. 自动定位 Visual Studio 环境并 configure/build；
2. 启动 runner，并传入 `--project <id>`；
3. 监听 `projects/<id>/src`，保存 `App.cpp` 后自动编译对应的项目 DLL；引擎约 1 秒内热切换；
4. 关闭窗口后停止监听。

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
build/debug/bin/terrain_forest.dll
build/debug/bin/volumetric_clouds.dll
build/debug/bin/whale_girl.dll
build/debug/bin/StandaloneDemo.exe
build/debug/bin/shaders/
build/debug/bin/assets/textures/
build/debug/bin/shader_cache/
```

> PowerShell 执行策略受限时使用 `dev.cmd` / `build.cmd`，已带 `-ExecutionPolicy Bypass`。

如果习惯 Visual Studio，可直接“打开文件夹”（VS 的 CMake 集成），或：

```powershell
cmake -S . -B build/vs -G "Visual Studio 17 2022" -A x64
cmake --build build/vs --config Debug
```

### Git Bash / MSYS2

在 Git Bash 中可以直接使用根目录的 `.sh` 启动器，不需要手动进入 Visual Studio 开发人员命令行：

```bash
./dev.sh                                  # 默认 solar_system
./dev.sh --project scene_template         # 第二个场景项目
./dev.sh --project scene_template --frames 180
./build.sh                                # Debug 构建（全部项目）
./run.sh                                  # 构建并运行默认项目
./build.sh -Config release
```

也可以直接运行已构建的 exe：

```bash
./build/debug/bin/VulkanFramework.exe --project solar_system --frames 180
./build/debug/bin/StandaloneDemo.exe --frames 180
```

这些脚本只是用 `cygpath` 转换路径后调用现有 PowerShell 工具链，无需额外安装依赖（Git for Windows 自带 `powershell.exe` 和 `cygpath`）。

> 如果从压缩包/非 git 方式复制后提示 `Permission denied`：
> `chmod +x dev.sh build.sh run.sh`，或用 `bash dev.sh` 启动。

---

## 多项目架构

### 启动不同项目

```powershell
# 默认项目
VulkanFramework.exe

# 太阳系
VulkanFramework.exe --project solar_system

# 第二示例项目（旋转地球方块）
VulkanFramework.exe --project scene_template

# 地形森林
VulkanFramework.exe --project terrain_forest

# PBR 体积云
VulkanFramework.exe --project volumetric_clouds

# 鲸鱼女孩 PBR 渲染演示（棋盘地面 + 动画骨架）
VulkanFramework.exe --project whale_girl

# 独立 exe 项目（内置场景，不加载 DLL）
StandaloneDemo.exe

# 查看所有已注册场景项目
VulkanFramework.exe --list-projects
```

场景项目注册在 `projects/projects.manifest`：

```
solar_system|Solar System
scene_template|Scene Template
terrain_forest|Terrain Forest
volumetric_clouds|Volumetric Clouds
whale_girl|Whale Girl PBR Stage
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

项目之间共享 `engine_core`、`shaders/`、`assets/` 和渲染器；如果需要完全不同的渲染管线，可参考 `projects/standalone_demo`，创建自己的 exe 并链接 `engine_core`。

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
| 内置场景 exe | `StandaloneDemo.exe` | 示例/模板，链接 `engine_core` 不走 DLL |

| 场景项目 DLL | 独立 exe |
| --- | --- |
| ![scene template](docs/scene_template.png) | ![standalone](docs/standalone.png) |

---

## 操作

| 输入 | 功能 |
| --- | --- |
| `Esc` | 退出 |
| `0` | 聚焦太阳 |
| `1` - `8` | 聚焦水星 → 海王星 |
| `Tab` | 循环选择天体 |
| 鼠标左键点击行星 | 聚焦该行星 |
| 鼠标左键拖拽 | 环绕相机 |
| 滚轮 | 缩放 |
| `Space` | 暂停/继续 |
| `←` / `→` | 降低/提高时间流速 |
| `L` | 显示/隐藏文字标签 |
| `O` | 显示/隐藏轨道 |
| `H` | 显示/隐藏 HUD |
| `R` | 重置时间、相机和显示选项 |
| `F5` | 强制重新编译全部 shader 并重建管线 |
| `F6` | 强制重新加载当前场景项目 DLL（独立 exe 无效果） |

太阳系项目中，HUD 显示当前聚焦天体的真实数据；标题栏显示 App 名称、GPU、FPS、热重载次数。

`scene_template` 和 `StandaloneDemo` 使用相同的鼠标拖拽/滚轮/Space 相机控制。

`terrain_forest` 使用独立的探索相机：

| 输入 | 功能 |
| --- | --- |
| 鼠标左键拖拽 | 环绕相机 |
| 滚轮 | 缩放（14 - 180 m） |
| `W` / `A` / `S` / `D` | 平移观察点 |
| `Shift` | 加速移动 |
| `Space` | 自动环绕开/关 |
| `R` | 重置相机 |
| `F5` / `F6` | 重编译 Shader / 重载场景 DLL |

`volumetric_clouds` 体积云相机与参数控制：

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
| `-` / `=` | 降低 / 提高云密度（消光系数） |
| `1` - `4` | 晴日 / 柔光 / 逆光 / 夕照 |
| `V` | 循环画质（低 160×10 / 中 320×20 / 高 448×28） |
| `Space` | 自动环绕开/关 |
| `R` | 重置相机、预设与画质 |

`whale_girl` 鲸鱼女孩 PBR 渲染演示控制：

| 输入 | 功能 |
| --- | --- |
| 鼠标左键拖拽 | 环绕角色 |
| 滚轮 | 缩放（1.15 - 12 m） |
| `1` | 动作 `FISH2_posetest_jog`（24 fps 骨骼动画） |
| `2` | 待机 Idle（默认：原地站立 + 程序化呼吸、摆尾、发丝摆动） |
| `3` | 绑定姿势 Rest（A-pose，便于查看骨架） |
| `K` | 显示 / 隐藏骨架叠加层与骨骼标签（默认隐藏） |
| `Space` | 暂停 / 继续动画 |
| `4` - `7` | 晴日 / 柔光 / 逆光 / 夕照 光照预设 |
| 方向键 `↑` `↓` / `←` `→` | 调整太阳仰角 / 方位角 |
| `[` / `]` | 降低 / 提高曝光 |
| `O` | 自动环绕开/关 |
| `R` | 重置相机、动作、预设与骨架显示 |

---

## 纹理与版权

纹理位于 `assets/textures/`，体积云密度数据位于 `assets/disney_cloud/`，鲸鱼女孩模型与 PBR 贴图位于 `assets/whale_girl/`：

**太阳系** — 来源 **Solar System Scope**：

- https://www.solarsystemscope.com/textures/
- 作者：INOVE / Solar System Scope
- 许可证：**CC BY 4.0**（https://creativecommons.org/licenses/by/4.0/）
- 完整文件列表与说明：`assets/textures/ATTRIBUTION.md`

**地形森林**：

- `terrain_grass.jpg` — [ambientCG Grass004](https://ambientcg.com/view?id=Grass004)，**CC0 1.0**。
- `day_sky.png` — 由 `tools/generate_sky.py` 程序化生成，可随时重建。

**体积云（WDAS Cloud 数据集）**：

- `assets/disney_cloud/wdas_cloud_eighth_density.r8v` — 由 WDAS Cloud Data Set 的 `wdas_cloud_eighth.vdb` 转换的 250×170×307 R8 三维密度纹理（12.44 MiB）。原数据 **© 2017 Disney Enterprises, Inc.**，**CC BY-SA 3.0**（https://creativecommons.org/licenses/by-sa/3.0/）；参考照片 **Kevin Udy**，Colorado Clouds Blog（https://coclouds.com/436/cumulus/2012-07-26/），同为 **CC BY-SA 3.0**。
- 来源仓库：https://github.com/datalad-datasets/disneyanimation-cloud ；官方归档：https://assets.disneyanimation.com/wdas_cloud.zip （`wdas_cloud/README.txt`）。
- 修改说明：仅提取 `density` 网格、裁剪到 active voxel 包围盒并做 `sqrt` 8-bit 编码（`V3D1` 头）；适配后的体积文件按相同 CC BY-SA 3.0 许可分发。完整署名与许可链接：`assets/disney_cloud/ATTRIBUTION.md`。
- 天空背景、辐射传输着色器与 HUD 为本项目原创实现（`shaders/cloud.frag`、`projects/volumetric_clouds/src/App.cpp`）。

**鲸鱼女孩（大肥鱼 v2）** — 来源 [azwosile/DeepSeek-whale-girl-3D](https://github.com/azwosile/DeepSeek-whale-girl-3D)：

- `assets/whale_girl/fish2.model` — 由 `大肥鱼第二版/装配/FISH2_rig_r002.blend` 导出的蒙皮网格、63 骨骼与 `FISH2_posetest_jog` 动作采样（`tools/export_whale_girl_model.py`）。
- `assets/whale_girl/whale_{body,outfit,parts}_{base,aux}.png` — 由 `FISH2_body_tex_f004.png` 及 `大肥鱼第二版/生成模型/` 的 Tripo PBR 贴图组降采样并打包（`tools/pack_whale_girl_textures.py`）。
- `assets/whale_girl/{checker_base,checker_aux,shadow_blob,studio_sky}.png` — 棋盘舞台的程序化背景资源，由 `tools/generate_whale_girl_backdrop.py` 生成（CC0，无第三方素材）。
- 许可：角色图像、模型、贴图与 Blender 工程采用 **CC BY-NC-SA 4.0**（仅限非商用，相同方式共享；源仓库代码为 MIT）；改编后的模型/贴图按相同许可分发，详见 `assets/whale_girl/ATTRIBUTION.md`。项目名称不代表 DeepSeek、Tripo 或 Blender 官方背书。`whale_girl` 的 HUD 内也会显示署名。

应用 HUD 内也会显示对应来源。需要重新下载/重建资源：

```powershell
.\tools\download_textures.ps1        # 太阳系纹理 + Grass004
python tools\generate_sky.py         # 重建地形场景天空
python tools\download_disney_cloud.py  # 按 Range 下载 WDAS 选定文件到 build/disney_cloud_src
micromamba run -p build/vdb_env python tools\convert_disney_cloud.py  # 需要 OpenVDB Python，重建 .r8v
# 已存在则跳过；-Force 覆盖
```

`convert_disney_cloud.py` 的转换环境可用 conda-forge 创建：
`micromamba create -p build/vdb_env -c conda-forge python=3.11 openvdb numpy`。

纹理通过 Windows Imaging Component (WIC) 解码，无需 stb_image；sRGB 纹理在 GPU 上生成完整 mipmap 链，远景不会闪烁。
体积云 R8 体积文件由引擎校验 `V3D1` 头后上传为 3D 纹理，并在 CPU 端生成完整盒式滤波 mip 链（`TEXTURE_VOLUME`）。

---

## 尺度说明

为了画面可读性，本项目不是严格的天文尺度：

- 行星半径比真实比例放大很多（否则全部是不可见的点）。
- 轨道距离压缩到 4.3 - 25.5 场景单位，太阳半径 1.85。
- 月球轨道距离/周期、行星自转速度均为可视化调整值。
- 轨道周期使用真实相对比例（水星 0.241 年、海王星 164.8 年），默认时间流速 **0.05 年/秒**；必要时用左右键加速。
- 阴影是按当前场景尺度计算的几何阴影，不是天文观测数据。

地形森林采用独立尺度：地形 160 m × 160 m、200 × 200 网格，主峰约 33.7 m，
树木 5 - 10 m，水面平面半径 5 km。树影是烘焙到顶点色的软阴影，不是实时
shadow map；这是当前渲染器的有意取舍。

体积云案例直接使用真实的 WDAS 云模型：250×170×307 体素，每体素 32 m，世界包围盒
x -4..4 km、y 0.7..6.14 km、z -4.912..4.912 km；默认相机距云约 9.4 km。
密度来自 eighth 分辨率变体，转换时只做裁剪与编码、未改变云体形状。深蓝
天空背景为解析生成（不含海面/地平线）。辐射传输参数（消光系数、HG 各向异性、
多散射权重）为实时可交互展示做了调校，不是 Hyperion 离线路径追踪的逐项复刻，
也不是气象模式输出。

---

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
│     ├─ TextureCache.*      # WIC 2D 图片 + R8 3D 体积上传、mipmap、sRGB、描述符缓存
│     ├─ TextRenderer.*      # GDI 文字栅格化、标签/HUD 布局、碰撞避让
│     ├─ ImageIO.*           # WIC 解码为 RGBA8
│     ├─ ShaderCompiler.*    # glslc、mtime 轮询、错误回退
│     ├─ HotModule.*         # 项目 DLL 原子热切换
│     └─ FileWatcher.*       # DLL mtime 防抖
├─ runner/main.cpp           # VulkanFramework.exe：--project 选择场景 DLL
├─ projects/
│  ├─ projects.manifest      # 场景项目注册表（id|显示名）
│  ├─ solar_system/          # 太阳系场景 DLL
│  │  ├─ CMakeLists.txt
│  │  └─ src/App.cpp
│  ├─ scene_template/        # 第二示例场景 DLL
│  ├─ terrain_forest/        # 程序化地形 + 森林场景 DLL
│  ├─ volumetric_clouds/     # PBR 体积云场景 DLL
│  ├─ whale_girl/            # 鲸鱼女孩 PBR 棋盘舞台 + 动画骨架场景 DLL
│  └─ standalone_demo/       # 独立 exe（内置 AppEntryPoints）
├─ cmake/
│  ├─ ProjectHelpers.cmake   # fw_add_scene_project / fw_stage_runtime
│  └─ ProjectRegistry.h.in   # 生成项目注册头文件
├─ shaders/
│  ├─ scene.vert / scene.frag    # 行星、环、轨道、光照、阴影、ACES；GGX PBR + 法线贴图 + 云密度/云海雾气融合
│  ├─ sky.vert / sky.frag        # 星空/天空纹理 + 太阳辉光 + 可调 skyTint 色调
│  ├─ cloud.frag                 # WDAS 体积云：3D 纹理采样、Beer-Lambert、HG 相位、太阳步进、深蓝天空背景
│  └─ text.vert / text.frag      # 文字 billboard
├─ assets/textures/          # 2K 行星纹理 + 草地纹理 + 程序化天空 + ATTRIBUTION.md
├─ assets/disney_cloud/      # WDAS 云密度三维纹理（.r8v）+ ATTRIBUTION.md
├─ assets/whale_girl/        # 鲸鱼女孩蒙皮模型 fish2.model + PBR 贴图对 + 棋盘/天空/阴影程序化资源 + ATTRIBUTION.md
├─ tools/
│  ├─ build.ps1 / dev.ps1     # dev.ps1 支持 -Project
│  ├─ vs-env.ps1
│  ├─ download_textures.ps1
│  ├─ generate_sky.py         # 生成地形场景 equirect 天空
│  ├─ download_disney_cloud.py # Range 下载 WDAS VDB/参考文件
│  ├─ convert_disney_cloud.py # OpenVDB 密度 → .r8v 体积
│  ├─ export_whale_girl_model.py    # Blender 导出 FISH2_rig_r002 → fish2.model
│  ├─ pack_whale_girl_textures.py   # Tripo/FISH2 PBR 贴图 → base/aux 打包
│  ├─ generate_whale_girl_backdrop.py # 棋盘底/法线/接触阴影/渐变天空 → PNG
│  └─ package_release.ps1     # 多项目发布包
├─ packaging/                 # 发布包 README / third-party notices
├─ docs/                      # 截图
├─ CMakeLists.txt / CMakePresets.json
├─ dev.cmd / build.cmd        # Windows 命令提示符
├─ package.cmd                # Windows 打包
├─ dev.sh / build.sh / run.sh / package.sh # Git Bash / MSYS2
└─ dist/                      # 生成的发布包（.gitignore）
```

---

## 渲染管线

### 场景数据
每帧 App 提供：

```cpp
fw::FrameOutput {
    viewProj, cameraPosition;
    lightPosition, lightIntensity, lightColor;
    ambientColor, exposure;
    skyTextureId;
    CloudSettings cloud;  // 体积云开关/消光密度/银边/主步进/太阳步数（其余字段保留占位）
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
- 每个 `MeshDraw`：顶点/索引、`model`、纹理 id、材质 flags、base color、specular/emissive/roughness、metallic（ABI v4，PBR 金属度倍率）、阴影球（center + radius）。
- 顶点布局：`position + normal + color + uv`（44 bytes）。
- 每帧最多 64 个 mesh、32 个世界标签、12 行 HUD、16 个阴影球。
- 轨道用程序生成的扁平 ribbon 三角形（512 段），避免线段宽度限制。
- 体积云由 `cloud.frag` 绘制全屏 pass，绑定 `skyTextureId` 指向的 3D R8 密度纹理（带 mip 链）；`cloud.enabled = 0` 时使用普通 `sky.frag`。
- `volumetric_clouds` 不提交任何 mesh，只输出全屏体积云与 HUD 文字；深蓝天空背景与晚霞色带直接由 `cloud.frag` 生成。
- `whale_girl` 在同一帧提交：棋盘地面（1 个 `MATERIAL_PBR` quad，程序化棋盘贴图平铺）+ 3 个 `MATERIAL_PBR` 角色网格（身体 / 女仆装 / 鱼尾配件，CPU 蒙皮后的动态顶点）+ 1 个 `MATERIAL_UNLIT | MATERIAL_TRANSPARENT` 接触阴影 quad + 可选的 `MATERIAL_UNLIT | MATERIAL_OVERLAY` 骨架叠加网格；**不启用**体积云（`cloud.enabled = 0`），仅用 `sky.frag` 渐变天空 + 平行光太阳 + 半球环境光的常规 PBR 光照。

### 每帧流程
1. 等待 frame fence、acquire swapchain image。
2. 上传 App 顶点/索引到 per-frame host-visible buffer。
3. 更新 UBO：viewProj、逆矩阵、相机、太阳、曝光、阴影球、环参数、云参数、PBR 环境光与云雾参数；并把当前云体积（或空体积）写入 scene-set binding 1。
4. 生成文字纹理/屏幕四边形；GDI 结果按字符串缓存。
5. 录制作业：
   - 布局转换 → dynamic rendering（清屏 + 清 4× MSAA 深度）
   - 全屏 sky pass（`skyTextureId != 0` 时星空 + 太阳辉光）或全屏 cloud pass（`cloud.enabled != 0` 时体积云 + 亮蓝天空背景）
   - opaque 行星/太阳/PBR 角色 → transparent 轨道/环/HUD 衬底 → additive 云层 → overlay（骨架叠加，关闭深度测试）
   - 文字 pass（4× MSAA，alpha blend）
   - resolve 到 swapchain → present（`--screenshot` 时先拷贝到回读缓冲并写出 32 位 TGA）
6. 提交、present；处理 out-of-date/suboptimal。

### 纹理
- `TextureCache` 按绝对路径缓存；App 热重载不会重复上传。
- `EngineApi::loadTexture(relativePath, flags)` 从 assets 目录解析。
- flags：`fw::TEXTURE_SRGB`、`fw::TEXTURE_CLAMP`、`fw::TEXTURE_VOLUME`（3D 体积）。
- 2D 纹理上传使用 immediate command buffer；mipmap 用 `vkCmdBlitImage` 生成；失败回退到白色纹理。
- `TEXTURE_VOLUME` 读取 `V3D1` 头 + 紧致 R8 体素（x 最快、y、z），校验尺寸后创建 `VK_IMAGE_TYPE_3D`（`R8_UNORM`），CPU 生成盒式滤波 mip 链并逐级上传；`cloud.frag` 用 `sampler3D` + `textureLod` 采样。
- 文字纹理单独生成 alpha mask（RGB 白色），线性采样 + clamp。
- ABI v4：TextureCache 的 set 1 描述符集扩展为两个采样绑定（binding 0 基础贴图，binding 1 默认白图）。`EngineApi::attachAuxTexture` 把辅助贴图写入基础贴图的 binding 1，`MATERIAL_PBR` 用同一套管线布局同时采样 base（sRGB 反照率 + 粗糙度 alpha）与 aux（法线 + 金属度 alpha）；同时创建一个 1×1×1 空体积纹理，在未启用云时绑定到 scene-set binding 1，保证描述符类型匹配。
- PBR 法线贴图不依赖顶点切线：`scene.frag` 用 `dFdx/dFdy` 的 cotangent frame 将切线空间法线转到世界空间；环境光由 `pbrSkyAmbient` / `pbrGroundAmbient` 半球插值 + 反射方向环境近似 + 粗糙度衰减得到。
- 云雾融合（`scene.frag` 的 `cloudFogAt`，仅在 `cloud.enabled != 0` 时生效；`volumetric_clouds` 可用，新的 `whale_girl` 棋盘舞台关闭它）：(1) 若片元位于 WDAS 云体内（同一 3D 密度纹理），向相机方向累积 10 步光学深度并混入与 `cloud.frag` 一致的多重散射云色；(2) 在 `cloudMistHeight` 附近用 4 阶 fbm 生成流动的 billow 云面，9 步积分局部消光。
- `sky.frag` 的采样颜色与太阳辉光乘以 `skyTint`（`FrameOutput::skyTint`，默认 `1,1,1` 不影响其他场景）；`whale_girl` 的夕照/逆光预设据此把天空调成暖橙/紫灰暮色。
- `--screenshot <path>` 在最后一帧（`--frames N` 的第 N 帧，或无限模式第 61 帧）把 swapchain 图像拷贝到 host-visible 缓冲并写出 32 位 TGA（swapchain 增加 `TRANSFER_SRC` 用途）。
- 动态 HUD 文字纹理使用上限 128 条的 LRU 缓存；淘汰条目通过 `releaseTexture()` 交给 `TextureCache` 延迟 2 帧（等对应 fence 完成）再销毁并复用槽位；新文字纹理由 `recordPendingUploads()` 直接录进当前帧命令缓冲上传，不再在录制中途做阻塞的 immediate 上传/等待。相机旋转时 HUD 数值持续变化也不会耗尽 512 纹理池或产生同步卡顿。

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

### 颜色
- swapchain 使用 `B8G8R8A8_SRGB`。
- 纹理采样为线性；光照在 HDR 数值域叠加。
- ACES tone map + exposure（`ambient.w`）。
- 文字使用 UI 颜色，单独做 sRGB→linear 后 alpha blend，不参与场景 tone map。

---

## 热更新

### Shader 热重载
- 启动时 `ShaderCompiler` 用 `glslc` 编译 `shaders/`（`--target-env=vulkan1.3 -g`），SPIR-V 缓存到 `bin/shader_cache/`。
- 每 0.4 秒轮询源文件 mtime，只编译变化的文件。
- 任一场景/天空/体积云/文字 shader 成功编译 → `vkDeviceWaitIdle` → 重建全部 graphics pipeline。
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
- `StandaloneDemo.exe` 是内建场景，不经过 DLL；F6 不生效，修改后需要重新编译 exe。

### 边界
- App 中不要创建 Vulkan 对象；不要跨 DLL 边界抛异常。
- 不要在模块中起线程，除非 `fwAppShutdown` 完整清理。
- `MeshDraw`/`LabelDraw` 中的指针只在 `fwAppFrame` 调用期间有效；引擎立即拷贝。
- 修改 `engine/` 或 `AppApi.h` 需要重启；新增源文件后需要重新 configure。

---

## App 接口（v4）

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
| `MATERIAL_OVERLAY` | 屏幕叠加：关闭深度测试/写入、alpha 混合，最后绘制（骨架叠加） |

标签/HUD：

```cpp
out->labels[out->labelCount++] = {position, color, 22.0f, "地球 Earth"};
out->overlays[out->overlayCount++] = {"太阳系模拟", 0.025f, 0.03f, 26.0f, color};
```

体积云（v3 的 `CloudSettings`，WDAS 模型）：

```cpp
// wdas_cloud_eighth_density.r8v：V3D1 头 + 250×170×307 sqrt 编码 R8 密度
out->skyTextureId = cloudVolume;       // fw::TEXTURE_CLAMP | fw::TEXTURE_VOLUME
out->cloud.enabled = 1;
out->cloud.density = 1.0f;             // 消光系数倍率
out->cloud.silver = 1.0f;              // 银边前向散射权重
out->cloud.steps = 320.0f;             // 主光线步数（中画质）
out->cloud.lightSteps = 20.0f;         // 太阳方向阴影步数
// coverage/baseAltitude/topAltitude/wind/noiseScale/detail 为早期程序化版本保留字段，
// WDAS 云 shader 使用固定模型包围盒，不读取这些字段。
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

`FW_APP_ABI_VERSION` 为 4（v4 新增：`MeshDraw::metallic`、`MATERIAL_PBR` / `MATERIAL_OVERLAY`、`FrameOutput` 的 PBR 环境光、云雾字段与 `skyTint`、`EngineApi::attachAuxTexture`）；修改 `AppApi.h` / `engine/` 后所有场景 DLL 与 `StandaloneDemo` 需要一起重新编译。

矩阵、光照、阴影球、环参数和云参数见 `engine/include/framework/AppApi.h`。

---

## 扩展建议

1. **PBR / 法线贴图**（已实现，见 `MATERIAL_PBR`）：后续可加显式顶点切线、预滤波环境贴图（split-sum IBL）与屏幕空间接触阴影。
2. **阴影**：当前 `whale_girl` 用椭圆 blob 接触阴影；可进一步增加平行光 shadow map 让角色/裙摆投影到棋盘地面，或给棋盘平面加平面反射。
3. **Bloom / 后处理**：场景改成 HDR offscreen，做 bright-pass + blur + composite；太阳辉光目前由 sky shader 模拟。
4. **行星大气散射**：为地球/气态巨行星增加 Fresnel 大气壳。
5. **真实星历**：用 J2000 根数或 NASA SPICE 替换当前压缩轨道；注意尺度。
6. **卫星系统**：木星/土星卫星、多环系统。
7. **UI**：接入 ImGui 或自绘面板，显示详细天体资料。
8. **资源系统**：将 App 的每帧顶点数据改成引擎侧 mesh handle，减少重复拷贝。

---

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

冒烟测试：

```powershell
.\build\debug\bin\VulkanFramework.exe --project solar_system --frames 180 --vsync off
.\build\debug\bin\VulkanFramework.exe --project scene_template --frames 60 --vsync off
.\build\debug\bin\VulkanFramework.exe --project terrain_forest --frames 60 --vsync off
.\build\debug\bin\VulkanFramework.exe --project volumetric_clouds --frames 60 --vsync off
.\build\debug\bin\VulkanFramework.exe --project whale_girl --frames 60 --vsync off --screenshot whale.tga
.\build\debug\bin\StandaloneDemo.exe --frames 60 --vsync off
```

---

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
│  ├─ terrain_forest.dll
│  ├─ volumetric_clouds.dll
│  ├─ whale_girl.dll
│  ├─ StandaloneDemo.exe
│  ├─ shaders/ assets/
│  ├─ glslc.exe vulkan-1.dll
│  ├─ MSVCP140.dll VCRUNTIME140*.dll
│  ├─ start.cmd start-*.cmd README.txt
│  └─ THIRD_PARTY_NOTICES.txt ...
├─ VulkanSolarSystem-win64.zip       # 分发包
└─ SHA256SUMS.txt
```

发布包已经包含：

- Release 构建的 runner + 全部场景项目 DLL + 独立 exe
- GLSL shader + 在线纹理
- `glslc.exe`（Shader 热重载，不需要 Vulkan SDK）
- `vulkan-1.dll`（app-local loader）
- VC++ 运行库（不需要安装 VC++ Redistributable）
- 每个项目的 `start-<id>.cmd`、中文 README、第三方许可证说明

解压后双击 `start.cmd`（默认太阳系）或 `start-scene_template.cmd` / `start-terrain_forest.cmd` / `start-volumetric_clouds.cmd` / `start-whale_girl.cmd` / `start-standalone.cmd`；
目标机器仍需要支持 Vulkan 1.3 的显卡驱动。

> 发布包目录需要可写（会创建 `shader_cache/`、`hot_modules/`）。
> 不要只拷贝 exe；整个 `VulkanSolarSystem-win64` 文件夹一起分发。

---

## 常见问题

**为什么纹理不显示 / 全是白球？**
确认 `assets/textures/` 文件存在（或运行下载脚本），并检查控制台是否输出 `[texture] ...` 日志。WIC 需要 COM 初始化；引擎已处理。

**Git Bash 中无法执行 `./dev.sh`**
请使用 Git for Windows 自带的 Git Bash（不是 WSL 的 `/bin/bash`），确认 `powershell.exe` 可用。若提示 `Permission denied`，执行 `chmod +x dev.sh build.sh run.sh` 或使用 `bash dev.sh`。`cygpath` 用于把 `/e/...` 路径转换成 PowerShell 可识别的 `E:\...` 路径。

**启动时出现 Epic / EOS Overlay 的 loader JSON 错误**
机器上 Epic Online Services 的隐式 Vulkan layer 注册项指向了不存在的文件；与项目无关，可删除对应注册表项或忽略。

**修改项目代码没有热切换**
请通过 `dev.cmd -Project <id>` 启动，或手动 `cmake --build --target <id>`；也可以按 `F6` 强制重载。构建失败时旧模块继续运行。独立 exe（StandaloneDemo）需要重新编译。

**修改 Shader 后报错**
看控制台 glslc 输出；旧管线会继续渲染。修复保存后约 0.5 秒自动恢复，或按 `F5`。

**FPS 只有 60**
默认 VSync；用 `--vsync off`。4× MSAA 在 4K 下开销明显，可在 `Swapchain::chooseSampleCount` 调整。

**行星大小/距离不真实**
是有意的可视化压缩，见“尺度说明”。

---

## 验证情况

- Debug / Release 干净构建通过，`/W4` 无警告。
- 多项目冒烟测试通过（validation 无错误，仅有环境的 EOS loader 噪声）：
  - `VulkanFramework.exe --project solar_system`
  - `VulkanFramework.exe --project scene_template`
  - `VulkanFramework.exe --project terrain_forest`
  - `VulkanFramework.exe --project volumetric_clouds`
  - `VulkanFramework.exe --project whale_girl`（新增，ABI v4）
  - `StandaloneDemo.exe`（内置场景，无 DLL）
- Shader 自动重编译、编译失败回退、修复恢复。
- 场景项目 DLL 自动构建/热切换；`scene_template` 与 `terrain_forest` 实测热重载成功（`App module reloaded (#1)`）。
- 窗口缩放（MSAA resources + swapchain 重建）。
- 4× MSAA；土星环阴影、行星近景、地球/月球、轨道标签实际截图验证。
- 地形森林 Debug/Release 运行通过：766 棵树、33.7 m 主峰、草地/天空纹理加载正常。
- 体积云 Debug/Release 运行通过：WDAS `wdas_cloud_eighth_density.r8v` 三维纹理加载为 250×170×307 R8 volume（含 mip 链）；4 个预设（晴日 / 柔光 / 逆光 / 夕照）、`V` 画质循环（低 160×10 / 中 320×20 / 高 448×28）、`[` `]` 曝光、`-` `=` 密度实测有效；默认中画质在 1280×800、GTX 1650、Debug、关闭 VSync 下约 95 FPS。
- 旋转抖动优化验证：Debug validation 下用 1200 次鼠标拖拽消息连续环绕 ~19 秒（HUD 相机高度/太阳数值逐帧变化、产生上千条动态文字纹理）：约 95 FPS，0 次 `Texture limit` / `Could not upload a text texture`，0 条 VUID / Validation Error；相机旋转过程中主光线采用固定步中采样（无逐像素 dither 闪烁），并用包围椭球跳过约 41% 的天空像素。
- 体积云 3D 纹理已通过 Khronos validation（Debug）无 VUID 错误；太阳自阴影步进在主光线 LOD 0 细节与 LOD 1.5 预过滤阴影之间取得平衡，无早期 eighth 分辨率的盐粒噪声。
- 鲸鱼女孩 PBR 棋盘舞台 Debug / Release 运行通过（validation 无 VUID 错误）：
  - `fish2.model` 加载 151,217 tris / 63 骨骼 / 228 帧动作；三组 PBR 贴图对（2048², sRGB base + linear aux）与棋盘贴图对经 `attachAuxTexture` 绑定；场景关闭体积云（`cloud.enabled = 0`，不再加载 `wdas_cloud_eighth_density.r8v`），背景改用程序化渐变天空。
  - 棋盘地面：240 m 棋盘 quad（0.35 m 格，PBR GGX 受光，mip 链无摩尔纹）正常；角色脚底落地（Rest/Idle 无下沉/漂浮）、椭圆接触阴影随太阳方向拉伸并随低太阳减弱；`skyTint` 使夕照预设呈现暖橙/紫灰天空（对 `solar_system` / `terrain_forest` 的默认 `1,1,1` 无影响，已回归截图确认）。
  - 动作（`FISH2_posetest_jog` 多时刻截图）、待机（默认：程序化摆尾/发丝/呼吸）、绑定姿势切换正常；CPU 蒙皮无撕裂、裙摆/鞋/发饰随骨骼正确变形；骨架叠加（63 骨骼 + 8 标签，默认隐藏）与 `K`/`Space` 开关正常。
  - PBR：GGX 漫反射/镜面高光、法线贴图、粗糙度/金属度通道、半球环境光（天空顶光 + 棋盘反弹光）与 4 个光照预设（晴日 / 柔光 / 逆光 / 夕照）截图验证；`docs/whale_girl.png` 与 `docs/showcase_{standing,closeup,skeleton,dusk,backlit}.jpg`。
  - Release 1280×800、关闭 VSync、GTX 1650：600 帧约 163 FPS（3.7 s）。
  - `--screenshot` 回读路径在 5 个场景项目上验证。
- Git Bash：`./build.sh`、`./dev.sh --project scene_template --frames 60`、`./run.sh --frames 60` 均通过。
- `dist/VulkanSolarSystem-win64.zip` 解压到独立临时目录后启动通过：
  - `start.cmd`（太阳系）
  - `start-scene_template.cmd`
  - `start-terrain_forest.cmd`
  - `start-volumetric_clouds.cmd`（WDAS Cloud，加载包内 `assets/disney_cloud/wdas_cloud_eighth_density.r8v`）
  - `start-whale_girl.cmd`（鲸鱼女孩 PBR 棋盘舞台，加载包内 `assets/whale_girl/`）
  - `start-standalone.cmd`
  - 使用包内 `glslc.exe`、app-local `vulkan-1.dll`，冒烟无错误。

---

## Credits

- Textures: [Solar System Scope](https://www.solarsystemscope.com/textures/) / INOVE — **CC BY 4.0**.
- Grass texture: [ambientCG Grass004](https://ambientcg.com/view?id=Grass004) — **CC0 1.0**.
- Terrain scene sky: generated by `tools/generate_sky.py` (CC0).
- Volumetric cloud density: **Walt Disney Animation Studios Cloud Data Set** © 2017 Disney Enterprises, Inc. — **CC BY-SA 3.0** (https://creativecommons.org/licenses/by-sa/3.0/). Reference photograph by **Kevin Udy**, Colorado Clouds Blog — **CC BY-SA 3.0**. Converted to an R8 volume by `tools/convert_disney_cloud.py`; see `assets/disney_cloud/ATTRIBUTION.md`.
- Whale Girl (大肥鱼 v2) character model, PBR textures and `FISH2_posetest_jog` action: [azwosile/DeepSeek-whale-girl-3D](https://github.com/azwosile/DeepSeek-whale-girl-3D) — **CC BY-NC-SA 4.0** (non-commercial, share-alike; source repository code is MIT). Adapted into `assets/whale_girl/` by `tools/export_whale_girl_model.py` and `tools/pack_whale_girl_textures.py`; see `assets/whale_girl/ATTRIBUTION.md`.
- Whale Girl stage backdrop (`checker_base.png`, `checker_aux.png`, `shadow_blob.png`, `studio_sky.png`): procedurally generated by `tools/generate_whale_girl_backdrop.py` — **CC0**.
- Vulkan SDK, glslang/glslc.
- 本项目的窗口、数学、文本栅格化、渲染和热重载代码均为自包含实现，无 GLFW/GLM/stb/ImGui 依赖。
