# 流体重构 / Fluid Overhaul

[在 FICSIT 安装 · Install on FICSIT](https://ficsit.app/mod/PipeTransit) · [v1.2.2 发布记录 · Release notes](https://ficsit.app/mod/PipeTransit/version/6VvcoctzDsPdEk) · [MIT](LICENSE)

按管段追踪流体在途量，保留液体扬程限制，并优先处理机器排出的副产水。请避免同时使用接管流体模拟的其他模组。

Tracks fluid in transit through pipe segments, respects liquid head lift and prioritizes by-product water. Avoid combining this mod with other replacements for the fluid simulation.

## 版本 / Release

| 项目 / Item | 值 / Value |
| --- | --- |
| Mod Reference | `PipeTransit` |
| 发布版本 / Version | 1.2.2 |
| 发布包平台 / Shipped targets | Steam |
| 实机验证 / Playtested | Steam Windows · CL 588266 · SML 3.12.1 · 单人 / Single-player |

## 源码导览 / Code map

- [`Transport.h`](Source/PipeTransit/Transport.h) — 管段、容量与流动计算 / Pipe segments, capacity and flow
- [`PipeTransit.cpp`](Source/PipeTransit/PipeTransit.cpp) — 接入游戏中的管网和机器 / Integration with the game's pipe networks and machines
- [`PipeTransit.Build.cs`](Source/PipeTransit/PipeTransit.Build.cs) — 编译依赖 / Module dependencies

## 编译原生模块 / Build the native module

按照[开发环境指南](https://docs.ficsit.app/satisfactory-modding/latest/Development/BeginnersGuide/project_setup.html)准备与目标游戏版本匹配的 CSS Unreal Engine 和 SML 工程。本次使用 SML 3.12.1。将仓库放在 SML 工程之外，避免重复加载同名插件。

Use the [modding setup guide](https://docs.ficsit.app/satisfactory-modding/latest/Development/BeginnersGuide/project_setup.html) to prepare a matching CSS Unreal Engine and SML starter project. Keep this checkout outside the starter project and avoid duplicate copies of the plugin.

在仓库根目录运行 PowerShell。将前两行改为本机安装路径。  
In PowerShell, set the first two paths for your machine and run from the repository root.

```powershell
$Engine = 'C:/dev/UnrealEngine-CSS/Engine'
$Project = 'C:/dev/SatisfactoryModLoader/FactoryGame.uproject'
$Plugin = (Resolve-Path './PipeTransit.uplugin').Path
$Target = 'FactoryGameSteam'
& "$Engine/Build/BatchFiles/Build.bat" $Target Win64 Shipping "-Project=$Project" "-Plugin=$Plugin" "-Module=PipeTransit" -BuildPluginAsLocal -NoUBTMakefiles -NoHotReloadFromIDE -WaitMutex -NoUBA
if ($LASTEXITCODE) { throw "Build failed ($LASTEXITCODE)" }
```

Epic 的编译目标为 `FactoryGameEGS`。生成的模块在 `Binaries/Win64/` 下。编译结果与上表的发行及实机验证范围分开记录。

Set `$Target` to `FactoryGameEGS` to compile the Epic module. Look for build output under `Binaries/Win64/`. The table above records the original distribution and playtest coverage.

## 许可 / License

本仓库的原创代码使用 [MIT 许可证](LICENSE)。游戏、引擎和外部依赖各自遵循原有许可。

Original source code in this repository is available under the [MIT License](LICENSE). Satisfactory, the engine and external dependencies retain their respective licenses.
