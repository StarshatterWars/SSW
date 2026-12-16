using System.Diagnostics;
using System.IO;

namespace StarshatterWarsLauncher;

internal static class GameClient
{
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
        foreach (var arg in new[] {
            "-unattended", "-nosplash", "-nosound", "-NullRHI", "-ExecCmds=quit",
            "-UserDir=" + Path.Combine(report, "IsolatedUser"),
            "-abslog=" + Path.Combine(report, "PackagedStartup.log"),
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
