#Requires -Version 7.0
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Package,
    [string]$ReportDirectory,
    [ValidateRange(15,300)][int]$TimeoutSeconds=120
)
$ErrorActionPreference='Stop'
$packagePath=[IO.Path]::GetFullPath($Package)
$exe=Join-Path $packagePath 'StarshatterWars/Binaries/Win64/StarshatterWars.exe'
if(!(Test-Path -LiteralPath $exe -PathType Leaf)){throw "Packaged client executable missing: $exe"}
if(!$ReportDirectory){$ReportDirectory=Join-Path ([IO.Path]::GetTempPath()) ('SSW-Startup-'+[guid]::NewGuid().ToString('N'))}
$reportPath=[IO.Path]::GetFullPath($ReportDirectory)
[void][IO.Directory]::CreateDirectory($reportPath)
$userPath=Join-Path $reportPath 'IsolatedUser'
$logPath=Join-Path $reportPath 'PackagedStartup.log'
# Only the build-time launcher includes the isolated startup test entry point.
$probeDir=Join-Path $reportPath 'ProbeLauncher'
& dotnet build (Join-Path $PSScriptRoot 'StarshatterWarsLauncher.csproj') -c Release -p:SSWPackageProbe=true --artifacts-path (Join-Path $reportPath 'ProbeBuild') -o $probeDir --nologo | Out-Host
if($LASTEXITCODE -ne 0){throw 'Could not build the release validation launcher.'}
$launcher=Join-Path $probeDir 'StarshatterWarsLauncher.exe'
$start=[Diagnostics.ProcessStartInfo]::new($launcher)
$start.WorkingDirectory=$probeDir;$start.UseShellExecute=$false;$start.CreateNoWindow=$true;$start.WindowStyle=[Diagnostics.ProcessWindowStyle]::Hidden
foreach($arg in @('--verify-package',$packagePath,$reportPath)){
    $start.ArgumentList.Add($arg)
}
$watch=[Diagnostics.Stopwatch]::StartNew()
$probe=[Diagnostics.Process]::Start($start)
if(!$probe){throw 'Could not start packaged startup probe.'}
try{
    if(!$probe.WaitForExit($TimeoutSeconds*1000)){
        $probe.Kill($true);$probe.WaitForExit()
        throw "Packaged startup timed out. Nothing should be published. Log: $logPath"
    }
    $exitCode=$probe.ExitCode
    $result=@{launcher=$launcher;executable=$exe;exitCode=$exitCode;seconds=$watch.Elapsed.TotalSeconds;isolatedUser=$userPath;log=$logPath}
    [IO.File]::WriteAllText((Join-Path $reportPath 'startup-result.json'),($result|ConvertTo-Json))
    if($exitCode -ne 0){throw "Packaged startup failed (exit $exitCode). Nothing should be published. Log: $logPath"}
    if(!(Test-Path -LiteralPath $logPath)){throw 'Packaged startup produced no log; startup could not be verified.'}
    $text=[IO.File]::ReadAllText($logPath)
    if($text -match 'Fatal error:|ObjectSerializationError:'){throw "Packaged startup reported a fatal error. Log: $logPath"}
    Write-Host ('Packaged offline startup passed in {0:N2}s; isolated saves; log: {1}' -f $watch.Elapsed.TotalSeconds,$logPath)
    [pscustomobject]$result
}finally{$probe.Dispose()}
