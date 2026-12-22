# 项目清单（场景项目一览）

本仓库是一个 **Win32 + Vulkan 1.3 多项目演示与混合热重载框架**：所有场景项目共享 `engine_core`、`shaders/` 与 `assets/`，编译为独立 DLL 由统一 runner（`VulkanFramework.exe --project <id>`）加载并热重载；另有独立 exe 示例 `StandaloneDemo.exe`。项目注册表位于 [`projects/projects.manifest`](../projects/projects.manifest)。

## 总览表

| 项目 ID | 显示名 | 类型 | 主题与亮点 | 文档 / 详情 | 截图 |
| --- | --- | --- | --- | --- | --- |
| `solar_system`（默认） | Solar System | DLL `solar_system.dll` | 太阳系：太阳 + 8 行星 + 月球、开普勒椭圆轨道、自转、土星环、解析软阴影/环平面阴影、行星标签与 HUD | 本页下方 · [说明](../README.md#太阳系) | `docs/screenshot.png`、`earth.png`、`saturn.png` |
| `scene_template` | Scene Template | DLL `scene_template.dll` | 最小场景模板：旋转地球方块，演示 AppApi 基本用法 | [说明](../README.md#新增一个场景项目) | `docs/scene_template.png` |
| `terrain_forest` | Terrain Forest | DLL `terrain_forest.dll` | 程序化地形森林：160 m 高度场（FBM + ridged + 径向衰减）、766 棵低模树、岩石、海水、程序化天空、草地 PBR | [README](../README.md#地形森林) | `docs/terrain_forest.png` |
| `volumetric_clouds` | Volumetric Clouds | DLL `volumetric_clouds.dll` | WDAS 真实云密度 3D 纹理（250×170×307 R8 + mip）：Beer-Lambert、双叶 HG 相位、太阳步进自阴影、多重散射近似；4 光照预设 + 3 档画质 | [README](../README.md#pbr-体积云wdas-cloud-真实云模型) | `docs/volumetric_clouds.png` |
| `rdr2_clouds` | Atmospheric Clouds (RDR2-Style) | DLL `rdr2_clouds.dll` | RDR2 风格程序化体积云 + CPU 双层 2D 天气模拟（128²、10 Hz）+ Hillaire EGSR 2020 物理大气（透射率/多次散射/Sky-View LUT、物理 LUT 空气透视）+ 自适应全/半分辨率 | [README](../README.md#rdr2-风格程序化体积云--双层天气模拟--物理大气siggraph-2019--egsr-2020rdr2_clouds) | `docs/rdr2_clouds.png`、`docs/showcase_rdr2_*.jpg` |
| `rdr2_clouds_v2` | Atmospheric Clouds v2 (RDR2-Style, Temporal) | DLL `rdr2_clouds_v2.dll` | RDR2 云 v2：半分辨率时域重投影 + 历史累积、线性 HDR 累积、地面感知 Catmull-Rom 合成、高层卷云、调试视图 | [docs/rdr2_clouds_v2.md](rdr2_clouds_v2.md) | — |
| `whale_girl` | Whale Girl PBR Stage | DLL `whale_girl.dll` | 鲸鱼女孩 PBR：151,217 三角形蒙皮模型、63 骨骼、228 帧动作、CPU 线性混合蒙皮、GGX PBR 贴图、240 m 棋盘地面 + 柔和接触阴影、骨架叠加 | [README](../README.md#鲸鱼女孩-pbr-渲染演示棋盘地面--动画骨架) | `docs/whale_girl.png`、`docs/showcase_{standing,closeup,skeleton,dusk,backlit}.jpg` |
| `stanford_dragon` | Stanford Dragon BRDF/BTDF PBR | DLL `stanford_dragon.dll` | 斯坦福龙 PBR：BRDF 反射 + BTDF 折射/厚度衰减/色散 + BSSRDF 次表面散射；4 材质预设 + 3 光照预设 + 棚拍环境 | [docs/stanford_dragon.md](stanford_dragon.md) | `docs/stanford_dragon.png`、`_brdf.png`、`_backlit.png`、`_bssrdf.png` |
| `water_pool` | Water Pool BRDF/BTDF/BSSRDF PBR | DLL `water_pool.dll` | 石材甲板泳池：BRDF 水面反射 + BTDF 折射/马赛克池底/焦散/Beer-Lambert 吸收 + BSSRDF 体积散射；可穿越水面的自由视角（水下/水上连续过渡） | [docs/water_pool.md](water_pool.md) | `docs/water_pool.png`、`_brdf.png`、`_combined.png`、`_golden.png`、`_underwater.png`、`_surface_above.png`、`_surface_under.png` |
| `glass_cup` | DSDF Glass Cup (Dirac Delta BRDF/BTDF) | DLL `glass_cup.dll` | DSDF 狄拉克δ分布玻璃杯：胡桃木三拼木板桌 + 盛水玻璃杯，δ-BRDF/δ-BTDF 精确 Fresnel 多界面路径和、全反射、玻璃/水吸收与体积散射、RGB 色散、解析 SDF 圆角杯壳/水柱、白色房间（白灰泥墙 + 白色护墙板/腰线/踢脚线 + 黑白棋盘格立体瓷砖地面（倒角/凹缝/抛光反射）+ 后墙唯一一扇 2×3 格白框窗与窗外程序化天空云朵山丘庭院）+ 窗外平行阳光（窗形光斑/窗棂阴影、胶囊杯影、动态青色焦散）、自适应 4× RGSS；约 91 FPS | [docs/glass_cup.md](glass_cup.md) | `docs/glass_cup.png`、`_room.png`、`_floor.png`、`_brdf_only.png`、`_btdf_only.png`、`_golden.png`、`_cool.png`、`_closeup.png`、`_dispersion.png` |
| `bvh_scene` | BVH Ray-Traced Gallery (Lights / Multi-Object) | DLL `bvh_scene.dll` | BVH 实时光线追踪展厅：App 运行时程序化生成 152 图元（球/盒/圆柱/三角晶体）+ 31 材质 + 6 光源（3 个矩形面光源 + 3 个悬挂脉冲球灯），12 桶 SAH BVH（143 节点/72 叶/深度 9，约 0.1 ms）打包为 128×128 RGBA8 动态数据纹理；GPU 显式栈 BVH 遍历 + NEE 软阴影（顶灯槽/冷蓝后窗/暖橙左窗/三色球灯）+ 金属/棋盘地面反射 + 玻璃 Fresnel 反射/折射/全反射（深度 ≤2）；三组光照预设、完整/仅直接光/暴力遍历对比、1x–4x 旋转栅格 AA；约 22 FPS | [docs/bvh_scene.md](bvh_scene.md) | `docs/bvh_scene.png`、`_neon.png`、`_daylight.png`、`_direct.png`、`_alt.png`、`_top.png` |
| —（独立 exe） | Standalone Demo | `StandaloneDemo.exe` | 独立可执行模板：场景代码直接链接 `engine_core`，不经过 DLL；演示自定义入口/独立 exe 形态 | [README](../README.md#新增一个独立-exe-项目) | `docs/standalone.png` |

> `StandaloneDemo.exe` 不在 `projects/projects.manifest` 中；直接运行即可。

## 通用启动方式

```powershell
# 查看已注册场景项目（id / 名称 / DLL）
.\build\release\bin\VulkanFramework.exe --list-projects

# 运行指定项目
.\build\release\bin\VulkanFramework.exe --project <id>

# 热重载开发（编译项目 DLL 并监听源码改动）
.\dev.cmd -Project <id>

# 通用全局热键：Esc 退出 | F5 强制重编译 shader | F6 强制重载当前项目 DLL
```

常用命令行参数：`--width` / `--height`、`--vsync on|off`、`--frames N`、`--screenshot <path.tga>`、`--shader-dir <path>`、`--assets <path>`、`--app <dll>`、`--no-validation`、`--help`。

## 各项目要点与操作

### `solar_system` — 太阳系
- 真实相对轨道周期/偏心率/倾角与开普勒方程；解析球体阴影（日食/月食级别半影）+ 土星环平面阴影；星空/太阳辉光由 `sky.frag` 绘制；ACES 色调映射与 4× MSAA。
- 操作：`1`–`8` 对焦行星、`0` 对焦太阳、`Tab` 循环、鼠标左键点击行星聚焦、拖拽环绕、滚轮缩放、`Space` 暂停、`←/→` 时间流速、`L` 标签、`O` 轨道、`H` HUD、`R` 重置。
- 截图：`docs/screenshot.png`、`docs/earth.png`、`docs/saturn.png`。

### `scene_template` — 场景模板
- 第二示例场景（旋转地球方块），演示 `fwAppInfo / fwAppInit / fwAppFrame / fwAppShutdown` 导出接口。
- 操作：鼠标拖拽旋转、滚轮缩放、`Space` 暂停。
- 截图：`docs/scene_template.png`。

### `terrain_forest` — 地形森林
- 程序化 160 m × 160 m 高度场（200 × 200 网格）、766 棵落叶/松树（合并单 mesh 单 draw call）、岩石、海岸沙地、径向顶点色海面、程序化 equirect 天空；树木数量由运行时过滤决定（默认种子 766 棵）。
- 操作：拖拽环绕、滚轮缩放（14–180 m）、`WASD` 平移、`Shift` 加速、`Space` 自动环绕、`R` 重置。
- 截图：`docs/terrain_forest.png`。

### `volumetric_clouds` — WDAS PBR 体积云
- 使用 Walt Disney Animation Studios Cloud Data Set（CC BY-SA 3.0）转换的 250×170×307 R8 密度 3D 纹理（CPU 生成 mip 链）；包围椭球跳过约 41% 天空像素；固定步中采样避免旋转噪点；Beer-Lambert + 双叶 Henyey-Greenstein + 20 步太阳阴影 + 4 阶多次散射近似。
- 操作：拖拽环绕、滚轮缩放（7–20 km）、`WASD` 平移、`Q/E` 升降、`Shift` 加速、方向键调整太阳、`[`/`]` 曝光、`-`/`=` 密度、`1`–`4` 光照预设（晴日/柔光/逆光/夕照）、`V` 画质（低 160×10 / 中 320×20 / 高 448×28）、`Space` 自动环绕、`R` 重置。
- 截图：`docs/volumetric_clouds.png`。

### `rdr2_clouds` — RDR2 风格程序化云 + 物理大气
- CPU 双层天气模拟（`projects/rdr2_clouds/src/WeatherSimulation.{h,cpp}`）：128×128 周期网格（85 km）、10 Hz，气压/风/湿度/云水/降水/风切变演化，输出动态 RGBA8 天气图（R 覆盖 / G 云型 / B 湿度 / A 风切变），双动态纹理 ping-pong + GPU mip 链。
- 4 种云型：局部积云 / 层云-层积云 / 浓积云 / 积雨云；128³ Perlin-Worley 形状噪声 + 64³ Worley 细节侵蚀噪声；球壳云层 + 解析盒式滤波抗锯齿棋盘星球地面。
- 物理大气（Hillaire EGSR 2020）：256×64 透射率 LUT + 32×32 多次散射 LUT（`assets/rdr2_clouds/atmosphere_lut.h2d`，H2D1 RGBA16F）+ 每帧 192×108 Sky-View LUT；太阳圆盘/云层光照按透射率红化；物理 LUT 空气透视；低空全分辨率 / 高空自动半分辨率 + 地面感知双三次合成。
- 操作：`1`–`5` 海拔预设（40 m / 1120 m / 3100 m / 5500 m / 9200 m）、`Q/E` 升降、`WASD`/`Shift` 飞行、拖拽转视角、滚轮调视野（35°–85°）、`C` 云型、`T` 时间/天气预设（晴日/正午/黄昏/暴雨）、方向键调整太阳、`[`/`]` 曝光、`-`/`=` 云量倍率、`V` 画质（低 40×8 / 中 56×12 / 高 80×16）、`O` 自动巡航、`R` 重置。
- 调试环境变量：`RC_ALT`、`RC_ALTM`、`RC_TIME`、`RC_CLOUD`、`RC_HALF`、`RC_COVER`、`RC_EXPO`、`RC_SUNEL`、`RC_SUNAZ`、`RC_POSX`、`RC_POSZ`、`RC_YAW`、`RC_PITCH`、`RC_FOV`、`RC_QUAL`。
- 截图：`docs/rdr2_clouds.png`、`docs/showcase_rdr2_alt{0..4}_*.jpg`、`showcase_rdr2_dusk.jpg`、`showcase_rdr2_storm.jpg`、`showcase_rdr2_cloud_types.jpg`。

### `rdr2_clouds_v2` — 时域重投影 + 半分辨率历史累积
- 与 v1 并行共存：半分辨率原始 pass 输出线性 HDR + 带符号距离键 alpha；时域 pass 使用 `prevViewProj` 重投影，地面/天空与深度跳变拒绝 + 3×3 邻域钳制 + 混合权重；合成 pass 全分辨率 4×4 地面感知 Catmull-Rom 双三次重建；新增 12–16 km 高层卷云；地平线步进不设 420 km 硬截断。
- 操作：与 v1 相同；`B` 开关时域累积、`M` 切换新样本权重（0.06/0.12/0.25/0.50）、`G` 循环调试视图（关闭 / 历史接受掩码 / 距离键）。
- 调试环境变量：`RC_TEMPORAL`、`RC_BLEND`、`RC_DEBUG`（以及 v1 的 `RC_*`）。
- 文档：[`docs/rdr2_clouds_v2.md`](rdr2_clouds_v2.md)。

### `whale_girl` — 鲸鱼女孩 PBR 舞台
- 来自 [azwosile/DeepSeek-whale-girl-3D](https://github.com/azwosile/DeepSeek-whale-girl-3D) 的 151,217 三角形 / 63 骨骼 / 228 帧动作模型（CC BY-NC-SA 4.0，仅非商用）；CPU 线性混合蒙皮；Cook-Torrance GGX PBR（反照率/法线/粗糙度/金属度贴图）；240 m 棋盘地面 + 柔和接触阴影 + 程序化渐变天空；关闭体积云。
- 操作：拖拽环绕、滚轮缩放（1.15–12 m）、`1` 播放 jog 动作 / `2` 待机 / `3` 绑定姿势、`K` 骨架叠加与 8 个骨骼标签、`Space` 暂停动画、`4`–`7` 晴日/柔光/逆光/夕照预设、方向键调整太阳、`[`/`]` 曝光、`O` 自动环绕、`R` 重置。
- 截图：`docs/whale_girl.png`、`docs/showcase_{standing,closeup,skeleton,dusk,backlit}.jpg`。

### `stanford_dragon` — 斯坦福龙 BRDF/BTDF/BSSRDF
- 来自 Khronos glTF Sample Assets 的 `DragonAttenuation`（76,809 顶点 / 91,216 三角形，离线转换为 `DRG1` 模型 `assets/stanford_dragon/dragon.model`）；ABI v7 透射材质字段与 `MATERIAL_PBR_TRANSMISSIVE` / `MATERIAL_PBR_BTDF_ONLY` / `MATERIAL_PBR_BSSRDF`；BTDF 含厚度贴图 Beer-Lambert 衰减与 R/G/B 色散。
- 操作：`1` 仅 BRDF（不透明瓷白龙）/ `2` 仅 BTDF / `3` BRDF+BTDF（默认琥珀玻璃）/ `S` BSSRDF；`4`–`7` 材质预设 琥珀玻璃 / 澄澈水晶 / 霜玉 / 寒冰；`T` 光照预设 柔光棚拍 / 逆光透射 / 冷调侧光；方向键调整太阳、`[`/`]` 曝光、拖拽环绕、滚轮缩放、`O` 自动环绕、`R` 重置。
- 调试环境变量：`DRG_MODE`（0..3）、`DRG_PRESET`、`DRG_LIGHT`、`DRG_YAW`、`DRG_PITCH`、`DRG_DIST`、`DRG_EXPO`。
- 文档与截图：[`docs/stanford_dragon.md`](stanford_dragon.md)；`docs/stanford_dragon.png`、`_brdf.png`、`_backlit.png`、`_bssrdf.png`。

### `water_pool` — 泳池水体 PBR
- 8×5 m 石材甲板泳池（池底 `y = -1.50 m`，水面 `y = -0.10 m`，甲板 `y = 0`）：`MATERIAL_PBR_WATER_POOL` 水面（BRDF 反射 + BTDF 折射/马赛克池底/焦散/Beer-Lambert 吸收 + BSSRDF 体积散射）与 `MATERIAL_PBR_POOL_TILES` 水下池壁/池底网格；水面进出过渡修复（自适应近裁剪面 + 5 mm 水线保护带）；`sky.frag` 解析方向导数消除 equirect 接缝。
- 操作：`1` 仅 BRDF / `2` 仅 BTDF / `3` BRDF+BTDF / `S` BRDF+BTDF+BSSRDF（默认完整）；`U` 切换可穿越水面的自由视角（`W/S` 沿视线、`A/D` 平移、`Q/E` 升降、`Shift` 加速）；`T` 光照预设 晴日午后 / 金色黄昏 / 湛蓝晴空；方向键调整太阳、`[`/`]` 曝光、`Space` 暂停波浪/焦散、拖拽环绕、滚轮缩放、`O` 自动环绕、`R` 重置。
- 调试环境变量：`WP_MODE`（0..3）、`WP_LIGHT`、`WP_YAW`、`WP_PITCH`、`WP_DIST`、`WP_EXPO`、`WP_TIME`、`WP_PAUSE`、`WP_FREECAM` / `WP_UNDERWATER`、`WP_UYAW`、`WP_UPITCH`、`WP_UPOSX`、`WP_UPOSY`、`WP_UPOSZ`。
- 文档与截图：[`docs/water_pool.md`](water_pool.md)；`docs/water_pool.png`、`_brdf.png`、`_combined.png`、`_golden.png`、`_underwater.png`、`_surface_above.png`、`_surface_under.png`。

### `glass_cup` — DSDF 狄拉克δ分布玻璃杯
- 胡桃木三拼木板桌（`0.76×0.54 m`，清晰木纹 + 深色板缝 + 裙板/桌腿）+ 盛水玻璃杯 + 白色房间：白色灰泥上墙、白色竖槽护墙板、白色腰线/踢脚线，**黑白棋盘格立体瓷砖地面**（0.36 m 方砖、0.030 m 解析倒角法线、0.013 m 凹缝勾缝、白砖大理石纹/黑砖抛光炭黑、窗光方向补光倒角明暗、清漆环境反射、桌腿/墙角 AO 与桌体投影），后墙唯一一扇白框木窗（加厚窗台 + 2 列 × 3 行玻璃格 + 白色窗棂）与窗外程序化蓝天/积云/远山/树篱/草坪；`assets/glass_cup/studio_env.png` 环境反射贴图与胡桃木纹 `table_wood.png` 均为 CC0 程序化资源。
- `MATERIAL_PBR_GLASS_DSDF = 1u << 12`：每个空气/玻璃/水界面都是精确 s/p Fresnel 加权的 δ-BRDF 镜面反射 + δ-BTDF Snell 折射，显式栈确定性求多界面路径和（≤5 层、全反射、Beer-Lambert 玻璃/水体吸收与可选体积散射、R/G/B 三通道色散）；解析 SDF 圆角杯壳 + 水柱；玻璃/水面反射折射命中真实白墙、单窗与窗外。
- 平行阳光：`lightPosition` 为定向太阳向量，默认太阳在窗外左上方（仰角 30° / 方位 -165°，金色黄昏 17°、冷调天光 36°）；`gcSunPatch()` 沿太阳方向追到房间边界并检查窗玻璃（扣除窗套/窗台/窗棂），在桌面/棋盘地砖/墙面生成随太阳方向实时移动的窗形阳光光斑与窗棂阴影；桌面光斑内玻璃杯投下胶囊形阴影与动态青色焦散环，光斑外保留白墙反弹环境光与清晰胡桃木纹理；自适应 4× RGSS。
- 操作：`1` 完整 DSDF / `2` 仅 δ-BRDF / `3` 仅 δ-BTDF；`T` 光照预设 暖光午后 / 金色黄昏 / 冷调天光；方向键调整太阳；`-`/`=` 水位、`I` 玻璃 IOR、`C` 色散、`[`/`]` 曝光；拖拽环绕、滚轮缩放（默认 `yaw 0.66, pitch 0.16, dist 0.82`）、`WASD` 平移、`Shift` 加速、`O` 自动环绕、`Space` 暂停水波/焦散、`R` 重置。
- 调试环境变量：`GC_MODE`（0..2）、`GC_LIGHT`、`GC_FILL`、`GC_IOR`、`GC_DISP`、`GC_SCATTER`、`GC_ATTEN`、`GC_YAW`、`GC_PITCH`、`GC_DIST`、`GC_EXPO`、`GC_PANX`、`GC_PANZ`、`GC_TIME`、`GC_PAUSE`。
- 文档与截图：[`docs/glass_cup.md`](glass_cup.md)；`docs/glass_cup.png`、`_room.png`、`_floor.png`、`_brdf_only.png`、`_btdf_only.png`、`_golden.png`、`_cool.png`、`_closeup.png`、`_dispersion.png`。

### `bvh_scene` — BVH 实时光线追踪展厅
- 场景：室内几何展厅（13×13×5.2 m）+ 中央大铬球、玻璃球/玻璃立方体（含发光内核）、八面体晶体与金尖塔、玫瑰金二十面体、堆叠立方体/彩色圆盘、约 30 个悬挂小球与地面陈设；棋盘抛光地砖（程序化黑白砖 + 石纹）、嵌板墙与网格天花、金属/玻璃/塑料/自发光材质；6 个显式光源：天花板灯槽、后墙冷蓝窗、左墙暖橙窗 3 个矩形面光源 + 琥珀/青/品红 3 个悬挂球灯（呼吸脉冲）。
- 运行时 SAH BVH：`App.cpp` 生成 152 图元 / 31 材质 / 6 光源并在 CPU 构建 12 桶 SAH BVH（143 节点 / 72 叶 / 最大深度 9，约 0.1 ms），按节点/图元/材质/灯光紧凑打包进 128×128 RGBA8 动态数据纹理（`createDynamicTexture2D` 首次上传；切换预设 `updateDynamicTexture2D` 更新）：节点 4 texels、图元 5 texels、材质 6 texels、光源 7 texels。
- GPU 光线追踪（`MATERIAL_PBR_BVH_SCENE = 1u << 13`）：显式栈 BVH 遍历（slab + 叶图元求交；阴影 any-hit 且玻璃不阻挡）；NEE 矩形面光源 2×2 固定采样软阴影 + 中心代表方向 GGX 高光，球灯解析投影面积；显式栈多分支反射/折射（深度 ≤2）：金属/光滑地面反射、玻璃精确 s/p Fresnel 反射 + 折射 + 全反射；`pattern` 黑白棋盘地砖/墙面嵌板/天花网格；1x/2x/4x 旋转栅格超采样；半透明 HUD 面板（overlay 网格）+ 描边文字。
- 操作：`1`/`2`/`3` 或 `T` 切换光照预设 暖光画廊 / 霓虹夜展 / 冷白日光；`M` 循环 完整光追(BVH) / 仅直接光 + 软阴影 / 暴力遍历(无 BVH)；`A` 循环 AA 1x/2x/4x；`Space` 暂停灯光呼吸；`O` 自动环绕；拖拽旋转、滚轮缩放（1.8–6.0 m）、`WASD`/`Shift` 平移、`[`/`]` 曝光、`R` 重置。
- 调试环境变量：`BVH_LIGHT`（0..2）、`BVH_RENDER`（0..2）、`BVH_AA`（1..4）、`BVH_YAW`、`BVH_PITCH`、`BVH_DIST`、`BVH_PANX`、`BVH_PANZ`、`BVH_EXPO`、`BVH_TIME`、`BVH_PAUSE`。
- 性能：Release 1280×800 GTX 1650 关闭 VSync AA 1x 约 22 FPS（240 帧约 10.9 s）；AA 4x 约 5 FPS（文档截图使用）。
- 文档与截图：[`docs/bvh_scene.md`](bvh_scene.md)；`docs/bvh_scene.png`、`_neon.png`、`_daylight.png`、`_direct.png`、`_alt.png`、`_top.png`。

### StandaloneDemo（独立 exe）
- 不经过 DLL，直接链接 `engine_core` 的内置场景示例，适合需要自定义渲染管线/入口的项目。
- 运行：`.\build\release\bin\StandaloneDemo.exe`。
- 截图：`docs/standalone.png`。
