[CmdletBinding()]
param(
    [string]$GameDir = "",
    [ValidateSet("copy", "in-place", "")]
    [string]$Mode = "copy",
    [string]$TargetDir = "",
    [switch]$DryRun,
    [switch]$Force,
    [switch]$NonInteractive,
    [switch]$Help
)

$ErrorActionPreference = "Stop"

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path

function Show-Usage {
    @"
usage: install.ps1 [options]

Install the Diablo II: Lord of Destruction 1.13c Magicka Mod.

Options:
  -GameDir <dir>       Diablo II 1.13c game directory (auto-detected from
                       registry or prompted if omitted)
  -Mode <mode>         copy (default) or in-place
  -TargetDir <dir>     Destination for copy mode (default: sibling
                       "Diablo II - Magicka" directory next to the game)
  -DryRun              Show planned actions without modifying files
  -Force               Continue even if D2Client.dll is not version 1.13c
  -NonInteractive      Never prompt (fail instead of asking)
  -Help                Show this help and exit
"@
}

function Write-Say([string]$Message) {
    Write-Host $Message
}

function Write-Warn([string]$Message) {
    Write-Host ("warning: " + $Message) -ForegroundColor Yellow
}

function Fail([string]$Message) {
    Write-Host ("error: " + $Message) -ForegroundColor Red
    exit 1
}

if ($Help) {
    Show-Usage
    exit 0
}

if ($Mode -eq "") {
    $Mode = "copy"
}
$Mode = $Mode.ToLowerInvariant()
if ($Mode -ne "copy" -and $Mode -ne "in-place") {
    Fail "invalid -Mode '$Mode' (expected copy or in-place)"
}

$DryRunFlag = [bool]$DryRun

function Join-PathParts([string]$Base, [string]$Child) {
    return [System.IO.Path]::Combine($Base, $Child)
}

function Normalize-DirPath([string]$Path) {
    if (-not $Path) {
        return $null
    }
    $p = $Path.Trim().Trim('"')
    if (-not $p) {
        return $null
    }
    try {
        $p = [System.IO.Path]::GetFullPath($p)
    } catch {
        return $null
    }
    try {
        if (Test-Path -LiteralPath $p) {
            $item = Get-Item -LiteralPath $p -Force -ErrorAction Stop
            $hops = 0
            while ($item -and $item.Attributes -and
                   (($item.Attributes -band [System.IO.FileAttributes]::ReparsePoint) -ne 0) -and
                   $hops -lt 16) {
                $target = $null
                try { $target = $item.LinkTarget } catch { }
                if (-not $target) { break }
                if (-not [System.IO.Path]::IsPathRooted($target)) {
                    $target = [System.IO.Path]::Combine([System.IO.Path]::GetDirectoryName($item.FullName), $target)
                }
                $item = Get-Item -LiteralPath ([System.IO.Path]::GetFullPath($target)) -Force -ErrorAction Stop
                $hops++
            }
            if ($item -and $item.FullName) {
                $p = $item.FullName
            }
        }
    } catch {
    }
    $root = [System.IO.Path]::GetPathRoot($p)
    if ($root -and $p.Length -gt $root.Length) {
        $p = $p.TrimEnd('\', '/')
    }
    return $p
}

function Test-PathsEqual([string]$A, [string]$B) {
    $na = Normalize-DirPath $A
    $nb = Normalize-DirPath $B
    if (-not $na -or -not $nb) {
        return $false
    }
    return [string]::Equals($na, $nb, [System.StringComparison]::OrdinalIgnoreCase)
}

function Test-PathInside([string]$Parent, [string]$Child) {
    $np = Normalize-DirPath $Parent
    $nc = Normalize-DirPath $Child
    if (-not $np -or -not $nc) {
        return $false
    }
    if ([string]::Equals($np, $nc, [System.StringComparison]::OrdinalIgnoreCase)) {
        return $false
    }
    $prefix = $np
    if (-not ($prefix.EndsWith('\') -or $prefix.EndsWith('/'))) {
        $prefix = $prefix + [System.IO.Path]::DirectorySeparatorChar
    }
    return $nc.StartsWith($prefix, [System.StringComparison]::OrdinalIgnoreCase)
}

function Assert-DirRelations([string]$Game, [string]$Target, [string]$Script) {
    if ($Game -and $Target) {
        if (Test-PathsEqual $Game $Target) {
            Fail "copy target must not be the game directory (use -Mode in-place)"
        }
        if (Test-PathInside $Game $Target) {
            Fail "copy target must not be inside the game directory: $Target"
        }
        if (Test-PathInside $Target $Game) {
            Fail "game directory must not be inside the copy target: $Game"
        }
    }
    if ($Script -and $Game) {
        if (Test-PathsEqual $Script $Game) {
            Fail "installer directory must not be the game directory: $Script"
        }
        if (Test-PathInside $Game $Script) {
            Fail "installer directory must not be inside the game directory: $Script"
        }
        if (Test-PathInside $Script $Game) {
            Fail "game directory must not be inside the installer directory: $Game"
        }
    }
    if ($Script -and $Target -and (-not ($Game -and (Test-PathsEqual $Game $Target)))) {
        if (Test-PathsEqual $Script $Target) {
            Fail "installer directory must not be the target directory: $Script"
        }
        if (Test-PathInside $Target $Script) {
            Fail "installer directory must not be inside the target directory: $Script"
        }
        if (Test-PathInside $Script $Target) {
            Fail "target directory must not be inside the installer directory: $Target"
        }
    }
}

function Find-FileCI([string]$Dir, [string]$Name) {
    $exact = [System.IO.Path]::Combine($Dir, $Name)
    if (Test-Path -LiteralPath $exact -PathType Leaf) {
        return $exact
    }
    try {
        $item = Get-ChildItem -LiteralPath $Dir -File -ErrorAction SilentlyContinue |
            Where-Object { $_.Name -ieq $Name } |
            Select-Object -First 1
        if ($item) {
            return $item.FullName
        }
    } catch {
    }
    return $null
}

function Find-SourceFile([string]$Name, [string[]]$Candidates) {
    foreach ($c in $Candidates) {
        $p = [System.IO.Path]::Combine($ScriptDir, $c)
        if (Test-Path -LiteralPath $p -PathType Leaf) {
            return $p
        }
    }
    return $null
}

$SourceDll = [System.IO.Path]::Combine($ScriptDir, "MagickaMod.dll")
$SourceData = [System.IO.Path]::Combine($ScriptDir, "data")
$SourceMissiles = [System.IO.Path]::Combine($SourceData, "global\excel\Missiles.txt")
if (-not (Test-Path -LiteralPath $SourceDll -PathType Leaf)) {
    Fail "MagickaMod.dll not found next to installer: $SourceDll"
}
if (-not (Test-Path -LiteralPath $SourceMissiles -PathType Leaf)) {
    Fail "data\global\excel\Missiles.txt not found next to installer: $SourceMissiles"
}

$SourcePlayBat = Find-SourceFile "Play.bat" @("Play.bat", "scripts\Play.bat")
$SourceIcon = Find-SourceFile "icon.png" @("icon.png", "assets_d2\icon.png")

function Get-DetectedGameDir {
    $keys = @(
        "HKCU:\Software\Blizzard Entertainment\Diablo II",
        "HKLM:\Software\Blizzard Entertainment\Diablo II",
        "HKLM:\Software\WOW6432Node\Blizzard Entertainment\Diablo II",
        "HKCU:\Software\WOW6432Node\Blizzard Entertainment\Diablo II"
    )
    $fallback = $null
    foreach ($k in $keys) {
        try {
            $v = Get-ItemProperty -LiteralPath $k -ErrorAction Stop
            $prop = $v.PSObject.Properties["InstallPath"]
            if ($prop -ne $null) {
                $p = [string]$prop.Value
                if ($p) {
                    $p = $p.Trim().Trim('"').TrimEnd('\', '/')
                    if ($p) {
                        if ($null -eq $fallback) { $fallback = $p }
                        if (Test-Path -LiteralPath $p -PathType Container) {
                            return $p
                        }
                    }
                }
            }
        } catch {
        }
    }
    return $fallback
}

if (-not $GameDir) {
    $detected = Get-DetectedGameDir
    if ($NonInteractive) {
        if ($detected) {
            $GameDir = $detected
        } else {
            Fail "-GameDir not provided and Diablo II install path was not found in the registry"
        }
    } else {
        if ($detected) {
            $entered = Read-Host "Diablo II game directory [$detected]"
        } else {
            $entered = Read-Host "Diablo II game directory"
        }
        if ($entered) {
            $GameDir = $entered
        } else {
            $GameDir = $detected
        }
        if (-not $GameDir) {
            Fail "game directory is required"
        }
    }
}

$GameDir = $GameDir.Trim().Trim('"')
if (-not (Test-Path -LiteralPath $GameDir -PathType Container)) {
    Fail "game directory not found: $GameDir"
}
$GameDir = Normalize-DirPath $GameDir
if (-not $GameDir) {
    Fail "could not normalize game directory"
}

$gameExe = Find-FileCI $GameDir "Game.exe"
$clientDll = Find-FileCI $GameDir "D2Client.dll"
$d2expMpq = Find-FileCI $GameDir "d2exp.mpq"
$patchMpq = Find-FileCI $GameDir "Patch_D2.mpq"

$missing = New-Object System.Collections.Generic.List[string]
if (-not $gameExe) { $missing.Add("Game.exe") }
if (-not $clientDll) { $missing.Add("D2Client.dll") }
if (-not $d2expMpq) { $missing.Add("d2exp.mpq") }
if (-not $patchMpq) { $missing.Add("Patch_D2.mpq") }
if ($missing.Count -gt 0) {
    Fail ("missing required game file(s) in ${GameDir}: " + ($missing -join ", "))
}

$versionOk = $false
$versionText = ""
try {
    $vi = (Get-Item -LiteralPath $clientDll).VersionInfo
    $parts = New-Object System.Collections.Generic.List[string]
    foreach ($val in @($vi.FileVersion, $vi.ProductVersion, $vi.FileVersionRaw)) {
        if ($null -ne $val) {
            $s = ([string]$val).Trim()
            if ($s) { $parts.Add($s) }
        }
    }
    $versionText = ($parts -join " | ")
    if ($versionText -match '(?<!\d)1\s*[.,]\s*0\s*[.,]\s*13\s*[.,]\s*60(?!\d)') {
        $versionOk = $true
    }
} catch {
}
if (-not $versionOk) {
    if ($versionText) {
        Write-Warn "D2Client.dll does not report version 1.13c (expected FileVersion '1, 0, 13, 60' / '1.0.13.60'; found: $versionText)"
    } else {
        Write-Warn "D2Client.dll version could not be read (expected 1.13c FileVersion '1, 0, 13, 60' / '1.0.13.60')"
    }
    if (-not $Force) {
        if ($NonInteractive) {
            Fail "D2Client.dll is not version 1.13c; rerun with -Force to override"
        }
        $ans = Read-Host "Continue anyway? [y/N]"
        if ($ans -notmatch '^(?i)(y|yes)$') {
            Fail "aborted because D2Client.dll is not version 1.13c (use -Force to override)"
        }
    }
}

function Copy-OneFile([string]$Src, [string]$Dst) {
    if (-not (Test-Path -LiteralPath $Src -PathType Leaf)) {
        return
    }
    if ($DryRunFlag) {
        Write-Say "[dry-run] copy '$Src' -> '$Dst'"
        return
    }
    $parent = Split-Path -Parent $Dst
    if ($parent -and -not (Test-Path -LiteralPath $parent -PathType Container)) {
        New-Item -ItemType Directory -Path $parent -Force | Out-Null
    }
    Copy-Item -LiteralPath $Src -Destination $Dst -Force
}

function Copy-Tree([string]$Src, [string]$Dst) {
    if (-not (Test-Path -LiteralPath $Src -PathType Container)) {
        return
    }
    if ($DryRunFlag) {
        Write-Say "[dry-run] copy tree '$Src\' -> '$Dst\'"
        return
    }
    if (-not (Test-Path -LiteralPath $Dst -PathType Container)) {
        New-Item -ItemType Directory -Path $Dst -Force | Out-Null
    }
    $items = Get-ChildItem -LiteralPath $Src -Force
    foreach ($item in $items) {
        $destItem = [System.IO.Path]::Combine($Dst, $item.Name)
        if ($item.PSIsContainer) {
            Copy-Tree $item.FullName $destItem
        } else {
            Copy-Item -LiteralPath $item.FullName -Destination $destItem -Force
        }
    }
}

function Remove-ExcelBins([string]$Target) {
    $excel = [System.IO.Path]::Combine($Target, "data\global\excel")
    if (-not (Test-Path -LiteralPath $excel -PathType Container)) {
        return
    }
    $bins = @(Get-ChildItem -LiteralPath $excel -File -ErrorAction SilentlyContinue |
        Where-Object { $_.Extension -ieq ".bin" })
    foreach ($b in $bins) {
        if ($DryRunFlag) {
            Write-Say ("[dry-run] remove '" + $b.FullName + "'")
        } else {
            Remove-Item -LiteralPath $b.FullName -Force
        }
    }
}

function Patch-PlugyIni([string]$Path, [string]$PatchMode) {
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        return
    }
    $targetSavePath = ([System.IO.Path]::GetDirectoryName($Path).TrimEnd('\')) + "\save\"
    if ($DryRunFlag) {
        if ($PatchMode -eq "copy") {
            Write-Say "[dry-run] patch '$Path' (DllToLoad += MagickaMod.dll, Param += -direct -txt, SavePath=$targetSavePath)"
        } else {
            Write-Say "[dry-run] patch '$Path' (DllToLoad += MagickaMod.dll, Param += -direct -txt)"
        }
        return
    }

    $bytes = [System.IO.File]::ReadAllBytes($Path)
    $enc = New-Object System.Text.UTF8Encoding($false, $true)
    try {
        $raw = $enc.GetString($bytes)
    } catch [System.Text.DecoderFallbackException] {
        $enc = [System.Text.Encoding]::Default
        $raw = $enc.GetString($bytes)
    }
    if ($raw.Length -gt 0 -and [int]$raw[0] -eq 0xFEFF) {
        $raw = $raw.Substring(1)
    }
    $hasCrlf = $raw.Contains("`r`n")
    if ($hasCrlf) { $eol = "`r`n" } else { $eol = "`n" }
    $norm = $raw.Replace("`r`n", "`n").Replace("`r", "`n")
    $endsWithNewline = $norm.EndsWith("`n")

    $lines = New-Object System.Collections.Generic.List[string]
    if ($norm.Length -gt 0) {
        $arr = $norm.Split("`n")
        $count = $arr.Length
        if ($endsWithNewline) { $count = $count - 1 }
        for ($i = 0; $i -lt $count; $i++) {
            $lines.Add($arr[$i])
        }
    }

    $hasModDllAnywhere = $false
    foreach ($pl in $lines) {
        if ($pl -match '^\s*DllToLoad2?\s*=') {
            $pv = ($pl -replace '^\s*[^=]*=', '').Trim()
            foreach ($part in ($pv -split '\|')) {
                $tok = $part.Trim().Trim('"')
                if ($tok -ieq "MagickaMod.dll") { $hasModDllAnywhere = $true }
            }
        }
    }

    $out = New-Object System.Collections.Generic.List[string]
    $sec = ""
    $foundDll = $false
    $foundParam = $false
    $foundAct = $false
    $foundPath = $false
    $seenGeneral = $false
    $seenLaunching = $false
    $seenSavepath = $false

    $flush = {
        if ($sec -eq "GENERAL") {
            if (-not $foundDll -and -not $hasModDllAnywhere) {
                $out.Add("DllToLoad=MagickaMod.dll")
                $foundDll = $true
            }
        } elseif ($sec -eq "LAUNCHING") {
            if (-not $foundParam) {
                $out.Add("Param=-direct -txt")
                $foundParam = $true
            }
        } elseif ($sec -eq "SAVEPATH" -and $PatchMode -eq "copy") {
            if (-not $foundAct) {
                $out.Add("ActiveSavePathChange=1")
                $foundAct = $true
            }
            if (-not $foundPath) {
                $out.Add("SavePath=$targetSavePath")
                $foundPath = $true
            }
        }
    }

    foreach ($line in $lines) {
        $t = $line.Trim()
        if ($t -match '^\[.*\]$') {
            . $flush
            $low = $t.ToLowerInvariant()
            $sec = ""
            if ($low -eq "[general]") {
                $sec = "GENERAL"; $foundDll = $false; $seenGeneral = $true
            } elseif ($low -eq "[launching]") {
                $sec = "LAUNCHING"; $foundParam = $false; $seenLaunching = $true
            } elseif ($low -eq "[savepath]") {
                $sec = "SAVEPATH"; $foundAct = $false; $foundPath = $false; $seenSavepath = $true
            }
            $out.Add($line)
            continue
        }

        if ($sec -eq "GENERAL" -and $line -match '^\s*DllToLoad\s*=') {
            if (-not $foundDll -and -not $hasModDllAnywhere) {
                $val = ($line -replace '^\s*[^=]*=', '').Trim()
                $hasMod = $false
                foreach ($part in ($val -split '\|')) {
                    $tok = $part.Trim().Trim('"')
                    if ($tok -ieq "MagickaMod.dll") { $hasMod = $true }
                }
                if (-not $hasMod) {
                    if ($val -eq "") {
                        $out.Add("DllToLoad=MagickaMod.dll")
                    } else {
                        $out.Add("DllToLoad=" + $val + "|MagickaMod.dll")
                    }
                } else {
                    $out.Add($line)
                }
                $foundDll = $true
            } else {
                $out.Add($line)
                $foundDll = $true
            }
            continue
        }

        if ($sec -eq "LAUNCHING" -and $line -match '^\s*Param\s*=') {
            if (-not $foundParam) {
                $val = ($line -replace '^\s*[^=]*=', '').Trim()
                $hasDirect = $false
                $hasTxt = $false
                foreach ($tk in ($val -split '\s+')) {
                    if ($tk -ieq "-direct") { $hasDirect = $true }
                    if ($tk -ieq "-txt") { $hasTxt = $true }
                }
                if (-not $hasDirect -or -not $hasTxt) {
                    $newVal = $val
                    if (-not $hasDirect) {
                        if ($newVal -eq "") { $newVal = "-direct" } else { $newVal = $newVal + " -direct" }
                    }
                    if (-not $hasTxt) {
                        if ($newVal -eq "") { $newVal = "-txt" } else { $newVal = $newVal + " -txt" }
                    }
                    $out.Add("Param=" + $newVal)
                } else {
                    $out.Add($line)
                }
                $foundParam = $true
            } else {
                $out.Add($line)
            }
            continue
        }

        if ($PatchMode -eq "copy" -and $sec -eq "SAVEPATH" -and $line -match '^\s*ActiveSavePathChange\s*=') {
            if (-not $foundAct) {
                $out.Add("ActiveSavePathChange=1")
                $foundAct = $true
            } else {
                $out.Add($line)
            }
            continue
        }

        if ($PatchMode -eq "copy" -and $sec -eq "SAVEPATH" -and $line -match '^\s*SavePath\s*=') {
            if (-not $foundPath) {
                $out.Add("SavePath=$targetSavePath")
                $foundPath = $true
            } else {
                $out.Add($line)
            }
            continue
        }

        $out.Add($line)
    }

    . $flush

    if (-not $seenGeneral) {
        $out.Add("")
        $out.Add("[GENERAL]")
        $out.Add("DllToLoad=MagickaMod.dll")
    }
    if (-not $seenLaunching) {
        $out.Add("")
        $out.Add("[LAUNCHING]")
        $out.Add("Param=-direct -txt")
    }
    if ($PatchMode -eq "copy" -and -not $seenSavepath) {
        $out.Add("")
        $out.Add("[SAVEPATH]")
        $out.Add("ActiveSavePathChange=1")
        $out.Add("SavePath=$targetSavePath")
    }

    $result = [string]::Join($eol, $out.ToArray())
    if ($out.Count -gt 0 -and ($endsWithNewline -or $lines.Count -eq 0)) {
        $result = $result + $eol
    }
    if ($result -ne $raw) {
        [System.IO.File]::WriteAllText($Path, $result, $enc)
        Write-Say "patched: $Path"
    }
}

function Show-PlugyNote([string]$Target) {
    Write-Warn "PlugY 14.03 was not found in '$Target' (PlugY.exe / PlugY.ini missing)."
    Write-Say "  Mod files were installed, but PlugY 14.03 is required to load MagickaMod.dll."
    Write-Say "  Download PlugY 14.03 from: https://github.com/haxifix/PlugY/releases"
    Write-Say "  Extract it into '$Target', then run this installer again or edit PlugY.ini:"
    Write-Say "    [GENERAL]"
    Write-Say "    DllToLoad=MagickaMod.dll"
    Write-Say "    [LAUNCHING]"
    Write-Say "    Param=-3dfx -direct -txt"
}

function Install-ReleaseFiles([string]$Target) {
    Copy-OneFile $SourceDll ([System.IO.Path]::Combine($Target, "MagickaMod.dll"))
    Copy-Tree $SourceData ([System.IO.Path]::Combine($Target, "data"))
    if ($SourcePlayBat) {
        Copy-OneFile $SourcePlayBat ([System.IO.Path]::Combine($Target, "Play.bat"))
    } else {
        Write-Warn "Play.bat not found in release; skipping"
    }
    if ($SourceIcon) {
        Copy-OneFile $SourceIcon ([System.IO.Path]::Combine($Target, "icon.png"))
    } else {
        Write-Warn "icon.png not found in release; skipping"
    }
    Remove-ExcelBins $Target
}

function Install-CopyMode {
    $fullGame = Normalize-DirPath $GameDir
    if (-not $fullGame) {
        Fail "could not normalize game directory: $GameDir"
    }
    if (-not $TargetDir) {
        $parent = [System.IO.Path]::GetDirectoryName($fullGame)
        if (-not $parent) {
            Fail "cannot determine parent directory of game directory: $fullGame"
        }
        $TargetDir = [System.IO.Path]::Combine($parent, "Diablo II - Magicka")
    }
    $fullTarget = Normalize-DirPath $TargetDir
    if (-not $fullTarget) {
        Fail "could not normalize copy target: $TargetDir"
    }
    Assert-DirRelations $fullGame $fullTarget $ScriptDir
    $TargetDir = $fullTarget

    Write-Say "mode: copy"
    Write-Say "source: $ScriptDir"
    Write-Say "game: $fullGame"
    Write-Say "target: $fullTarget"

    if ($DryRunFlag) {
        Write-Say "[dry-run] create '$fullTarget'"
    } else {
        if (-not (Test-Path -LiteralPath $fullTarget -PathType Container)) {
            New-Item -ItemType Directory -Path $fullTarget -Force | Out-Null
        }
    }

    $exts = @(".exe", ".dll", ".mpq", ".lng", ".ini", ".json", ".key")
    $preserveUserConfigs = @("plugy.ini", "d2gl.ini", "d2fps.ini", "sgd2freeresolution.json", "default.key")
    $baseFiles = @(Get-ChildItem -LiteralPath $fullGame -File -Force)
    foreach ($f in $baseFiles) {
        $ln = $f.Name.ToLowerInvariant()
        if ($ln -eq "magickamod.dll" -or $ln.EndsWith(".log") -or $ln.EndsWith(".dmp")) {
            continue
        }
        $skip = $true
        foreach ($e in $exts) {
            if ($ln.EndsWith($e)) { $skip = $false }
        }
        if ($skip) { continue }
        if ($preserveUserConfigs -contains $ln) {
            $existing = [System.IO.Path]::Combine($fullTarget, $f.Name)
            if (Test-Path -LiteralPath $existing -PathType Leaf) {
                continue
            }
        }
        Copy-OneFile $f.FullName ([System.IO.Path]::Combine($fullTarget, $f.Name))
    }

    $baseDirs = @("PlugY", "data\assets", "data\local", "data\SGD2FreeResolution", "data\shaders")
    foreach ($d in $baseDirs) {
        $src = [System.IO.Path]::Combine($fullGame, $d)
        if (Test-Path -LiteralPath $src -PathType Container) {
            Copy-Tree $src ([System.IO.Path]::Combine($fullTarget, $d))
        }
    }

    Install-ReleaseFiles $fullTarget

    $plugyIni = Find-FileCI $fullTarget "PlugY.ini"
    $plugyExe = Find-FileCI $fullTarget "PlugY.exe"
    $plugyIniCheck = $plugyIni
    $plugyExeCheck = $plugyExe
    if ($DryRunFlag -and -not (Test-Path -LiteralPath $fullTarget -PathType Container)) {
        if (-not $plugyIniCheck) { $plugyIniCheck = Find-FileCI $fullGame "PlugY.ini" }
        if (-not $plugyExeCheck) { $plugyExeCheck = Find-FileCI $fullGame "PlugY.exe" }
    }
    if ($plugyIni) {
        Patch-PlugyIni $plugyIni "copy"
    }
    if (-not $plugyExeCheck -or -not $plugyIniCheck) {
        Show-PlugyNote $fullTarget
    }

    Write-Say "done: installed Mod in copy mode -> $fullTarget"
}

function Backup-FileInPlace([string]$Target, [string]$BackupRoot, [string]$Rel) {
    $src = [System.IO.Path]::Combine($Target, $Rel)
    $dst = [System.IO.Path]::Combine($BackupRoot, $Rel)
    if (-not (Test-Path -LiteralPath $src -PathType Leaf)) {
        return
    }
    if (Test-Path -LiteralPath $dst -PathType Leaf) {
        return
    }
    if ($DryRunFlag) {
        Write-Say "[dry-run] backup '$src' -> '$dst'"
        return
    }
    $parent = Split-Path -Parent $dst
    if ($parent -and -not (Test-Path -LiteralPath $parent -PathType Container)) {
        New-Item -ItemType Directory -Path $parent -Force | Out-Null
    }
    Copy-Item -LiteralPath $src -Destination $dst -Force
}

function Backup-TreeInPlace([string]$Target, [string]$BackupRoot, [string]$Rel) {
    $src = [System.IO.Path]::Combine($Target, $Rel)
    if (-not (Test-Path -LiteralPath $src -PathType Container)) {
        return
    }
    $dst = [System.IO.Path]::Combine($BackupRoot, $Rel)
    if (Test-Path -LiteralPath $dst -PathType Container) {
        return
    }
    if ($DryRunFlag) {
        Write-Say "[dry-run] backup tree '$src\' -> '$dst\'"
        return
    }
    Copy-Tree $src $dst
}

function Write-UninstallBat([string]$Target) {
    $out = [System.IO.Path]::Combine($Target, "Uninstall_Magicka.bat")
    if ($DryRunFlag) {
        Write-Say "[dry-run] write '$out'"
        return
    }
    $lines = @(
        '@echo off',
        'setlocal',
        'set "ROOT=%~dp0"',
        'set "BAK=%ROOT%.magicka_backup"',
        'if not exist "%BAK%" goto :after_restore',
        'xcopy /E /I /Y /R /H /Q "%BAK%\*" "%ROOT%\" >nul',
        'if errorlevel 1 (echo Restore failed. Close Diablo II and retry. & pause & exit /b 1)',
        'del /Q "%ROOT%.initialized" >nul 2>&1',
        ':after_restore',
        'if not exist "%BAK%\MagickaMod.dll" del /Q "%ROOT%MagickaMod.dll" >nul 2>&1',
        'if not exist "%BAK%\Play.bat" del /Q "%ROOT%Play.bat" >nul 2>&1',
        'if not exist "%BAK%\play.sh" del /Q "%ROOT%play.sh" >nul 2>&1',
        'if not exist "%BAK%\icon.png" del /Q "%ROOT%icon.png" >nul 2>&1',
        'if not exist "%BAK%\data\global\AnimData.d2" del /Q "%ROOT%data\global\AnimData.d2" >nul 2>&1',
        'if not exist "%BAK%\data\global\excel\CharStats.txt" del /Q "%ROOT%data\global\excel\CharStats.txt" >nul 2>&1',
        'if not exist "%BAK%\data\global\excel\Missiles.txt" del /Q "%ROOT%data\global\excel\Missiles.txt" >nul 2>&1',
        'if not exist "%BAK%\data\global\excel\MonStats.txt" del /Q "%ROOT%data\global\excel\MonStats.txt" >nul 2>&1',
        'if not exist "%BAK%\data\global\excel\Sounds.txt" del /Q "%ROOT%data\global\excel\Sounds.txt" >nul 2>&1',
        'if not exist "%BAK%\data\global\excel\States.txt" del /Q "%ROOT%data\global\excel\States.txt" >nul 2>&1',
        'if not exist "%BAK%\data\global\CHARS" rmdir /S /Q "%ROOT%data\global\CHARS" >nul 2>&1',
        'rmdir /S /Q "%ROOT%data\global\missiles\magicka" >nul 2>&1',
        'rmdir /S /Q "%ROOT%data\global\sfx\magicka" >nul 2>&1',
        'rmdir /S /Q "%ROOT%data\global\ui\magicka" >nul 2>&1',
        'del /Q "%ROOT%data\global\excel\*.bin" >nul 2>&1',
        'if exist "%BAK%" rmdir /S /Q "%BAK%" >nul 2>&1',
        'echo Magicka Mod uninstalled from "%ROOT%"',
        'exit /b 0'
    )
    [System.IO.File]::WriteAllText($out, ([string]::Join("`r`n", $lines) + "`r`n"), (New-Object System.Text.ASCIIEncoding))
    Write-Say "created: $out"
}

function Install-InPlaceMode {
    $target = Normalize-DirPath $GameDir
    if (-not $target) {
        Fail "could not normalize game directory: $GameDir"
    }
    Assert-DirRelations $target "" $ScriptDir
    $backup = [System.IO.Path]::Combine($target, ".magicka_backup")

    Write-Say "mode: in-place"
    Write-Say "source: $ScriptDir"
    Write-Say "target: $target"

    $backupSentinel = [System.IO.Path]::Combine($backup, ".initialized")
    if (-not (Test-Path -LiteralPath $backupSentinel -PathType Leaf)) {
        Backup-FileInPlace $target $backup "PlugY.ini"
        Backup-FileInPlace $target $backup "MagickaMod.dll"
        Backup-FileInPlace $target $backup "Play.bat"
        Backup-FileInPlace $target $backup "play.sh"
        Backup-FileInPlace $target $backup "icon.png"
        Backup-FileInPlace $target $backup "data\global\AnimData.d2"
        Backup-TreeInPlace $target $backup "data\global\CHARS"
        $excel = [System.IO.Path]::Combine($target, "data\global\excel")
        if (Test-Path -LiteralPath $excel -PathType Container) {
            $txts = @(Get-ChildItem -LiteralPath $excel -File -ErrorAction SilentlyContinue |
                Where-Object { $_.Extension -ieq ".txt" })
            foreach ($f in $txts) {
                Backup-FileInPlace $target $backup ("data\global\excel\" + $f.Name)
            }
        }
        if ($DryRunFlag) {
            Write-Say "[dry-run] create '$backupSentinel'"
        } else {
            if (-not (Test-Path -LiteralPath $backup -PathType Container)) {
                New-Item -ItemType Directory -Path $backup -Force | Out-Null
            }
            [System.IO.File]::WriteAllText($backupSentinel, "", (New-Object System.Text.UTF8Encoding($false)))
        }
    }

    Install-ReleaseFiles $target

    $plugyIni = Find-FileCI $target "PlugY.ini"
    if ($plugyIni) {
        Patch-PlugyIni $plugyIni "in-place"
    }
    $plugyExe = Find-FileCI $target "PlugY.exe"
    if (-not $plugyExe -or -not $plugyIni) {
        Show-PlugyNote $target
    }

    Write-UninstallBat $target

    Write-Say "done: installed Mod in-place -> $target"
}

if ($Mode -eq "copy") {
    Install-CopyMode
} else {
    Install-InPlaceMode
}
