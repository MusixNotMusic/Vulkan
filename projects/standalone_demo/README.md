# StandaloneDemo（独立 exe 示例）

`StandaloneDemo.exe` 是不经过 DLL、直接链接 `engine_core` 的内置场景可执行示例：与 `scene_template` 类似地绘制一个旋转的地球纹理方块、星空背景与 HUD，用来演示独立 exe 形态的项目结构与 `AppEntryPoints` 用法。

## 运行

```powershell
# 直接运行（需已构建）
.\build\debug\bin\StandaloneDemo.exe

# 冒烟测试 / 截图
.\build\debug\bin\StandaloneDemo.exe --frames 60 --vsync off --screenshot standalone.tga
```

`StandaloneDemo.exe` 不在 `projects/projects.manifest` 中，不使用 `--project`；直接双击或命令行运行即可。

## 操作

| 输入 | 功能 |
| --- | --- |
| 鼠标左键拖拽 | 环绕方块旋转 |
| 滚轮 | 缩放 |
| `Space` | 暂停 / 继续旋转动画 |
| `Esc` | 退出 |

## 实现要点

- 入口在 `projects/standalone_demo/main.cpp`：定义 `appInfo` / `appInit` / `appFrame` / `appShutdown` 并组装为 `fw::AppEntryPoints`，通过 `EngineOptions::builtinApp` 交给 `Engine`，不经过 `HotModule` / DLL。
- 场景构建旋转地球方块（`textures/2k_earth_daymap.jpg`）、星空（`textures/2k_stars_milky_way.jpg`）、基础光照、HUD 标题/状态/操作 overlay。
- 修改后需要重新编译 `StandaloneDemo.exe`；`F6`（重载 DLL）对其不生效。
- 适合作为需要自定义渲染管线/入口的程序起点；也可以只使用底层 `VulkanContext`、`Window`、`TextureCache` 等类自行管理管线。详见 [`docs/framework.md`](../../docs/framework.md#新增一个独立-exe-项目)。

## 截图

![standalone demo](../../docs/standalone.png)

## 相关文件

- 入口源码：`projects/standalone_demo/main.cpp`
- 构建：`projects/standalone_demo/CMakeLists.txt`
- 框架与完整 App API 文档：[`docs/framework.md`](../../docs/framework.md)
