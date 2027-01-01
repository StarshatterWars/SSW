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
    with open(os.path.expanduser("~/.local/state/ssw/fractalverse/pool/catalog/definitions.json"),"rb") as f:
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
        using var packet=System.Text.Json.JsonDocument.Parse(data);
        var root=packet.RootElement;
        var agents=root.GetProperty("agents");
        var navies=root.GetProperty("oob");
        if(root.GetProperty("worldId").GetString()!=world || agents.GetArrayLength()==0 ||
           !navies.EnumerateObject().Any()) throw new IOException("Invalid session catalog.");
        CatalogPath=Directory.CreateTempSubdirectory("SSWFlight-").FullName;
        var dir=Directory.CreateDirectory(Path.Combine(CatalogPath,"Campaigns","OOB")).FullName;
        var agentDir=Directory.CreateDirectory(Path.Combine(CatalogPath,"Agents")).FullName;
        await File.WriteAllTextAsync(Path.Combine(agentDir,"agents.json"),agents.GetRawText(),token);
        var production=root.GetProperty("production");
        foreach(var file in new[]{"Cargo/cargo","Cargo/recipes","Production/facilities","Production/factories",
                                "Production/blueprints","Production/blueprint_services"})
        {
            var part=production.GetProperty(file);
            if(file=="Production/blueprint_services" ? part.GetProperty("MaximumCopyRuns").GetInt32()<1 : part.GetArrayLength()==0)
                throw new IOException("Incomplete production catalog.");
            var target=Path.Combine(CatalogPath,file+".json");
            Directory.CreateDirectory(Path.GetDirectoryName(target)!);
            await File.WriteAllTextAsync(target,part.GetRawText(),token);
        }
        var skills=root.GetProperty("skills");
        var skillDir=Directory.CreateDirectory(Path.Combine(CatalogPath,"Skills")).FullName;
        foreach(var file in new[]{"skills","skillbooks","advanced_skillbooks","training"})
        {
            var part=skills.GetProperty(file);
            if(file=="training" ? part.GetProperty("LevelSeconds").GetArrayLength()!=10 : part.GetArrayLength()==0)
                throw new IOException("Incomplete skill catalog.");
            await File.WriteAllTextAsync(Path.Combine(skillDir,file+".json"),part.GetRawText(),token);
        }
        foreach(var navy in navies.EnumerateObject())
        {
            if(navy.Name.Length is 0 or >64 || !navy.Name.All(c=>char.IsAsciiLetterOrDigit(c)||c=='_'||c=='-')
                || navy.Value.GetArrayLength()==0) throw new IOException("Invalid session faction.");
            await File.WriteAllTextAsync(Path.Combine(dir,navy.Name+".json"),navy.Value.GetRawText(),token);
        }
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
        if(CatalogPath is {} path)
        {
            try { Directory.Delete(path,true); }
            catch(Exception e) when(e is IOException or UnauthorizedAccessException)
            { Trace.WriteLine("Session catalog cleanup deferred: "+e.Message); }
        }
    }
}
