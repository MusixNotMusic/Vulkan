# RDR2 风格程序化体积云 + 物理大气（`rdr2_clouds`）

`rdr2_clouds`：参照 SIGGRAPH 2019 演讲 *Creating the Atmospheric World of Red Dead Redemption 2: A Complete and Integrated Solution*（Fabian Bauer / Rockstar Games）的天气图 / 3D 噪声形态控制管线，以及 EGSR 2020 论文 *A Scalable and Production Ready Sky and Atmosphere Rendering Technique*（Sébastien Hillaire）的物理大气模型与 LUT 方案，在 `projects/rdr2_clouds/src/WeatherSimulation.{h,cpp}`、`shaders/rdr2_clouds.frag` + `shaders/sky_view_lut.frag` 中实现运行时双层天气模拟、程序化体积云与整片物理大气（不使用任何预烘焙云网格 / 游戏素材）。

## 启动与操作

```powershell
# 热重载开发
.\dev.cmd -Project rdr2_clouds

# 直接运行
.\build\debug\bin\VulkanFramework.exe --project rdr2_clouds

# 冒烟测试 / 截图
.\build\debug\bin\VulkanFramework.exe --project rdr2_clouds --frames 60 --vsync off --screenshot rdr2.tga
```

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

调试环境变量：`RC_ALT`、`RC_ALTM`、`RC_TIME`、`RC_CLOUD`、`RC_HALF`、`RC_COVER`、`RC_EROSION`、`RC_EXPO`、`RC_SUNEL`、`RC_SUNAZ`、`RC_POSX`、`RC_POSZ`、`RC_YAW`、`RC_PITCH`、`RC_FOV`、`RC_QUAL`、`RC_PSTEPS`、`RC_LSTEPS`。

## CPU 双层 2D 天气模拟（`WeatherSimulation`）

- **网格**：128×128 周期网格（85 km 平铺，约 664 m/texel，10 Hz 步进），低层 + 高层分别演化气压异常 `p0/p1`、湿度 `q0/q1`、云水 `c0/c1`、降水/湿度累积 `w0/w1`、风场 `u/v`。
- **水汽与云团**：局部高斯水汽源（默认视角前方及 85 km 周期域内共 8–10 个，部分为出生点正前方云团）提供水汽；远离水源处湿度缓慢松弛回背景值，使长时运行保持稀疏局部云团与大片晴空间隙（2000 步后模拟云覆盖稳定在约 16%–31%）。
- **风场与反馈**：风场 = 基础风 + 气压梯度地转风 + 向低压的摩擦入流（松弛响应）；半拉格朗日平流 + 扩散输运各层气压/湿度/云水；辐合（`-∇·u`）与低压异常抬升形成上升气流，降低饱和阈值 → 凝结成云水；凝结进一步降低低层气压（气压反馈正反馈）；蒸发、降水（湿度累积）与风切变（高层与低层风速差）。
- **高层云与砧状云**：强上升气流把低层水汽输送到高层，高层辐合/低压继续凝结形成高层云水并升高高层气压（砧状/塔状云）；高风切变区云塔随高度倾斜。
- **动态天气图**：输出 RGBA8 动态天气图：**R = 局部覆盖率（簇外为 0）、G = 云型（层云 → 积云 → 浓积云 → 积雨云）、B = 湿度/降水、A = 风切变/高层对流**。App 用两张 128×128 RGBA8 动态 2D 纹理（`EngineApi::createDynamicTexture2D/updateDynamicTexture2D`，线性 repeat 采样 + GPU 每帧更新时生成完整 mip 链）ping-pong 交换并绑定到 scene-set binding 4；HUD 实时显示模拟覆盖率。

## 云型预设（`C` 键 / `RC_CLOUD=0..3`）

在天气模拟之上切换 4 种局部云型；`T` 的暴雨预设也会自动选中积雨云：

| 预设 | 模拟机制 | 云壳高度 | 密度 / 侵蚀倍率 |
| --- | --- | --- | --- |
| 0 局部积云 | Cumulus | 1.2–5.2 km | 1.00 / 1.00 |
| 1 层云/层积云 | Stratus | 0.8–3.0 km | 0.86 / 0.55 |
| 2 浓积云 | Congestus（强高层风切变） | 1.1–6.8 km | 1.00 / 1.05 |
| 3 积雨云 | Cumulonimbus（强上升/砧状云） | 1.0–9.2 km | 1.05 / 1.00 |

## 3D 噪声、云型形态与球壳云层

- **垂直高度梯度与云型形态**：`heightGradient(h, cloudType)` 按天气图 G 通道在层云（低而薄，0–0.48）、积云（平坦凝结云底 + 0.30–1.02 渐收云顶）、浓积云（0.58–1.05）、积雨云（0.80–1.08 贯穿云壳）之间平滑混合；顶部淡出保持线性，让 3D 形状噪声与侵蚀细节决定云顶轮廓。风切变 A 控制云塔随高度 `h²` 的倾斜与砧状展开，湿度 B 增厚云芯；层云型自动降低高频侵蚀并保持低平薄片。
- **可无缝平铺 3D 噪声**（`tools/generate_rdr2_cloud_assets.py`，NumPy 生成）：
  - `shape_noise.v4d` 128³ RGBA（R = Perlin-Worley，G/B/A = 反相 Worley FBM，单元 4/8/16、8/16/32、16/32/64）；
  - `detail_noise.v4d` 64³ RGBA（反相 Worley FBM 细节侵蚀，按 4× 频率采样）。
  - 密度评估流程：动态天气图（世界空间采样，无额外全局漂移；按距离 mip）→ 形状采样（`remap(Perlin, WorleyFBM-1, 1)`）→ 低频形状通道对归一化高度做 ±4.5% 起伏（打破平坦云底）→ 云型高度包络 → 按局部 coverage 重映射裁切成独立云岛 → 空区提前返回 → 高频细节侵蚀 `remap(baseCloud, detailErode·erosion, 1)`（侵蚀强度随高度 13% → 25%，层云再乘 0.72）→ 湿度增厚与云壳边缘淡出；所有噪声层按距离自动选择 mip（`textureLod`），避免远处闪烁。
- **球壳云层**：云层为海平面半径 6360 km 星球上空的球壳，底/顶海拔随云型预设变化（1.2–5.2 km / 0.8–3.0 km / 1.1–6.8 km / 1.0–9.2 km）；解析求解光线与球壳顶部 / 底部空洞 / 地面交点的区间（至多两段）。
- **棋盘地面**：海平面地面为**解析盒式滤波棋盘**（24 m 格，浅灰 / 深灰蓝两色；用相邻像素光线求地面足迹，对 1D 方波做精确盒式积分再相乘，支持半分辨率/任意 FOV/窗口尺寸，格子边缘平滑抗锯齿且亚像素格自然过渡到平均色），受物理太阳透射率、云影投影与物理天空环境光照明；**地面与云层均应用物理 LUT 空气透视**（见下）。

## 物理大气模型（EGSR 2020）

- **介质参数**（论文 Table 1）：Rayleigh 散射 `(5.802, 13.558, 33.1)e-6 /m`、标高 8 km；Mie 散射 `3.996e-6 /m` + 吸收 `4.40e-6 /m`、标高 1.2 km、Cornette-Shanks 相位 `g = 0.8`；臭氧吸收 `(0.650, 1.881, 0.085)e-6 /m`、`max(0, 1 - |h - 25 km| / 15 km)` 帐篷分布；星球半径 6360 km、大气顶 6460 km。
- **静态 LUT 图集**（`assets/rdr2_clouds/atmosphere_lut.h2d`，512×64 RGBA16F，由 `tools/generate_atmosphere_luts.py` 生成，CC0）：
  - **透射率 LUT 256×64**（Bruneton 2017 参数化，64 步数值积分到大气顶/遮挡地面）；
  - **多次散射 LUT 32×32**（按论文 Eq. 5–10：64 个均匀球面方向、20+ 步积分求二阶各向同性散射 `L_2nd` 与能量传输因子 `f_ms`，几何级数 `F_ms = 1/(1-f_ms)`，存储 `Ψ_ms = L_2nd·F_ms`，含地面 0.3 漫反射反弹）。
- **动态 Sky-View LUT 192×108 RGBA16F**（`shaders/sky_view_lut.frag` 每帧渲染，按相机海拔与太阳方向实时更新）：经纬度参数化 + 非线性纬度映射压缩地平线细节，32 步积分沿视线求解 Rayleigh/Mie 单次散射（含太阳透射率 LUT）+ 多次散射 LUT；输出 RGB = 入射天空辐亮度（含 Mie 前向散射光晕，太阳圆盘不写入 LUT），A = 到达地面/大气顶的透射率。太阳圆盘在 `rdr2_clouds.frag` 中逐像素按透射率 LUT 合成，低太阳角自然变红变暗。
- **物理光照与 LUT 空气透视**：云层在每个云采样点按高度/位置查询太阳透射率 LUT（`sunTransmittanceAtRel`），日落时低层云变暖变暗、高层/远云仍受光；地面直接光同理由太阳透射率驱动。天空背景直接采样 Sky-View LUT；棋盘地面由 `skyRadiance + skySample.a * localGround` 合成（Sky-View 入射散射 + 透射率对局部地面着色做雾化）；云层在合成阶段用视线方向透射率 `viewTransmittanceToDistance`（向上射线使用透射率 LUT 比值 `T(cam→TOA)/T(point→TOA)`，向下被行星遮挡的射线回退为同一大气介质消光剖面的 8 步中点积分）衰减云散射，并用 Sky-View LUT 前缀散射 `skyRadiance · (1-T_view)/(1-T_total)` 按云遮蔽量补足前景大气，残余背景仍受云透过率衰减；云底/云顶环境光由 Sky-View LUT 半球采样（天顶 + 4 个 30° 仰角方位）与物理地面反弹驱动，云底保持通透冷蓝灰。

## 步进与光照积分

- **主步进**：IGN 抖动起点（0.5× 半幅偏移减少颗粒）+ 距离自适应步长——云内步长 `clamp(t·0.0026, 34, 200 m)` 随距离增长；晴空步长按 1.4× 几何倍增并**封顶 4×（单步 ≤ 900 m）**；**入云回退（backtrack）**：晴空大步首次命中云体时回退到上一个晴空采样点，以最小步长重新精细步进云层入口（每段一次），消除低仰角射线切过云缘造成的横向断口与切片；透射率均值 `< 0.01` 提前退出（浓云中更早触发，提升帧率）。
- **太阳自阴影**：复用主采样点的天气图查询，仅采预过滤形状体积（2× LOD 偏置、跳过细节侵蚀，纹理采样减半）；步长 30 m 起按 1.16 几何增长、每段内按黄金比低差异序列随机偏移采样位置；光学深度 τ > 12 时提前终止；低/中/高画质 8 / 12 / 16 步。
- **云光照**：Beer-Lambert 消光、双叶 Henyey-Greenstein 相位（0.62 前瓣 + -0.22 后瓣 + 0.07 各向同性 + 0.93 银边前向瓣）、4 阶多次散射透过率（0.56/0.26/0.13/0.05）、powder 暗边；太阳辐亮度 = `SUN_ILLUMINANCE (12.5) × 太阳透射率 LUT`（物理色温/日落红化），环境光由物理天空驱动并保留高度遮蔽下限（云底通透灰蓝）；最后 ACES tone mapping + 每预设曝光（晴日 0.68 / 正午 0.64 / 黄昏 0.95 / 暴雨 0.78，`[` `]` 可调）。

## 自适应分辨率（低空全分辨率 / 高空半分辨率）

- 默认按海拔自动切换——低于 6.3 km（地面/云底/云中/云顶）使用**全分辨率** `rdr2_clouds.frag`，棋盘地面与云层边缘最锐利；高于 6.6 km（高空云海，带迟滞防抖）切换 `CloudSettings::halfRes = 1`，先以半分辨率（640×400）渲染到 `RGBA16F` 离屏目标，alpha 写入**带符号距离键**——命中不透明棋盘地面写负值（`-clamp(dist/80 km)`），命中云层写正值（首个云命中距离 / 80 km），纯远空写 `+1.0`；
- 随后 `shaders/cloud_composite.frag` 在全分辨率主渲染 pass 中做 4×4 Catmull-Rom 双三次重建（带 2×2 邻域极值钳制防止过冲振铃）：**云 ↔ 天空是软透明介质，不做任何深度拒绝、保持纯双三次平滑**；**仅在“地面 ↔ 天空/云”硬边界**（以最近 texel 为参考，符号不同时 `exp(-24·|Δdepth|)` 拒绝跨地面边界的抽头）保留锐利地平线；`RC_HALF=0/1` 可强制全/半分辨率，离屏/合成管线不可用时自动回退全分辨率。

## 多海拔、时间与天气预设

- **第一人称自由飞行相机**：拖拽转视角、`WASD` 平移、`Shift` 加速、`Q`/`E` 连续升降、滚轮调视野 35°–85°、`O` 自动巡航。
- **海拔预设 `1`–`5`**（平滑切换）：**地面 40 m**（棋盘地面 + 头顶局部积云）/ **云底 1120 m** / **云中 3100 m** / **云顶 5500 m** / **高空 9200 m**（俯视稀疏云岛与云影）；HUD 实时显示海拔、当前云型云层范围、云量倍率、曝光、画质、视野与太阳/天气/模拟覆盖状态。
- **时间/天气预设 `T`**（曝光针对物理大气 + ACES 校准）：晴日（太阳仰角 32°、方位 -54°，云量 0.85）/ 正午（54°）/ 黄昏（5°、方位 -20°，金色低角度阳光与暖橙晚霞云层）/ 暴雨（17°，云量 1.50、密度 1.15，并自动选择积雨云）；方向键可连续调整太阳仰角/方位角（实时重渲染 Sky-View LUT 并让太阳/云色随物理透射率变化）；`[` `]` 曝光，`-`/`=` 全局云量倍率，`V` 画质：低 40×8 / 中 56×12 / 高 80×16。

## 性能

Release、1280×800、GTX 1650、关闭 VSync、中画质（56×12）实测：

| 视角 | FPS |
| --- | --- |
| 地面 40 m（全分辨率） | 约 82 FPS |
| 云底 1120 m | 约 142 FPS |
| 云中 3100 m | 约 156 FPS |
| 云顶 5500 m | 约 143 FPS |
| 高空 9200 m（半分辨率） | 约 103 FPS |
| 暴雨积雨云预设 | 约 76 FPS |
| 高空强制全分辨率（`RC_HALF=0`） | 约 42 FPS |

## 资源与许可

- 运行时云层形态与 2D 天气图由 `projects/rdr2_clouds/src/WeatherSimulation.{h,cpp}` 在 CPU 上实时演化（双层气压/风/水汽/云水反馈模拟，128×128 RGBA8 ping-pong 动态纹理 + GPU mip 链）。
- `assets/rdr2_clouds/{shape_noise.v4d, detail_noise.v4d}` 由 `tools/generate_rdr2_cloud_assets.py` 程序化生成（NumPy 周期 Perlin / Worley，CC0）；`assets/rdr2_clouds/weather.png` / `weather_preview.jpg` 保留为同一脚本生成的静态程序化参考/基线（运行时不再加载）。
- `assets/rdr2_clouds/atmosphere_lut.h2d` 由 `tools/generate_atmosphere_luts.py` 按 EGSR 2020 论文的 Earth 大气参数生成（透射率 / 多次散射 LUT，CC0），均不含任何游戏素材或第三方数据。
- 实现思路参考 SIGGRAPH 2019 演讲与 EGSR 2020 论文，与 Rockstar / Take-Two / Epic Games 无关。
- 另请参阅并行的 [`rdr2_clouds_v2`](../rdr2_clouds_v2/README.md)（半分辨率时域重投影 + 历史累积 + 高层卷云）。

## 截图

![rdr2 clouds](../../docs/rdr2_clouds.png)

| 地面 40 m | 云底 1120 m | 云中 3100 m |
| --- | --- | --- |
| ![ground](../../docs/showcase_rdr2_alt0_ground.jpg) | ![cloud base](../../docs/showcase_rdr2_alt1_cloudbase.jpg) | ![in cloud](../../docs/showcase_rdr2_alt2_incloud.jpg) |

| 云顶 5500 m | 高空 9200 m | 黄昏 / 暴雨 / 云型 |
| --- | --- | --- |
| ![cloud top](../../docs/showcase_rdr2_alt3_cloudtop.jpg) | ![high](../../docs/showcase_rdr2_alt4_high.jpg) | ![dusk](../../docs/showcase_rdr2_dusk.jpg) |

| 暴雨积雨云 | 4 种云型预设 |
| --- | --- |
| ![storm](../../docs/showcase_rdr2_storm.jpg) | ![cloud types](../../docs/showcase_rdr2_cloud_types.jpg) |

## 验证

- Debug / Release 运行通过（Khronos validation 无 VUID 错误）。
- 资产由 `tools/generate_rdr2_cloud_assets.py` / `generate_atmosphere_luts.py` 生成：`shape_noise.v4d` 128³ RGBA8（R = Perlin-Worley，GBA = 反相 Worley FBM）、`detail_noise.v4d` 64³ RGBA8（Worley 侵蚀）、`atmosphere_lut.h2d` 512×64 RGBA16F；`weather.png` 保留为静态程序化参考，运行时天气图由 CPU 模拟动态生成。
- 运行时双层天气模拟：`WeatherSimulation` 在 128×128 周期网格（85 km）上以 10 Hz 演化低层/高层气压、风、湿度、云水、降水与风切变，气压梯度地转风 + 摩擦入流 + 辐合上升 + 凝结/蒸发/降水 + 低压反馈 + 高层水汽抬升；局部高斯水汽源形成独立云团，远离源区湿度松弛回背景，使晴空间隙长时保持（2000 步后模拟云覆盖约 16%–31%）。App 通过 ABI v5 动态 2D 纹理 API 以两张 128×128 RGBA8 纹理 ping-pong 更新（线性 repeat + GPU mip 链，scene-set binding 4）。
- 4 种云型预设（`C` / `RC_CLOUD`）：局部积云 / 层云-层积云 / 浓积云 / 积雨云，各自云壳高度、密度/侵蚀倍率与高度梯度/倾斜形态；`T` 的暴雨预设自动切到积雨云；5 个海拔预设与 4 个时间/天气预设截图验证：地面可见局部积云群与大片晴空、解析棋盘地面与云影；云底/云中/云顶／高空呈现稀疏云岛、塔状云体与云海阴影；黄昏为金色低角度阳光 + 暖橙晚霞云层 + 物理空气透视，暴雨为局部积雨云墙。
- 物理大气：
  - `shaders/atmosphere_common.glsl`（地球大气 Rayleigh / Mie / 臭氧介质、Cornette-Shanks/Rayleigh 相位、LUT 参数化与太阳透射率/多次散射查询）、`shaders/sky_view_lut.frag`（每帧 192×108 RGBA16F 动态 Sky-View LUT，非线性纬度映射 + 32 步物理积分）与 `tools/generate_atmosphere_luts.py`（离线生成 512×64 RGBA16F `atmosphere_lut.h2d`：256×64 透射率 LUT 与 32×32 多次散射 LUT Ψms）。
  - `rdr2_clouds.frag` 天空直接采样 Sky-View LUT，太阳圆盘按透射率 LUT 逐像素合成；云层在各采样点按海拔/位置查询太阳透射率（日落红化、高云仍受光）；半球环境光由物理天空采样 + 地面反弹驱动。
  - **物理 LUT 空气透视**：棋盘地面由 `skyRadiance + skySample.a * localGround` 进行大气雾化；云层在合成阶段用 `viewTransmittanceToDistance`（透射率 LUT 比值；向下射线回退 8 步大气介质积分）衰减散射，并按 Sky-View 前缀比例与云遮蔽量加入前景大气散射，残余背景保持云透过率衰减。HUD 状态行标注「物理天空 LUT / 空气透视」。
  - 引擎配套：`TextureCache` 支持 `H2D1` RGBA16F LUT、`V3D1/V4D1` 3D 体积、`ABI v5` 动态 RGBA8 2D 纹理（创建 / staging 更新 / GPU mip 链 / 延迟回收）；`Renderer` 常驻 192×108 RGBA16F Sky-View LUT 目标，scene-set 描述符 5 绑定（binding 2 Sky-View LUT、binding 3 大气 LUT、binding 4 动态天气图）。
- 棋盘解析盒式滤波抗锯齿（`dFdx/dFdy(rd)` 邻像素射线足迹 + 1D 方波精确盒式积分）与自适应分辨率保留：低于 6.3 km 全分辨率，高于 6.6 km 半分辨率 RGBA16F + 4×4 Catmull-Rom 地面感知双三次合成（带 2×2 极值钳制与仅地面的 `exp(-24·|Δdepth|)` 深度拒绝，带迟滞）；`RC_HALF=0/1` 可强制，HUD 显示全/半分辨率。
- IGN 抖动 + 距离自适应步进（入云回退 backtrack，晴空加速封顶 4×/900 m）、粗 LOD 自阴影（τ>12 早停，8/12/16 步）、带符号距离键半分辨率合成、`horizonColorFor` 旧雾化已替换为上述物理 LUT 空气透视。
- Debug validation 下 5 个海拔预设、4 个时间/天气预设、4 个云型预设、`RC_HALF=1` 高空半分辨率与 `RC_HALF=0` 强制全分辨率路径均 0 VUID / Validation Error；动态天气更新与 mip 生成在 120 帧连续运行中无验证错误；Release 帧率见上方性能表。
- `--screenshot` 回读已更新 `docs/rdr2_clouds.png`、`docs/showcase_rdr2_alt{0..4}_*.jpg`、`docs/showcase_rdr2_dusk.jpg`、`docs/showcase_rdr2_storm.jpg`、`docs/showcase_rdr2_cloud_types.jpg`（动态双层天气模拟 + 云型预设 + 物理 LUT 空气透视版本）。

## 相关文件

- 场景源码：`projects/rdr2_clouds/src/App.cpp`、`projects/rdr2_clouds/src/WeatherSimulation.{h,cpp}`
- 着色器：`shaders/rdr2_clouds.frag`、`shaders/sky_view_lut.frag`、`shaders/atmosphere_common.glsl`、`shaders/cloud_composite.frag`
- 资源与脚本：`assets/rdr2_clouds/`、`tools/generate_rdr2_cloud_assets.py`、`tools/generate_atmosphere_luts.py`
- 框架与完整 App API 文档：[`docs/framework.md`](../../docs/framework.md)
