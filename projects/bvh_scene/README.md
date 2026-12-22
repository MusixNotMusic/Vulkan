# BVH 实时光线追踪展厅：多物体 · 多光源 · SAH BVH（`bvh_scene`）

新增 `bvh_scene` 场景：一座室内几何展厅，由 App 在 CPU 上程序化生成 **152 个图元 / 31 种材质 / 6 个光源**并实时构建 **SAH BVH**，打包上传为动态 RGBA8 数据纹理；`shaders/scene.frag` 中的 `bvhShadeScene()` 在 GPU 上沿 BVH 迭代遍历，完成主光线、面光源/球灯直接光照与软阴影、金属/光滑表面反射与玻璃 Fresnel 折射的多分支光线追踪，通过 `MATERIAL_PBR_BVH_SCENE = 1u << 13` 分支绘制在相机前 1 m 的全屏 quad 上。

同时实现了可运行时切换的 **5 种光线遍历加速结构**对比：SAH BVH（默认）、DDA 均匀网格、Octree 八叉树、VDB 风格两层稀疏网格、SDF 球追踪（带透明图元精确列表与精确图元求交细化），通过 `V` 键或 `BVH_ACCEL=0..4` 选择；HUD 与启动日志实时显示当前加速结构名称、构建耗时与结构统计。所有模式共享同一场景、材质、光照、反射/折射与阴影设置，仅在遍历阶段不同，可在相同画面设置下公平对比。

在保持画质档（`BVH_QUALITY=2`）与原画面一致的前提下，实现了阴影质量三档（`Q` 键）、图元标志位、按类型精简纹理读取、专用阴影求交、近子节点优先 BVH 遍历与延迟光源读取；当前 Release 1280×800 GTX 1650 实测：均衡档 AA1 完整 BVH 约 **38 FPS**，性能档约 **58 FPS**，DDA 网格均衡档约 **49 FPS**（较 SAH BVH 约 1.29×），VDB 约 37 FPS，Octree 约 33 FPS，SDF 球追踪约 3.5 FPS（详见下方对比表）。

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
| `M` | 渲染模式循环：完整光追（BVH/当前加速结构）→ 仅直接光 + 软阴影 → 暴力遍历（绕过当前加速结构，对比用） |
| `V` | 加速结构循环：SAH BVH → DDA 均匀网格 → Octree → VDB 稀疏网格 → SDF 球追踪（切换时重新打包并上传加速区数据纹理，同时更新 HUD/日志） |
| `G` | 抗锯齿超采样：1x → 2x → 4x（4x 为旋转栅格 RGSS） |
| `Q` | 阴影质量循环：性能（1 tap + 球灯无阴影）→ 均衡（2 taps + 球灯无阴影，默认）→ 画质（4 taps + 球灯阴影） |
| `Space` | 暂停 / 继续悬挂球灯呼吸脉冲（时间由 `skyParams.x` 传入着色器） |
| `O` / `R` | 自动环绕 / 重置相机、模式、加速结构、阴影质量、AA、预设与曝光 |
| `[` `]` | 降低 / 提高曝光 |

调试环境变量：`BVH_LIGHT`（0..2 光照预设）、`BVH_RENDER`（0 完整 BVH / 1 仅直接光 / 2 暴力遍历）、`BVH_ACCEL`（0 SAH BVH / 1 DDA / 2 Octree / 3 VDB / 4 SDF，默认 0）、`BVH_AA`（1..4 采样）、`BVH_QUALITY`（0 性能 / 1 均衡 / 2 画质）、`BVH_YAW`、`BVH_PITCH`、`BVH_DIST`、`BVH_PANX`、`BVH_PANZ`、`BVH_EXPO`、`BVH_TIME`、`BVH_PAUSE`。

**轨道相机碰撞约束**：`resolveCameraDistance()` 每帧根据当前 `yaw/pitch/dist/pan` 检查目标相机位置，将相机限制在房间内侧安全边界（`x/z ∈ [-6.5, 6.5]`、`y ∈ [0, 5.2]`，留 0.14 m 余量）并避开所有展台/球体/盒体/圆柱、玻璃、晶体包围球与发光窗/灯具等图元；当缩放、俯仰或平移使相机位置撞墙或进入物体时，沿轨道方向自动缩短**有效距离**（滚轮设置的 `distance` 保留，离开遮挡后自动恢复），因此拖拽、滚轮与 `WASD` 到极限位置也不会出现黑屏或白屏。

## 场景内容（多物体 · 多光源）

房间为 `13 × 13 × 5.2 m` 的展厅，默认观察点位于前右方看向中心装置。启动日志实测：**152 primitives / 143 BVH nodes（72 leaves，最大深度 9）/ 31 materials / 6 lights**，CPU SAH 构建 **≈0.1 ms**，数据纹理 **256×256 RGBA8**；四套对比加速结构也在初始化时一次性构建并记录统计（日志 `BVH accelerators: ...`）。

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
3. **打包为 256×256 RGBA8 动态纹理**（256 KiB，`EngineApi::createDynamicTexture2D` 首次上传；切换光照预设或加速结构时 `updateDynamicTexture2D` 重新上传）：
   - 基础区保持原布局（texel 0..4095）：头部（texel 0..3，float32）节点数 / 图元数 / 材质数 / 光源数；
   - **BVH 节点**（texel 8 起，每节点 4 texels = 16 字节）：AABB 六坐标各 16-bit UNORM（全局范围 `[-8, 8] m`，精度 0.24 mm）+ 16-bit `c0` + 16-bit `c1`（叶节点：`c1 = 0x8000 | count`，`c0 = first`；内部节点：`c0/c1` 为左右子索引）；
   - **图元**（texel 2056 起，每个 5 texels = 10 个 u16）：header `(flags << 9) | (mat << 2) | type` + 9 个 16-bit 量化几何参数（球：中心+半径；盒：min+max；圆柱：cx,cz,y0,y1,r；三角形：3 顶点）；**bit 9 = transparent（玻璃，不阻挡阴影）**，**bit 10 = emissive（自发光）**；
   - **材质**（texel 3336 起，每个 6 texels = 12 个 u16）：albedo rgb / roughness / metallic / transmission / emission rgb×16 / (ior−1) / pattern÷4 / pulse 标志，全部 16-bit 归一化；
   - **光源**（texel 3576 起，每个 7 texels = 13 个 u16）：type（0 球 / 1 矩形）、center xyz、A xyz（球灯为半径）、B xyz、emission rgb×16；
   - **加速结构区**（texel 4096..65535，即 240 行 × 256 = 61440 texels）：App 在初始化时为 DDA / Octree / VDB / SDF 各构建一份 `accelData[1..4]`（每份 240 KiB），`packScene()` 把基础区与当前 `accelMode` 对应加速区合并为 256 KiB 上传；切换加速结构时只重新合并并上传纹理，不重建场景或 BVH。
4. 着色器通过 `texelFetch` 直接读取基础区（无采样滤波误差），`bvhN2` / `bvhCoord2` 以纯浮点运算还原 16-bit 值；材质、图元、灯光的记录压缩使每条射线仅需少量纹理读取。加速区头部/候选列表也使用 `texelFetch`，SDF 距离场使用线性采样做三线性插值（详见下方加速结构章节）。

## 着色器光线追踪实现（`shaders/scene.frag`）

材质标志 `MATERIAL_PBR_BVH_SCENE = 1u << 13`（`engine/include/framework/AppApi.h`，ABI v7 结构未变；`specular` = 渲染模式，`baseColor.a` = 超采样数，`roughness` = 阴影质量 0/1/2，`metallic` = 加速结构选择 0..4）。`Renderer` 依据 `MeshDraw::metallic` 为该 draw 选择编译期特化的 fragment pipeline：同一份 `shaders/scene.frag` 由 `ShaderCompiler` 在编译 `scene.frag` 时额外以 `-DBVH_ACCEL_VARIANT=N` 生成 `scene_accel1..4.frag`（DDA / Octree / VDB / SDF），`BVH_ACCEL_VARIANT=0` 的默认管线只保留 BVH 遍历；缺失的特化管线自动回退默认管线。`main()` 在 `MATERIAL_PBR_BVH_SCENE` 分支内由相机朝向 quad 生成逐像素射线并调用 `bvhShadeScene()`：

1. **BVH 遍历**（`bvhTrace` / `bvhShadow`；默认特化 0）：
   - **主光线/反射/折射**使用 **16 槽有序遍历**：内部节点先读取两个子节点 AABB，按射线进入距离 `tEntry` 把较远子节点先入栈、较近子节点后入栈（后进先出），并对每个子节点做 slab 测试与 `bestT` 剪枝；节点栈与进入距离均缩到 16 项，较原 32 项大幅降低动态寄存器压力；
   - **叶节点图元求交**（球二次方程 / 盒 slab + 法线 / 圆柱二次 + 端盖 / 三角形 Möller–Trumbore）：按类型只读取所需 texel（球/圆柱 3 个、盒 4 个、三角形 5 个），不再对每个候选图元固定读满 5 个；
   - **专用阴影遍历**（`bvhShadow`）：使用懒加载节点栈 + `bvhPrimShadowHit()`，**只做遮挡求交，不计算法线/材质/颜色**；先读 primitive header，若带 `transparent` 标志（玻璃）直接跳过求交；不透明候选命中立即返回（any-hit），不再读取材质 transmission 纹理；
   - 渲染模式 `specular=2` 时退化为逐图元暴力遍历（使用同一图元和阴影求交），用于对比 BVH 或当前加速结构；`bvhTraceDispatch` / `bvhShadowDispatch` 在 `mode == 2` 时始终走暴力遍历，在其余模式下走编译期选定的特化加速结构。
2. **NEE 直接光照**（`bvhDirectLighting`）：
   - 光源计数/图元计数在 `bvhShadeScene()` 每像素只读一次并传入；逐光源先读 type/center，先做方向余弦裁剪，被背面剔除的光源不再读取 A/B/颜色 texel；
   - 矩形面光源：漫反射软阴影采样数由阴影质量决定——性能档 1 tap（中心）、均衡档 2 taps（对角）、画质档 4 taps（原 2×2 网格）；镜面高光使用光源中心代表方向并复用漫反射平均可见度；二次反射顶点继续使用无阴影解析式；
   - 球形灯：解析投影面积 `πr² / d²`；性能/均衡档跳过球灯阴影射线，画质档保留单条阴影射线（发射体自身不计遮挡）；
   - 预计算矩形光 `cross(la, lb)` 同时得到法线与 4× 面积，减少重复叉积/长度计算；
   - BRDF = Lambert 漫反射 + Cook-Torrance GGX 高光（复用 `distributionGGX` / `geometrySmith` / `fresnelSchlick`）；金属无漫反射；玻璃单独处理；主光线固定采样点阵，画面稳定无噪点。
3. **迭代多分支光路**（显式栈 `pO/pD/pW/pDepth`，最多深度 2、4 槽、16 次迭代）：
   - **不透明/金属/光滑表面**：累积直接光 + 半球环境光；主顶点（depth 0）按材质推入反射光线（金属全强度、棋盘地砖 Fresnel×1.8、低粗糙度塑料微弱 Fresnel 反射），二次顶点不继续递归；金色/铜色/镜面球反射整个展厅；
   - **玻璃**：精确 s/p Fresnel 系数计算反射/折射权重，`refract()` 进入或离开介质（自动处理从内部出射），全反射时 `F=1` 只推反射；主顶点同时推入折射与反射分支，内部出射只推折射（TIR 仍推反射），进入时乘一次玻璃透射色；玻璃不参与直接光照；深度达到上限时直接终止且不再读取材质；
   - **自发光**：原始根图元 header 带 `emissive` 标志时直接读取材质中的 emission 字段累加（脉冲材质乘以 `1 + 0.18·sin(time·1.8 + 1.7x + 2.3z)`），不读取不需要的 albedo/rough 字段。
4. **按标志精简材质读取**：不透明材质只读 albedo/rough/metal/pattern（4 个 texel），玻璃只读 albedo/ior（加 transmission 来自 header，4 个 texel），自发光只读 emission/pulse（3 个 texel）；原实现每次命中固定读取 6 个材质 texel。
5. **程序化材质图案**：`pattern=1` 黑白棋盘抛光地砖（石纹噪声 + 缝隙 + 粗糙度变化）、`pattern=2` 墙面竖向嵌板缝 + 噪声、`pattern=3` 天花网格。
6. **超采样**：`bvhShadeScene()` 读取 `pc.baseColor.a` 采样数，用动态循环（保持单一追踪器实例避免代码膨胀）对旋转栅格 4x / 对角 2x / 单点进行平均；按 `G` 键或 `BVH_AA` 切换（`A` 保留给 `WASD` 平移）。
7. **HUD**：半透明深色 overlay 面板（第二个 `MATERIAL_UNLIT | MATERIAL_OVERLAY` 网格）+ 4 向深色描边 + 主文字（共 12 个 overlay），显示 BVH 节点/叶/深度、图元/材质/光源数、构建耗时、渲染模式、光照预设、阴影质量、AA 与当前加速结构名称（`SAH BVH` / `DDA 网格` / `Octree` / `VDB 稀疏` / `SDF 球追踪`）。

## 对比加速结构（DDA / Octree / VDB / SDF）

除基础区（texel 0..4095）外，纹理从全纹理 texel 4096（`x=0, y=16`）起为 240×256 = 61440 texels 的加速区（相对 texel 0..61439，每份 240 KiB）。四种加速结构在 CPU 端各自构建成独立的 `accelData[mode]`，`packScene()` 只合并当前选中模式对应的区域；GPU 端由 `bvhTraceDispatch()` / `bvhShadowDispatch()` 把主光线、反射/折射光线与阴影光线统一分派到当前特化加速结构（SDF 还分流透明图元列表与不透明 SDF）。所有模式复用同一套场景打包、材质/光照/BRDF 与间接光路径。

### 1. DDA 均匀网格（`BVH_ACCEL_VARIANT=1`）

- **结构**：`24×12×24 = 6912` 个均匀格子（世界范围 `x/z ∈ [-6.8, 6.8]`、`y ∈ [-0.25, 5.45]`，格子尺寸约 `0.567×0.475×0.567 m`）。
- **布局**：格子头表从相对 texel 16 起，每格 1 texel：`u16 start` + `u8 count` + 1 字节填充；候选图元列表从相对 texel 6928（`16 + 6912`）起，每个候选 1 字节图元 id（R 通道），共 **3757 个引用，单格最多 15 个候选**。CPU 构建约 **0.3–0.45 ms**。
- **遍历**：先做射线与场景 AABB slab 求交得到进入距离与起始格子，然后按 `tAxis` / `tDelta` 做 3D DDA 逐步穿越（最多 `nx+ny+nz+8` 步）；每格对候选列表执行 `bvhPrimHit` 并按 `tCur`/`bestT` 更新最近命中；阴影射线复用同一 DDA 步进，对候选调用不透明专用的 `bvhPrimShadowHit`，命中立即返回。

### 2. Octree 八叉树（`BVH_ACCEL_VARIANT=2`）

- **结构**：按图元 AABB 并集的中心做 8 叉划分（按质心 `<`/`>=` 中点分桶），叶节点条件为图元数 ≤ 8 或深度 ≥ 4，最多 512 节点；实测 **73 节点 / 54 叶 / 最大深度 4 / 152 个叶引用**，CPU 构建约 **0.04 ms**。
- **布局**：节点从相对 texel 16 起，每个节点 4 texels = 16 字节：6 个 `u16` 量化 AABB（与 BVH 相同的 `[-8, 8] m` 量化）、`u16 field0`（内部节点为 `firstChild`，叶节点为图元列表起始相对 texel）、`u8` 子掩码 / 叶图元数、`u8` 叶标志 `0xFF`；叶图元 id 列表从相对 texel 2064（`16 + 512*4`）起，每个 1 字节。
- **遍历**：显式 32 槽栈，从根节点开始做 AABB slab 测试；内部节点按 8 位子掩码把存在的子节点压栈（后进先出），叶节点遍历其图元列表精确求交并更新 `bestT`；阴影遍历使用独立 32 槽栈，对叶图元调用 `bvhPrimShadowHit` 做 any-hit 遮挡测试。

### 3. VDB 风格两层稀疏网格（`BVH_ACCEL_VARIANT=3`）

- **结构**：细网格 `32×16×32`（单格约 `0.425×0.356×0.425 m`），组织为 `8×4×8 = 256` 个根节点、每个根覆盖 `4×4×4 = 64` 个细格的两级稀疏表；实测 **214 个活跃根 / 4915 个非空叶格 / 6656 个引用**，CPU 构建约 **0.55–0.8 ms**。
- **布局**：根表从相对 texel 16 起，每根 1 texel：`u16` 叶头基址（未激活根写 `0xFFFF`）+ `u8/u8` 填充；活跃根的叶头表从相对 texel 272（`16 + 256`）起，每个活跃根分配 64 个叶头（每细格 1 个，`u16 start` + `u8 count`），叶格索引 `(x&3)<<4 | (y&3)<<2 | (z&3)` 组合为 `z` 高、`y` 中、`x` 低；候选图元列表紧随所有叶头之后（`272 + activeRoots*64` 起），每个候选 1 字节图元 id。
- **遍历**：与 DDA 相同的 3D DDA 步进，但每一步先在根表中用 `cell >> 2` 查活跃性，未激活根直接跳过该整块（相当于空块跳跃），活跃根再查对应叶头并遍历候选列表；阴影射线复用同一稀疏步进与 any-hit 阴影求交。

### 4. SDF 球追踪（`BVH_ACCEL_VARIANT=4`）

- **思路**：对几乎所有图元都是解析球/盒/圆柱/三角面的场景，预先烘焙一张不透明图元的带符号距离场（SDF），主光线和阴影射线用球追踪（sphere tracing）推进，再用精确图元求交做命中细化；透明图元（玻璃）不参与不透明 SDF，单独用精确列表求交，从而保持原有玻璃反射/折射与透明阴影行为。
- **体积与编码**：`32×16×32` 体素覆盖固定世界包围盒；每个体素 1 texel：**R = 8-bit 量化带符号距离**（范围 `[-1, +1] m`，步进约 7.8 mm），**B = 最近不透明图元 id**，G/A 保留。透明图元头在相对 texel 0（`u8 count`），随后 texel 1.. 为透明图元 id 列表；SDF 图集从相对 texel 256（全纹理 texel 4352 / 第 17 行）起，按 `z` 分 4 个 slab、每个 slab 16 行 `y × 32` 列打包成 64 行 ×256 的连续图集。
- **薄/小图元处理**：粗体素（约 0.36–0.43 m）下若只采样体素中心，半径 0.105–0.155 m 的悬挂小球和薄窗棂/踢脚线可能没有任何负采样而丢失。构建 SDF 时对每个图元做保守膨胀（球有效半径 ≥ 0.37 m、盒各轴半长 ≥ 0.223/0.187/0.223 m、圆柱半径 ≥ 0.32 m 且半高 ≥ 0.187 m、三角形按无符号距离减去 0.37 m 壳体偏移），保证每个图元至少在其所在体素内产生负值/过零面；膨胀只影响球追踪的停止位置，最终命中位置始终由精确 `bvhPrimHit` / `bvhPrimShadowHit` 计算。
- **追踪与细化**：主光线从近平面开始球追踪（最多 160 步，步长 `0.7·d` 截断至 0.5 m，阈值 `d < 0.08`）；当进入零面附近时，取当前点所在体素周围 `3×3×3` 体素中心中的唯一最近图元 id，用 `bvhPrimHit` 求精确命中（仅接受距当前步进点 ±0.9 m 内的最近命中），避免粗 SDF 造成的光斑/漏光。阴影射线用同样的球追踪（最多 160 步）并在零面附近对 `3×3×3` 候选执行 `bvhPrimShadowHit` any-hit 测试。
- **透明处理**：`bvhSdfTrace()` 先用透明图元列表做精确求交得到最近透明命中距离，把不透明球追踪的 `tMax` 限制在该距离以内；若范围内有不透明精确命中则取更近者，否则返回透明命中（保持玻璃/折射/全反射一致）。
- **构建**：单线程 CPU 对 141 个不透明图元 × 16384 个体素计算解析 SDF，约 **45 ms**（启动日志会打印 `SDF(32x16x32, 141 opaque, 11 glass, max 1.0 m)`）；加速结构整体在初始化阶段完成，切换 `V` 仅重传纹理。
- **精度说明**：SDF 是带精确细化的近似加速场；在主视角全模式对比中，与 SAH BVH 在 480×300 AA1 均衡档下平均像素差 0.27/255，最大差异集中在掠射轮廓边、阴影边缘与玻璃二次光路（约 0.28% 像素差异 >8/255），无几何缺失/大块错误。

## 性能与瓶颈结论

Release、Windows x64、GTX 1650、1280×800、关闭 VSync、默认视角（从 `Renderer ready` 到 `Reached --frames limit` 计时；`BVH_TIME=0.5 BVH_PAUSE=1` 固定动画，`BVH_AA=1`，`BVH_QUALITY=1` 均衡档）。以下为当前构建实测（加速结构对比取 3 次运行中位数：BVH/DDA/Octree/VDB 每次 120 帧，SDF 每次 24 帧；其余配置单次测量）：

| 加速结构 | 启动 CPU 构建 | 结构统计 | FPS | 相对 SAH BVH | 全模式像素差（480×300 AA1 均衡，HUD 以下 >8/255） |
| --- | ---: | --- | ---: | ---: | ---: |
| **SAH BVH**（`BVH_ACCEL=0`，默认） | ≈0.13 ms | 143 节点 / 72 叶 / 深度 9 | **37.8** | 1.00× | 基准 |
| **DDA 均匀网格**（`1`） | ≈0.35 ms | 24×12×24，3757 引用，max 15/格 | **48.9** | **1.29×** | 0 像素 |
| **Octree**（`2`） | ≈0.04 ms | 73 节点 / 54 叶 / 深度 4，152 引用 | **33.3** | 0.88× | 4 像素（bbox 441,172–465,175） |
| **VDB 稀疏网格**（`3`） | ≈0.57 ms | 32×16×32，214 根 / 4915 叶 / 6656 引用 | **36.6** | 0.97× | 0 像素 |
| **SDF 球追踪**（`4`） | ≈45 ms | 32×16×32，141 opaque + 11 glass | **3.5** | 0.09× | 408 像素（0.28%） |

同设置下其余渲染配置实测：

| 配置 | 帧数 | 耗时 | FPS |
| --- | ---: | ---: | ---: |
| 均衡 `BVH_QUALITY=1`（AA1，完整 BVH） | 120 | 3.18 s | **≈ 37.4** |
| 性能 `BVH_QUALITY=0`（AA1，完整 BVH） | 120 | 2.05 s | **≈ 58.2** |
| 画质 `BVH_QUALITY=2`（AA1，完整 BVH） | 45 | 2.29 s | **≈ 19.2** |
| 均衡档 AA2 / AA4 | 60 / 24 | 3.04 / 2.27 s | **≈ 19.4 / 10.2** |
| 仅直接光 `BVH_RENDER=1`（均衡） | 120 | 2.80 s | **≈ 42.5** |
| 暴力遍历 `BVH_RENDER=2`（均衡） | 45 | 3.31 s | **≈ 13.3** |
| 暴力遍历 `BVH_RENDER=2`（画质） | 20 | 2.80 s | **≈ 6.8** |

**结论：**

- **遍历加速对比**：在完全相同场景、材质、光照与采样设置下，DDA 均匀网格最快（48.9 FPS，较 SAH BVH 提升约 **29%**），原因是场景图元数量仅 152、世界空间紧凑，均匀格子步进分支少且每格候选数很少（最多 15），GPU 上比带栈的 BVH 遍历更轻；VDB 稀疏网格通过跳过空块与细格，达到接近 BVH 的 36.6 FPS；Octree 的 AABB 测试与 32 槽栈开销在此小图元场景下反而略慢（33.3 FPS），但输出仍与 BVH 基本一致（仅 4 个边缘像素差）；SDF 球追踪在本场景仅 3.5 FPS（约为 BVH 的 1/10.7），因为每个主/反射/阴影射线都要多次采样三线性 SDF，且粗网格需要 `3×3×3` 体素精确细化，代价远高于显式解析求交，但作为基准展示了距离场追踪在细薄几何与高精度需求下的代价。
- DDA / VDB 与 BVH 的全模式输出在 480×300 AA1 均衡档下像素差为 0（阈值 >8/255，HUD 以下）；仅直接光模式下四种加速结构与 BVH 同样为 0 差异，说明 NEE 阴影求交也复用同一组精确图元测试；Octree 的 4 像素差异来自浮点/边界求交顺序；SDF 的 0.28% 差异集中在掠射轮廓/阴影边缘与玻璃二次光路。
- **既有 BVH 优化仍成立**：同设置下暴力遍历（逐图元遍历）均衡档为 13.3 FPS，而 SAH BVH 为 37.8 FPS（约 **2.84×** 变慢）；画质档暴力 6.8 FPS 对比 BVH 19.2 FPS（约 **2.83×**）。关闭反射/折射的仅直接光模式为 42.5 FPS，仅比完整光追快约 14%；性能档（1 tap 面光阴影、跳过球灯阴影）58.2 FPS 比均衡档快约 54%，画质档（4 taps + 球灯阴影）19.2 FPS 约为均衡档的 51%。因此主要瓶颈仍是**每像素多条阴影射线 + 全屏逐像素着色**，其次是反射/折射二次光线、RGBA8 数据解码与 AA 超采样（AA2/AA4 近似按采样数线性变慢）。
- CPU 场景生成 + SAH BVH 构建约 **0.1 ms**；四套对比加速结构构建 DDA ≈0.35 ms / Octree ≈0.04 ms / VDB ≈0.57 ms / SDF ≈45 ms（仅在初始化时执行一次，切换 `V` 只重传已构建数据）。运行时 `scene.frag` 及 4 个特化变体首次编译约需数秒，之后启动约 2–3 秒。
- 文档截图使用 `BVH_QUALITY=2`（画质档）+ `BVH_AA=4`（旋转栅格 4 采样）、默认 SAH BVH，HUD 显示当前模式与加速结构名称。

## 截图

| 默认暖光画廊（AA 4x） | 霓虹夜展预设 | 冷白日光预设 |
| --- | --- | --- |
| ![bvh scene](../../docs/bvh_scene.png) | ![bvh scene neon](../../docs/bvh_scene_neon.png) | ![bvh scene daylight](../../docs/bvh_scene_daylight.png) |

| 仅直接光 + 软阴影（对比） | 反向环绕视角 | 高角度俯视 |
| --- | --- | --- |
| ![bvh scene direct](../../docs/bvh_scene_direct.png) | ![bvh scene alt](../../docs/bvh_scene_alt.png) | ![bvh scene top](../../docs/bvh_scene_top.png) |

- `docs/bvh_scene.png`：默认视角（暖光画廊，画质档 + AA 4x，SAH BVH）——中央镜面铬球、左侧玻璃球与折射内核、彩色立方体堆、棋盘抛光地面反射、冷蓝后窗与暖橙左窗、悬挂发光球灯群；HUD 含当前加速结构名称
- `docs/bvh_scene_neon.png`：霓虹夜展预设（品红/青/琥珀色灯光）
- `docs/bvh_scene_daylight.png`：冷白日光预设
- `docs/bvh_scene_direct.png`：仅直接光 + 软阴影模式（关闭反射/折射分支，便于对比）
- `docs/bvh_scene_alt.png`：反向环绕视角（`BVH_YAW=2.65`，展示暖光窗、色板、玻璃立方体与二十面体等另一侧展品）
- `docs/bvh_scene_top.png`：高角度俯视（`BVH_PITCH=1.10`，棋盘地面、镜面反射与悬挂装置布局）
- 对比加速结构可运行时按 `V` 切换并用 `BVH_ACCEL=0..4` 复现；`tools/bench_bvh_scene.ps1` 可一键重跑 5 种结构对比基准。

## 验证

- Debug / Release 构建通过，`/W4` 无警告（修复 `measureBuild` 未使用参数等警告）。
- Debug validation（Khronos validation 开启）下覆盖 11 组渲染状态（5 种加速结构 SAH BVH / DDA / Octree / VDB / SDF、阴影质量 0 性能 / 2 画质、光照预设 1/2、仅直接光、AA 2x/4x、暴力遍历）与 6 组相机边界位置（默认、±X / ±Z 极限平移、高仰角天花、低仰角最小距离）：0 条 VUID / Validation Error（仅环境自带的 Epic EOS loader JSON 噪声）。
- 全模式画面一致性实测（480×300、AA1、均衡档、HUD 以下）：DDA 与 VDB 和 SAH BVH 差异 0 像素（>8/255），仅直接光模式 1–3 同样 0 像素；Octree 仅 4 像素边缘差异；SDF 408 像素（0.28%）差异集中在轮廓/阴影边缘与玻璃折射细节，无几何缺失或黑/白屏。
- 室外/墙内会黑屏、进入发光窗或球灯会整屏白屏的问题已修复：相机碰撞约束覆盖房间边界与全部图元/晶体，极端位置截图均正常显示展厅。
- 全部既有场景 Debug 冒烟通过，无回归；玻璃杯场景 HUD 描边 overlay 数量修正为 ≤12；`bvh_scene` HUD 保持 12 个 overlay 且新增加速结构信息不溢出。
- 截图全部使用 `--screenshot --frames 6`（`BVH_QUALITY=2`、`BVH_AA=4`，1280×800）实际回读生成。

## 相关文件

- 场景源码：`projects/bvh_scene/src/App.cpp`（场景、SAH BVH、DDA/Octree/VDB/SDF 构建与打包、相机碰撞、HUD）
- 着色器：`shaders/scene.frag`（`MATERIAL_PBR_BVH_SCENE` 分支、`bvhShadeScene()`、BVH 遍历与 4 种对比加速结构；`BVH_ACCEL_VARIANT` 宏特化）
- 加速结构管线/编译：`engine/src/Renderer.cpp`（按 `MeshDraw::metallic` 选择 `scene_accel1..4.frag` 管线）、`engine/src/ShaderCompiler.cpp`（编译 `scene.frag` 特化变体）
- App API 材质标志：`engine/include/framework/AppApi.h`
- 基准脚本：`tools/bench_bvh_scene.ps1`
- 框架与完整 App API 文档：[`docs/framework.md`](../../docs/framework.md)
