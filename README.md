# 流体重构 / Fluid Overhaul

[`v1.2.4`](https://github.com/zll11080711-afk/PipeTransit/tree/v1.2.4) · [与 v1.2.2 比较 / Compare](https://github.com/zll11080711-afk/PipeTransit/compare/v1.2.2...v1.2.4) · [插件清单 / Descriptor](PipeTransit.uplugin) · [MIT](LICENSE) · [FICSIT](https://ficsit.app/mod/PipeTransit)

液体和气体在管道中按供需输送。液体仍受扬程限制，机器产生的副产水优先回用。

Pipes move liquids and gases from suppliers to consumers. Liquids still need enough head lift, and machines reuse by-product water first.

## 自 v1.2.2 以来 / Since v1.2.2

修复了氮气井产气却不进管的问题。满足主线需求后，余量也能进入环路和闲置支管。  
Nitrogen from resource wells now enters the network. Surplus flow can reach loops and idle branches after the main route is supplied.

持续输送需要上游供料、下游接收。储罐既能接收也能供料，但满罐和空罐直接相连时不会自动找平，中间的管道可能保持空置。  
Continuous flow requires a source and a destination that can accept fluid. Buffers can fill or supply a consumer. Two directly connected buffers do not automatically equalize, so the pipe between them may stay empty.

管道已满、下游停用时，流量表归零属于正常现象。请避免同时启用其他接管管网模拟的模组。  
A full line with no demand normally reads zero flow. Use only one mod that replaces the pipeline simulation at a time.

## 版本与测试 / Version and testing

| 项目 / Item | 范围 / Scope |
| --- | --- |
| 源码 / Source | `PipeTransit` · `v1.2.4` |
| 清单声明 / Manifest | GameVersion `>=588266` · SML `>=3.12.1` |
| 原生编译 / Native builds | Windows x64 · Steam + Epic · Shipping |
| 实机范围 / Playtests | 以单机为主。Steam 本机双人测试覆盖房主计算流量和客机查看储罐，显示可能略有延迟。<br>Primarily single-player. Local Steam co-op checks covered host simulation and guest buffer readings. The displayed amount can lag slightly. |

上述游戏测试使用 Steam CL 588266 和 SML 3.12.1。本次源码核对只编译 Windows 客户端，未在 Epic 客户端或专用服务器上实测。  
Gameplay checks used Steam CL 588266 and SML 3.12.1. Source verification covered Windows client builds. Epic gameplay and dedicated servers were outside that check.

FICSIT 页面与源码标签的版本可能不同。选用安装包时请核对版本号。  
The FICSIT listing may carry a different release. Check the version before installing.

## 源码导览 / Code map

- [`PipeTransit.cpp`](Source/PipeTransit/PipeTransit.cpp) — 模块入口 / Module entry point
- [`PipeTransitRuntime.cpp`](Source/PipeTransitRuntime/PipeTransitRuntime.cpp) — 管网输送、优先级和扬程 / Network flow, priorities and head lift

编译规则 / Build rules  
[`PipeTransit.Build.cs`](Source/PipeTransit/PipeTransit.Build.cs) · [`PipeTransitRuntime.Build.cs`](Source/PipeTransitRuntime/PipeTransitRuntime.Build.cs)

## 编译 / Build

按[开发环境指南](https://docs.ficsit.app/satisfactory-modding/latest/Development/BeginnersGuide/project_setup.html)准备匹配游戏版本的 CSS Unreal Engine 和 SML 工程。将仓库放在 SML 工程之外，确保工程中没有同名插件。将 `CSS_ENGINE` 指向引擎的 `Engine` 目录，`SML_PROJECT` 指向 `FactoryGame.uproject` 文件。在仓库根目录运行以下 PowerShell 命令。

Follow the [setup guide](https://docs.ficsit.app/satisfactory-modding/latest/Development/BeginnersGuide/project_setup.html) for the matching CSS Unreal Engine and SML starter project. Keep this checkout outside the project and remove duplicate references to the same plugin from the build. Set `CSS_ENGINE` to the engine’s `Engine` directory and `SML_PROJECT` to the full path of `FactoryGame.uproject`. Run PowerShell in the repository root.

```powershell
$Engine = $env:CSS_ENGINE
$Project = $env:SML_PROJECT
$Plugin = (Resolve-Path -LiteralPath './PipeTransit.uplugin').Path
$Spec = Get-Content -LiteralPath $Plugin -Encoding UTF8 -Raw | ConvertFrom-Json
$Modules = @($Spec.Modules | ForEach-Object { "-Module=$($_.Name)" })
foreach ($Target in 'FactoryGameSteam', 'FactoryGameEGS') {
    & "$Engine/Build/BatchFiles/Build.bat" $Target Win64 Shipping "-Project=$Project" "-Plugin=$Plugin" @Modules -BuildPluginAsLocal -NoUBTMakefiles -NoHotReloadFromIDE -WaitMutex -NoUBA -MaxParallelActions=4
    if ($LASTEXITCODE) { throw "$Target failed ($LASTEXITCODE)" }
}
```

原生模块输出到 `Binaries/Win64/`。上述命令只编译代码。游玩请使用对应版本的完整安装包。  
Compiled modules appear in `Binaries/Win64/`. These commands build native code only. Use a complete, matching distribution to play.

## 许可与资源 / License and assets

Ritian Zhao 的原创源码采用 [MIT 许可](LICENSE)。游戏、引擎、外部依赖和美术、音频资源各自遵循原有许可。  
Original code by Ritian Zhao is available under the [MIT License](LICENSE). The game, engine, external dependencies, artwork and recordings retain their respective licenses.

资源文件单独分发，参见[资源路径清单](ASSETS.md)。  
Assets are distributed separately. See the [asset inventory](ASSETS.md).
