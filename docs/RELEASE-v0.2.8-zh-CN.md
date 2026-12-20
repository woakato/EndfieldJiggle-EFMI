# v0.2.8 · Alt 拖动镜头锁定

修复按住 Alt 和左键拖动时视角跟着转动、没有碰滚轮也会缩放的问题。镜头锁定不要求先点中角色。按住 Alt 单击 UI，松开左键时触发点击；拖动不会补发点击。先松 Alt 时会等到左键抬起再恢复镜头操作。Esc 可临时解除，不冻结剧情自动运镜。

## 下载

- **已有 XXMI / EFMI**：推荐 `EndfieldJiggleEFMI-v0.2.8-drop-in-win64.zip`。解压到 `EFMI/Mods` 下的单独目录，内含配置器。
- **未安装 XXMI**：用 `EndfieldJiggleEFMI-v0.2.8-standalone-win64.zip`。解压到新目录，双击 `Start.cmd`。内置官方 XXMI Launcher 2.5.0、EFMI 1.5.1 和 XXMI 渲染库 1.3.3。
- **只需 Mod**：`EndfieldJiggleEFMI-v0.2.8-win64.zip` 不含配置器，可按包内 README 手动配置输入模块。
- `*-source.zip` 是源码，不是安装包。校验值见 `SHA256SUMS-v0.2.8.txt`。

## 首次启用镜头锁定

1. 在 XXMI 选择 EFMI，保存设置，完全退出游戏和 XXMI。升级前将旧 Mod 备份到 Mods 之外，不要混装。
2. 运行触摸 Mod 内的 `Configurator/EndfieldJiggleConfigurator.exe`，点 **安装与恢复 → 启用镜头锁定**。核对启动器配置和 DLL 路径。配置器只更新 EFMI 自定义库列表和开关，备份在启动器的 `Backups/EndfieldJiggle` 下。
3. 正常打开 XXMI。如果提示「验证不安全设置失败」，**仅在确认变更是本次 EFMI 自定义库、列表中的路径都可信时选择「保持」**。遇到陌生命令或库请先检查，不要直接确认。无需开启「不安全模式」。
4. 以后照常启动，无需每次运行配置器或辅助程序。只解压 Mod 可使用触摸，不会自动开启镜头锁定。退出游戏后，点「移除镜头锁定」即可撤销，再删除、停用或移动 Mod。移动后请重新启用。

本版保留原有触摸参数和换装协议，已适配服装无需重新适配。输入模块更新后必须重启游戏，F10 不会更新 DLL。输入诊断日志只写入本机 `InputGuard/logs`。

玩家已确认经 XXMI 加载的 AltTrace1 候选版解决了本次拖动问题。正式包通过离线输入测试、隔离 EFMI 联测和配置器安装恢复检查，未在玩家环境自动部署或逐场景实机验收。本项目为非官方社区 Mod，使用前请备份。
