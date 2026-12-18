param(
    [string]$EngineRoot = 'C:\UE\UnrealEngine-5.8.4',
    [string]$Cooker = '',
    [string]$ArchiveRoot = '',
    [switch]$SkipCompiledTarget,
    [ValidateSet('Win64','Linux')][string]$ServerPlatform = 'Win64',
    [ValidateRange(1,64)][int]$ParallelActions = 4
)
$ErrorActionPreference = 'Stop'
$ProjectRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
$ProjectFile = Join-Path $ProjectRoot 'StarshatterWars.uproject'
if (!$ArchiveRoot) { $ArchiveRoot = Join-Path $ProjectRoot 'Build/FractalVerse' }
if (!$Cooker) { $Cooker = Join-Path $EngineRoot 'Engine/Binaries/Win64/UnrealEditor-Cmd.exe' }
if (!(Test-Path -LiteralPath $Cooker)) { throw "Missing server cooker $Cooker" }
$LinuxTarget = $ServerPlatform -eq 'Linux'
$ServerPlatform = if ($LinuxTarget) { 'Linux' } else { 'Win64' }
$ServerFolder = if ($LinuxTarget) { 'LinuxServer' } else { 'WindowsServer' }
$CookRoot = Join-Path $ProjectRoot "Saved/Cooked/FractalVerse58/$ServerFolder"
$StageRoot = Join-Path $ProjectRoot 'Saved/StagedBuilds/FractalVerse58'
$LogPath = Join-Path $ProjectRoot ('Saved/Logs/FractalVersePackage-' + (Get-Date -Format 'yyyyMMdd-HHmmss') + '.log')
# Build and cook with the same engine. Keep the Phase 5 cook separate.
# UE validates client level-visibility messages against the server's cooked packages.
$Maps = @('/Game/Maps/Transition')
$Galaxy = Get-Content -LiteralPath (Join-Path $ProjectRoot 'Content/GameData/Galaxy/galaxy.json') -Raw | ConvertFrom-Json
foreach ($System in $Galaxy.systems) {
    $Name = $System.name
    if ($Name -notmatch '^[A-Za-z0-9_]+$' -or !(Test-Path -LiteralPath (Join-Path $ProjectRoot "Content/Maps/$Name.umap"))) {
        throw "Missing FractalVerse system map for $Name"
    }
    $Maps += "/Game/Maps/$Name"
}
$Options = @(
    'BuildCookRun', ('-project=' + $ProjectFile), '-target=FractalVerse',
    '-server', '-noclient', "-serverplatform=$ServerPlatform", '-serverconfig=Development',
    '-skipbuild', '-nocompileeditor', '-cook', '-stage', '-pak', '-archive',
    ('-archivedirectory=' + $ArchiveRoot), ('-stagingdirectory=' + $StageRoot),
    ('-CookOutputDir=' + $CookRoot), ('-unrealexe=' + $Cooker),
    ("-map=" + ($Maps -join "+")), '-SkipCookingEditorContent', '-nodebuginfo',
    '-nobootstrapexe', '-unattended', '-utf8output', '-nop4',
    '-AdditionalCookerOptions=-NullRHI -DisablePython -CookProcessCount=1 -CustomConfig=FractalVerse -DisablePlugins=Landmass -SkipSoftReferences'
)
Push-Location $ProjectRoot
try {
    if (!$SkipCompiledTarget) {
        & (Join-Path $EngineRoot 'Engine/Build/BatchFiles/Build.bat') FractalVerse $ServerPlatform Development $ProjectFile -WaitMutex "-MaxParallelActions=$ParallelActions" -NoHotReloadFromIDE
        if ($LASTEXITCODE -ne 0) { throw 'FractalVerse server compilation failed.' }
    }
    & (Join-Path $EngineRoot 'Engine/Build/BatchFiles/RunUAT.bat') @Options 2>&1 | Tee-Object -FilePath $LogPath
    if ($LASTEXITCODE -ne 0) { throw ('Server cooking or packaging failed. See ' + $LogPath) }
    $Binary = if ($LinuxTarget) { 'FractalVerse' } else { 'FractalVerse.exe' }
    $Executable = Join-Path $ArchiveRoot "$ServerFolder/StarshatterWars/Binaries/$ServerPlatform/$Binary"
    if (!(Test-Path -LiteralPath $Executable)) { throw ('Expected server executable missing: ' + $Executable) }
    Write-Output ('FractalVerse server package ready: ' + $ArchiveRoot)
} finally { Pop-Location }
