# DSDF 狄拉克δ分布玻璃杯：木桌 · 白墙与单窗 · 平行阳光（Dirac Delta BRDF/BTDF）

新增 `glass_cup` 场景：一间白色墙壁的简洁小屋里，一张胡桃木桌上放着一只盛水的透明玻璃杯。整幅画面由 `shaders/scene.frag` 中的 **DSDF（Dirac-delta Scattering Distribution，狄拉克δ散射分布）** 多界面光线追踪器实时渲染，用来演示如何用最纯粹的光滑介质界面模型处理**复杂玻璃表面**（外壁/内壁/杯口/厚底 + 水柱界面 + 多界面路径），并结合光线追踪的室内场景：白色灰泥墙 + 白色护墙板/腰线/踢脚线、胡桃木三拼木板桌（清晰木制纹理）、**黑白棋盘格立体瓷砖地面**（倒角、凹缝勾缝、抛光反射）、后墙**唯一一扇**白框木窗（2×3 窗格），以及从窗外射入的**平行阳光**（带窗棂阴影的窗形光斑、玻璃杯投射的胶囊形阴影与水中焦散）。

## 什么是 DSDF

传统微表面 BRDF/BTDF 用粗糙度把镜面波瓣展宽；对光学级光滑玻璃，DSDF 把每个空气/玻璃/水界面的散射分布写成两个 **Dirac δ 分布**（零粗糙度、零模糊）：

```text
f_r(ωi → ωo) = F(θi)     · δ(ωo − reflect(ωi))            / |cos θo|     （δ-BRDF，理想镜面反射）
f_t(ωi → ωo) = (1−F(θi)) · δ(ωo − refract(ωi, η)) · η²     / |cos θo|     （δ-BTDF，理想 Snell 折射）
```

- **精确介质 Fresnel**：由 s/p 振幅系数 `rs` / `rp` 得到非偏振反射率 `F = (rs² + rp²)/2`，能量按 `F` 与 `(1−F)` 精确分配给反射/折射两个 δ 方向；`sin²θt ≥ 1` 时发生**全反射**（`F = 1`，无透射项）。
- **确定性路径和**：每条入射光线在界面处同时生成反射与折射两个 Dirac 子路径，用显式栈迭代求所有有效路径之和（最多 5 次界面事件、权重阈值裁剪），得到真实的多界面成像：二次反射、杯口/杯底多次内反射、水线、全反射亮暗带、厚底放大与倒像，并精确反射/折射周围的白墙、木纹、窗框与窗外庭院。
- **色散**：R/G/B 三通道按 `ior·(1−disp)`、`ior`、`ior·(1+disp)` 分别追踪完整路径，各自取对应通道合成，厚玻璃底和杯壁边缘出现彩色焦散条纹。
- **参与介质**：玻璃与水体内部按 Beer-Lambert 光谱吸收（`exp(−σ·L)`）；水体可按 `transmission` 权重叠加路径长度相关的体积散射。

## 启动与操作

```powershell
# 热重载开发
.\dev.cmd -Project glass_cup

# 直接运行
.\build\debug\bin\VulkanFramework.exe --project glass_cup

# 冒烟截图（Release）
.\build\release\bin\VulkanFramework.exe --project glass_cup --frames 24 --vsync off --width 1280 --height 800 --screenshot glass.tga

# Debug validation
.\build\debug\bin\VulkanFramework.exe --project glass_cup --frames 12 --vsync off --width 1280 --height 800
```

| 按键 | 功能 |
| --- | --- |
| `1` | 完整 DSDF：δ-BRDF 反射 + δ-BTDF 折射，多界面路径和（默认） |
| `2` | 仅 δ-BRDF：只保留镜面反射分支（可单独观察 Fresnel 反射/环境窗口镜像） |
| `3` | 仅 δ-BTDF：只保留折射分支（全反射路径因无 BTDF 波瓣而变暗，可用于理解 TIR 缺失） |
| `T` | 光照预设：暖光午后 / 金色黄昏 / 冷调天光 |
| 方向键 | 调整太阳仰角 / 方位角（平行阳光方向随之改变，窗形光斑实时移动） |
| `-` / `=` | 降低 / 提高水位（0.05–0.92） |
| `I` | 循环玻璃折射率 1.45 / 1.50（默认）/ 1.58 / 1.66 |
| `C` | 循环色散强度 0 / 0.014（默认）/ 0.028 / 0.045 |
| `[` `]` | 降低 / 提高曝光 |
| 鼠标拖拽 / 滚轮 | 环绕旋转 / 缩放（0.24–1.25 m，默认 `yaw 0.66, pitch 0.16, dist 0.82`） |
| `W` `A` `S` `D` / `Shift` | 屏幕相对水平平移观察点 / 加速（最大 ±0.38 m） |
| `O` / `Space` / `R` | 自动环绕 / 暂停水面波纹与焦散动画 / 重置全部状态 |

调试环境变量：`GC_MODE`（0 完整 / 1 仅 δ-BRDF / 2 仅 δ-BTDF）、`GC_LIGHT`（0..2）、`GC_FILL`、`GC_IOR`、`GC_DISP`、`GC_SCATTER`、`GC_ATTEN`、`GC_YAW`、`GC_PITCH`、`GC_DIST`、`GC_EXPO`、`GC_PANX`、`GC_PANZ`、`GC_TIME`、`GC_PAUSE`。

## 场景几何与资源

- **胡桃木桌**（解析包围盒 + 高对比木纹 PBR 贴图）：
  - 桌面 `y = 0.75 m`，半尺寸 `x = 0.38 m, z = 0.27 m`（`0.76 × 0.54 m`），厚 `0.045 m`；桌面由 **三块沿 X 方向的长胡桃木板**组成（接缝在 `z = ±0.09 m`），每块板独立纹理偏移/色调并带深色板缝；木纹 UV 沿板长方向铺展；
  - 裙板（apron，半尺寸 `0.33 × 0.22 m`）与 4 条方腿（位于 `(±0.33, ±0.22)`，截面 `0.052 m`）同样使用胡桃木贴图（竖向木纹），桌腿落在棋盘地砖上；
  - 桌面/桌腿：GGX 漫反射 + 直接太阳光（由窗格光斑 `gcSunPatch()` 遮挡）+ 直接太阳高光 + 随粗糙度选择 mip 的环境反射；桌面杯底接触 AO、玻璃杯平行光胶囊阴影与随时间/水位变化的青色焦散环。
- **玻璃杯**（解析 SDF 壳，中心在原点上方桌面）：
  - 外半径 `0.043 m`，高 `0.125 m`，杯口与杯底外缘圆角 `0.0035 m`（圆角圆柱 SDF）；
  - 内腔半径 `0.038 m`（壁厚 5 mm），腔底 `y = 0.020 m`（20 mm 厚玻璃底），顶部开口；
  - 玻璃壳 = `max(SDF_outer, −SDF_cavity)`，折射率由 `ior` 字段给定（默认 1.50）。
- **水体**（解析 SDF 圆柱）：位于内腔半径 `0.038 m` 内，从 `y = 0.020 m`（世界 `0.770 m`）到水面 `waterY = 0.020 + fill·(0.125−0.020−0.004)`（相对桌面），默认填充比 `fill = 0.58`，水 IOR `1.333`；水面法线叠加 4 个正弦涟漪（由场景时间驱动），并影响反射/折射/焦散。
- **白色房间**（解析盒体，完全包围相机与光线反弹路径，所有反射/折射都会命中房间几何）：
  - 房间范围 `x ∈ [-2.35, 2.45]`、`z ∈ [-2.10, 2.70]`（`z = -2.10` 为默认相机正对的后墙，`x = -2.35` 为左侧墙），地板 `y = 0`，天花 `y = 2.65`；
  - **白色墙壁**：白色灰泥上墙（`y ≥ 0.84 m`，带细微抹灰噪声、墙角/天花/地面 AO 与窗光外溢）、白色木质护墙板（`0.12–0.78 m`，白色漆面板 + 每 0.34 m 竖槽与倒角高光）、白色腰线（`0.78–0.84 m`）与白色踢脚线（`0–0.12 m`）；三面墙均为纯白墙面，只有后墙开窗；
  - **唯一的窗户（后墙 `z = -2.10`）**：白漆窗套宽 `0.075 m`、底部加厚窗台 `0.110 m`、2 列 × 3 行玻璃格（水平/垂直白色窗棂半宽 `0.020 m`，边缘 2.5 mm 平滑过渡）；外框范围 `x ∈ [-1.30, 0.40]`、`y ∈ [0.86, 2.42]`（中心 `(-0.45, 1.64)`，半宽 `0.85 / 0.78 m`）；窗套在墙面投下柔和接触阴影，窗下带窗台阴影；右墙/前墙/左墙均为无窗白墙；
  - **窗外景色**（`gcOutdoorRadiance()` 程序化解析）：随视线方向变化的蓝天渐变、三层噪声积云、远景蓝绿山丘剪影、近景树篱/树冠（叶片噪声 + 起伏轮廓）与草坪；叠加与太阳方向一致的日光辉光；隔着窗玻璃直接可见，也出现在玻璃杯/水体的反射与折射中；
  - **黑白棋盘格立体瓷砖地面**（`y = 0`，`0.36 m` 方砖交替黑白）：
    - 白砖：暖白大理石底 + 噪声灰色石纹；粗糙度 `0.28`；黑砖：抛光炭黑 + 轻微色差；粗糙度 `0.11`；逐砖亮度微扰；
    - 3D 立体感：每块砖边缘 `0.030 m` 解析倒角（根据到砖边距离实时扰动法线，形成斜边高光/阴影过渡）、`0.013 m` 深灰凹缝勾缝（粗糙度 0.85）、勾缝与砖边 AO、来自后墙窗方向的定向窗光补光对倒角法线做明暗塑形、清漆环境反射（黑砖更强、反射法线使用倒角法线）、桌腿/桌体接触 AO 与桌体投影、墙角 AO；地砖同时接收 `gcSunPatch()` 窗形阳光光斑与窗棂阴影；
  - **平行阳光与窗格光斑（光追）**：
    - `lightPosition.xyz` 传入定向太阳方向；默认「暖光午后」太阳仰角 `0.52 rad ≈ 30°`、方位 `-2.885 rad ≈ -165°`，位于后墙窗外左上方，平行光穿过唯一的窗户射入室内（`金色黄昏` 仰角 `0.30 rad ≈ 17°` 低角度暖阳；`冷调天光` 仰角 `0.62 rad ≈ 36°` 冷白日光）；
    - `gcSunPatch(p, sunDir)` 从任意表面点沿太阳方向与房间盒体求交，若离开点落在窗玻璃区域（扣除窗套、加厚窗台与 2×3 窗棂遮罩）则返回 0–1 遮罩——桌面、地砖、墙面与窗框的直接太阳光都由此驱动，形成随太阳方向实时移动的窗形阳光光斑与窗棂阴影；
    - 桌面上的阳光光斑里，玻璃杯/水柱沿太阳方向在桌面扫出**胶囊形平行光阴影**（`sunShadow`，从杯底圆盘到杯口沿光线投影的线段距离场），阴影远端叠加水/玻璃聚焦形成的动态青色焦散环（`causticAdd`，随水位与涟漪时间变化）；阴影外只有环境/白墙反弹光，明暗对比清晰，光斑内仍完整保留胡桃木纹理。
- **程序化 CC0 资源**（`tools/generate_glass_cup_assets.py`，见 `assets/glass_cup/ATTRIBUTION.md`）：
  - `studio_env.png`：1024×512 equirect 环境贴图（sRGB），用于清漆桌面/棋盘瓷砖等表面的环境反射高光与太阳辉光（白墙、窗户与窗外景色由 `scene.frag` 解析生成）；
  - `table_wood.png`：512² RGBA 直纹胡桃木（RGB sRGB 反照率 + A 线性粗糙度 ≈ 0.21，深/浅色高对比年轮 + 细密纤维纹理 + 深色导管孔斑），用于桌面三拼木板与桌腿/裙板；棋盘地砖与白墙在着色器中程序化生成。

## 着色器实现（`shaders/scene.frag`）

新增材质标志 `MATERIAL_PBR_GLASS_DSDF = 1u << 12`（`engine/include/framework/AppApi.h`，复用 ABI v7 字段，结构体布局未变）。`projects/glass_cup/src/App.cpp` 每帧在相机前 1 m 处提交一个覆盖视锥四角的相机朝向全屏 quad（`eye + forward·d ± right·halfW ± up·halfH`），片元由 `normalize(vWorldPosition − cameraPosition)` 还原每像素相机射线；整幅画面在 `shadePbr` 前的 `MATERIAL_PBR_GLASS_DSDF` 分支内由 `gcShadeGlassCupScene()` 程序化光线追踪完成，不需要修改 Renderer 管线。

| `MeshDraw` 字段 | `MATERIAL_PBR_GLASS_DSDF` 语义 |
| --- | --- |
| `textureId`（set 1 binding 0，`uTexture`） | equirect 环境反射贴图（sRGB，repeat，`textureLod` 采样） |
| `attachAuxTexture(envTex, woodTex)`（binding 1，`uAuxTexture`） | 胡桃木反照率（sRGB）+ A 通道粗糙度（桌面/桌腿/地板） |
| `baseColor.rgb` | 水体吸收色（Beer-Lambert 透射色，默认 `(0.38, 0.72, 0.84)`） |
| `baseColor.a` | 水位填充比 `0..1`（默认 `0.58`） |
| `specular` | DSDF 模式：`0` 完整 / `1` 仅 δ-BRDF / `2` 仅 δ-BTDF |
| `transmission` | 水体体积散射权重（默认 `0.16`） |
| `ior` | 玻璃折射率（默认 `1.50`，水体固定 `1.333`） |
| `thicknessScale` | 玻璃吸收密度倍率 |
| `attenuationDistance` | 水体可见吸收距离（默认 `0.15 m`） |
| `dispersion` | RGB 色散强度（默认 `0.014`） |
| `lightPosition.xyz` | 定向太阳方向向量（`sunDir × 10000`） |
| `skyParams.x`（`output.time`） | 水波/焦散动画时间 |

核心步骤：

1. **SDF 与法线**：`gcSdOuter`（圆角圆柱）、`gcSdCavity`（内腔）、`gcSdGlass = max(outer, −cavity)`、`gcSdWater`（水柱）；介质判定 `gcMediumAt()` 按 SDF 符号返回 `AIR / GLASS / WATER`；四采样四面体差分 `gcNormalGlass` / `gcNormalWater` 求界面法线；水面顶部法线叠加解析波纹。
2. **介质内球面步进**：
   - AIR：`gcTraceAirToCup` 对 `min(SDF_glass, SDF_water)` 做球面步进（72 步，步长系数 0.85），既可进入杯口开放内腔，也可从外部命中杯壁/水柱；`gcRayHitsCupBounding()`（包围球半径 0.086 m，球心 `(0, 0.75+0.0625, 0)`）提前剔除不与杯相交的射线；
   - GLASS / WATER：对当前介质 SDF 从内部球面步进到出射界面（34 步）；沿向外的 SDF 梯度法线探针 `p + Ng·0.00032` 判定下一介质（对掠射角也稳定）；
   - 杯底与桌面零间隙接触特判：杯外底 `Ng.y < −0.5` 且 `p.y ≤ tableY + 0.0025` 时，折射光线直接着色桌面木纹，避免生成进入桌体内部的光线。
3. **界面分叉（显式栈路径和）**：把法线翻向入射介质 `N`，计算 `cosI`、`η = n_cur / n_next`、`sin²θt`；`sin²θt ≥ 1` 为全反射；否则用精确 s/p Fresnel 权重 `F` 与 `1−F`。反射/折射子路径分别沿 `reflect(d, N)` / `refract(d, N, η)` 加上 `±N·0.00035` 偏移压入栈（`stO/stD/stW/stM/stL`，`GC_MAX_STACK = 12`，层数上限 5，权重阈值完整模式 0.012 / 单分支 0.004），栈空结束（guard 64 步）。无递归，单个 `gcTraceChannel()` 完成一条光谱通道的全部路径求和。
4. **吸收与散射**：玻璃内 `σ_glass = (9.0, 2.6, 4.6)·thicknessScale`，水体 `σ_water = −ln(baseColor.rgb)/max(attenuationDistance, 0.04)`；每段介质行程 `L` 乘 `exp(−σL)`；水体段按 `(1 − exp(−σ_avg L))·transmission` 叠加环境+太阳的柔和体积散射。
5. **色散**：`dispersion > 1e-4` 时用动态循环按 R/G/B 三个 IOR 各调用一次 `gcTraceChannel()` 并取对应通道（`result[c] = col[c]`）；动态循环让编译器只保留一份追踪器代码，显著降低 shader 编译时间与寄存器压力。
6. **房间与外部场景求交**：`gcTraceExternal()` 同时求交房间盒体（`gcRoomExit()`，返回最近墙面/地板/天花及法线）与木桌桌面/裙板/桌腿盒体，取最近命中：
   - 墙壁 `kind 4`：`gcWallFromNormal()` 判定四面墙 → 白色灰泥上墙 / 白色竖槽护墙板 / 白色腰线 / 白色踢脚线分层材质 + 墙角/天花/地面 AO 与窗套接触阴影；`gcWindowSpec()` / `gcWindowMasks()` 仅在后墙（wall 0）生成白框窗的窗套、加厚窗台、2 列 × 3 行玻璃与水平/垂直窗棂遮罩（平滑混合）；玻璃区域采样 `gcOutdoorRadiance(d, sunDir)` 解析蓝天/积云/远山/树篱/草坪；其余三面墙为纯白墙面；
   - 棋盘瓷砖地面 `kind 3`：0.36 m 黑白方砖（白砖大理石纹 + 黑砖抛光炭黑，粗糙度 0.28 / 0.11）、`0.030 m` 倒角解析法线（`fn` 斜边法线）、`0.013 m` 深灰勾缝、勾缝/砖边/墙角/桌腿 AO、窗光方向补光倒角明暗、黑砖高光清漆环境反射、桌体投影与窗格阳光光斑（`sunSpot`）；
   - 天花 `kind 5`：白色抹灰 + 边缘 AO；
   - 桌面/桌腿 `kind 1/2`：三拼胡桃木板 `gcWoodAlbedo()`（`z=±0.09 m` 深色板缝 + 逐板色调/纹理偏移）、GGX、清漆环境反射（粗糙度 mip）、杯底接触 AO；窗格阳光光斑 `gcSunPatch`、玻璃杯胶囊阴影 `sunShadow` 与动态青色焦散环 `causticAdd`；光斑外仅保留较弱环境/白墙反弹光，木纹在光斑内外均清晰可见。
7. **平行阳光窗格光斑**：`gcSunPatch(p, sunDir)` 从表面沿太阳方向与房间盒体求交，若离开点落在窗玻璃区域（`gcWindowMasks`，0.025 m 柔化边缘）则返回 0–1 遮罩，用于木桌、地板、墙面与窗套的直接太阳贡献；因此随着太阳方向（方向键或光照预设）变化，窗形光斑与窗棂阴影会在桌面/地板/墙面上实时移动并保持与窗户几何一致。
8. **环境采样**：`gcEnvRadianceLod()` 用 `u = atan(dir.z, dir.x)/(2π)+0.5`、`v = acos(dir.y)/π` 采样 `studio_env.png`，并叠加解析太阳辉光；桌面/棋盘地砖按粗糙度选择 mip 做柔和反射；玻璃/水体反射与折射直接命中房间几何（白墙、窗框、窗外庭院、木桌与棋盘地砖）。
9. **自适应 4× RGSS 抗锯齿**：`gcShadeGlassCupScene()` 检查像素中心射线是否命中放大到 0.095 m 的杯包围球；命中则用 `dFdx/dFdy(rayDir)` 构造 4 个旋转栅格子像素射线并平均，否则只追踪 1 条中心射线。杯口、水线、杯底色散边、投影与焦散边缘平滑，同时避免全屏 4× 开销。
10. **HUD 主题**：白色墙面上方使用深棕色 HUD 文字，胡桃木桌/棋盘地砖上方使用带深色描边的浅色文字，保证白墙与木桌/瓷砖两种背景都可读。

## 性能

Release、1280×800、GTX 1650、关闭 VSync、默认视角（自适应 4× RGSS + 3 通道色散 + 解析白墙/单窗/木桌/棋盘瓷砖/光斑阴影）：600 帧约 6.6 s，约 **91 FPS**；`GC_DISP=0` 单通道追踪更快。`scene.frag` 运行时 glslc 编译约 0.9 s（动态循环避免 4×/3× 展开追踪器）。

## 截图

| 默认视角（完整 DSDF） | 拉远室内视角 | 高角度俯视棋盘地面 |
| --- | --- | --- |
| ![glass cup](../../docs/glass_cup.png) | ![glass cup room](../../docs/glass_cup_room.png) | ![glass cup floor](../../docs/glass_cup_floor.png) |

| 近距离特写 | 色散对比：`dispersion=0`（左） vs `0.045`（右） | 金色黄昏预设 |
| --- | --- | --- |
| ![glass cup closeup](../../docs/glass_cup_closeup.png) | ![glass cup dispersion](../../docs/glass_cup_dispersion.png) | ![glass cup golden](../../docs/glass_cup_golden.png) |

| 冷调天光预设 | 仅 δ-BRDF 反射 | 仅 δ-BTDF 折射 |
| --- | --- | --- |
| ![glass cup cool](../../docs/glass_cup_cool.png) | ![glass cup brdf only](../../docs/glass_cup_brdf_only.png) | ![glass cup btdf only](../../docs/glass_cup_btdf_only.png) |

- `docs/glass_cup.png`：默认视角，完整 DSDF（暖光午后、胡桃木三拼木板桌、白墙与单扇白框窗、棋盘地面、窗外平行阳光在桌面投下的窗格光斑/杯影/焦散）
- `docs/glass_cup_room.png`：拉远室内视角（白墙 + 白色护墙板 + 单扇 2×3 格木框窗与窗外蓝天/云朵/山丘、黑白棋盘格立体瓷砖地面、胡桃木桌面与窗形阳光光斑、杯影/焦散）
- `docs/glass_cup_floor.png`：高角度俯视特写——黑白棋盘瓷砖的倒角斜边/凹缝勾缝/清漆高光反射，以及木桌上的窗格光斑、杯影与焦散
- `docs/glass_cup_closeup.png`：近距离低视角特写（水线、厚底、色散、木桌纹理、光斑/阴影与玻璃反射的白墙/窗户）
- `docs/glass_cup_brdf_only.png`：仅 δ-BRDF 反射分支（按键 `2`）
- `docs/glass_cup_btdf_only.png`：仅 δ-BTDF 折射分支（按键 `3`，全反射路径无透射波瓣）
- `docs/glass_cup_golden.png`：金色黄昏光照预设（低角度暖阳透过单窗照入）
- `docs/glass_cup_cool.png`：冷调天光光照预设
- `docs/glass_cup_dispersion.png`：特写色散对比（左 `dispersion = 0`，右 `dispersion = 0.045`）

## 验证

- Debug / Release 构建通过，`/W4` 无警告。
- Debug validation（Khronos validation 开启）下覆盖默认、拉远室内视角、高角度俯视（棋盘地面）、模式 1/2、暖光午后/金色黄昏/冷调天光、空杯/满杯、侧面/低角度特写、色散 0 / 0.045 等 13 组状态：0 条 VUID / Validation Error（仅环境自带的 Epic EOS loader JSON 噪声）。
- 全部既有场景（`solar_system`、`scene_template`、`terrain_forest`、`volumetric_clouds`、`rdr2_clouds`、`rdr2_clouds_v2`、`whale_girl`、`stanford_dragon`、`water_pool`）Debug 冒烟通过，无回归。
- 截图全部通过 `--screenshot` 实际回读生成。

## 相关文件

- 场景源码：`projects/glass_cup/src/App.cpp`
- 着色器：`shaders/scene.frag`（`MATERIAL_PBR_GLASS_DSDF` 分支与 `gcShadeGlassCupScene()`）
- 资源与脚本：`assets/glass_cup/`、`tools/generate_glass_cup_assets.py`
- App API 材质标志：`engine/include/framework/AppApi.h`
- 框架与完整 App API 文档：[`docs/framework.md`](../../docs/framework.md)
