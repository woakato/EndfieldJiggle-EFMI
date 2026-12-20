using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using EndfieldJiggle.Configurator.Core;

if (args.Length < 1) throw new ArgumentException("Pass the v0.2.1 Mod ZIP.");
string root = Path.GetFullPath(Path.Combine("reports", "installation-tests", Guid.NewGuid().ToString("N")));
Directory.CreateDirectory(root);
List<string> checks = [];
void Check(bool success, string name)
{
    if (!success) throw new Exception("FAIL: " + name);
    checks.Add(name);
}
void Reject(Action action, string name)
{
    try { action(); }
    catch (Exception error) when (error is IOException or InvalidDataException or ArgumentException)
    {
        checks.Add(name);
        return;
    }
    throw new Exception("FAIL: expected rejection: " + name);
}
string Digest(string path) => Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(path)));
string Efmi(string name)
{
    string path = Path.Combine(root, name, "EFMI");
    Directory.CreateDirectory(Path.Combine(path, "Mods"));
    File.WriteAllText(Path.Combine(path, "d3dx.ini"), "[Include]\ninclude_recursive = Mods\nexclude_recursive = DISABLED*\n");
    File.WriteAllText(Path.Combine(path, "d3d11.dll"), "fixture-not-a-loader");
    File.WriteAllText(Path.Combine(path, "Mods", "unrelated.ini"), "; protected fixture");
    return path;
}

InstallablePackage package = InstallablePackage.FromRuntimeArchive(File.ReadAllBytes(args[0]));
bool hasPreparation;
bool compact;
int guardCount;
using (ZipArchive payload = ZipFile.OpenRead(args[0]))
{
    compact = payload.GetEntry("Licenses/GPL-3.0.txt") is not null;
    hasPreparation = payload.Entries.Any(entry => entry.FullName == "OutfitPreparation.ini" ||
        entry.FullName.EndsWith("/OutfitPreparation.ini", StringComparison.Ordinal));
    guardCount = payload.Entries.Count(entry => entry.FullName.StartsWith("InputGuard/", StringComparison.Ordinal) &&
        !entry.FullName.EndsWith('/'));
    if (compact && guardCount != 0) guardCount++;
}
string efmi = Efmi("fresh");
Dictionary<string, (string Hash, long Time)> protectedFiles = new();
foreach (string file in new[] { "d3dx.ini", "d3d11.dll", "Mods/unrelated.ini" })
{
    string path = Path.Combine(efmi, file);
    protectedFiles.Add(path, (Digest(path), File.GetLastWriteTimeUtc(path).Ticks));
}
InstallationPreview preview = package.Preview(efmi);
Check(!preview.IsUpgrade && preview.FileCount == (hasPreparation ? 15 : 14) + guardCount + (compact ? 2 : 0),
    "Fresh preview owns the complete reviewed runtime");
InstallationResult installed = package.Install(preview, requireStopped: false);
if (guardCount != 0)
{
    string guardRoot = Path.Combine(installed.RuntimeDirectory, "InputGuard");
    Check(Directory.EnumerateFiles(guardRoot).Count() == (compact ? 2 : 5) &&
        File.Exists(Path.Combine(installed.RuntimeDirectory, compact
            ? "Licenses/MINHOOK-LICENSE.txt" : "InputGuard/MINHOOK-LICENSE.txt")),
        "Installer carries the complete optional Alt input module and licenses");
    using MemoryStream incompleteBytes = new();
    using (ZipArchive source = ZipFile.OpenRead(args[0]))
    using (ZipArchive incomplete = new(incompleteBytes, ZipArchiveMode.Create, leaveOpen: true))
    {
        foreach (ZipArchiveEntry entry in source.Entries)
        {
            if (entry.FullName == "InputGuard/EndfieldJiggleInputGuard.dll" || entry.FullName.EndsWith('/')) continue;
            using Stream input = entry.Open();
            using Stream output = incomplete.CreateEntry(entry.FullName).Open();
            input.CopyTo(output);
        }
    }
    Reject(() => InstallablePackage.FromRuntimeArchive(incompleteBytes.ToArray()),
        "Incomplete input module is rejected before installation");

    string testEfmi = Efmi("XXMI 中文路径");
    string config = Path.Combine(Path.GetDirectoryName(testEfmi)!, XxmiDiagnostics.ConfigName);
    string mod = Path.Combine(testEfmi, "Mods", "互动", "Touch");
    ZipFile.ExtractToDirectory(args[0], mod);
    string dll = Path.Combine(mod, "InputGuard", "EndfieldJiggleInputGuard.dll");
    string previous = Path.Combine(testEfmi, "Mods", "old", "InputGuard", Path.GetFileName(dll));
    string other = Path.Combine(testEfmi, "Other.dll");
    void WriteConfig(bool enabled, string libraries, string folder = "EFMI/") =>
        File.WriteAllText(config, JsonSerializer.Serialize(new
        {
            Importers = new { EFMI = new { Importer = new { importer_folder = folder,
                extra_libraries_enabled = enabled, extra_libraries = libraries,
                extra_libraries_signature = "preserve", run_post_load_enabled = false },
                Migoto = new { unsafe_mode = false } }, Other = new { keep = 9 } },
            Launcher = new { active_importer = "Other", unrelated = "参数" },
        }));
    XxmiStartupPreview Setup(bool enable = true) => package.PreviewStartup(testEfmi, config, enable);
    WriteConfig(false, "");
    string originalConfig = Digest(config);
    XxmiStartupPreview first = Setup();
    Check(first.Changed && !first.WasEnabled && first.After == dll && Digest(config) == originalConfig,
        "Read-only preview finds nested module with relative importer path");
    string saved = package.ApplyStartup(first);
    Check(Digest(saved) == originalConfig && !Setup().Changed && Setup().WasEnabled,
        "One-time setup keeps an exact backup and repeated setup is a no-op");
    JsonNode changedConfig = JsonNode.Parse(File.ReadAllText(config))!;
    var importer = changedConfig["Importers"]!["EFMI"]!["Importer"]!;
    importer["extra_libraries"] = "";
    importer["extra_libraries_enabled"] = false;
    Check(JsonNode.DeepEquals(changedConfig, JsonNode.Parse(File.ReadAllText(saved))),
        "No signature, unsafe mode, other launcher setting or unrelated importer changed");
    Reject(() => package.ApplyStartup(Setup()), "No-op does not create another transaction");
    package.ApplyStartup(Setup(false));
    Check(!Setup().WasEnabled && !Setup().HasEntry, "Removing only entry turns off custom libraries");
    WriteConfig(true, dll.Replace('\\', '/') + "\r\n" + other);
    Check(!Setup().Changed, "Equivalent path and CRLF keep the already signed library list intact");
    WriteConfig(true, other + "\n" + previous + "\n" + dll, testEfmi);
    package.ApplyStartup(Setup());
    Check(Setup().Before == other + "\n" + dll, "Update old path once without dropping other libraries");
    package.ApplyStartup(Setup(false));
    Check(Setup().Before == other && Setup().WasEnabled, "Remove leaves remaining enabled library intact");
    WriteConfig(false, other);
    Reject(() => Setup(), "Do not activate unrelated disabled libraries");
    WriteConfig(true, Path.Combine(root, "unowned", Path.GetFileName(dll)));
    Reject(() => Setup(), "Unknown same-name module cannot be silently replaced");
    WriteConfig(false, "", efmi);
    Reject(() => Setup(), "Mismatched EFMI profile is rejected");
    File.WriteAllText(config, "{\"Importers\":");
    Reject(() => Setup(), "Malformed config cannot be overwritten");
    WriteConfig(false, previous);
    var stale = Setup();
    WriteConfig(true, other);
    string concurrent = Digest(config);
    Reject(() => package.ApplyStartup(stale), "Changed config invalidates preview");
    Check(Digest(config) == concurrent, "Concurrent changes preserved");
    var intact = Setup();
    File.AppendAllText(dll, "tampered");
    Reject(() => package.ApplyStartup(intact), "Module replacement invalidates consent");
    WriteConfig(true, dll);
    File.Delete(dll);
    package.ApplyStartup(Setup(false));
    Check(!Setup(false).HasEntry, "Stale path can be removed after library deletion");
}
if (compact)
{
    Check(File.Exists(Path.Combine(installed.RuntimeDirectory, "README.txt")) &&
        File.Exists(Path.Combine(installed.RuntimeDirectory, "Licenses", "GPL-3.0.txt")) &&
        !Directory.EnumerateFiles(installed.RuntimeDirectory, "*.md", SearchOption.AllDirectories).Any() &&
        !File.Exists(Path.Combine(installed.RuntimeDirectory, "JiggleForge-LICENSE")),
        "Compact installation keeps one README and licenses outside executable directories");
    using MemoryStream missingNotices = new();
    using (ZipArchive source = ZipFile.OpenRead(args[0]))
    using (ZipArchive incomplete = new(missingNotices, ZipArchiveMode.Create, leaveOpen: true))
    {
        foreach (ZipArchiveEntry entry in source.Entries)
        {
            if (entry.FullName == "Licenses/THIRD-PARTY-NOTICES.txt" || entry.FullName.EndsWith('/')) continue;
            using Stream input = entry.Open();
            using Stream output = incomplete.CreateEntry(entry.FullName).Open();
            input.CopyTo(output);
        }
    }
    Reject(() => InstallablePackage.FromRuntimeArchive(missingNotices.ToArray()),
        "Compact package cannot silently omit upstream notices");
}
bool unifiedInput = File.ReadAllText(Path.Combine(installed.RuntimeDirectory, "EndfieldJiggle.ini"))
    .Contains("global $input_profile = 3", StringComparison.Ordinal);
Check(new RuntimeSettingsStore(installed.RuntimeDirectory).Read().Settings.DefaultEnabled == unifiedInput,
    "Fresh installation retains the package's startup default");
Check(InstallablePackage.HasRestorableInstallation(installed.RuntimeDirectory) &&
      installed.BackupDirectory.StartsWith(Path.Combine(efmi, "EndfieldJiggleBackups")),
    "Recovery record and backups stay outside recursively loaded Mods");
Check(Directory.EnumerateDirectories(Path.Combine(efmi, "Mods")).Count() == 1,
    "Installation creates only one runtime Mod");
foreach ((string path, (string hash, long time)) in protectedFiles)
    Check(Digest(path) == hash && File.GetLastWriteTimeUtc(path).Ticks == time,
        "Global loader and unrelated files untouched: " + Path.GetFileName(path));
Reject(() => package.Install(preview, requireStopped: false), "Stale install preview is rejected");
RuntimeSettingsStore store = new(installed.RuntimeDirectory);
RuntimeSettingsSnapshot original = store.Read();
TouchSettings changed = original.Settings with
{
    DefaultEnabled = true,
    Toggle = new KeyBinding("VK_F8", Alt: true),
    Physics = new PhysicsSettings(0.22m, 0.03m, 1.2m),
};
store.Apply(changed, original.Fingerprint, requireStopped: false);
Dictionary<string, (string Hash, long Time)> configured = new();
foreach (string name in new[] { "EndfieldJiggle.ini", "Passes.ini", "Outfits.ini" })
{
    string path = Path.Combine(store.Root, name);
    configured[path] = (Digest(path), File.GetLastWriteTimeUtc(path).Ticks);
}
InstallationResult upgrade = package.Install(package.Preview(efmi), requireStopped: false);
Check(upgrade.SettingsPreserved && new RuntimeSettingsStore(store.Root).Read().Settings == changed,
    "Upgrade preserves default-enabled state, custom keys and physics");
InstallablePackage.RestoreInstallation(store.Root, requireStopped: false);
foreach ((string path, (string hash, long time)) in configured)
    Check(Digest(path) == hash && File.GetLastWriteTimeUtc(path).Ticks == time,
        "Restore recovers original configured bytes and timestamp: " + Path.GetFileName(path));

string tamper = Efmi("tamper");
InstallationResult tampered = package.Install(package.Preview(tamper), requireStopped: false);
string shader = Directory.EnumerateFiles(Path.Combine(tampered.RuntimeDirectory, "shaders"), "*.hlsl").First();
File.AppendAllText(shader, "\n; external edit");
Reject(() => package.Preview(tamper), "Unknown shader modifications block upgrade");
Reject(() => InstallablePackage.RestoreInstallation(tampered.RuntimeDirectory, requireStopped: false),
    "Externally modified installed files block recovery");

string freshRestore = Efmi("restore-fresh");
InstallationResult fresh = package.Install(package.Preview(freshRestore), requireStopped: false);
InstallablePackage.RestoreInstallation(fresh.RuntimeDirectory, requireStopped: false);
Check(!File.Exists(Path.Combine(fresh.RuntimeDirectory, "EndfieldJiggle.ini")) &&
      File.Exists(Path.Combine(freshRestore, "Mods", "unrelated.ini")),
    "Fresh recovery removes only owned installed files");
if (guardCount != 0)
    Check(!Directory.Exists(Path.Combine(fresh.RuntimeDirectory, "InputGuard")) ||
        !Directory.EnumerateFiles(Path.Combine(fresh.RuntimeDirectory, "InputGuard")).Any(),
        "Fresh recovery removes optional input module files");

string locked = Efmi("locked");
string target = Path.Combine(locked, "Mods", "EndfieldJiggleEFMI");
Directory.CreateDirectory(target);
using (ZipArchive archive = ZipFile.OpenRead(args[0]))
{
    ZipArchiveEntry entryPoint = archive.Entries.Single(entry => entry.FullName == "EndfieldJiggle.ini" ||
        entry.FullName.EndsWith("/EndfieldJiggle.ini", StringComparison.Ordinal));
    string prefix = entryPoint.FullName[..^"EndfieldJiggle.ini".Length];
    foreach (ZipArchiveEntry entry in archive.Entries)
    {
        if (!entry.FullName.StartsWith(prefix, StringComparison.Ordinal) || entry.FullName.EndsWith('/')) continue;
        string name = entry.FullName[prefix.Length..];
        if (name is not ("EndfieldJiggle.ini" or "Passes.ini" or "Outfits.ini" or "OutfitPreparation.ini" or "JiggleForge-LICENSE" or "Licenses/GPL-3.0.txt") &&
            !name.StartsWith("shaders/", StringComparison.Ordinal)) continue;
        if (name.Contains("..") || name.Contains("Configurator/")) throw new Exception("Unsafe fixture archive");
        string path = Path.Combine(target, name);
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        using Stream input = entry.Open();
        using FileStream output = File.Create(path);
        input.CopyTo(output);
    }
}
string endfield = Path.Combine(target, "EndfieldJiggle.ini");
string passes = Path.Combine(target, "Passes.ini");
File.WriteAllText(endfield, File.ReadAllText(endfield).Replace("global $enabled = 0", "global $enabled = 1"),
    new UTF8Encoding(false));
File.AppendAllText(passes, "\n; Fixture difference exercises rollback of a locked owned INI.\n",
    new UTF8Encoding(false));
string endfieldHash = Digest(endfield);
DateTime endfieldTime = File.GetLastWriteTimeUtc(endfield);
InstallationPreview lockedPreview = package.Preview(locked);
using (FileStream blocked = new(passes, FileMode.Open, FileAccess.Read, FileShare.Read))
    Reject(() => package.Install(lockedPreview, requireStopped: false), "Locked target triggers transaction rollback");
Check(Digest(endfield) == endfieldHash && File.GetLastWriteTimeUtc(endfield) == endfieldTime,
    "Failed upgrade restores prior runtime bytes and timestamp");
string nested = Path.Combine(target, "nested");
Directory.CreateDirectory(nested);
File.WriteAllText(Path.Combine(nested, "unexpected.ini"), "[Constants]\nglobal $x = 1");
Reject(() => package.Preview(locked), "Unknown nested active INI blocks upgrade");
File.Move(Path.Combine(nested, "unexpected.ini"), Path.Combine(nested, "unexpected.ini.bak"));
File.WriteAllText(Path.Combine(target, "unexpected.ini"), "[Constants]\nglobal $x = 1");
Reject(() => package.Preview(locked), "Unknown active runtime INI is not overwritten");
Reject(() => package.Preview(root), "Non-EFMI destination is rejected");

if (args.Length > 1 && hasPreparation)
{
    string priorModEfmi = Efmi("unreceipted-prior-mod");
    string priorModRuntime = Path.Combine(priorModEfmi, "Mods", "EndfieldJiggleEFMI");
    Directory.CreateDirectory(priorModRuntime);
    ZipFile.ExtractToDirectory(args[1], priorModRuntime);
    if (File.Exists(Path.Combine(priorModRuntime, "EndfieldJiggle.ini")))
    {
        Check(!InstallablePackage.HasRestorableInstallation(priorModRuntime),
            "Extracted flat Mod has no installation receipt");
        InstallationPreview priorModPreview = package.Preview(priorModEfmi);
        Check(priorModPreview.IsUpgrade, "Unreceipted prior Mod runtime is recognized as an upgrade");
        InstallationResult priorModUpgrade = package.Install(priorModPreview, requireStopped: false);
        using ZipArchive targetArchive = ZipFile.OpenRead(args[0]);
        using Stream outfits = targetArchive.GetEntry("Outfits.ini")!.Open();
        Check(InstallablePackage.HasRestorableInstallation(priorModUpgrade.RuntimeDirectory) &&
            Digest(Path.Combine(priorModUpgrade.RuntimeDirectory, "Outfits.ini")) ==
                Convert.ToHexString(SHA256.HashData(outfits)), "Upgrade installs the packaged outfit bridge");
    }

    if (args.Length > 2)
    {
        string standaloneEfmi = Efmi("unreceipted-v027c-standalone");
        string standaloneRuntime = Path.Combine(standaloneEfmi, "Mods", "EndfieldJiggleEFMI");
        using ZipArchive standalone = ZipFile.OpenRead(args[2]);
        ZipArchiveEntry[] entryPoints = standalone.Entries.Where(entry =>
            entry.FullName.EndsWith("/EndfieldJiggle.ini", StringComparison.Ordinal)).ToArray();
        if (entryPoints.Length != 1) throw new Exception("Standalone fixture has no unique runtime root.");
        string prefix = entryPoints[0].FullName[..^"EndfieldJiggle.ini".Length];
        foreach (ZipArchiveEntry entry in standalone.Entries.Where(entry =>
                     entry.FullName.StartsWith(prefix, StringComparison.Ordinal) && !entry.FullName.EndsWith('/')))
        {
            string relative = entry.FullName[prefix.Length..];
            if (Path.IsPathRooted(relative) || relative.Split(['/', '\\']).Any(part =>
                    part is "" or "." or ".." || part.Contains(':')))
                throw new Exception("Invalid standalone runtime path: " + relative);
            string destination = Path.Combine(standaloneRuntime, relative.Replace('/', Path.DirectorySeparatorChar));
            Directory.CreateDirectory(Path.GetDirectoryName(destination)!);
            using Stream input = entry.Open();
            using FileStream output = File.Create(destination);
            input.CopyTo(output);
        }
        Check(!InstallablePackage.HasRestorableInstallation(standaloneRuntime) &&
              Digest(Path.Combine(standaloneRuntime, "README.txt")) ==
                  "C9DE518B98D669C44FDAF2E1F6C0A2486A0370E4970617BEDDF938E5C88D6D73" &&
              Digest(Path.Combine(standaloneRuntime, "Licenses", "THIRD-PARTY-NOTICES.txt")) ==
                  "611279C5828D756ED9FE0B3EB12A1C8E1B6BDB45BB344B2ED8C4DC321BA83D4C",
            "Published v0.2.7c standalone fixture retains its reviewed documentation");
        InstallationPreview standalonePreview = package.Preview(standaloneEfmi);
        Check(standalonePreview.IsUpgrade, "Unreceipted standalone runtime is recognized as an upgrade");
        InstallationResult standaloneUpgrade = package.Install(standalonePreview, requireStopped: false);
        Check(InstallablePackage.HasRestorableInstallation(standaloneUpgrade.RuntimeDirectory) &&
              Digest(Path.Combine(standaloneUpgrade.RuntimeDirectory, "README.txt")) !=
                  "C9DE518B98D669C44FDAF2E1F6C0A2486A0370E4970617BEDDF938E5C88D6D73",
            "Standalone upgrade replaces known docs and writes a receipt");
    }

    string legacyEfmi = Efmi("legacy-upgrade");
    InstallablePackage legacy = InstallablePackage.FromRuntimeArchive(File.ReadAllBytes(args[1]));
    InstallationResult legacyInstall = legacy.Install(legacy.Preview(legacyEfmi), requireStopped: false);
    RuntimeSettingsStore legacyStore = new(legacyInstall.RuntimeDirectory);
    legacyStore.Apply(changed, legacyStore.Read().Fingerprint, requireStopped: false);
    string oldPasses = Digest(Path.Combine(legacyStore.Root, "Passes.ini"));
    string oldOutfits = Digest(Path.Combine(legacyStore.Root, "Outfits.ini"));
    string oldRuntime = Digest(Path.Combine(legacyStore.Root, "EndfieldJiggle.ini"));
    string preparationPath = Path.Combine(legacyStore.Root, "OutfitPreparation.ini");
    string? oldPreparation = File.Exists(preparationPath) ? Digest(preparationPath) : null;
    InstallationResult migrated = package.Install(package.Preview(legacyEfmi), requireStopped: false);
    Check(migrated.SettingsPreserved && new RuntimeSettingsStore(migrated.RuntimeDirectory).Read().Settings == changed &&
          File.Exists(Path.Combine(migrated.RuntimeDirectory, "OutfitPreparation.ini")),
        "Previous installation upgrades with settings preserved and preparation installed");
    InstallablePackage.RestoreInstallation(migrated.RuntimeDirectory, requireStopped: false);
    Check((oldPreparation is null ? !File.Exists(preparationPath) :
              File.Exists(preparationPath) && Digest(preparationPath) == oldPreparation) &&
          Digest(Path.Combine(legacyStore.Root, "EndfieldJiggle.ini")) == oldRuntime &&
          Digest(Path.Combine(legacyStore.Root, "Passes.ini")) == oldPasses &&
          Digest(Path.Combine(legacyStore.Root, "Outfits.ini")) == oldOutfits &&
          new RuntimeSettingsStore(legacyStore.Root).Read().Settings == changed,
        "Migration restore recovers the prior runtime and its original preparation presence and bytes");
}

File.WriteAllText(Path.Combine(root, "test-report.json"), JsonSerializer.Serialize(new
{
    passed = checks.Count, checks, liveInstallationModified = false, inGameVerified = false,
}, new JsonSerializerOptions { WriteIndented = true }));
Console.WriteLine($"PASS: {checks.Count} installer checks. Report: {root}");
