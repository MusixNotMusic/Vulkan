# PBRT 第 10.5.4 节 Bump Mapping · 可旋转多层地砖大厅（`bump_floor`）

`bump_floor` 项目把 **PBRT 4th Edition 10.5.4 Bump Mapping** 应用到一座可 360° 环绕观察的 **复杂多层地砖大厅** 上：全部地面、台阶立面和边饰均由纹理数据生成高度场，再按 PBRT 前向差分公式扰动地面着色法线，产生真实感浮雕、砖缝与金属嵌条高光；相机支持鼠标拖拽旋转、滚轮缩放与自动环绕，可自由查看空间各方向。

## 操作

| 输入 | 功能 |
| --- | --- |
| 鼠标左键拖拽 | 360° 环绕旋转（水平 Yaw 无限制，垂直 Pitch 约 6°–74°） |
| 滚轮 | 缩放（距离 4.8–20 m） |
| `Space` | 自动旋转 开 / 关（默认开启，缓慢环绕） |
| `B` | Bump Mapping 开 / 关（实时对比浮雕与平坦地面） |
| `1` / `2` / `3` 或 `V` | 视图切换：完整光照 PBR / Height 高度场 / Normal 着色法线 |
| `R` | 重置相机、自动旋转、Bump=On、光照视图 |
| `F5` / `F6` | 重编译 shader / 重载场景 DLL |

环境变量（用于脚本截图/验证）：

```powershell
$env:BUMPFLOOR_YAW='0.68'        # 方位角（弧度）
$env:BUMPFLOOR_PITCH='0.62'      # 俯仰角（弧度）
$env:BUMPFLOOR_DISTANCE='18.2'   # 相机距离（m）
$env:BUMPFLOOR_AUTOROT='0'       # 0 关闭自动旋转（截图用）
$env:BUMPFLOOR_BUMP='1'          # 0 关闭地砖 Bump
$env:BUMPFLOOR_VIEW='lit'        # lit | height | normal
$env:BUMPFLOOR_DUMP='build\bf'   # 可选：写 build\bf_color.tga / build\bf_aux.tga 图集
.\build\release\bin\VulkanFramework.exe --project bump_floor
Remove-Item Env:BUMPFLOOR_*
```

Debug validation：

```powershell
.\build\debug\bin\VulkanFramework.exe --project bump_floor --frames 2 --vsync off --width 640 --height 400
```

## 复杂地板场景布局

整座大厅完全由解析几何光线追踪（无限地面 + 3 个定向方形台阶盒体），无外部模型：

| 区域 | 高度 / 尺寸 | 面板与材质 |
| --- | --- | --- |
| **外圈广场** | `y = 0`，无限延伸 | Panel 3 深色板岩马赛克（2×2 大板岩 + 黄铜细嵌线/菱形铜钉），`S = 0.55` 平铺，远处淡入深蓝背景 |
| **镶边环带** | `4.0 m ≤ max(|x|,|z|) ≤ 5.4 m`，`y = 0` | Panel 2 边饰线脚（横向齿饰 + 菱形链 + 金属线），`S = 0.65`；边界有抛光黄铜嵌条（5.4 m 与 4.10 m 两条） |
| **Tier 1 平台** | `8.0×8.0 m`，`y 0 → 0.14 m`，Yaw 0° | 顶面 Panel 1 棋盘大理石（2×2 大棋盘格 + 大理石纹 + 每格黄铜嵌框），`S = 0.50`；立面 Panel 2 |
| **Tier 2 平台** | `5.6×5.6 m`，`y 0.14 → 0.28 m`，**旋转 45°** | 顶面 Panel 0 罗盘花纹瓷砖，`S = 0.70`，呈菱形台阶；立面 Panel 2 |
| **Tier 3 平台** | `2.8×2.8 m`，`y 0.28 → 0.42 m`，Yaw 0° | 顶面 Panel 0 单块巨型罗盘徽章（整块 2.8 m 铺满）；立面 Panel 2 |

- 台阶立面（Riser）：宽 `0.65`、高 `6.5` 的 Panel 2 线脚映射（沿面横向重复，`t = y·6.5` 让整条饰带包围立面）；顶面与立面各自拥有独立切向参数化 `dpdu / dpdv`。
- 柔和主光阴影：从着色点向主光方向对 3 个台阶盒体做 4 个固定采样的光线/OBB 遮挡测试，上层台阶在下层平台与外圈地面投下软阴影；接触 AO 在每层平台边缘、台阶根部与环带边界进一步压暗；辅以冷色补光与解析摄影棚环境反射。
- 背景与远处：无限板岩广场向外延伸，半径 13–30 m 处平滑过渡到深蓝渐变/辉光背景，旋转任何角度都保持完整空间感。

## 纹理数据：颜色图集 + 辅助数据图集

CPU 多线程生成两张 **2048×2048 RGBA8** 纹理（各 12 级 GPU mip），通过 `EngineApi::createDynamicTexture2D` 创建，再用 `attachAuxTexture(color, aux)` 将辅助图集绑定到 `uAuxTexture`：

- **`uTexture` 颜色图集**：2×2 共四块可平铺 1024² 面板
  - Panel 0 左上：**罗盘花纹**（16 瓣金星、8 瓣珊瑚星、64 齿棋盘环、圆点与角花，深青/奶白/金/珊瑚色）
  - Panel 1 右上：**棋盘大理石**（2×2 深青/奶白大理石方块 + 大理石脉络 + 黄铜嵌框 + 深色砖缝）
  - Panel 2 左下：**边饰线脚**（深蓝底 + 横向金色线脚 + 16 齿交替黄铜凸块/凹槽 + 菱形链与连接金菱；用于立面与环带）
  - Panel 3 右下：**深色板岩马赛克**（2×2 深炭/深青板岩 + 大理石纹 + 青铜嵌线框 + 中心菱形铜钉）
- **`uAuxTexture` 辅助图集**（与颜色面板严格对齐）
  - **R = 高度** `[0.05..0.95]`：Bump Mapping 位移高度（砖缝/凹槽低，砖面/浮雕/金线高）
  - **G = 缝隙遮蔽 cavity**（0 平面 → 1 深槽）：压暗反照率与 AO
  - **B = 粗糙度**（抛光大理石 ~0.26、金铜 ~0.15–0.18、砖缝 ~0.82–0.85、板岩 ~0.52）
  - **A = 金属度**（黄铜线脚、嵌框、菱形链/铜钉为 1，其余 0）

面板采样采用 4×4 面板分区，局部 UV 通过 `fract` 平铺，并在每块面板内留 1.5% 内缩边距避免 mip 渗色；颜色与高度/数据均用 `textureGrad` 按屏幕足迹选择 mip。`docs/bump_floor_atlas.jpg` 展示了颜色图集与高度场预览（也可用 `BUMPFLOOR_DUMP` 导出原始 TGA）。

## PBRT 10.5.4 Bump Mapping 实现

位于 `shaders/bump_floor_scene.glsl`：

```text
du = 0.5·(|∂s/∂x| + |∂s/∂y|)     // 若为 0 取 0.0005；上限 0.035
dv = 0.5·(|∂t/∂x| + |∂t/∂y|)

h0 = height(s, t)                 // 高度图 R 通道，FloatTexture 三线性采样
hu = height(s + du, t)
hv = height(s, t + dv)

dpdu' = dpdu + ((hu - h0) · amp / du) · N_geom
dpdv' = dpdv + ((hv - h0) · amp / dv) · N_geom
N'    = normalize(cross(dpdv', dpdu'))
```

- `dpdu / dpdv` 由每个面的实际纹理参数化给出：水平顶面 `dpdu = Lx / S`、`dpdv = Lz / S`（`Lx/Lz` 为平台 Yaw 旋转后的局部轴）；立面按各面朝外的切向 `±Lz / ±Lx` 与竖直 `+Y` 构造，保证 `cross(dpdv, dpdu)` 与几何外法线一致。
- 高度振幅 `amp` 按尺度设定：Tier 1 棋盘 `0.066`、Tier 2 罗盘砖 `0.084`、Tier 3 巨型徽章 `0.148`、立面线脚 `0.025`、环带/外圈 `0.060/0.055`；黄铜嵌条为镜面金属无高度扰动。
- 着色使用金属度工作流 GGX：`F0 = mix(0.04, baseColor, metallic)`，直射主光（带软阴影可见度）、冷色补光与半球环境光；釉面/大理石使用减弱电介质高光与粗糙度感知 Fresnel，保证 360° 环绕到背光方向时不至于整面泛白，而黄铜金属线保持完整镜面反射。
- 缝隙遮罩 `cavity` 使凹槽处颜色 ×(1−0.34·cavity)、AO ×(1−0.42·cavity)，形成缝隙积灰与遮蔽感。
- 全场景 2×2 旋转网格超采样（4 子采样），轮廓与台阶边缘平滑。

> 说明：这是 PBRT 的 **Bump Mapping**（仅扰动着色法线、不修改几何、不做真实位移/轮廓阴影），高度场由纹理辅助图集提供，并非 Normal Mapping 或几何位移网格。

## 视图模式

- **Lit PBR（`1`）**：完整光照与 Bump 浮雕效果；键 `B` 关闭后地面使用几何法线，所有浮雕消失作为对照。
- **Height（`2`）**：显示辅助图集 R 通道高度场（经 `(h−0.10)/0.72` 对比拉伸与 gamma 1.8 便于辨认）：砖缝黑、砖面灰、凸起金线/圆顶亮白；黄铜嵌条显示纯白。高度数据不受 Bump 开关影响。
- **Normal（`3`）**：将着色法线 `N'` 编码为 `R = 0.5 + 0.80·N'.x`、`G = 0.5 + 0.80·N'.z`、`B = 0.5 + 0.55·N'.y`（×0.42）：平坦地面呈淡蓝紫色，倒角/砖缝/浮雕边缘呈红、绿、青、洋红条纹；关闭 B 后全部回到统一几何法线色。

## 截图

| 完整光照 · Bump On（默认广角） | 完整光照 · Bump Off（平坦对照） |
| --- | --- |
| ![bump floor lit](../../docs/bump_floor_lit.png) | ![bump floor bump off](../../docs/bump_floor_bump_off.png) |

| 近景：Bump 浮雕与台阶细节 | 反向 360° 环绕视角（Yaw 2.55 rad） |
| --- | --- |
| ![bump floor close](../../docs/bump_floor_close.png) | ![bump floor rotated](../../docs/bump_floor_rotated.png) |

| Height 高度场视图 | Normal 着色法线视图 |
| --- | --- |
| ![bump floor height](../../docs/bump_floor_height.png) | ![bump floor normal](../../docs/bump_floor_normal.png) |

| 四视图对比（Lit Bump On / Lit Bump Off / Height / Normal） | 颜色图集 + 高度场图集 |
| --- | --- |
| ![bump floor compare](../../docs/bump_floor_compare.jpg) | ![bump floor atlas](../../docs/bump_floor_atlas.jpg) |

- `docs/bump_floor_lit.png`：默认相机（Yaw 0.68、Pitch 0.62、距离 18.2 m），外圈板岩广场、黄铜嵌条、边饰环带、棋盘台阶、45° 罗盘台阶与顶层巨型罗盘徽章完整呈现。
- `docs/bump_floor_bump_off.png`：同一相机 Bump Off——地砖与立面变平，倒角、凹槽、金线凸起消失。
- `docs/bump_floor_close.png`：近景（距离 8.5 m、低视角 Pitch 0.32），可见棋盘金框凸起、砖缝凹槽、罗盘花纹浮雕与台阶立面线脚。
- `docs/bump_floor_rotated.png`：反向环绕视角，展示空间背面与软阴影/黄铜高光。
- `docs/bump_floor_height.png` / `docs/bump_floor_normal.png`：高度数据与着色法线调试视图。
- `docs/bump_floor_compare.jpg`：四视图 2×2 对比；`docs/bump_floor_atlas.jpg`：颜色图集与高度场数据。

## 性能与验证

- Release、1280×800、NVIDIA GTX 1650、关闭 VSync，120 帧实测（2×2 超采样 + 4 采样软阴影 + 三平台 OBB）：
  - Lit PBR（Bump On）：约 **117 FPS**
  - Lit PBR（Bump Off）：约 **131 FPS**
  - Height 视图：约 **321 FPS**
  - Normal 视图：约 **305 FPS**

  （两张 2048×2048 图集在初始化时多线程生成并上传，随后 GPU 生成 12 级 mip；缓存启动约 3.3 秒。）
- Debug validation（640×400，2 帧）覆盖 Lit Bump On / Lit Bump Off / Height / Normal / 反向旋转视角 5 组状态：**0 条 VUID / Validation Error**，全部正常退出。
- 画面验证：鼠标拖拽和自动旋转可 360° 环形观察整个空间；Bump On/Off 仅改变地面浮雕法线与缝隙材质调制；Height/Normal 调试视图与高度数据一致；`--screenshot` 实际回读截图为 `docs/bump_floor_*.png`。

## 文件

- `projects/bump_floor/src/App.cpp`：四面板颜色/辅助图集生成（罗盘花纹、棋盘大理石、边饰线脚、板岩马赛克；多线程）、环绕相机与输入、HUD、`attachAuxTexture` 绑定。
- `shaders/bump_floor_scene.glsl`：PBRT 10.5.4 Bump 公式、面板图集采样、台阶 OBB/地面解析追踪、软阴影与接触 AO、金属度 PBR 着色、Height/Normal 调试视图、2×2 超采样。
- `projects/bump_floor/CMakeLists.txt`：`fw_add_scene_project(bump_floor src/App.cpp)`。
- `shaders/scene.frag`：`MATERIAL_PBR_BUMPFLOOR_SCENE = 262144` 与 `#include "bump_floor_scene.glsl"` 分支。
- `engine/include/framework/AppApi.h`：`MATERIAL_PBR_BUMPFLOOR_SCENE = 1u << 18`。
- `projects/projects.manifest`：注册 `bump_floor|Bump Floor (PBRT Ch.10.5.4)`。
