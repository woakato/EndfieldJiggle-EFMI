# 开发说明

## 公开源码范围

| 目录 | 内容 |
| --- | --- |
| `runtime/Universal.ini` | 通用会话模板，非完整安装配置 |
| `shaders/` | 输入/运动计算、拾取像素输出和形变片段 |
| `third_party/JiggleForge/` | 复用核心及原始许可证、第三方与品牌说明 |
| `tools/` | 适配、签名、ShaderRegex 生成和本地证据校验工具源码 |
| `tests/` | Windows 原生测试宿主与 CMake 配置 |
| `src/EndfieldJiggle.Configurator*` | 安装配置器、原目录换装适配和 QAQM 检查/恢复 |
| `src/EndfieldJiggle.Launcher*` | 独立包游戏路径、官方库加载、便携启动界面 |

源代码树不包含生成的完整 `Passes.ini`、游戏原始着色器、完整游戏派生
DXBC、注入 DLL、模型、纹理、本机抓取报告或安装记录。发布页的 Windows
安装 ZIP 另包含可用运行所需的兼容 `Passes.ini` 与缓存；它不是 Git 源码树。
完整构建的配置器 EXE 可嵌入已审核的运行时 ZIP，但不包含替换注入器或第三方换装资源。
未传 `-RuntimeZipPath` 的开发构建仍是无内置运行时的配置器。
来源与验证范围见[PROVENANCE.md](PROVENANCE.md)。

## 独立源码检查

v0.2.5 的通用换装适配改动位于 `OutfitAdapterStore` 与配置器换装页。
`tests/EndfieldJiggle.OutfitAdapter.Tests` 覆盖外观警告、关键资源阻断、
跨命名空间别名、嵌套辅助阶段、资源变更与精确恢复。
`tools/Test-OutfitCompatibility.ps1` 接受任意只读换装目录列表，在 `reports`
复制隔离环境，执行实际 EFMI 加载、通用适配、恢复和源目录完整性检查。
无需为某个角色或作者修改测试程序；真实 Mod 文件和测试报告不得进入公开源码。
此版本可用现有审核运行时报告构建，不需要重新生成游戏着色器。

需要 PowerShell 7：

```powershell
pwsh -NoProfile -File .\tools\Test-PublicSource.ps1
```

这条命令检查 PowerShell 语法、模板结构、模块导入和必要源码，
不创建游戏资源、不安装 Mod、不验证实机显示。

原生宿主需要 Windows、CMake 和支持 C++17 的 C++ 工具链：

```powershell
cmake -S tests -B build/native
cmake --build build/native --config Release
```

宿主不是游戏注入器，不应放入游戏目录。运行完整加载或协议场景还需要
自行取得的匹配框架、本地接口资料与测试配置；编译成功不等于这些场景已通过。

构建和测试独立配置器需要 Windows x64 与 .NET 8 SDK：

```powershell
.\tools\Build-Configurator.ps1
.\tools\Test-Configurator.ps1 -ModZipPath 'D:\path\to\EndfieldJiggleEFMI-v0.2.1-win64.zip'
```

测试只把官方 Mod ZIP 解压到 `reports/configurator` 下的隔离目录，验证参数
持久化、备份与还原；不会写入实际 EFMI 或游戏目录。

HLSL 片段可以使用 Windows SDK 的 FXC 编译，头文件搜索路径需要包含
`third_party/JiggleForge`。计算、拾取像素和形变片段分别使用
`cs_5_0`、`ps_5_0` 和 `vs_5_0`，入口为 `main`。

## 为什么不能完整重建

v0.2.4 使用 `Build-UnifiedInputCandidate.ps1` 从已验证的 v0.2.3 完整运行时
生成输入修订；原始求解器、拾取程序及缓存不变。将该报告传给
`Build-FlatRelease.ps1 -Version v0.2.4`，生成纯 Mod、drop-in 和内置安装文件的配置器。
`Build-Standalone.ps1` 需显式指定 `-Version v0.2.4`、当前 drop-in 的
`-ExpectedDropInSha256` 和空 `-DropInRuntimePrefix ''`。复现旧版时请使用当时标签中的脚本和依赖。
可传入 `-SourceCommit <40位提交>`，让独立版附带与发布标签一致的 Git 源码快照，
排除工作区中的未提交文件。新版本的安装流程和测试分别记录在
[使用说明](USAGE.md)与[输入验证记录](UNIFIED-ALT-INPUT.md)。

`Build-Universal.ps1` 与 `Universal.Common.psm1` 保留完整本地版本的
证据校验流程，依赖未公开的父构建报告、原生接口适配结果和匹配缓存。
`v0.1.0-source` 源码快照不能独立生成可安装版本；工具不会下载或自动补齐缺失资源。
当前 Windows Mod ZIP 是从已验证本地安装构建出来的独立发行资产。
不要为了通过检查而删除证据约束或伪造构建报告。

v0.2.8 从原发布的 v0.2.7b 纯 Mod ZIP 重建，沿用其中的着色器和服装协议，另行编译输入模块。
打包检查覆盖 v0.2.7d 把普通拾取误切到零索引服装范围的回归。请先退出游戏和 XXMI，
配置变更测试只操作隔离夹具，但同样要求游戏和启动器已退出。配置器升级测试还使用
已发布的 v0.2.7c standalone 作为夹具。此构建不会覆盖 v0.2.7c
发布资产。在仓库根目录使用 PowerShell 7、.NET 8 SDK 和 GitHub CLI；`$out` 指向 `reports`
下未使用的目录。官方依赖必须来自 SpectrumQT 对应的 Release，不从本机安装提取：

```powershell
$sdk = (Get-Command dotnet.exe).Source
$out = Join-Path $PWD 'reports\v028-rebuild'
gh release download v0.2.7b -R woakato/EndfieldJiggle-EFMI -p '*b-win64.zip' -D "$out\inputs"
gh release download v0.2.7c -R woakato/EndfieldJiggle-EFMI -p '*standalone-win64.zip' -D "$out\inputs"
gh release download v1.5.1 -R SpectrumQT/EFMI-Package -p '*.zip' -D "$out\inputs"
gh release download v1.3.3 -R SpectrumQT/XXMI-Libs-Package -p '*.zip' -D "$out\inputs"
gh release download v1.3.3 -R SpectrumQT/XXMI-Libs-Package -p 'Manifest.json' -D "$out\inputs"
gh release download v2.5.0 -R SpectrumQT/XXMI-Launcher -p '*Portable*.zip' -D "$out\inputs"
$mod = "$out\inputs\EndfieldJiggleEFMI-v0.2.7b-win64.zip"
$standalone = "$out\inputs\EndfieldJiggleEFMI-v0.2.7c-standalone-win64.zip"
.\tools\Build-InputGuard.ps1 -CmakePath (Get-Command cmake.exe).Source -OutputDirectory "$out\guard"
.\tools\Build-FlatRelease.ps1 -Version v0.2.8 -PublishedModZipPath $mod `
  -InputGuardReportPath "$out\guard\build-report.json" `
  -PreviousModZipPath $mod -PreviousStandaloneZipPath $standalone `
  -DotnetPath $sdk -OutputDirectory "$out\flat"
$flat = Get-Content "$out\flat\build-report.json" -Raw | ConvertFrom-Json
.\tools\Build-Standalone.ps1 -DropInZip $flat.dropInZip -ExpectedDropInSha256 $flat.dropInSha256 `
  -OutputDirectory "$out\standalone" -Version v0.2.8 `
  -LauncherZip "$out\inputs\XXMI-Launcher-Portable-v2.5.0.zip" `
  -EfmiZip "$out\inputs\EFMI-PACKAGE-v1.5.1.zip" -LibrariesZip "$out\inputs\XXMI-PACKAGE-v1.3.3.zip" `
  -LibrariesManifest "$out\inputs\Manifest.json"
```

脚本拒绝未知输入字节，保留官方库和 Core、Mod 和配置器的原始内容，
保留官方启动器文件、原版 `d3dx.ini`、签名清单，并逐文件校验最终 ZIP。
构建用 GitHub CLI 获取固定 commit 的许可文本。不执行官方启动器或修改现有安装。
完整包附带 `Sources/EndfieldJiggleEFMI-v0.2.8-source.zip`，记录本次构建源码；
官方依赖对应源码的固定地址见 `THIRD-PARTY-NOTICES.md`。

仅编译历史自制启动器（`Build-ManualStandalone.ps1`）不需要游戏或依赖 ZIP：

```powershell
dotnet publish src/EndfieldJiggle.Launcher/EndfieldJiggle.Launcher.csproj `
  -c Release -r win-x64 --self-contained true -p:PublishSingleFile=true
dotnet run --project tests/EndfieldJiggle.Launcher.Tests -c Release
```

历史自制启动器的 `Test-Standalone.ps1` 对比已发布 Mod 字节并检查配置器定位。可选的离线
D3D11 测试使用十二个本地接口着色器和原生宿主，全部写入 `reports`；
它不等于游戏进程启动验证。

v0.2.1 可从 SHA-256 固定的 v0.2.0 安装 ZIP 重建桥接控制层，保留全部
原有兼容着色器字节，不依赖从游戏重新导出：

```powershell
.\tools\Build-Installable.ps1 -BaseModZipPath 'D:\path\to\EndfieldJiggleEFMI-v0.2.0-win64.zip'
.\tools\Test-ReleaseRegression.ps1 -ModZipPath 'D:\path\to\EndfieldJiggleEFMI-v0.2.1-win64.zip'
.\tools\Test-QaqmRecovery.ps1
```

`Build-Installable.ps1 -ConfiguratorZipPath ...` 可同时生成完整包。
`Build-Complete.ps1 -BaseModZipPath ... -OutputDirectory ...` 依次构建内置安装资源的 EXE
和完整包。新 C# 测试项目覆盖安装、换装和状态恢复；输出保存在 `reports`。
QAQM 恢复导出器的 `-EfmiPath` 会跟踪实际明确 include 的状态宿主，
而非仅检查缓存文件是否存在；它不会改写 EFMI 的 include 列表。

设计以渲染接口为适配单位。新接口需要验证输入/输出、常量缓冲区范围、
当前与上一帧投影及拾取路径，而不是把新角色的网格加入白名单。
源码模板中出现的接口处理不构成所有角色支持列表。

## 分发说明

- 分发适用源码或修改版时遵守 GPL-3.0-only，保留必要的许可与来源说明并标明修改。
- 本项目的 GPL 不覆盖游戏素材、其他作者的 Mod 或第三方品牌。
- 不将抓取资源、本机日志、账户信息、安装记录和私人路径加入公开源码或 Release。
- 为版本写明源码版或可安装包；不要用本地完整版本反馈替代发布附件自身的验证。
- 不将普通 ZIP 的时间精度当作游戏派生缓存的完整部署保证。

仓库主分支文档可能比某个历史 Release 更新。版本附件是对应标签的快照，
阅读操作说明时请同时确认自己的版本。
