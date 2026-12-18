#if SSW_PACKAGE_PROBE
using System.Diagnostics;
using System.IO;

namespace StarshatterWarsLauncher;

internal static class UniverseProbe
{
    public static int Run(string[] args)
    {
        if (args.Length != 4 || args[1] is not ("ground" or "flight" or "mouse" or "manual" or "lag" or "guest" or "gates")) return 2;
        var project = Path.GetFullPath("StarshatterWars.uproject");
        string folder = Path.GetFullPath(args[2]);
        string engine = Path.GetFullPath(args[3]);
        Directory.CreateDirectory(folder);
        var binary=Path.Combine(engine,"StarshatterWars","Binaries","Win64","StarshatterWars.exe");
        bool packaged=File.Exists(binary);
        var start = new ProcessStartInfo(packaged ? binary : Path.Combine(engine,"Engine","Binaries","Win64","UnrealEditor-Cmd.exe"))
            { WorkingDirectory=packaged ? engine : Path.GetDirectoryName(project)!, UseShellExecute=false, CreateNoWindow=true };
        if (!packaged) start.ArgumentList.Add(project);
        using var link = args[1] is "guest" or "gates" ? null : Task.Run(()=>WslFlightLink.OpenAsync(args[1]=="manual" ? 17880 : 17883,CancellationToken.None)).GetAwaiter().GetResult();
        if(link!=null) GameClient.AddFlightArguments(start,link);
        else if (args[1]=="guest") { start.ArgumentList.Add("127.0.0.1:17883?FractalVerseProtocol=1"); start.ArgumentList.Add("-SSWFractalVerseClient"); }
        foreach (var argument in new[]{"-game",
            "-nosplash","-nosound","-nop4","-SSWLogging","-DisablePython","-corelimit=2","-NoLiveCoding",
            "-UserDir="+Path.Combine(folder,"User"),"-abslog="+Path.Combine(folder,"client.log")})
            start.ArgumentList.Add(argument);
        if (args[1]=="gates")
        {
            foreach(var arg in new[]{"-NullRHI","-unattended","-NoSound","-ExecCmds=Automation RunTests Starshatter.Travel.LiveGate",
                "-TestExit=Automation Test Queue Empty","-ReportExportPath="+Path.Combine(folder,"report")})
                start.ArgumentList.Add(arg);
        }
        else if (args[1]=="guest")
        {
            foreach(var arg in new[]{"-NullRHI","-unattended","-ExecCmds=t.MaxFPS 10"}) start.ArgumentList.Add(arg);
        }
        else
        {
            foreach(var arg in new[]{"-windowed","-ResX=1920","-ResY=1080","-NoVSync",
                "-ExecCmds=t.MaxFPS 90,r.ScreenPercentage 100,r.DynamicRes.OperationMode 0",
                "-SSWPerfCapture","-SSWPerfFractalFlightOnly","-SSWPerfScenario=WSLFlight","-SSWPerfWarmup=3","-SSWPerfSeconds=18",
                "-SSWLauncherProvider=EOS"}) start.ArgumentList.Add(arg);
            if(args[1] is "flight" or "mouse" or "lag") start.ArgumentList.Add("-FractalVerseFlightProbe");
            if(args[1]=="lag")
                foreach (var arg in new[]{"-PktIncomingLagMin=80","-PktIncomingLagMax=160","-PktIncomingLoss=5"}) start.ArgumentList.Add(arg);
            if(args[1] is "mouse" or "lag") start.ArgumentList.Add("-FractalVerseMouseProbe");
        }
        using var process = GameClient.Start(start);
        if (process is null) return 3;
        File.WriteAllText(Path.Combine(folder,"client.pid"),process.Id.ToString());
        process.WaitForExit();
        return process.ExitCode;
    }
}
#endif
