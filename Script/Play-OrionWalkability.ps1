param(
    [string]$EngineRoot = 'C:/Program Files/Epic Games/UE_5.7',
    [int]$GraphicsAdapter = 0,
    [switch]$OriginalWalkway
)

$ErrorActionPreference = 'Stop'
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Editor = Join-Path $EngineRoot 'Engine/Binaries/Win64/UnrealEditor.exe'
$Project = Join-Path $ProjectRoot 'StarshatterWars.uproject'
$UserDir = Join-Path $ProjectRoot 'Saved/Phase6/OrionWalkability'
$Log = Join-Path $UserDir 'Test.log'
$Map = if ($OriginalWalkway) { 'OrionWalkability' } else { 'OrionRecoveryBaySpawnReview' }
New-Item -ItemType Directory -Force -Path $UserDir | Out-Null

$Arguments = @(
    ('"{0}"' -f $Project),
    "/Game/ThirdPerson/Maps/$Map",
    '-game',
    "-graphicsadapter=$GraphicsAdapter",
    ('-UserDir="{0}"' -f $UserDir),
    ('-abslog="{0}"' -f $Log),
    '-ini:Engine:[/Script/EngineSettings.GameMapsSettings]:GameInstanceClass=/Script/Engine.GameInstance',
    '-NoSplash'
)
Start-Process -FilePath $Editor -ArgumentList $Arguments
