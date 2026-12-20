# PBR 维护入口 / v0.35.23
四款及瞄具参数在 profiles.py，顺序为最高段位、散热器、重金属、过热。pbr_surface_ps30.hlsl 编译为普通/方向材质两种 SM3 程序。方向和虹彩来自材质包，最高段位金色 masked_lod_cut=0.20，gold_env_gain=0.05（只增加金色环境反射）。过热银色 masked_lod_cut=0.10，其他皮肤与瞄具不增加反射。LOD 修正在抗闪烁下限之前。公共环境、暗部和显示曲线在 ../src/pbr_d3d9.c。
在 stage4/plugin 运行 py -3.10 -B pbr/compile.py --check 比较生成结果与 src 两个头；修改输入后用 py -3.10 -B pbr/compile.py 更新，再执行 --check。只依赖 Windows d3dcompiler_47.dll 及标准库。不要从 v0.29.0 或旧版 work 重新生成共享头。DLL 构建使用 src/pbr_shaders_cso.h 和 src/pbr_surfaces.h；这里不操作游戏文件。历史材质增强仅保存在工作区的 v0.35.4 基线。
第三人称 8 份材质见 ../world，打包与验收见 ../../work/v0.35.22/world.py。部署记录见 ../../logs/v0.35.23/deployment_audit.json。
