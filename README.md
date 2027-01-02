# Kanouaya's L4D2 Skins

Left 4 Dead 2 原创武器模组与 Left4Neko (L4N) 插件皮肤发布仓库（作者：Kanouaya）。

从 **`v1.0.0`** 起，本仓库采用 **「统一特效平台 + 独立武器本体 VPK」** 分拆发布架构：
- **特效平台**（共享 `Kanouaya_Skin.dll` 及各武器 PBR / WASAPI 资源）与**武器本体 VPK** 分开发布、各自独立维护历史版本；
- 武器本体 `.vpk` 单独安装即可作为原生回退版本正常游玩；安装共享特效平台后即可解锁全部 D3D9 PBR、进化特效、瞄具切换、热成像、3D 抛壳、原版枪口火光与独立 WASAPI 音效。

## 模组与下载一览

| 模块 | 替换武器 / 用途 | 最新版本 | 前置依赖 | 源码 | 下载 |
| --- | --- | --- | --- | --- | --- |
| **[Kanouaya] Apex 进化皮肤特效平台** | 共享插件 + PBR / WASAPI 资源 | `v1.2.0` | Left4Neko (L4N) | [`plugin/`](./plugin) | [前往 Releases 下载](https://github.com/Kanouaya0304/Kanouaya-s-L4D2-Skin-/releases/tag/platform-v1.2.0) |
| **[Kanouaya] Apex 平行步枪 · 最高段位** | AK-47 本体 VPK | `v1.0.0` | 可独立运行；全特效需特效平台 | [`plugin/`](./plugin) | [前往 Releases 下载](https://github.com/Kanouaya0304/Kanouaya-s-L4D2-Skin-/releases/tag/flatline-v1.0.0) |
| **[Kanouaya] Apex R-99 · 派对终结者 / 击杀快乐** | 消音冲锋枪本体 VPK | `v1.0.0` | 可独立运行；全特效需特效平台 | [`plugin/`](./plugin) | [前往 Releases 下载](https://github.com/Kanouaya0304/Kanouaya-s-L4D2-Skin-/releases/tag/r99-v1.0.0) |

## 最近更新

### 特效平台 `v1.2.0`（2027-01-02）
- **平行步枪进化特效全面升级**：新增私有 D3D9 HDR + 实时曝光适应 + Bloom 管线，配合多级 Mip 电弧与双层尾焰烟羽贴图；四款皮肤（最高段位 / 散热器 / 重金属 / 过热）采用独立色板与暗场曲线（0/1 阶暗场自适应、2/3 阶稳态且满级稳态 `+15%`，亮场不变）。
- **MRT 硬件软粒子深度融合**：1P FP16 武器板输出线性深度，消除尾焰、辉光与电弧在枪身边缘的硬切穿模（不支持 MRT 的设备自动回退）。
- **共享平台模块化与冷启动解耦**：拆离武器注册表与独立运行态，R-99 枪口绘制支持独立冷启动，不再依赖平行步枪资源，完整保留 `v1.0.1` 模型归属隔离保护。

### 特效平台 `v1.0.1`（2026-12-31）
- **新增模型归属隔离保护**：按模型头签名实时校验当前挂载与手持武器，不再仅凭槽位或文件名触发接管。
- **单装 / 未装零干扰**：未装或只单装一把武器 VPK（以及同槽位使用原版 / 第三方皮肤）时，原版 AK-47 与消音冲锋枪的枪声、动作音、开镜姿势、击杀记分与第三人称完全不受影响。
- **菜单按挂载动态显示**：L4N「Kanouaya的皮肤」根菜单只展示当前实际挂载的武器入口，并安全拦截切枪复用实体与陈旧菜单回调。

### 统一平台初始发布 `v1.0.0`（2026-12-30）
- 拆分发布 **共享特效平台** 与 **平行步枪 · 最高段位 / R-99 · 派对终结者** 独立本体 VPK。
- 平行步枪新增原版枪口火光、3D PBR 抛壳与左手持枪优化；R-99 完整上线 24 根侧板联动、1x 数字化威胁热成像、Apex 双层随机进化音效、LYT 社区服击杀记分及队友第三人称同步。

---

## 快速安装（推荐先安装 Left4Neko / L4N 框架）

1. **退出游戏**，在 Steam 库中右键 **Left 4 Dead 2 → 管理 → 浏览本地文件**，打开游戏根目录（与 `left4dead2.exe` 同级）。
2. **安装共享特效平台（所有 Apex 进化皮肤共用这 1 份）**：
   - 从 [`platform-v1.2.0`](https://github.com/Kanouaya0304/Kanouaya-s-L4D2-Skin-/releases/tag/platform-v1.2.0) 下载 `Kanouaya_Apex_Skin_Platform_v1.2.0.zip` 并解压；
   - 将解压出的 `bin` 文件夹拖入游戏根目录合并覆盖（**不要拖进子目录 `left4dead2/` 里面**）。
3. **安装想要的武器本体 VPK（可单装，也可全装）**：
   - 从 [`flatline-v1.0.0`](https://github.com/Kanouaya0304/Kanouaya-s-L4D2-Skin-/releases/tag/flatline-v1.0.0) 下载 `kanouaya_flatline_toptier.vpk`，和/或从 [`r99-v1.0.0`](https://github.com/Kanouaya0304/Kanouaya-s-L4D2-Skin-/releases/tag/r99-v1.0.0) 下载 `kanouaya_r99_partystarter.vpk`；
   - 直接放入游戏目录的 `left4dead2\addons\` 文件夹中。
4. **进游戏启用**：
   - 启动游戏，在「附加组件」中勾选启用对应模组并停用同槽位其他武器替换；
   - 在 L4N 菜单打开 **「Kanouaya的皮肤」**，即可分别设置平行步枪与 R-99 的换色、瞄具、进化规则、亮度与音量。

> **升级提示**：如早期安装过单独命名的 `bin\neko\plugins\kanouaya_flatline.dll`、`flatline_evo.dll` 或 `flatline_toptier_ak47.vpk`，请先移出游戏目录以免重复加载；覆盖新版时无需改动个人 `.ini` 配置文件。

### 配置文件与日志
- 平行步枪配置：`left4dead2\neko\kanouaya_flatline.ini`
- R-99 配置：`left4dead2\neko\kanouaya_r99.ini`
- 统一诊断日志：`left4dead2\neko\kanouaya_skin.log`

---

## 武器特性简介

### [Kanouaya] Apex 平行步枪 · 最高段位（AK-47，`v1.0.0`）

![Apex Flatline Top Tier Cover](./assets/flatline_toptier_cover.jpg)

- **四款换色 + 随机换色**：内置 **最高段位 / 散热器 / 重金属 / 过热**，自动记住选择，本机视角下同款队友武器与地面掉落同步换色。
- **进化特效、HDR/Bloom 与硬件软粒子（`v1.2.0` 升级）**：0–3 阶击杀进化电流/尾焰特效与散热片机械展开，新增私有 D3D9 HDR 曝光适应、Bloom 与 MRT 硬件软粒子融合，积分、满阶特效与亮度均可在 L4N 菜单调节。
- **枪口火光、3D 抛壳与持枪优化（`v1.0.0` 新增）**：按 Apex 原版 `wpn_muzzleflash_assault_FP` 算子还原步枪枪口火光，保留原版 3D 突击步枪 PBR 弹壳抛壳，并优化第一人称左手持枪贴合度（兼容原版及细手角色）。
- **瞄具、动作与音频**：机瞄 / 1x 红点 / 2x 格斗家切换（默认 `Mouse5` 开镜、`Mouse4` 切镜）、跑步/下蹲/滑铲持枪动画、实时弹药显示、独立 WASAPI 枪声/进化音效与 Apex 武器 HUD 图标。

### [Kanouaya] Apex R-99 · 派对终结者 / 击杀快乐（消音冲锋枪，`v1.0.0`）

![Apex R-99 Party Starter Cover](./assets/r99_partystarter_cover.jpg)

- **双反应皮肤 + 随机换色**：内置 **派对终结者** 与换色 **击杀快乐**，支持本机队友第三人称与地面掉落同步换色及终阶流光。
- **24 根机械侧板与故障特效**：完整还原 0–3 阶侧板机械联动动画、击杀故障流光特效与实时 3D 弹药计数屏。
- **三款瞄具含 1x 数字化威胁热成像**：支持机瞄 / 1x 经典红点 / 1x 数字化威胁即时切换，热成像高亮可在菜单自由选择「全部感染者 / 仅特感与 Boss / 关闭」。
- **原版 9mm 抛壳与四层枪口火光**：还原 Apex 原版 3D 9mm 弹壳抛壳、四层 SMG 枪口火光（含枪口烟雾与微粒火星）、独立 WASAPI 枪声/进化/动作音效与 Apex 武器 HUD 图标。

---

## 开源源码

- 统一插件 C11 源码、Direct3D 9 HLSL 着色器、单元测试与构建脚本位于 **[`plugin/`](./plugin)**（详见 [plugin/README.md](./plugin/README.md)）。
- 为保持仓库轻量与版权清晰，由原版游戏素材生成的二进制数据头及大体积资源包未纳入 Git 历史，请直接从 [Releases](https://github.com/Kanouaya0304/Kanouaya-s-L4D2-Skin-/releases) 获取完整发行包。

## 开源协议与版权声明

- 本仓库中由作者原创的插件代码、配置与构建脚本依据 [`LICENSE`](./LICENSE)（GNU AGPLv3）开源发布。
- 《Apex 英雄》（Apex Legends）与《求生之路 2》（Left 4 Dead 2）相关的原版模型、贴图、动作与音效等游戏资产版权分别归 **EA / Respawn Entertainment** 与 **Valve Corporation** 所有。本项目为非商业同人模组，仅供玩家交流与技术学习，严禁用于任何商业用途。
