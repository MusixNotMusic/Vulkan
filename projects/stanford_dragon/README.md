# Stanford Dragon — PBR BRDF / BTDF / BSSRDF 渲染

新增场景项目 `stanford_dragon`，用斯坦福龙模型展示 PBR 中的 **BRDF（双向反射分布函数）**、**BTDF（双向透射分布函数）** 与 **BSSRDF（次表面散射分布函数）** 三套能量分支，并支持单独查看或组合渲染。

## 启动方式

```powershell
# 热重载开发
.\dev.cmd -Project stanford_dragon

# 直接运行
.\build\debug\bin\VulkanFramework.exe --project stanford_dragon

# 冒烟截图（BRDF / BTDF / 组合 / 逆光）
.\build\debug\bin\VulkanFramework.exe --project stanford_dragon --frames 12 --screenshot dragon.tga
```

环境变量（方便截图回归）：

| 变量 | 含义 |
| --- | --- |
| `DRG_MODE` | `0` = BRDF only，`1` = BTDF only，`2` = BRDF + BTDF（默认），`3` = BSSRDF 次表面散射 |
| `DRG_PRESET` | 材质预设：`0` 琥珀玻璃 / `1` 澄澈水晶 / `2` 霜玉 / `3` 寒冰 |
| `DRG_LIGHT` | 光照预设：`0` 柔光棚拍 / `1` 逆光透射 / `2` 冷调侧光 |
| `DRG_YAW` / `DRG_PITCH` / `DRG_DIST` | 环绕相机角度与距离 |
| `DRG_EXPO` | 曝光 |

## 操作

- `1`：BRDF only（不透明 GGX 反射：漫反射 + 高光 + 环境反射）
- `2`：BTDF only（只显示折射透射项）
- `3`：BRDF + BTDF（介质：Fresnel 反射 + 折射透射，默认）
- `S`：BSSRDF 次表面散射（BRDF 表面高光 + 次表面扩散/前向透射）
- `4`–`7`：材质预设 琥珀玻璃 / 澄澈水晶 / 霜玉 / 寒冰（在 BSSRDF 模式下分别表现为琥珀蜡质 / 透光水晶 / 青玉 / 寒冰）
- `T`：光照预设 柔光棚拍 / 逆光透射 / 冷调侧光
- 方向键：调整太阳仰角 / 方位角
- `[` `]`：曝光
- 鼠标拖拽：环绕；滚轮：缩放；`O` 自动环绕；`R` 重置

## 模型与资源

模型来自 Khronos glTF Sample Assets 的 `DragonAttenuation`（Stanford Graphics Library + CC0），由 `tools/import_stanford_dragon.py` 离线转换：

- `assets/stanford_dragon/dragon.model`：`DRG1` 格式，76,809 顶点 / 91,216 三角形（位置、法线、UV、uint32 索引）
- `assets/stanford_dragon/dragon_base.png`：1024² RGBA，RGB 为暖白瓷质表面反照率，A 为厚度贴图（原 `KHR_materials_volume` thickness texture）
- `assets/stanford_dragon/dragon_aux.png`：平面切线空间法线 + metallic=0
- `assets/stanford_dragon/stage_checker_base.png` / `stage_checker_aux.png`：棋盘舞台地面 PBR 纹理
- `assets/stanford_dragon/stage_sky.png`：1024×512 棚拍 equirect 天空
- `assets/stanford_dragon/shadow_blob.png`：柔和接触阴影 alpha
- 署名与修改说明：`assets/stanford_dragon/ATTRIBUTION.md`

## 引擎能力：BRDF + BTDF 透射 PBR

`FW_APP_ABI_VERSION` 升级到 7，`MeshDraw` / `ScenePushConstants` 新增透射相关参数（push constant 仍为 124 字节 ≤ 128 保证下限）：

- 新材质标志：
  - `MATERIAL_PBR_TRANSMISSIVE`：透射型 PBR 材质
  - `MATERIAL_PBR_BTDF_ONLY`：仅输出 BTDF 透射项，用于单独检视透射分支
  - `MATERIAL_PBR_BSSRDF`：次表面散射材质，复用透射材质输入（基础贴图 RGB 表面反照率、A 厚度贴图、标量 roughness、`baseColor.rgb` 散射颜色、`transmission` 散射强度、`attenuationDistance` 扩散/吸收长度、`thicknessScale` 厚度缩放、`ior` 介电 Fresnel）
- 新 `MeshDraw` 字段：`transmission`、`ior`、`thicknessScale`、`attenuationDistance`、`dispersion`、`transmissionRoughness`
- 对透射材质：基础贴图 RGB 为表面反照率（sRGB），A 为厚度贴图；`roughness` 为标量；辅助贴图仍为切线空间法线 + metallic；`baseColor.rgb` 作为体积衰减颜色，`baseColor.a` 不参与透射计算。

### `shaders/scene.frag` 实现

- **BRDF 反射分支**：沿用 Cook-Torrance GGX 法线分布、Smith 几何项、Schlick Fresnel 与直接光/半球环境光；透射材质使用介质 F0 与反射环境（从相机位置向反射方向追踪舞台环境/地面）。
- **BTDF 透射分支**：
  - `refract()` 按 `-viewDir`、朝向视线的表面法线与 `1/IOR` 计算折射方向；发生全反射时回退为反射方向
  - 色散：对 R/G/B 使用 `ior * (1 - dispersion)` / `ior` / `ior * (1 + dispersion)` 分别折射，再取三个环境采样通道合成
  - 透射粗糙度：将折射方向向入射方向混合 `roughness * transmissionRoughness`，模拟磨砂玻璃/霜玉的模糊透视
  - 体积衰减：`sigma = -log(attenuationColor) / attenuationDistance`，按 `exp(-sigma * thicknessMap * thicknessScale)` 计算 Beer-Lambert 透射率，薄处明亮、厚处呈深琥珀/橙色
  - 能量分配：`(1 - Fresnel(n·v)) * transmission` 进入透射，透射材质漫反射按 `(1 - transmission)` 衰减
  - 逆光直接透射：按 `backLight = max(dot(-N, L), 0)` 近似太阳从背后穿透体积的暖色辉光（逆光预设主要展示此项）
- **BSSRDF 次表面散射分支**（`MATERIAL_PBR_BSSRDF`）：
  - 标准漫反射被关闭，替换为 wrapped multi-scattering 漫射：`wrapDot = clamp((N·L + 0.55) / 1.55, 0, 1)` 让光绕过明暗交界线，避免硬 Lambert 暗部
  - 多重散射反照率增益 `multiScatterAlbedo = scatterColor / max(1 - 0.60 * scatterColor, 0.05)`，模拟内部多次散射的增亮与饱和
  - 厚度相关吸收：`sigma = -log(scatterColor) / attenuationDistance`，按 `thicknessMap * thicknessScale` 计算 `thinTrans = exp(-sigma * thickness * 0.50)`，薄处（角、爪、鳍）更透亮，厚处（躯干）呈更深颜色
  - 前向/逆光透射：`Nface` 判断背光 `backLight = max(-Nface·L, 0)`，路径长度 `thickness / max(backLight * 0.85 + 0.15, 0.15)` 做 Beer-Lambert 衰减，再乘以视角对齐因子 `dot(viewDir, -lightDir)`，产生背光时的暖色内部辉光与透亮边缘
  - 环境浴：半球环境光进入体积后再按散射颜色/厚度射出，避免背光面纯黑
  - 能量与高光：透射/散射部分乘以 `(1 - Fresnel(n·v))`；GGX 表面直接高光、法线贴图与舞台环境反射仍保留
  - 漫射归一化与次级散射能量缩放避免过曝；逆光预设可明显看到暖橙色透亮边缘，霜玉预设呈柔和青绿色蜡状散射
- **舞台环境**：`studioEnvironment()` 程序化棚拍天空 + 两个柔光箱高光；`traceStageEnvironment()` 对向下射线解析求交 `y=0` 棋盘地面并返回匹配舞台的棋盘颜色，使折射/反射中能真实看到地面扭曲与色散。
- 无云的普通不透明 PBR 场景（如 `whale_girl`）继续走原 BRDF 管线，行为不变。

## 视觉验证

已生成并检查对比图：

| 默认：BRDF + BTDF 琥珀玻璃 | BRDF only（不透明瓷白） | 逆光透射 | BSSRDF 次表面散射 |
| --- | --- | --- | --- |
| ![stanford dragon](../../docs/stanford_dragon.png) | ![stanford dragon BRDF](../../docs/stanford_dragon_brdf.png) | ![stanford dragon backlit](../../docs/stanford_dragon_backlit.png) | ![stanford dragon BSSRDF](../../docs/stanford_dragon_bssrdf.png) |

- **组合（默认）**：琥珀玻璃龙，薄处亮金、厚处深橙，身体内部可见折射后的地面与高光，带色散边缘
- **BRDF only**：暖白瓷质不透明龙，GGX 高光与阴影层次清晰
- **BTDF only**：仅透射项，验证折射/体积衰减/色散独立效果
- **逆光透射**：太阳位于龙后方，画面出现明显暖色逆光辉光与透亮边缘
- **BSSRDF（`S` / `DRG_MODE=3`）**：琥珀预设呈蜡质蜂蜜状柔和漫射与内部暖橙透光，薄处更亮、厚处更深；霜玉预设呈青绿色玉石状散射；逆光预设下边缘明显透亮发光
- 截图：`docs/stanford_dragon.png`、`docs/stanford_dragon_brdf.png`、`docs/stanford_dragon_backlit.png`、`docs/stanford_dragon_bssrdf.png`

所有模式在 Validation Layer 开启下运行，退出码 0，无 ERR/VUID。

## 性能与验证记录

- Debug / Release 构建通过（`/W4` 无警告）。
- Khronos validation 下全部模式（BRDF / BTDF / 组合 / 逆光 / BSSRDF）运行成功，退出码 0，无 VUID / Validation Error。
- `--screenshot` 回读生成上述 4 张截图；`DRG_MODE` / `DRG_PRESET` / `DRG_LIGHT` / `DRG_YAW` / `DRG_PITCH` / `DRG_DIST` / `DRG_EXPO` 环境变量可脚本化复现。

## 相关文件

- 场景源码：`projects/stanford_dragon/src/App.cpp`
- 着色器：`shaders/scene.frag`（`MATERIAL_PBR_TRANSMISSIVE` / `MATERIAL_PBR_BTDF_ONLY` / `MATERIAL_PBR_BSSRDF`）
- 资源与脚本：`assets/stanford_dragon/`、`tools/import_stanford_dragon.py`
- 框架与完整 App API 文档：[`docs/framework.md`](../../docs/framework.md)
