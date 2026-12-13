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
pwsh -NoProfile -File Launcher/Build-Cook-Deploy.ps1 -VerifyOnly -FeedRoot D:/SSW/Build/LauncherFeed -EngineRoot C:/UE/UnrealEngine-5.8.4 -StarServerPackage $server -PrivateKey D:/SSW/Saved/SSWLocalReleaseKey.pem
```

The checkpoint contains project sources, runtime assets, plugins, tooling, the launcher source and the native economy service. Generated files, local keys, player saves, developer preview assets and packaged binaries are excluded. Store the repository with its Git LFS objects. A Git bundle alone omits LFS payloads.

## Verification record

The clean Windows rebuild of candidate `5d8340d0ed76328eb5e4a1acf6a431c83ed01f4f` produced build `20261213-195509Z`. The final checkpoint only updates this guide. The active release remains `20261213-184611Z`.

- All 28,015 checked Git LFS asset and movie paths matched their SHA-256 pointers.
- All 511 Unreal tests passed with no warnings or skips. Five native economy tests and the projection parity check passed.
- 17,491 packages cooked with zero errors and warnings. The 17,364 entries in ReferencedSet.txt matched the release cook.
- The Windows package passed validation and isolated offline startup with exit code 0. The first run stopped after packaging because the clone defaulted to its own feed path. Package validation and startup resumed on the same archive using the configured feed root shown above. The live manifest stayed unchanged.
- The verification executable SHA-256 was `C57E6F25D2199631C6A235B1EA503C42483E53E2B47D0B847B1D331D0530F4D8`. This identifies the tested binary only.
