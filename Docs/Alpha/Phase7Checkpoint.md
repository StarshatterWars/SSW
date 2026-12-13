# Phase 7 Windows source checkpoint

This is the reconstruction of the project inputs for Alpha Phase 7 build `20261213-184611Z`. The game stamps UTC at build time. A new cook is expected to have a new ID and distinct hashes. The signed launcher release is the reference for the original package bytes.

## Restore

Use a short, unused path on an NTFS volume. Install Git LFS and PowerShell 7. This checkpoint was built with Unreal Engine 5.8.4 (compatible changelist 55116800), Visual Studio 2022 C++ tools 14.44.35230, Windows SDK 10.0.22621.0 and Visual Studio CMake. The project uses a local engine association. Explicitly supply the engine path below.

```powershell
git lfs install
git clone --local --branch phase7-checkpoint-20261213-184611Z D:/SSW D:/SSW7Restore
Set-Location D:/SSW7Restore
git lfs pull
git status --short
```

Use the original independent WindowsServer package specified by [StarServer.sha256](StarServer.sha256). Keep the corresponding private signing key outside Git. The key is checked against the tracked localhost public key. Use a fresh clone to avoid stale cooked data and local settings. The following command stops after package validation and isolated startup. It leaves the package in Build/ReleaseStaging and a verification report under Saved/Logs.

```powershell
$server='D:/SSW/Build/StarServer/WindowsServer'
foreach($line in Get-Content Docs/Alpha/StarServer.sha256) {
    $hash,$path=$line -split '  ',2
    if((Get-FileHash -LiteralPath (Join-Path $server $path) -ErrorAction Stop).Hash -ne $hash){throw "StarServer mismatch $path"}
}
pwsh -NoProfile -File Launcher/Build-Cook-Deploy.ps1 -VerifyOnly -EngineRoot C:/UE/UnrealEngine-5.8.4 -StarServerPackage $server -PrivateKey D:/SSW/Saved/SSWLocalReleaseKey.pem
```

The checkpoint contains project sources, runtime assets, plugins, tooling, the launcher source and the native economy service. Generated files, local keys, player saves, developer preview assets and packaged binaries are excluded. Store the repository with its Git LFS objects. A Git bundle alone omits LFS payloads.
