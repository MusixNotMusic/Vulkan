Vulkan Solar System / Terrain Forest / Volumetric Clouds / Whale Girl - Windows x64 Release
==========================================================================================

一个基于 Vulkan 1.3 的多项目演示：
- 太阳系模拟（开普勒轨道、行星自转、土星环、解析软阴影）
- 程序化地形森林（高度场、树木、岩石、海水、程序化天空）
- 基于 Walt Disney Animation Studios（WDAS）真实体积云数据集的 PBR 体积云（250×170×307 三维密度纹理；Beer-Lambert 消光、双叶 HG 相位、太阳步进阴影、多重散射近似、深蓝天空背景）
- 鲸鱼女孩（大肥鱼 v2）PBR 渲染演示：151,217 三角形蒙皮模型、63 根骨骼、CPU 线性混合蒙皮 + 动作/待机、可选骨架叠加显示、Cook-Torrance GGX PBR（反照率/法线/粗糙度/金属度贴图）；角色站在 240 m 棋盘平面上，使用普通平行光太阳 + 半球环境光 + 渐变天空，柔和接触阴影（不做体积渲染）
- 场景模板与独立 exe 示例

所有场景共享 engine_core：窗口、Vulkan 设备、纹理、文字、光照、阴影、
MSAA 和热重载。本目录是便携式发布包，解压后即可运行。

启动
----
推荐双击对应启动脚本：

- start.cmd                  默认项目（太阳系）
- start-solar_system.cmd     太阳系
- start-scene_template.cmd   场景模板（旋转地球方块）
- start-terrain_forest.cmd   地形森林
- start-volumetric_clouds.cmd PBR 体积云
- start-whale_girl.cmd       鲸鱼女孩 PBR 渲染演示（棋盘地面 + 动画骨架）
- start-standalone.cmd       独立 exe 示例（StandaloneDemo.exe）

也可以直接运行：

  VulkanFramework.exe --project solar_system
  VulkanFramework.exe --project scene_template
  VulkanFramework.exe --project terrain_forest
  VulkanFramework.exe --project volumetric_clouds
  VulkanFramework.exe --project whale_girl
  StandaloneDemo.exe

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

地形森林操作
------------
鼠标左键拖拽     环绕相机
滚轮             缩放（14 - 180 m）
W / A / S / D    平移观察点
Shift            加速移动
Space            自动环绕开 / 关
R                重置相机
F5 / F6          重编译 shader / 重载场景 DLL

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

场景模板 / Standalone 操作
--------------------------
鼠标拖拽旋转、滚轮缩放、Space 暂停。

目录
----
VulkanFramework.exe        主程序（运行场景项目 DLL）
solar_system.dll           太阳系热重载项目
scene_template.dll         场景模板热重载项目
terrain_forest.dll         地形森林热重载项目
volumetric_clouds.dll      体积云热重载项目
whale_girl.dll             鲸鱼女孩 PBR 棋盘舞台热重载项目
StandaloneDemo.exe         独立可执行项目（内置场景，无 DLL）
shaders/                   GLSL 源码（cloud.frag 为 WDAS 体积云步进渲染，scene.frag 含 GGX PBR）
assets/textures/           行星纹理、草地纹理、程序化天空
assets/disney_cloud/       WDAS 云密度三维纹理（wdas_cloud_eighth_density.r8v）与版权说明
assets/whale_girl/         鲸鱼女孩模型（fish2.model）、PBR 贴图对、棋盘/天空/阴影程序化资源与版权说明
glslc.exe                  runtime shader 编译器
vulkan-1.dll               Vulkan loader
MSVCP140.dll               VC++ runtime
VCRUNTIME140.dll           VC++ runtime
VCRUNTIME140_1.dll         VC++ runtime
start*.cmd                 启动脚本
screenshot.png             太阳系截图
terrain_forest.png         地形森林截图
volumetric_clouds.png      体积云截图
whale_girl.png             鲸鱼女孩 PBR 棋盘舞台截图
BUILD_INFO.txt             构建信息
THIRD_PARTY_NOTICES.txt    第三方许可证说明

多项目架构
----------
- VulkanFramework.exe 读取 --project <id>，加载对应的 <id>.dll。
- 所有场景项目共享 engine_core：窗口、Vulkan 设备、纹理、文字、
  光照、阴影、MSAA 和热重载机制。
- 新场景项目只需要实现 AppApi（fwAppInfo / fwAppInit / fwAppFrame /
  fwAppShutdown），并在 projects/projects.manifest 注册。
- StandaloneDemo.exe 演示另一种形态：场景代码直接链接进独立 exe，
  不经过 DLL，适合需要自定义渲染或入口的程序。

Shader 热重载
-------------
包内带有 glslc.exe。编译 shaders/ 下的 .vert/.frag 并保存后，引擎会
自动重新编译并重建管线；编译失败会保留上一个可用管线。
F5 可强制全量重编译。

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
- 草地纹理：ambientCG Grass004
  https://ambientcg.com/view?id=Grass004
  License: CC0 1.0
- 地形天空：由项目内 tools/generate_sky.py 生成（CC0）
- 体积云：Walt Disney Animation Studios Cloud Data Set（wdas_cloud_eighth.vdb
  的 eighth 分辨率密度网格转换而来的 R8 三维纹理；已裁剪并 sqrt 编码）
  © 2017 Disney Enterprises, Inc.，License: CC BY-SA 3.0
  https://creativecommons.org/licenses/by-sa/3.0/
  参考照片：Kevin Udy, Colorado Clouds Blog（CC BY-SA 3.0）
  详见 assets/disney_cloud/ATTRIBUTION.md 与 assets/textures/ATTRIBUTION.md。
  云体密度数据及其改编版本（wdas_cloud_eighth_density.r8v）按 CC BY-SA 3.0 分发；
  天空背景、辐射传输着色器与交互代码为本项目原创实现。
- 鲸鱼女孩模型与贴图：DeepSeek-whale-girl-3D（作者 azwosile）的“大肥鱼第二版”
  https://github.com/azwosile/DeepSeek-whale-girl-3D
  模型、贴图、Blender 工程与角色图像采用 CC BY-NC-SA 4.0（仅限非商用，相同方式共享）
  https://creativecommons.org/licenses/by-nc-sa/4.0/
  本包中的 fish2.model 与 whale_*_{base,aux}.png 为改编版本（导出、降采样、通道打包），
  按相同 CC BY-NC-SA 4.0 分发。详见 assets/whale_girl/ATTRIBUTION.md。
  项目名称不代表 DeepSeek、Tripo 或 Blender 官方背书。
- 鲸鱼女孩棋盘舞台背景（checker_base.png / checker_aux.png / shadow_blob.png /
  studio_sky.png）：由 tools/generate_whale_girl_backdrop.py 程序化生成，CC0。

排错
----
- 双击后立即退出：在 cmd.exe 中运行对应的 start-*.cmd，查看错误信息。
- 提示 Vulkan 设备初始化失败：更新显卡驱动，确认显卡支持 Vulkan 1.3。
- 项目 DLL 缺失：确认 solar_system.dll / scene_template.dll /
  terrain_forest.dll / volumetric_clouds.dll / whale_girl.dll 与 exe 同目录。
- 编译器报错：检查 shaders/ 是否完整，或先用 F5 重建。
- 如果杀毒软件拦截 glslc.exe，请将整个目录加入信任。

纹理通过 Windows Imaging Component (WIC) 解码，无需 stb_image。
体积云 R8 体积文件（V3D1 头 + 250×170×307 密度）由引擎校验后上传为带 mip 链的
3D 纹理；主光线采样 mip 0，太阳阴影步进采样预过滤 LOD 1.5。
