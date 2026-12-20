EndfieldJiggle EFMI v0.2.8

安装
1. 退出游戏与 XXMI，将旧触摸目录备份到 Mods 之外。
2. 将本包完整解压到 EFMI/Mods 下一个独立目录，INI 与 shaders 保持相邻。
   支持中文、分类及多层目录；启用目录下只保留一份触摸 Mod。
3. 拖放包推荐：打开 Configurator/EndfieldJiggleConfigurator.exe，选择「安装与恢复 → 启用镜头锁定」。
   已有 XXMI 必须先选择过 EFMI。若未识别，选择本次启动器的 XXMI Launcher Config.json。
   确认后只更新 EFMI 自定义库列表和开关，备份在启动器的 Backups/EndfieldJiggle 下。
4. 通过 XXMI 启动。若提示验证失败，仅在确认只有本次自定义库改动且列表可信时选择「保持」。
   不需要开启不安全模式。之后无需每次运行 EXE。移除或移动 Mod 前先在配置器移除镜头锁定。

操作
按住 Alt + 鼠标左键拖动，松开左键释放。触摸默认开启。
Ctrl+Shift+F9 切换触摸，Ctrl+Shift+F7 关闭，Ctrl+Shift+F8 诊断。
只解压 Mod 可以触摸，但不会自动启用镜头隔离。更新后须重启游戏，F10 不会更新 DLL。
纯 Mod 没有配置器，或不使用上述设置时，另选以下一种方式即可：
1. 游戏启动后运行 InputGuard/EndfieldJiggleInputGuard.exe，看到 EJ_INPUT_GUARD_READY
   后保持运行。支持 EFMI 目录和 XXMI 共享目录内的官方加载器，无需复制加载器。
2. 若无法确认游戏中的 EFMI，请退出游戏，在 XXMI 高级设置的自定义库中
   选择本包 InputGuard/EndfieldJiggleInputGuard.dll 的完整路径，启用后重新启动游戏。
   使用这个方式无需再运行 EXE；停止使用前先移除该路径并重启游戏。
检查 InputGuard/logs：companion-*.log 记录辅助程序结果，input-*.log 中
hooks=ready 表示模块就绪，mode=drag 表示已进入拖动隔离。日志仅保存在本机。
长按 Alt 隔离镜头位移，左键点击 UI 在松开时触发；需要拖动控件时请先松开 Alt。
若松开 Alt 时左键仍按住，直到这次左键抬起才恢复镜头位移。
右键和滚轮仍受隔离；Esc 临时解除。剧情时间与自动运镜不冻结。

配置与修复
拖放包含 Configurator/EndfieldJiggleConfigurator.exe，可调整参数及适配换装；
保存后可关闭。纯 Mod 包不含配置器。
修复 v0.2.7d 将普通角色拾取范围误设为零的问题。已适配服装继续使用原有 EJ-OUTFIT/1 包装，无需重新适配。
诊断页可核对 XXMI 配置指向的 EFMI 目录、输入设置、运行文件及换装。
复现问题后保持游戏运行，导出诊断报告。发现多份启动器配置时请选择本次使用的那份。
QAQM 仅在换装引用它时专项检查，不是其他换装的必要条件。
不能拖动时，退出游戏及 XXMI，打开配置器“安装与恢复 → 修复目录”，
检查预览后执行。纯 Mod 用户可将旧触摸目录备份到 Mods 外后重新完整安装。
配置器安装、升级和恢复有备份；手动解压升级请先保存原目录与参数。

这是非官方社区 Mod，不保证所有角色、剧情或游戏更新均兼容。
使用前备份原触摸目录。玩家已确认候选版拖动缩放修复，未覆盖所有场景和 UI。
许可证与第三方来源见 Licenses；源码和完整说明见项目主页。
项目：https://github.com/woakato/EndfieldJiggle-EFMI
