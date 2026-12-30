# Kanouaya Skin Unified Plugin Source (`v1.0.0`)

本目录为 **`Kanouaya_Skin.dll`** 统一 Left4Neko (L4N) 客户端插件的**纯源码精简版**（C11 + Direct3D 9 SM3.0 HLSL + 单元测试与构建脚本），同时驱动：
- **[Kanouaya] Apex 平行步枪 · 最高段位**（AK-47）
- **[Kanouaya] Apex R-99 · 派对终结者 / 击杀快乐**（Silenced SMG）

> 如只需在游戏内安装使用，请直接前往 [Releases](https://github.com/Kanouaya0304/Kanouaya-s-L4D2-Skin-/releases) 下载对应的特效平台包与武器本体 VPK。

## 目录结构

| 路径 | 说明 |
| --- | --- |
| `src/plugin_main.c` | 统一插件主入口、L4N 双枪菜单与双 INI 持久化、事件监听、瞄具/热成像/抛壳/枪口火光调度 |
| `src/ads_state.c` / `.h`、`src/r99_ads_data.h` | 开镜（ADS）状态机、瞄具切换、移动摆动、连跳防抖与跳射稳枪逻辑 |
| `src/crouch_pose.h` | 静止下蹲持枪与跑步滑铲过渡姿态计算 |
| `src/evo_state.c` / `.h`、`src/r99_evo.c` / `.h` | 平行步枪与 R-99 进化积分状态机、24 侧板联动与阶段流光驱动 |
| `src/pbr_d3d9.c` / `.h`、`src/pbr_r99.h`、`src/pbr_r99_assets.h`、`src/kmat_format.h`、`src/pbr_surfaces.h` | Direct3D 9 运行时 PBR 渲染、`.kmat` 材质包解码、1x 数字化威胁热成像与 3D PBR 抛壳渲染 |
| `src/vfx_sim.c` / `.h`、`src/vfx_d3d9.c` / `.h` | 散热片/枪口独立 D3D9 实时粒子模拟与渲染（含 Apex 原版步枪与 SMG 枪口火光） |
| `src/flatline_audio_wasapi.c` / `.h`、`src/flatline_gunfire_mixer.c` / `.h` | WASAPI 低延迟多总线音频混音与 `.ksfx` 音效包读取 |
| `src/lyt_client.h`、`src/lyt_hud.h`、`src/sdk_offsets.h`、`src/world_rig.h` | 客户端 HUD 读取、只读引擎偏移表、第三人称/掉落换色同步 |
| `pbr/` | 平行步枪与 R-99 的全部 SM3.0 HLSL 着色器源码（`*.hlsl`）、材质与资产烘焙脚本及 `d3dcompiler_47.dll` 编译脚本（`compile.py`） |
| `world/` | 平行步枪第三人称与掉落模型用的 8 份 `.vmt` 材质定义 |
| `tests/` | 平行步枪与 R-99 状态机、ADS、音频路由、VFX/D3D9 与插件冒烟单元测试 |
| `audio/`、`build.ps1`、`verify_pe.py`、`verify_sdk.py` | 音频打包脚本、PE 与 SDK 偏移校验脚本及 Zig 0.14.0 统一构建脚本 |

## 未纳入 Git 的生成数据

为保持代码仓库轻量与版权清晰，以下由原版游戏美术/音频素材生成的二进制数据头与资源包未提交至源码仓库（完整发行产物见 Releases）：

- `src/vfx_textures_dds.h`、`src/vfx_muzzle_assets.h`、`src/r99_muzzle_assets.h`
- `src/ammo_display_assets.h`、`src/r99_ammo_display_assets.h`
- `src/vfx_vent_shell_mesh.h`、`src/vent_anim_data.h`、`src/r99_panel_anim_data.h`
- `src/shell_eject_assets.h`、`src/r99_shell_eject_assets.h`
- `src/pbr_shaders_cso.h`（可在 Windows 下运行 `py -3.10 -B pbr/compile.py` 从 `pbr/*.hlsl` 重新生成）
- 音频 `.wav` / `.ksfx`、模型 `.vpk`、PBR 材质包 `.kmat`

## 开源协议

本目录内由作者原创的 C11 / HLSL / Python / PowerShell 代码按仓库根目录 [`LICENSE`](../LICENSE)（GNU AGPLv3）协议开源。
