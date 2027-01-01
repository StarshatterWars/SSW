#if SSW_PACKAGE_PROBE
using System.Diagnostics;
using System.Windows.Threading;
using System.IO;

namespace StarshatterWarsLauncher;

internal static class UniverseProbe
{
    public static int Run(string[] args)
    {
        if (args.Length==4 && args[1]=="catalog") return CatalogProbe.Run(args[2],args[3]).GetAwaiter().GetResult();
        if (args.Length != 4 || args[1] is not ("pair" or "ground" or "flight" or "mouse" or "manual" or "lag" or "guest" or "gates" or "cockpit-gates" or "janek-sky" or "orion-salvo" or "orion-walk" or "janek-walk" or "agent-restart" or "survey-viewer")) return 2;
        bool restart=args[1]=="agent-restart";
        var phase=Environment.GetEnvironmentVariable("SSW_AGENT_RESTART");
        if (restart && phase is not ("1" or "2" or "3")) return 2;
        bool janek=args[1]=="janek-walk";
        bool walk=args[1]=="orion-walk";
        var deck=Environment.GetEnvironmentVariable("SSW_PROBE_DECK");
        if (walk && (!int.TryParse(deck, out int number) || number is < 1 or > 14 || deck != number.ToString())) return 2;
        var project = Path.GetFullPath("StarshatterWars.uproject");
        string folder = Path.GetFullPath(args[2]);
        string engine = Path.GetFullPath(args[3]);
        string isolated = Path.Combine(folder,"IsolatedUser");
        if (restart) folder = Path.Combine(folder,"phase"+phase);
        Directory.CreateDirectory(folder);
        var binary=Path.Combine(engine,"StarshatterWars","Binaries","Win64","StarshatterWars.exe");
        bool packaged=File.Exists(binary);
        if (packaged && (args[1] is "cockpit-gates" or "janek-sky" or "orion-salvo")) return 2;
        var start = new ProcessStartInfo(packaged ? binary : Path.Combine(engine,"Engine","Binaries","Win64","UnrealEditor-Cmd.exe"))
            { WorkingDirectory=packaged ? engine : Path.GetDirectoryName(project)!, UseShellExecute=false, CreateNoWindow=true };
        if (!packaged) start.ArgumentList.Add(project);
        if (args[1]=="survey-viewer")
        {
            if (!packaged) return 2;
            foreach (var option in new[]{"-windowed","-ResX=1920","-ResY=1080","-ForceRes","-RenderOffscreen",
                "-NoEOS","-NoSteam","-NoAnalytics","-nosound","-nosplash","-SSWLogging","-unattended","-dx12","-sm6",
                "-ini:Engine:[OnlineSubsystem]:DefaultPlatformService=NULL",
                "-ini:Game:[/Script/StarshatterWars.SSWDiagnosticsSettings]:bRequirePlatformSignIn=False",
                "-ini:Engine:[SystemSettings]:t.MaxFPS=30","-UserDir="+isolated,"-abslog="+Path.Combine(folder,"client.log"),
                "-ReferenceCaptureDir="+folder,"-ExecCmds=Automation RunTests Starshatter.Menu.PlanetarySurvey",
                "-TestExit=Automation Test Queue Empty","-ReportExportPath="+Path.Combine(folder,"report")})
                start.ArgumentList.Add(option);
            using var viewer=Process.Start(start)!;
            if (!viewer.WaitForExit(150000)) { viewer.Kill(true); return 3; }
            return viewer.ExitCode;
        }
        if (restart && !packaged) return 2;
        if (restart || args[1]=="gates" && Environment.GetEnvironmentVariable("SSW_PROBE_LIVE_GATES")=="1")
        {
            using var manager = new EconomyServerManager();
            var connection = Task.Run(()=>EconomyMonitor.ConnectForPlayAsync(manager, null,
                Path.Combine(Path.GetDirectoryName(ServiceEndpoints.SettingsPath)!, "NL"), CancellationToken.None)).GetAwaiter().GetResult();
            if (restart)
            {
                var directory = Path.Combine(Path.GetDirectoryName(ServiceEndpoints.SettingsPath)!, "NL");
                if (!EconomyMonitor.UsesPrivateLink(connection, directory)) return 5;
                using var remote = new EconomyMonitor(directory, EconomyServerManager.StateDirectory);
                var live = Task.Run(()=>remote.InspectAsync(CancellationToken.None)).GetAwaiter().GetResult();
                if (live.Status is not { CheckpointReady:true, NpcAuthorityActive:true } ||
                    live.Status.WorldId != connection.Status?.WorldId || live.Status.ProcessId != connection.Status?.ProcessId)
                    return 5;
                File.WriteAllText(Path.Combine(folder,"remote.log"),$"{live.Label} server={live.Status.ProcessId} revision={live.Status.Revision}");
            }
            File.WriteAllText(Path.Combine(folder,"link.log"),connection.Label);
            if (connection.Status is not { CheckpointReady:true, NpcAuthorityActive:true }) return 5;
            start.ArgumentList.Add("-SSWIntegrationEconomy");
            start.ArgumentList.Add("-SSWLiveGateAudit");
        }
        if (args[1]=="janek-sky") start.ArgumentList.Add("/Game/Maps/JanekWorldScapeDemoTest");
        using var link = restart || janek || walk || args[1] is "pair" or "guest" or "gates" or "cockpit-gates" or "janek-sky" or "orion-salvo" ? null : Task.Run(()=>WslFlightLink.OpenAsync(args[1]=="manual" ? 17880 : 17883,CancellationToken.None)).GetAwaiter().GetResult();
        if(link!=null) GameClient.AddFlightArguments(start,link);
        else if (args[1] is "guest" or "pair") { start.ArgumentList.Add("127.0.0.1:17883?FractalVerseProtocol=2"); start.ArgumentList.Add("-SSWFractalVerseClient"); }
        foreach (var argument in new[]{"-game",
            "-nosplash","-nosound","-nop4","-SSWLogging","-DisablePython",args[1]=="orion-salvo" ? "-corelimit=6" : (walk || janek) ? (Environment.GetEnvironmentVariable("SSW_ORION_REVIEW")=="sortie" ? "-corelimit=4" : "-corelimit=6") : "-corelimit=2","-NoLiveCoding",
            "-UserDir="+(restart || walk || janek ? isolated : Path.Combine(folder,"User")),"-abslog="+Path.Combine(folder,"client.log")})
            start.ArgumentList.Add(argument);
        if (Environment.GetEnvironmentVariable("SSW_PROBE_OFFSCREEN")=="1" && (janek || walk || args[1] is "cockpit-gates" or "janek-sky"))
            start.ArgumentList.Add("-RenderOffscreen");
        if (janek)
        {
            foreach (var option in new[]{"-windowed","-ResX=1920","-ResY=1080","-ForceRes","-unattended",
                "-NoVSync","-d3d12","-sm6","-preferNvidia","-JanekApronProbe",
                "-ini:Game:[/Script/StarshatterWars.SSWDiagnosticsSettings]:bRequirePlatformSignIn=False",
                "-ini:Engine:[SystemSettings]:r.ScreenPercentage=100",
                "-ExecCmds=t.MaxFPS 72,r.DynamicRes.OperationMode 0,r.ScreenPercentage 100,Janek.ApronWalk"})
                start.ArgumentList.Add(option);
        }
        else if (walk)
        {
            var review=Environment.GetEnvironmentVariable("SSW_ORION_REVIEW");
            bool cooled=review=="sortie" && Environment.GetEnvironmentVariable("SSW_ORION_COOLED")=="1";
            if (cooled)
            {
                start.ArgumentList.Add("-d3d12");
                start.ArgumentList.Add("-sm6");
                start.ArgumentList.Add("-graphicsadapter=0");
                start.ArgumentList.Add("-ini:Engine:[SystemSettings]:t.MaxFPS=24");
            }
            if (review=="engineering") start.ArgumentList.Add("-ini:Engine:[SystemSettings]:t.MaxFPS=15");
            if (review=="rooms") start.ArgumentList.Add("-OrionSurvey");
            if (review=="sortie")
            {
                // The instructor's facial track is bound to the live voice component.
                start.ArgumentList.Remove("-nosound");
                start.ArgumentList.Add("-OrionQualification");
                if (Environment.GetEnvironmentVariable("SSW_ORION_MOVIE")=="1")
                {
                    start.ArgumentList.Add("-OrionMovie");
                    start.ArgumentList.Add("-NoBorder");
                }
            }
            if (int.TryParse(Environment.GetEnvironmentVariable("SSW_PROBE_LEG"),out int leg) && leg>=0 && leg<6)
                start.ArgumentList.Add("-OrionSingleLeg="+leg);
            bool movie = cooled || review=="watch" || start.ArgumentList.Contains("-OrionMovie");
            bool fullHd = cooled && start.ArgumentList.Contains("-OrionMovie") &&
                Environment.GetEnvironmentVariable("SSW_ORION_FULL_HD") == "1";
            string movieSize = fullHd ? "1920x1080w" : "1280x720w";
            string movieScale = fullHd ? "66.67" : "50";
            // Keep the isolated movie mix audible when the recorder takes focus.
            if (fullHd)
                start.ArgumentList.Add("-ini:Engine:[Audio]:UnfocusedVolumeMultiplier=1.0");
            foreach(var arg in new[]{movie ? "-windowed" : "-fullscreen",
                movie && !fullHd ? "-ResX=1280" : "-ResX=1920",movie && !fullHd ? "-ResY=720" : "-ResY=1080","-ForceRes","-unattended","-NoVSync",
                "-ini:Game:[/Script/StarshatterWars.SSWDiagnosticsSettings]:bRequirePlatformSignIn=False",
                "-ddc=InstalledNoZenLocalFallback","-OrionWalkDeck="+deck,"-OrionDeckProbe",
                cooled ? $"-ini:Engine:[SystemSettings]:r.ScreenPercentage={movieScale}" : review=="sortie" ? "-ini:Engine:[SystemSettings]:r.ScreenPercentage=70" : "-ini:Engine:[SystemSettings]:r.ScreenPercentage=100",
                review=="engineering" ? "-ExecCmds=t.MaxFPS 15,r.DynamicRes.OperationMode 0,r.ScreenPercentage 58,Orion.DeckProbe" :
                cooled ? $"-ExecCmds=t.MaxFPS 24,r.SetRes {movieSize},r.DynamicRes.OperationMode 0,r.ScreenPercentage {movieScale},r.Tonemapper.Sharpen 0.5,r.DynamicGlobalIlluminationMethod 0,r.ReflectionMethod 0,r.Shadow.Virtual.Enable 0,r.ShadowQuality 1,r.AntiAliasingMethod 2,r.TemporalAA.Upsampling 1,r.BloomQuality 2,r.VolumetricFog 0,r.MotionBlurQuality 0,Orion.DeckProbe" :
                movie ? "-ExecCmds=t.MaxFPS 30,r.SetRes 1280x720w,r.DynamicRes.OperationMode 0,r.ScreenPercentage 66.67,r.DynamicGlobalIlluminationMethod 0,r.ReflectionMethod 0,r.Shadow.Virtual.Enable 0,r.ShadowQuality 1,r.AntiAliasingMethod 2,r.TemporalAA.Upsampling 1,r.BloomQuality 2,r.VolumetricFog 0,r.MotionBlurQuality 0,Orion.DeckProbe" :
                review=="sortie" ? "-ExecCmds=t.MaxFPS 30,r.DynamicRes.OperationMode 0,r.ScreenPercentage 70,Orion.DeckProbe" :
                review=="rooms" ? "-ExecCmds=t.MaxFPS 36,r.DynamicRes.OperationMode 0,Orion.DeckProbe" : "-ExecCmds=t.MaxFPS 72,r.DynamicRes.OperationMode 0,Orion.DeckProbe"})
                start.ArgumentList.Add(arg);
        }
        else if (args[1]=="janek-sky")
        {
            foreach(var arg in new[]{"-windowed","-ResX=1280","-ResY=720","-unattended","-NoVSync",
                "-ddc=InstalledNoZenLocalFallback","-ExecCmds=t.MaxFPS 24,r.VolumetricCloud 1","-SSWJanekCloudQA"})
                start.ArgumentList.Add(arg);
        }
        else if (args[1]=="orion-salvo" && Environment.GetEnvironmentVariable("SSW_GRID_REVIEW") is "Marak" or "Jarnell")
        {
            var id=Environment.GetEnvironmentVariable("SSW_GRID_REVIEW")=="Marak" ? "64" : "65";
            foreach (var option in new[]{"-windowed","-ResX=1920","-ResY=1080","-ForceRes","-unattended",
                "-RenderOffscreen","-NoVSync","-d3d12","-sm6","-preferNvidia","-ddc=InstalledNoZenLocalFallback",
                "-NoSteam","-NoEOS","-NoAnalytics","-ini:Engine:[OnlineSubsystem]:DefaultPlatformService=NULL",
                "-ini:Game:[/Script/StarshatterWars.SSWDiagnosticsSettings]:bRequirePlatformSignIn=False",
                "-ExecCmds=t.MaxFPS 72,r.DynamicRes.OperationMode 0,r.ScreenPercentage 100,r.DynamicGlobalIlluminationMethod 0,r.ReflectionMethod 0",
                "-SSWPerfCapture","-SSWPerfMission="+id,"-SSWPerfScenario=Endgame"+id,
                "-SSWPerfOrbitalFlightOnly","-SSWPerfWarmup=4","-SSWPerfSeconds=32","-SSWGridReview","-SSWGridOutput="+folder})
                start.ArgumentList.Add(option);
        }
        else if (args[1]=="orion-salvo" && Environment.GetEnvironmentVariable("SSW_CVL_REVIEW") is "Orison" or "TirVaren")
        {
            // Isolated editor-only firing range. This follows the offline Janek probe.
            start.ArgumentList.Add(Environment.GetEnvironmentVariable("SSW_CVL_REVIEW")=="Orison" ? "-SSWOrison" : "-SSWTirVaren");
            foreach (var option in new[]{"-windowed","-ResX=1920","-ResY=1080","-ForceRes","-unattended",
                "-NoVSync","-d3d12","-sm6","-preferNvidia","-ddc=InstalledNoZenLocalFallback",
                "-ini:Game:[/Script/StarshatterWars.SSWDiagnosticsSettings]:bRequirePlatformSignIn=False",
                "-ExecCmds=t.MaxFPS 30,r.DynamicRes.OperationMode 0,r.ScreenPercentage 75,r.DynamicGlobalIlluminationMethod 0,r.ReflectionMethod 0,r.ShadowQuality 0,r.VolumetricFog 0,r.MotionBlurQuality 0,r.AntiAliasingMethod 2",
                "-SSWPerfCapture",Environment.GetEnvironmentVariable("SSW_CVL_REVIEW")=="Orison" ? "-SSWPerfMission=62" : "-SSWPerfMission=63",
                "-SSWPerfScenario=CVLSalvo",
                "-SSWPerfOrbitalFlightOnly","-SSWPerfWarmup=6","-SSWPerfSeconds=106","-SSWOrionSalvo","-SSWSalvoFilm"})
                start.ArgumentList.Add(option);
        }
        else if (args[1]=="orion-salvo")
        {
            // Authenticate before starting the GPU workload. Use the editor engine's EOS
            // DLL and the same desktop artifact and persistent handoff as normal play.
            using var timeout = new CancellationTokenSource(TimeSpan.FromMinutes(3));
            var frame = new DispatcherFrame();
            string game = Path.Combine(engine, "StarshatterWars.exe");
            var login = Dispatcher.CurrentDispatcher.InvokeAsync(() =>
                PlatformSignIn.EpicAsync(game, Path.Combine(Path.GetDirectoryName(project)!,
                    "Binaries","Win64","StarshatterWars.exe"), timeout.Token)).Task.Unwrap();
            _ = login.ContinueWith(_ => frame.Continue = false, TaskScheduler.Default);
            Dispatcher.PushFrame(frame);
            try
            {
                string artifact = login.GetAwaiter().GetResult();
                start.ArgumentList.Add("-ini:Engine:[OnlineSubsystem]:DefaultPlatformService=EOS");
                start.ArgumentList.Add("-SSWLauncherProvider=EOS");
                start.ArgumentList.Add("-EOSArtifactNameOverride=" + artifact);
                File.WriteAllText(Path.Combine(folder,"signin.txt"),"Epic authenticated");
            }
            catch (OperationCanceledException) { return 6; }
            catch (InvalidOperationException error)
            {
                File.WriteAllText(Path.Combine(folder,"signin.txt"), error.Message);
                return 5;
            }
            foreach(var arg in new[]{"-windowed","-ResX=1920","-ResY=1080","-unattended","-NoVSync",
                "-d3d12","-sm6","-graphicsadapter=0","-ddc=InstalledNoZenLocalFallback",
                // Keep the presentation at 1080p while limiting GPU work on the filming laptop.
                "-ExecCmds=t.MaxFPS 15,r.DynamicRes.OperationMode 0,r.ScreenPercentage 60," +
                "r.DynamicGlobalIlluminationMethod 0,r.ReflectionMethod 0,r.ShadowQuality 0," +
                "r.VolumetricFog 0,r.MotionBlurQuality 0,r.AntiAliasingMethod 2",
                "-SSWPerfCapture","-SSWPerfMission=11","-SSWPerfScenario=OrionSalvo",
                "-SSWPerfOrbitalFlightOnly","-SSWPerfWarmup=6","-SSWPerfSeconds=12","-SSWOrionSalvo","-SSWSalvoFilm"})
                start.ArgumentList.Add(arg);
        }
        else if (args[1]=="cockpit-gates")
        {
            foreach(var arg in new[]{"-windowed","-ResX=1280","-ResY=720","-unattended","-NoVSync",
                "-ini:Game:[/Script/StarshatterWars.SSWDiagnosticsSettings]:bRequirePlatformSignIn=False",
                "-ddc=InstalledNoZenLocalFallback","-ExecCmds=t.MaxFPS 30","-SSWPerfCapture","-SSWPerfMission=11",
                "-SSWPerfOrbitalFlightOnly","-SSWPerfWarmup=8","-SSWPerfSeconds=55","-SSWGateCockpitQA"})
                start.ArgumentList.Add(arg);
        }
        else if (restart)
        {
            foreach(var arg in new[]{"-NullRHI","-unattended","-NoSound","-SSWAgentRestart="+phase,
                "-ExecCmds=t.MaxFPS 30,Automation RunTests Starshatter.Persistence.LiveAgentRestart",
                "-TestExit=Automation Test Queue Empty","-ReportExportPath="+Path.Combine(folder,"report")})
                start.ArgumentList.Add(arg);
        }
        else if (args[1]=="gates")
        {
            foreach(var arg in new[]{"-NullRHI","-unattended","-NoSound","-ExecCmds=Automation RunTests Starshatter.Travel.LiveGate",
                "-TestExit=Automation Test Queue Empty","-ReportExportPath="+Path.Combine(folder,"report")})
                start.ArgumentList.Add(arg);
        }
        else if (args[1]=="pair")
        {
            bool capacity=Environment.GetEnvironmentVariable("SSW_QA_LOAD")=="1";
            if (capacity) start.ArgumentList.Add("-SSWOfflineLoad");
            string config=Path.Combine(folder,"services.json");
            File.WriteAllText(config, """{"schema":1,"revision":1,"economy":{"endpoint":"http://127.0.0.1:18989","autoStartLocal":false}}""");
            foreach (var option in new[]{"-NullRHI","-unattended","-NoEOS","-NoSteam","-NoAnalytics",
                "-ini:Engine:[/Script/EngineSettings.GameMapsSettings]:GameInstanceClass=/Script/StarshatterWars.SSWGameInstance",
                "-SSWOfflinePair",capacity ? "-ExecCmds=t.MaxFPS 15" : "-ExecCmds=t.MaxFPS 60","-SSWServicesConfig="+config,
                "-SSWEconomyStateDir="+Path.Combine(folder,"adapter"),
                "-ini:Engine:[OnlineSubsystem]:DefaultPlatformService=NULL",
                "-ini:Engine:[OnlineSubsystemEOS]:bEnabled=false"})
                start.ArgumentList.Add(option);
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
