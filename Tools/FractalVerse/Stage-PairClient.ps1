# Minimal NullRHI test stage for the Janus two-pilot check only.
param([string]$EngineRoot = 'C:\UE\UnrealEngine-5.8.4')
$ErrorActionPreference = 'Stop'
$Root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
$Packages = @(
    '/WorldScape/Ressources/Materials/WorldScapeMaterials/Cloud/MI_Cloud_WorldScape',
    '/Game/Audio/Sounds/click',
    '/Game/Audio/Sounds/BUTTON',
    '/Game/UI/Button17_0',
    '/Game/UI/Button17_1',
    '/Game/UI/Button17_2',
    '/Engine/MapTemplates/Sky/DaylightAmbientCubemap',
    '/Engine/EngineMaterials/DefaultCubemap',
    '/Game/GameData/Galaxy/PlanetMaterials/ilon',
    '/Game/GameData/Galaxy/PlanetMaterials/dante',
    '/Game/Models/Universe/BP_Janek',
    '/Game/GameData/Galaxy/PlanetMaterials/janek_lights',
    '/Game/GameData/Galaxy/PlanetMaterials/janek',
    '/Game/GameData/Galaxy/GasGiants/MI_GasGiant12',
    '/Game/GameData/Galaxy/GasGiants/MI_Ring1',
    '/Game/GameData/Galaxy/GasGiants/MI_Ring2'
)
$Options = @(
    'BuildCookRun', "-project=$Root/StarshatterWars.uproject", '-target=StarshatterWars',
    '-platform=Win64', '-clientconfig=Development', '-skipbuild', '-nocompileeditor',
    '-cook', '-stage', '-pak', "-stagingdirectory=$Root/Saved/PairCook/ClientStage",
    "-CookOutputDir=$Root/Saved/PairCook/ClientCook/Windows", '-map=/Game/Maps/Transition+/Game/Maps/Janus',
    '-nodebuginfo', '-nobootstrapexe', '-unattended', '-utf8output', '-nop4',
    ("-AdditionalCookerOptions=-NullRHI -DisablePython -CookProcessCount=1 -CustomConfig=FractalVerse -DisablePlugins=Landmass -SkipSoftReferences -Package=" + ($Packages -join '+'))
)
& (Join-Path $EngineRoot 'Engine/Build/BatchFiles/RunUAT.bat') @Options
if ($LASTEXITCODE -ne 0) { throw 'Offline flight client packaging failed' }
