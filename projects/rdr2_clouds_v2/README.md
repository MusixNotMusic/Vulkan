# RDR2 Clouds v2 设计评审与实现说明

本文档记录 `rdr2_clouds_v2` 版本的设计评审、实现方案、接口改动、测试验证与后续方向。v1（`rdr2_clouds`）保持独立可用，v2 作为并行的新场景项目新增，不复用或替换 v1 的 shader 文件。

## 概览与操作

v2 与 v1 并行共存，共用 v1 的 CPU 双层天气模拟、4 种云型、5 个海拔、4 个时间/天气预设与物理大气；在此之上新增半分辨率时域重投影 + 历史累积、线性 HDR 累积、高层卷云（12–16 km）、远距离/高海拔持续可见与调试视图。

| 输入 | 功能 |
| --- | --- |
| 鼠标左键拖拽 | 转动视角（第一人称自由观察） |
| `1` - `5` | 海拔预设：地面 40 m / 云底 1120 m / 云中 3100 m / 云顶 5500 m / 高空 9200 m（平滑升降） |
| `Q` / `E` | 连续降低 / 抬高海拔（`Shift` 加速） |
| `W` `A` `S` `D` | 水平飞行移动（`Shift` 加速 900 m/s） |
| 滚轮 | 调整视野 FOV（35° - 85°） |
| `C` | 循环云型预设：局部积云 / 层云-层积云 / 浓积云 / 积雨云 |
| `T` | 循环时间 / 天气预设：晴日 / 正午 / 黄昏 / 暴雨 |
| 方向键 `↑` `↓` / `←` `→` | 调整太阳仰角 / 方位角（进入自定义天气） |
| `[` / `]` | 降低 / 提高曝光 |
| `-` / `=` | 降低 / 提高全局云量倍率 |
| `V` | 循环云画质（低 28×5 / 中 40×8 / 高 60×12；低空全分辨率，高空自动半分辨率） |
| `B` | 开 / 关时域累积（对比关闭后的单帧噪声） |
| `M` | 循环时域新样本权重：`0.06` / `0.12` / `0.25` / `0.50` |
| `G` | 循环调试视图：关闭 / 历史接受掩码 / 距离键 |
| `O` | 自动巡航开/关 |
| `R` | 重置相机、海拔、视角、预设、云型、云量、画质与时域状态 |

调试环境变量：`RC_TEMPORAL`、`RC_BLEND`、`RC_DEBUG`（v2 新增）以及 v1 的 `RC_ALT`、`RC_ALTM`、`RC_TIME`、`RC_CLOUD`、`RC_HALF`、`RC_COVER`、`RC_EROSION`、`RC_EXPO`、`RC_SUNEL`、`RC_SUNAZ`、`RC_POSX`、`RC_POSZ`、`RC_YAW`、`RC_PITCH`、`RC_FOV`、`RC_QUAL`、`RC_PSTEPS`、`RC_LSTEPS`。v1 的完整设计见 [`projects/rdr2_clouds/README.md`](../rdr2_clouds/README.md)。

## 1. 背景与目标

v1（`projects/rdr2_clouds` + `shaders/rdr2_clouds.frag`）已经具备完整的 RDR2 风格程序化体积云链路：CPU 双层天气模拟、4 种云型预设、3D Perlin-Worley / Worley 噪声、物理大气 LUT、Sky-View LUT、全/半分辨率切换与深度感知 Catmull-Rom 合成。

v2 的目标是补齐 v1 观感与工程实现中最大的短板：

1. **时间稳定性**：加入半分辨率时域重投影与历史帧累积，用跨帧时间换采样质量，降低步进抖动和噪点。
2. **线性 HDR 累积**：云渲染 pass 输出场景线性 HDR 辐射亮度 + 距离键，曝光与 ACES 统一移到合成阶段。
3. **并行共存与回退**：新增独立项目与独立 shader；v2 不可用或 shader 编译失败时回退到 v1 全屏管线，v1 行为保持不变。
4. **可调试性**：提供时域开关、混合权重档位、历史接受掩码与距离键调试视图、环境变量截图/回归入口。
5. **文档化评审**：将评审结论、接口变化、风险与验证记录落盘到本文档。

## 2. v1 现状评审

| 维度 | v1 现状 | 评审结论 |
| --- | --- | --- |
| 架构 | `CloudSettings::variant == 1` 驱动 `rdr2_clouds.frag`；`halfRes` 控制半分辨率目标与 `cloud_composite.frag` | 完整度高；但 Renderer 多处硬编码 `variant == 1`，缺少独立时域目标与历史帧资源 |
| 天气模拟 | CPU 128×128 两层网格、10 Hz、RGBA8 动态纹理 ping-pong | 适合作为 v2 基线；v2 直接复用 `WeatherSimulation.{h,cpp}` |
| 云密度与光照 | 单层云壳、4 种高度梯度/侵蚀预设、Beer-Lambert、双叶 HG、4 阶多重散射、powder、太阳透射 LUT、Sky-View 环境光 | 单帧光照体系完整；v2 保持一致 |
| 抖动与稳定性 | `ignNoise(gl_FragCoord.xy)` 使用固定屏幕坐标，不随帧变化 | **最大短板**：缺少帧序号驱动抖动与历史累积，移动时步进噪声无法收敛 |
| 合成 | 半分辨率 RGBA16F + 带符号距离键 alpha + 全分辨率 4×4 Catmull-Rom（地面/天空边界拒绝） | 单帧上采样质量好；可复用为 v2 全分辨率合成的参考实现 |
| 引擎能力 | 2 frames in flight、单一半分辨率目标、`SceneUniforms` 无上一帧矩阵/帧序号 | v2 需要新增每帧槽位的原始目标、ping-pong 历史目标、时域/合成描述符集和上一帧投影矩阵 |
| ABI | `FW_APP_ABI_VERSION = 5`，`CloudSettings` 无时域字段 | v2 追加字段并升级到 ABI v6；所有项目、runner 与 engine 一起重建 |
| 回归基线 | 独立 `rdr2_clouds` 项目、shader 与 manifest 项 | 必须保持 v1 代码与行为不变，v2 失败时回退 v1 |

## 3. v2 范围与非目标

### 已实现范围（本次提交）

- 新增项目 `projects/rdr2_clouds_v2`（`App.cpp`、`WeatherSimulation.{h,cpp}`、`CMakeLists.txt`）与 manifest 项 `rdr2_clouds_v2`。
- 新增 `CloudSettings::variant == 2` 管线，ABI 版本升级到 6：
  - `CloudSettings` 追加字段：`temporalEnabled`、`historyReset`、`temporalBlend`、`debugView`。
- 新增 3 个独立 shader：
  - `shaders/rdr2_clouds_v2.frag`：v1 云/大气模型 + 帧序号驱动抖动 + 线性 HDR 输出。
  - `shaders/rdr2_clouds_v2_temporal.frag`：半分辨率时域重投影、深度拒绝、3×3 同表面邻域钳制、历史混合、调试视图。
  - `shaders/rdr2_clouds_v2_composite.frag`：全分辨率 4×4 地面感知 Catmull-Rom 合成 + 曝光/ACES（调试模式跳过色调映射）。
- Renderer 新增每帧槽位资源：
  - 每槽位 1 张半分辨率 `RGBA16F` 原始云目标；
  - 每槽位 2 张半分辨率 `RGBA16F` ping-pong 历史累积目标；
  - 每槽位独立的 temporal / composite 描述符集；
  - 每槽位保存上一帧 `viewProj`、相机位置与历史有效标记。
- 新增 v2 控制：
  - `B`：开关时域累积（同时请求清历史）；
  - `M`：循环新样本混合权重 `0.06 / 0.12 / 0.25 / 0.50`；
  - `G`：循环调试视图 `关闭 / 历史接受掩码 / 距离键`；
  - `1`–`5` 海拔预设、`T` 时间/天气、`C` 云型、`V` 画质、`R` 重置、`O` 自动巡航沿用 v1。
- 新增环境变量：
  - `RC_TEMPORAL=0/1`：关闭/开启时域累积；
  - `RC_BLEND=<float>`：新样本权重（钳制到 `[0.01, 1.0]`）；
  - `RC_DEBUG=0/1/2`：调试视图；
  - 其余 `RC_ALT/RC_ALTM/RC_TIME/RC_CLOUD/RC_YAW/RC_PITCH/RC_FOV/RC_COVER/RC_EROSION/RC_QUAL/RC_EXPO/RC_SUNEL/RC_SUNAZ/RC_POSX/RC_POSZ/RC_PSTEPS/RC_LSTEPS` 与 v1 一致。
- 由于 v2 使用半分辨率 + 时域累积，v2 默认画质步数调整为：
  - 低：主步进 28 × 光照 5；
  - 中：主步进 40 × 光照 8；
  - 高：主步进 60 × 光照 12。
- 新增本文档，并更新根 `README.md` 的 v2 启动方式与说明。

### 后续实现：云体持续存在、远距离 LOD 与高层卷云（v2.1）

在后续评审中修复了“云随距离/海拔消失”的问题，并补充了云体层次与细节：

- **修复远距离射线未到达**：原步进循环把晴空步进也计入 `steps` 预算，且晴空步长上限较小，导致 40–60 步只能覆盖射线前几公里，远云根本没有被采样到。现在晴空步进按几何级数增长且**不消耗主采样预算**，云内采样使用 `steps + steps/2` 预算，循环上限 256 并保留入云 backtrack；可覆盖到地平线的完整云壳区间。
- **修复 LOD 抹掉覆盖率**：天气图 mip 上限从 4.5 降到 1.5，避免 128² 局地覆盖率被平均成全局均值；基础形状 mip 上限从 5.0 降到 2.5，并加入远距离覆盖率补偿；细节侵蚀 mip 上限降到 4.5，保持远处一致的侵蚀偏移。新增世界空间天气 UV 扭曲与云形状 domain warp，减轻 85 km 周期性与噪声网格重复感。
- **动态地平线步进范围**：移除 420 km 硬截断，按相机高度/最高云顶与行星半径计算 `1.5 × 地平线距离 + 80 km` 的动态 `maxMarch`；通用 `computeShellIntervals()` 统一计算低层与高层云壳的 0–2 个 `[t0,t1]` 区间并按进入距离排序。
- **距离键提升到 400 km**：`CLOUD_DISTANCE_KEY` 从 80 km 提高到 400 km，云命中键上限 0.995、开阔天空保持 1.0，使远云在时域重投影/合成中不再与天空混淆；temporal 的重投影距离、深度拒绝和同表面阈值同步更新。
- **高层卷云/卷层云层**：在世界空间 12–16 km 高度新增薄冰云层（高于相机最大海拔 11.5 km，避免飞入云层造成白屏），由天气剪切/湿度通道驱动覆盖率，使用风场方向拉伸的 3D 噪声、`uDetail` 细丝侵蚀与低消光（`HIGH_EXTINCTION = 2.4e-4`）；从地面、云顶、高空俯视等所有海拔预设都保持天空层次，不再出现“飞到云顶以上抬头无云”。
- **云体更丰富**：低层密度模型加入世界空间域扭曲、积雨云砧状云顶拉伸、细节 UV 由低频形状通道扰动、侵蚀强度提高（0.16–0.30），`heightGradient` 与云型预设保持不变。
- **世界空间锚定**：低层与高层所有采样坐标（天气 UV、形状/细节噪声、云壳绝对高度）都只依赖世界坐标与时间，不依赖相机海拔；海拔变化只改变视角/视差与云层的相对上下关系，云体不会跟随相机平移或升降。

### 非目标 / 后续方向

- 尚未实现雨幕、闪电、降水粒子等天气特效；
- 尚未实现显式的云运动向量（当前重投影以相机运动为主，云演化通过深度拒绝、邻域钳制与混合权重抑制拖影）；
- 尚未接入 GPU 计算版天气模拟或 GPU 时间戳性能面板；
- 尚未实现动态分辨率缩放或独立降噪器。

## 4. v2 渲染管线设计

```text
CPU WeatherSimulation (128², 10 Hz)
    └─> 动态 RGBA8 天气图 (scene-set binding 4)
            │
            ▼
动态 Sky-View LUT (192×108 RGBA16F, scene-set binding 2)
            │
            ▼
rdr2_clouds_v2.frag  — 每帧槽位 raw 目标 (半分辨率 RGBA16F)
    输出: rgb = 线性场景 HDR 辐射亮度
          a   = 带符号距离键
                <0 地面(-clamp(dist/80km))
                >0 云命中距离(clamp(dist/80km)) 或 1.0 开阔天空
    抖动: fract(ignNoise(gl_FragCoord.xy) + frameIndex * 0.618)
            │
            ├──────────────► 历史目标（该槽位两帧前的累积结果，ping-pong）
            ▼
rdr2_clouds_v2_temporal.frag — 半分辨率时域解析
    输入: binding 1 = 当前 raw 目标；binding 2 = 历史累积目标
    步骤:
      1. 从当前距离键重建视线世界点（开阔天空用 1e7 m 近似旋转重投影）
      2. previousClip = prevViewProj * worldPos -> 上一帧 UV
      3. 拒绝越界、w<=0、地面/天空符号跳变、开阔天空/云跳变、大深度跳变
      4. depthWeight = exp(-|history.a - current.a| * 64)
      5. 以当前像素 3×3 同表面邻域的 min/max 钳制历史颜色
      6. result = mix(historyClamped, current.rgb, mix(1, blend, depthWeight))
      7. 输出 alpha 保留当前帧距离键
      8. 调试模式 1/2 输出掩码或距离键可视化
            │
            ▼
rdr2_clouds_v2_composite.frag — 全分辨率合成（主渲染 pass）
    输入: 该槽位解析后的 RGBA16F（rgb 线性 HDR + alpha 距离键）
    4×4 Catmull-Rom 双三次重建，仅在“地面 ↔ 天空/云”硬边界按距离键拒绝
    非调试模式: color *= scene.ambient.w (曝光); ACES tone map
            │
            ▼
            swapchain（4× MSAA resolve，如有）
```

### 4.1 时间历史的槽位与帧跨度

引擎为 2 frames in flight。v2 为每个帧槽位 `slot ∈ {0,1}` 绑定独立的 raw 目标、ping-pong 累积目标和描述符集：

- 帧 `N` 使用槽位 `i = N % 2`；
- 该槽位读取自己上一次提交（帧 `N-2`）写下的历史目标，写入另一张累积目标；
- 记录完成后翻转该槽位的 `v2HistoryIndex_[i]`，下一帧从刚写入的结果继续；
- 历史帧与当前帧相差 2 帧，上一帧矩阵也按槽位保存，所以重投影始终匹配帧 `N-2` 的相机；
- 因为同一槽位的上一帧 fence 已在 `drawFrame` 开头等待，host 侧更新该槽位描述符与写入历史资源不存在跨帧竞争。

### 4.2 历史失效与重置

以下情况会清空两个槽位的历史有效标记：

- `CloudSettings::historyReset != 0`（单帧请求）：App 在海拔预设切换、`T`/`C` 预设切换、`V` 画质切换、`B` 时域开关、`R` 重置时置位；
- `CloudSettings::temporalEnabled == 0`：关闭时域；
- `scene.cloud.variant != 2`：切回 v1/其他变体；
- swapchain 重建 / 窗口 resize：重建 v2 目标并复位历史。

当历史无效时，temporal pass 直接输出当前 raw 帧并写入 alpha 距离键；下一帧该槽位重新开始累积。

### 4.3 线性 HDR 累积与曝光迁移

v1 的 `rdr2_clouds.frag` 在云 pass 末尾直接执行 `color *= exposure; color = acesToneMap(color)`，导致半分辨率输出进入合成前已是显示参考值。v2 将：

- `rdr2_clouds_v2.frag` 输出改为纯线性场景参考 HDR；
- 曝光与 ACES tone mapping 移到 `rdr2_clouds_v2_composite.frag`；
- temporal pass 在线性域混合历史与当前样本；
- 调试视图（`debugView != 0`）在 composite 中跳过曝光与 ACES，直接显示可视化结果。

### 4.4 帧序号驱动抖动

v1 使用 `ignNoise(gl_FragCoord.xy)`，同一像素的抖动相位固定，无法通过时域累积收敛。v2 在 `SceneUniforms::cloudV2.z` 传递每帧递增的 `v2FrameCounter_ % 4096`，shader 中：

```glsl
float ign = fract(ignNoise(gl_FragCoord.xy) + env.frameIndex * 0.61803398875);
```

该相位同时用于主步进起点与太阳阴影步进的低差异偏移，使相邻帧的采样误差在时域上互补。

## 5. 引擎与接口改动清单

### 5.1 `engine/include/framework/AppApi.h`

- `FW_APP_ABI_VERSION` 由 5 升级为 6。
- `CloudSettings` 末尾追加：
  - `uint32_t temporalEnabled = 1;`
  - `uint32_t historyReset = 0;`
  - `float temporalBlend = 0.12f;`
  - `uint32_t debugView = 0;`
- 默认值保持 v1 调用方兼容编译；由于 `FrameOutput` 嵌入了 `CloudSettings`，所有项目与 runner 需以同一次构建重新编译。

### 5.2 `engine/src/Renderer.h` / `engine/src/Renderer.cpp`

- `SceneUniforms` 末尾追加（保持已有前缀偏移不变）：
  - `prevViewProj[16]`：该槽位上一帧的 view-projection；
  - `prevCameraPosition[4]`：该槽位上一帧相机位置；
  - `cloudV2[4]`：`x=temporalBlend`, `y=historyValid`, `z=frameIndex`, `w=debugView`。
- 新增 v2 管线：`rdr2V2CloudPipeline_`、`rdr2V2TemporalPipeline_`、`rdr2V2CompositePipeline_`；任一缺失时 v2 路径自动回退到 v1 全屏 `rdr2CloudSkyPipeline_`。
- Sky-View LUT 渲染条件扩展为 `variant == 1 || variant == 2`。
- 新增 v2 目标创建/销毁、描述符更新函数：
  - `createV2CloudTargets` / `destroyV2CloudTargets`
  - `createCloudTarget` / `destroyCloudTarget`
  - `updateV2DescriptorSets` / `updateV2DescriptorsForSlot`
- `recordCommands` 新增 v2 三阶段录制：raw half-res → temporal resolve → 主渲染 pass 内 composite；每阶段包含必要的图像布局与访问屏障。
- 描述符池扩容：每帧槽位新增 temporal set（binding 1=raw，binding 2=history）与 composite set（binding 1=resolved），两者复用 `sceneSetLayout_`，不改变原 scene-set 绑定布局。
- `recreateSwapchain` 同步重建 v2 目标并复位历史；`shutdown` 释放 v2 资源。

### 5.3 `engine/src/ShaderCompiler.cpp`

将 3 个新 shader 加入 `isPipelineShader`，保证运行时修改新 shader 后能触发管线重建/热重载路径。

### 5.4 新项目 `projects/rdr2_clouds_v2`

- `CMakeLists.txt`：通过 `fw_add_scene_project(rdr2_clouds_v2 src/App.cpp src/WeatherSimulation.cpp)` 注册。
- `src/App.cpp`：沿用 v1 的相机、天气、预设与 HUD 框架，增加 v2 时域/调试控制、`variant = 2` 输出与新环境变量。
- `src/WeatherSimulation.{h,cpp}`：从 v1 复制的独立副本，后续可按 v2 需要单独演化，避免修改 v1 的模拟行为。
- `projects/projects.manifest`：新增 `rdr2_clouds_v2|Atmospheric Clouds v2 (RDR2-Style, Temporal)`。

### 5.5 新 shader

- `shaders/rdr2_clouds_v2.frag`
- `shaders/rdr2_clouds_v2_temporal.frag`
- `shaders/rdr2_clouds_v2_composite.frag`

v1 的 `shaders/rdr2_clouds.frag`、`shaders/cloud_composite.frag` 与 `projects/rdr2_clouds` 未修改。

## 6. 控制与运行方式

```powershell
# 热重载开发（推荐）
.\dev.cmd -Project rdr2_clouds_v2

# 构建并手动运行
.\build.cmd
.\build\debug\bin\VulkanFramework.exe --project rdr2_clouds_v2

# 冒烟截图测试
.\build\debug\bin\VulkanFramework.exe --project rdr2_clouds_v2 --frames 15 --no-vsync --screenshot rdr2_v2.tga

# 关闭时域对比 / 指定混合权重 / 调试视图
$env:RC_TEMPORAL = "0"; .\build\debug\bin\VulkanFramework.exe --project rdr2_clouds_v2 --frames 15 --screenshot notemporal.tga
$env:RC_TEMPORAL = "1"; $env:RC_BLEND = "0.25"; .\build\debug\bin\VulkanFramework.exe --project rdr2_clouds_v2 --frames 15 --screenshot blend025.tga
$env:RC_DEBUG = "1"; .\build\debug\bin\VulkanFramework.exe --project rdr2_clouds_v2 --frames 15 --screenshot historymask.tga
```

HUD 实时显示 v2 时域开关、当前新样本权重、调试视图、天气/云型/模拟覆盖率与主光照步数。

## 7. 验证记录

本次实现完成后在本地执行：

- **构建**：`.\build.cmd`（MSVC 19.44、Vulkan SDK 1.4.321.1，Debug）全部目标成功，包括新增 `rdr2_clouds_v2.dll`、`rdr2_clouds.dll` 与 `VulkanFramework.exe`。
- **shader 编译**：使用 `glslc --target-env=vulkan1.3 -g -I shaders` 单独编译 3 个新 shader 均通过。
- **运行时冒烟**：`--project rdr2_clouds_v2 --frames 15 --no-vsync --screenshot ...` 在启用 Validation Layer 的情况下正常退出（exit 0），日志无 VUID/validation 错误；时域开启、时域关闭（`RC_TEMPORAL=0`）与调试视图 1/2 均正常出图。
- **输出检查**：v2 默认截图与 `RC_TEMPORAL=0` 截图存在稳定差异，证明历史累积路径生效；调试视图 1 显示历史接受/拒绝掩码，视图 2 显示距离符号与云/地面/天空距离键分布。
- **v2.1 持久性与层次验收**：`RC_ALT=0..4` 五个海拔预设（640×400，12 帧）逐一在 Validation Layer 开启下运行，exit 0 且无 ERR/VUID；接触表确认地面可见云层+高层卷云、云底/云中/云顶/高空均可看到云体或云海，地平线方向云层连续，没有“高海拔抬头无云”或“远云消失”的截断。
- **v2.1 性能冒烟**：Debug + Validation Layer、Intel Iris Xe、1280×800、120 帧无 VSync 截图运行，应用初始化完成后耗时约 3.37 s（约 35 fps，仅作本机调试环境参考，不代表目标显卡 Release 性能）。
- **v1 保持**：`rdr2_clouds` 项目、shader 与行为未改动；v2 shader/管线失败时 Renderer 会回退到 v1 `rdr2CloudSkyPipeline_`。

## 8. 风险与回滚

| 风险 | 应对 |
| --- | --- |
| ABI v6 变更影响所有项目 | 所有项目、engine、runner 在同一 CMake 构建中重新编译；版本不匹配会由 HotModule/Engine 拒绝加载 |
| 时域拖影/重影 | 深度键拒绝、开阔天空/云跳变拒绝、地面符号拒绝、3×3 同表面邻域钳制、可调混合权重、B 键一键关闭 |
| resize / swapchain 重建 | 重建前 `deviceWaitIdle`，销毁并重建 v2 目标，清理并复位历史索引与有效标记 |
| 两帧 in-flight 历史竞争 | 每槽位独立 raw/累积目标与描述符集；同槽位上一帧 fence 等待后再更新描述符 |
| 半分辨率细节损失 | 保留 4×4 Catmull-Rom 合成与距离键边界拒绝；可通过 `V` 提高步数，后续可扩展动态分辨率/降噪 |
| v2 管线失败 | `createPipelines` 记录警告并清空错误，`useRdr2V2` 条件不满足时自动使用 v1 全屏管线 |
| 回滚 v2 | 如需完全回滚，可移除 `rdr2_clouds_v2` manifest 项、项目目录、3 个 v2 shader 与 Renderer 的 v2 分支；v1 文件保持独立 |

## 9. 后续改进建议

1. **显式云运动向量**：将天气风场/噪声剪切位移编码进重投影，进一步降低移动云层时的拖影。
2. **天气特效**：降水雨幕、湿度驱动的云影增强、闪电自发光、积雨云砧进一步扩展。
3. **降噪与自适应采样**：根据历史长度/邻域方差自适应调整混合权重与步长，必要时加方差引导空间滤波。
4. **性能与分析**：接入 GPU 时间戳或至少输出每帧主步进/光照步进统计；在目标硬件上补充 v1/v2 帧率对照表，并为高层卷云层增加远距离步进/可见性优化。
5. **场景集成**：将云影/云海雾气接入 `MATERIAL_PBR` 场景物体，实现云与地形/角色共享的大气一致。

## 相关文件

- 场景源码：`projects/rdr2_clouds_v2/src/App.cpp`、`projects/rdr2_clouds_v2/src/WeatherSimulation.{h,cpp}`
- 着色器：`shaders/rdr2_clouds_v2.frag`、`shaders/rdr2_clouds_v2_temporal.frag`、`shaders/rdr2_clouds_v2_composite.frag`、`shaders/sky_view_lut.frag`
- 资源与脚本：`assets/rdr2_clouds/`、`tools/generate_rdr2_cloud_assets.py`、`tools/generate_atmosphere_luts.py`
- 框架与完整 App API 文档：[`docs/framework.md`](../../docs/framework.md)
