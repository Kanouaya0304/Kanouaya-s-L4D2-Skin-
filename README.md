# Kanouaya's L4D2 Skins

Left 4 Dead 2 原创武器模组与 Left4Neko (L4N) 插件皮肤发布仓库（作者：Kanouaya）。

本仓库采用 **「共享特效平台 + 武器本体 VPK」** 分拆发布架构：
- **武器本体 VPK** 可单独安装，作为原生回退版本正常游玩；
- **共享特效平台**（所有 Apex 进化皮肤共用同一份 `Kanouaya_Skin.dll`）安装后即可解锁全部 D3D9 PBR、击杀进化特效、瞄具切换、热成像、3D 抛壳、原版枪口火光与独立 WASAPI 音效。

---

## 下载中心（点击直链直接下载，无需翻找 Releases）

### ① 共享特效平台（推荐必装 · 全系列共用 1 份）

> 需要前置框架 **Left4Neko (L4N)**。支持单装任意一把武器 VPK，未安装的槽位不受任何影响。

| 模块 | 最新版本 | 体积 | 直接下载 | 更新说明与校验 |
| --- | --- | --- | --- | --- |
| **[Kanouaya] Apex 进化皮肤特效平台** | `v1.0.1` | 129 MB | **[点击下载 ZIP](https://github.com/Kanouaya0304/Kanouaya-s-L4D2-Skin-/releases/download/platform-v1.0.1/Kanouaya_Apex_Skin_Platform_v1.0.1.zip)** | [查看 v1.0.1 说明](https://github.com/Kanouaya0304/Kanouaya-s-L4D2-Skin-/releases/tag/platform-v1.0.1) · [SHA-256](https://github.com/Kanouaya0304/Kanouaya-s-L4D2-Skin-/releases/download/platform-v1.0.1/Kanouaya_Apex_Skin_Platform_v1.0.1.zip.sha256) |

### ② 武器本体 VPK（按枪械分类 · 可单装或全装）

| 分类 / 替换槽位 | 皮肤名称 | 最新版本 | 体积 | 直接下载 | 版本详情 |
| --- | --- | --- | --- | --- | --- |
| **突击步枪** · AK-47 | **Apex 平行步枪 · 最高段位**（含 4 款换色） | `v1.0.0` | 43.3 MB | **[点击下载 VPK](https://github.com/Kanouaya0304/Kanouaya-s-L4D2-Skin-/releases/download/flatline-v1.0.0/kanouaya_flatline_toptier.vpk)** | [查看详情](https://github.com/Kanouaya0304/Kanouaya-s-L4D2-Skin-/releases/tag/flatline-v1.0.0) · [SHA-256](https://github.com/Kanouaya0304/Kanouaya-s-L4D2-Skin-/releases/download/flatline-v1.0.0/kanouaya_flatline_toptier.vpk.sha256) |
| **冲锋枪** · 消音 SMG | **Apex R-99 · 派对终结者 / 击杀快乐** | `v1.0.0` | 34.0 MB | **[点击下载 VPK](https://github.com/Kanouaya0304/Kanouaya-s-L4D2-Skin-/releases/download/r99-v1.0.0/kanouaya_r99_partystarter.vpk)** | [查看详情](https://github.com/Kanouaya0304/Kanouaya-s-L4D2-Skin-/releases/tag/r99-v1.0.0) · [SHA-256](https://github.com/Kanouaya0304/Kanouaya-s-L4D2-Skin-/releases/download/r99-v1.0.0/kanouaya_r99_partystarter.vpk.sha256) |

<details>
<summary>历史版本与 Releases 命名说明（点击展开）</summary>

所有历史版本均保留在 [Releases 列表](https://github.com/Kanouaya0304/Kanouaya-s-L4D2-Skin-/releases) 中，并按前缀区分：
- `[特效平台]`：当前最新共享特效平台（标注为 `Latest`）
- `[武器本体 · 枪械分类]`：各武器独立 VPK 发行包
- `[旧版归档]`：已被新版替代的历史版本，仅作回退留档

</details>

---

## 快速安装

1. **退出游戏**，在 Steam 库中右键 **Left 4 Dead 2 → 管理 → 浏览本地文件**，打开游戏根目录（与 `left4dead2.exe` 同级）。
2. **安装共享特效平台（全系列共用这 1 份）**：
   - 下载上方最新 `Kanouaya_Apex_Skin_Platform_v1.0.1.zip` 并解压；
   - 将解压出的 `bin` 文件夹拖入游戏根目录合并覆盖（**不要拖进子目录 `left4dead2/` 里面**）。
3. **安装想要的武器本体 VPK（可单装，也可全装）**：
   - 下载上方对应的 `.vpk` 文件，放入游戏目录的 `left4dead2\addons\` 文件夹中。
4. **进游戏启用**：
   - 启动游戏，在「附加组件」中勾选启用对应模组并停用同槽位其他武器替换；
   - 在 L4N 菜单打开 **「Kanouaya的皮肤」**，即可分别设置已安装武器的换色、瞄具、进化规则、亮度与音量。

> **升级提示**：如早期安装过单独命名的 `bin\neko\plugins\kanouaya_flatline.dll`、`flatline_evo.dll` 或 `flatline_toptier_ak47.vpk`，请先移出游戏目录以免重复加载；覆盖新版时无需改动个人 `.ini` 配置文件。

### 配置文件与日志
- 平行步枪配置：`left4dead2\neko\kanouaya_flatline.ini`
- R-99 配置：`left4dead2\neko\kanouaya_r99.ini`
- 统一诊断日志：`left4dead2\neko\kanouaya_skin.log`

---

## 武器特性简介

### Apex 平行步枪 · 最高段位（AK-47，`v1.0.0`）

![Apex Flatline Top Tier Cover](./assets/flatline_toptier_cover.jpg)

- **四款换色 + 随机换色**：内置 **最高段位 / 散热器 / 重金属 / 过热**，自动记住选择，本机视角下同款队友武器与地面掉落同步换色。
- **进化特效与散热片动画**：0–3 阶击杀进化电流/尾焰特效与散热片机械展开，积分、满阶特效与亮度均可在 L4N 菜单调节。
- **枪口火光、3D 抛壳与持枪优化**：按 Apex 原版 `wpn_muzzleflash_assault_FP` 算子还原步枪枪口火光，保留原版 3D 突击步枪 PBR 弹壳抛壳，并优化第一人称左手持枪贴合度（兼容原版及细手角色）。
- **瞄具、动作与音频**：机瞄 / 1x 红点 / 2x 格斗家切换（默认 `Mouse5` 开镜、`Mouse4` 切镜）、跑步/下蹲/滑铲持枪动画、实时弹药显示、独立 WASAPI 枪声/进化音效与 Apex 武器 HUD 图标。

### Apex R-99 · 派对终结者 / 击杀快乐（消音冲锋枪，`v1.0.0`）

![Apex R-99 Party Starter Cover](./assets/r99_partystarter_cover.jpg)

- **双反应皮肤 + 随机换色**：内置 **派对终结者** 与换色 **击杀快乐**，支持本机队友第三人称与地面掉落同步换色及终阶流光。
- **24 根机械侧板与故障特效**：完整还原 0–3 阶侧板机械联动动画、击杀故障流光特效与实时 3D 弹药计数屏。
- **三款瞄具含 1x 数字化威胁热成像**：支持机瞄 / 1x 经典红点 / 1x 数字化威胁即时切换，热成像高亮可在菜单自由选择「全部感染者 / 仅特感与 Boss / 关闭」。
- **原版 9mm 抛壳与四层枪口火光**：还原 Apex 原版 3D 9mm 弹壳抛壳、四层 SMG 枪口火光（含枪口烟雾与微粒火星）、独立 WASAPI 枪声/进化/动作音效与 Apex 武器 HUD 图标。

---

## 开源源码

- 统一插件 C11 源码、Direct3D 9 HLSL 着色器、单元测试与构建脚本位于 **[`plugin/`](./plugin)**（详见 [plugin/README.md](./plugin/README.md)）。
- 为保持仓库轻量与版权清晰，由原版游戏素材生成的二进制数据头及大体积资源包未纳入 Git 历史，请直接通过上方下载中心获取完整发行包。

## 开源协议与版权声明

- 本仓库中由作者原创的插件代码、配置与构建脚本依据 [`LICENSE`](./LICENSE)（GNU AGPLv3）开源发布。
- 《Apex 英雄》（Apex Legends）与《求生之路 2》（Left 4 Dead 2）相关的原版模型、贴图、动作与音效等游戏资产版权分别归 **EA / Respawn Entertainment** 与 **Valve Corporation** 所有。本项目为非商业同人模组，仅供玩家交流与技术学习，严禁用于任何商业用途。
