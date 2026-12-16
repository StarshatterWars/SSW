using System.IO;
using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Text.Json;
using StarshatterWarsLauncher;

internal static class NetworkChecks
{
    internal static async Task Run(Action<bool,string> check)
    {
        string root=Directory.CreateTempSubdirectory("SSW-network-").FullName;
        try
        {
            string settings=Path.Combine(root,"settings.json"),link=Path.Combine(root,"client-world.json");
            using var server=new TcpListener(IPAddress.Loopback,0);
            server.Start();
            string url="http://127.0.0.1:"+((IPEndPoint)server.LocalEndpoint).Port;
            ServiceEndpoints.Save(url,false,0,settings);
            using var m=new EconomyServerManager(settings,root);
            using (var deadline = new CancellationTokenSource(TimeSpan.FromSeconds(2)))
                await m.StopForUpdateAsync(null,deadline.Token);
            check(!server.Pending(),"Game update leaves an externally managed loopback service alone");
            m.ResumeAutoStart();
            async Task<EconomyConnection> Reply(string body,int code=200,bool stall=false)
            {
                using var timeout=new CancellationTokenSource(TimeSpan.FromSeconds(8));
                var poll=m.RefreshAsync(null,timeout.Token);
                using var client=await server.AcceptTcpClientAsync(timeout.Token);
                using var stream=client.GetStream();
                using var reader=new StreamReader(stream);
                while(await reader.ReadLineAsync(timeout.Token) is {Length:>0}) {}
                if(!stall)
                {
                    string redirect=code==302?"Location: "+url+"/other\r\n":"";
                    await stream.WriteAsync(Encoding.ASCII.GetBytes($"HTTP/1.1 {code} Response\r\n{redirect}Connection: close\r\nContent-Length: {body.Length}\r\n\r\n{body}"));
                }
                return await poll;
            }
            string Status(string world="one",long rev=30,bool ready=true,int skew=0) =>
                JsonSerializer.Serialize(new EconomyStatus(1,"FractalEconomy",1,true,ready,true,world,123,DateTimeOffset.UtcNow.ToUnixTimeSeconds()+skew,rev));
            check((await Reply(Status(skew:-60))).Label=="INVALID HEARTBEAT","Stale heartbeat rejected");
            check((await Reply(Status(skew:60))).Label=="INVALID HEARTBEAT","Future heartbeat rejected");
            check((await Reply("bad")).Status==null,"Malformed reply rejected");
            check((await Reply("{}",503)).Label=="UNRESPONSIVE","503 does not spawn another authority");
            check((await Reply("{}",302)).Label=="UNRESPONSIVE" && !server.Pending(),"Redirect refused");
            check((await Reply("",stall:true)).Label=="UNRESPONSIVE","Unresponsive listener times out");
            check((await Reply(Status(ready:false))).Label=="CHECKPOINT BLOCKED","Persistence failure blocks launch");
            check((await Reply(Status())).Label=="ONLINE","Healthy heartbeat restores launch");
            check((await Reply(Status("two"))).Status==null,"Wrong world blocked");
            check((await Reply(Status(rev:29))).Status==null,"Rollback blocked");
            File.WriteAllText(link,"{}");
            check((await Reply(Status())).Status==null,"Broken world binding fails closed");
            File.WriteAllText(link,"{\"worldId\":\"one\"}");
            check((await Reply(Status(rev:31))).Status?.Revision==31,"Correct world and revision recover");
            server.Stop();
            check((await m.RefreshAsync(null,default)).Label=="DISCONNECTED","Disabled autostart respects offline state");
            ServiceEndpoints.Save("https://sg.invalid/ssw",true,1,settings);
            check((await m.RefreshAsync(null,default)).Label=="ENDPOINT CHANGED","No mid-session switch to SG");
            using var remote=new EconomyServerManager(settings,root);
            check((await remote.RefreshAsync(null,default)).Status==null && !WslEconomy.Busy(),"Unavailable remote never opens a local world");
        }
        finally { Directory.Delete(root,true); }
    }
}
