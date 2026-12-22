# 场景模板（Scene Template）

`scene_template` 是第二个可热重载示例场景，也是新增项目时的最小模板：一个旋转的地球纹理方块，演示 `fwAppInfo` / `fwAppInit` / `fwAppFrame` / `fwAppShutdown` 四个导出接口与 `--project` 项目切换。

## 启动与操作

```powershell
# 热重载开发
.\dev.cmd -Project scene_template

# 直接运行
.\build\debug\bin\VulkanFramework.exe --project scene_template

# 冒烟测试 / 截图
.\build\debug\bin\VulkanFramework.exe --project scene_template --frames 60 --vsync off --screenshot scene_template.tga
```

| 输入 | 功能 |
| --- | --- |
| 鼠标左键拖拽 | 环绕方块旋转（`yaw` / `pitch`） |
| 滚轮 | 缩放（2.2 - 10） |
| `Space` | 暂停 / 继续旋转动画 |
| `Esc` | 退出 |
| `F5` / `F6` | 重编译 Shader / 重载场景 DLL |

## 实现要点

- 程序化构建一个带法线、颜色、UV 的立方体（6 个面），绕 Y 轴旋转并带轻微 X 轴摆动。
- 贴图使用 `textures/2k_earth_daymap.jpg`（sRGB）与 `textures/2k_stars_milky_way.jpg` 星空背景。
- 使用基础 Blinn-Phong 光照、HUD 标题/状态/操作提示 overlay，演示 `fw::FrameOutput` 的 mesh、sky、相机、光照与 overlay 输出。
- 不修改引擎，仅通过 `projects/projects.manifest` 注册与 `fw_add_scene_project(scene_template src/App.cpp)` 编译为 `scene_template.dll`。
- 源码同时可直接作为“新增一个场景项目”的起点，详见 [`docs/framework.md`](../../docs/framework.md#新增一个场景项目)。

## 截图

![scene template](../../docs/scene_template.png)

## 相关文件

- 场景源码：`projects/scene_template/src/App.cpp`
- 构建注册：`projects/scene_template/CMakeLists.txt`、`projects/projects.manifest`
- 框架与完整 App API 文档：[`docs/framework.md`](../../docs/framework.md)
