# 地形森林（Terrain Forest）

`terrain_forest`：程序化生成 160 m × 160 m 高度场地形、766 棵低多边形松树/阔叶树、岩石、海岸沙地、海水与程序化天空的实时探索场景。

## 启动与操作

```powershell
# 热重载开发
.\dev.cmd -Project terrain_forest

# 直接运行
.\build\debug\bin\VulkanFramework.exe --project terrain_forest

# 冒烟测试 / 截图
.\build\debug\bin\VulkanFramework.exe --project terrain_forest --frames 60 --vsync off --screenshot terrain.tga
```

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

## 场景与实现

- **高度场地形**：程序化 160 m × 160 m 高度场，200 × 200 网格（`kExtent = 80 m`，`kGridCells = 200`），FBM + ridged noise + 径向衰减；主峰约 **33.7 m**。
- **森林**：766 棵低多边形松树/阔叶树（固定种子），全部合并到一个 mesh，一次 draw call；树木数量由运行时地形过滤决定，HUD 显示实际计数（默认种子 766 棵）。
- **植被与岩石**：树影、岩石、山顶裸岩、岸边沙地烘焙进顶点色；树木 5 - 10 m。
- **海水**：使用径向顶点色渐变的海面平面（半径 5 km），`kWaterLevel = -0.15`。
- **天空与草地**：程序化 equirect 天空纹理 `day_sky.png` + 太阳方向辉光；`terrain_grass.jpg`（ambientCG Grass004）作为草地 PBR 纹理。
- **渲染取舍**：树影是烘焙到顶点色的软阴影，不是实时 shadow map；这是当前渲染器的有意取舍。
- HUD 显示地形/树木统计与操作提示，带标签显示主峰信息。

## 尺度说明

地形森林采用独立尺度：地形 160 m × 160 m、200 × 200 网格，主峰约 33.7 m，树木 5 - 10 m，水面平面半径 5 km。树影为烘焙到顶点色的软阴影，不是实时 shadow map。

## 资源与许可

- `assets/textures/terrain_grass.jpg` — [ambientCG Grass004](https://ambientcg.com/view?id=Grass004)，**CC0 1.0**（仅使用颜色贴图）。
- `assets/textures/day_sky.png` — 由 `tools/generate_sky.py` 程序化生成，可随时重建（CC0）：
  ```powershell
  python tools\generate_sky.py
  ```
- 地形网格、树木、岩石、海水与 HUD 由 `projects/terrain_forest/src/App.cpp` 运行时程序化生成。
- 完整说明见 `assets/textures/ATTRIBUTION.md`。

## 截图

![terrain forest](../../docs/terrain_forest.png)

## 验证

- Debug / Release 运行通过（Khronos validation 无 VUID / Validation Error）：766 棵树、33.7 m 主峰、草地/天空纹理加载正常。
- `scene_template` 与 `terrain_forest` 实测 DLL 热重载成功（`App module reloaded (#1)`）。
- `--screenshot` 回读生成文档截图。

## 相关文件

- 场景源码：`projects/terrain_forest/src/App.cpp`
- 构建注册：`projects/terrain_forest/CMakeLists.txt`、`projects/projects.manifest`
- 天空生成脚本：`tools/generate_sky.py`
- 框架与完整 App API 文档：[`docs/framework.md`](../../docs/framework.md)
