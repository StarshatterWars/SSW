using System.IO;
using System.Text;
using System.Text.Json;

namespace StarshatterWarsLauncher;

// The wire checksum covers the exact UTF-8 sent by the service. It detects corruption,
// while the existing authenticated local adapter provides transport security.
internal static class UniverseTables
{
    internal static string Checksum(byte[] data)
    {
        ulong value=14695981039346656037UL;
        foreach(byte b in data) value=unchecked((value ^ b)*1099511628211UL);
        return value.ToString("x16");
    }

    // Publish only complete reference sets. Never overwrite installed content or an active session.
    internal static async Task<string> PublishAsync(string source,string content,CancellationToken token)
    {
        var root=Directory.CreateDirectory(Path.Combine(content,"GameData","Universe")).FullName;
        string stage=Path.Combine(root,".pending-"+Guid.NewGuid().ToString("N"));
        try
        {
            var files=Directory.GetFiles(source,"*.json",SearchOption.AllDirectories)
                .Select(f=>Path.GetRelativePath(source,f)).OrderBy(f=>f,StringComparer.Ordinal).ToArray();
            if(files.Length==0) throw new IOException("Empty reference set.");
            var hashes=new Dictionary<string,string>();
            foreach(var file in files)
            {
                token.ThrowIfCancellationRequested();
                var bytes=await File.ReadAllBytesAsync(Path.Combine(source,file),token);
                hashes[file]=Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(bytes));
            }
            var id=Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(JsonSerializer.SerializeToUtf8Bytes(hashes)));
            string destination=Path.Combine(root,id);
            async Task<bool> Verify(string path)
            {
                if(Directory.GetFiles(path,"*.json",SearchOption.AllDirectories).Length!=files.Length) return false;
                foreach(var file in files)
                {
                    var target=Path.Combine(path,file);
                    if(!File.Exists(target)) return false;
                    var bytes=await File.ReadAllBytesAsync(target,token);
                    if(Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(bytes))!=hashes[file]) return false;
                }
                return true;
            }
            if(Directory.Exists(destination))
            {
                if(await Verify(destination)) return destination;
                destination+="-"+Guid.NewGuid().ToString("N");
            }
            foreach(var file in files)
            {
                token.ThrowIfCancellationRequested();
                var target=Path.Combine(stage,file);
                Directory.CreateDirectory(Path.GetDirectoryName(target)!);
                File.Copy(Path.Combine(source,file),target);
            }
            if(!await Verify(stage)) throw new IOException("Staged reference checksum mismatch.");
            Directory.Move(stage,destination);
            return destination;
        }
        finally {if(Directory.Exists(stage)) Directory.Delete(stage,true);}
    }

    internal static async Task<byte[]> ReadAsync(string world, string cache, Func<string,Task<byte[]>> read, CancellationToken token)
    {
        using var index=JsonDocument.Parse(await read("index"));
        var root=index.RootElement;
        if(root.GetProperty("schema").GetInt32()!=1 || root.GetProperty("worldId").GetString()!=world)
            throw new IOException("Wrong universe manifest.");
        var names=new SortedDictionary<string,string>(StringComparer.Ordinal);
        foreach(var item in root.GetProperty("tables").EnumerateObject())
        {
            string id=item.Value.GetString() ?? "";
            if(id.Length!=16 || !id.All(Uri.IsHexDigit) || !names.TryAdd(item.Name,id) || names.Count>256)
                throw new IOException("Invalid catalog index.");
        }
        Directory.CreateDirectory(cache);
        var tables=new Dictionary<string,byte[]>();
        var missing=new List<string>();
        long total=0;
        foreach(string id in names.Values.Distinct())
        {
            string path=Path.Combine(cache,id+".json");
            if(File.Exists(path) && new FileInfo(path).Length<=8388608)
            {
                var bytes=await File.ReadAllBytesAsync(path,token);
                if(Checksum(bytes)==id)
                {
                    tables.Add(id,bytes);
                    if((total+=bytes.Length)>8388608) throw new IOException("Oversized catalog.");
                    continue;
                }
            }
            missing.Add(id);
        }
        foreach(var batch in missing.Chunk(12))
        {
            using var delta=JsonDocument.Parse(await read(string.Join(",",batch)));
            if(delta.RootElement.GetProperty("worldId").GetString()!=world) throw new IOException("Wrong table world.");
            var rows=delta.RootElement.GetProperty("tables");
            foreach(string id in batch)
            {
                var bytes=Encoding.UTF8.GetBytes(rows.GetProperty(id).GetRawText());
                if(Checksum(bytes)!=id || (total+=bytes.Length)>8388608) throw new IOException("Damaged universe table.");
                tables.Add(id,bytes);
                var temp=Path.Combine(cache,Guid.NewGuid().ToString("N")+".tmp");
                try
                {
                    await File.WriteAllBytesAsync(temp,bytes,token);
                    File.Move(temp,Path.Combine(cache,id+".json"),true);
                }
                finally {File.Delete(temp);}
            }
        }

        // Reassemble in the same key order as the server without rounding JSON numbers.
        using var stream=new MemoryStream();
        using(var writer=new Utf8JsonWriter(stream))
        {
            writer.WriteStartObject();
            foreach(var domain in names.GroupBy(k=>k.Key.Split(':')[0]).OrderBy(g=>g.Key,StringComparer.Ordinal))
            {
                writer.WritePropertyName(domain.Key);
                if(domain.Key=="agents") writer.WriteRawValue(tables[names["agents"]]);
                else
                {
                    writer.WriteStartObject();
                    foreach(var entry in domain)
                    {
                        if(!entry.Key.Contains(':')) throw new IOException("Invalid table key.");
                        writer.WritePropertyName(entry.Key[(domain.Key.Length+1)..]);
                        writer.WriteRawValue(tables[entry.Value]);
                        if(stream.Length+writer.BytesPending>8388608) throw new IOException("Oversized catalog.");
                    }
                    writer.WriteEndObject();
                }
            }
            writer.WriteString("worldId",world);
            writer.WriteEndObject();
        }
        var payload=stream.ToArray();
        string checksum=Checksum(payload);
        if(checksum!=root.GetProperty("checksum").GetString()) throw new IOException("Incomplete universe snapshot.");
        return payload;
    }
}
