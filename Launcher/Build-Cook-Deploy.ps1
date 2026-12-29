#Requires -Version 7.0
[CmdletBinding()]
param(
    [string]$ProjectRoot = (Join-Path $PSScriptRoot '..'),
    [string]$EngineRoot = '',
    [string]$EditorCommand = '',
    [string]$StarServerPackage = '',
    [string]$EconomyServerPackage = '',
    [string]$FeedRoot = '',
    [string]$PrivateKey = '',
    [string]$LauncherConfig = (Join-Path $PSScriptRoot 'launcher.localhost.json'),
    [ValidateLength(0,500)][string]$About = '',
    [switch]$Cooled,
    [ValidateSet(49,51)][int]$StartTemperature=49,
    [switch]$PlanOnly,
    [switch]$VerifyOnly,
    [switch]$KeepStaging
)
$ErrorActionPreference='Stop'
$PSNativeCommandUseErrorActionPreference=$false
$projectPath=(Resolve-Path -LiteralPath $ProjectRoot).Path
$projectFile=Join-Path $projectPath 'StarshatterWars.uproject'
if (!$EngineRoot) {
    $association = (Get-Content -LiteralPath $projectFile -Raw | ConvertFrom-Json).EngineAssociation
    if ($association -match '^\{[0-9A-Fa-f-]{36}\}$') {
        $registry = 'HKCU:/Software/Epic Games/Unreal Engine/Builds'
        $EngineRoot = Get-ItemPropertyValue -LiteralPath $registry -Name $association -ErrorAction SilentlyContinue
    }
    elseif ($association -match '^\d+\.\d+(?:\.\d+)?$') {
        $EngineRoot = Join-Path $env:ProgramFiles "Epic Games/UE_$association"
    }
    if (!$EngineRoot) {
        throw "Unreal engine association '$association' is not registered. Register the engine or pass -EngineRoot."
    }
}
$buildTool=Join-Path $EngineRoot 'Engine/Build/BatchFiles/Build.bat'
$uatTool=Join-Path $EngineRoot 'Engine/Build/BatchFiles/RunUAT.bat'
if(!$EditorCommand){$EditorCommand=Join-Path $EngineRoot 'Engine/Binaries/Win64/UnrealEditor-Cmd.exe'}
if(!$StarServerPackage){$StarServerPackage=Join-Path $projectPath 'Build/StarServer/WindowsServer'}
if(!$FeedRoot){$FeedRoot=Join-Path $projectPath 'Build/LauncherFeed'}
if(!$PrivateKey){$PrivateKey=Join-Path $projectPath 'Saved/SSWLocalReleaseKey.pem'}
foreach($required in @($projectFile,$buildTool,$uatTool,$EditorCommand,$PrivateKey,$LauncherConfig,(Join-Path $StarServerPackage 'StarshatterWars/Binaries/Win64/StarServer.exe'))) {
    if(!(Test-Path -LiteralPath $required -PathType Leaf)){throw "Required file is missing: $required"}
}
$repo=(& git -C $projectPath rev-parse --show-toplevel 2>$null)
if($LASTEXITCODE -ne 0 -or ![IO.Path]::GetFullPath($repo).TrimEnd('\','/').Equals($projectPath.TrimEnd('\','/'),[StringComparison]::OrdinalIgnoreCase)) {throw 'ProjectRoot must be the SSW Git repository root so the build can be recorded safely.'}
$sourceCommit=(& git -C $projectPath rev-parse HEAD).Trim()
$buildRoot=[IO.Path]::GetFullPath((Join-Path $projectPath 'Build'))
$package=Join-Path $buildRoot 'Windows'
$sourceIcon=Join-Path $projectPath 'Application.ico'
if(!(Test-Path -LiteralPath $sourceIcon -PathType Leaf)){throw 'The project Application.ico is missing.'}
Write-Host 'STARSHATTER WARS - BUILD / TEST / COOK / PACKAGE / DEPLOY'
Write-Host "Project: $projectPath"
Write-Host "Engine:  $EngineRoot"
Write-Host "Output:  $package"
Write-Host 'Uses the selected client engine and the existing packaged StarServer.'
Write-Host 'Close Unreal Editor before starting. Any failed step stops publication.'
if($PlanOnly){Write-Host 'PLAN ONLY: build Editor; run Starshatter tests; build/cook/package Development client; validate; record build; build or reuse launcher MSI; publish game feed; update local launcher. Nothing was built, committed or deployed.';return}
[void][IO.Directory]::CreateDirectory($buildRoot)
try {$pipelineLock=[IO.File]::Open((Join-Path $buildRoot '.build-cook-deploy.lock'),[IO.FileMode]::OpenOrCreate,[IO.FileAccess]::ReadWrite,[IO.FileShare]::None)}
catch {throw 'Another Build-Cook-Deploy run is already active.'}
$runStartedUtc=[DateTime]::UtcNow
$runId=[DateTime]::UtcNow.ToString('yyyyMMdd-HHmmssZ')+'-'+[guid]::NewGuid().ToString('N').Substring(0,8)
$runRoot=Join-Path $buildRoot "ReleaseStaging/$runId"
$logRoot=Join-Path $projectPath "Saved/Logs/BuildCookDeploy-$runId"
$report=Join-Path $logRoot 'Tests'
$archive=Join-Path $runRoot 'Archive'
$stage=Join-Path $runRoot 'Stage'
$previous=Join-Path $buildRoot "PreviousWindows/$runId"
function Assert-BuildChild([string]$Path) {
    $resolved=[IO.Path]::GetFullPath($Path)
    if(!$resolved.StartsWith($buildRoot.TrimEnd('\','/')+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase)){throw "Unsafe build destination: $resolved"}
    return $resolved
}

function Prepare-LauncherInstaller {
    $installed = Join-Path $env:LOCALAPPDATA 'Fractal Dev Games/Starshatter Wars Launcher/StarshatterWarsLauncher.exe'
    $root = Assert-BuildChild (Join-Path $buildRoot 'LauncherInstaller')
    $launcher = Join-Path $projectPath 'Launcher'
    $files = @(& git -C $projectPath ls-files --cached --others --exclude-standard -- Launcher |
        Where-Object { $_ -match '\.(cs|csproj|xaml|ico|png|json|rtf|txt)$' -or $_ -match '/(New-LauncherInstaller|New-LocalFeedServerBundle)\.ps1$' } |
        ForEach-Object { Join-Path $projectPath $_ })
    if($LASTEXITCODE -ne 0){throw 'Could not enumerate launcher build inputs.'}
    $files += $LauncherConfig
    $files += @('Content/Build/release-info.json','ArtSource/Audio/Music/Menu/SS_TGS_Menu-Loop.wav',
        'ArtSource/Splash/SSW_OrionLaunch_UE_Splash_800x450.png') | ForEach-Object {Join-Path $projectPath $_}
    $hashes = @($files | Sort-Object -Unique | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } |
        ForEach-Object { (Get-FileHash -LiteralPath $_ -Algorithm SHA256).Hash })
    $fingerprint = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData(
        [Text.Encoding]::UTF8.GetBytes(($hashes -join '|'))))
    $stamp = Join-Path $root 'deploy-launcher.json'
    if(Test-Path -LiteralPath $stamp -PathType Leaf){
        $cached = Get-Content -LiteralPath $stamp -Raw | ConvertFrom-Json
        $msi = Join-Path $root "StarshatterWarsLauncher-$($cached.version)-x64.msi"
        if($cached.fingerprint -eq $fingerprint -and (Test-Path -LiteralPath $msi -PathType Leaf) -and
            (Get-FileHash -LiteralPath $msi -Algorithm SHA256).Hash -eq $cached.sha256){
            return [pscustomobject]@{Path=$msi;Version=$cached.version;Installed=$installed}
        }
    }
    $versions = @([version](([xml](Get-Content -LiteralPath (Join-Path $launcher 'StarshatterWarsLauncher.csproj') -Raw)).Project.PropertyGroup.Version))
    if(Test-Path -LiteralPath $root){
        $versions += @(Get-ChildItem -LiteralPath $root -Filter 'StarshatterWarsLauncher-*-x64.msi' |
            ForEach-Object {if($_.Name -match '^StarshatterWarsLauncher-(\d+\.\d+\.\d+)-x64\.msi$'){[version]$Matches[1]}})
    }
    if(Test-Path -LiteralPath $installed -PathType Leaf){
        $versions += [version]([Diagnostics.FileVersionInfo]::GetVersionInfo($installed).FileVersion)
    }
    $highest = $versions | Sort-Object -Descending | Select-Object -First 1
    $version = [version]::new($highest.Major,$highest.Minor,($highest.Build+1)).ToString()
    $wix = @('Saved/WixTools/wix.exe','Saved/InstallerTools/wix.exe') |
        ForEach-Object {Join-Path $projectPath $_} |
        Where-Object {Test-Path -LiteralPath $_ -PathType Leaf} | Select-Object -First 1
    if(!$wix){$wix=(Get-Command wix.exe -ErrorAction SilentlyContinue).Source}
    if(!$wix){throw 'WiX is required to build the launcher installer before game publication.'}
    & (Join-Path $launcher 'New-LauncherInstaller.ps1') -Wix $wix -Version $version -LauncherConfig $LauncherConfig *>&1 |
        Tee-Object -FilePath (Join-Path $logRoot 'LauncherInstaller.log') | Out-Host
    $msi = Join-Path $root "StarshatterWarsLauncher-$version-x64.msi"
    $hash = (Get-FileHash -LiteralPath $msi -Algorithm SHA256).Hash
    [IO.File]::WriteAllText($msi+'.sha256',($hash.ToLowerInvariant()+'  '+[IO.Path]::GetFileName($msi)+[Environment]::NewLine))
    [IO.File]::WriteAllText($stamp,(@{version=$version;fingerprint=$fingerprint;sha256=$hash}|ConvertTo-Json -Compress))
    return [pscustomobject]@{Path=$msi;Version=$version;Installed=$installed}
}

function Update-InstalledLauncher($Launcher) {
    if(!(Test-Path -LiteralPath $Launcher.Installed -PathType Leaf)){return 'Installer available'}
    $target = [version]("$($Launcher.Version).0")
    $version = [version]([Diagnostics.FileVersionInfo]::GetVersionInfo($Launcher.Installed).FileVersion)
    if($version -ge $target){return 'Already current'}
    if(Get-Process StarshatterWarsLauncher -ErrorAction SilentlyContinue | Where-Object {$_.Path -eq $Launcher.Installed}){
        return 'Deferred while launcher is open'
    }
    $installLog = Join-Path $logRoot 'LauncherUpgrade.log'
    $msiArguments = @('/i',('"' + $Launcher.Path + '"'),'/quiet','/norestart','/L*v',('"' + $installLog + '"'))
    $result = Start-Process -FilePath (Join-Path $env:SystemRoot 'System32/msiexec.exe') -WindowStyle Hidden -Wait -PassThru -ArgumentList $msiArguments
    if($result.ExitCode -notin @(0,3010)){throw "Launcher MSI upgrade failed with exit $($result.ExitCode). See $installLog"}
    $newVersion = [version]([Diagnostics.FileVersionInfo]::GetVersionInfo($Launcher.Installed).FileVersion)
    if($newVersion -lt $target){throw "Launcher version did not change. See $installLog"}
    return 'Updated'
}

if ($Cooled) {
    . (Join-Path $PSScriptRoot 'Invoke-CooledBuild.ps1')
    Write-Host "Cooled build. GPU start <=$StartTemperature C, stop at 65 C, two minutes between steps."
}
function Run-NativeStep([string]$Name,[string]$Command,[string[]]$Arguments) {
    Write-Host "`n=== $Name ==="
    $stepLog=Join-Path $logRoot ($Name.Replace(' ','-')+'.log')
    if ($Cooled) {
        Invoke-SSWCooledStep $Name $Command $Arguments $stepLog
        return
    }
    & $Command @Arguments 2>&1 | Tee-Object -FilePath $stepLog | Out-Host
    if($LASTEXITCODE -ne 0){throw "$Name failed (exit $LASTEXITCODE). See $stepLog. Nothing was deployed."}
}
function Test-OnlySlowDerivedDataCacheWarnings($Report) {
    $slowRead = "^LogDerivedDataCache: .+: Loading .+ from '.+' is very slow \([0-9.]+ MiB/s\); consider disabling this cache store\.$"
    $warnedTests = @($Report.tests | Where-Object { $_.warnings -gt 0 })
    if ($warnedTests.Count -ne $Report.succeededWithWarnings) { return $false }
    foreach ($test in $warnedTests) {
        $warnings = @($test.entries | Where-Object { $_.event.type -ceq 'Warning' })
        if ($test.state -cne 'Success' -or $test.errors -ne 0 -or $warnings.Count -ne $test.warnings) {
            return $false
        }
        if (@($warnings | Where-Object { $_.event.message -cnotmatch $slowRead }).Count -ne 0) {
            return $false
        }
    }
    return $true
}
try {
    [void][IO.Directory]::CreateDirectory((Assert-BuildChild $runRoot))
    [void][IO.Directory]::CreateDirectory($logRoot)
    [IO.File]::WriteAllText((Join-Path $runRoot '.pipeline-run'),$runId)
    Push-Location $projectPath
    try {
        $editorArgs=@('StarshatterWarsEditor','Win64','Development',('-Project='+$projectFile),'-WaitMutex','-NoHotReloadFromIDE')
        if ($Cooled) { $editorArgs += '-MaxParallelActions=1' }
        else { $editorArgs += '-DisableAdaptiveUnity' }
        Run-NativeStep '1 Build Editor' $buildTool $editorArgs
        # Use ordinary GPU Scene buffers for the many short-lived preview worlds in this test process.
        Run-NativeStep '2 Automated tests' $EditorCommand @($projectFile,'-unattended','-UDPMESSAGING_TRANSPORT_ENABLE=false','-nop4','-nosplash','-nosound','-RenderOffscreen','-DisablePlugins=NeoStackAI','-ddc=InstalledNoZenLocalFallback','-ini:Engine:[ConsoleVariables]:r.GPUScene.UseReservedResources=0','-ini:EditorSettings:[/Script/UnrealEd.AnalyticsPrivacySettings]:bSendUsageData=False','-ExecCmds=Automation RunTests Starshatter','-TestExit=Automation Test Queue Empty',('-ReportExportPath='+$report),('-abslog='+(Join-Path $logRoot 'GameTests.log')))
        $testFile=Join-Path $report 'index.json'
        if(!(Test-Path -LiteralPath $testFile)){throw 'Tests did not produce a report. Cooking and deployment were stopped.'}
        $tests=Get-Content -LiteralPath $testFile -Raw|ConvertFrom-Json
        foreach($field in @('failed','succeededWithWarnings','notRun','inProcess','succeeded')) {
            $value=$tests.PSObject.Properties[$field]
            if(!$value -or $value.Value -isnot [ValueType] -or $value.Value -lt 0){throw "Invalid automated test report: missing or invalid $field. Nothing was deployed."}
        }
        if($tests.failed -gt 0 -or $tests.notRun -gt 0 -or $tests.inProcess -gt 0 -or $tests.succeeded -lt 1 -or
            ($tests.succeededWithWarnings -gt 0 -and !(Test-OnlySlowDerivedDataCacheWarnings $tests))){
            Write-Host "Passed $($tests.succeeded), failed $($tests.failed), warnings $($tests.succeededWithWarnings), not run $($tests.notRun), pending $($tests.inProcess)"
            foreach ($case in $tests.tests) {
                if ($case.state -eq 'Success' -and !$case.warnings -and !$case.errors) { continue }
                Write-Host "  $($case.fullTestPath) [$($case.state)]"
                $case.entries | Where-Object { $_.event.type -in 'Error','Warning' } |
                    Select-Object -First 4 | ForEach-Object { Write-Host "    $($_.event.message)" }
            }
            Write-Host "Report $testFile"
            throw 'Tests failed, had warnings, or were incomplete. See the test report; nothing was deployed.'
        }
        if($tests.succeededWithWarnings -gt 0){
            Write-Host "Tests passed. $($tests.succeededWithWarnings) tests reported slow Derived Data Cache reads. Details remain in the test report."
        }
        if(!$EconomyServerPackage){
            $wire=Join-Path $projectPath 'Saved/Automation/EconomyWireFixture.json'
            if(!(Test-Path -LiteralPath $wire -PathType Leaf) -or (Get-Item -LiteralPath $wire).LastWriteTimeUtc -lt $runStartedUtc){throw 'The current Unreal tests did not produce a fresh economy snapshot. Nothing was deployed.'}
            $nativeOutput=@(& (Join-Path $projectPath 'EconomyServer/Build-Server.ps1') -ProjectRoot $projectPath)
            $EconomyServerPackage=[string]($nativeOutput|Select-Object -Last 1)
            $parityReport=Join-Path $logRoot 'NativeProjectionParity'
            Run-NativeStep '2b Native projection parity' $EditorCommand @($projectFile,'-unattended','-nop4','-nosplash','-nosound','-RenderOffscreen','-DisablePlugins=NeoStackAI','-ddc=InstalledNoZenLocalFallback','-ini:EditorSettings:[/Script/UnrealEd.AnalyticsPrivacySettings]:bSendUsageData=False','-ExecCmds=Automation RunTests Starshatter.Economy.Service.ProjectionPreservesPlayer','-TestExit=Automation Test Queue Empty',('-SSWEconomyProjectionFixture='+(Join-Path $projectPath 'Saved/Automation/EconomyWireProjection.json')),('-ReportExportPath='+$parityReport),('-abslog='+(Join-Path $logRoot 'NativeProjectionParity.log')))
            $parityFile=Join-Path $parityReport 'index.json'
            if(!(Test-Path -LiteralPath $parityFile -PathType Leaf)){throw 'Native projection parity did not report results.'}
            $parity=Get-Content -LiteralPath $parityFile -Raw|ConvertFrom-Json
            if($parity.succeeded -ne 1 -or $parity.failed -ne 0 -or $parity.succeededWithWarnings -ne 0 -or $parity.notRun -ne 0){throw 'Native projection parity failed. Nothing was deployed.'}
        }
        $nativeManifest=Join-Path $EconomyServerPackage 'server-manifest.json'
        if(!(Test-Path -LiteralPath $nativeManifest -PathType Leaf)){throw 'Verified economy server package is missing. Publication stopped.'}
        $native=Get-Content -LiteralPath $nativeManifest -Raw|ConvertFrom-Json
        if(!$native.liveClientCutoverReady -or !$native.standbyAutostartReady -or $native.protocol -ne 1){throw 'Economy package has not passed live handoff tests.'}
        foreach($entry in $native.files){
            $base=[IO.Path]::GetFullPath($EconomyServerPackage).TrimEnd('\','/')+[IO.Path]::DirectorySeparatorChar
            $file=[IO.Path]::GetFullPath((Join-Path $base $entry.path))
            if(!$file.StartsWith($base,[StringComparison]::OrdinalIgnoreCase) -or !(Test-Path -LiteralPath $file -PathType Leaf) -or (Get-Item -LiteralPath $file).Length -ne $entry.length -or (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -ine $entry.sha256){throw 'Economy package integrity check failed.'}
        }
        # Unreal reads this path for both the compiled client and the Windows bootstrap.
        [void][IO.Directory]::CreateDirectory($package)
        Copy-Item -LiteralPath $sourceIcon -Destination (Join-Path $package 'Application.ico') -Force
        $cookArgs=@('BuildCookRun',('-project='+$projectFile),'-target=StarshatterWars','-platform=Win64','-clientconfig=Development','-build','-nocompileeditor','-cook','-stage','-pak','-iostore','-prereqs','-nodebuginfo','-archive',('-archivedirectory='+$archive),('-stagingdirectory='+$stage),('-unrealexe='+$EditorCommand),'-AdditionalCookerOptions=-ddc=InstalledNoZenLocalFallback','-unattended','-utf8output','-nop4')
        if ($Cooled) { $cookArgs += '-UbtArgs=-MaxParallelActions=1' }
        Run-NativeStep '3 Build cook and package' $uatTool $cookArgs
        $fresh=Assert-BuildChild (Join-Path $archive 'Windows')
        Copy-Item -LiteralPath $sourceIcon -Destination (Join-Path $fresh 'Application.ico')
        Copy-Item -LiteralPath $EconomyServerPackage -Destination (Join-Path $fresh 'EconomyServer') -Recurse
        $validation=@{Package=$fresh;StarServerPackage=$StarServerPackage;ProjectRoot=$projectPath;FeedRoot=$FeedRoot;PrivateKey=$PrivateKey;LauncherConfig=$LauncherConfig}
        $validated=& (Join-Path $PSScriptRoot 'Test-LauncherPackage.ps1') @validation
        if ($Cooled) {
            Invoke-SSWCooledStep 'Packaged startup' '' @($fresh,(Join-Path $logRoot 'PackagedStartup')) (Join-Path $logRoot 'PackagedStartup.log') -Startup
        } else {
            & (Join-Path $PSScriptRoot 'Test-PackagedStartup.ps1') -Package $fresh -ReportDirectory (Join-Path $logRoot 'PackagedStartup') | Out-Host
        }
        if($VerifyOnly) {
            $result=@{
                version=$validated.Version
                sourceCommit=$sourceCommit
                testsPassed=$tests.succeeded
                testsWithWarnings=$tests.succeededWithWarnings
                clientSha256=$validated.ClientSha256
                package=$fresh
                verifiedUtc=[DateTime]::UtcNow.ToString('o')
            }
            [IO.File]::WriteAllText((Join-Path $logRoot 'verification.json'),($result|ConvertTo-Json))
            Write-Host "Verified $($validated.Version) at $fresh. No installation, commit or publication requested."
            return
        }
        Write-Host "`n=== 4 Install fresh package at Build/Windows ==="
        [void](Assert-BuildChild $package);[void](Assert-BuildChild $previous)
        $hadPackage=Test-Path -LiteralPath $package
        if($hadPackage){[void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($previous));Move-Item -LiteralPath $package -Destination $previous}
        try {Move-Item -LiteralPath $fresh -Destination $package}
        catch {if($hadPackage -and !(Test-Path -LiteralPath $package)){Move-Item -LiteralPath $previous -Destination $package};throw}
        Write-Host "`n=== 5 Record verified build ==="
        $message=Join-Path $logRoot 'build-commit.txt'
        [IO.File]::WriteAllText($message,"Record verified Windows build $($validated.Version)`n`nSource commit: $sourceCommit`nEditor build, $($tests.succeeded) automated tests, client build, cook, package and isolated packaged-startup check passed. Includes packaged StarServer and the cross-process verified native economy service. Only build metadata is recorded automatically; unrelated staged and unstaged changes are preserved.`n")
        & git -C $projectPath diff --quiet HEAD -- Content/Build/build-version.json
        if($LASTEXITCODE -eq 1){& git -C $projectPath commit --only -F $message -- Content/Build/build-version.json;if($LASTEXITCODE -ne 0){throw 'The build passed but its metadata commit failed. Publication was stopped.'}}
        elseif($LASTEXITCODE -ne 0){throw 'Could not check the build metadata for its commit.'}
        Write-Host '=== 6 Build or reuse launcher installer ==='
        $launcherInstaller=Prepare-LauncherInstaller
        Write-Host "Launcher $($launcherInstaller.Version): $($launcherInstaller.Path)"
        Write-Host '=== 7 ZIP and deploy to launcher ==='
        $publish=@{Package=$package;StarServerPackage=$StarServerPackage;Output=(Join-Path $buildRoot 'Windows.zip');FeedRoot=$FeedRoot;ProjectRoot=$projectPath;PrivateKey=$PrivateKey;LauncherConfig=$LauncherConfig;About=$About}
        & (Join-Path $PSScriptRoot 'Publish-LauncherBuild.ps1') @publish *>&1 | Tee-Object -FilePath (Join-Path $logRoot 'Publish.log') | Out-Host
        try {
            $launcherUpdate=Update-InstalledLauncher $launcherInstaller
        } catch {
            $launcherUpdate='Upgrade failed'
            Write-Warning "The game feed was published. $($_.Exception.Message)"
        }
        Write-Host "Launcher application: $launcherUpdate"
        $summary=@{launcherInstaller=$launcherInstaller.Path;launcherVersion=$launcherInstaller.Version;launcherUpdate=$launcherUpdate;version=$validated.Version;sourceCommit=$sourceCommit;buildCommit=(& git -C $projectPath rev-parse HEAD).Trim();testsPassed=$tests.succeeded;package=$package;previousPackage=$(if($hadPackage){$previous}else{$null});feed=[IO.Path]::GetFullPath($FeedRoot);completedUtc=[DateTime]::UtcNow.ToString('o')}
        [IO.File]::WriteAllText((Join-Path $logRoot 'build-summary.json'),($summary|ConvertTo-Json -Depth 5))
        if(!$KeepStaging) {
            try {
                $cleanup=Assert-BuildChild $runRoot
                if(Test-Path -LiteralPath $cleanup -PathType Container -ErrorAction Stop) {
                    $marker=Join-Path $cleanup '.pipeline-run'
                    if(!(Test-Path -LiteralPath $marker -PathType Leaf -ErrorAction Stop) -or
                       [IO.File]::ReadAllText($marker) -cne $runId) {
                        throw 'Staging ownership marker missing or changed. Directory preserved.'
                    }
                    Remove-Item -LiteralPath $cleanup -Recurse -Force -ErrorAction Stop
                }
            } catch {
                Write-Warning "Build $($validated.Version) was published. Staging cleanup stopped at $runRoot. $($_.Exception.Message)"
            }
        }
        Write-Host "`nCOMPLETE: $($validated.Version) is available in the launcher. Choose Check for Updates."
        Write-Host "Logs and build record: $logRoot"
        if (Test-Path -LiteralPath (Join-Path $buildRoot 'PreviousWindows') -PathType Container) {
            try {
                & (Join-Path $PSScriptRoot 'Archive-PreviousWindows.ps1') -PreviousWindows (Join-Path $buildRoot 'PreviousWindows')
            } catch {
                Write-Warning "Deployment succeeded. Older Windows packages remain on D: because archiving stopped: $($_.Exception.Message)"
            }
        }
    } finally {Pop-Location}
} catch {Write-Host "`nSTOPPED: $($_.Exception.Message)";Write-Host "Logs: $logRoot";throw}
finally {$pipelineLock.Dispose()}
