[CmdletBinding(DefaultParameterSetName='Report')]
param(
    [Parameter(Mandatory,ParameterSetName='Report')][string]$RuntimeReportPath,
    [Parameter(Mandatory,ParameterSetName='Published')][string]$PublishedModZipPath,
    [Parameter(Mandatory)][string]$DotnetPath,
    [Parameter(Mandatory)][string]$OutputDirectory,
    [string]$PreviousModZipPath,
    [string]$PreviousStandaloneZipPath,
    [string]$InputGuardReportPath,
    [ValidatePattern('^v\d+\.\d+\.\d+[a-z]?$')][string]$Version = 'v0.2.8'
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath "$PSScriptRoot\..").Path
Import-Module (Join-Path $PSScriptRoot 'Universal.Common.psm1') -Force
$build = Assert-UniversalPath (Join-Path $root 'reports') ([IO.Path]::GetFullPath($OutputDirectory))
if (Test-Path -LiteralPath $build) { throw 'Preserve previous release evidence.' }
function Get-ReviewedFiles($runtimeReport) {
$unifiedInput = $runtimeReport.PSObject.Properties['kind'] -and
    $runtimeReport.kind -ceq 'unified-alt-input-candidate'
$outfitReceiver = $unifiedInput -or ($runtimeReport.PSObject.Properties['buildKind'] -and
    $runtimeReport.buildKind -ceq 'outfit-structural-receiver-candidate')
if ($unifiedInput) {
    if (!$runtimeReport.nativePickerBytesAndTimesPreserved -or !$runtimeReport.defaultEnabled -or
        $runtimeReport.dragKey -cne 'no_ctrl no_shift alt VK_LBUTTON' -or
        $runtimeReport.toggleKey -cne 'ctrl shift no_alt VK_F9' -or
        @($runtimeReport.changedRuntimeFiles).Count -ne 1 -or
        $runtimeReport.changedRuntimeFiles[0] -cne 'EndfieldJiggle.ini') {
        throw 'Use the accepted Alt-plus-mouse runtime with the original solver and pickers.'
    }
    foreach ($pair in @(
        @('Passes.ini','104CBCB3C2614C1219670C8D598C72A90DEAED756F235D42EB072D9929C509ED'),
        @('shaders\step_cs.cs_5_0.8000.bin','1F6AD269CE6165FF5718F85FB8A7979724BD57044B85EC5EC9FC41AD13F11C2C')
    )) {
        if (@($runtimeReport.files | Where-Object {
            $_.path.Replace('/','\') -ceq $pair[0] -and $_.sha256 -ceq $pair[1]
        }).Count -ne 1) { throw 'The accepted rendering rules and original solver must remain unchanged.' }
    }
} elseif ($runtimeReport.buildKind -ceq 'structural-native-receiver-candidate' -or $outfitReceiver) {
    if ($runtimeReport.surfaceRuleCount -ne 28 -or $runtimeReport.geometryRuleCount -ne 14 -or
        !$runtimeReport.legacyRulesPreserved -or !$runtimeReport.pickerBytesAndTimesPreserved -or
        @($runtimeReport.files | Where-Object {
            $_.path -ceq 'Passes.ini' -and
            $_.sha256 -ceq '104CBCB3C2614C1219670C8D598C72A90DEAED756F235D42EB072D9929C509ED'
        }).Count -ne 1) {
        throw 'Use the reviewed structural receiver runtime.'
    }
} elseif ($runtimeReport.buildKind -cne 'skin-pass-coverage-candidate' -or $runtimeReport.passes.Count -ne 13) {
    throw 'Use a reviewed skin-pass or structural receiver runtime.'
}
if ($outfitReceiver) {
    foreach ($pair in @(
        @('Outfits.ini','DC5E5464F7C2F05960886AF9FDD099889443A59224DF34E40AC1956D698A40E3'),
        @('OutfitPreparation.ini','D0EC67C88CE25120532D10C50232F5A6E11944745B4740B5B38712E5E8C094E1')
    )) {
        if (@($runtimeReport.files | Where-Object { $_.path -ceq $pair[0] -and $_.sha256 -ceq $pair[1] }).Count -ne 1) {
            throw 'Use the GPU-validated outfit receiver files.'
        }
    }
}
$runtimeFiles = @($runtimeReport.files | Where-Object {
    $_.path.Replace('\','/') -cmatch '^(EndfieldJiggle\.ini|Passes\.ini|Outfits\.ini|OutfitPreparation\.ini|JiggleForge-LICENSE|shaders/[^/]+\.(hlsl|bin))$'
})
$expectedRuntimeCount = if ($outfitReceiver) { 15 } else { 14 }
if ($runtimeFiles.Count -ne $expectedRuntimeCount) { throw 'Unexpected reviewed runtime file set.' }
return $runtimeFiles
}
if ($Version -ceq 'v0.2.8' -and !$InputGuardReportPath) { throw 'v0.2.8 requires a tested InputGuard build.' }
if ($PublishedModZipPath) {
    $baseline = (Resolve-Path -LiteralPath $PublishedModZipPath).Path
    $publishedHash = 'EAC18772A002F8107144EBBF71F2FFC017247B4855264E08F39875F842FA0C63'
    if ($Version -cnotin @('v0.2.7b','v0.2.7c','v0.2.7e','v0.2.8') -or
        (Get-FileHash -LiteralPath $baseline).Hash -cne $publishedHash) {
        throw 'Package refresh requires the original published v0.2.7b pure Mod.'
    }
    $runtimeDirectory = Join-Path $build 'published-mod'
    [IO.Compression.ZipFile]::ExtractToDirectory($baseline, $runtimeDirectory)
    $runtimeFiles = @(Get-ChildItem -LiteralPath $runtimeDirectory -File -Recurse | ForEach-Object {
        $relative = [IO.Path]::GetRelativePath($runtimeDirectory,$_.FullName).Replace('\','/')
        if ($relative -cmatch '^(shaders/|[^/]+\.ini$|Licenses/GPL-3\.0\.txt$)') {
            [ordered]@{ path=$relative; sha256=(Get-FileHash -LiteralPath $_.FullName).Hash }
        }
    })
    if ($runtimeFiles.Count -ne 15) { throw 'Unexpected published runtime layout.' }
} else {
    $runtimeReport = Get-Content -Raw -LiteralPath $RuntimeReportPath | ConvertFrom-Json
    $runtimeFiles = @(Get-ReviewedFiles $runtimeReport)
    $runtimeDirectory = $runtimeReport.packageDirectory
}
$expectedRuntimeCount = $runtimeFiles.Count
$mod = Join-Path $build 'mod'
New-Item -ItemType Directory -Path $mod | Out-Null
New-Item -ItemType Directory -Path (Join-Path $mod 'Licenses') | Out-Null
foreach ($file in $runtimeFiles) {
    $source = Assert-UniversalPath $runtimeDirectory (Join-Path $runtimeDirectory $file.path)
    if ((Get-FileHash -LiteralPath $source).Hash -cne $file.sha256) { throw "Runtime payload changed: $($file.path)" }
    $relative = if ($file.path -ceq 'JiggleForge-LICENSE') { 'Licenses\GPL-3.0.txt' } else { $file.path }
    $target = Assert-UniversalPath $mod (Join-Path $mod $relative)
    New-Item -ItemType Directory -Path (Split-Path -Parent $target) -Force | Out-Null
    Copy-Item -LiteralPath $source -Destination $target
    [IO.File]::SetLastWriteTimeUtc($target, [IO.File]::GetLastWriteTimeUtc($source))
}
if ((Get-FileHash -LiteralPath (Join-Path $mod 'Licenses\GPL-3.0.txt')).Hash -cne
    (Get-FileHash -LiteralPath (Join-Path $root 'LICENSE')).Hash) {
    throw 'Project and upstream GPL texts differ; retain both instead of deduplicating.'
}
foreach ($pair in @(
    @('THIRD-PARTY-NOTICES.md','Licenses\THIRD-PARTY-NOTICES.txt'),
    @('docs\package\README-Mod-zh-CN.txt','README.txt')
)) { Copy-Item -LiteralPath (Join-Path $root $pair[0]) -Destination (Join-Path $mod $pair[1]) }
$guardCount = 0
if ($PublishedModZipPath -and !$InputGuardReportPath) {
    Copy-Item -LiteralPath (Join-Path $runtimeDirectory 'InputGuard') -Destination $mod -Recurse
    Copy-Item -LiteralPath (Join-Path $runtimeDirectory 'Licenses\MINHOOK-LICENSE.txt') -Destination (Join-Path $mod 'Licenses')
    $guardCount = 3
} elseif ($InputGuardReportPath) {
    $guard = Get-Content -Raw -LiteralPath $InputGuardReportPath | ConvertFrom-Json
    $expectedGuard = @('EndfieldJiggleInputGuard.exe','EndfieldJiggleInputGuard.dll',
        'MINHOOK-LICENSE.txt','LICENSE','README-zh-CN.md')
    if ($guard.kind -cne 'alt-input-guard' -or $guard.inputMode -cne 'hold-alt' -or
        ($Version -ceq 'v0.2.8' -and $guard.version -cne $Version) -or
        $guard.changesCameraMatrices -or $guard.changesGameTime -or
        @($guard.files).Count -ne $expectedGuard.Count -or
        @(Compare-Object $expectedGuard @($guard.files.path) -CaseSensitive).Count) {
        throw 'Unexpected input guard build report.'
    }
    $guardTarget = Join-Path $mod 'InputGuard'
    New-Item -ItemType Directory -Path $guardTarget | Out-Null
    foreach ($file in $guard.files) {
        $source = Join-Path $guard.packageDirectory $file.path
        if ((Get-FileHash -LiteralPath $source).Hash -cne $file.sha256) { throw 'Input guard payload changed.' }
        if ($file.path -cin @('EndfieldJiggleInputGuard.exe','EndfieldJiggleInputGuard.dll')) {
            Copy-Item -LiteralPath $source -Destination $guardTarget
        } elseif ($file.path -ceq 'MINHOOK-LICENSE.txt') {
            Copy-Item -LiteralPath $source -Destination (Join-Path $mod 'Licenses\MINHOOK-LICENSE.txt')
        } elseif ($file.path -ceq 'LICENSE' -and
            $file.sha256 -cne (Get-FileHash -LiteralPath (Join-Path $mod 'Licenses\GPL-3.0.txt')).Hash) {
            throw 'Input guard GPL differs from the shared license.'
        }
    }
    $guardCount = 3
}
$modZip = Join-Path $build "EndfieldJiggleEFMI-$Version-win64.zip"
[IO.Compression.ZipFile]::CreateFromDirectory($mod, $modZip, [IO.Compression.CompressionLevel]::Optimal, $false)
& (Join-Path $PSScriptRoot 'Test-ReleaseRegression.ps1') -ModZipPath $modZip
foreach ($test in @('Configurator','Installation','Discovery','OutfitAdapter')) {
    $testArguments = @($modZip)
    if ($test -ceq 'Configurator') { $testArguments += (Join-Path $build 'unit-tests') }
    if ($test -ceq 'Installation') {
        if ($PreviousModZipPath) { $testArguments += $PreviousModZipPath }
        if ($PreviousStandaloneZipPath) {
            if (!$PreviousModZipPath) { throw 'Standalone upgrade coverage also requires the previous Mod ZIP.' }
            $testArguments += $PreviousStandaloneZipPath
        }
    }
    if ($test -ceq 'OutfitAdapter') { $testArguments = @($root, $mod) }
    $project = "EndfieldJiggle.$test.Tests"
    & $DotnetPath run --project (Join-Path $root "tests/$project/$project.csproj") `
        --configuration Release -- @testArguments
    if ($LASTEXITCODE -ne 0) { throw "$test release checks failed." }
}
$configLog = @(& (Join-Path $PSScriptRoot 'Build-Configurator.ps1') `
    -DotnetPath $DotnetPath -RuntimeZipPath $modZip -Version $Version)
$configLog | Write-Output
$markers = @($configLog | ForEach-Object { "$_" } | Where-Object { $_.StartsWith('CONFIGURATOR_ZIP=') })
if ($markers.Count -ne 1) { throw 'Missing configurator build output.' }
$configZip = $markers[0].Substring('CONFIGURATOR_ZIP='.Length)
$configBuild = Split-Path -Parent $configZip
$configExe = Join-Path $configBuild 'publish\EndfieldJiggleConfigurator.exe'
$smokePath = Join-Path $build 'configurator-smoke'
$start = [Diagnostics.ProcessStartInfo]::new($configExe)
$start.UseShellExecute = $false
$start.CreateNoWindow = $true
$start.ArgumentList.Add('--smoke-test')
$start.ArgumentList.Add($smokePath)
$process = [Diagnostics.Process]::Start($start)
if (!$process.WaitForExit(60000)) { $process.Kill(); $process.WaitForExit(); throw 'Configurator smoke timed out.' }
if (!(Test-Path -LiteralPath (Join-Path $smokePath 'smoke-report.json'))) {
    $details = Join-Path $smokePath 'smoke-error.txt'
    if (Test-Path -LiteralPath $details) { throw ([IO.File]::ReadAllText($details)) }
    throw "Configurator smoke exited without a report: $($process.ExitCode)"
}
$smoke = Get-Content -Raw -LiteralPath (Join-Path $smokePath 'smoke-report.json') | ConvertFrom-Json
if ($process.ExitCode -ne 0 -or !$smoke.embeddedInstaller -or $smoke.installedFiles -ne ($expectedRuntimeCount + $guardCount + 5) -or !$smoke.stateRecovery -or
    !$smoke.outfitApplyRestore -or !$smoke.installerRestore -or !$smoke.hotSettingsSaveRestore -or
    !$smoke.profiles -or !$smoke.modLibrary -or !$smoke.xxmiStartup -or $smoke.screenshots -ne 10 -or $smoke.liveInstallationModified) {
    throw 'Configurator failed an isolated workflow gate.'
}
$dropin = Join-Path $build 'drop-in'
Copy-Item -LiteralPath $mod -Destination $dropin -Recurse
$configDirectory = Join-Path $dropin 'Configurator'
New-Item -ItemType Directory -Path $configDirectory | Out-Null
$configArchive = [IO.Compression.ZipFile]::OpenRead($configZip)
try {
    $allowed = @('Configurator/EndfieldJiggleConfigurator.exe','Licenses/DOTNET-LICENSE.txt',
        'Licenses/DOTNET-THIRD-PARTY-NOTICES.txt','Licenses/GPL-3.0.txt',
        'Licenses/THIRD-PARTY-NOTICES.txt','README.txt','SHA256SUMS.txt')
    $seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
    foreach ($entry in $configArchive.Entries) {
        if ($entry.FullName.EndsWith('/')) { continue }
        if ($entry.FullName -cnotin $allowed -or !$seen.Add($entry.FullName)) { throw 'Unexpected configurator archive entry.' }
        if ($entry.FullName -cnotin @('Configurator/EndfieldJiggleConfigurator.exe',
            'Licenses/DOTNET-LICENSE.txt','Licenses/DOTNET-THIRD-PARTY-NOTICES.txt')) { continue }
        $target = Join-Path $dropin $entry.FullName
        [IO.Compression.ZipFileExtensions]::ExtractToFile($entry,$target,$false)
    }
    if ($seen.Count -ne $allowed.Count) { throw 'Incomplete configurator archive.' }
} finally { $configArchive.Dispose() }
$dropinZip = Join-Path $build "EndfieldJiggleEFMI-$Version-drop-in-win64.zip"
[IO.Compression.ZipFile]::CreateFromDirectory($dropin, $dropinZip, [IO.Compression.CompressionLevel]::Optimal, $false)
foreach ($file in $runtimeFiles) {
    $relative = if ($file.path -ceq 'JiggleForge-LICENSE') { 'Licenses\GPL-3.0.txt' } else { $file.path }
    if ((Get-FileHash -LiteralPath (Join-Path $dropin $relative)).Hash -cne $file.sha256) {
        throw 'Drop-in runtime differs from the reviewed runtime.'
    }
}
$reportPath = Join-Path $build 'build-report.json'
[ordered]@{
    schema=1; version=$Version; buildKind='flat-mod-and-drop-in'
    runtimeReportPath=if ($RuntimeReportPath) { (Resolve-Path -LiteralPath $RuntimeReportPath).Path }
    runtimeReportSha256=if ($RuntimeReportPath) { (Get-FileHash -LiteralPath $RuntimeReportPath).Hash }
    publishedModZipPath=if ($PublishedModZipPath) { $baseline }
    publishedModSha256=if ($PublishedModZipPath) { $publishedHash }
    modDirectory=$mod; dropInDirectory=$dropin
    modZip=$modZip; modSha256=(Get-FileHash -LiteralPath $modZip).Hash
    dropInZip=$dropinZip; dropInSha256=(Get-FileHash -LiteralPath $dropinZip).Hash
    configuratorZip=$configZip; configuratorSmoke=(Join-Path $smokePath 'smoke-report.json')
    runtimeFiles=$runtimeFiles; runtimeBytesUnchanged=$true
    sharedGplPath='Licenses/GPL-3.0.txt'; documentationLayout='README.txt and Licenses/'
    inputGuardReportPath=$InputGuardReportPath;inputGuardFileCount=$guardCount
    archiveLayout='shaders and runtime INIs directly at archive root'
    liveInstallationModified=$false; githubPublished=$false
} | ConvertTo-Json -Depth 12 | Set-Content -LiteralPath $reportPath -Encoding utf8
Write-Output "FLAT_RELEASE_REPORT=$reportPath"
