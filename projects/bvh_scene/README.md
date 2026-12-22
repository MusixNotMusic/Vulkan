# BVH 实时光线追踪展厅：多物体 · 多光源 · SAH BVH（`bvh_scene`）

新增 `bvh_scene` 场景：一座室内几何展厅，由 App 在 CPU 上程序化生成 **152 个图元 / 31 种材质 / 6 个光源**并实时构建 **SAH BVH**，打包上传为动态 RGBA8 数据纹理；`shaders/scene.frag` 中的 `bvhShadeScene()` 在 GPU 上沿 BVH 迭代遍历，完成主光线、面光源/球灯直接光照与软阴影、金属/光滑表面反射与玻璃 Fresnel 折射的多分支光线追踪，通过 `MATERIAL_PBR_BVH_SCENE = 1u << 13` 分支绘制在相机前 1 m 的全屏 quad 上。

## 启动与操作

```powershell
# 热重载开发
.\dev.cmd -Project bvh_scene

# 直接运行
.\build\debug\bin\VulkanFramework.exe --project bvh_scene

# 冒烟截图（Release，AA 4x 用于文档截图）
.\build\release\bin\VulkanFramework.exe --project bvh_scene --frames 6 --vsync off --width 1280 --height 800 --screenshot bvh.tga

# Debug validation
.\build\debug\bin\VulkanFramework.exe --project bvh_scene --frames 2 --vsync off --width 640 --height 400
```

| 按键 | 功能 |
| --- | --- |
| 鼠标拖拽 / 滚轮 | 轨道旋转 / 缩放（1.8–6.0 m，默认 `yaw 0.58, pitch 0.20, dist 5.90`） |
| `W` `A` `S` `D` / `Shift` | 屏幕相对水平平移观察点（±1.2 m）/ 加速 |
| `1` / `2` / `3` | 光照预设：暖光画廊 / 霓虹夜展 / 冷白日光 |
| `T` | 循环切换光照预设（重新打包并上传灯光/发光材质数据纹理） |
| `M` | 渲染模式循环：完整光追（BVH）→ 仅直接光 + 软阴影 → 暴力遍历（无 BVH，对比用） |
| `A` | 抗锯齿超采样：1x → 2x → 4x（4x 为旋转栅格 RGSS） |
| `Space` | 暂停 / 继续悬挂球灯呼吸脉冲（时间由 `skyParams.x` 传入着色器） |
| `O` / `R` | 自动环绕 / 重置相机、模式、AA、预设与曝光 |
| `[` `]` | 降低 / 提高曝光 |

调试环境变量：`BVH_LIGHT`（0..2 光照预设）、`BVH_RENDER`（0 完整 BVH / 1 仅直接光 / 2 暴力遍历）、`BVH_AA`（1..4 采样）、`BVH_YAW`、`BVH_PITCH`、`BVH_DIST`、`BVH_PANX`、`BVH_PANZ`、`BVH_EXPO`、`BVH_TIME`、`BVH_PAUSE`。

## 场景内容（多物体 · 多光源）

房间为 `13 × 13 × 5.2 m` 的展厅，默认观察点位于前右方看向中心装置。启动日志实测：**152 primitives / 143 BVH nodes（72 leaves，最大深度 9）/ 31 materials / 6 lights**，CPU SAH 构建 **≈0.1 ms**。

- **图元类型**：球体（中心 + 半径）、轴对齐盒（min/max，含房间墙体/窗口/立方体/展台）、竖向带盖圆柱（展台/圆盘/灯杆/花瓶）、三角形（二十面体、八面体晶体的 44 个三角面）。
- **展品与多物体布局**：
  - 中央展台（白色圆柱）上的大**镜面铬球**（r = 0.66 m）——实时反射展厅、棋盘地面、彩色方块、窗户与所有小球；
  - 左前展台：大**透明玻璃球**（IOR 1.50，Fresnel 反射 + 折射 + 全反射），内含发光珊瑚色内核（折射可见）；
  - 右前展台：三层彩色立方体堆叠（珊瑚红哑光 / 钴蓝 / 金属金）；
  - 左后展台：青色玻璃**八面体水晶**（8 个三角面）；右后展台：细长金属金**八面体尖塔**（8 个三角面）；
  - 左前地板：青绿哑光大球 + 镜面小铬球；右前：带发光内核的**玻璃立方体**；
  - 左中：玫瑰金**二十面体**（20 个三角面）；右中：四层彩色圆盘塔 + 玻璃小球；
  - 悬挂装置：3 盏**发光球灯**（琥珀 / 青 / 品红，细金属吊杆）+ 一圈约三十个大小、材质各异的**悬挂小球**（铬、金、铜、钢、玫瑰金、玻璃、哑光/光滑彩色塑料；基于黄金角螺旋 + 障碍剔除布置）；
  - 地面边缘：彩色方块、圆柱、立柱、大球等十余件杂物道具，以及后墙/左墙两扇带窗棂的大面积发光窗、右墙/前墙装饰色板。
- **光源（6 个显式光源，对应用发光几何体）**：
  - 3 个矩形面光源：天花板暖白柔光箱（4.8×2.8 m）、后墙冷蓝大窗（4.0×3.2 m，3×2 格窗棂）、左墙暖橙大窗（4.0×3.2 m，3×2 格窗棂）；
  - 3 个球形灯：悬挂琥珀 / 青 / 品红发光球（半径 0.21 / 0.17 / 0.19 m），带呼吸脉冲动画。
- **材质**：
  - 棋盘抛光地砖（`pattern=1`：0.85 m 黑白瓷砖 + 石纹噪声 + 细缝，Fresnel 镜面反射清晰映出展厅与窗户）；
  - 深蓝墙面（`pattern=2`：1.1 m 竖向墙板缝与亮度变化）、深色吸音天花（`pattern=3`：1.2 m 网格）；
  - 5 种金属（铬 / 金 / 玫瑰金 / 铜 / 钢，`metallic=1`）、3 种玻璃（透明 / 青色 / 玻璃立方体，`transmission=1`）、9 种塑料/陶瓷/哑光材质、7 种自发光材质。
- **照片级细节**：窗棂、天花灯槽、踢脚线、墙面装饰板均为实际几何/材质参与 BVH 与反射。

## BVH 构建与 GPU 数据打包

`projects/bvh_scene/src/App.cpp` 在 `fwAppInit` 中完成：

1. **场景生成**：`buildScene()` 添加 152 个图元（计算 AABB 与质心）、31 个材质、6 个光源。
2. **SAH BVH**（`BvhBuilder::build`，递归）：
   - 叶节点条件：图元数 ≤ 3，或 12 桶 SAH 代价不低于当前范围包围盒面积×图元数且图元数 ≤ 8；
   - 内部节点：对 3 个轴分别在质心 AABB 上分 12 桶，扫描前缀/后缀包围盒面积，选 `cost = areaL·countL + areaR·countR` 最小切分；
   - `std::partition` 原地划分图元索引顺序，叶节点记录 `first/count`，内部节点记录左右子索引；根为节点 0。
3. **打包为 128×128 RGBA8 动态纹理**（64 KiB，`EngineApi::createDynamicTexture2D` 首次上传；切换光照预设时 `updateDynamicTexture2D` 重新上传）：
   - 头部（texel 0..3，float32）：节点数 / 图元数 / 材质数 / 光源数；
   - **BVH 节点**（texel 8 起，每节点 4 texels = 16 字节）：AABB 六坐标各 16-bit UNORM（全局范围 `[-8, 8] m`，精度 0.24 mm）+ 16-bit `c0` + 16-bit `c1`（叶节点：`c1 = 0x8000 | count`，`c0 = first`；内部节点：`c0/c1` 为左右子索引）；
   - **图元**（texel 2056 起，每个 5 texels = 10 个 u16）：`mat << 2 | type` + 9 个 16-bit 量化几何参数（球：中心+半径；盒：min+max；圆柱：cx,cz,y0,y1,r；三角形：3 顶点）；
   - **材质**（texel 3336 起，每个 6 texels = 12 个 u16）：albedo rgb / roughness / metallic / transmission / emission rgb×16 / (ior−1) / pattern÷4 / pulse 标志，全部 16-bit 归一化；
   - **光源**（texel 3576 起，每个 7 texels = 13 个 u16）：type（0 球 / 1 矩形）、center xyz、A xyz（球灯为半径）、B xyz、emission rgb×16。
4. 着色器通过 `texelFetch` 直接读取纹理（无采样滤波误差），`bvhN2` / `bvhCoord2` 以纯浮点运算还原 16-bit 值；材质、图元、灯光的记录压缩使每条射线仅需少量纹理读取。

## 着色器光线追踪实现（`shaders/scene.frag`）

材质标志 `MATERIAL_PBR_BVH_SCENE = 1u << 13`（`engine/include/framework/AppApi.h`，ABI v7 结构未变；`specular` = 渲染模式，`baseColor.a` = 超采样数）。`main()` 在 `MATERIAL_PBR_BVH_SCENE` 分支内由相机朝向 quad 生成逐像素射线并调用 `bvhShadeScene()`：

1. **BVH 遍历**（`bvhTrace` / `bvhShadow`）：
   - 显式栈（32 项）迭代；先做 slab 射线-AABB 测试，未命中直接跳过；叶节点循环测试图元（球二次方程 / 盒 slab + 法线 / 圆柱二次 + 端盖 / 三角形 Möller–Trumbore）；
   - `bvhShadow` 为 any-hit 阴影遍历：命中不透明/发光图元立即返回，玻璃材质视为透明不阻挡（读取 transmission 字段判断）；
   - 渲染模式 `specular=2` 时退化为逐图元暴力遍历（同一 `bvhPrimHit`），用于对比 BVH 加速。
2. **NEE 直接光照**（`bvhDirectLighting`）：
   - 矩形面光源：漫反射使用固定 2×2 采样点（主顶点）做软阴影 + 透视余弦/距离平方衰减；镜面高光使用光源中心代表方向，可见度复用采样结果（消除低粗糙度高光萤火虫噪声）；二次反射顶点使用无阴影解析式，显著降低开销；
   - 球形灯：解析投影面积 `πr² / d²` + 单条阴影射线（发射体自身不计遮挡）；
   - BRDF = Lambert 漫反射 + Cook-Torrance GGX 高光（复用 `distributionGGX` / `geometrySmith` / `fresnelSchlick`）；金属无漫反射；玻璃单独处理；
   - 主光线用固定采样点阵而非逐像素随机，画面稳定无噪点。
3. **迭代多分支光路**（显式栈 `pO/pD/pW/pDepth`，最多深度 2、10 槽、26 次迭代）：
   - **不透明/金属/光滑表面**：累积直接光 + 半球环境光；主顶点（depth 0）按材质推入反射光线（金属全强度、棋盘地砖 Fresnel×1.8、低粗糙度塑料微弱 Fresnel 反射），二次顶点不继续递归；金色/铜色/镜面球反射整个展厅；
   - **玻璃**：精确 s/p Fresnel 系数计算反射/折射权重，`refract()` 进入或离开介质（自动处理从内部出射），全反射时 `F=1` 只推反射；主顶点同时推入折射与反射分支，内部出射只推折射（TIR 仍推反射），进入时乘一次玻璃透射色；玻璃不参与直接光照；
   - **自发光**：直接累加 emission（脉冲材质乘以 `1 + 0.18·sin(time·1.8 + 1.7x + 2.3z)`）。
4. **程序化材质图案**：`pattern=1` 黑白棋盘抛光地砖（石纹噪声 + 缝隙 + 粗糙度变化）、`pattern=2` 墙面竖向嵌板缝 + 噪声、`pattern=3` 天花网格。
5. **超采样**：`bvhShadeScene()` 读取 `pc.baseColor.a` 采样数，用动态循环（保持单一追踪器实例避免代码膨胀）对旋转栅格 4x / 对角 2x / 单点进行平均；按 `A` 键或 `BVH_AA` 切换。
6. **HUD**：半透明深色 overlay 面板（第二个 `MATERIAL_UNLIT | MATERIAL_OVERLAY` 网格）+ 4 向深色描边 + 主文字（共 12 个 overlay），显示 BVH 节点/叶/深度、图元/材质/光源数、构建耗时、渲染模式、光照预设与 AA。

## 性能

Release、1280×800、GTX 1650、关闭 VSync、默认视角：

- 默认（AA 1x，完整光追 BVH）：240 帧约 10.9 s ≈ **22 FPS**；
- 文档截图使用 AA 4x（旋转栅格 4 采样）约 **5 FPS**；`M` 切换暴力遍历模式显著变慢（用于对比 BVH 加速）；
- CPU 场景生成 + SAH BVH 构建 + 数据纹理打包总计约 **0.1 ms**（初始化日志输出统计）；`scene.frag` 运行时编译 + 首次管线创建约数秒，之后启动约 2 s。

## 截图

| 默认暖光画廊（AA 4x） | 霓虹夜展预设 | 冷白日光预设 |
| --- | --- | --- |
| ![bvh scene](../../docs/bvh_scene.png) | ![bvh scene neon](../../docs/bvh_scene_neon.png) | ![bvh scene daylight](../../docs/bvh_scene_daylight.png) |

| 仅直接光 + 软阴影（对比） | 反向环绕视角 | 高角度俯视 |
| --- | --- | --- |
| ![bvh scene direct](../../docs/bvh_scene_direct.png) | ![bvh scene alt](../../docs/bvh_scene_alt.png) | ![bvh scene top](../../docs/bvh_scene_top.png) |

- `docs/bvh_scene.png`：默认视角（暖光画廊，AA 4x）——中央镜面铬球、左侧玻璃球与折射内核、彩色立方体堆、棋盘抛光地面反射、冷蓝后窗与暖橙左窗、悬挂发光球灯群
- `docs/bvh_scene_neon.png`：霓虹夜展预设（品红/青/琥珀色灯光）
- `docs/bvh_scene_daylight.png`：冷白日光预设
- `docs/bvh_scene_direct.png`：仅直接光 + 软阴影模式（关闭反射/折射分支，便于对比）
- `docs/bvh_scene_alt.png`：反向环绕视角（展示更多展品、色板、玻璃立方体与二十面体）
- `docs/bvh_scene_top.png`：高角度俯视（棋盘地面、镜面反射与悬挂装置布局）

## 验证

- Debug / Release 构建通过，`/W4` 无警告。
- Debug validation（Khronos validation 开启）下覆盖默认、三组光照预设、仅直接光、暴力遍历、AA 4x、反向视角与暂停/曝光环境变量共 8 组状态：0 条 VUID / Validation Error（仅环境自带的 Epic EOS loader JSON 噪声）。
- 全部既有场景 Debug 冒烟通过，无回归；玻璃杯场景 HUD 描边 overlay 数量修正为 ≤12。
- 截图全部使用 `--screenshot --frames 6` 实际回读生成。

## 相关文件

- 场景源码：`projects/bvh_scene/src/App.cpp`
- 着色器：`shaders/scene.frag`（`MATERIAL_PBR_BVH_SCENE` 分支与 `bvhShadeScene()`）
- App API 材质标志：`engine/include/framework/AppApi.h`
- 框架与完整 App API 文档：[`docs/framework.md`](../../docs/framework.md)
