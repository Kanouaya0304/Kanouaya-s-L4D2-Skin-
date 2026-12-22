# Kanouaya's L4D2 Skins

Left 4 Dead 2 原创武器模组与插件皮肤发布仓库（作者：Kanouaya）。

## 模组一览

| 模组名称 | 替换武器 | 最新版本 | 前置依赖 | 源码 | 下载 |
| --- | --- | --- | --- | --- | --- |
| **[Kanouaya] Apex 平行步枪 · 最高段位** | AK-47 | `v0.1.3` | Left4Neko (L4N) | [`flatline/`](./flatline) | [前往 Releases 下载](https://github.com/Kanouaya0304/Kanouaya-s-L4D2-Skin-/releases/tag/flatline-v0.1.3) |

---

## [Kanouaya] Apex 平行步枪 · 最高段位（v0.1.3）

### 核心特性
- **独立 D3D9 3D 抛壳渲染（v0.1.3 新增）**：采用 Apex 原版 3D 突击步枪弹壳模型与官方 PBR 材质，按 Apex 参数抛壳并继承玩家三轴移动速度，关闭 L4D2 原生 2D 抛壳并修复下蹲侧倾射击抛壳方向。
- **四款换色 + 随机换色**：内置 **最高段位 / 散热器 / 重金属 / 过热** 四款皮肤并自动记住上次选择，本机视角下同款队友武器与地面掉落同步换色（不干扰其他玩家）。
- **进化机制与特效**：累计第 1、3、5 次达标升阶，第 2、4 次触发脉冲反馈；积分、满阶特效、音效、击杀反馈与外观均可在 L4N 菜单内自由调节。
- **开镜与瞄具切换**：默认 `Mouse5` 开镜、`Mouse4` 切换三款瞄具，键位可在菜单「瞄具」中自定义。
- **动作与手感细节**：
  - 静止/慢走平滑切下蹲持枪，跑步切下蹲以 Apex 原版滑铲动作无缝过渡（可在「杂项 → 下蹲持枪」开关）；
  - 连跳防抖与跳射枪口稳枪修复；
  - 检视时暂停跑步、下蹲、滑铲与移动摆动并在结束后恢复，推击可即时打断检视动作与音效；
  - 右侧武器栏替换为 `256×64` Apex 原版平行步枪 HUD 图标；
  - 轻量化 PBR 材质包（70.9 MB）与 D3D9 渲染性能优化。

### 开源源码
- 插件 C11 源码、Direct3D 9 HLSL 着色器、第三人称 `.vmt` 材质定义、单元测试与构建脚本位于 **[`flatline/`](./flatline)**（详见 [flatline/README.md](./flatline/README.md)）。
- 为保持仓库轻量与版权清晰，由原版游戏素材生成的二进制数据头及大体积资源包未纳入 Git 历史，请直接从 Releases 获取完整发行包。

### 安装与升级（需要已安装 Left4Neko / L4N）
1. 退出游戏，在 Steam 库中右键 **Left 4 Dead 2 → 管理 → 浏览本地文件**，打开游戏根目录（与 `left4dead2.exe` 同级）。
2. 从 [Releases](https://github.com/Kanouaya0304/Kanouaya-s-L4D2-Skin-/releases/tag/flatline-v0.1.3) 下载 `Kanouaya_Flatline_v0.1.3.zip` 并解压。
3. 同时选中压缩包内的 `bin` 和 `left4dead2` 文件夹，拖入游戏根目录合并覆盖（**不要拖进子目录 `left4dead2/` 里面**）。
4. 启动游戏，在「附加组件」中启用本模组并停用其他冲突的 AK-47 替换包，在 L4N 菜单进入平行步枪的「外观 → 换色」选择皮肤。

> **升级提示（重要）**：`v0.1.3` 起插件已统一更名为 **`Kanouaya_Skin.dll`**（便于后续多皮肤共用同一插件）。升级覆盖前，**请务必先移出旧版 `bin\neko\plugins\kanouaya_flatline.dll`**（以及 `flatline_evo.dll`、`flatline_toptier_ak47.vpk` 等旧副本），以免重复加载；切勿混用旧版 `.kmat` 材质包。无需覆盖个人设置。

### 配置文件与日志
- 个人配置：`left4dead2\neko\kanouaya_flatline.ini`
- 诊断日志：`left4dead2\neko\flatline_evo.log`

---

## 开源协议与版权声明

- 本仓库中由作者原创的插件代码、配置与构建脚本依据 [`LICENSE`](./LICENSE)（GNU AGPLv3）开源发布。
- 《Apex 英雄》（Apex Legends）与《求生之路 2》（Left 4 Dead 2）相关的原版模型、贴图、动作与音效等游戏资产版权分别归 **EA / Respawn Entertainment** 与 **Valve Corporation** 所有。本项目为非商业同人模组，仅供玩家交流与技术学习，严禁用于任何商业用途。
