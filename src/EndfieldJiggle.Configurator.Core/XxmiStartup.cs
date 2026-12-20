using System.Text.Json;
using System.Text.Json.Nodes;

namespace EndfieldJiggle.Configurator.Core;

public sealed record XxmiStartupPreview(string ConfigPath, string EfmiDirectory, string? GuardPath,
    bool Enable, bool WasEnabled, string Before, string After, bool HasEntry, string Fingerprint)
{
    public bool EnabledAfter => Enable || (WasEnabled && !string.IsNullOrWhiteSpace(After));
    public bool Changed => Before != After || WasEnabled != EnabledAfter;
}

public sealed partial class InstallablePackage
{
    private const string GuardFile = "InputGuard/EndfieldJiggleInputGuard.dll";

    public XxmiStartupPreview PreviewStartup(string efmi, string configPath, bool enable) =>
        ReadStartup(efmi, configPath, enable).Preview;

    private (XxmiStartupPreview Preview, JsonObject Config) ReadStartup(string efmi, string configPath, bool enable)
    {
        efmi = Path.TrimEndingDirectorySeparator(ResolveEfmiDirectory(efmi));
        configPath = Path.GetFullPath(configPath);
        EnsureUnlinked(configPath);
        if (!Path.GetFileName(configPath).Equals(XxmiDiagnostics.ConfigName, StringComparison.OrdinalIgnoreCase) ||
            new FileInfo(configPath).Length > 2 * 1024 * 1024)
            throw new InvalidDataException("请选择 XXMI Launcher Config.json。");
        byte[] original = File.ReadAllBytes(configPath);
        JsonObject config;
        JsonObject importer;
        try
        {
            using MemoryStream stream = new(original);
            config = JsonNode.Parse(stream) as JsonObject ?? throw new InvalidDataException("XXMI 配置不是对象。");
            importer = config["Importers"]?["EFMI"]?["Importer"]?.AsObject()
                ?? throw new InvalidDataException("请先在 XXMI 选择 EFMI 并保存设置。");
        }
        catch (Exception e) when (e is JsonException or InvalidOperationException or ArgumentException)
        {
            throw new InvalidDataException("XXMI 配置格式异常，未修改。", e);
        }
        if (importer["importer_folder"] is not JsonValue folder || !folder.TryGetValue(out string? path) ||
            string.IsNullOrWhiteSpace(path) || !Path.TrimEndingDirectorySeparator(Path.GetFullPath(path,
                Path.GetDirectoryName(configPath)!)).Equals(efmi, StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("所选 XXMI 配置指向其他 EFMI，未修改。");
        if (importer["extra_libraries_enabled"] is not JsonValue flag || !flag.TryGetValue(out bool wasEnabled) ||
            importer["extra_libraries"] is not JsonValue value || !value.TryGetValue(out string? before) || before is null)
            throw new InvalidDataException("XXMI 自定义库配置格式不受支持，未修改。");

        string? guard = null;
        if (enable)
        {
            string runtime = RuntimeLocationLocator.Resolve(efmi).RuntimeDirectory
                ?? throw new InvalidDataException("请先安装触摸 Mod。");
            guard = Inside(runtime, GuardFile);
            EnsureUnlinked(guard);
            if (!files.TryGetValue(GuardFile, out var expected) || !File.Exists(guard) ||
                new FileInfo(guard).Length != expected.Length || !File.ReadAllBytes(guard).AsSpan().SequenceEqual(expected))
                throw new InvalidDataException("输入 DLL 缺失或与配置器内置版本不符，请先安装 / 升级。");
        }

        string mods = Path.Combine(efmi, "Mods") + Path.DirectorySeparatorChar;
        bool found = false, other = false;
        List<string> lines = [];
        foreach (string line in before.Split('\n'))
        {
            string entry = line.Trim();
            if (!Path.GetFileName(entry).Equals(Path.GetFileName(GuardFile), StringComparison.OrdinalIgnoreCase))
            {
                if (entry.Length > 0) other = true;
                lines.Add(line);
                continue;
            }
            if (!Path.IsPathFullyQualified(entry) || !Path.GetFullPath(entry).StartsWith(mods, StringComparison.OrdinalIgnoreCase) ||
                !Path.GetFullPath(entry).EndsWith("\\" + GuardFile.Replace('/', '\\'), StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException("存在来源不明的同名输入库，请先在 XXMI 中核对路径。");
            if (!found && guard is not null)
                lines.Add(Path.GetFullPath(entry).Equals(guard, StringComparison.OrdinalIgnoreCase) ? line : guard);
            found = true;
        }
        // XXMI has one switch for the entire list. Never turn on unrelated dormant libraries.
        if (enable && !wasEnabled && other)
            throw new InvalidDataException("XXMI 中还有其他已停用的库。请先在 XXMI 高级设置中核对列表，避免一并启用。");
        if (!found && guard is not null)
        {
            if (lines[^1].Length == 0) lines[^1] = guard;
            else lines.Add(guard);
        }
        string after = string.Join('\n', lines);
        return (new(configPath, efmi, guard, enable, wasEnabled, before, after, found, Hash(original)), config);
    }

    public string ApplyStartup(XxmiStartupPreview preview)
    {
        EnsureStopped();
        var (current, config) = ReadStartup(preview.EfmiDirectory, preview.ConfigPath, preview.Enable);
        if (current != preview) throw new IOException("启动器或 Mod 已变化，请重新确认。");
        if (!current.Changed || (!current.Enable && !current.HasEntry))
            throw new InvalidDataException("没有需要修改的镜头锁定设置。");
        // Only XXMI may validate and sign the changed list after the player reviews it.
        JsonNode importer = config["Importers"]!["EFMI"]!["Importer"]!;
        importer["extra_libraries_enabled"] = current.EnabledAfter;
        importer["extra_libraries"] = current.After;
        byte[] updated = JsonSerializer.SerializeToUtf8Bytes(config, JsonOptions);
        string target = current.ConfigPath;
        string session = Path.Combine(Path.GetDirectoryName(target)!, "Backups", "EndfieldJiggle",
            $"xxmi-{DateTime.Now:yyyyMMdd-HHmmss}-{Guid.NewGuid():N}");
        string backup = Path.Combine(session, XxmiDiagnostics.ConfigName);
        EnsureUnlinked(session);
        Directory.CreateDirectory(session);
        EnsureUnlinked(backup);
        File.Copy(target, backup);
        if (Hash(File.ReadAllBytes(backup)) != current.Fingerprint)
            throw new IOException("备份与预览不符，已取消写入。");
        EnsureStopped();
        EnsureUnlinked(target);
        if (Hash(File.ReadAllBytes(target)) != current.Fingerprint)
            throw new IOException("XXMI 配置已变化，请刷新重试。");
        AtomicWrite(target, updated);
        if (!File.ReadAllBytes(target).AsSpan().SequenceEqual(updated))
            throw new IOException("写入后配置已变化，请核对。原始备份：" + backup);
        return backup;
    }
}
