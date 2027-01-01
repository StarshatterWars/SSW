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

    internal Task<string> StartsAsync(CancellationToken token) =>
        http.GetStringAsync(address + "/campaign-starts", token);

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
        ? "Play connects automatically. SSW Economy Admin is optional."
        : $"Game link {game.Label}";

    // Only the enrolled operator profile has this adapter. The game and MSI
    // contain no world credentials, adapter payload or private host address.
    internal static async Task<EconomyConnection> ConnectForPlayAsync(EconomyServerManager manager,
        string? game, string directory, CancellationToken token)
    {
        var current = await manager.RefreshAsync(game, token);
        if (!UsesPrivateLink(current, directory) || current.Label != "DISCONNECTED") return current;
        try
        {
            var interpreter = File.ReadAllText(Path.Combine(directory, "python.path")).Trim();
            if (!Path.IsPathFullyQualified(interpreter) || !File.Exists(interpreter) ||
                !Path.GetFileName(interpreter).Equals("python.exe", StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException("Missing private link interpreter.");
            using var monitor = new EconomyMonitor(directory, EconomyServerManager.StateDirectory);
            var verified = await monitor.InspectAsync(token);
            if (verified.Status is not { CheckpointReady: true, NpcAuthorityActive: true })
                return new(verified.Label, verified.Detail, current.Endpoint);

            var next = Path.Combine(directory, "economy_link_fv2.py");
            bool universe = File.Exists(next);
            var catalogLink=Path.Combine(directory,"economy_link_fv3.py");
            bool hasCatalog=File.Exists(catalogLink);
            var script = hasCatalog ? catalogLink : universe ? next : Path.Combine(directory, "economy_link.py");
            using var file = File.OpenRead(script);
            string expected = hasCatalog ? "2B8A905670BD4A12DBB0E56621BDB8591942D9B9D50319AD5098B0BD5896B722" : universe ? "83A0EADD7411B66A97EBC1339318DEC9ACB54D22D56632DBC0616DC997E93AD0" : "5BB2E2EFE8E40F5F92BCF0D2B9CDD271150414C4C384C41B1E270C0CFDA1E23C";
            if (Convert.ToHexString(SHA256.HashData(file)) != expected)
                throw new InvalidDataException("Private link version mismatch.");
            var start = new ProcessStartInfo(interpreter) { UseShellExecute = false, CreateNoWindow = true,
                WorkingDirectory = directory };
            foreach (var arg in new[] { "-I", "-B", script, "--host", new Uri(monitor.address).Host, "--idle-seconds", "180" })
                start.ArgumentList.Add(arg);
            token.ThrowIfCancellationRequested();
            using var helper = Process.Start(start);
            var timer = Stopwatch.StartNew();
            do
            {
                await Task.Delay(500, token);
                current = await manager.RefreshAsync(game, token);
                if (current.Status != null || current.Label is not ("DISCONNECTED" or "UNRESPONSIVE"))
                    return current;
            } while (timer.Elapsed < TimeSpan.FromSeconds(25) && helper is { HasExited: false });
            return new("LINK FAILED", "Remote server verified. Open SSW Economy Admin to reconnect.", current.Endpoint);
        }
        catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException
            or System.ComponentModel.Win32Exception or CryptographicException or JsonException or KeyNotFoundException
            or InvalidOperationException)
        {
            return new("LINK FAILED", $"Open SSW Economy Admin to reconnect. {ex.Message}", current.Endpoint);
        }
    }

    public void Dispose() { http.Dispose(); client.Dispose(); }
}
