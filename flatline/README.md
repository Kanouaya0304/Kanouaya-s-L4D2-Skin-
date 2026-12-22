# Flatline Top Tier Plugin Source (`v0.1.3`)

本目录为 **[Kanouaya] Apex 平行步枪 · 最高段位** 的 Left4Neko (L4N) 客户端插件**纯源码精简版**（C11 + Direct3D 9 SM3.0 HLSL + 单元测试与构建脚本）。

> 如只需在游戏内安装使用，请直接前往 [Releases (`flatline-v0.1.3`)](https://github.com/Kanouaya0304/Kanouaya-s-L4D2-Skin-/releases/tag/flatline-v0.1.3) 下载打包好的 `Kanouaya_Flatline_v0.1.3.zip`。

## 目录结构

| 路径 | 说明 |
| --- | --- |
| `src/plugin_main.c` | 插件主入口、L4N 菜单与配置持久化、状态同步、检视/推击/下蹲/滑铲/换色调度 |
| `src/ads_state.c` / `.h` | 开镜（ADS）状态机、三款瞄具切换、移动摆动、连跳防抖与跳射稳枪逻辑 |
| `src/crouch_pose.h` | 静止下蹲持枪与跑步滑铲过渡姿态计算 |
| `src/evo_state.c` / `.h` | 击杀积分累计、1/3/5 阶升阶与 2/4 阶脉冲反馈状态机 |
| `src/pbr_d3d9.c` / `.h`、`src/kmat_format.h`、`src/pbr_surfaces.h`、`src/shell_eject_shaders_cso.h` | Direct3D 9 运行时 PBR 材质替换、`.kmat` 材质包解码与独立 3D PBR 抛壳渲染 |
| `src/vfx_sim.c` / `.h`、`src/vfx_d3d9.c` / `.h` | 散热片/枪口独立 D3D9 实时粒子模拟与渲染 |
| `src/flatline_audio_wasapi.c` / `.h`、`src/flatline_gunfire_mixer.c` / `.h` | WASAPI 低延迟音频混音与 `.ksfx` 音效包读取 |
| `src/lyt_client.h`、`src/lyt_hud.h`、`src/sdk_offsets.h`、`src/world_rig.h` | 客户端 HUD 信息读取、只读引擎偏移表、第三人称/掉落换色同步 |
| `pbr/` | PBR 顶点/像素着色器源码（`*.hlsl`）、四款皮肤材质参数（`profiles.py`）与 `d3dcompiler_47.dll` 编译脚本（`compile.py`） |
| `world/` | 第三人称与掉落模型用的 8 份 `.vmt` 材质定义 |
| `tests/` | 状态机、音频路由、VFX 与插件冒烟测试 |
| `audio/build.py`、`verify_pe.py`、`build.ps1` | 音频打包脚本、PE 产物校验脚本与 Zig 0.14.0 构建脚本 |

## 精简说明（未纳入 Git 的生成数据）

为了保持代码仓库轻量与版权清晰，以下由游戏美术/音频素材生成的二进制数据头与素材包未提交到源码仓库（已打包在 Release 发行版中）：

- `src/vfx_textures_dds.h`（粒子 BC3 贴图数据）
- `src/vfx_muzzle_assets.h`（枪口火焰贴图数据）
- `src/ammo_display_assets.h`（弹药显示屏 LZ4 帧数据）
- `src/vfx_vent_shell_mesh.h`（散热片外框网格数据）
- `src/vent_anim_data.h`（散热片动画采样表）
- `src/shell_eject_assets.h`（Apex 3D 突击步枪弹壳模型顶点与贴图数据）
- `src/pbr_shaders_cso.h`（可在 Windows 下运行 `py pbr/compile.py` 从 `pbr/*.hlsl` 重新生成）
- 音频原始 `.wav` / `.ksfx`、模型 `.vpk`、PBR 贴图包 `.kmat`

## 本地验证与编译

依赖：`Zig 0.14.0`（`x86-windows-gnu` 目标）与 Python 3.10+。

1. **重新编译 PBR HLSL 着色器字节码**（仅需 Windows 自带 `d3dcompiler_47.dll`）：
   ```powershell
   cd flatline
   py -3 pbr/compile.py
   ```
2. **编译并运行纯代码单元测试**（无需上述生成数据头即可独立通过）：
   ```powershell
   cd flatline
   .\build.ps1 -TestsOnly
   ```
3. **完整编译 `Kanouaya_Skin.dll`**（需先补齐上述 6 份生成数据头并执行 `py -3 pbr/compile.py`）：
   ```powershell
   cd flatline
   .\build.ps1 -Version 0.35.56
   ```

## 开源协议与声明

本目录内由作者原创的 C11 / HLSL / Python / PowerShell 代码按仓库根目录 [`LICENSE`](../LICENSE)（GNU AGPLv3）协议开源。
