using System;
using System.IO;
using System.IO.Compression;
using System.Collections.Generic;
using System.Diagnostics;
using System.Reflection;
using System.Security.Cryptography;
using System.Linq;

[assembly: AssemblyTitle("Custom Buffers Setup")]
[assembly: AssemblyProduct("Custom Buffers")]
[assembly: AssemblyVersion("1.0.0.0")]

static class Setup {
    internal static readonly string[] Files = {
        "WINHTTP.dll", @"mods\CustomBuffers11.dll",
        @"data\renderer\materials\RenderChunk.material.bin", @"data\renderer\materials\Sky.material.bin"
    };
    const string Store = ".custom-buffers-v6-backup";
    public static string Backup(string root) { return Path.Combine(root, Store); }
    static string Hash(byte[] data) {
        using(var h=SHA256.Create()) return BitConverter.ToString(h.ComputeHash(data)).Replace("-","");
    }
    static string Current(string p) { return File.Exists(p) ? Hash(File.ReadAllBytes(p)) : "-"; }
    internal static bool SameLoader(string root) {
        try {
            string path=Path.Combine(root,Files[0]);
            Guard(path);
            return new FileInfo(path).Length==65024 && Current(path)==Hash(Read(Resource("loader")));
        } catch(Exception) {return false;}
    }
    static void Guard(string p) {
        for(var path=Path.GetFullPath(p);path!=null;path=Path.GetDirectoryName(path)) {
            try {
                if((File.GetAttributes(path)&FileAttributes.ReparsePoint)!=0)
                    throw new IOException("Choose a folder without symbolic links or junctions.\n"+path);
            } catch(FileNotFoundException) {} catch(DirectoryNotFoundException) {}
        }
    }
    public static void Validate(string root, bool restore) {
        var exe=Path.Combine(root,"Minecraft.Windows.exe");
        Guard(exe);
        if(!File.Exists(exe)) throw new IOException("Choose the Content folder containing Minecraft.Windows.exe.");
        var v=FileVersionInfo.GetVersionInfo(exe);
        if(v.ProductName!="Minecraft" || v.OriginalFilename!="Minecraft")
            throw new IOException("This folder does not contain a recognized Minecraft GDK build.");
        if(!restore && v.FileVersion!="1.26.71.1") throw new IOException("This release requires Minecraft 1.26.71.1. Detected "+v.FileVersion);
        if(Process.GetProcessesByName("Minecraft.Windows").Length!=0) throw new IOException("Close Minecraft before continuing.");
    }
    static byte[] Read(Stream stream) {
        using(stream) using(var m=new MemoryStream()) {stream.CopyTo(m);return m.ToArray();}
    }
    static Stream Resource(string name) {return Assembly.GetExecutingAssembly().GetManifestResourceStream(name);}
    static Dictionary<int,byte[]> Payload(int mode,bool loader) {
        var set=new Dictionary<int,byte[]>();
        if(loader) {
            set[0]=Read(Resource("loader"));
            if(Hash(set[0])!="CA9F32023085608046DA0105F071DE56AAA77B7EE1782551BC370200C289C2F0") throw new IOException("Loader checksum mismatch.");
        }
        if(mode!=0 && mode!=1) throw new ArgumentOutOfRangeException("mode");
        using(var z=new ZipArchive(Resource(mode==0?"dx11":"dx12"),ZipArchiveMode.Read)) {
            set[1]=Read(z.GetEntry(Files[1].Replace('\\','/')).Open());
        }
        return set;
    }
    internal static bool Installed(string root) {
        return File.Exists(Path.Combine(root,Files[1]));
    }
    static readonly Lazy<string[]> Builds=new Lazy<string[]>(()=>new[]{
        Hash(Payload(0,false)[1]),Hash(Payload(1,false)[1])
    });
    internal static int InstalledMode(string root) {
        try {
            var path=Path.Combine(root,Files[1]);
            Guard(path);
            if(new FileInfo(path).Length>8388608)return -1;
            return Array.IndexOf(Builds.Value,Current(path));
        } catch(IOException){return -1;} catch(UnauthorizedAccessException){return -1;}
    }
    internal static string Uninstall(string root) {
        var path=Path.Combine(root,Files[1]);
        Guard(path);
        if(!Installed(root))throw new IOException("Custom Buffers is no longer installed.");
        if(Directory.Exists(Backup(root))) {
            bool shared=Directory.GetFiles(Path.Combine(root,"mods"),"*.dll")
                .Any(p=>!string.Equals(p,path,StringComparison.OrdinalIgnoreCase));
            Restore(root,shared);
            if(Installed(root))return "Previous Custom Buffers version restored. Uninstall again to remove it.";
            return "Custom Buffers uninstalled. Previous files restored.";
        }
        // Manual installations have no manifest. Keep a recoverable copy outside mods.
        var saved=Path.Combine(root,"CustomBuffers11-"+Guid.NewGuid().ToString("N").Substring(0,8)+".dll.disabled");
        File.Move(path,saved);
        return "Custom Buffers uninstalled. Saved "+Path.GetFileName(saved)+" in the game folder.";
    }
    // Keep the snapshot until every replacement has been verified or undone.
    internal static void Install(string root,int mode,bool loader) {
        var data=Payload(mode,loader);
        var dir=Backup(root);
        Guard(dir);
        if(Directory.Exists(dir)) throw new IOException("A backup already exists. Restore it before installing a different configuration.");
        foreach(int i in data.Keys) {
            var path=Path.Combine(root,Files[i]);Guard(path);
            if(Directory.Exists(path)) throw new IOException("Expected a file at "+path);
        }
        Guard(Path.Combine(root,"mods"));
        Directory.CreateDirectory(dir);
        var lines=new List<string>();
        try {
            foreach(var pair in data) {
                int i=pair.Key;
                var path=Path.Combine(root,Files[i]);
                string old=Current(path);
                if(old!="-") {
                    var saved=Path.Combine(dir,i+".bak");
                    File.Copy(path,saved);
                    if(Current(saved)!=old) throw new IOException("Backup verification failed.");
                }
                lines.Add(i+" "+old+" "+Hash(pair.Value));
            }
            File.WriteAllLines(Path.Combine(dir,"files.txt"),lines);
        } catch {
            foreach(int i in data.Keys) File.Delete(Path.Combine(dir,i+".bak"));
            File.Delete(Path.Combine(dir,"files.txt"));Directory.Delete(dir);throw;
        }
        try {
            Directory.CreateDirectory(Path.Combine(root,"mods"));
            foreach(var pair in data) {
                string path=Path.Combine(root,Files[pair.Key]);
                Directory.CreateDirectory(Path.GetDirectoryName(path));
                Write(path,pair.Value);
            }
        } catch(Exception error) {
            try { Restore(root); } catch(Exception recovery) {
                throw new IOException(error.Message+"\nBackup retained at "+dir+"\n"+recovery.Message);
            }
            throw new IOException(error.Message+"\nOriginal files restored.");
        }
    }
    static void Write(string path,byte[] data) {
        var temp=path+"."+Guid.NewGuid().ToString("N")+".tmp";
        try {
            File.WriteAllBytes(temp,data);
            if(Current(temp)!=Hash(data)) throw new IOException("Write verification failed.");
            if(File.Exists(path)) File.Replace(temp,path,null); else File.Move(temp,path);
        } finally { if(File.Exists(temp))File.Delete(temp); }
    }
    internal static void Restore(string root,bool shared=false) {
        var dir=Backup(root);
        var manifest=Path.Combine(dir,"files.txt");Guard(manifest);
        var rows=File.ReadAllLines(manifest).Select(x=>x.Split(' ')).ToArray();
        if(rows.Length==0 || rows.Length>4) throw new IOException("Invalid backup.");
        foreach(var row in rows) {
            int i=int.Parse(row[0]);
            var path=Path.Combine(root,Files[i]);
            var saved=Path.Combine(dir,i+".bak");
            Guard(path);Guard(saved);
            if(Current(saved)!=row[1]) throw new IOException("Backup verification failed for "+Files[i]);
            var now=Current(path);
            if(now!=row[1] && now!=row[2] && now!="-") throw new IOException("A file changed after installation. Save or move it before restoring.\n"+path);
        }
        foreach(var row in rows) {
            int i=int.Parse(row[0]);
            var path=Path.Combine(root,Files[i]);
            if(shared && i==0 && row[1]=="-")continue;
            if(Current(path)==row[1])continue;
            if(row[1]=="-") File.Delete(path);
            else {Directory.CreateDirectory(Path.GetDirectoryName(path));Write(path,File.ReadAllBytes(Path.Combine(dir,i+".bak")));}
        }
        foreach(var row in rows) File.Delete(Path.Combine(dir,int.Parse(row[0])+".bak"));
        File.Delete(manifest);
        if(!Directory.EnumerateFileSystemEntries(dir).Any()) Directory.Delete(dir);
    }
}
