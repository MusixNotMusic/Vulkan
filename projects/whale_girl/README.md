# 鲸鱼女孩 PBR 渲染演示（Whale Girl PBR Stage）

`whale_girl`：加载开源项目导出的鲸鱼女孩（大肥鱼 v2）蒙皮模型与 PBR 贴图，在 CPU 上做线性混合蒙皮，配合 Cook-Torrance GGX PBR、棋盘舞台、柔和接触阴影与可选骨架叠加层实时渲染。

## 启动与操作

```powershell
# 热重载开发
.\dev.cmd -Project whale_girl

# 直接运行
.\build\debug\bin\VulkanFramework.exe --project whale_girl

# 冒烟测试 / 截图
.\build\debug\bin\VulkanFramework.exe --project whale_girl --frames 60 --vsync off --screenshot whale.tga
```

| 输入 | 功能 |
| --- | --- |
| 鼠标左键拖拽 | 环绕角色 |
| 滚轮 | 缩放（1.15 - 12 m） |
| `1` | 动作 `FISH2_posetest_jog`（24 fps 骨骼动画） |
| `2` | 待机 Idle（默认：原地站立 + 程序化呼吸、摆尾、发丝摆动） |
| `3` | 绑定姿势 Rest（A-pose，便于查看骨架） |
| `K` | 显示 / 隐藏骨架叠加层与骨骼标签（默认隐藏） |
| `Space` | 暂停 / 继续动画 |
| `4` - `7` | 晴日 / 柔光 / 逆光 / 夕照 光照预设 |
| 方向键 `↑` `↓` / `←` `→` | 调整太阳仰角 / 方位角 |
| `[` / `]` | 降低 / 提高曝光 |
| `O` | 自动环绕开/关 |
| `R` | 重置相机、动作、预设与骨架显示 |

调试环境变量：`WG_MODE`（0 jog / 1 idle / 2 rest）、`WG_SKEL`（1 显示骨架）、`WG_PRESET`（0..3 光照预设）、`WG_YAW`、`WG_PITCH`、`WG_DIST`、`WG_TIME`、`WG_PAUSE`。

## 模型与动画

- 模型来自开源仓库 [azwosile/DeepSeek-whale-girl-3D](https://github.com/azwosile/DeepSeek-whale-girl-3D)（CC BY-NC-SA 4.0，仅限非商用）：由 `FISH2_rig_r002.blend` 导出 8 个蒙皮子网格（**151,217 三角形、63 根骨骼、每顶点 4 权重**）与 `FISH2_posetest_jog` 动作的 **228 帧（24 fps）** 采样，见 `tools/export_whale_girl_model.py`。
- **CPU 线性混合蒙皮**：每帧计算约 155k 渲染顶点的蒙皮变换。
- **动作模式**：
  - `1` 播放 `FISH2_posetest_jog`（24 fps）；
  - `2` **待机 Idle（默认）**：原地站立，脚不离开地面，叠加程序化呼吸 / 摆尾 / 发丝摆动；
  - `3` 绑定姿势 A-pose。
- **骨架叠加**：`K` 显示/隐藏 63 根骨骼（按部位着色：脊柱青、手臂绿、腿琥珀、发丝粉、鱼尾紫）与 8 个骨骼文字标签（头/胸/腰/双手/双脚/鱼尾）；叠加层使用无深度测试混合管线，可透视角色单独观察。

## 光照与舞台

- **标准光照（不做体积渲染）**：场景关闭体积云（`cloud.enabled = 0`，不加载 WDAS 云体积）；使用普通平行光太阳（`lightPosition` 位于相机 + 太阳方向 × 500 km）+ 半球环境光（天空顶光 + 棋盘地面反弹光，随太阳仰角变暖）+ ACES 色调映射；背景为程序化 equirect 渐变天空（`sky.frag`，`skyTint` 随日落转暖），脚下有随风向偏移的柔和椭圆接触阴影，模型正常落地站立。
- **棋盘舞台**：单 quad 平面 + 512² 程序化棋盘 PBR 贴图对（2×2 格，0.35 m/格，UV 平铺至 240 m，mip 链自动消摩尔纹），浅灰/深灰蓝两色格带不同粗糙度（0.62 / 0.52）；平面走 `MATERIAL_PBR` 管线，与角色共享同一套 GGX 光照。
- **PBR**：`MATERIAL_PBR` 管线使用 GGX 法线分布 + Smith 几何项 + Schlick 菲涅尔的金属度-粗糙度模型；基础贴图（sRGB 反照率 + A 通道粗糙度）与辅助贴图（切线空间法线 + A 通道金属度）通过 `attachAuxTexture` 绑定到同一个 set 1 描述符集；法线贴图用屏幕导数构造 cotangent frame（顶点不含切线）；太阳辐射与体积云共用 `SUN_ENERGY = 12.5` 与 ACES。
- **光照预设**：`4`-`7` 晴日 / 柔光 / 逆光 / 夕照（调整太阳仰角、方位角、曝光、环境光与天空色偏），方向键微调太阳，`[` `]` 调整曝光。

## 性能

Release、1280×800、GTX 1650、关闭 VSync 实测约 **163 FPS**（600 帧 ≈ 3.7 s）。

## 资源与许可

- `assets/whale_girl/fish2.model` — 由 `大肥鱼第二版/装配/FISH2_rig_r002.blend` 导出的蒙皮网格、63 骨骼与 228 帧 `FISH2_posetest_jog` 动作采样（`tools/export_whale_girl_model.py`）。
- `assets/whale_girl/whale_{body,outfit,parts}_{base,aux}.png` — 由 `FISH2_body_tex_f004.png` 及 `大肥鱼第二版/生成模型/` 的 Tripo PBR 贴图组经 `tools/pack_whale_girl_textures.py` 降采样到 2048² 并打包为 `base`（sRGB 反照率 + 粗糙度 A）/ `aux`（法线 + 金属度 A）。
- `assets/whale_girl/{checker_base,checker_aux,shadow_blob,studio_sky}.png` — 棋盘舞台的程序化背景资源，由 `tools/generate_whale_girl_backdrop.py` 生成（CC0，无第三方素材）。
- **许可**：角色图像、模型、贴图与 Blender 工程采用 **CC BY-NC-SA 4.0**（仅限非商用，相同方式共享；源仓库代码为 MIT）；改编后的模型/贴图按相同许可分发，详见 `assets/whale_girl/ATTRIBUTION.md`。项目名称不代表 DeepSeek、Tripo 或 Blender 官方背书。`whale_girl` 的 HUD 内也会显示署名。

## 截图

![whale girl](../../docs/whale_girl.png)

| 站立待机 | 近景特写 | 骨架叠加 |
| --- | --- | --- |
| ![standing](../../docs/showcase_standing.jpg) | ![closeup](../../docs/showcase_closeup.jpg) | ![skeleton](../../docs/showcase_skeleton.jpg) |

| 夕照预设 | 逆光预设 |
| --- | --- |
| ![dusk](../../docs/showcase_dusk.jpg) | ![backlit](../../docs/showcase_backlit.jpg) |

## 验证

- Debug / Release 运行通过（Khronos validation 无 VUID 错误）：
  - `fish2.model` 加载 151,217 tris / 63 骨骼 / 228 帧动作；三组 PBR 贴图对（2048²，sRGB base + linear aux）与棋盘贴图对经 `attachAuxTexture` 绑定；场景关闭体积云，背景改用程序化渐变天空。
  - 棋盘地面 240 m（0.35 m 格，PBR GGX 受光，mip 链无摩尔纹）正常；角色脚底落地（Rest/Idle 无下沉/漂浮）、椭圆接触阴影随太阳方向拉伸并随低太阳减弱；`skyTint` 使夕照预设呈现暖橙/紫灰天空（对 `solar_system` / `terrain_forest` 的默认 `1,1,1` 无影响，已回归截图确认）。
  - 动作（`FISH2_posetest_jog` 多时刻截图）、待机（默认：程序化摆尾/发丝/呼吸）、绑定姿势切换正常；CPU 蒙皮无撕裂、裙摆/鞋/发饰随骨骼正确变形；骨架叠加（63 骨骼 + 8 标签，默认隐藏）与 `K`/`Space` 开关正常。
  - PBR：GGX 漫反射/镜面高光、法线贴图、粗糙度/金属度通道、半球环境光（天空顶光 + 棋盘反弹光）与 4 个光照预设截图验证。
  - Release 1280×800、关闭 VSync、GTX 1650：600 帧约 163 FPS（3.7 s）。
  - `--screenshot` 回读路径验证。

## 相关文件

- 场景源码：`projects/whale_girl/src/App.cpp`
- 资源与导出/打包脚本：`assets/whale_girl/`、`tools/export_whale_girl_model.py`、`tools/pack_whale_girl_textures.py`、`tools/generate_whale_girl_backdrop.py`
- 着色器：`shaders/scene.frag`（`MATERIAL_PBR` 分支）
- 框架与完整 App API 文档：[`docs/framework.md`](../../docs/framework.md)
