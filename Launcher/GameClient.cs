using System.Diagnostics;
using System.IO;
#if SSW_PACKAGE_PROBE
using System.Windows.Threading;
#endif

namespace StarshatterWarsLauncher;

internal static class GameClient
{
    internal static void AddFlightArguments(ProcessStartInfo start,WslFlightLink link)
    {
        start.ArgumentList.Add(link.Address);
        start.ArgumentList.Add("-SSWFractalVerseClient");
        start.ArgumentList.Add("-FractalVerseSignIn");
        // Practice uses BasicProfile only. The EOS friends overlay requires friends_list.
        start.ArgumentList.Add("-ini:Engine:[/Script/OnlineSubsystemEOS.EOSSettings]:bEnableSocialOverlay=False");
    }

    internal static Process? Start(ProcessStartInfo start) => Process.Start(start);

#if SSW_PACKAGE_PROBE
    // This mode exists only in the build-time launcher, never in the installed MSI.
    internal static int VerifyPackage(string[] args)
    {
        if (args.Length != 3) return 2;
        var package = Path.GetFullPath(args[1]);
        var report = Path.GetFullPath(args[2]);
        var executable = Path.Combine(package, "StarshatterWars", "Binaries", "Win64", "StarshatterWars.exe");
        if (!File.Exists(executable) || !Directory.Exists(report)) return 2;
        var start = new ProcessStartInfo(executable)
        {
            WorkingDirectory = package, UseShellExecute = false,
            CreateNoWindow = true, WindowStyle = ProcessWindowStyle.Hidden
        };
        bool career = args[0] == "--profile-career";
        bool profile = career || args[0] == "--profile-orion";
        if (career)
        {
            // Use the launcher's normal Epic handoff. An unattended profile must
            // never open an account portal or silently switch to a local pilot.
            using var timeout = new CancellationTokenSource(TimeSpan.FromMinutes(1));
            try
            {
                string game = Path.Combine(package, "StarshatterWars.exe");
                // EOS initialization, login, ticks and release require a single thread.
                // The probe runs before the normal WPF dispatcher loop starts.
                var frame = new DispatcherFrame();
                var login = Dispatcher.CurrentDispatcher.InvokeAsync(() =>
                    PlatformSignIn.EpicAsync(game, executable, timeout.Token, allowPortal: false)).Task.Unwrap();
                _ = login.ContinueWith(_ => frame.Continue = false, TaskScheduler.Default);
                Dispatcher.PushFrame(frame);
                string artifact = login.GetAwaiter().GetResult();
                start.ArgumentList.Add("-ini:Engine:[OnlineSubsystem]:DefaultPlatformService=EOS");
                start.ArgumentList.Add("-SSWLauncherProvider=EOS");
                start.ArgumentList.Add("-EOSArtifactNameOverride=" + artifact);
            }
            catch (OperationCanceledException) { return 6; }
            catch (InvalidOperationException) { return 5; }
        }
        if (profile)
        {
            using var manager = new EconomyServerManager();
            var link = Task.Run(() => EconomyMonitor.ConnectForPlayAsync(manager, executable,
                Path.Combine(Path.GetDirectoryName(ServiceEndpoints.SettingsPath)!, "NL"), default)).GetAwaiter().GetResult();
            if (link.Status is not { CheckpointReady: true }) return 4;
            start.CreateNoWindow = false;
            start.WindowStyle = ProcessWindowStyle.Normal;
        }
        var mode = profile ? new[] {
            "-windowed", "-ResX=1280", "-ResY=720", "-SSWLogging", "-statnamedevents",
            "-trace=cpu,frame,gpu,bookmark", "-tracefile=" + Path.Combine(report, "Orion.utrace")
        } : new[] { "-unattended", "-NullRHI", "-ExecCmds=quit" };
        foreach (var arg in mode) start.ArgumentList.Add(arg);
        foreach (var arg in new[] {
            "-nosplash", "-nosound",
            "-UserDir=" + Path.Combine(report, "IsolatedUser"),
            "-abslog=" + Path.Combine(report, "PackagedStartup.log")
        }) start.ArgumentList.Add(arg);
        if (!career) foreach (var arg in new[] {
            "-ini:Engine:[OnlineSubsystem]:DefaultPlatformService=NULL",
            "-ini:Game:[/Script/StarshatterWars.SSWDiagnosticsSettings]:bRequirePlatformSignIn=False"
        }) start.ArgumentList.Add(arg);
        using var client = Start(start);
        if (client == null) return 3;
        client.WaitForExit();
        return client.ExitCode;
    }
#endif
}
