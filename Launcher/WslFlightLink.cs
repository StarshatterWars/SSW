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
import os,socket,sys,selectors,struct
s=socket.socket(socket.AF_INET,socket.SOCK_DGRAM)
s.connect(('127.0.0.1',int(sys.argv[1])))
sel=selectors.DefaultSelector()
sel.register(0,1)
sel.register(s,1)
def read(n):
    data=b''
    while len(data)<n:
        part=os.read(0,n-len(data))
        if not part: sys.exit(0)
        data+=part
    return data
out=sys.stdout.buffer
out.write(b'FV')
out.flush()
while True:
    for key,_ in sel.select():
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
    public string Address => $"127.0.0.1:{((IPEndPoint)local.Client.LocalEndPoint!).Port}?FractalVerseProtocol=1";
    private WslFlightLink(Process process) => pipe=process;

    public static async Task<WslFlightLink> OpenAsync(int port,CancellationToken token)
    {
        if (port is <1024 or >65535) throw new InvalidOperationException("Invalid FractalVerse port.");
        var start=UniverseServerManager.WslStart("/usr/bin/python3","-I","-c",Bridge.Replace("\r",""),
            port.ToString(System.Globalization.CultureInfo.InvariantCulture));
        start.RedirectStandardInput=start.RedirectStandardOutput=true;
        var process=Process.Start(start) ?? throw new IOException("Could not start the WSL gameplay connection.");
        var link=new WslFlightLink(process);
        try
        {
            using var timeout=CancellationTokenSource.CreateLinkedTokenSource(token);
            timeout.CancelAfter(TimeSpan.FromSeconds(15));
            byte[] ready=new byte[2];
            await process.StandardOutput.BaseStream.ReadExactlyAsync(ready,timeout.Token);
            if(ready[0]!='F'||ready[1]!='V') throw new IOException("WSL gameplay connection unavailable.");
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
    }
}
