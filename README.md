# Vulkan Multi-Project · Solar System · Terrain Forest · Volumetric Clouds · RDR2-Style Clouds · Whale Girl PBR · DSDF Glass Cup · BVH Ray-Traced Gallery · Hot-Reload Framework

![solar system](docs/screenshot.png)

原生 **Win32 + Vulkan 1.3** 的多项目演示：太阳系模拟、程序化地形森林、基于 WDAS 真实云数据集的 PBR 体积云、**RDR2 风格（SIGGRAPH 2019）程序化体积云**、鲸鱼女孩 PBR 渲染演示（棋盘地面 + 动画骨架），同时是一套**混合多项目**框架：

- 在线纹理地图（2K，Sun / 八大行星 / 月球 / 土星环 / 银河星空）
- 实时开普勒轨道、行星自转、地月系统、土星环
- 文字标注行星与轨道，HUD 显示选中天体资料
- 太阳视角的解析软阴影 + 土星环平面阴影 + 深度遮挡
- 4× MSAA、sRGB、ACES tone mapping、太阳辉光、镜头级相机对焦
- **程序化地形森林场景**：高度场地形、766 棵树、岩石、海水、程序化天空
- **PBR 体积云案例**：基于 **Walt Disney Animation Studios Cloud Data Set** 真实云密度数据（250×170×307 R8 三维纹理 + mip 链）；Beer-Lambert 消光、双叶 Henyey-Greenstein 相位、太阳方向步进自阴影、多重散射近似、深蓝天空背景
- **RDR2 风格程序化体积云 + 运行时双层天气模拟 + 物理大气（SIGGRAPH 2019 / EGSR 2020）**：云层参照 *Creating the Atmospheric World of Red Dead Redemption 2: A Complete and Integrated Solution*（F. Bauer, Rockstar Games）实现——CPU **双层 2D 天气模拟**（`WeatherSimulation`，128×128 周期网格、10 Hz：气压梯度风 + 摩擦入流 + 平流/扩散 → 低层辐合上升 → 凝结/蒸发/降水 → 气压反馈 → 水汽抬升到高层 → 高层风切变/砧状云，局部水汽源维持稀疏云团与大片晴空间隙），输出动态 RGBA8 天气图（覆盖 / 云型 / 湿度 / 风切变，85 km 平铺，双层 ping-pong 动态纹理 + GPU 生成 mip 链，绑定 scene-set binding 4）；**4 种云型预设**（`C` 切换：局部积云 / 层云-层积云 / 浓积云 / 积雨云）控制云壳高度（0.8–3.0 km 至 1.0–9.2 km）、高度梯度与侵蚀；**可无缝平铺 3D 噪声**（128³ RGBA Perlin-Worley 形状体积 + 64³ RGBA Worley 细节侵蚀体积，`V4D1` 格式）；大气按 *A Scalable and Production Ready Sky and Atmosphere Rendering Technique*（S. Hillaire, EGSR 2020）实现——**物理 Rayleigh / Mie / 臭氧吸收介质** + **256×64 透射率 LUT** + **32×32 多次散射 LUT（Ψms 无限阶几何级数）** + 每帧 **192×108 Sky-View LUT（含 Mie 前向散射光晕与多次散射）**，太阳圆盘按透射率逐像素合成，云层在各高度采样真实太阳透射率（日落变红、高云仍受光）；**物理 LUT 空气透视**（地面由 Sky-View LUT 入射散射 + 透射率进行雾化补偿；云层按首个云命中深度查询透射率 LUT，向下被行星遮挡的射线回退到介质积分，并用 Sky-View 前缀散射填充云后天空，日出/日落与高空云海呈现真实的大气透视）；**低空自动全分辨率、高空（>6.6 km）自动半分辨率 RGBA16F 光线步进 + 全分辨率地面感知 Catmull-Rom 双三次上采样合成**（云↔空保持纯双三次平滑、仅坚硬地面边界做深度拒绝）、IGN 抖动 + 距离自适应步长 + **入云回退（backtrack）**、预取天气的粗 LOD 自阴影；海平面 6360 km **棋盘星球地面**（解析盒式滤波抗锯齿棋盘、云影、物理 LUT 空气透视）；镜头为第一人称自由飞行，支持 **`1`–`5` 海拔预设**（地面 40 m / 云底 1120 m / 云中 3100 m / 云顶 5500 m / 高空 9200 m）与 `Q`/`E` 连续升降；Release 中画质实测约 **82–156 FPS**（高空半分辨率约 103 FPS）
- **鲸鱼女孩 PBR 渲染演示（棋盘地面 + 动画骨架）**：从开源项目 [azwosile/DeepSeek-whale-girl-3D](https://github.com/azwosile/DeepSeek-whale-girl-3D) 的 `FISH2_rig_r002.blend` 导出蒙皮模型（151,217 tris / 63 骨骼 / 228 帧动作）；CPU 线性混合蒙皮 + 全骨骼叠加可视化；**Cook-Torrance GGX PBR**（反照率 + 法线 + 粗糙度 + 金属度贴图），普通平行光太阳 + 半球环境光 + ACES 色调映射；角色站在 **240 m 重复棋盘平面** 上（程序化 PBR 棋盘贴图、柔和接触阴影、程序化渐变天空；**不做体积渲染**）
- **DSDF 狄拉克δ分布玻璃杯（`glass_cup`）**：一间白色墙壁的小屋里，胡桃木三拼木板桌上放着一只盛水的玻璃杯，用 **DSDF（Dirac-delta Scattering Distribution）** 处理复杂玻璃表面——每个空气/玻璃/水界面都由精确 Fresnel 加权的 δ-BRDF 镜面反射与 δ-BTDF Snell 折射组成，显式栈确定性追踪多界面路径和（≤5 层、全反射、Beer-Lambert 玻璃/水体吸收与可选体积散射、RGB 三通道色散）；解析 SDF 圆角玻璃杯壳 + 水柱 + 三拼胡桃木板桌（板缝/裙板/桌腿，清晰木纹）+ 白色房间（白色灰泥墙、白色护墙板/腰线/踢脚线、**黑白棋盘格立体瓷砖地面**（倒角斜边法线/凹缝勾缝/抛光黑砖与大理石白砖/清漆反射）、后墙唯一一扇 2×3 格白框窗与窗外程序化蓝天白云/山丘庭院），平行阳光穿过单窗在桌面/地板投下带窗棂阴影的窗格光斑（`gcSunPatch`），玻璃杯在光斑内投下胶囊形阴影与动态青色焦散；支持完整 DSDF / 仅 δ-BRDF / 仅 δ-BTDF 模式、3 组光照预设、水位/玻璃 IOR/色散/曝光调节、轨道相机与自适应 4× RGSS；Release 1280×800 实测约 **91 FPS**
- **BVH 实时光线追踪展厅（`bvh_scene`）**：App 在 CPU 上程序化生成 **152 个图元**（球体/盒/圆柱/三角形：中央大铬球、玻璃球与玻璃立方体、八面体晶体、二十面体、堆叠立方体/圆盘、约 30 个悬挂小球与地面陈设）+ **31 种材质**（抛光棋盘地砖、金属/玻璃/塑料/自发光等）+ **6 个显式光源**（3 个矩形面光源：顶灯槽、冷蓝后窗、暖橙左窗；3 个悬挂发光球灯），实时构建 **SAH BVH**（143 节点 / 72 叶 / 最大深度 9，约 0.1 ms）并打包上传为 128×128 动态 RGBA8 数据纹理（16-bit 量化 AABB/图元/材质/灯光记录）；`scene.frag` 的 `MATERIAL_PBR_BVH_SCENE` 分支在 GPU 上迭代遍历 BVH，完成主光线、NEE 面光源 2×2 软阴影 + 球灯直接照明、金属/光滑地面反射与玻璃 Fresnel 反射/折射多分支追踪（显式栈、深度 ≤2）；支持暖光画廊/霓虹夜展/冷白日光三组光照、完整光追/仅直接光/暴力遍历对比、1x–4x 旋转栅格超采样、轨道相机与半透明 HUD 面板；Release 1280×800 实测约 **22 FPS**
- **共享 engine_core + 多个场景 DLL + 独立 exe** 的混合架构
- **Shader 热重载 + 多项目 C++ 热重载**，改代码/改 Shader 不重启

![terrain forest](docs/terrain_forest.png)

![volumetric clouds](docs/volumetric_clouds.png)

![rdr2 clouds](docs/rdr2_clouds.png)

| 云底 1120 m | 云中 3100 m | 高空 9200 m |
| --- | --- | --- |
| ![rdr2 cloud base](docs/showcase_rdr2_alt1_cloudbase.jpg) | ![rdr2 in cloud](docs/showcase_rdr2_alt2_incloud.jpg) | ![rdr2 high](docs/showcase_rdr2_alt4_high.jpg) |

![whale girl](docs/whale_girl.png)

![stanford dragon](docs/stanford_dragon.png)

| BRDF 反射（不透明 GGX） | 逆光 BTDF 透射 | BSSRDF 次表面散射 |
| --- | --- | --- |
| ![stanford dragon BRDF](docs/stanford_dragon_brdf.png) | ![stanford dragon backlit](docs/stanford_dragon_backlit.png) | ![stanford dragon BSSRDF](docs/stanford_dragon_bssrdf.png) |

![water pool](docs/water_pool.png)

| BRDF only（反射） | BRDF + BTDF（折射） | 金色黄昏完整水体 |
| --- | --- | --- |
| ![water pool BRDF](docs/water_pool_brdf.png) | ![water pool combined](docs/water_pool_combined.png) | ![water pool golden](docs/water_pool_golden.png) |

![water pool underwater](docs/water_pool_underwater.png)

| 贴近水面（水上 5 mm）：池壁水线带 + 水面折射 | 贴近水面（水下 5 mm）：Snell 窗口 + 内反射 |
| --- | --- |
| ![water pool surface above](docs/water_pool_surface_above.png) | ![water pool surface under](docs/water_pool_surface_under.png) |

![DSDF glass cup](docs/glass_cup.png)

| 拉远室内视角：胡桃木桌 + 白墙/白色护墙板 + 单扇白框窗 + 黑白棋盘格立体地面 | 高角度俯视：棋盘瓷砖倒角/勾缝/高光反射 + 木桌光斑/杯影/焦散 | 金色黄昏预设 |
| --- | --- | --- |
| ![glass cup room](docs/glass_cup_room.png) | ![glass cup floor](docs/glass_cup_floor.png) | ![glass cup golden](docs/glass_cup_golden.png) |

| 冷调天光预设 | 仅 δ-BRDF 反射 | 仅 δ-BTDF 折射 |
| --- | --- | --- |
| ![glass cup cool](docs/glass_cup_cool.png) | ![glass cup BRDF only](docs/glass_cup_brdf_only.png) | ![glass cup BTDF only](docs/glass_cup_btdf_only.png) |

| 近距离特写（水线 / 厚底 / 色散 / 木桌纹理 / 光斑与杯影） | 色散对比：`dispersion = 0`（左） vs `dispersion = 0.045`（右） |
| --- | --- |
| ![glass cup closeup](docs/glass_cup_closeup.png) | ![glass cup dispersion](docs/glass_cup_dispersion.png) |

![BVH ray-traced gallery](docs/bvh_scene.png)

| 霓虹夜展预设 | 冷白日光预设 | 仅直接光 + 软阴影（对比） |
| --- | --- | --- |
| ![bvh scene neon](docs/bvh_scene_neon.png) | ![bvh scene daylight](docs/bvh_scene_daylight.png) | ![bvh scene direct](docs/bvh_scene_direct.png) |

| 反向环绕视角 | 高角度俯视（棋盘地面与悬挂装置） |
| --- | --- |
| ![bvh scene alt](docs/bvh_scene_alt.png) | ![bvh scene top](docs/bvh_scene_top.png) |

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

### RDR2 风格程序化体积云 + 双层天气模拟 + 物理大气（SIGGRAPH 2019 / EGSR 2020，`rdr2_clouds`）
参照演讲 *Creating the Atmospheric World of Red Dead Redemption 2: A Complete and Integrated Solution*（Fabian Bauer / Rockstar Games，SIGGRAPH 2019 Advances in Real-Time Rendering）的天气图 / 3D 噪声形态控制管线，以及论文 *A Scalable and Production Ready Sky and Atmosphere Rendering Technique*（Sébastien Hillaire，EGSR 2020）的物理大气模型与 LUT 方案，在 `projects/rdr2_clouds/src/WeatherSimulation.{h,cpp}`、`shaders/rdr2_clouds.frag` + `shaders/sky_view_lut.frag` 中实现运行时双层天气模拟、程序化体积云与整片物理大气（不使用任何预烘焙云网格 / 游戏素材）：

- **CPU 双层 2D 天气模拟（`WeatherSimulation`）**：128×128 周期网格（85 km 平铺，约 664 m/texel，10 Hz 步进），低层 + 高层分别演化气压异常 `p0/p1`、湿度 `q0/q1`、云水 `c0/c1`、降水/湿度累积 `w0/w1`、风场 `u/v`：
  - 局部高斯水汽源（默认视角前方及 85 km 周期域内共 8–10 个，部分为出生点正前方云团）提供水汽；远离水源处湿度缓慢松弛回背景值，使长时运行保持稀疏局部云团与大片晴空间隙（2000 步后模拟云覆盖稳定在约 16%–31%）。
  - 风场 = 基础风 + 气压梯度地转风 + 向低压的摩擦入流（松弛响应）；半拉格朗日平流 + 扩散输运各层气压/湿度/云水。
  - 辐合（`-∇·u`）与低压异常抬升形成上升气流，降低饱和阈值 → 凝结成云水；凝结进一步降低低层气压（气压反馈正反馈）；蒸发、降水（湿度累积）与风切变（高层与低层风速差）。
  - 强上升气流把低层水汽输送到高层，高层辐合/低压继续凝结形成高层云水并升高高层气压（砧状/塔状云）；高风切变区云塔随高度倾斜。
  - 输出 RGBA8 动态天气图：**R = 局部覆盖率（簇外为 0）、G = 云型（层云 → 积云 → 浓积云 → 积雨云）、B = 湿度/降水、A = 风切变/高层对流**。App 用两张 128×128 RGBA8 动态 2D 纹理（`EngineApi::createDynamicTexture2D/updateDynamicTexture2D`，线性 repeat 采样 + GPU 每帧更新时生成完整 mip 链）ping-pong 交换并绑定到 scene-set binding 4；HUD 实时显示模拟覆盖率。
- **云型预设（`C` 键 / `RC_CLOUD=0..3`）**：在天气模拟之上切换 4 种局部云型；`T` 的暴雨预设也会自动选中积雨云：

  | 预设 | 模拟机制 | 云壳高度 | 密度 / 侵蚀倍率 |
  | --- | --- | --- | --- |
  | 0 局部积云 | Cumulus | 1.2–5.2 km | 1.00 / 1.00 |
  | 1 层云/层积云 | Stratus | 0.8–3.0 km | 0.86 / 0.55 |
  | 2 浓积云 | Congestus（强高层风切变） | 1.1–6.8 km | 1.00 / 1.05 |
  | 3 积雨云 | Cumulonimbus（强上升/砧状云） | 1.0–9.2 km | 1.05 / 1.00 |

- **垂直高度梯度与云型形态**：`heightGradient(h, cloudType)` 按天气图 G 通道在层云（低而薄，0–0.48）、积云（平坦凝结云底 + 0.30–1.02 渐收云顶）、浓积云（0.58–1.05）、积雨云（0.80–1.08 贯穿云壳）之间平滑混合；顶部淡出保持线性，让 3D 形状噪声与侵蚀细节决定云顶轮廓。风切变 A 控制云塔随高度 `h²` 的倾斜与砧状展开，湿度 B 增厚云芯；层云型自动降低高频侵蚀并保持低平薄片。
- **可无缝平铺 3D 噪声**（`tools/generate_rdr2_cloud_assets.py`，NumPy 生成）：`shape_noise.v4d` 128³ RGBA（R = Perlin-Worley，G/B/A = 反相 Worley FBM，单元 4/8/16、8/16/32、16/32/64）与 `detail_noise.v4d` 64³ RGBA（反相 Worley FBM 细节侵蚀，按 4× 频率采样）。密度评估流程：动态天气图（世界空间采样，无额外全局漂移；按距离 mip）→ 形状采样（`remap(Perlin, WorleyFBM-1, 1)`）→ 低频形状通道对归一化高度做 ±4.5% 起伏（打破平坦云底）→ 云型高度包络 → 按局部 coverage 重映射裁切成独立云岛 → 空区提前返回 → 高频细节侵蚀 `remap(baseCloud, detailErode·erosion, 1)`（侵蚀强度随高度 13% → 25%，层云再乘 0.72）→ 湿度增厚与云壳边缘淡出；所有噪声层按距离自动选择 mip（`textureLod`），避免远处闪烁。
- **球壳云层与棋盘地面**：云层为海平面半径 6360 km 星球上空的球壳，底/顶海拔随云型预设变化（1.2–5.2 km / 0.8–3.0 km / 1.1–6.8 km / 1.0–9.2 km）；解析求解光线与球壳顶部 / 底部空洞 / 地面交点的区间（至多两段）。海平面地面为**解析盒式滤波棋盘**（24 m 格，浅灰 / 深灰蓝两色；用相邻像素光线求地面覆盖足迹，对 1D 方波做精确盒式积分再相乘，支持半分辨率/任意 FOV/窗口尺寸，格子边缘平滑抗锯齿且亚像素格自然过渡到平均色），受物理太阳透射率、云影投影与物理天空环境光照明；**地面与云层均应用物理 LUT 空气透视**（见下），远景棋盘与云团随距离自然融入大气散射与消光。
- **物理大气模型（EGSR 2020）**：
  - **介质参数**（论文 Table 1）：Rayleigh 散射 `(5.802, 13.558, 33.1)e-6 /m`、标高 8 km；Mie 散射 `3.996e-6 /m` + 吸收 `4.40e-6 /m`、标高 1.2 km、Cornette-Shanks 相位 `g = 0.8`；臭氧吸收 `(0.650, 1.881, 0.085)e-6 /m`、`max(0, 1 - |h - 25 km| / 15 km)` 帐篷分布；星球半径 6360 km、大气顶 6460 km。
  - **静态 LUT 图集**（`assets/rdr2_clouds/atmosphere_lut.h2d`，512×64 RGBA16F，由 `tools/generate_atmosphere_luts.py` 生成，CC0）：**透射率 LUT 256×64**（Bruneton 2017 参数化，64 步数值积分到大气顶/遮挡地面）+ **多次散射 LUT 32×32**（按论文 Eq. 5–10：64 个均匀球面方向、20+ 步积分求二阶各向同性散射 `L_2nd` 与能量传输因子 `f_ms`，几何级数 `F_ms = 1/(1-f_ms)`，存储 `Ψ_ms = L_2nd·F_ms`，含地面 0.3 漫反射反弹）。
  - **动态 Sky-View LUT 192×108 RGBA16F**（`shaders/sky_view_lut.frag` 每帧渲染，按相机海拔与太阳方向实时更新）：经纬度参数化 + 非线性纬度映射压缩地平线细节，32 步积分沿视线求解 Rayleigh/Mie 单次散射（含太阳透射率 LUT）+ 多次散射 LUT；输出 RGB = 入射天空辐亮度（含 Mie 前向散射光晕，太阳圆盘不写入 LUT），A = 到达地面/大气顶的透射率。太阳圆盘在 `rdr2_clouds.frag` 中逐像素按透射率 LUT 合成，低太阳角自然变红变暗。
  - **物理光照与 LUT 空气透视**：云层在每个云采样点按高度/位置查询太阳透射率 LUT（`sunTransmittanceAtRel`），日落时低层云变暖变暗、高层/远云仍受光；地面直接光同理由太阳透射率驱动。按最新需求恢复**物理 LUT 空气透视**：天空背景直接采样 Sky-View LUT；棋盘地面由 `skyRadiance + skySample.a * localGround` 合成（Sky-View 入射散射 + 透射率对局部地面着色做雾化）；云层在合成阶段用视线方向透射率 `viewTransmittanceToDistance`（向上射线使用透射率 LUT 比值 `T(cam→TOA)/T(point→TOA)`，向下被行星遮挡的射线回退为同一大气介质消光剖面的 8 步中点积分）衰减云散射，并用 Sky-View LUT 前缀散射 `skyRadiance · (1-T_view)/(1-T_total)` 按云遮蔽量补足前景大气，残余背景仍受云透过率衰减；云底/云顶环境光由 Sky-View LUT 半球采样（天顶 + 4 个 30° 仰角方位）与物理地面反弹驱动，云底保持通透冷蓝灰。
- **步进与光照积分（锯齿 / 云层间隙 / 物理大气优化后）**：
  - 主步进：IGN 抖动起点（0.5× 半幅偏移减少颗粒）+ 距离自适应步长——云内步长 `clamp(t·0.0026, 34, 200 m)` 随距离增长；晴空步长按 1.4× 几何倍增并**封顶 4×（单步 ≤ 900 m）**；**入云回退（backtrack）**：晴空大步首次命中云体时回退到上一个晴空采样点，以最小步长重新精细步进云层入口（每段一次），消除低仰角射线切过云缘造成的横向断口与切片；透射率均值 `< 0.01` 提前退出（浓云中更早触发，提升帧率）。
  - 太阳自阴影：复用主采样点的天气图查询，仅采预过滤形状体积（2× LOD 偏置、跳过细节侵蚀，纹理采样减半）；步长 30 m 起按 1.16 几何增长、每段内按黄金比低差异序列随机偏移采样位置；光学深度 τ > 12 时提前终止；低/中/高画质 8 / 12 / 16 步。
  - 云光照：Beer-Lambert 消光、双叶 Henyey-Greenstein 相位（0.62 前瓣 + -0.22 后瓣 + 0.07 各向同性 + 0.93 银边前向瓣）、4 阶多次散射透过率（0.56/0.26/0.13/0.05）、powder 暗边；太阳辐亮度 = `SUN_ILLUMINANCE (12.5) × 太阳透射率 LUT`（物理色温/日落红化），环境光由物理天空驱动并保留高度遮蔽下限（云底通透灰蓝）；最后 ACES tone mapping + 每预设曝光（晴日 0.68 / 正午 0.64 / 黄昏 0.95 / 暴雨 0.78，`[` `]` 可调）。
- **自适应分辨率（低空全分辨率 / 高空半分辨率 + 地面感知双三次合成）**：默认按海拔自动切换——低于 6.3 km（地面/云底/云中/云顶）使用**全分辨率** `rdr2_clouds.frag`，棋盘地面与云层边缘最锐利；高于 6.6 km（高空云海，带迟滞防抖）切换 `CloudSettings::halfRes = 1`，先以半分辨率（640×400）渲染到 `RGBA16F` 离屏目标，alpha 写入**带符号距离键**——命中不透明棋盘地面写负值（`-clamp(dist/80 km)`），命中云层写正值（首个云命中距离 / 80 km），纯远空写 `+1.0`；随后 `shaders/cloud_composite.frag` 在全分辨率主渲染 pass 中做 4×4 Catmull-Rom 双三次重建（带 2×2 邻域极值钳制防止过冲振铃）：**云 ↔ 天空是软透明介质，不做任何深度拒绝、保持纯双三次平滑**；**仅在“地面 ↔ 天空/云”硬边界**（以最近 texel 为参考，符号不同时 `exp(-24·|Δdepth|)` 拒绝跨地面边界的抽头）保留锐利地平线；`RC_HALF=0/1` 可强制全/半分辨率，离屏/合成管线不可用时自动回退全分辨率。
- **多海拔查看**：第一人称自由飞行相机（拖拽转视角、`WASD` 平移、`Shift` 加速、`Q`/`E` 连续升降、滚轮调视野 35°–85°、`O` 自动巡航）。`1`–`5` 平滑切换到海拔预设：**地面 40 m**（棋盘地面 + 头顶局部积云）/ **云底 1120 m** / **云中 3100 m** / **云顶 5500 m** / **高空 9200 m**（俯视稀疏云岛与云影）；HUD 实时显示海拔、当前云型云层范围、云量倍率、曝光、画质、视野与太阳/天气/模拟覆盖状态。
- **时间 / 天气与云型预设**：`T` 循环时间/天气预设（曝光针对物理大气 + ACES 校准）：晴日（太阳仰角 32°、方位 -54°，云量 0.85）/ 正午（54°）/ 黄昏（5°、方位 -20°，金色低角度阳光与暖橙晚霞云层）/ 暴雨（17°，云量 1.50、密度 1.15，并自动选择积雨云）；`C` 循环 4 种云型（局部积云 / 层云-层积云 / 浓积云 / 积雨云）并重置对应双层天气模拟。方向键可连续调整太阳仰角/方位角（实时重渲染 Sky-View LUT 并让太阳/云色随物理透射率变化），`[` `]` 曝光，`-`/`=` 全局云量倍率，`V` 画质：低 40×8 / 中 56×12 / 高 80×16（主步数 × 太阳步数）。调试环境变量：`RC_ALT/RC_ALTM/RC_TIME/RC_CLOUD/RC_HALF/RC_COVER/RC_EXPO/RC_SUNEL/RC_SUNAZ/RC_POSX/RC_POSZ/RC_YAW/RC_PITCH/RC_FOV/RC_QUAL`。
- **性能**（动态双层天气模拟 + 物理 LUT 空气透视 + 解析棋盘抗锯齿 + 自适应分辨率）：Release、1280×800、GTX 1650、关闭 VSync、中画质（56×12）实测——地面 40 m（全分辨率）约 **82 FPS**、云底 1120 m 约 **142 FPS**、云中 3100 m 约 **156 FPS**、云顶 5500 m 约 **143 FPS**、高空 9200 m（半分辨率）约 **103 FPS**、暴雨积雨云预设约 **76 FPS**；`RC_HALF=0` 强制高空全分辨率约 42 FPS。
- 截图：`docs/rdr2_clouds.png`（默认地面视角），`docs/showcase_rdr2_alt{0..4}_*.jpg`（5 个海拔），`docs/showcase_rdr2_dusk.jpg`、`docs/showcase_rdr2_storm.jpg`、`docs/showcase_rdr2_cloud_types.jpg`（4 种云型预设对比）。

### RDR2 体积云 v2：时域重投影 + 半分辨率历史累积（`rdr2_clouds_v2`）

v2 与 v1 并行共存，完整设计评审见 [`docs/rdr2_clouds_v2.md`](docs/rdr2_clouds_v2.md)。核心变化：

- **帧序号驱动抖动 + 半分辨率时域解析**：`rdr2_clouds_v2.frag` 输出线性场景 HDR + 带符号距离键到每帧槽位 raw 目标；`rdr2_clouds_v2_temporal.frag` 使用 `prevViewProj` 重投影该槽位两帧前的历史（2 frames in flight 每槽位独立 raw + ping-pong 累积目标），做地面/天空与深度跳变拒绝、3×3 同表面邻域颜色钳制后按 `temporalBlend` 混合当前样本。
- **曝光与 ACES 后移**：线性 HDR 累积后，`rdr2_clouds_v2_composite.frag` 做 4×4 地面感知 Catmull-Rom 全分辨率合成，再应用曝光与 ACES tone mapping；调试视图跳过色调映射。
- **控制**：`B` 开关时域累积，`M` 循环新样本权重 `0.06/0.12/0.25/0.50`，`G` 循环调试视图（关闭 / 历史接受掩码 / 距离键）；海拔、天气、云型、画质、`R`、`O` 与 v1 一致。环境变量新增 `RC_TEMPORAL`、`RC_BLEND`、`RC_DEBUG`。
- **画质步数**：因时域累积填补低步数采样噪声，v2 低/中/高默认主步进 × 光照步进为 `28×5 / 40×8 / 60×12`。
- **远距离/高海拔持续可见（v2.1）**：晴空步进几何增长且不消耗主采样预算，云内使用 `steps + steps/2` 预算与入云 backtrack，可步进到地平线完整云壳；天气图 mip 上限 1.5、基础形状 mip 上限 2.5 + 远处覆盖率补偿，避免 LOD 把覆盖率峰值抹成零；动态地平线步进范围替代 420 km 硬截断；距离键扩展到 400 km（云上限 0.995、天空 1.0），远云不再被时域/合成误判为天空。
- **高层卷云 + 更丰富细节**：新增 12–16 km 世界空间高层卷云/卷层云壳层（高于相机最大海拔，风场拉伸 3D 噪声、细丝侵蚀、低消光），从地面/云顶/高空都能看到层次；低层加入世界空间域扭曲、积雨云砧拉伸、细节 UV 扰动与更强侵蚀，天气 UV 加入世界空间扭曲以减轻 85 km 重复感。
- **共存与回退**：v2 项目与 3 个新 shader 独立，`CloudSettings::variant == 2`；当时升级到 ABI v6 并追加 `CloudSettings` 时域字段（当前 ABI 已因透射 PBR 升至 v7）。v2 管线缺失时自动回退 v1 全屏管线，v1 文件与行为保持不变。

### 斯坦福龙 PBR：BRDF 反射 + BTDF 透射 + BSSRDF 次表面散射（`stanford_dragon`）

新增 `stanford_dragon` 场景，用斯坦福龙展示 PBR 中的 **BRDF（GGX 反射）**、**BTDF（折射透射）** 与 **BSSRDF（次表面散射）**，完整说明见 [`docs/stanford_dragon.md`](docs/stanford_dragon.md)：

- **模型与资源**：来自 Khronos glTF Sample Assets 的 `DragonAttenuation`（Stanford Graphics Library + CC0），由 `tools/import_stanford_dragon.py` 离线转换为 `assets/stanford_dragon/dragon.model`（76,809 顶点 / 91,216 三角形，`DRG1` 格式）与 `dragon_base.png`（RGB 暖白瓷质表面反照率，A 通道为厚度贴图）、`dragon_aux.png`；同时程序化生成棋盘舞台地面、棚拍 equirect 天空与柔和接触阴影。署名与修改说明见 `assets/stanford_dragon/ATTRIBUTION.md`。
- **引擎 BRDF/BTDF/BSSRDF 材质（ABI v7）**：`MeshDraw` / `ScenePushConstants` 新增 `transmission`、`ior`、`thicknessScale`、`attenuationDistance`、`dispersion`、`transmissionRoughness`；新增材质标志 `MATERIAL_PBR_TRANSMISSIVE`（透射型 PBR）、`MATERIAL_PBR_BTDF_ONLY`（仅输出透射项）与 `MATERIAL_PBR_BSSRDF`（次表面散射）。对透射/次表面材质，基础贴图 RGB 为表面反照率、A 为厚度贴图，`roughness` 为标量；透射材质 `baseColor.rgb` 为体积衰减颜色，BSSRDF 材质 `baseColor.rgb` 为散射颜色、`transmission` 为散射强度。
- **BSSRDF 次表面散射近似**：`MATERIAL_PBR_BSSRDF` 替换标准漫反射——使用 wrapped multi-scattering 漫射让光照绕过明暗交界线；按厚度贴图做波长相关 Beer-Lambert 吸收（薄处更亮、厚处更深色），叠加多重散射反照率增益；背光/前向透射项按 `max(dot(-N, L), 0)` 与视角对齐产生次表面透亮边缘；介电 Fresnel `(1 - F)` 控制进入体积的能量，GGX 表面高光/环境反射仍保留。`S` 键进入 BSSRDF 模式，`DRG_MODE=3` 可脚本切换。
- **BRDF 分支**：Cook-Torrance GGX 法线分布 + Smith 几何项 + Schlick Fresnel，直接光与舞台环境反射。
- **BTDF 分支**：`refract()` 计算入射介质折射（全反射回退反射方向）；R/G/B 按 `ior * (1 ± dispersion)` 分别折射实现色散；折射方向按 `roughness * transmissionRoughness` 向入射方向混合实现磨砂模糊透射；体积消光 `sigma = -log(attenuationColor) / attenuationDistance`，按 `exp(-sigma * thicknessMap * thicknessScale)` 做 Beer-Lambert 厚度衰减；Fresnel `(1 - F)` 能量分配到透射，并加入近似逆光直接体积透射。
- **舞台环境**：`scene.frag` 程序化棚拍天空/柔光箱 + 解析 `y=0` 棋盘地面求交，折射与反射中可看到真实扭曲的地面/天空与色散边缘；无云的不透明 PBR 场景仍走原 BRDF 管线不受影响。
- **控制**：`1` BRDF only（不透明瓷白龙）/ `2` BTDF only（仅透射）/ `3` BRDF + BTDF（琥珀玻璃，默认）/ `S` BSSRDF 次表面散射（蜡质/玉石扩散发光）；`4`–`7` 材质预设 琥珀玻璃 / 澄澈水晶 / 霜玉 / 寒冰；`T` 光照预设 柔光棚拍 / 逆光透射 / 冷调侧光；方向键调整太阳，`[` `]` 曝光，拖拽环绕，滚轮缩放，`O` 自动环绕，`R` 重置。调试环境变量：`DRG_MODE(0..3)/DRG_PRESET/DRG_LIGHT/DRG_YAW/DRG_PITCH/DRG_DIST/DRG_EXPO`。
- 截图：`docs/stanford_dragon.png`（BRDF+BTDF 琥珀玻璃）、`docs/stanford_dragon_brdf.png`（BRDF only）、`docs/stanford_dragon_backlit.png`（逆光透射）、`docs/stanford_dragon_bssrdf.png`（BSSRDF 次表面散射）。

### 泳池水体 PBR：BRDF 反射 + BTDF 折射 + BSSRDF 体积散射（`water_pool`）

新增 `water_pool` 场景：8×5 m 石材甲板泳池，完整说明见 [`docs/water_pool.md`](docs/water_pool.md)：

- **场景**：石材甲板开口 8×5 m、略小开口悬挑遮缝、平铺凸起压顶环、水面 `y=-0.10 m`、池底 `y=-1.50 m`；程序化 CC0 石材甲板纹理（`deck_base.png` / `deck_aux.png`）与纯渐变 equirect 天空（`pool_sky.png`，太阳辉光由 `sky.frag` 按实际太阳方向实时叠加）由 `tools/generate_water_pool_assets.py` 生成，见 `assets/water_pool/ATTRIBUTION.md`。
- **新材质标志 `MATERIAL_PBR_WATER_POOL`**（`scene.frag` 的 `shadePoolWater()`，复用 ABI v7 字段）：水面为单个水平 quad，池底/池壁/马赛克/焦散由着色器解析计算；`baseColor.a` = BTDF 权重、`specular` = BRDF 权重、`transmission` = BSSRDF 权重、`baseColor.rgb` = 水体吸收/散射颜色、`attenuationDistance` = 可见吸收距离、`ior` = 1.333、`roughness` = 水面高光粗糙度。
- **BRDF**：5 组解析正弦波生成动画波面法线；GGX D/G + Schlick Fresnel + 太阳直接高光；`poolSkyEnvironment()` 反射蓝天/地平线/太阳光晕，颜色与 `sky.frag` 背景完全一致（同一渐变与动态太阳辉光）。
- **BTDF**：`refract()` Snell 折射进入水体；`tracePoolInterior()` 解析求交池底与四壁；0.25 m 马赛克蓝/青/白拼花瓷砖 + 填缝；`poolCaustics()` 动态焦散光网；太阳穿水与视线路径用 `sigma = -log(waterColor) / attenuationDistance` 做 Beer-Lambert 光谱吸收。
- **BSSRDF**：参与介质多重散射近似——路径/深度相关的散射不透明度 `1 - exp(-sigmaAvg * path * 0.9)`、散射相位、环境+太阳散射光与青绿色 `inScatter`，产生水体内部柔和透亮体积辉光并柔化深处瓷砖对比。
- **自由视角可穿越水面（`U` 键）**：在岸上环绕与自由相机之间切换；自由相机可抬升穿过水面游出、再下潜进入水中，水下/水上着色按 `cameraPosition.y < POOL_WATER_Y` 自动切换。`App.cpp` 额外绘制水下瓷砖池壁/池底网格（`MATERIAL_PBR_POOL_TILES`，池壁向上延伸到甲板平面 `y=0`，水线以上部分按 `poolDryTileLighting` 干/湿瓷砖着色）；水下水面着色为精确内部菲涅尔 + Snell 窗口（`refract(rd,-N,ior)` 射向与 `sky.frag` 一致的外部天空/太阳，超过临界角全反射成像池内景，掠射角命中的水线以上池壁按干/湿瓷砖着色）+ 相机到水面路径吸收/BSSRDF 内散射。**水面进出过渡修复**：自适应近裁剪面 `clamp(0.30·|eye.y-waterY|, 0.002, 0.05)` + 水线保护带（自由相机不进入水面 ±5 mm 薄带）避免贴面时水面被近平面裁切造成天空/池底破洞；马赛克哈希改用量化轴向面法线消除亮色瓷砖水平条纹；`sky.frag` 解析方向导数 `textureGrad` 消除 equirect 接缝线。`W`/`S` 沿视线方向（抬头 + W 直接游出水面）、`A`/`D` 平移、`Q`/`E` 升降、`Shift` 加速、鼠标拖拽环视、滚轮推拉；甲板高度以下自动限制在池内防穿墙，以上可飞到泳池上方/周边观察。
- **控制**：`1` BRDF only / `2` BTDF only / `3` BRDF + BTDF / `S` BRDF + BTDF + BSSRDF（默认完整）；`U` 进入/离开可穿越水面的自由视角；`T` 光照预设 晴日午后 / 金色黄昏 / 湛蓝晴空；方向键调整太阳，`[` `]` 曝光，`Space` 暂停波浪/焦散，拖拽环绕，滚轮缩放，`O` 自动环绕，`R` 重置。环境变量 `WP_MODE(0..3)/WP_LIGHT/WP_YAW/WP_PITCH/WP_DIST/WP_EXPO/WP_TIME/WP_PAUSE/WP_FREECAM(或WP_UNDERWATER)/WP_UYAW/WP_UPITCH/WP_UPOSX/WP_UPOSY/WP_UPOSZ`。
- 截图：`docs/water_pool.png`（完整 BSSRDF）、`docs/water_pool_brdf.png`（BRDF only）、`docs/water_pool_combined.png`（BRDF+BTDF）、`docs/water_pool_golden.png`（金色黄昏）、`docs/water_pool_underwater.png`（水下视角看外部世界）、`docs/water_pool_surface_above.png`（贴近水面的水上视角：池壁水线带 + 水面折射）、`docs/water_pool_surface_under.png`（贴近水面的水下视角：Snell 窗口 + 内反射）。

### DSDF 狄拉克δ分布玻璃杯：木桌 · 白墙与单窗 · 平行阳光（`glass_cup`）

新增 `glass_cup` 场景：白色墙壁的小屋内，一张胡桃木桌上放着一只盛水玻璃杯，用 DSDF 处理复杂多界面玻璃表面，完整说明见 [`docs/glass_cup.md`](docs/glass_cup.md)：

- **DSDF 模型**：每个光滑界面的散射分布为两个 Dirac δ 分布——`f_r = F(θi)·δ(ωo − reflect(ωi))/|cos θo|`（δ-BRDF）与 `f_t = (1−F)·δ(ωo − refract(ωi, η))·η²/|cos θo|`（δ-BTDF）；精确 s/p 非偏振 Fresnel 权重，`sin²θt ≥ 1` 时全反射（无透射波瓣）。每个界面确定性分裂为反射/折射子路径，显式栈迭代求多界面路径和（最多 5 次界面事件、权重阈值 0.012、栈深 12）。
- **程序化几何**：解析 SDF 圆角玻璃杯壳（外半径 0.043 m、高 0.125 m、壁厚 5 mm、圆角 3.5 mm、20 mm 厚底）+ 内腔水柱（半径 0.038 m、默认水位 58%、IOR 1.333、解析正弦涟漪水面）；**胡桃木三拼木板桌**（`y = 0.75 m`、半尺寸 `x = 0.38 m, z = 0.27 m`、厚 0.045 m，三块沿 X 长向木板（接缝 `z = ±0.09 m`）+ 深色板缝/逐板色差 + 裙板半尺寸 `0.33×0.22 m` + 4 条方桌腿（`±0.33, ±0.22`），桌面/桌腿采样高对比胡桃木 PBR 贴图）；**白色房间**（`x∈[-2.35,2.45]`、`z∈[-2.10,2.70]`、地板 `y=0`、天花 `y=2.65`）：白色灰泥上墙 + 白色竖槽护墙板 + 白色腰线/踢脚线；**黑白棋盘格立体瓷砖地面**（0.36 m 方砖黑白交替：白砖带大理石纹、黑砖为抛光炭黑；0.013 m 凹缝深灰勾缝 + 0.030 m 倒角斜边解析法线扰动、窗光方向补光形成明暗倒角高光、勾缝 AO、逐砖轻微色差、黑砖高光清漆反射、墙角/桌腿接触 AO 与桌体投影）；后墙**唯一一扇**白框木窗（白漆窗套 0.075 m、加厚窗台 0.11 m、2 列 × 3 行玻璃格 + 白色窗棂；外框 `x∈[-1.30,0.40]`、`y∈[0.86,2.42]`），其余三面墙为纯白无窗墙面；窗外为程序化蓝天渐变、积云、远山、树篱与草坪。
- **平行阳光与光追效果**：`lightPosition.xyz` 为定向太阳方向（默认暖光午后仰角 `0.52 rad ≈ 30°` / 方位 `-2.885 rad ≈ -165°`，位于后墙窗外左上方；金色黄昏 17°，冷调天光 36°）；`gcSunPatch(p, sunDir)` 从桌面/地板/墙面/窗套沿太阳方向追到房间边界并检查是否穿过窗玻璃（扣除窗套、加厚窗台与 2×3 窗棂），生成随太阳方向实时移动的**窗形阳光光斑与窗棂阴影**（桌面与棋盘地砖上均可见）；光斑外桌面/地面仅保留环境与白墙反弹光；玻璃杯/水柱沿光线扫出**胶囊形平行光阴影**，阴影远端叠加水/玻璃聚焦的动态青色**焦散环**；玻璃/水面的反射与折射直接命中真实白墙、窗框与窗外景色。
- **材质与着色器**：新增 `MATERIAL_PBR_GLASS_DSDF = 1u << 12`（ABI v7 结构不变）；App 每帧提交相机前 1 m 的相机朝向全屏 quad，`textureId` 绑定环境反射贴图（`uTexture`）、`attachAuxTexture` 绑定胡桃木贴图（`uAuxTexture`）；`baseColor.rgb` = 水体吸收色、`baseColor.a` = 水位、`specular` = DSDF 模式（0 完整 / 1 仅 δ-BRDF / 2 仅 δ-BTDF）、`transmission` = 水体散射权重、`ior` = 玻璃折射率、`attenuationDistance` = 水体吸收距离、`dispersion` = 色散强度。`scene.frag` 内完成球面步进（AIR 对玻璃/水并集、GLASS/WATER 对当前介质出射）、SDF 梯度法线、界面介质判定、杯底与桌面零间隙接触特判、玻璃/水 Beer-Lambert 光谱吸收与水体散射、R/G/B 三通道色散；`gcTraceExternal()` 同时求交房间盒体与木桌/桌腿，`gcShadeExternal()` 着色白色灰泥/白色护墙板墙面与单窗（`gcWindowMasks()` 窗套+窗台+窗棂+玻璃混合、`gcOutdoorRadiance()` 窗外庭院）、黑白棋盘立体瓷砖地面（倒角法线 + 勾缝 + 清漆反射 + 窗格光斑）、天花、三拼胡桃木板桌/桌腿（清漆 GGX + 接触 AO + 窗格光斑 + 胶囊阴影 + 焦散环 + 按粗糙度选择 mip 的环境反射）；自适应 4× RGSS 仅对杯包围球内像素 4 采样。HUD 上方白墙用深棕色文字、下方木桌/瓷砖用带深色描边的浅色文字。
- **控制**：`1` 完整 DSDF（默认）/ `2` 仅 δ-BRDF 反射 / `3` 仅 δ-BTDF 折射；`T` 光照预设 暖光午后 / 金色黄昏 / 冷调天光；方向键调整太阳仰角/方位角（窗形光斑实时移动）、`-` `=` 水位、`I` 玻璃 IOR（1.45/1.50/1.58/1.66）、`C` 色散（0/0.014/0.028/0.045）、`[` `]` 曝光；拖拽环绕（可看到四面白墙、唯一一扇窗与黑白棋盘地面）、滚轮缩放（0.24–1.25 m，默认 `yaw 0.66, pitch 0.16, dist 0.82`）、`WASD` 屏幕相对平移、`Shift` 加速、`O` 自动环绕、`Space` 暂停水波/焦散、`R` 重置。调试环境变量：`GC_MODE/GC_LIGHT/GC_FILL/GC_IOR/GC_DISP/GC_SCATTER/GC_ATTEN/GC_YAW/GC_PITCH/GC_DIST/GC_EXPO/GC_PANX/GC_PANZ/GC_TIME/GC_PAUSE`。
- **资源（程序化 CC0）**：`tools/generate_glass_cup_assets.py` 生成 `assets/glass_cup/studio_env.png`（1024×512 equirect 环境反射贴图，用于桌面/地板柔和反射与太阳辉光）与 `table_wood.png`（512² RGBA 高对比胡桃木年轮/纤维纹理反照率 + 粗糙度），见 `assets/glass_cup/ATTRIBUTION.md`；白色墙壁、白框窗、黑白棋盘瓷砖地面、窗外庭院与所有几何/阳光光斑在着色器中解析生成。
- **性能**：Release、1280×800、GTX 1650、关闭 VSync、默认视角（自适应 4× RGSS + 3 通道色散 + 解析白墙/单窗/木桌/棋盘瓷砖/光斑阴影）：600 帧约 6.6 s ≈ **91 FPS**；动态循环保持单份追踪器代码，`scene.frag` 运行时编译约 0.9 s。
- 截图：`docs/glass_cup.png`（默认完整 DSDF，白墙/单窗/平行阳光窗格光斑/杯影/焦散/棋盘地面）、`docs/glass_cup_room.png`（拉远室内视角：白墙/白色护墙板/单扇白框窗/黑白棋盘格立体地面/胡桃木桌与光斑）、`docs/glass_cup_floor.png`（高角度俯视：黑白棋盘瓷砖倒角/勾缝/高光反射与木桌光斑/杯影/焦散）、`docs/glass_cup_brdf_only.png`（仅 δ-BRDF）、`docs/glass_cup_btdf_only.png`（仅 δ-BTDF）、`docs/glass_cup_golden.png`（金色黄昏）、`docs/glass_cup_cool.png`（冷调天光）、`docs/glass_cup_closeup.png`（近景特写）、`docs/glass_cup_dispersion.png`（色散 0 vs 0.045 对比）。

### BVH 实时光线追踪展厅：多物体 · 多光源 · SAH BVH（`bvh_scene`）

新增 `bvh_scene` 场景：室内几何展厅，完整说明见 [`docs/bvh_scene.md`](docs/bvh_scene.md)：

- **运行时 SAH BVH**：`projects/bvh_scene/src/App.cpp` 在 `fwAppInit` 中程序化生成房间、展台、约 150 个图元（球体 / 轴对齐盒 / 带盖圆柱 / 三角晶体）、31 种材质与 6 个光源；用 12 桶 SAH（3 轴质心分桶 + 前后缀包围盒面积代价，叶 ≤3 或代价不划算且 ≤8）构建 BVH：**152 图元 / 143 节点（72 叶，最大深度 9）**，构建约 **0.1 ms**。
- **数据纹理打包（ABI v5 动态 RGBA8）**：节点/图元/材质/灯光紧凑打包进 128×128 RGBA8 数据纹理（64 KiB，`createDynamicTexture2D` 首次上传；预设切换时 `updateDynamicTexture2D` 更新）：节点 4 texels（16-bit 量化 AABB + 16-bit 子索引/叶计数标志）；图元 5 texels（10 个 u16：`mat<<2|type` + 9 个 16-bit 量化几何参数）；材质 6 texels（12 个 16-bit 归一化字段：albedo/roughness/metallic/transmission/emission/ior/pattern/pulse）；光源 7 texels（type/center/A/B/emission）。着色器通过 `texelFetch` 读取并用浮点运算还原。
- **GPU 光线追踪（`shaders/scene.frag` 的 `MATERIAL_PBR_BVH_SCENE = 1u << 13` 分支）**：相机前 1 m 全屏 quad；显式栈迭代 BVH 遍历（slab 测试 + 叶节点图元求交；`bvhShadow` any-hit 阴影遍历且玻璃不阻挡阴影）；**NEE 直接光照**：3 个矩形面光源（顶灯槽、冷蓝后窗、暖橙左窗）主顶点固定 2×2 采样软阴影 + 中心代表方向镜面高光，3 个悬挂球灯（琥珀/青/品红，带呼吸脉冲）解析投影面积照明；二次反射顶点使用无阴影解析直射光以降低开销；**迭代分支光路**：铬/金/铜/钢等金属镜面反射、棋盘抛光地砖 Fresnel 反射、玻璃球/玻璃立方体/晶体精确 s/p Fresnel 反射 + 折射（含全反射与进入着色），显式栈深度 ≤2、10 槽；场景包含中央大铬球、玻璃球（内含发光核）、玻璃立方体 + 发光核、八面体晶体/金尖塔、二十面体、三层立方体、圆盘塔、约 30 个悬挂小球（黄金角螺旋 + 障碍剔除）与地面陈设；`pattern` 程序化棋盘地砖（0.85 m 黑白砖 + 石纹 + 缝隙）/ 墙面嵌板 / 天花网格；支持 1x/2x/4x 旋转栅格超采样。
- **光照预设与交互**：`1/2/3` 或 `T` 切换 暖光画廊 / 霓虹夜展 / 冷白日光（重新打包灯光与发光材质并上传）；`M` 循环 完整光追(BVH) / 仅直接光+软阴影 / 暴力遍历(无 BVH，对比)；`A` 循环 1x/2x/4x 抗锯齿；`Space` 暂停灯光呼吸；`O` 自动环绕；`R` 重置；`[` `]` 曝光；拖拽旋转、滚轮缩放、`WASD`/`Shift` 平移；HUD 半透明面板 + 描边文字显示 BVH/图元/材质/光源统计与当前模式。调试环境变量：`BVH_LIGHT/BVH_RENDER/BVH_AA/BVH_YAW/BVH_PITCH/BVH_DIST/BVH_PANX/BVH_PANZ/BVH_EXPO/BVH_TIME/BVH_PAUSE`。
- **性能**：Release、1280×800、GTX 1650、关闭 VSync、默认视角、AA 1x：240 帧约 10.9 s ≈ **22 FPS**；AA 4x（文档截图）约 5 FPS；`M` 暴力遍历模式明显更慢（用于对比 BVH 加速）。
- 截图：`docs/bvh_scene.png`（默认暖光画廊）、`docs/bvh_scene_neon.png`（霓虹夜展）、`docs/bvh_scene_daylight.png`（冷白日光）、`docs/bvh_scene_direct.png`（仅直接光+软阴影）、`docs/bvh_scene_alt.png`（反向环绕视角）、`docs/bvh_scene_top.png`（高角度俯视棋盘地面与悬挂装置）。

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
  - 场景项目编译为独立 DLL（`solar_system.dll`、`scene_template.dll`、`terrain_forest.dll`、`volumetric_clouds.dll`、`rdr2_clouds.dll`、`rdr2_clouds_v2.dll`、`whale_girl.dll`、`stanford_dragon.dll`、`water_pool.dll`、`glass_cup.dll`、`bvh_scene.dll`），由统一 runner 通过 `--project` 选择并热重载。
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
.\dev.cmd -Project rdr2_clouds         # RDR2 云 + 物理大气（SIGGRAPH 2019 / EGSR 2020）
.\dev.cmd -Project rdr2_clouds_v2      # RDR2 云 v2：时域重投影 + 半分辨率历史累积 + 调试视图
.\dev.cmd -Project whale_girl          # 鲸鱼女孩 PBR 渲染演示（棋盘地面 + 动画骨架）
.\dev.cmd -Project stanford_dragon     # 斯坦福龙 PBR：BRDF 反射 + BTDF 透射/折射/体积衰减/色散
.\dev.cmd -Project water_pool          # 泳池水体 PBR：BRDF 反射 + BTDF 折射/焦散/吸收 + BSSRDF 体积散射
.\dev.cmd -Project glass_cup           # DSDF 玻璃杯：狄拉克δ反射/折射 + 多界面路径 + 色散/吸收
.\dev.cmd -Project bvh_scene           # BVH 实时光线追踪展厅：SAH BVH + 多物体 + 多光源 + 反射/折射/软阴影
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
build/debug/bin/rdr2_clouds.dll
build/debug/bin/rdr2_clouds_v2.dll
build/debug/bin/whale_girl.dll
build/debug/bin/stanford_dragon.dll
build/debug/bin/water_pool.dll
build/debug/bin/glass_cup.dll
build/debug/bin/bvh_scene.dll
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

# RDR2 风格程序化体积云 + EGSR 2020 物理大气（2D 天气图 + 3D 噪声 + 透射/多次散射/天空视图 LUT + 棋盘地面 + 多海拔查看）
VulkanFramework.exe --project rdr2_clouds

# RDR2 风格体积云 v2（半分辨率时域重投影/历史累积 + 线性 HDR 累积 + 深度感知合成 + 调试视图）
VulkanFramework.exe --project rdr2_clouds_v2

# 鲸鱼女孩 PBR 渲染演示（棋盘地面 + 动画骨架）
VulkanFramework.exe --project whale_girl

# 斯坦福龙 PBR：BRDF 反射 + BTDF 折射透射 / 体积衰减 / 色散（1/2/3 切换反射/透射/组合）
VulkanFramework.exe --project stanford_dragon

# 泳池水体 PBR：BRDF 反射 + BTDF 折射/焦散/吸收 + BSSRDF 体积散射
VulkanFramework.exe --project water_pool

# DSDF 狄拉克δ分布玻璃杯：桌面玻璃杯与水体（多界面 δ-BRDF/δ-BTDF 路径和/色散）
VulkanFramework.exe --project glass_cup

# BVH 实时光线追踪展厅：多物体 + 多光源 + SAH BVH 加速（反射/折射/软阴影）
VulkanFramework.exe --project bvh_scene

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
rdr2_clouds|Atmospheric Clouds (RDR2-Style)
rdr2_clouds_v2|Atmospheric Clouds v2 (RDR2-Style, Temporal)
stanford_dragon|Stanford Dragon BRDF/BTDF PBR
water_pool|Water Pool BRDF/BTDF/BSSRDF PBR
glass_cup|DSDF Glass Cup (Dirac Delta BRDF/BTDF)
bvh_scene|BVH Ray-Traced Gallery (Lights / Multi-Object)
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

`rdr2_clouds` RDR2 风格程序化体积云控制：

| 输入 | 功能 |
| --- | --- |
| 鼠标左键拖拽 | 转动视角（第一人称自由观察） |
| `1` - `5` | 海拔预设：地面 40 m / 云底 1120 m / 云中 3100 m / 云顶 5500 m / 高空 9200 m（平滑升降） |
| `Q` / `E` | 连续降低 / 抬高海拔（`Shift` 加速） |
| `W` `A` `S` `D` | 水平飞行移动（`Shift` 加速 900 m/s） |
| 滚轮 | 调整视野 FOV（35° - 85°） |
| `C` | 循环云型预设：局部积云 / 层云-层积云 / 浓积云 / 积雨云（重置对应双层天气模拟） |
| `T` | 循环时间 / 天气预设：晴日 / 正午 / 黄昏 / 暴雨（暴雨自动切到积雨云） |
| 方向键 `↑` `↓` / `←` `→` | 调整太阳仰角 / 方位角（进入自定义天气） |
| `[` / `]` | 降低 / 提高曝光 |
| `-` / `=` | 降低 / 提高全局云量倍率（作用在模拟天气图覆盖率上） |
| `V` | 循环云画质（低 40×8 / 中 56×12 / 高 80×16 步进；低空全分辨率，高空自动半分辨率 + 双三次合成） |
| `O` | 自动巡航开/关（缓慢前飞 + 轻微偏航） |
| `R` | 重置相机位置、海拔、视角、时间预设、云型、云量与画质 |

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

**RDR2 风格体积云 + 物理大气** — 运行时云层形态与 2D 天气图由 `projects/rdr2_clouds/src/WeatherSimulation.{h,cpp}` 在 CPU 上实时演化（双层气压/风/水汽/云水反馈模拟，128×128 RGBA8 ping-pong 动态纹理 + GPU mip 链），`assets/rdr2_clouds/{shape_noise.v4d, detail_noise.v4d}` 由 `tools/generate_rdr2_cloud_assets.py` 程序化生成（NumPy 周期 Perlin / Worley，CC0）；`assets/rdr2_clouds/weather.png` / `weather_preview.jpg` 保留为同一脚本生成的静态程序化参考/基线（运行时不再加载）；`assets/rdr2_clouds/atmosphere_lut.h2d` 由 `tools/generate_atmosphere_luts.py` 按 EGSR 2020 论文的 Earth 大气参数生成（透射率 / 多次散射 LUT，CC0），均不含任何游戏素材或第三方数据；实现思路参考 SIGGRAPH 2019 演讲 *Creating the Atmospheric World of Red Dead Redemption 2: A Complete and Integrated Solution*（F. Bauer, Rockstar Games）与 EGSR 2020 论文 *A Scalable and Production Ready Sky and Atmosphere Rendering Technique*（S. Hillaire），与 Rockstar / Take-Two / Epic Games 无关。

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
│     ├─ TextureCache.*      # WIC 2D 图片 + H2D1 RGBA16F LUT + R8/RGBA8 3D 体积 + 动态 RGBA8 2D 纹理（ping-pong 上传/GPU mip 链）、描述符缓存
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
│  ├─ rdr2_clouds/           # RDR2 风格程序化体积云 + 双层天气模拟 + EGSR 2020 物理大气场景 DLL（src/App.cpp、src/WeatherSimulation.{h,cpp}）
│  ├─ rdr2_clouds_v2/        # RDR2 体积云 v2：时域重投影 + 半分辨率历史累积 + 线性 HDR 合成 + 调试视图场景 DLL
│  ├─ stanford_dragon/       # 斯坦福龙 PBR：BRDF 反射 + BTDF 折射/厚度衰减/色散场景 DLL
│  ├─ water_pool/            # 泳池水体 PBR：BRDF 反射 + BTDF 折射/焦散/吸收 + BSSRDF 体积散射场景 DLL
│  ├─ glass_cup/             # DSDF 玻璃杯：狄拉克δ反射/折射 + 多界面路径 + 色散/吸收场景 DLL
│  ├─ bvh_scene/             # BVH 实时光线追踪展厅：运行时 SAH BVH + 多物体/多光源 + 反射/折射/软阴影场景 DLL
│  ├─ whale_girl/            # 鲸鱼女孩 PBR 棋盘舞台 + 动画骨架场景 DLL
│  └─ standalone_demo/       # 独立 exe（内置 AppEntryPoints）
├─ cmake/
│  ├─ ProjectHelpers.cmake   # fw_add_scene_project / fw_stage_runtime
│  └─ ProjectRegistry.h.in   # 生成项目注册头文件
├─ shaders/
│  ├─ scene.vert / scene.frag    # 行星、环、轨道、光照、阴影、ACES；GGX PBR + 法线贴图 + 云密度/云海雾气融合；ABI v7 透射材质 BRDF+BTDF（折射/色散/Beer-Lambert 厚度衰减/棚拍环境与地面追踪）；MATERIAL_PBR_WATER_POOL 水体 PBR+BSSRDF；MATERIAL_PBR_GLASS_DSDF 玻璃杯 DSDF（解析 SDF 玻璃杯/水体 + 三拼胡桃木桌 + 白墙/白色护墙板/单扇白框窗/窗外庭院 + 黑白棋盘格立体瓷砖地面 + 平行阳光窗格光斑/杯影/焦散 + 多界面 δ-BRDF/δ-BTDF 栈式路径和）；MATERIAL_PBR_BVH_SCENE BVH 实时光线追踪展厅（GPU 遍历 128×128 数据纹理中的 SAH BVH + 面光/球灯 NEE 软阴影 + 金属反射/玻璃折射显式栈多分支）
│  ├─ sky.vert / sky.frag        # 星空/天空纹理 + 太阳辉光 + 可调 skyTint 色调
│  ├─ cloud.frag                 # WDAS 体积云：3D 纹理采样、Beer-Lambert、HG 相位、太阳步进、深蓝天空背景
│  ├─ rdr2_clouds.frag           # RDR2 风格程序化体积云 + 物理大气：动态模拟天气图 + 云型高度梯度 + 3D 噪声 + 球壳云层 + 棋盘地面 + 物理 LUT 空气透视 + 透射率/天空视图/多次散射 LUT（半分辨率输出距离键 alpha）
│  ├─ sky_view_lut.frag          # 动态物理 Sky-View LUT（192×108 RGBA16F，Rayleigh/Mie/臭氧散射 + 噪声遮挡/透射率）
│  ├─ atmosphere_common.glsl     # 共享大气参数/介质/相位函数/LUT 参数化（Hillaire 2020）
│  ├─ cloud_composite.frag       # 半分辨率云目标的全分辨率地面感知 Catmull-Rom 双三次上采样合成（带符号距离键 alpha）
│  ├─ rdr2_clouds_v2.frag        # RDR2 体积云 v2 原始半分辨率 pass：帧序号抖动 + 线性 HDR + 距离键输出
│  ├─ rdr2_clouds_v2_temporal.frag # v2 时域解析：重投影、历史拒绝、3×3 邻域钳制、累积混合、调试视图
│  ├─ rdr2_clouds_v2_composite.frag # v2 全分辨率合成：Catmull-Rom 上采样 + 曝光/ACES（调试模式旁路）
│  └─ text.vert / text.frag      # 文字 billboard
├─ assets/textures/          # 2K 行星纹理 + 草地纹理 + 程序化天空 + ATTRIBUTION.md
├─ assets/disney_cloud/      # WDAS 云密度三维纹理（.r8v）+ ATTRIBUTION.md
├─ assets/rdr2_clouds/       # 程序化云与大气资源：shape_noise.v4d (128³ RGBA)、detail_noise.v4d (64³ RGBA)、atmosphere_lut.h2d (512×64 RGBA16F)；weather.png / weather_preview.jpg 为静态参考基线（运行时不加载，天气图由 WeatherSimulation 动态生成）
├─ assets/whale_girl/        # 鲸鱼女孩蒙皮模型 fish2.model + PBR 贴图对 + 棋盘/天空/阴影程序化资源 + ATTRIBUTION.md
├─ assets/stanford_dragon/   # 斯坦福龙 dragon.model (DRG1) + 厚度贴图/表面贴图 + 棋盘/天空/阴影程序化资源 + ATTRIBUTION.md
├─ assets/water_pool/        # 泳池石材甲板贴图 + equirect 户外天空程序化资源 + ATTRIBUTION.md
├─ assets/glass_cup/         # 玻璃杯 DSDF 场景：环境反射 equirect 贴图 + 胡桃木纹贴图（程序化 CC0）+ ATTRIBUTION.md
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
│  ├─ import_stanford_dragon.py       # Khronos DragonAttenuation GLB → DRG1 模型 + 厚度贴图/舞台资源
│  ├─ generate_water_pool_assets.py   # 泳池石材甲板贴图 + equirect 户外天空 → PNG
│  ├─ generate_glass_cup_assets.py    # 玻璃杯场景 equirect 环境反射贴图 + 胡桃木纹贴图 → PNG
│  ├─ generate_rdr2_cloud_assets.py   # 128³ Perlin-Worley 形状 + 64³ Worley 细节 → v4d（并生成静态天气图参考 weather.png）
│  ├─ generate_atmosphere_luts.py     # EGSR 2020 Earth 大气透射率 / 多次散射 LUT → atmosphere_lut.h2d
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
    volumeAuxTextureId;   // 可选第二张 3D 体积（云启用时绑定到 scene-set binding 1，rdr2_clouds 的 Worley 细节噪声）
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
- 每个 `MeshDraw`：顶点/索引、`model`、纹理 id、材质 flags、base color、specular/emissive/roughness、metallic（ABI v4，PBR 金属度倍率）、阴影球（center + radius）。
- 顶点布局：`position + normal + color + uv`（44 bytes）。
- 每帧最多 64 个 mesh、32 个世界标签、12 行 HUD、16 个阴影球。
- 轨道用程序生成的扁平 ribbon 三角形（512 段），避免线段宽度限制。
- 体积云由全屏 sky pass 绘制：`cloud.enabled != 0` 且 `cloud.variant == 0` 时用 `cloud.frag`（绑定 `skyTextureId` 指向的 3D R8 密度纹理，带 mip 链）；`cloud.variant == 1` 时用 `rdr2_clouds.frag`（set 1 binding 0 = `skyTextureId` 指向的 RGBA 形状体积；scene-set binding 1 = `volumeAuxTextureId` 指向的 RGBA 细节体积；scene-set binding 2 = 引擎每帧渲染的动态 Sky-View LUT；scene-set binding 3 = `cloud.atmosphereLutTextureId` 指向的静态 RGBA16F 大气 LUT 图集；scene-set binding 4 = `weatherTextureId` 指向的动态 RGBA8 天气图，set 1 binding 1 不再使用）；`cloud.enabled = 0` 时使用普通 `sky.frag`。
- `volumetric_clouds` 不提交任何 mesh，只输出全屏体积云与 HUD 文字；深蓝天空背景与晚霞色带直接由 `cloud.frag` 生成。
- `rdr2_clouds` 同样不提交任何 mesh：App 每帧步进 CPU 双层天气模拟（10 Hz，ping-pong 更新两张动态 128×128 RGBA8 天气图）并通过 `weatherTextureId` 传入；先由 `sky_view_lut.frag` 将物理天空渲染到 192×108 RGBA16F Sky-View LUT，再由全屏 pass 解析绘制球壳体积云、物理天空/太阳、海平面棋盘星球地面与物理 LUT 空气透视（地面 = Sky-View 散射 + 透射率 × 局部地面；云层按首个云命中深度做透射率 LUT 衰减 + Sky-View 前缀散射）；默认按海拔自动选择分辨率（低于 6.3 km 全分辨率，高于 6.6 km `halfRes = 1` 半分辨率 + 双三次合成），`skyTextureId` = 128³ 形状体积，`volumeAuxTextureId` = 64³ 细节体积，`atmosphereLutTextureId` = `atmosphere_lut.h2d` 透射/多次散射图集。
- 动态 2D 天气纹理（ABI v5）：`EngineApi::createDynamicTexture2D(w, h, initialRgbaPixels)` 创建带 repeat 采样器与完整 GPU mip 链的 RGBA8 纹理（`TRANSFER_DST | TRANSFER_SRC | SAMPLED`）；`EngineApi::updateDynamicTexture2D(id, rgbaPixels)` 立即把整幅像素拷入 staging buffer，并在下一帧命令缓冲录制时上传 base mip + `vkCmdBlitImage` 逐级生成 mip 链（`TRANSFER_DST → TRANSFER_SRC → SHADER_READ_ONLY`），staging 延迟回收避免阻塞；`Renderer` 在 `recordPendingUploads()` 中先处理纹理更新，再执行 Sky-View LUT / 云 pass。
- 半分辨率云 pass：`cloud.variant == 1 && cloud.halfRes != 0` 且半分辨率目标/管线可用时，`Renderer` 在进入主 dynamic rendering 之前先渲染动态 Sky-View LUT（`sky.vert + sky_view_lut.frag`，`RGBA16F`、192×108，`COLOR_ATTACHMENT → SHADER_READ_ONLY`），再用 `sky.vert + rdr2_clouds.frag`（`RGBA16F`、单采样、无深度）渲染 640×400 云离屏目标；主渲染 pass 中改用 `sky.vert + cloud_composite.frag` 全屏合成。合成描述符集复用 `sceneSetLayout_`（binding 0 = 占位 UBO，binding 1 = 半分辨率纹理），离屏目标随 swapchain 重建而重建，Sky-View LUT 目标固定分辨率常驻。
- `whale_girl` 在同一帧提交：棋盘地面（1 个 `MATERIAL_PBR` quad，程序化棋盘贴图平铺）+ 3 个 `MATERIAL_PBR` 角色网格（身体 / 女仆装 / 鱼尾配件，CPU 蒙皮后的动态顶点）+ 1 个 `MATERIAL_UNLIT | MATERIAL_TRANSPARENT` 接触阴影 quad + 可选的 `MATERIAL_UNLIT | MATERIAL_OVERLAY` 骨架叠加网格；**不启用**体积云（`cloud.enabled = 0`），仅用 `sky.frag` 渐变天空 + 平行光太阳 + 半球环境光的常规 PBR 光照。

### 每帧流程
1. 等待 frame fence、acquire swapchain image。
2. 上传 App 顶点/索引到 per-frame host-visible buffer。
3. 更新 UBO：viewProj、逆矩阵、相机、太阳、曝光、阴影球、环参数、云参数、PBR 环境光与云雾参数；更新 scene-set binding 2（动态 Sky-View LUT）、binding 3（静态大气 LUT 图集）与 binding 4（App 传入的 `weatherTextureId` 动态天气图，0 回退白图），并把内部 1×1×1 空体积或 `volumeAuxTextureId` 写入 scene-set binding 1。
4. 生成文字纹理/屏幕四边形；GDI 结果按字符串缓存。
5. 录制作业：
   - 布局转换 → dynamic rendering（清屏 + 清 4× MSAA 深度）
   - （RDR2 云）先渲染 192×108 动态 Sky-View LUT 并转换为 `SHADER_READ_ONLY`；半分辨率时在 `RGBA16F` 离屏目标执行 `rdr2_clouds.frag` pass，再转换为 `SHADER_READ_ONLY`
   - 全屏 sky pass（`skyTextureId != 0` 时星空 + 太阳辉光）、全屏 WDAS cloud pass（`variant == 0`）或 RDR2 云 pass（`variant == 1`：半分辨率时为主 pass 内的 `cloud_composite.frag` 双边合成，否则为全分辨率 `rdr2_clouds.frag`）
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
- ABI v4：TextureCache 的 set 1 描述符集扩展为两个采样绑定（binding 0 基础贴图，binding 1 默认白图）。`EngineApi::attachAuxTexture` 把辅助贴图写入基础贴图的 binding 1，`MATERIAL_PBR` 用同一套管线布局同时采样 base（sRGB 反照率 + 粗糙度 alpha）与 aux（法线 + 金属度 alpha）；同时创建一个 1×1×1 空体积纹理，在未启用云时绑定到 scene-set binding 1，保证描述符类型匹配。
- scene-set 描述符布局扩展为 5 个绑定：binding 0 Scene UBO、binding 1 3D 体积、binding 2 动态 Sky-View LUT（192×108 RGBA16F，`Renderer` 内部资源，默认白图回退）、binding 3 静态大气 LUT 图集（`CloudSettings::atmosphereLutTextureId`，初值 0 回退白图）、binding 4 动态 2D 天气图（ABI v5 新增；`FrameOutput::weatherTextureId`，每帧由 `bindSceneLuts()` 更新，初值 0 回退白图）；合成描述符集复用该布局并把未用绑定初始化为白图。`sky_view_lut.frag` 仅使用 binding 0 与 binding 3。
- 动态 2D 纹理（ABI v5）：`TextureCache::createDynamicTexture2D` 创建 `RGBA8_UNORM` 2D 图像（mip 级数 = `floor(log2(max(w,h)))+1`、repeat 采样器、`TRANSFER_DST | TRANSFER_SRC | SAMPLED`）并立即把初始像素排入上传队列；`queueDynamicTextureUpdate` 拷贝像素到 host-visible staging buffer，`recordPendingUploads()` 在当前帧命令缓冲中完成 base mip 上传、`vkCmdBlitImage` mip 链生成与 `SHADER_READ_ONLY` 转换，staging buffer 按 frames-in-flight 延迟销毁。`rdr2_clouds` 用两张 128×128 纹理 ping-pong，避免读写冲突并让 `textureLod` 在远距离正确预过滤天气覆盖/云型。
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
| `MATERIAL_PBR_TRANSMISSIVE` / `MATERIAL_PBR_BTDF_ONLY` / `MATERIAL_PBR_BSSRDF` | 透射型 PBR / 仅透射项 / 次表面散射（`stanford_dragon`，使用 ABI v7 透射字段与厚度贴图） |
| `MATERIAL_PBR_WATER_POOL` / `MATERIAL_PBR_POOL_TILES` | 泳池水体 BRDF/BTDF/BSSRDF 水面与水下瓷砖（`water_pool`） |
| `MATERIAL_PBR_GLASS_DSDF` | 程序化 DSDF 玻璃杯室内场景（`glass_cup`）：相机前全屏 quad；`uTexture` = equirect 环境反射贴图，`uAuxTexture` = 胡桃木纹（木桌/护墙板/地板）；`baseColor.rgb/a` = 水体吸收色/水位，`specular` = 0 完整 / 1 仅 δ-BRDF / 2 仅 δ-BTDF，`transmission` = 水体散射，`ior` = 玻璃折射率，`attenuationDistance` = 水体吸收距离，`dispersion` = 色散强度 |
| `MATERIAL_PBR_BVH_SCENE` | BVH 实时光线追踪展厅（`bvh_scene`）：相机前全屏 quad；`uTexture` = App 运行时构建并上传的 128×128 RGBA8 BVH 数据纹理（节点/图元/材质/灯光压缩打包）；`specular` = 渲染模式（0 完整光追 BVH / 1 仅直接光+软阴影 / 2 暴力遍历对比），`baseColor.a` = 超采样数（1–4） |
| `MATERIAL_OVERLAY` | 屏幕叠加：关闭深度测试/写入、alpha 混合，最后绘制（骨架叠加） |

标签/HUD：

```cpp
out->labels[out->labelCount++] = {position, color, 22.0f, "地球 Earth"};
out->overlays[out->overlayCount++] = {"太阳系模拟", 0.025f, 0.03f, 26.0f, color};
```

体积云（v3 的 `CloudSettings`，WDAS 模型）：

```cpp
// ---- variant 0: WDAS 真实云密度（cloud.frag）--------------------------------
// wdas_cloud_eighth_density.r8v：V3D1 头 + 250×170×307 sqrt 编码 R8 密度
out->skyTextureId = cloudVolume;       // fw::TEXTURE_CLAMP | fw::TEXTURE_VOLUME
out->cloud.enabled = 1;
out->cloud.variant = 0;                // 默认值；WDAS 云 shader 使用固定模型包围盒
out->cloud.density = 1.0f;             // 消光系数倍率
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

`FW_APP_ABI_VERSION` 为 7（v4 新增：`MeshDraw::metallic`、`MATERIAL_PBR` / `MATERIAL_OVERLAY`、`FrameOutput` 的 PBR 环境光、云雾字段、`skyTint`、`volumeAuxTextureId`、`CloudSettings::variant`、`EngineApi::attachAuxTexture`、物理大气 `CloudSettings::atmosphereLutTextureId`；v5 新增：`FrameOutput::weatherTextureId`（scene-set binding 4 动态 2D 天气图）与 `EngineApi::createDynamicTexture2D` / `updateDynamicTexture2D` 动态纹理上传接口；v6 扩展 `CloudSettings` 时域字段；v7 新增 `MeshDraw` 透射字段 `transmission` / `ior` / `thicknessScale` / `attenuationDistance` / `dispersion` / `transmissionRoughness` 及 `MATERIAL_PBR_TRANSMISSIVE` / `MATERIAL_PBR_BTDF_ONLY` / `MATERIAL_PBR_BSSRDF` / `MATERIAL_PBR_WATER_POOL` / `MATERIAL_PBR_POOL_TILES` / `MATERIAL_PBR_GLASS_DSDF` / `MATERIAL_PBR_BVH_SCENE` 标志）；修改 `AppApi.h` / `engine/` 后所有场景 DLL 与 `StandaloneDemo` 需要一起重新编译。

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
.\build\debug\bin\VulkanFramework.exe --project rdr2_clouds --frames 24 --vsync off --screenshot rdr2.tga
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
│  ├─ glass_cup.dll
│  ├─ bvh_scene.dll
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

解压后双击 `start.cmd`（默认太阳系）或 `start-scene_template.cmd` / `start-terrain_forest.cmd` / `start-volumetric_clouds.cmd` / `start-whale_girl.cmd` / `start-glass_cup.cmd` / `start-bvh_scene.cmd` / `start-standalone.cmd`；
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
  - `VulkanFramework.exe --project rdr2_clouds`（RDR2 风格程序化体积云 + EGSR 2020 物理大气）
  - `VulkanFramework.exe --project whale_girl`（ABI v5）
  - `VulkanFramework.exe --project glass_cup`（DSDF 玻璃杯，ABI v7）
  - `VulkanFramework.exe --project bvh_scene`（BVH 实时光线追踪展厅，ABI v7）
  - `StandaloneDemo.exe`（内置场景，无 DLL）
- Shader 自动重编译、编译失败回退、修复恢复。
- 场景项目 DLL 自动构建/热切换；`scene_template` 与 `terrain_forest` 实测热重载成功（`App module reloaded (#1)`）。
- 窗口缩放（MSAA resources + swapchain 重建）。
- 4× MSAA；土星环阴影、行星近景、地球/月球、轨道标签实际截图验证。
- 地形森林 Debug/Release 运行通过：766 棵树、33.7 m 主峰、草地/天空纹理加载正常。
- 体积云 Debug/Release 运行通过：WDAS `wdas_cloud_eighth_density.r8v` 三维纹理加载为 250×170×307 R8 volume（含 mip 链）；4 个预设（晴日 / 柔光 / 逆光 / 夕照）、`V` 画质循环（低 160×10 / 中 320×20 / 高 448×28）、`[` `]` 曝光、`-` `=` 密度实测有效；默认中画质在 1280×800、GTX 1650、Debug、关闭 VSync 下约 95 FPS。
- 旋转抖动优化验证：Debug validation 下用 1200 次鼠标拖拽消息连续环绕 ~19 秒（HUD 相机高度/太阳数值逐帧变化、产生上千条动态文字纹理）：约 95 FPS，0 次 `Texture limit` / `Could not upload a text texture`，0 条 VUID / Validation Error；相机旋转过程中主光线采用固定步中采样（无逐像素 dither 闪烁），并用包围椭球跳过约 41% 的天空像素。
- 体积云 3D 纹理已通过 Khronos validation（Debug）无 VUID 错误；太阳自阴影步进在主光线 LOD 0 细节与 LOD 1.5 预过滤阴影之间取得平衡，无早期 eighth 分辨率的盐粒噪声。
- RDR2 风格程序化体积云 + 双层天气模拟（`rdr2_clouds`）Debug / Release 运行通过（validation 无 VUID 错误）：
  - 资产由 `tools/generate_rdr2_cloud_assets.py` / `generate_atmosphere_luts.py` 生成：`shape_noise.v4d` 128³ RGBA8（R = Perlin-Worley，GBA = 反相 Worley FBM）、`detail_noise.v4d` 64³ RGBA8（Worley 侵蚀）、`atmosphere_lut.h2d` 512×64 RGBA16F；`weather.png` 保留为静态程序化参考，运行时天气图由 CPU 模拟动态生成。
  - 运行时双层天气模拟：`WeatherSimulation` 在 128×128 周期网格（85 km）上以 10 Hz 演化低层/高层气压、风、湿度、云水、降水与风切变，气压梯度地转风 + 摩擦入流 + 辐合上升 + 凝结/蒸发/降水 + 低压反馈 + 高层水汽抬升；局部高斯水汽源形成独立云团，远离源区湿度松弛回背景，使晴空间隙长时保持（2000 步后模拟云覆盖约 16%–31%）。App 通过 ABI v5 动态 2D 纹理 API 以两张 128×128 RGBA8 纹理 ping-pong 更新（线性 repeat + GPU mip 链，scene-set binding 4）。
  - 4 种云型预设（`C` / `RC_CLOUD`）：局部积云 / 层云-层积云 / 浓积云 / 积雨云，各自云壳高度、密度/侵蚀倍率与高度梯度/倾斜形态；`T` 的暴雨预设自动切到积雨云；5 个海拔预设与 4 个时间/天气预设截图验证：地面可见局部积云群与大片晴空、解析棋盘地面与云影；云底/云中/云顶／高空呈现稀疏云岛、塔状云体与云海阴影；黄昏为金色低角度阳光 + 暖橙晚霞云层 + 物理空气透视，暴雨为局部积雨云墙。
  - 物理大气（*A Scalable and Production Ready Sky and Atmosphere Rendering Technique*，S. Hillaire, EGSR 2020）：
    - `shaders/atmosphere_common.glsl`（地球大气 Rayleigh / Mie / 臭氧介质、Cornette-Shanks/Rayleigh 相位、LUT 参数化与太阳透射率/多次散射查询）、`shaders/sky_view_lut.frag`（每帧 192×108 RGBA16F 动态 Sky-View LUT，非线性纬度映射 + 32 步物理积分）与 `tools/generate_atmosphere_luts.py`（离线生成 512×64 RGBA16F `atmosphere_lut.h2d`：256×64 透射率 LUT 与 32×32 多次散射 LUT Ψms）。
    - `rdr2_clouds.frag` 天空直接采样 Sky-View LUT，太阳圆盘按透射率 LUT 逐像素合成；云层在各采样点按海拔/位置查询太阳透射率（日落红化、高云仍受光）；半球环境光由物理天空采样 + 地面反弹驱动。
    - **物理 LUT 空气透视（最终版）**：棋盘地面由 `skyRadiance + skySample.a * localGround` 进行大气雾化；云层在合成阶段用 `viewTransmittanceToDistance`（透射率 LUT 比值；向下射线回退 8 步大气介质积分）衰减散射，并按 Sky-View 前缀比例与云遮蔽量加入前景大气散射，残余背景保持云透过率衰减。HUD 状态行标注「物理天空 LUT / 空气透视」。
    - 引擎配套：`TextureCache` 支持 `H2D1` RGBA16F LUT、`V3D1/V4D1` 3D 体积、`ABI v5` 动态 RGBA8 2D 纹理（创建 / staging 更新 / GPU mip 链 / 延迟回收）；`Renderer` 常驻 192×108 RGBA16F Sky-View LUT 目标，scene-set 描述符 5 绑定（binding 2 Sky-View LUT、binding 3 大气 LUT、binding 4 动态天气图）；`FrameOutput::weatherTextureId` 与 `EngineApi::createDynamicTexture2D/updateDynamicTexture2D` 纳入 ABI v5，全部场景 DLL 与 `StandaloneDemo` 已统一重编译。
  - 棋盘解析盒式滤波抗锯齿（`dFdx/dFdy(rd)` 邻像素射线足迹 + 1D 方波精确盒式积分）与自适应分辨率保留：低于 6.3 km 全分辨率，高于 6.6 km 半分辨率 RGBA16F + 4×4 Catmull-Rom 地面感知双三次合成（带 2×2 极值钳制与仅地面的 `exp(-24·|Δdepth|)` 深度拒绝，带迟滞）；`RC_HALF=0/1` 可强制，HUD 显示全/半分辨率。
  - IGN 抖动 + 距离自适应步进（入云回退 backtrack，晴空加速封顶 4×/900 m）、粗 LOD 自阴影（τ>12 早停，8/12/16 步）、带符号距离键半分辨率合成、`horizonColorFor` 旧雾化已替换为上述物理 LUT 空气透视。
  - 验证：Debug validation 下 5 个海拔预设、4 个时间/天气预设、4 个云型预设、`RC_HALF=1` 高空半分辨率与 `RC_HALF=0` 强制全分辨率路径均 0 VUID / Validation Error；动态天气更新与 mip 生成在 120 帧连续运行中无验证错误；Release 1280×800、GTX 1650、关闭 VSync、中画质（56×12）实测：地面 40 m 约 **82 FPS**、云底 1120 m 约 **142 FPS**、云中 3100 m 约 **156 FPS**、云顶 5500 m 约 **143 FPS**、高空 9200 m（半分辨率）约 **103 FPS**、暴雨积雨云约 **76 FPS**；强制高空全分辨率约 42 FPS。
  - `--screenshot` 回读已更新 `docs/rdr2_clouds.png`、`docs/showcase_rdr2_alt{0..4}_*.jpg`、`docs/showcase_rdr2_dusk.jpg`、`docs/showcase_rdr2_storm.jpg`、`docs/showcase_rdr2_cloud_types.jpg`（动态双层天气模拟 + 云型预设 + 物理 LUT 空气透视版本）。
- 鲸鱼女孩 PBR 棋盘舞台 Debug / Release 运行通过（validation 无 VUID 错误）：
  - `fish2.model` 加载 151,217 tris / 63 骨骼 / 228 帧动作；三组 PBR 贴图对（2048², sRGB base + linear aux）与棋盘贴图对经 `attachAuxTexture` 绑定；场景关闭体积云（`cloud.enabled = 0`，不再加载 `wdas_cloud_eighth_density.r8v`），背景改用程序化渐变天空。
  - 棋盘地面：240 m 棋盘 quad（0.35 m 格，PBR GGX 受光，mip 链无摩尔纹）正常；角色脚底落地（Rest/Idle 无下沉/漂浮）、椭圆接触阴影随太阳方向拉伸并随低太阳减弱；`skyTint` 使夕照预设呈现暖橙/紫灰天空（对 `solar_system` / `terrain_forest` 的默认 `1,1,1` 无影响，已回归截图确认）。
  - 动作（`FISH2_posetest_jog` 多时刻截图）、待机（默认：程序化摆尾/发丝/呼吸）、绑定姿势切换正常；CPU 蒙皮无撕裂、裙摆/鞋/发饰随骨骼正确变形；骨架叠加（63 骨骼 + 8 标签，默认隐藏）与 `K`/`Space` 开关正常。
  - PBR：GGX 漫反射/镜面高光、法线贴图、粗糙度/金属度通道、半球环境光（天空顶光 + 棋盘反弹光）与 4 个光照预设（晴日 / 柔光 / 逆光 / 夕照）截图验证；`docs/whale_girl.png` 与 `docs/showcase_{standing,closeup,skeleton,dusk,backlit}.jpg`。
  - Release 1280×800、关闭 VSync、GTX 1650：600 帧约 163 FPS（3.7 s）。
  - `--screenshot` 回读路径在 5 个场景项目上验证。
- DSDF 狄拉克δ分布玻璃杯（`glass_cup`）Debug / Release 运行通过（Khronos validation 无 VUID 错误）：
  - 资源由 `tools/generate_glass_cup_assets.py` 程序化生成（CC0）：`assets/glass_cup/studio_env.png`（1024×512 equirect 环境反射贴图，用于桌面/瓷砖柔和反射与太阳辉光）、`assets/glass_cup/table_wood.png`（512² RGBA 高对比胡桃木年轮/纤维纹理反照率 + 粗糙度）；`assets/glass_cup/ATTRIBUTION.md` 记录来源；白色灰泥墙/白色护墙板/腰线/踢脚线、黑白棋盘格立体瓷砖地面、后墙唯一一扇 2×3 格白框木窗、窗外程序化庭院与阳光窗格光斑均为 `scene.frag` 程序化解析生成。
  - 新增材质 `MATERIAL_PBR_GLASS_DSDF = 1u << 12`（ABI v7 未变）；`App.cpp` 相机前 1 m 全屏 quad 绑定环境贴图与 `attachAuxTexture` 木纹贴图，`scene.frag` 解析 SDF 圆角玻璃杯（外半径 0.043 m、高 0.125 m、壁厚 5 mm、20 mm 厚底）+ 水柱（半径 0.038 m、默认 58% 水位、IOR 1.333、解析涟漪）+ 三拼胡桃木板桌（0.76×0.54 m，三块木板/板缝/逐板色差 + 裙板 + 4 桌腿）+ 白色房间盒体（白色灰泥上墙 + 白色竖槽护墙板 + 白色腰线/踢脚线 + 黑白棋盘格立体瓷砖地面 + 后墙单扇 6 格白框窗与窗外程序化蓝天/积云/远山/树篱草坪）；玻璃/水体内 Beer-Lambert 光谱吸收与水体散射；精确 s/p Fresnel 的 δ-BRDF / δ-BTDF 栈式确定性多界面路径和（≤5 层、12 栈深、64 步保护），R/G/B 三通道色散；玻璃/水面反射与折射命中真实白墙、窗框与单窗；平行阳光通过 `gcSunPatch()` 在桌面/地面/墙面投下带窗棂阴影的窗形阳光光斑（随太阳方向实时移动），玻璃杯投下胶囊形阴影与动态青色焦散；黑白棋盘地面 0.36 m 方砖含 0.030 m 倒角斜边法线、0.013 m 凹缝勾缝、窗光方向补光、勾缝/墙角/桌腿 AO、黑白砖粗糙度差异（0.28 白大理石纹 / 0.11 抛光炭黑）与清漆环境反射；HUD 上方白墙用深棕文字、下方木桌/瓷砖用深色描边浅色文字；自适应 4× RGSS 仅对杯包围球内像素超采样。
  - Debug validation 覆盖默认、拉远室内视角、高角度俯视（棋盘地面）、模式 1/2、暖光午后/金色黄昏/冷调天光、空杯 5% / 满杯 90%、侧面/低角度特写、色散 0 / 0.045 等 13 组状态：0 条 VUID / Validation Error（仅环境自带 EOS loader JSON 噪声），全部既有场景 Debug 冒烟同步通过无回归。
  - Release、1280×800、GTX 1650、关闭 VSync、默认视角（自适应 4× RGSS + 3 通道色散 + 解析白墙/单窗/木桌/棋盘瓷砖/阳光光斑）：600 帧约 6.6 s ≈ **91 FPS**；`scene.frag` 运行时 glslc 编译约 0.9 s。
  - `--screenshot` 回读生成 `docs/glass_cup.png`、`docs/glass_cup_room.png`、`docs/glass_cup_floor.png`、`docs/glass_cup_brdf_only.png`、`docs/glass_cup_btdf_only.png`、`docs/glass_cup_golden.png`、`docs/glass_cup_cool.png`、`docs/glass_cup_closeup.png`、`docs/glass_cup_dispersion.png`（完整说明见 `docs/glass_cup.md`）。
- BVH 实时光线追踪展厅（`bvh_scene`）Debug / Release 运行通过（Khronos validation 无 VUID 错误）：
  - `App.cpp` 在 `fwAppInit` 运行时程序化生成场景与 SAH BVH：**152 个图元**（球体 / 轴对齐盒 / 带盖圆柱 / 三角形晶体）、**31 种材质**（棋盘抛光地砖、墙板/天花网格、铬/金/玫瑰金/铜/钢、3 种玻璃、9 种塑料/哑光、7 种自发光）、**6 个显式光源**（顶灯槽、冷蓝后窗、暖橙左窗 3 个矩形面光源 + 琥珀/青/品红 3 个悬挂球灯）；12 桶 SAH（3 轴）构建出 **143 个 BVH 节点（72 叶，最大深度 9）**，CPU 构建约 **0.1 ms**。
  - 节点/图元/材质/灯光紧凑打包进 128×128 RGBA8 动态数据纹理（64 KiB，`createDynamicTexture2D` 首次上传，切换光照预设时 `updateDynamicTexture2D` 重新上传）：节点 4 texels（16-bit 量化 AABB + 子索引/叶标志）、图元 5 texels（10 个 u16）、材质 6 texels（12 个 16-bit 归一化字段）、光源 7 texels（13 个 u16）；着色器 `texelFetch` + 浮点解码。
  - 新增 `MATERIAL_PBR_BVH_SCENE = 1u << 13`（ABI v7 未变）；`scene.frag` 显式栈 BVH 遍历（32 槽栈、slab 测试、球/盒/圆柱/三角形求交；阴影 any-hit 且玻璃不阻挡）；NEE 直接光照：矩形面光源主顶点固定 2×2 采样软阴影 + 中心代表方向 GGX 高光、球灯解析投影面积 `πr²/d²`；迭代多分支光路（深度 ≤2、10 槽）：金属/棋盘地砖反射 + 玻璃精确 s/p Fresnel 反射/折射与全反射；三组光照预设（暖光画廊 / 霓虹夜展 / 冷白日光，带悬挂球灯呼吸脉冲）；`M` 切换完整 BVH / 仅直接光 / 暴力遍历对比；`A` 切换 1x/2x/4x 旋转栅格超采样；半透明 HUD 面板（overlay 网格）+ 12 个描边文字 overlay。
  - Debug validation 覆盖默认、霓虹/日光预设、仅直接光、暴力遍历、AA 4x、反向环绕、暂停/曝光等 8 组状态：0 条 VUID / Validation Error（仅环境自带 EOS loader JSON 噪声）；全部既有场景（9 个）Debug 冒烟同步通过无回归。
  - Release、1280×800、GTX 1650、关闭 VSync、默认视角：AA 1x 240 帧约 10.9 s ≈ **22 FPS**；AA 4x（文档截图）约 5 FPS；暴力遍历模式明显更慢（仅作 BVH 加速对比）。
  - `--screenshot` 回读生成 `docs/bvh_scene.png`、`docs/bvh_scene_neon.png`、`docs/bvh_scene_daylight.png`、`docs/bvh_scene_direct.png`、`docs/bvh_scene_alt.png`、`docs/bvh_scene_top.png`（完整说明见 `docs/bvh_scene.md`）。
- Git Bash：`./build.sh`、`./dev.sh --project scene_template --frames 60`、`./run.sh --frames 60` 均通过。
- `dist/VulkanSolarSystem-win64.zip` 解压到独立临时目录后启动通过：
  - `start.cmd`（太阳系）
  - `start-scene_template.cmd`
  - `start-terrain_forest.cmd`
  - `start-volumetric_clouds.cmd`（WDAS Cloud，加载包内 `assets/disney_cloud/wdas_cloud_eighth_density.r8v`）
  - `start-rdr2_clouds.cmd`（RDR2 风格程序化体积云，加载包内 `assets/rdr2_clouds/`）
  - `start-whale_girl.cmd`（鲸鱼女孩 PBR 棋盘舞台，加载包内 `assets/whale_girl/`）
  - `start-glass_cup.cmd`（DSDF 狄拉克δ分布玻璃杯，加载包内 `assets/glass_cup/`）
  - `start-bvh_scene.cmd`（BVH 实时光线追踪展厅，场景与 BVH 运行时程序化生成）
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
- RDR2-style cloud model: implementation inspired by the SIGGRAPH 2019 talk *Creating the Atmospheric World of Red Dead Redemption 2: A Complete and Integrated Solution* (Fabian Bauer, Rockstar Games; cloud architecture building on Horizon Zero Dawn's volumetric cloud model). No game assets are used: the runtime 2D weather map is generated live by the project's original CPU two-layer simulation (`projects/rdr2_clouds/src/WeatherSimulation.{h,cpp}`), and `assets/rdr2_clouds/` (128³ Perlin-Worley shape noise, 64³ Worley detail noise, plus a static reference weather map) is procedurally generated by `tools/generate_rdr2_cloud_assets.py` — **CC0**. Not affiliated with or endorsed by Rockstar Games or Take-Two Interactive.
- Physical sky and atmosphere model: implementation of *A Scalable and Production Ready Sky and Atmosphere Rendering Technique* (Sébastien Hillaire, EGSR 2020 / Computer Graphics Forum 39(4)) using the paper's Earth atmospheric coefficients (Rayleigh/Mie/ozone), transmittance LUT, multiple-scattering LUT and dynamic Sky-View LUT. `assets/rdr2_clouds/atmosphere_lut.h2d` is generated by `tools/generate_atmosphere_luts.py` from those published parameters — **CC0**, no third-party data included. Not affiliated with or endorsed by Epic Games.
- Glass cup DSDF scene assets (`assets/glass_cup/studio_env.png`, `assets/glass_cup/table_wood.png`): procedurally generated by `tools/generate_glass_cup_assets.py` with NumPy and Pillow — **CC0**. The DSDF multi-interface ray tracer, analytic glass cup/water, three-plank walnut table, white plaster walls with white paneled wainscot/trim, black & white beveled checkerboard tile floor, single white-framed window, procedural garden view and ray-traced parallel sunlight patches / capsule shadow / caustics are original implementations in `shaders/scene.frag` and `projects/glass_cup/src/App.cpp`.
- BVH ray-traced gallery scene (`bvh_scene`): the geometry, materials, lights, SAH BVH builder, BVH data-texture packing, GPU traversal/ray tracer and HUD are original implementations in `projects/bvh_scene/src/App.cpp` and `shaders/scene.frag` — no third-party assets; dedicated to the public domain under **CC0**.
- Vulkan SDK, glslang/glslc.
- 本项目的窗口、数学、文本栅格化、渲染和热重载代码均为自包含实现，无 GLFW/GLM/stb/ImGui 依赖。
