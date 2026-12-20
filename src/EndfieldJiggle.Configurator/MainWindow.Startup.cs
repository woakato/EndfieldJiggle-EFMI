using System.IO;
using System.Windows;
using EndfieldJiggle.Configurator.Core;

namespace EndfieldJiggle.Configurator;

public partial class MainWindow
{
    private void CameraShortcut_Click(object sender, RoutedEventArgs e) => MainTabs.SelectedItem = InstallationTab;

    private string? FindLauncherConfig(string efmi, CancellationToken token)
    {
        if (diagnosticXxmiConfig is not null) return diagnosticXxmiConfig;
        var matches = XxmiDiagnostics.Read(efmi, null, token).Profiles
            .Where(item => item.MatchesSelectedDirectory == true).ToArray();
        return matches.Length == 1 ? matches[0].ConfigPath : null;
    }

    private async Task RefreshStartupAsync(CancellationToken token)
    {
        string efmi = EfmiPathBox.Text;
        EnableCameraButton.IsEnabled = RemoveCameraButton.IsEnabled = false;
        if (string.IsNullOrEmpty(efmi) || package?.Available != true)
        {
            CameraStatus.Text = "需要 EFMI 和内置安装包的配置器";
            return;
        }
        try
        {
            string? path = await Task.Run(() => FindLauncherConfig(efmi, token), token);
            if (path is null)
            {
                CameraStatus.Text = "未唯一匹配，请选择 XXMI Launcher Config.json";
                EnableCameraButton.IsEnabled = store is not null;
                return;
            }
            var removal = await Task.Run(() => package.PreviewStartup(efmi, path, false), token);
            RemoveCameraButton.IsEnabled = removal.HasEntry;
            if (store is null)
            {
                CameraStatus.Text = removal.HasEntry ? "仍有旧路径，可移除" : "未安装触摸 Mod";
                return;
            }
            var setup = await Task.Run(() => package.PreviewStartup(efmi, path, true), token);
            EnableCameraButton.IsEnabled = setup.Changed;
            string status = !setup.Changed ? "已配置" : setup.HasEntry ? "待更新" : "未配置";
            CameraStatus.Text = $"{status} · {path}";
        }
        catch (Exception error) when (error is IOException or InvalidDataException or UnauthorizedAccessException or ArgumentException)
        {
            CameraStatus.Text = error.Message;
        }
    }

    private async void Startup_Click(object sender, RoutedEventArgs e)
    {
        if (package is null) return;
        bool enable = sender == EnableCameraButton;
        string title = enable ? "启用镜头锁定" : "移除镜头锁定";
        string efmi = EfmiPathBox.Text;
        await RunOperationAsync(title, async token =>
        {
            string? path = await Task.Run(() => FindLauncherConfig(efmi, token), token);
            if (path is null)
            {
                if (!PickLauncherConfig()) return;
                path = diagnosticXxmiConfig!;
            }
            var preview = await Task.Run(() => package.PreviewStartup(efmi, path, enable), token);
            if (!preview.Changed || (!enable && !preview.HasEntry))
            {
                await RefreshStartupAsync(token);
                SetStatus("当前配置无需修改。", true);
                return;
            }
            static string Describe(string list, bool enabled) =>
                (enabled ? "已开启" : "已关闭") + "\n" + (string.IsNullOrWhiteSpace(list) ? "（无）" : list);
            string message = $"XXMI 配置：\n{path}\n\n当前 EFMI 自定义库：{Describe(preview.Before, preview.WasEnabled)}" +
                $"\n\n保存后：{Describe(preview.After, preview.EnabledAfter)}\n\n" +
                "请先退出游戏和 XXMI。确认后将备份并更新列表和开关。下次启动时，仅在安全提示与本次改动一致且列表可信时选择「保持」。";
            if (MessageBox.Show(this, message, title, MessageBoxButton.OKCancel, MessageBoxImage.Information,
                    MessageBoxResult.Cancel) != MessageBoxResult.OK) return;
            string backup = await Task.Run(() => package.ApplyStartup(preview));
            InstallResultText.Text = $"配置已保存。备份：{backup}\n若 XXMI 请求确认，请核对自定义库后再选择「保持」。";
            await RefreshStartupAsync(token);
            SetStatus(enable ? "镜头锁定已配置，启动游戏后可在诊断页检查会话。" : "镜头锁定已移除。", true);
        }, writing: true);
    }
}
