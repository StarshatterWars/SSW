using System.Diagnostics;
using System.IO;
using System.Security.Cryptography;

namespace StarshatterWarsLauncher;

// One persistent local economy, irrespective of the number of launcher windows.
// Session hosts and remote worlds are deliberately outside this lease.
internal static class WslEconomy
{
    internal const string Guard = "--ssw-wsl-economy";
    private const string Instance = @"Local\SSW-FractalEconomy-Authority-v1";
    internal static string Root(string state) => Path.Combine(Path.GetDirectoryName(Path.GetFullPath(state))!, "Linux");
    internal static bool Selected(string state) => File.Exists(Root(state) + ".sha256") || Directory.Exists(Root(state));

    static string Hash(string file)
    {
        using var input = File.OpenRead(file);
        return Convert.ToHexString(SHA256.HashData(input));
    }

    internal static bool Verified(string state)
    {
        try
        {
            string root = Root(state), sums = Path.Combine(root, "SHA256SUMS");
            if (!Hash(sums).Equals(File.ReadAllText(root + ".sha256").Trim(), StringComparison.OrdinalIgnoreCase)) return false;
            bool executable = false;
            foreach (var line in File.ReadLines(sums))
            {
                if (line.Length < 67 || line.Substring(64,2) != "  ") return false;
                string relative = line[66..];
                if (relative.Contains(':') || relative.Contains('\\') || relative.Split('/').Any(x => x is "" or "." or "..")) return false;
                if (!Hash(Path.Combine(root,relative)).Equals(line[..64], StringComparison.OrdinalIgnoreCase)) return false;
                executable |= relative == "FractalEconomy";
            }
            return executable;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException) { return false; }
    }

    private static string Mount(string path)
    {
        string full = Path.GetFullPath(path);
        if (full.Length < 3 || !char.IsAsciiLetter(full[0]) || full[1] != ':') throw new IOException("WSL requires a mounted local drive.");
        return "/mnt/" + char.ToLowerInvariant(full[0]) + full[2..].Replace('\\','/');
    }

    private static ProcessStartInfo Hidden(string program, params string[] args)
    {
        var info = new ProcessStartInfo(program) { UseShellExecute=false, CreateNoWindow=true, WindowStyle=ProcessWindowStyle.Hidden };
        foreach (string arg in args) info.ArgumentList.Add(arg);
        return info;
    }
    static string Wsl => Path.Combine(Environment.SystemDirectory,"wsl.exe");
    internal static ProcessStartInfo StartInfo(string state, int port) =>
        Hidden(Environment.ProcessPath!, Guard, Path.GetFullPath(state), port.ToString(System.Globalization.CultureInfo.InvariantCulture));

    internal static bool Busy()
    {
        if (!Mutex.TryOpenExisting(Instance, out var lease)) return false;
        lease.Dispose();
        return true;
    }

    // Keep the native Windows mutex alive even after the launcher UI exits.
    internal static int Run(string[] args)
    {
        if (args.Length != 3 || !int.TryParse(args[2],out int port) || port is <1024 or >65535) return 2;
        using var lease = new Mutex(false, Instance, out bool first);
        if (!first) return 3;
        string state = args[1];
        if (!Verified(state)) return 4;
        string root = Mount(Root(state));
        Directory.CreateDirectory(state);
        using var child = Process.Start(Hidden(Wsl, "-d","Ubuntu","--exec",root+"/FractalEconomy",
            "--data",root+"/GameData","--state",Mount(state),"--port",args[2],"--await-bootstrap"));
        if (child is null) return 5;
        child.WaitForExit();
        return child.ExitCode;
    }

    internal static async Task<bool> MatchesAsync(string state, int pid, CancellationToken token)
    {
        using var check = Process.Start(Hidden(Wsl,"-d","Ubuntu","--exec","/usr/bin/test",
            "/proc/"+pid+"/exe","-ef",Mount(Root(state))+"/FractalEconomy"));
        if (check is null) return false;
        await check.WaitForExitAsync(token);
        return check.ExitCode==0;
    }
}
