using System.Diagnostics;
using System.IO;
using System.Net.Http;
using System.Net.Security;
using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;
using System.Text.Json;

namespace StarshatterWarsLauncher;

// Only the operator laptop has this optional profile. Never include its files in a release.
internal sealed class EconomyMonitor : IDisposable
{
    private readonly X509Certificate2 client;
    private readonly HttpClient http;
    private readonly string address;
    private readonly string world;
    private long revision = -1;
    private DateTimeOffset? lastGood;

    internal EconomyMonitor(string directory, string state)
    {
        address = File.ReadAllText(Path.Combine(directory, "monitor.url")).Trim();
        if (!Uri.TryCreate(address, UriKind.Absolute, out var endpoint) ||
            endpoint.Scheme != "https" || endpoint.AbsolutePath != "/" ||
            endpoint.UserInfo.Length != 0 || endpoint.Query.Length != 0 || endpoint.Fragment.Length != 0)
            throw new InvalidDataException("Expected a private HTTPS origin.");
        address = endpoint.GetLeftPart(UriPartial.Authority);
        using var json = JsonDocument.Parse(File.ReadAllText(Path.Combine(state, "client-world.json")));
        world = json.RootElement.GetProperty("worldId").GetString() ?? "";
        if (world.Length != 64 || !world.All(Uri.IsHexDigit)) throw new InvalidDataException("Invalid world link.");
        using var pinned = X509Certificate2.CreateFromPem(File.ReadAllText(Path.Combine(directory, "server.crt")));
        var hash = pinned.GetCertHash(HashAlgorithmName.SHA256);
        using var pem = X509Certificate2.CreateFromPemFile(Path.Combine(directory,"client.crt"), Path.Combine(directory,"client.key"));
        client = X509CertificateLoader.LoadPkcs12(pem.Export(X509ContentType.Pkcs12), null, X509KeyStorageFlags.UserKeySet);
        var handler = new HttpClientHandler { AllowAutoRedirect = false, UseProxy = false };
        handler.ClientCertificates.Add(client);
        handler.ServerCertificateCustomValidationCallback = (_, cert, _, errors) =>
            cert != null && (errors & ~SslPolicyErrors.RemoteCertificateChainErrors) == 0 &&
            DateTime.UtcNow >= cert.NotBefore.ToUniversalTime() && DateTime.UtcNow <= cert.NotAfter.ToUniversalTime() &&
            CryptographicOperations.FixedTimeEquals(hash, cert.GetCertHash(HashAlgorithmName.SHA256));
        http = new HttpClient(handler) { Timeout = TimeSpan.FromSeconds(5), MaxResponseContentBufferSize = 65536 };
    }

    internal async Task<EconomyConnection> InspectAsync(CancellationToken token)
    {
        // Diagnostic status is deliberately separate from the launch authorization path.
        try
        {
            var start = Stopwatch.GetTimestamp();
            var raw = await http.GetStringAsync(address + "/status", token);
            var status = JsonSerializer.Deserialize<EconomyStatus>(raw, JsonSerializerOptions.Web);
            if (status == null || status.WorldId != world || status.Revision < revision ||
                !EconomyServerManager.IsFresh(status, DateTimeOffset.UtcNow) ||
                status.SnapshotAgeSeconds is < 0 or > 60)
                return new("REMOTE STATUS INVALID", "Stale response, revision rollback or incorrect world.", address);
            lastGood = DateTimeOffset.UtcNow;
            revision = status.Revision;
            var label = !status.CheckpointReady ? "CHECKPOINT BLOCKED" : !status.NpcAuthorityActive ?
                "STANDBY" : status.WorldBusy ? "REMOTE BUSY" : "REMOTE ONLINE";
            return new(label, $"Snapshot age {status.SnapshotAgeSeconds:0.0}s", address, status,
                Stopwatch.GetElapsedTime(start).TotalMilliseconds);
        }
        catch (Exception ex) when (!token.IsCancellationRequested &&
            ex is HttpRequestException or TaskCanceledException or JsonException)
        {
            string last = lastGood.HasValue ? $"Last verified {(DateTimeOffset.UtcNow - lastGood.Value).TotalSeconds:0}s ago" : "No verified response";
            return new("REMOTE UNREACHABLE", last, address);
        }
    }

    internal static bool UsesPrivateLink(EconomyConnection game, string directory) =>
        game.Endpoint == "http://127.0.0.1:18981" && File.Exists(Path.Combine(directory, "monitor.url"));

    internal static string LinkMessage(EconomyConnection game) => game.Label == "DISCONNECTED"
        ? "Game link closed. Open SSW Economy Admin on the desktop and leave it running, then retry Play."
        : $"Game link {game.Label}";

    public void Dispose() { http.Dispose(); client.Dispose(); }
}
