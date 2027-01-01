#if SSW_PACKAGE_PROBE
using System.IO;
using System.Text.Json;

namespace StarshatterWarsLauncher;

internal static class CatalogProbe
{
    public static async Task<int> Run(string fixture,string output)
    {
        if(Directory.Exists(output)) return 2;
        Directory.CreateDirectory(output);
        try
        {
            var cache=Path.Combine(output,"cache");
            var envelope=await File.ReadAllBytesAsync(Path.Combine(fixture,"session.json"));
            using var session=JsonDocument.Parse(envelope);
            var world=session.RootElement.GetProperty("worldId").GetString()!;
            var raw=session.RootElement.GetProperty("payload").GetString();
            var manifest=await File.ReadAllBytesAsync(Path.Combine(fixture,"index.json"));
            var delta=await File.ReadAllBytesAsync(Path.Combine(fixture,"delta.json"));
            var requests=new List<string>();
            Task<byte[]> Read(string name)
            {
                requests.Add(name);
                return Task.FromResult(name=="index"?manifest:delta);
            }
            async Task Load()
            {
                requests.Clear();
                var bytes=await UniverseTables.ReadAsync(world,cache,Read,CancellationToken.None);
                if(System.Text.Encoding.UTF8.GetString(bytes)!=raw) throw new IOException("Server payload mismatch.");
            }
            await Load();
            if(requests.Count<2 || requests.Any(r=>r.Length>204)) return 3;
            await Load();
            if(requests.Count!=1) return 4;
            using var index=JsonDocument.Parse(manifest);
            string key=index.RootElement.GetProperty("tables").GetProperty("ships:Ships/ships").GetString()!;
            string file=Path.Combine(cache,key+".json");
            await File.WriteAllTextAsync(file,"[]");
            await Load();
            if(requests.Count!=2 || requests[1]!=key) return 5;
            await File.WriteAllTextAsync(file,"[]");
            delta=System.Text.Encoding.UTF8.GetBytes("{\"worldId\":\""+world+"\",\"tables\":{\""+key+"\":[]}}");
            try { await Load(); return 6; }
            catch(IOException e) when(e.Message=="Damaged universe table.") { }
            var path=await WslFlightLink.InstallCatalogAsync(envelope,world,CancellationToken.None);
            try
            {
                var installed=await UniverseTables.PublishAsync(path,output,CancellationToken.None);
                if(installed!=await UniverseTables.PublishAsync(path,output,CancellationToken.None)) return 7;
                var staged=Path.Combine(installed,"Ships","ships.json");
                var original=await File.ReadAllBytesAsync(staged);
                await File.WriteAllTextAsync(staged,"[]");
                var recovered=await UniverseTables.PublishAsync(path,output,CancellationToken.None);
                if(!original.SequenceEqual(await File.ReadAllBytesAsync(Path.Combine(recovered,"Ships","ships.json")))) return 8;
                await File.WriteAllBytesAsync(staged,original);
                foreach(var folder in Directory.GetDirectories(path))
                    Copy(folder,Path.Combine(output,Path.GetFileName(folder)));
            }
            finally { WslFlightLink.CleanupCatalog(path); }
            await File.WriteAllTextAsync(Path.Combine(output,"pass.txt"),"Cold, warm, single-table repair and corrupt response rejection passed.");
            return 0;
        }
        catch(Exception e) { await File.WriteAllTextAsync(Path.Combine(output,"failure.txt"),e.ToString()); return 1; }
    }
    private static void Copy(string source,string target)
    {
        Directory.CreateDirectory(target);
        foreach(var file in Directory.GetFiles(source)) File.Copy(file,Path.Combine(target,Path.GetFileName(file)));
        foreach(var sub in Directory.GetDirectories(source)) Copy(sub,Path.Combine(target,Path.GetFileName(sub)));
    }
}
#endif
