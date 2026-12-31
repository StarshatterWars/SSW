# Offline two-pilot flight check

Use Development targets built from the same checkout of StarshatterWars. This check uses the native SSW game instance, a disposable Linux world, two synthetic Falcons in Janus / Janek, and no display or platform sign-in. It does not test the retail boot flow. The dedicated server only allocates these two seats in a Development server build with the explicit offline flag, NullRHI and loopback binding. No incoming pilot ID selects a seat.

From the project root on Windows, with the UE Linux SDK configured and a current editor for cooking, run each command separately and check its result.

```powershell
$bat = 'C:/UE/UnrealEngine-5.8.4/Engine/Build/BatchFiles/Build.bat'
& $bat FractalVerse Linux Development "$PWD/StarshatterWars.uproject" -WaitMutex -MaxParallelActions=4 -NoUBA
& $bat StarshatterWars Win64 Development "$PWD/StarshatterWars.uproject" -WaitMutex -MaxParallelActions=4 -NoUBA
dotnet build Launcher/StarshatterWarsLauncher.csproj -p:SSWPackageProbe=true -o Saved/PairLauncherNative
./Tools/FractalVerse/Stage-PairClient.ps1
./Tools/FractalVerse/Build-Server.ps1 -SkipCompiledTarget -ServerPlatform Linux -WorkRoot "$PWD/Saved/PairCook" -ArchiveRoot "$PWD/Saved/PairCook/Archive"
```

With a local Linux universe service executable and the exported Saved/Automation/EconomyWireFixture.json, start the server in WSL Ubuntu from /mnt/d/SSW. Substitute the service binary path. Use a new run directory each time.

```bash
mkdir -p Saved/fvcheck
mkdir Saved/fvcheck/pair-example
bash Tools/FractalVerse/pair_server.sh Saved/fvcheck/pair-example /path/to/service
```

After the server log shows the IP driver listening on 17883, run from Windows with Python and psutil. Leave the port free on the Windows side for the relay.

```powershell
$run = 'Saved/fvcheck/pair-example'
try {
    python Tools/FractalVerse/pair_flight.py "$run/clients" Saved/PairLauncherNative/StarshatterWarsLauncher.exe Saved/PairCook/ClientStage/Windows
    if ($LASTEXITCODE) { throw 'Check the three logs and the pair report' }
} finally {
    New-Item -ItemType File "$run/stop"
}
```

The 12-second baseline, 35-second impaired interval and 12-second recovery run over the same connections. Each impaired direction independently drops packets with probability 0.05 and schedules surviving packets with 80–160 ms added delay. The report records attempted and dropped datagrams by port and direction. Ack is the last applied input sequence, not an input count. Offset is the residual positional smoothing vector magnitude in simulation units, not a measurement of visible jitter. Report creation precedes validation. Require PASS and zero exit status.
