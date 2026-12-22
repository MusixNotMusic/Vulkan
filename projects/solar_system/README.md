# 太阳系模拟（Solar System）

默认场景项目 `solar_system`：以 Win32 + Vulkan 1.3 实时渲染太阳、八大行星、月球与土星环，带真实相对轨道周期、开普勒椭圆轨道、文字标注与解析软阴影。

## 启动与操作

```powershell
# 热重载开发（默认项目）
.\dev.cmd

# 直接运行
.\build\debug\bin\VulkanFramework.exe --project solar_system

# 冒烟测试 / 截图
.\build\debug\bin\VulkanFramework.exe --project solar_system --frames 180 --vsync off
```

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
| `F6` | 强制重新加载当前场景项目 DLL |

HUD 显示当前聚焦天体的真实数据；标题栏显示 App 名称、GPU、FPS、热重载次数。

## 特性

- Sun + 8 行星 + Moon；真实相对轨道周期、偏心率、轨道倾角、轴向倾角。
- **开普勒方程求解椭圆轨道**（牛顿迭代），不是简单圆周运动。
- 行星自转、土星环、地球云层（additive）、月球绕地。
- 在线纹理地图（2K：Sun / 八大行星 / 月球 / 土星环 / 银河星空），WIC 解码、sRGB 纹理 + GPU 生成 mipmap。
- **相机与对焦**：数字键或鼠标点击选星，相机平滑移动到目标附近并从向阳侧观察，避免太阳闯入近景；相机平滑跟随运动中的行星，近景自动锁紧跟踪避免拖影；拖拽环绕、滚轮缩放。
- **文字标注**：每个行星有中文 + 英文名称，3D 锚点投影到屏幕；每条轨道显示轨道名称（如水星轨道、土星轨道）；GDI 运行时栅格化 + 纹理缓存，支持中文与高 DPI；屏幕空间碰撞避让（标签互不覆盖、避开 HUD）；标签带柔和阴影，选中行星/轨道金色高亮；轨道在近距离自动淡出。
- **光照与阴影**：Blinn-Phong 漫反射/高光 + 相机补光 + 轮廓光 + 环境光；解析球体阴影（逐片元检测太阳方向射线是否被其他球体遮挡，`smoothstep` 生成日食/月食级柔和本影与半影，无 shadow map 分辨率限制）；土星环阴影（射线与环平面求交，按径向环带生成柔和条纹阴影投在土星表面）；4× MSAA + 深度遮挡。
- 天空球/星空 + 太阳辉光在 `sky.frag` 中完成；ACES tone mapping + 曝光控制。

## 尺度说明

为了画面可读性，本项目不是严格天文尺度：

- 行星半径比真实比例放大很多（否则全部是不可见的点）。
- 轨道距离压缩到 4.3 - 25.5 场景单位，太阳半径 1.85。
- 月球轨道距离/周期、行星自转速度均为可视化调整值。
- 轨道周期使用真实相对比例（水星 0.241 年、海王星 164.8 年），默认时间流速 **0.05 年/秒**；必要时用左右键加速。
- 阴影是按当前场景尺度计算的几何阴影，不是天文观测数据。

## 资源与许可

太阳系纹理位于 `assets/textures/`，来源 **Solar System Scope**（https://www.solarsystemscope.com/textures/）：

- 作者：INOVE / Solar System Scope
- 许可证：**CC BY 4.0**（https://creativecommons.org/licenses/by/4.0/）
- 完整文件列表与说明：`assets/textures/ATTRIBUTION.md`
- 重新下载：`.\tools\download_textures.ps1`

应用 HUD 内也会显示对应来源。

## 截图

![solar system](../../docs/screenshot.png)

| 地球与月球 | 土星与环阴影 |
| --- | --- |
| ![earth](../../docs/earth.png) | ![saturn](../../docs/saturn.png) |

## 验证

- Debug / Release 构建通过（`/W4` 无警告），Khronos validation 冒烟无 VUID / Validation Error。
- 4× MSAA、土星环阴影、行星近景、地球/月球、轨道标签均通过实际回读截图验证。
- Shader 自动重编译、编译失败回退与修复恢复；场景 DLL 自动热切换正常。
- 窗口缩放（MSAA resources + swapchain 重建）与 `--screenshot` 回读路径通过。

## 相关文件

- 场景源码：`projects/solar_system/src/App.cpp`
- 构建注册：`projects/solar_system/CMakeLists.txt`、`projects/projects.manifest`
- 共享着色器：`shaders/scene.vert`、`shaders/scene.frag`、`shaders/sky.vert`、`shaders/sky.frag`、`shaders/text.vert`、`shaders/text.frag`
- 框架与完整 App API 文档：[`docs/framework.md`](../../docs/framework.md)
