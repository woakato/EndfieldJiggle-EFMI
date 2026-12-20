[CmdletBinding()]
param([Parameter(Mandatory)][string]$ModZipPath)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
Import-Module (Join-Path $PSScriptRoot 'OutfitRuntime.Common.psm1') -Force
$archive = [IO.Compression.ZipFile]::OpenRead((Resolve-Path -LiteralPath $ModZipPath).Path)
try {
    $texts = @{}
    $roots = @($archive.Entries | Where-Object {
        $_.FullName -ceq 'EndfieldJiggle.ini' -or $_.FullName.EndsWith('/EndfieldJiggle.ini')
    })
    if ($roots.Count -ne 1) { throw 'Release must contain one runtime root.' }
    $prefix = $roots[0].FullName.Substring(0, $roots[0].FullName.Length - 'EndfieldJiggle.ini'.Length)
    $files = @($archive.Entries | Where-Object {
        $_.FullName.StartsWith($prefix, [StringComparison]::Ordinal) -and
        $_.FullName.Substring($prefix.Length) -match '^(EndfieldJiggle\.ini|Passes\.ini|Outfits\.ini|OutfitPreparation\.ini|JiggleForge-LICENSE|Licenses/GPL-3\.0\.txt|shaders/[^/]+\.(hlsl|bin))$'
    })
    $preparation = $archive.GetEntry($prefix + 'OutfitPreparation.ini')
    $expectedCount = if ($preparation) { 15 } else { 14 }
    if ($files.Count -ne $expectedCount) { throw 'Release must include the complete native/outfit runtime.' }
    if ($preparation) {
        $stream = $preparation.Open()
        try { $digest = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($stream)) }
        finally { $stream.Dispose() }
        if ($digest -cne 'D0EC67C88CE25120532D10C50232F5A6E11944745B4740B5B38712E5E8C094E1') {
            throw 'Unreviewed early outfit preparation rules.'
        }
    }
    foreach ($name in @('EndfieldJiggle.ini','Passes.ini','Outfits.ini')) {
        $entry = @($files | Where-Object { $_.FullName -ceq ($prefix + $name) })
        if ($entry.Count -ne 1) { throw "Missing/duplicate release INI: $name" }
        $reader = [IO.StreamReader]::new($entry[0].Open())
        try { $texts[$name]=$reader.ReadToEnd() } finally { $reader.Dispose() }
    }
} finally { $archive.Dispose() }
$runtime=$texts['EndfieldJiggle.ini']
$passes=$texts['Passes.ini']
$outfits=$texts['Outfits.ini']
if ($outfits.Contains('global $outfit_slot = 0') -ne [bool]$preparation) {
    throw 'The outfit bridge and early preparation file must be installed together.'
}
Assert-NativeOutfitBridge $runtime $passes $outfits
$checks = 1
function RejectBridge([string]$Runtime,[string]$Passes,[string]$Outfits) {
    $rejected=$false
    try { Assert-NativeOutfitBridge $Runtime $Passes $Outfits } catch { $rejected=$true }
    if (!$rejected) { throw 'A bridge regression escaped the release gate.' }
}
RejectBridge ($runtime.Replace('if $outfit_active','if $outfit_disabled')) $passes $outfits
RejectBridge $runtime ($passes.Replace('if !$outfit_seen &&','if ')) $outfits
RejectBridge $runtime $passes ($outfits.Replace('hash = 1479b2b594b9c91a','hash = 0000000000000000'))
RejectBridge $runtime $passes ($outfits.Replace('allow_duplicate_hash = true','filter_index = 999'))
RejectBridge ($runtime.Replace(' || ($ui_mouse && !$drag) ||',' || $ui_mouse ||')) $passes $outfits
foreach ($call in @('run = CommandListBeginOutfitDraw','post run = CommandListEndOutfitDraw')) {
    RejectBridge $runtime $passes ($outfits.Replace('[ShaderOverrideEJOutfitProgram5]',
        '[ShaderOverrideEJOutfitProgram5]' + [Environment]::NewLine + $call))
}
$checks += 7
if ($runtime -match '(?m)^global \$input_profile = 3\r?$') {
    foreach ($required in @(
        'global $enabled = 1', 'key = no_ctrl no_shift alt VK_LBUTTON',
        "[KeyToggle]`nkey = ctrl shift no_alt VK_F9",
        "[CommandListToggleTouch]`n`$enabled = !`$enabled`n`$diagnostic = 0`n`$notice_until = 0",
        'run = CommandListFrameCursor', 'x241 = $drag && $pick_drag', 'y241 = 0', '    $pick_drag = $drag'
    )) {
        if (!$runtime.Replace("`r`n","`n").Contains($required)) { throw "Incomplete unified input profile: $required" }
    }
    if ($runtime.Contains('[KeyWorldCursorMapping]')) { throw 'Unified input must not require a scene toggle.' }
} elseif ($runtime -notmatch '(?m)^global \$enabled = 0\r?$') {
    throw 'Legacy releases must retain default-off startup.'
}
if ($runtime -notmatch '(?m)^key = VK_LBUTTON\r?$') { throw 'Mouse navigation must work with custom chords.' }
if ($outfits -notmatch 'vs-t119 = ref ResourceSavedOutfitVsControl') { throw 'Outfit draws must restore foreign SRVs.' }
$checks += 3
Write-Output "PASS: $checks release regression checks, including missing bridge, wrong program and input-liveness negative controls."
