using System.Buffers.Binary;
using System.Diagnostics;
using System.IO;
using System.Net;
using System.Net.Sockets;

namespace StarshatterWarsLauncher;

// A single game socket, private at both ends. Do not expose the development
// server to the LAN or rely on WSL forwarding UDP across separate loopbacks.
internal sealed class WslFlightLink : IDisposable
{
    private const string Bridge = """
import os,socket,sys,selectors,struct,json
port=int(sys.argv[1])
reservation=None
if len(sys.argv)>2 and sys.argv[2]:
    reservation=socket.socket(socket.AF_UNIX)
    reservation.settimeout(245)
    reservation.connect(os.path.expanduser("~/.local/state/ssw/fractalverse/pool/match.sock"))
    request=dict(region=sys.argv[2],worldId=sys.argv[3])
    reservation.sendall(json.dumps(request).encode()+b"\n")
    route=json.loads(reservation.makefile("rb").readline(1024))
    port=route["port"]
    if route["worldId"]!=request["worldId"] or not 1024<=port<=65535:sys.exit(2)

s=socket.socket(socket.AF_INET,socket.SOCK_DGRAM)
s.connect(('127.0.0.1',port))
sel=selectors.DefaultSelector()
sel.register(0,1)
sel.register(s,1)
if reservation:sel.register(reservation,1)
def read(n):
    data=b''
    while len(data)<n:
        part=os.read(0,n-len(data))
        if not part: sys.exit(0)
        data+=part
    return data
out=sys.stdout.buffer
out.write(b'FV')
if reservation:
    with open(os.path.expanduser("~/.local/state/ssw/fractalverse/pool/catalog/verified.json"),"rb") as f:
        catalog=f.read(8388609)
    if len(catalog)>8388608:sys.exit(3)
    out.write(struct.pack("!I",len(catalog))+catalog)
out.flush()
while True:
    for key,_ in sel.select():
        if key.fileobj is reservation:sys.exit(0)
        if key.fd==0:
            s.send(read(int.from_bytes(read(2),'big')))
        else:
            packet=s.recv(65535)
            out.write(struct.pack('!H',len(packet))+packet)
            out.flush()
""";
    private readonly UdpClient local = new(new IPEndPoint(IPAddress.Loopback,0));
    private readonly Process pipe;
    private volatile IPEndPoint? peer;
    private int disposed;
    public string? CatalogPath { get; private set; }
    private async Task ReceiveCatalogAsync(string world,CancellationToken token)
    {
        var input=pipe.StandardOutput.BaseStream;
        byte[] length=new byte[4];
        await input.ReadExactlyAsync(length,token);
        int size=BinaryPrimitives.ReadInt32BigEndian(length);
        if(size is <=0 or >8388608) throw new IOException("Invalid session catalog size.");
        byte[] data=new byte[size];
        await input.ReadExactlyAsync(data,token);
        CatalogPath=await InstallCatalogAsync(data,world,token);
    }

    // Only reference data can fall back. Never substitute local transactions or pilot state.
    internal static async Task<string?> TryCatalogAsync(EconomyConnection economy,CancellationToken token,Action<string,int,int>? progress=null)
    {
        if(economy.Status?.WorldId is not string world || string.IsNullOrEmpty(world) ||
           !Uri.TryCreate(economy.Endpoint,UriKind.Absolute,out var endpoint) ||
           endpoint.Scheme!="http" || endpoint.Host!="127.0.0.1" || endpoint.UserInfo.Length!=0)
            return null;
        try
        {
            using var http=new System.Net.Http.HttpClient(new System.Net.Http.HttpClientHandler
                {AllowAutoRedirect=false,UseProxy=false}) {Timeout=TimeSpan.FromSeconds(8),MaxResponseContentBufferSize=8388608};
            string key=(await File.ReadAllTextAsync(Path.Combine(EconomyServerManager.StateDirectory,"authority.key"),token)).Trim();
            async Task<byte[]> Read(string suffix)
            {
                using var request=new System.Net.Http.HttpRequestMessage(System.Net.Http.HttpMethod.Get,
                    new Uri(endpoint,"/v1/universe/catalog/"+suffix));
                request.Headers.Authorization=new("Bearer",key);
                using var reply=await http.SendAsync(request,token);
                reply.EnsureSuccessStatusCode();
                return await reply.Content.ReadAsByteArrayAsync(token);
            }
            var cache=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                "Fractal Dev Games","SSW","UniverseTables");
            var payload=await UniverseTables.ReadAsync(world,cache,Read,token);
            return await MaterializeAsync(payload,world,token,progress);
        }
        catch(OperationCanceledException) when(token.IsCancellationRequested) { throw; }
        catch(Exception ex) when(ex is IOException or UnauthorizedAccessException or System.Net.Http.HttpRequestException
            or OperationCanceledException or System.Text.Json.JsonException or InvalidOperationException or KeyNotFoundException
            or FormatException or OverflowException)
        {
            Trace.WriteLine("Installed reference fallback: "+ex.GetType().Name);
            return null;
        }
    }

    internal static async Task<string> InstallCatalogAsync(byte[] data,string world,CancellationToken token)
    {
        using var envelope=System.Text.Json.JsonDocument.Parse(data);
        var header=envelope.RootElement;
        if(header.GetProperty("schema").GetInt32()!=1 || header.GetProperty("worldId").GetString()!=world ||
           string.IsNullOrEmpty(world)) throw new IOException("Wrong catalog version or world.");
        var payload=System.Text.Encoding.UTF8.GetBytes(header.GetProperty("payload").GetString() ?? "");
        if(header.GetProperty("checksum").GetString()!=UniverseTables.Checksum(payload))
            throw new IOException("Universe catalog checksum mismatch.");
        return await MaterializeAsync(payload,world,token,null);
    }

    private static async Task<string> MaterializeAsync(byte[] payload,string world,CancellationToken token,Action<string,int,int>? progress)
    {
        using var packet=System.Text.Json.JsonDocument.Parse(payload);
        var root=packet.RootElement;
        var agents=root.GetProperty("agents");
        var navies=root.GetProperty("oob");
        if(root.GetProperty("worldId").GetString()!=world || agents.GetArrayLength()==0 ||
           !navies.EnumerateObject().Any()) throw new IOException("Invalid session catalog.");
        var CatalogPath=Directory.CreateTempSubdirectory("SSWFlight-").FullName;
        try
        {
            int done=0;
            int total=1+navies.EnumerateObject().Count()+root.EnumerateObject()
                .Where(t=>t.Name is not ("agents" or "oob" or "worldId")).Sum(t=>t.Value.EnumerateObject().Count());
            async Task Save(string target,string json,CancellationToken ct)
            {
                string label=Path.GetFileNameWithoutExtension(target) switch
                {
                    "sys"=>"Ship systems", "wep"=>"Weapons", "ships"=>"Ship designs",
                    "galaxy"=>"Systems and orbits", "marakan"=>"Marakan awards",
                    var name=>System.Globalization.CultureInfo.InvariantCulture.TextInfo.ToTitleCase(name.Replace('_',' '))
                };
                if(Path.GetFileName(Path.GetDirectoryName(target))=="OOB") label="Fleet roster / "+label;
                progress?.Invoke(label,done,total);
                await File.WriteAllTextAsync(target,json,ct);
                done++;
            }
            var dir=Directory.CreateDirectory(Path.Combine(CatalogPath,"Campaigns","OOB")).FullName;
            var agentDir=Directory.CreateDirectory(Path.Combine(CatalogPath,"Agents")).FullName;
            await Save(Path.Combine(agentDir,"agents.json"),agents.GetRawText(),token);
            var production=root.GetProperty("production");
            foreach(var file in new[]{"Cargo/cargo","Cargo/recipes","Production/facilities","Production/factories",
                                    "Production/blueprints","Production/blueprint_services"})
            {
                var part=production.GetProperty(file);
                if(file=="Production/blueprint_services" ? part.GetProperty("MaximumCopyRuns").GetInt32()<1 : part.GetArrayLength()==0)
                    throw new IOException("Incomplete production catalog.");
                var target=Path.Combine(CatalogPath,file+".json");
                Directory.CreateDirectory(Path.GetDirectoryName(target)!);
                await Save(target,part.GetRawText(),token);
            }
            foreach(var (domain,file) in new[]{
                ("awards","Awards/awards"),
                ("awards","Awards/marakan"),
                ("components","Systems/sys"),
                ("ships","Ships/ships"),
                ("galaxy","Galaxy/galaxy"),
                ("shipFits","Ships/default_fits"),
                ("weapons","Weapons/wep"),
                ("weapons","Ships/missile_stores"),
                ("mining","Cargo/mining_crystals"),
                ("mining","Cargo/mining_drones"),
                ("mining","Cargo/mining_fittings"),
                ("services","Production/fleet_repairs"),
                ("services","Production/station_services"),
                ("guilds","Guilds/guilds"),
                ("commerce","Cargo/credit_pricing"),
                ("commerce","Ships/store_clothing"),
                ("commerce","Ships/store_equipment")})
            {
                var part=root.GetProperty(domain).GetProperty(file);
                if(domain=="ships" && part.ValueKind!=System.Text.Json.JsonValueKind.Array ||
                   domain=="galaxy" && (part.ValueKind!=System.Text.Json.JsonValueKind.Object ||
                    !part.TryGetProperty("systems",out var systems) ||
                    systems.ValueKind!=System.Text.Json.JsonValueKind.Array || systems.GetArrayLength()==0))
                    throw new IOException("Invalid universe table "+file);
                if(part.ValueKind switch {
                    System.Text.Json.JsonValueKind.Array => part.GetArrayLength()==0,
                    System.Text.Json.JsonValueKind.Object => !part.EnumerateObject().Any(),
                    _ => true })
                    throw new IOException("Empty universe table "+file);
                if(file=="Systems/sys" ? part.GetProperty("ComponentGrades").GetArrayLength()!=5 ||
                    part.GetProperty("Systems").GetArrayLength()==0 || part.GetProperty("Subcomponents").GetArrayLength()==0 :
                    domain=="awards" && (part.GetProperty("ranks").GetArrayLength()==0 || part.GetProperty("medals").GetArrayLength()==0))
                    throw new IOException("Incomplete pilot reference catalog.");
                var target=Path.Combine(CatalogPath,file+".json");
                Directory.CreateDirectory(Path.GetDirectoryName(target)!);
                await Save(target,part.GetRawText(),token);
            }
            var skills=root.GetProperty("skills");
            var skillDir=Directory.CreateDirectory(Path.Combine(CatalogPath,"Skills")).FullName;
            foreach(var file in new[]{"skills","skillbooks","advanced_skillbooks","training"})
            {
                var part=skills.GetProperty(file);
                if(file=="training" ? part.GetProperty("LevelSeconds").GetArrayLength()!=10 : part.GetArrayLength()==0)
                    throw new IOException("Incomplete skill catalog.");
                await Save(Path.Combine(skillDir,file+".json"),part.GetRawText(),token);
            }
            foreach(var navy in navies.EnumerateObject())
            {
                if(navy.Name.Length is 0 or >64 || !navy.Name.All(c=>char.IsAsciiLetterOrDigit(c)||c=='_'||c=='-')
                    || navy.Value.GetArrayLength()==0) throw new IOException("Invalid session faction.");
                await Save(Path.Combine(dir,navy.Name+".json"),navy.Value.GetRawText(),token);
            }
            progress?.Invoke("Universe data ready",done,total);
            return CatalogPath;
        }
        catch
        {
            CleanupCatalog(CatalogPath);
            throw;
        }
    }
    internal static void CleanupCatalog(string path)
    {
        try { Directory.Delete(path,true); }
        catch(Exception e) when(e is IOException or UnauthorizedAccessException)
        { Trace.WriteLine("Session catalog cleanup deferred: "+e.Message); }
    }
    public string Address => $"127.0.0.1:{((IPEndPoint)local.Client.LocalEndPoint!).Port}?FractalVerseProtocol=2";
    private WslFlightLink(Process process) => pipe=process;

    public static async Task<WslFlightLink> OpenAsync(int port,CancellationToken token,UniverseServerSettings? settings=null)
    {
        if (port is <1024 or >65535) throw new InvalidOperationException("Invalid FractalVerse port.");
        bool managed=!string.IsNullOrWhiteSpace(settings?.MatchRegion);
        if (managed && (settings?.UseWslUbuntu!=true || string.IsNullOrWhiteSpace(settings.RegionalWorldId)))
            throw new InvalidOperationException("Regional matchmaking configuration incomplete.");
        var start=UniverseServerManager.WslStart("/usr/bin/python3","-I","-c",Bridge.Replace("\r",""),
            port.ToString(System.Globalization.CultureInfo.InvariantCulture));
        if (managed)
        {
            start.ArgumentList.Add(settings!.MatchRegion!);
            start.ArgumentList.Add(settings.RegionalWorldId!);
        }
        start.RedirectStandardInput=start.RedirectStandardOutput=true;
        var process=Process.Start(start) ?? throw new IOException("Could not start the WSL gameplay connection.");
        var link=new WslFlightLink(process);
        try
        {
            using var timeout=CancellationTokenSource.CreateLinkedTokenSource(token);
            timeout.CancelAfter(TimeSpan.FromSeconds(managed ? 250 : 15));
            byte[] ready=new byte[2];
            await process.StandardOutput.BaseStream.ReadExactlyAsync(ready,timeout.Token);
            if(ready[0]!='F'||ready[1]!='V') throw new IOException("WSL gameplay connection unavailable.");
            if(managed) await link.ReceiveCatalogAsync(settings!.RegionalWorldId!,timeout.Token);
            _=Task.Run(link.PumpAsync);
            return link;
        }
        catch { link.Dispose();throw; }
    }

    private async Task PumpAsync()
    {
        try { await Task.WhenAll(ForwardAsync(true),ForwardAsync(false)); }
        catch(Exception e) when(e is IOException or SocketException or InvalidOperationException)
        { Trace.WriteLine("WSL gameplay connection closed: "+e.Message); }
    }
    private async Task ForwardAsync(bool toLinux)
    {
        try
        {
            var data=new byte[65537];
            var output=pipe.StandardInput.BaseStream;
            var input=pipe.StandardOutput.BaseStream;
            while(true)
            {
                if(toLinux)
                {
                    var packet=await local.ReceiveAsync();
                    if(packet.Buffer.Length==0) continue;
                    peer??=packet.RemoteEndPoint;
                    if(!peer.Equals(packet.RemoteEndPoint)) continue;
                    BinaryPrimitives.WriteUInt16BigEndian(data,(ushort)packet.Buffer.Length);
                    packet.Buffer.CopyTo(data,2);
                    await output.WriteAsync(data.AsMemory(0,packet.Buffer.Length+2));
                    await output.FlushAsync();
                }
                else
                {
                    await input.ReadExactlyAsync(data.AsMemory(0,2));
                    int size=BinaryPrimitives.ReadUInt16BigEndian(data);
                    await input.ReadExactlyAsync(data.AsMemory(0,size));
                    if(peer is not null) await local.SendAsync(data,size,peer);
                }
            }
        }
        finally { Dispose(); }
    }
    public void Dispose()
    {
        if(Interlocked.Exchange(ref disposed,1)!=0) return;
        local.Dispose();
        try { pipe.StandardInput.Close(); }
        catch(IOException) { /* The process already disconnected. */ }
        pipe.StandardOutput.Close();
        pipe.Dispose();
        if(CatalogPath is {} path) CleanupCatalog(path);
    }
}
