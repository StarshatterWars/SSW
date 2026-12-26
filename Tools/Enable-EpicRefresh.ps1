param([Parameter(Mandatory)][string]$EngineRoot, [switch]$Check)
$ErrorActionPreference='Stop'
$file=Join-Path $EngineRoot 'Engine/Plugins/Online/OnlineSubsystemEOS/Source/OnlineSubsystemEOS/Private/UserManagerEOS.cpp'
$src=[IO.File]::ReadAllText($file)
if($src.Contains('InTypeStr == TEXT("refreshtoken")') -and $src.Contains('OutType = EOS_ELoginCredentialType::EOS_LCT_RefreshToken;')){return}
if($Check){throw "SSW Epic Store login requires the refresh-token mapping. Run Tools/Enable-EpicRefresh.ps1 -EngineRoot '$EngineRoot' and rebuild."}
$anchor='else if (InTypeStr == TEXT("persistentauth"))'
if($src.IndexOf($anchor) -lt 0 -or $src.IndexOf($anchor) -ne $src.LastIndexOf($anchor) -or $src.Contains('EOS_LCT_RefreshToken')){throw 'Unexpected EOS implementation. Inspect the engine version before patching.'}
$nl=if($src.Contains("`r`n")){"`r`n"}else{"`n"}
$mapping=@('else if (InTypeStr == TEXT("refreshtoken"))',"`t{","`t`tOutType = EOS_ELoginCredentialType::EOS_LCT_RefreshToken;","`t}","`t$anchor") -join $nl
$bom=([IO.File]::ReadAllBytes($file)[0] -eq 239)
[IO.File]::WriteAllText($file,$src.Replace($anchor,$mapping),[Text.UTF8Encoding]::new($bom))
