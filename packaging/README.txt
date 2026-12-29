Vulkan Solar System / Volumetric Clouds / Whale Girl / DSDF Glass Cup / BVH Scene / PBR Sampling - Windows x64 Release
====================================================================================================================

一个基于 Vulkan 1.3 的多项目演示：
- 太阳系模拟（开普勒轨道、行星自转、土星环、解析软阴影）
- 基于 Walt Disney Animation Studios（WDAS）真实体积云数据集的 PBR 体积云（250×170×307 三维密度纹理；Beer-Lambert 消光、双叶 HG 相位、太阳步进阴影、多重散射近似、深蓝天空背景）
- RDR2 风格程序化体积云 + 运行时双层天气模拟 + 物理天空（SIGGRAPH 2019 / EGSR 2020）：CPU 双层 2D 天气模拟（`WeatherSimulation`，128×128 周期网格 10 Hz：气压梯度风 + 摩擦入流 + 平流/扩散 + 辐合上升 + 凝结/蒸发/降水 + 低压反馈 + 高层水汽抬升/风切变，局部水汽源生成稀疏局部云团与大片晴空间隙），输出动态 RGBA8 天气图（覆盖/云型/湿度/风切变，双纹理 ping-pong + GPU mip 链，scene-set binding 4）；4 种云型预设（局部积云 / 层云-层积云 / 浓积云 / 积雨云，云壳 1.2–5.2 / 0.8–3.0 / 1.1–6.8 / 1.0–9.2 km）+ 高度梯度 + 128³ Perlin-Worley 形状 / 64³ Worley 细节 3D 噪声 + 风切变倾斜/湿度增厚；物理天空按 Hillaire EGSR 2020 实现：Rayleigh/Mie/臭氧介质、256×64 透射率 LUT、32×32 多次散射 LUT（Ψms）、每帧 192×108 Sky-View LUT，太阳圆盘逐像素按透射率合成、云层按高度采样太阳透射率（日落红化）与物理天空/地面环境光；**物理 LUT 空气透视**（地面 = Sky-View 入射散射 + 透射率 × 局部地面；云层按首个云命中深度用透射率 LUT 衰减 + Sky-View 前缀散射/云遮蔽补偿，向下射线回退 8 步介质积分）；解析盒式滤波抗锯齿棋盘地面 + 云影；全分辨率低空 / 高空半分辨率 RGBA16F + 全分辨率地面感知 Catmull-Rom 双三次合成按海拔自动切换；IGN 抖动与距离自适应步进（入云回退 + 粗 LOD 自阴影）；第一人称飞行 + 1–5 海拔预设 + 4 时间/天气预设；中画质约 82–156 FPS（高空半分辨率约 103 FPS）
- DSDF 狄拉克δ分布玻璃杯（glass_cup）：白色墙壁的小屋内，一张三拼胡桃木板桌（高对比木纹 + 板缝 + 裙板/桌腿）上放着一只盛水玻璃杯 —— 每个空气/玻璃/水界面都是精确 Fresnel 加权的 δ-BRDF 镜面反射 + δ-BTDF Snell 折射，显式栈确定性追踪多界面路径和（最多 5 层界面事件、全反射、Beer-Lambert 玻璃/水体吸收、可选体积散射、R/G/B 三通道色散）；解析 SDF 圆角玻璃杯壳 + 水柱 + 木桌 + 白色房间（白色灰泥上墙、白色护墙板/腰线/踢脚线、黑白棋盘格立体瓷砖地面（倒角斜边/凹缝勾缝/抛光反射）、后墙唯一一扇 2×3 格白框窗户与窗外程序化蓝天白云/山丘/树篱、带窗棂阴影的窗格阳光光斑）；支持完整 DSDF / 仅反射 / 仅折射、3 组光照预设、水位/玻璃 IOR/色散/曝光调节与轨道相机；约 91 FPS
- BVH 实时光线追踪展厅（bvh_scene）：App 在 CPU 上运行时生成 152 个图元（球/盒/圆柱/三角晶体）+ 31 种材质 + 6 个光源（3 个矩形面光源 + 3 个悬挂脉冲球灯），12 桶 SAH BVH（143 节点 / 72 叶 / 深度 9，约 0.1 ms）紧凑打包为 256×256 RGBA8 动态数据纹理（基础区 texel 0..4095 + 加速区 texel 4096..65535）；GPU 显式栈 BVH 遍历 + NEE 软阴影直接光照 + 金属/棋盘抛光地砖反射 + 玻璃 Fresnel 反射/折射/全反射（深度 ≤2）；支持 5 种可切换光线遍历加速结构（`V` 或 `BVH_ACCEL=0..4`：SAH BVH / DDA 均匀网格 / Octree / VDB 稀疏网格 / SDF 球追踪），共享同一场景/材质/光照/采样设置并记录结构构建耗时与统计；支持暖光画廊/霓虹夜展/冷白日光三组预设、完整光追/仅直接光/暴力遍历对比、1x–4x 旋转栅格抗锯齿与半透明 HUD 面板；默认均衡档 AA1 约 38 FPS（DDA 网格约 49 FPS）
- PBR Book 第 8 章单场景采样对比（pbr_sampling）：同一解析式 Cornell 风格房间（红/绿侧墙、天花板面光源、漫反射球 + 金色光泽球）、同一相机、同一材质与采样预算，在一个 4×2 网格画面内并排实时路径追踪 8 种策略（采样类型 T0–T7）：1 Uniform Random 半球 · 2 Stratified / Jittered · 3 Halton (2,3) · 4 Sobol (Gray-code 2D) · 5 Hammersley · 6 Cosine-Weighted Hemisphere · 7 Area Light NEE · 8 MIS（平衡启发式）；`1`–`8` 单独查看、`0`/`Tab` 返回总览、`N` 切换 1/4/16/64 SPP、`Space` 换种子；16 SPP 约 87 FPS，64 SPP 约 23 FPS；无需任何外部模型或贴图
- 鲸鱼女孩（大肥鱼 v2）PBR 渲染演示：151,217 三角形蒙皮模型、63 根骨骼、CPU 线性混合蒙皮 + 动作/待机、可选骨架叠加显示、Cook-Torrance GGX PBR（反照率/法线/粗糙度/金属度贴图）；角色站在 240 m 棋盘平面上，使用普通平行光太阳 + 半球环境光 + 渐变天空，柔和接触阴影（不做体积渲染）
- 场景模板

所有场景共享 engine_core：窗口、Vulkan 设备、纹理、文字、光照、阴影、
MSAA 和热重载。本目录是便携式发布包，解压后即可运行。

启动
----
推荐双击对应启动脚本：

- start.cmd                  默认项目（太阳系）
- start-solar_system.cmd     太阳系
- start-scene_template.cmd   场景模板（旋转地球方块）
- start-volumetric_clouds.cmd PBR 体积云
- start-rdr2_clouds.cmd      RDR2 风格程序化体积云 + 物理大气（SIGGRAPH 2019 / EGSR 2020）
- start-whale_girl.cmd       鲸鱼女孩 PBR 渲染演示（棋盘地面 + 动画骨架）
- start-glass_cup.cmd        DSDF 狄拉克δ分布玻璃杯（桌面玻璃杯与水体）
- start-bvh_scene.cmd        BVH 实时光线追踪展厅（多物体 · 多光源 · SAH BVH）
- start-pbr_sampling.cmd     PBR Book 第 8 章单场景采样对比（Uniform / Stratified / Halton / Cosine / NEE / MIS）

也可以直接运行：

  VulkanFramework.exe --project solar_system
  VulkanFramework.exe --project scene_template
  VulkanFramework.exe --project volumetric_clouds
  VulkanFramework.exe --project rdr2_clouds
  VulkanFramework.exe --project whale_girl
  VulkanFramework.exe --project glass_cup
  VulkanFramework.exe --project bvh_scene
  VulkanFramework.exe --project pbr_sampling

若直接运行，程序会在自身目录寻找 shaders/ 与 assets/。

系统要求
--------
- Windows 10 / 11 x64
- 支持 Vulkan 1.3 的显卡和驱动
- 包内已包含 Vulkan loader、glslc、VC++ 运行库，无需安装 Vulkan SDK
  或 Visual Studio。仍需要正常工作的显卡驱动。

太阳系操作
----------
Esc             退出
0               聚焦太阳
1 - 8           聚焦水星 -> 海王星
Tab             循环选择天体
鼠标左键点击行星  聚焦
鼠标左键拖拽     环绕相机
滚轮             缩放
Space           暂停 / 继续
左 / 右方向键    降低 / 提高时间流速
L               显示 / 隐藏标签
O               显示 / 隐藏轨道
H               显示 / 隐藏 HUD
R               重置时间、相机和显示选项
F5              强制重新编译 shader
F6              强制重载当前场景 DLL

体积云操作
----------
鼠标左键拖拽     环绕相机
滚轮             缩放（7 - 20 km）
W / A / S / D    平移观察点
Q / E            降低 / 抬高观察点
Shift            加速移动
上下方向键        调整太阳仰角
左右方向键        调整太阳方位角
[ / ]            降低 / 提高曝光
- / =            降低 / 提高云密度
1 - 4            晴日 / 柔光 / 逆光 / 夕照
V                循环画质（低 160×10 / 中 320×20 / 高 448×28）
Space            自动环绕开 / 关
R                重置相机、预设与画质
F5 / F6          重编译 shader / 重载场景 DLL

RDR2 风格体积云 + 物理天空操作
-------------------------------
鼠标左键拖拽     转动视角
1 - 5            海拔预设：地面 40 m / 云底 1120 m / 云中 3100 m / 云顶 5500 m / 高空 9200 m
Q / E            连续降低 / 抬高海拔
W / A / S / D    水平飞行移动
Shift            加速移动 / 升降
滚轮             调整视野（35° - 85°）
C                循环云型预设：局部积云 / 层云-层积云 / 浓积云 / 积雨云（重置对应天气模拟）
T                循环时间/天气预设：晴日 / 正午 / 黄昏 / 暴雨（暴雨自动切到积雨云）
上下方向键        调整太阳仰角
左右方向键        调整太阳方位角
[ / ]            降低 / 提高曝光
- / =            降低 / 提高全局云量倍率
V                循环画质（低 40×8 / 中 56×12 / 高 80×16；低空全分辨率，高空自动半分辨率 + 双三次合成）
O                自动巡航开 / 关
R                重置相机、海拔、视角、时间预设、云型、云量与画质
F5 / F6          重编译 shader / 重载场景 DLL

鲸鱼女孩操作
------------
鼠标左键拖拽     环绕角色
滚轮             缩放（1.15 - 12 m）
1                动作 FISH2_posetest_jog（24 fps 骨骼动画）
2                待机 Idle（默认：原地站立，程序化呼吸、摆尾、发丝摆动）
3                绑定姿势 Rest（A-pose，适合查看 63 根骨骼）
K                显示 / 隐藏骨架叠加层与骨骼标签（默认隐藏）
Space            暂停 / 继续动画
4 - 7            晴日 / 柔光 / 逆光 / 夕照 光照预设
上下方向键        调整太阳仰角
左右方向键        调整太阳方位角
[ / ]            降低 / 提高曝光
O                自动环绕开 / 关
R                重置相机、动作、预设与骨架显示
F5 / F6          重编译 shader / 重载场景 DLL

DSDF 狄拉克δ分布玻璃杯操作
---------------------------
鼠标左键拖拽     环绕玻璃杯
滚轮             缩放（0.24 - 1.25 m）
W / A / S / D    屏幕相对水平平移观察点（Shift 加速）
1                完整 DSDF（δ-BRDF 反射 + δ-BTDF 折射多界面路径和，默认）
2                仅 δ-BRDF（只保留镜面反射分支）
3                仅 δ-BTDF（只保留折射分支，全反射路径无透射项）
T                循环光照预设：暖光午后 / 金色黄昏 / 冷调天光
上下方向键        调整太阳仰角
左右方向键        调整太阳方位角
- / =            降低 / 提高水位（5% - 92%）
I                循环玻璃折射率 1.45 / 1.50 / 1.58 / 1.66
C                循环色散强度 0 / 0.014 / 0.028 / 0.045
[ / ]            降低 / 提高曝光
Space            暂停 / 继续水面波纹与焦散动画
O                自动环绕开 / 关
R                重置相机、水位、模式、光照与材质参数
F5 / F6          重编译 shader / 重载场景 DLL

BVH 实时光线追踪展厅操作
-----------------------
鼠标左键拖拽     环绕展厅               滚轮  缩放（1.8 - 6.0 m）
W / A / S / D    水平平移观察点（Shift 加速）
1 / 2 / 3        光照预设：暖光画廊 / 霓虹夜展 / 冷白日光
T                循环切换光照预设（重新上传灯光/发光材质数据）
M                渲染模式：完整光追（当前加速结构）/ 仅直接光 + 软阴影 / 暴力遍历对比
V                循环加速结构：SAH BVH / DDA 均匀网格 / Octree / VDB 稀疏网格 / SDF 球追踪
G                循环抗锯齿超采样：1x / 2x / 4x
Q                循环阴影质量：性能（1 tap，球灯无阴影）/ 均衡（2 taps，球灯无阴影）/ 画质（4 taps + 球灯阴影）
Space            暂停 / 继续悬挂球灯呼吸脉冲
O                自动环绕开 / 关
[ / ]            降低 / 提高曝光
R                重置相机、光照预设、渲染模式、加速结构、阴影质量与 AA
F5 / F6          重编译 shader / 重载场景 DLL

PBR 第 8 章单场景采样对比操作
-----------------------------
1 - 8            单独查看 Uniform / Stratified / Halton / Sobol / Hammersley / Cosine / NEE / MIS 八种策略
0 / Tab          返回 4×2 对比总览（同一场景/相机）
N                循环每像素采样数 SPP：1 / 4 / 16 / 64
Space            换一组采样种子 / 抖动
R                重置总览、16 SPP、seed 1337
F5 / F6          重编译 shader / 重载场景 DLL

场景模板操作
------------
鼠标拖拽旋转、滚轮缩放、Space 暂停。

目录
----
VulkanFramework.exe        主程序（运行场景项目 DLL）
solar_system.dll           太阳系热重载项目
scene_template.dll         场景模板热重载项目
volumetric_clouds.dll      体积云热重载项目
rdr2_clouds.dll            RDR2 风格程序化体积云热重载项目
whale_girl.dll             鲸鱼女孩 PBR 棋盘舞台热重载项目
glass_cup.dll              DSDF 狄拉克δ分布玻璃杯热重载项目
bvh_scene.dll              BVH 实时光线追踪展厅热重载项目（运行时 SAH BVH + DDA/Octree/VDB/SDF 对比加速结构）
pbr_sampling.dll           PBR Book 第 8 章单场景采样对比热重载项目（8 种采样策略实时路径追踪）
shaders/                   GLSL 源码（cloud.frag 为 WDAS 体积云，rdr2_clouds.frag 为 RDR2 风格云 + 物理大气，sky_view_lut.frag 为动态 Sky-View LUT，atmosphere_common.glsl 为共享大气模型，sampling_scene.glsl 为 PBR 第 8 章采样场景光追器，scene.frag 含 GGX PBR、水体 PBR、DSDF 玻璃杯、BVH 实时光线追踪与采样对比分支；scene.frag 同时编译为 scene_accel1..4 加速结构特化变体）
assets/textures/           行星纹理与版权说明
assets/disney_cloud/       WDAS 云密度三维纹理（wdas_cloud_eighth_density.r8v）与版权说明
assets/rdr2_clouds/        程序化云与大气资源：shape_noise.v4d (128³ RGBA)、detail_noise.v4d (64³ RGBA)、atmosphere_lut.h2d (512×64 RGBA16F 透射率/多次散射 LUT)；weather.png / weather_preview.jpg 为静态参考基线（运行时不加载，天气图由 WeatherSimulation 动态生成并上传为 128×128 RGBA8 动态纹理）
assets/whale_girl/         鲸鱼女孩模型（fish2.model）、PBR 贴图对、棋盘/天空/阴影程序化资源与版权说明
assets/glass_cup/          玻璃杯场景：equirect 环境反射贴图（studio_env.png）与高对比胡桃木纹（table_wood.png）程序化 CC0 资源与版权说明
glslc.exe                  runtime shader 编译器
vulkan-1.dll               Vulkan loader
MSVCP140.dll               VC++ runtime
VCRUNTIME140.dll           VC++ runtime
VCRUNTIME140_1.dll         VC++ runtime
start*.cmd                 启动脚本
screenshot.png             太阳系截图
volumetric_clouds.png      体积云截图
rdr2_clouds.png            RDR2 风格程序化体积云 + 物理大气截图
whale_girl.png             鲸鱼女孩 PBR 棋盘舞台截图
glass_cup.png              DSDF 狄拉克δ分布玻璃杯截图
bvh_scene.png              BVH 实时光线追踪展厅截图
pbr_sampling.png           PBR Book 第 8 章单场景采样对比截图
BUILD_INFO.txt             构建信息
THIRD_PARTY_NOTICES.txt    第三方许可证说明

多项目架构
----------
- VulkanFramework.exe 读取 --project <id>，加载对应的 <id>.dll。
- 所有场景项目共享 engine_core：窗口、Vulkan 设备、纹理、文字、
  光照、阴影、MSAA 和热重载机制。
- 新场景项目只需要实现 AppApi（fwAppInfo / fwAppInit / fwAppFrame /
  fwAppShutdown），并在 projects/projects.manifest 注册。

Shader 热重载
-------------
包内带有 glslc.exe。编译 shaders/ 下的 .vert/.frag/.glsl 并保存后，引擎会
自动重新编译并重建管线（修改 .glsl include 会重编译全部 shader 阶段）；
编译失败会保留上一个可用管线。F5 可强制全量重编译。

C++ 场景热重载在发布包中需要重新编译对应的 <project>.dll（需要源码和
Visual Studio），普通玩家无需使用。请保留所有项目 DLL。

便携性与写入
------------
程序会在本目录创建 shader_cache/ 与 hot_modules/。请将整个文件夹放在
可写位置（例如桌面、Documents 或解压目录），不要单独移动 exe。
如果放到 Program Files 等只读目录，Shader 缓存或热重载可能失败。

纹理与版权
----------
- 太阳系纹理：Solar System Scope
  https://www.solarsystemscope.com/textures/
  License: CC BY 4.0 (https://creativecommons.org/licenses/by/4.0/)
- 体积云：Walt Disney Animation Studios Cloud Data Set（wdas_cloud_eighth.vdb
  的 eighth 分辨率密度网格转换而来的 R8 三维纹理；已裁剪并 sqrt 编码）
  © 2017 Disney Enterprises, Inc.，License: CC BY-SA 3.0
  https://creativecommons.org/licenses/by-sa/3.0/
  参考照片：Kevin Udy, Colorado Clouds Blog（CC BY-SA 3.0）
  详见 assets/disney_cloud/ATTRIBUTION.md 与 assets/textures/ATTRIBUTION.md。
  云体密度数据及其改编版本（wdas_cloud_eighth_density.r8v）按 CC BY-SA 3.0 分发；
  天空背景、辐射传输着色器与交互代码为本项目原创实现。
- RDR2 风格体积云与物理大气资源（assets/rdr2_clouds/）：运行时 2D 天气图由
  projects/rdr2_clouds/src/WeatherSimulation.{h,cpp} 在 CPU 上双层模拟生成（原创，
  CC0），不加载任何静态天气贴图或游戏素材；shape_noise.v4d / detail_noise.v4d 及
  静态参考 weather.png 由 tools/generate_rdr2_cloud_assets.py 程序化生成（CC0），
  atmosphere_lut.h2d 由 tools/generate_atmosphere_luts.py 按 Hillaire EGSR 2020
  “A Scalable and Production Ready Sky and Atmosphere Rendering Technique” 论文公开的
  Earth 大气参数生成透射率 / 多次散射 LUT（CC0），均不含任何游戏素材或第三方数据；
  云层实现思路参考 SIGGRAPH 2019 演讲 “Creating the Atmospheric World of Red Dead
  Redemption 2: A Complete and Integrated Solution”（Fabian Bauer, Rockstar Games）。
  与 Rockstar Games / Take-Two Interactive / Epic Games 无关。
- 鲸鱼女孩模型与贴图：DeepSeek-whale-girl-3D（作者 azwosile）的“大肥鱼第二版”
  https://github.com/azwosile/DeepSeek-whale-girl-3D
  模型、贴图、Blender 工程与角色图像采用 CC BY-NC-SA 4.0（仅限非商用，相同方式共享）
  https://creativecommons.org/licenses/by-nc-sa/4.0/
  本包中的 fish2.model 与 whale_*_{base,aux}.png 为改编版本（导出、降采样、通道打包），
  按相同 CC BY-NC-SA 4.0 分发。详见 assets/whale_girl/ATTRIBUTION.md。
  项目名称不代表 DeepSeek、Tripo 或 Blender 官方背书。
- 鲸鱼女孩棋盘舞台背景（checker_base.png / checker_aux.png / shadow_blob.png /
  studio_sky.png）：由 tools/generate_whale_girl_backdrop.py 程序化生成，CC0。
- 玻璃杯 DSDF 场景资源（assets/glass_cup/studio_env.png、table_wood.png）：
  由 tools/generate_glass_cup_assets.py 使用 NumPy / Pillow 程序化生成，CC0；
  DSDF 多界面光线追踪器、玻璃杯/水体/三拼胡桃木板桌、白色墙壁（白色灰泥/护墙板/
  腰线/踢脚线）、黑白棋盘格立体瓷砖地面、单扇木框窗与窗外程序化庭院景色为
  shaders/scene.frag 与 projects/glass_cup/src/App.cpp 的原创实现，不含第三方
  图像或模型。
- BVH 实时光线追踪展厅（bvh_scene）：全部场景几何、材质、光源、SAH BVH 构建、
  DDA / Octree / VDB / SDF 对比加速结构构建与遍历、数据纹理打包与 GPU 光线追踪
  均为 projects/bvh_scene/src/App.cpp 与 shaders/scene.frag 的原创运行时实现，
  不使用任何外部模型或贴图，CC0。
- PBR Book 第 8 章单场景采样对比（pbr_sampling）：解析式 Cornell 风格房间、
  面光源与双球、RNG / 分层 / Halton 低差异序列、半球/余弦/高光瓣映射、NEE/MIS
  路径追踪器与 HUD 均为 projects/pbr_sampling/src/App.cpp 与
  shaders/sampling_scene.glsl 的原创实现，不使用任何外部模型或贴图，CC0。
  算法主题参考 Physically Based Rendering: From Theory to Implementation 第 8 章，
  未包含书籍代码或素材。

排错
----
- 双击后立即退出：在 cmd.exe 中运行对应的 start-*.cmd，查看错误信息。
- 提示 Vulkan 设备初始化失败：更新显卡驱动，确认显卡支持 Vulkan 1.3。
- 项目 DLL 缺失：确认 solar_system.dll / scene_template.dll /
  volumetric_clouds.dll / rdr2_clouds.dll / whale_girl.dll /
  glass_cup.dll / bvh_scene.dll / pbr_sampling.dll 与 exe 同目录。
- 编译器报错：检查 shaders/ 是否完整，或先用 F5 重建。
- 如果杀毒软件拦截 glslc.exe，请将整个目录加入信任。

纹理通过 Windows Imaging Component (WIC) 解码，无需 stb_image。
体积云 R8 体积文件（V3D1 头 + 250×170×307 密度）由引擎校验后上传为带 mip 链的
3D 纹理；主光线采样 mip 0，太阳阴影步进采样预过滤 LOD 1.5。
rdr2_clouds 的 atmosphere_lut.h2d 使用 H2D1 原始 RGBA16F 2D 纹理格式（线性 clamp 采样），
sky_view_lut.frag 每帧更新 192×108 RGBA16F Sky-View LUT。天气图使用 ABI v5 动态 RGBA8
2D 纹理（两张 128×128 ping-pong，repeat 采样 + GPU mip 链）；rdr2_clouds.frag 以
Sky-View LUT / 透射率 LUT 完成物理空气透视（地面与云层）。
