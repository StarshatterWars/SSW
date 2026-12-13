#Requires -Version 7.0
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$PreviousWindows,
    [string]$BackupDirectory = 'E:/SSW_Backup/Windows',
    [ValidateRange(1, 100)][int]$Keep = 10
)
$ErrorActionPreference = 'Stop'
$sourceRoot = Get-Item -LiteralPath $PreviousWindows
if (!$sourceRoot.PSIsContainer -or $sourceRoot.Name -ine 'PreviousWindows' -or
    ($sourceRoot.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
    throw 'Expected the ordinary PreviousWindows package directory.'
}
$expired = @(Get-ChildItem -LiteralPath $sourceRoot.FullName -Directory |
    Where-Object Name -Match '^\d{8}-\d{6}Z-[0-9a-f]{8}$' |
    Sort-Object Name -Descending | Select-Object -Skip $Keep | Sort-Object Name)
if (!$expired.Count) { return }

$backupPath = [IO.Path]::GetFullPath($BackupDirectory)
$backupDrive = [IO.Path]::GetPathRoot($backupPath)
if (!(Test-Path -LiteralPath $backupDrive -PathType Container)) { throw "Backup drive is unavailable: $backupDrive" }
if ($backupPath.StartsWith($sourceRoot.FullName + [IO.Path]::DirectorySeparatorChar,
    [StringComparison]::OrdinalIgnoreCase) -or $backupPath -ieq $sourceRoot.FullName) {
    throw 'The backup must be outside PreviousWindows.'
}
[void][IO.Directory]::CreateDirectory($backupPath)
for ($parent = Get-Item -LiteralPath $backupPath; $parent; $parent = $parent.Parent) {
    if ($parent.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Backup path contains a link: $parent" }
}

foreach ($package in $expired) {
    $source = (Resolve-Path -LiteralPath $package.FullName).ProviderPath
    $tree = @(Get-ChildItem -LiteralPath $source -Recurse -Force)
    if ([IO.Path]::GetDirectoryName($source) -ine $sourceRoot.FullName -or
        ($package.Attributes -band [IO.FileAttributes]::ReparsePoint) -or
        ($tree | Where-Object { $_.Attributes -band [IO.FileAttributes]::ReparsePoint })) {
        throw "Unexpected package path: $source"
    }
    $files = @($tree | Where-Object { !$_.PSIsContainer })
    if (!$files.Count) { throw "Package is empty: $source" }
    $fileFields = @('FullName', 'Length', 'LastWriteTimeUtc', 'Attributes')
    $snapshot = @($files | Select-Object $fileFields)
    $zip = Join-Path $backupPath ($package.Name + '.zip')
    $workingZip = $zip + '.' + [guid]::NewGuid().ToString('N') + '.partial'
    $existing = Test-Path -LiteralPath $zip -PathType Leaf
    if (!$existing) {
        [IO.Compression.ZipFile]::CreateFromDirectory($source, $workingZip, [IO.Compression.CompressionLevel]::Fastest, $false)
    }
    $archive = [IO.Compression.ZipFile]::OpenRead($(if ($existing) { $zip } else { $workingZip }))
    try {
        $entries = @($archive.Entries | Where-Object Name)
        if ($entries.Count -ne $files.Count) { throw "Backup has an unexpected file count: $zip" }
        $prefix = $package.Name + '/'
        $hasPackageRoot = !($entries | Where-Object { !$_.FullName.StartsWith($prefix, [StringComparison]::Ordinal) } | Select-Object -First 1)
        foreach ($file in $files) {
            $name = [IO.Path]::GetRelativePath($source, $file.FullName).Replace('\', '/')
            if ($hasPackageRoot) { $name = $prefix + $name }
            $entry = $archive.GetEntry($name)
            if (!$entry -or $entry.Length -ne $file.Length) { throw "Backup is missing or incomplete: $name" }
            $stream = $entry.Open()
            try {
                if ((Get-FileHash -InputStream $stream).Hash -cne (Get-FileHash -LiteralPath $file.FullName).Hash) {
                    throw "Backup content differs: $name"
                }
            } finally { $stream.Dispose() }
        }
    } finally { $archive.Dispose() }
    if (!$existing) { [IO.File]::Move($workingZip, $zip) }

    $resolved = (Resolve-Path -LiteralPath $source).ProviderPath
    if ($resolved -ine $source -or
        [IO.Path]::GetDirectoryName($resolved) -ine $sourceRoot.FullName -or
        ((Get-Item -LiteralPath $resolved).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw "Package path changed during backup: $source"
    }
    $current = @(Get-ChildItem -LiteralPath $resolved -Recurse -Force)
    $currentFiles = @($current | Where-Object { !$_.PSIsContainer } | Select-Object $fileFields)
    if ($current.Count -ne $tree.Count -or !$currentFiles.Count -or
        @(Compare-Object $tree $current -Property FullName, Attributes).Count -or
        @(Compare-Object $snapshot $currentFiles -Property $fileFields).Count) {
        throw "Package changed during backup: $source"
    }
    Remove-Item -LiteralPath $resolved -Recurse -Force
    Write-Host "Archived previous Windows package: $zip"
}
