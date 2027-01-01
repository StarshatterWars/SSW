using System.IO;
using System.Text;
using System.Text.Json;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using StarshatterWarsLauncher;

internal static class Program
{
    // Explicit integration test only. Leaves the developer's Ubuntu server running.
    private static async Task VerifyWslAsync()
    {
        using var config = JsonDocument.Parse(File.ReadAllText("Launcher/launcher.localhost.json"));
        var settings = config.RootElement.GetProperty("universeServer")
            .Deserialize<UniverseServerSettings>(new JsonSerializerOptions(JsonSerializerDefaults.Web));
        if (settings is not { UseWslUbuntu:true, AutoStartLocal:false, PermanentStatusUrl:null })
            throw new Exception("Expected the WSL development profile");
        using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(90));
        UniverseStatus? first = null;
        for (int pass=0; pass<2; ++pass)
        {
            using var manager = new UniverseServerManager();
            manager.RequestLocalStart();
            while (true)
            {
                var result = await manager.RefreshAsync(settings,null,timeout.Token);
                Console.WriteLine(result.Label);
                if (result.Label == "CONNECTING - WSL") { await Task.Delay(2000,timeout.Token); continue; }
                if (result.Label != "ONLINE - WSL" || !result.Local ||
                    result.Status is not { CheckpointReady:true, MaximumClients:64, ProcessId:>0, Instance:{ Length:>0 } } state)
                    throw new Exception(result.Detail);
                if (first != null && (first.Instance != state.Instance || first.ProcessId != state.ProcessId))
                    throw new Exception("Launcher did not reuse the existing Ubuntu authority");
                Console.WriteLine($"PID {state.ProcessId}, {state.ConnectedClients}/{state.MaximumClients} clients, revision {state.Revision}");
                first = state;
                break;
            }
        }
    }

    [STAThread]
    private static void Main()
    {
        var args=Environment.GetCommandLineArgs().Skip(1).ToArray();
        if(args is ["--check-news"])
        {
            var options = new JsonSerializerOptions(JsonSerializerDefaults.Web);
            T ReadBundle<T>(string file) => JsonSerializer.Deserialize<T>(
                File.ReadAllText(Path.Combine(AppContext.BaseDirectory, file)), options)!;
            var phases = MainWindow.RoadmapOrder(ReadBundle<MainWindow.RoadmapDocument>("roadmap.json").Phases).ToArray();
            if (!phases.Take(14).Select(p=>p.Title.Split(' ')[2]).SequenceEqual(
                    Enumerable.Range(1,14).Reverse().Select(i=>i.ToString())) ||
                !phases.Single(p=>p.Status.StartsWith("CURRENT")).Title.StartsWith("Alpha Phase 9 -"))
                throw new Exception("Unexpected roadmap order or current phase");
            var bundled = ReadBundle<MainWindow.Feed>("feed.json");
            var stale = new MainWindow.FeedEntry("Development update","Alpha 5","2026-11-27","old");
            var latest = new MainWindow.FeedEntry("Latest install build","Test build","2027-01-02","<example>");
            var entries = MainWindow.MergeUpdates(new MainWindow.Feed([stale,latest]),bundled);
            var html = MainWindow.RenderFeed(entries,"Test");
            if (entries[0]!=latest || entries.Contains(stale) || !html.Contains("&lt;example&gt;") ||
                !html.Contains("font:13px") || !html.Contains("font-size:16px"))
                throw new Exception("Feed selection, escaping or update size failed");
            var local = MainWindow.MergeUpdates(null,bundled);
            if (local.Take(local.Length-1).Any(e=>e.Category!="Stage 9 - In development") ||
                !Enumerable.Range(1,8).All(i=>local.Last().Body!.Contains($"Stage {i} - Complete - ")))
                throw new Exception("Missing stage history");
            Console.WriteLine("PASS offline news, stale feed, new release, text size and reverse roadmap");
            return;
        }
        if(args is ["--verify-universe-report",var reportFileName])
        {
            using var document=JsonDocument.Parse(File.ReadAllText(reportFileName));
            var snapshotStatus=document.RootElement.GetProperty("snapshot").Deserialize<EconomyStatus>(JsonSerializerOptions.Web)!;
            var display=snapshotStatus.StorageSummary();
            if(!(snapshotStatus with {LastDailySweepUtc=1800000000,LastDailySweepRemoved=13}).StorageSummary().Contains("13 empty holds removed") ||
               snapshotStatus.Catalog is not {Systems:>0,Farcasters:>0} || !display.Contains("MiB") ||
               !display.Contains("outstanding") || new EconomyStatus().StorageSummary().Contains("MiB"))
                throw new Exception("Storage summary fields or legacy fallback failed");
            Console.WriteLine(display);
            return;
        }
        if(args is ["--verify-wsl-universe"]) { VerifyWslAsync().GetAwaiter().GetResult(); return; }
        if(args.FirstOrDefault()==WslEconomy.Guard) Environment.Exit(WslEconomy.Run(args));
        SynchronizationContext.SetSynchronizationContext(new System.Windows.Threading.DispatcherSynchronizationContext());
        int checks = 0;
        Check(PlatformSignIn.StoreCode(Array.Empty<string>()) == null, "Standalone launch preserves persistent auth");
        Check(PlatformSignIn.StoreCode(new[] { "-auth_password=sample=code", "-AUTH_TYPE=exchangecode" }) == "sample=code", "Epic code remains intact");
        foreach (var invalid in new[] { new[]{"-AUTH_TYPE=exchangecode"}, new[]{"-AUTH_PASSWORD=sample"},
            new[]{"-AUTH_TYPE=exchangecode","-AUTH_PASSWORD=a","-AUTH_PASSWORD=b"}, new[]{"-AUTH_TYPE=password","-AUTH_PASSWORD=a"} })
        {
            bool rejected = false;
            try { PlatformSignIn.StoreCode(invalid); }
            catch (InvalidOperationException) { rejected = true; }
            Check(rejected, "Reject ambiguous Epic credentials");
        }
        var child = new System.Diagnostics.ProcessStartInfo("test.exe");
        PlatformSignIn.AttachStoreToken(child,"synthetic-for-test");
        Check(child.Environment[PlatformSignIn.RefreshVariable]=="synthetic-for-test" && !child.UseShellExecute,
            "Epic token scoped to child environment");
        Check(child.ArgumentList.SequenceEqual(new[]{"-SSWEpicStore"}) && child.Arguments.Length==0,
            "Epic credentials never enter the child command line");
        if (args is ["--verify-epic-handoff"]) return;
        foreach (string mode in new[] { "StrikeWing", "GROPOS", "ModEditor" })
        {
            Check(LaunchDestination.Argument(mode, false) == "-SSWMode=" + mode, mode + " routes to its own screen");
            Check(LaunchDestination.Argument(mode, true) is null, "FractalVerse ignores " + mode);
        }
        Check(LaunchDestination.Argument("Game", false) is null && LaunchDestination.Argument("Other", false) is null,
            "Normal play and unknown selections use standard startup");
        foreach(string endpoint in new[]{"http://127.0.0.1:17881","http://localhost:17881","https://economy.example.com/ssw","https://[::1]:17881"})
        {if(!ServiceEndpoints.TryNormalize(endpoint,out _,out _))throw new Exception("Valid economy endpoint rejected: "+endpoint);checks++;}
        foreach(string endpoint in new[]{"http://economy.example.com:17881","https://name:password@example.com","https://example.com?key=secret","https://example.com/#fragment","file:///C:/SSW","http://127.0.0.1:99999"})
        {if(ServiceEndpoints.TryNormalize(endpoint,out _,out _))throw new Exception("Invalid economy endpoint accepted: "+endpoint);checks++;}
        string endpointTestRoot=Path.Combine(Path.GetTempPath(),"SSW endpoints "+Guid.NewGuid().ToString("N"));Directory.CreateDirectory(endpointTestRoot);
        try{
            string file=Path.Combine(endpointTestRoot,"service-endpoints.json");
            var saved=ServiceEndpoints.Save("https://economy.example.com/ssw/",false,0,file);
            if(ServiceEndpoints.Load(file)!=saved||saved.IsLocal||saved.Revision!=1)throw new Exception("Service endpoint settings did not round trip");checks++;
            bool rejected=false;try{ServiceEndpoints.Save("http://127.0.0.1:17881",true,0,file);}catch(InvalidOperationException){rejected=true;}
            if(!rejected||ServiceEndpoints.Load(file)!=saved)throw new Exception("Stale admin settings overwrote the selected economy server");checks++;
        }finally{Directory.Delete(endpointTestRoot,true);}

        if (!GameLaunchDiagnostics.Describe("EOS",777006,false).Contains("crashed before startup")) throw new Exception("Static-startup crash was reported as launch success");
        if (GameLaunchDiagnostics.Describe("NULL",0,false).Contains("Started in offline")) throw new Exception("Exited bootstrap without a game was reported as success");
        if (GameLaunchDiagnostics.Describe("NULL",0,true)!="Started in offline mode.") throw new Exception("Live child game was rejected after bootstrap exit");
        checks += 3;

        using (var signingKey = System.Security.Cryptography.RSA.Create(2048))
        {
            var handler = new ReleaseMetadataHandler();
            using var client = new System.Net.Http.HttpClient(handler);
            var patcher = new GamePatcher(client);
            foreach (string version in new[] { "20261121-230553Z", "20261122-121633Z" })
            {
                handler.Manifest = Encoding.UTF8.GetBytes(JsonSerializer.Serialize(new
                {
                    version,
                    files = new[] { "StarshatterWars.exe", "StarshatterWars/Binaries/Win64/StarshatterWars.exe" }
                        .Select(path => new { path, size = 1, sha256 = new string('A', 64) }).ToArray()
                }));
                handler.Signature = signingKey.SignData(handler.Manifest, System.Security.Cryptography.HashAlgorithmName.SHA256,
                    System.Security.Cryptography.RSASignaturePadding.Pkcs1);
                var result = patcher.ReadManifestAsync(new Uri("http://127.0.0.1/current/manifest.json"),
                    signingKey.ExportSubjectPublicKeyInfoPem(), CancellationToken.None).GetAwaiter().GetResult();
                if (result.Version != version) throw new Exception("Latest version did not refresh");
            }
            if (handler.Requests != 4 || !handler.AllUncached) throw new Exception("Release metadata may be cached");
            Console.WriteLine("PASS Latest build refreshes from signed uncached manifest and signature");
            checks++;
        }
        void CompleteUi(Task task,int timeout=10)
        {
            var watch=System.Diagnostics.Stopwatch.StartNew();
            while(!task.IsCompleted)
            {
                if(watch.Elapsed.TotalSeconds>timeout)throw new TimeoutException("Launcher UI task did not complete");
                var frame=new System.Windows.Threading.DispatcherFrame();
                System.Windows.Threading.Dispatcher.CurrentDispatcher.BeginInvoke(System.Windows.Threading.DispatcherPriority.Background,new Action(()=>frame.Continue=false));
                System.Windows.Threading.Dispatcher.PushFrame(frame);
                Thread.Sleep(1);
            }
            task.GetAwaiter().GetResult();
        }
        void Check(bool valid, string name) { if (!valid) throw new Exception(name); Console.WriteLine("PASS " + name); checks++; }
        CompleteUi(NetworkChecks.Run(Check),60);
        var closedLink = new EconomyConnection("DISCONNECTED", "", "http://127.0.0.1:18981");
        Check(EconomyMonitor.LinkMessage(closedLink).Contains("SSW Economy Admin"), "Closed game link explains automatic Play and optional console");
        Check(!EconomyMonitor.LinkMessage(closedLink with { Label = "WORLD BLOCKED" }).Contains("Admin"), "World identity errors stay distinct from a closed link");
        if (Environment.GetEnvironmentVariable("SSW_TEST_NL_MONITOR") == "1")
        {
            using var probe = new EconomyMonitor(Path.Combine(Path.GetDirectoryName(ServiceEndpoints.SettingsPath)!, "NL"), EconomyServerManager.StateDirectory);
            async Task CheckRemote()
            {
                var result = await probe.InspectAsync(default);
                Check(result.Status is { CheckpointReady:true, NpcAuthorityActive:true }, $"Direct HTTPS {result.Label} {result.Detail} {result.PingMs:0} ms");
            }
            CompleteUi(CheckRemote(),15);
            if (Environment.GetEnvironmentVariable("SSW_TEST_NL_LINK") == "1")
            {
                async Task CheckPlay()
                {
                    var directory = Path.Combine(Path.GetDirectoryName(ServiceEndpoints.SettingsPath)!, "NL");
                    using var manager = new EconomyServerManager();
                    for (int i = 0; i < 2; ++i)
                    {
                        var connection = await EconomyMonitor.ConnectForPlayAsync(manager, null, directory, default);
                        Check(connection.Status is { CheckpointReady: true, NpcAuthorityActive: true },
                            $"Play link {i + 1} verified: {connection.Label} {connection.Detail}");
                    }
                }
                CompleteUi(CheckPlay(),50);
            }
        }
        if(Environment.GetEnvironmentVariable("SSW_TEST_WSL_DIR") is {Length:>0} package)
        {
            string root=Directory.CreateTempSubdirectory("SSW WSL ").FullName;
            string state=Path.Combine(root,"World Ã©Î”"),linux=WslEconomy.Root(state);
            foreach(var file in Directory.EnumerateFiles(package,"*",SearchOption.AllDirectories))
            {
                var dest=Path.Combine(linux,Path.GetRelativePath(package,file));
                Directory.CreateDirectory(Path.GetDirectoryName(dest)!);
                File.Copy(file,dest);
            }
            File.WriteAllText(linux+".sha256",Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(File.ReadAllBytes(Path.Combine(linux,"SHA256SUMS")))));
            string settings=Path.Combine(root,"services.json");
            var probe=new System.Net.Sockets.TcpListener(System.Net.IPAddress.Loopback,0);
            probe.Start();int port=((System.Net.IPEndPoint)probe.LocalEndpoint).Port;probe.Stop();
            ServiceEndpoints.Save($"http://127.0.0.1:{port}",true,0,settings);
            using var manager=new EconomyServerManager(settings,state);
            using var observer=new EconomyServerManager(settings,state);
            string? snapshot=Environment.GetEnvironmentVariable("SSW_TEST_COPY_WORLD");
            if(snapshot!=null)
            {
                Directory.CreateDirectory(state);
                foreach(string name in new[]{"client-world.json","economy.json","economy.json.live"})
                    File.Copy(Path.Combine(snapshot,name),Path.Combine(state,name));
            }
            Check(!WslEconomy.Busy() && WslEconomy.Verified(state),"WSL fixture ready");
            async Task Exercise()
            {
                async Task<EconomyStatus> Ready(EconomyServerManager m)
                {
                    EconomyConnection? c=null;
                    var startup=System.Diagnostics.Stopwatch.StartNew();
                    while(startup.Elapsed.TotalSeconds<240)
                    {
                        c=await m.RefreshAsync(null,CancellationToken.None);
                        if(c.Status is {CheckpointReady:true} status)
                        {
                            Console.WriteLine($"WSL ready in {startup.Elapsed.TotalSeconds:F1}s, revision {status.Revision}, {status.Inventories} inventories");
                            return status;
                        }
                        if(c.Label is "WORLD BLOCKED" or "START FAILED" or "PACKAGE ERROR")throw new Exception(c.Detail);
                        await Task.Delay(200);
                    }
                    throw new Exception("WSL startup failed: "+c?.Label+" "+c?.Detail);
                }
                try
                {
                    var first=await Ready(manager);
                    if(snapshot!=null)Check(first.NpcAuthorityActive && first.Inventories>0,"Imported private copy is active with inventories");
                    var same=await Ready(observer);
                    Check(first.ProcessId==same.ProcessId && first.WorldId==same.WorldId && WslEconomy.Busy(),"Two managers share one WSL authority");
                    using var duplicate=System.Diagnostics.Process.Start(WslEconomy.StartInfo(state,port))!;
                    await duplicate.WaitForExitAsync();
                    Check(duplicate.ExitCode==3,"Duplicate guard refused before Linux startup");
                    await observer.StopForUpdateAsync(null,CancellationToken.None);
                    Check(!WslEconomy.Busy(),"WSL checkpoint and singleton release");
                    var next=await Ready(manager);
                    Check(first.WorldId==next.WorldId && next.Revision>=first.Revision && next.EconomySeconds>=first.EconomySeconds,"WSL restart retained the original world");
                    if(snapshot!=null)
                    {
                        var samples=await Task.WhenAll(Enumerable.Range(0,16).Select(i=>(i%2==0?observer:manager).RefreshAsync(null,CancellationToken.None)));
                        Check(samples.Where((_,i)=>i%2==1).All(x=>x.Status?.ProcessId==next.ProcessId),"Concurrent refreshes keep the same Linux PID");
                        Check(samples.Where((_,i)=>i%2==0).All(x=>x.Label=="UPDATING"),"Suspended launcher stays stopped");
                    }
                }
                finally { await manager.StopForUpdateAsync(null,CancellationToken.None); }
            }
            CompleteUi(Exercise(),900);
            File.AppendAllText(Path.Combine(linux,"FractalEconomy"),"changed");
            Check(!WslEconomy.Verified(state),"Changed Linux package blocked");
            Directory.Delete(root,true);
        }
        if(Environment.GetEnvironmentVariable("SSW_TEST_NATIVE_EXE") is {Length:>0} nativeSource){
            string liveFixture=Path.Combine(Path.GetTempPath(),"SSW launcher native "+Guid.NewGuid().ToString("N"));Directory.CreateDirectory(liveFixture);
            EconomyServerManager? manager=null;
            try{
                string client=Path.Combine(liveFixture,"StarshatterWars.exe");File.WriteAllText(client,"test placeholder, never executed");
                string nativeDir=Path.Combine(liveFixture,"EconomyServer");Directory.CreateDirectory(nativeDir);
                string nativeExe=Path.Combine(nativeDir,"FractalEconomy.exe");File.Copy(nativeSource,nativeExe);
                foreach(string relative in new[]{"Campaigns/OOB/Alliance.json","Campaigns/OOB/Hegemony.json","Production/carrier_fighter_sales.json","Cargo/cargo.json","Cargo/recipes.json","Cargo/background_mining.json","Cargo/economy.json","Cargo/transaction_fees.json","Production/facilities.json","Galaxy/galaxy.json","Ships/ships.json","Ships/commerce.json"}){
                    string target=Path.Combine(nativeDir,"GameData",relative);Directory.CreateDirectory(Path.GetDirectoryName(target)!);File.Copy(Path.Combine(Environment.CurrentDirectory,"Content","GameData",relative),target);
                }
                var files=Directory.GetFiles(nativeDir,"*",SearchOption.AllDirectories).Select(file=>new{path=Path.GetRelativePath(nativeDir,file).Replace('\\','/'),sha256=Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(File.ReadAllBytes(file))),length=new FileInfo(file).Length}).ToArray();
                File.WriteAllText(Path.Combine(nativeDir,"server-manifest.json"),JsonSerializer.Serialize(new{server="FractalEconomy",protocol=1,handoffProtocol=1,standbyAutostartReady=true,liveClientCutoverReady=true,files}));
                var probe=new System.Net.Sockets.TcpListener(System.Net.IPAddress.Loopback,0);probe.Start();int port=((System.Net.IPEndPoint)probe.LocalEndpoint).Port;probe.Stop();
                string settings=Path.Combine(liveFixture,"services.json");ServiceEndpoints.Save($"http://127.0.0.1:{port}",true,0,settings);
                var nativeManager=new EconomyServerManager(settings,Path.Combine(liveFixture,"World Ã©Î”"));manager=nativeManager;
                EconomyConnection? connected=null;
                async Task AwaitStandby(){for(int attempt=0;attempt<80;attempt++){connected=await nativeManager.RefreshAsync(client,CancellationToken.None);if(connected.Status is not null)return;await Task.Delay(100);}throw new TimeoutException("Native launcher autostart did not become ready");}
                CompleteUi(AwaitStandby());Check(connected?.Status is {CheckpointReady:true,NpcAuthorityActive:false,EconomySeconds:0},"Real launcher manager starts an idle native service without advancing another world");
                int firstPid=connected!.Status!.ProcessId;string world=connected.Status.WorldId!;
                CompleteUi(nativeManager.StopForUpdateAsync(client,CancellationToken.None));nativeManager.ResumeAutoStart();
                CompleteUi(AwaitStandby());Check(connected!.Status!.ProcessId!=firstPid&&connected.Status.WorldId==world,"Launcher update shutdown and restart retain the same persistent economy identity");
                CompleteUi(nativeManager.StopForUpdateAsync(client,CancellationToken.None));
            }finally{
                if(manager is not null){try{CompleteUi(manager.StopForUpdateAsync(Path.Combine(liveFixture,"StarshatterWars.exe"),CancellationToken.None));}finally{manager.Dispose();}}
                // This is exclusively the GUID-named fixture; real installation and save paths are never used.
                Directory.Delete(liveFixture,true);
            }
        }

        var serverNow=DateTimeOffset.UtcNow;
        var serverState=new UniverseStatus(Online:true,ServerUtc:serverNow.ToUnixTimeSeconds(),MaximumClients:8,ConnectedClients:1,Players:[new UniversePeer("TEST PILOT",10)]);
        var economyState=new EconomyStatus(Protocol:1,Server:"FractalEconomy",HandoffProtocol:1,Online:true,CheckpointReady:true,ProcessId:123,ServerUtc:serverNow.ToUnixTimeSeconds());
        Check(EconomyServerManager.IsFresh(economyState,serverNow),"Fresh native economy heartbeat is accepted");
        Check(!EconomyServerManager.IsFresh(economyState,serverNow.AddSeconds(11)),"Stale economy heartbeat never claims connected");
        Check(!EconomyServerManager.IsFresh(economyState with {Server="OtherService"},serverNow),"Other localhost services cannot impersonate economy status");
        Check(!EconomyServerManager.IsFresh(economyState with {EconomySeconds=double.NaN},serverNow),"Invalid economy clock is rejected");
        var nativeStart=EconomyServerManager.StartInfo("C:/SSW Test/EconomyServer/FractalEconomy.exe","C:/World Test/Checkpoint",17881);
        Check(nativeStart.CreateNoWindow&&!nativeStart.UseShellExecute&&nativeStart.WindowStyle==System.Diagnostics.ProcessWindowStyle.Hidden,"Economy autostart is hidden and uses no shell");
        Check(nativeStart.ArgumentList.Contains("--await-bootstrap")&&nativeStart.ArgumentList.Contains("C:/World Test/Checkpoint"),"Autostart preserves the checkpoint path and waits for handoff");
        string nativePackage=Path.Combine(Path.GetTempPath(),"SSW native manifest "+Guid.NewGuid().ToString("N"));Directory.CreateDirectory(nativePackage);
        try{
            string nativeExe=Path.Combine(nativePackage,"FractalEconomy.exe");File.WriteAllText(nativeExe,"test data, never executed");
            string hash=Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(File.ReadAllBytes(nativeExe)));
            string manifest=Path.Combine(nativePackage,"server-manifest.json");
            File.WriteAllText(manifest,JsonSerializer.Serialize(new {server="FractalEconomy",protocol=1,handoffProtocol=1,standbyAutostartReady=true,liveClientCutoverReady=true,files=new[]{new{path="FractalEconomy.exe",sha256=hash,length=new FileInfo(nativeExe).Length}}}));
            Check(EconomyServerManager.ReadyPackage(nativeExe),"Verified live handoff package can start in standby");
            File.AppendAllText(nativeExe,"tampered");Check(!EconomyServerManager.ReadyPackage(nativeExe),"Changed economy executable is rejected before startup");
            File.WriteAllText(manifest,"invalid");Check(!EconomyServerManager.ReadyPackage(nativeExe),"Malformed package metadata fails closed without breaking the launcher monitor");
        }finally{Directory.Delete(nativePackage,true);}

        using (var idle = new UniverseServerManager())
        {
            var manual = new UniverseServerSettings(UseWslUbuntu:true);
            Check(!manual.AutoStartLocal,"FractalVerse requires an explicit start by default");
            foreach (var file in new[]{"launcher.localhost.json","launcher.json"})
            {
                using var profile=JsonDocument.Parse(File.ReadAllText(Path.Combine("Launcher",file)));
                Check(!profile.RootElement.GetProperty("universeServer").GetProperty("autoStartLocal").GetBoolean(),"Manual server startup in "+file);
            }
            for(int i=0;i<2;i++)
                Check(idle.RefreshAsync(manual,null,CancellationToken.None).GetAwaiter().GetResult().Label=="MANUAL","Idle poll leaves Ubuntu stopped");
        }
        Check(UniverseServerManager.IsFresh(serverState,serverNow),"Fresh server heartbeat is online");
        Check(!UniverseServerManager.IsFresh(serverState,serverNow.AddSeconds(11)),"Stale heartbeat is disconnected");
        Check(!UniverseServerManager.IsFresh(serverState with {Protocol=2},serverNow),"Wrong server protocol rejected");
        Check(!UniverseServerManager.IsFresh(serverState with {ConnectedClients=9},serverNow),"Older servers keep their eight slot cap");
        Check(!UniverseServerManager.IsFresh(serverState with {UptimeSeconds=double.PositiveInfinity},serverNow),"Invalid telemetry cannot claim online");
        var full=serverState with {MaximumClients=64,ConnectedClients=64,Players=Enumerable.Repeat(new UniversePeer("Pilot",5),64).ToArray()};
        Check(UniverseServerManager.IsFresh(full,serverNow),"Linux heartbeat accepts all 64 clients");
        Check(!UniverseServerManager.IsFresh(full with {MaximumClients=65},serverNow),"Reject unsupported server capacity");
        Check(!UniverseServerManager.IsFresh(full with {ConnectedClients=65},serverNow),"Reject client count above capacity");
        Check(!UniverseServerManager.IsFresh(full with {ConnectedClients=0},serverNow),"Reject roster with incorrect count");
        Check(!UniverseServerManager.IsFresh(serverState with {Players=null},serverNow),"Connected count needs a matching roster");
        Check(UniverseServerManager.FindExecutable(null) is null,"No arena server is substituted for missing FractalVerse");
        Check(UniverseServerManager.UnrealArgument("-FractalVerseSaveDir=C:/Test Install/World")=="-FractalVerseSaveDir=\"C:/Test Install/World\"","Unreal save paths retain spaces");
        Check(UniverseServerManager.UnrealArgument("-port=17880")=="-port=17880","Numeric Unreal options remain numeric");
        bool rejectedArgument=false;try{UniverseServerManager.UnrealArgument("-port=1\n-server");}catch(ArgumentException){rejectedArgument=true;}
        Check(rejectedArgument,"Injected Unreal options rejected");
        using(var release=JsonDocument.Parse(File.ReadAllText(Path.Combine(AppContext.BaseDirectory,"release-info.json"))))
        {
            Check(ReleasePresentation.Stage=="Alpha Phase 8","Launcher shows Alpha Phase 8");
            Check(ReleasePresentation.Warning==release.RootElement.GetProperty("warning").GetString(),"Launcher warning matches canonical game warning");
            Check(ReleasePresentation.Version("20261120-testZ")=="Alpha Phase 8 | Build 20261120-testZ","Launcher game version uses the same format as the main menu");
        }
        Check(StoreNavigation.Website(null) is null,"Store is inactive until configured");
        Check(StoreNavigation.Website("https://store.example.com/ssw")?.Host=="store.example.com","Configured HTTPS store is accepted");
        Check(StoreNavigation.Website("http://store.example.com") is null,"Plain HTTP checkout is rejected");
        Check(StoreNavigation.Website("https://user:password@store.example.com") is null,"Embedded credentials cannot be passed to a store URL");
        Check(StoreNavigation.Website("file:///C:/SSW") is null,"Local executable and file URLs are not store links");
        string folder = Path.Combine(Path.GetTempPath(), "SSW-RecoveryTests-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(folder);
        string binary = Path.Combine(folder, "fixture.exe");
        File.WriteAllBytes(binary, new byte[200]);
        Check(!PilotRecovery.SupportsRecovery(binary), "Older binaries rejected without running them");
        byte[] marker = Encoding.Unicode.GetBytes("SSWPilotRecovery");
        byte[] data = new byte[1024 * 1024 + 100]; marker.CopyTo(data, 1024 * 1024 + marker.Length - 5);
        File.WriteAllBytes(binary, data);
        Check(PilotRecovery.SupportsRecovery(binary), "Capability marker spanning read blocks detected");
        var report = JsonSerializer.Deserialize<PilotRecovery.Result>("""
        {"success":true,"checkpoints":[{"slot":"State_example_manifest_previous","profile":"PlayerSave_Profile_0123456789abcdef0123456789abcdef","pilot":"Test Pilot","savedUtc":"2026-11-19T18:38:00.000Z","campaign":1,"points":100}],"backup":null,"error":null}
        """, new JsonSerializerOptions(JsonSerializerDefaults.Web))!;
        var cp = report.Checkpoints![0];
        Check(report.Success && cp.Points == 100 && cp.Campaign == 1, "Native report fields deserialize");
        Check(cp.Label.Contains("Test Pilot") && cp.Label.Contains("100 points"), "Checkpoint labels identify pilot and progress");
        Check(cp.SavedUtc.UtcDateTime.ToString("yyyy-MM-ddTHH:mm:ss.fffZ") == "2026-11-19T18:38:00.000Z", "Selected UTC date round trips exactly");
        var window = new PilotRecoveryWindow(report.Checkpoints);
        Check(window.Selected is null, "No checkpoint selected by default");
        var content = (FrameworkElement)window.Content;
        content.Measure(new Size(740, 320)); content.Arrange(new Rect(0, 0, 740, 320)); content.UpdateLayout();
        var image = new RenderTargetBitmap(740, 320, 96, 96, PixelFormats.Pbgra32); image.Render(content);
        var encoder = new PngBitmapEncoder(); encoder.Frames.Add(BitmapFrame.Create(image));
        string screenshot = Path.GetFullPath("Saved/Review/PilotRecoveryDialog.png");
        Directory.CreateDirectory(Path.GetDirectoryName(screenshot)!);
        using (var file = File.Create(screenshot)) encoder.Save(file);
        var launcher=new MainWindow();
        var destinations=(System.Windows.Controls.ListBox)launcher.FindName("Destination");
        Check((string)destinations.SelectedValue=="Game","Launch mode defaults to Play Game");
        foreach(string target in new[]{"StrikeWing","GROPOS","ModEditor","Game"})
        {
            destinations.SelectedValue=target;
            var tile=(System.Windows.Controls.ListBoxItem)destinations.SelectedItem;
            Check(tile.Content is System.Windows.Shapes.Path icon && icon.Data.Bounds.Width>0 &&
                  !string.IsNullOrWhiteSpace(System.Windows.Automation.AutomationProperties.GetName(tile)) &&
                  tile.ToolTip is string, "Named mode icon: "+target);
            Check((string)destinations.SelectedValue==target, "Launcher mode selectable: "+target);
        }
        var store=(System.Windows.Controls.Button)launcher.FindName("StoreTabButton");
        store.RaiseEvent(new RoutedEventArgs(System.Windows.Controls.Button.ClickEvent));
        CompleteUi(launcher.StoreRefresh);
        Check(((FrameworkElement)launcher.FindName("StorePanel")).Visibility==Visibility.Visible,"Store tab opens its dedicated panel");
        Check(((FrameworkElement)launcher.FindName("NewsPanel")).Visibility==Visibility.Collapsed,"News remains separate from the store");
        Check(!((System.Windows.Controls.Button)launcher.FindName("StoreVisitButton")).IsEnabled,"Purchases remain inactive until a provider is configured");
        Check(launcher.Icon is not null,"Launcher window uses the SSW icon");
        var page=(FrameworkElement)launcher.Content;page.Measure(new Size(1100,740));page.Arrange(new Rect(0,0,1100,740));page.UpdateLayout();
        var preview=new RenderTargetBitmap(1100,740,96,96,PixelFormats.Pbgra32);preview.Render(page);
        var png=new PngBitmapEncoder();png.Frames.Add(BitmapFrame.Create(preview));
        using(var output=File.Create(Path.GetFullPath("Saved/Review/LauncherStore.png")))png.Save(output);
        ((System.Windows.Controls.Button)launcher.FindName("NewsTabButton")).RaiseEvent(new RoutedEventArgs(System.Windows.Controls.Button.ClickEvent));
        Check(((FrameworkElement)launcher.FindName("NewsPanel")).Visibility==Visibility.Visible,"News tab can be restored");
        ((System.Windows.Controls.Button)launcher.FindName("RoadmapTabButton")).RaiseEvent(new RoutedEventArgs(System.Windows.Controls.Button.ClickEvent));
        Check(((FrameworkElement)launcher.FindName("RoadmapPanel")).Visibility==Visibility.Visible,"Roadmap opens its dedicated panel");
        Check(((FrameworkElement)launcher.FindName("StorePanel")).Visibility==Visibility.Collapsed && ((FrameworkElement)launcher.FindName("NewsPanel")).Visibility==Visibility.Collapsed,"Roadmap does not overlap news or store");
        var cards=(System.Windows.Controls.StackPanel)launcher.FindName("RoadmapItems");
        var roadmapJson=File.ReadAllText(Path.Combine(AppContext.BaseDirectory,"roadmap.json"));
        using var roadmapDocument=System.Text.Json.JsonDocument.Parse(roadmapJson);
        var roadmapPhases=roadmapDocument.RootElement.GetProperty("phases");
        Check(roadmapPhases.GetArrayLength()>0 && cards.Children.Count==roadmapPhases.GetArrayLength(),
            "Bundled roadmap loads offline with all planned phases");
        var currentPhase=roadmapPhases.EnumerateArray().Single(p=>p.GetProperty("status").GetString()=="CURRENT - IN DEVELOPMENT");
        Check(currentPhase.GetProperty("title").GetString()==ReleasePresentation.Stage+" - Persistent fleets","Current roadmap milestone matches the game and launcher");
        Check(roadmapJson.Contains("Alpha Phase 13 - Player-owned stations and organizations"),"Ownership and organizations appear in roadmap");
        Check(roadmapJson.Contains("Alpha Phase 8 - Ground operations") && roadmapJson.Contains("Alpha Phase 11 - Manticore full fit-out"),"Ground bases and Manticore follow Orion");
        Check(roadmapJson.Contains("Walkable station spaces") && roadmapJson.Contains("Walkable hangars"),"Walkable spaces remain in the roadmap");
        page.Measure(new Size(1000,720));page.Arrange(new Rect(0,0,1000,720));page.UpdateLayout();
        var roadmapImage=new RenderTargetBitmap(1000,720,96,96,PixelFormats.Pbgra32);roadmapImage.Render(page);
        var roadmapPng=new PngBitmapEncoder();roadmapPng.Frames.Add(BitmapFrame.Create(roadmapImage));
        using(var output=File.Create(Path.GetFullPath("Saved/Review/LauncherRoadmap.png")))roadmapPng.Save(output);
        ((System.Windows.Controls.Button)launcher.FindName("NewsTabButton")).RaiseEvent(new RoutedEventArgs(System.Windows.Controls.Button.ClickEvent));
        Check(((FrameworkElement)launcher.FindName("RoadmapPanel")).Visibility==Visibility.Collapsed,"News closes roadmap cleanly");
        ((System.Windows.Controls.Button)launcher.FindName("ServerTabButton")).RaiseEvent(new RoutedEventArgs(System.Windows.Controls.Button.ClickEvent));
        Check(((FrameworkElement)launcher.FindName("ServerPanel")).Visibility==Visibility.Visible,"Universe server has its own status view");
        Check(((FrameworkElement)launcher.FindName("RoadmapPanel")).Visibility==Visibility.Collapsed && ((FrameworkElement)launcher.FindName("NewsPanel")).Visibility==Visibility.Collapsed,"Server view does not overlap other pages");
        Check(((System.Windows.Controls.TextBlock)launcher.FindName("UniverseIndicator")).Text.Contains("DISCONNECTED"),"Launcher never claims online without a heartbeat");
        page.Measure(new Size(1000,720));page.Arrange(new Rect(0,0,1000,720));page.UpdateLayout();
        var toolbarNames=new[]{"NewsTabButton","StoreTabButton","ServerTabButton","RoadmapTabButton","RepairButton","InstallButton","LocateGameButton","UpdateButton","MusicButton"};
        var toolbar=toolbarNames.Select(name=>(FrameworkElement)launcher.FindName(name)).ToArray();
        var toolbarY=toolbar[0].TransformToAncestor(page).Transform(new Point()).Y;
        Check(toolbar.All(button=>Math.Abs(button.TransformToAncestor(page).Transform(new Point()).Y-toolbarY)<1),"All launcher navigation and utility buttons share one row");
        Check(toolbar.Skip(4).All(button=>!string.IsNullOrEmpty(button.ToolTip?.ToString())),"Utility icons retain explanatory tooltips");
        var serverImage=new RenderTargetBitmap(1000,720,96,96,PixelFormats.Pbgra32);serverImage.Render(page);
        var serverPng=new PngBitmapEncoder();serverPng.Frames.Add(BitmapFrame.Create(serverImage));
        using(var output=File.Create(Path.GetFullPath("Saved/Review/LauncherServer.png")))serverPng.Save(output);
        launcher.Close();
        Console.WriteLine($"{checks} launcher checks passed. Preview: {screenshot}");
    }
}

internal sealed class ReleaseMetadataHandler : System.Net.Http.HttpMessageHandler
{
    internal byte[] Manifest = [];
    internal byte[] Signature = [];
    internal int Requests;
    internal bool AllUncached = true;
    protected override Task<System.Net.Http.HttpResponseMessage> SendAsync(System.Net.Http.HttpRequestMessage request, CancellationToken token)
    {
        Requests++;
        AllUncached &= request.Headers.CacheControl is { NoCache: true, NoStore: true };
        return Task.FromResult(new System.Net.Http.HttpResponseMessage(System.Net.HttpStatusCode.OK)
        {
            Content = new System.Net.Http.ByteArrayContent(request.RequestUri!.AbsolutePath.EndsWith(".sig") ? Signature : Manifest)
        });
    }
}
