[CmdletBinding()]
param([string]$Destination = "$HOME\Downloads", [string]$Identity = "$HOME\.ssh\ssw_nl")
$ErrorActionPreference='Stop'
$raw = & ssh -o BatchMode=yes -o StrictHostKeyChecking=yes -o ConnectTimeout=10 -i $Identity root@5.175.221.5 'python3 /opt/ssw/fv2-184225/admin_report.py'
if ($LASTEXITCODE -ne 0 -or ($raw | ConvertFrom-Json).format -ne 'ssw-admin-1') {throw 'No authenticated universe report available'}
$path = Join-Path $Destination ("Universe-{0}.json" -f (Get-Date -Format 'yyyyMMdd-HHmmss-fff'))
[IO.File]::WriteAllText($path,$raw,[Text.UTF8Encoding]::new($false))
Write-Output $path
