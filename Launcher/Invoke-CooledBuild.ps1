#Requires -Version 7.0
# Worker mode runs only the current build/test step. The parent owns the
# release lock, package rollback and signing, including on a thermal stop.
if ($MyInvocation.InvocationName -ne '.' -and $env:SSW_COOLED_STEP) {
    $ErrorActionPreference='Stop'
    $step=ConvertFrom-Json -InputObject $env:SSW_COOLED_STEP -AsHashtable
    Remove-Item Env:SSW_COOLED_STEP
    Set-Location -LiteralPath $step.root
    if ($step.startup) {
        & (Join-Path $PSScriptRoot 'Test-PackagedStartup.ps1') -Package $step.argv[0] -ReportDirectory $step.argv[1] | Out-Host
        exit 0
    }
    $PSNativeCommandUseErrorActionPreference=$false
    $argv=[string[]]$step.argv
    & $step.command @argv 2>&1 | Tee-Object -FilePath $step.log | Out-Host
    exit $LASTEXITCODE
}

function Read-SSWBuildTemperature {
    $rows=@(nvidia-smi.exe --query-gpu=name,temperature.gpu --format=csv,noheader,nounits)
    if ($LASTEXITCODE -ne 0 -or !$rows.Count) { throw 'GPU temperature unavailable. Build stopped.' }
    $peak=0
    foreach ($row in $rows) {
        if ($row -notmatch ',\s*(\d+)$' -or [int]$Matches[1] -lt 1) { throw "Invalid GPU reading ($row). Build stopped." }
        $peak=[Math]::Max($peak,[int]$Matches[1])
    }
    return $peak
}

function Invoke-SSWCooledStep([string]$Name,[string]$Command,[string[]]$Arguments,[string]$StepLog,[switch]$Startup) {
    $guardLog=Join-Path (Split-Path $StepLog) 'Cooling.log'
    $startLimit=if ($script:StartTemperature -eq 51) { 51 } else { 49 }
    $nextMessage=[datetime]::MinValue
    while ($true) {
        $temp=Read-SSWBuildTemperature
        $seconds=[Math]::Max(0.0,[Math]::Ceiling(($script:SSWNextStart-[datetime]::UtcNow).TotalSeconds))
        $busy=Get-Process UnrealEditor,UnrealEditor-Cmd,StarshatterWars,StarshatterWars-Win64-Development -ErrorAction SilentlyContinue
        if (!$busy -and !$seconds -and $temp -le $startLimit) { break }
        if ([datetime]::UtcNow -ge $nextMessage) {
            Write-Host "Waiting for $Name. GPU $temp C (start <=$startLimit C), cooldown $seconds s, active clients $(@($busy | Where-Object { $_ }).Count)."
            $nextMessage=[datetime]::UtcNow.AddSeconds(30)
        }
        Start-Sleep -Seconds 3
    }
    $info=[Diagnostics.ProcessStartInfo]::new((Join-Path $PSHOME 'pwsh.exe'))
    $info.UseShellExecute=$false
    foreach ($arg in @('-NoLogo','-NoProfile','-File',$PSCommandPath)) { $info.ArgumentList.Add($arg) }
    $info.Environment['DOTNET_PROCESSOR_COUNT']='2'
    $info.Environment['SSW_COOLED_STEP']=@{root=$PWD.Path;command=$Command;argv=$Arguments;log=$StepLog;startup=$Startup.IsPresent}|ConvertTo-Json -Compress
    $peak=$temp
    "$(Get-Date -Format o) $Name start $temp C" | Add-Content -LiteralPath $guardLog
    $child=[Diagnostics.Process]::Start($info)
    try {
        while (!$child.WaitForExit(350)) {
            $temp=Read-SSWBuildTemperature
            $peak=[Math]::Max($temp,$peak)
            if ($temp -ge 65) { throw "GPU reached $temp C during $Name. Stopping at the 65 C cutoff." }
        }
        if ($child.ExitCode -ne 0) { throw "$Name failed (exit $($child.ExitCode)). See $StepLog." }
    } finally {
        if (!$child.HasExited) { $child.Kill($true); $child.WaitForExit() }
        $child.Dispose()
        $script:SSWNextStart=[datetime]::UtcNow.AddSeconds(120)
        "$(Get-Date -Format o) $Name peak $peak C" | Add-Content -LiteralPath $guardLog
    }
}
$script:SSWNextStart=[datetime]::MinValue
