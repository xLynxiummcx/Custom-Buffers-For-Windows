using System;
using System.IO;
using System.Drawing;
using System.Windows.Forms;
using System.Linq;
using System.IO.Compression;
class Checks {
 static void Assert(bool ok){if(!ok)throw new Exception("Assertion failed");}
 [STAThread] static void Main(){
  Application.EnableVisualStyles();
  using(var w=new Window())using(var bmp=new Bitmap(w.ClientSize.Width,w.ClientSize.Height)){
   w.TopLevel=false;w.FormBorderStyle=FormBorderStyle.None;w.ClientSize=bmp.Size;w.Visible=true;foreach(Control c in w.Controls){var handle=c.Handle;foreach(Control child in c.Controls){var x=child.Handle;}} w.DrawToBitmap(bmp,new Rectangle(Point.Empty,bmp.Size));bmp.Save("Preview.png");
   var help=(Button)w.Controls["Help"];
   help.PerformClick();
   Assert(w.ClientSize.Height==bmp.Height+54 && w.Controls.OfType<Label>().Any(l=>l.Visible&&l.Text.Contains("Vibrant Visuals")));
   using(var open=new Bitmap(w.ClientSize.Width,w.ClientSize.Height)){
    w.DrawToBitmap(open,new Rectangle(Point.Empty,open.Size));open.Save("Help.png");
   }
   help.PerformClick();Assert(w.ClientSize.Height==bmp.Height);
   Console.WriteLine("PASS installation help opens and closes");
  }
  var root=Path.Combine(Environment.CurrentDirectory,"sandbox-"+Guid.NewGuid().ToString("N"));
  Directory.CreateDirectory(root);
  try{
   try{Setup.Validate(root,false);throw new Exception("Accepted empty folder");}catch(IOException){}
   File.WriteAllText(Path.Combine(root,"Minecraft.Windows.exe"),"test fixture");
   var paths=Setup.Files.Select(x=>Path.Combine(root,x)).ToArray();
   foreach(var p in paths) Directory.CreateDirectory(Path.GetDirectoryName(p));
   File.WriteAllText(paths[0],"original");
   File.WriteAllText(paths[2],"shader");
   var other=Path.Combine(root,"mods","other.dll");
   File.WriteAllText(other,"other");
   for(int n=0;n<2;n++){
    Setup.Install(root,n,true);
    Assert(Setup.SameLoader(root));
    Assert(File.ReadAllText(paths[2])=="shader"&&!File.Exists(paths[3]));
    Assert(File.Exists(paths[1]));
     using(var z=new ZipArchive(File.OpenRead(n==0?@"..\assets\Custom-Buffers-v6.zip":@"..\assets\DX12-preview\Custom-Buffers-v6-DX12-preview.zip"),ZipArchiveMode.Read))
      using(var mem=new MemoryStream()){
       z.GetEntry(Setup.Files[1].Replace('\\','/')).Open().CopyTo(mem);
       Assert(mem.ToArray().SequenceEqual(File.ReadAllBytes(paths[1])));
      }
    try{Setup.Install(root,n,true);throw new Exception("Backup overwritten");}catch(IOException){}
    Assert(Setup.Installed(root)&&Setup.InstalledMode(root)==n);
    using(var w=new Window())using(var bmp=new Bitmap(w.ClientSize.Width,w.ClientSize.Height)){
     w.TopLevel=false;w.FormBorderStyle=FormBorderStyle.None;w.ClientSize=bmp.Size;w.Visible=true;
     var field=w.Controls.OfType<Panel>().Single().Controls.OfType<TextBox>().Single();
     field.Text=root;
     var button=w.Controls.OfType<Button>().Single(b=>b.Text=="Uninstall Custom Buffers");
     Assert(button.Enabled);
     field.Text="";
     Assert(button.Text=="Install Custom Buffers"&&!button.Enabled);
     field.Text=root;
     Assert(button.Text=="Uninstall Custom Buffers"&&button.Enabled);
     Setup.Uninstall(root);
     field.Text="";field.Text=root;
     Assert(button.Text=="Install Custom Buffers"&&button.Enabled&&!Setup.Installed(root));
    }
    Assert(File.ReadAllText(paths[0])=="original"&&File.ReadAllText(paths[2])=="shader"&&!File.Exists(paths[1])&&!File.Exists(paths[3])&&File.ReadAllText(other)=="other");
    Console.WriteLine("PASS install and restore "+n);
   }
   Setup.Install(root,0,false);
   Assert(File.ReadAllText(paths[0])=="original"&&File.ReadAllText(paths[2])=="shader");
   File.WriteAllText(paths[1],"changed");
   try{Setup.Uninstall(root);throw new Exception("Changed file lost");}catch(IOException){}
   Assert(File.ReadAllText(paths[1])=="changed");
   File.Delete(paths[1]);Setup.Restore(root);
   Console.WriteLine("PASS preserve shaders, loader and changed files");
   File.WriteAllText(paths[1],"previous");
   using(var locked=new FileStream(paths[1],FileMode.Open,FileAccess.Read,FileShare.Read)){
    try{Setup.Install(root,0,true);throw new Exception("Locked file replaced");}catch(IOException){}
   }
   Assert(!Directory.Exists(Setup.Backup(root))&&File.ReadAllText(paths[0])=="original"&&File.ReadAllText(paths[1])=="previous"&&File.ReadAllText(paths[2])=="shader");
   Console.WriteLine("PASS rollback after locked file");
   Directory.Delete(Path.Combine(root,"mods"),true);
   try{Setup.Install(root,2,true);throw new Exception("Accepted invalid mode");}catch(ArgumentOutOfRangeException){}
   Setup.Install(root,1,true);Assert(File.Exists(paths[1]));Setup.Restore(root);
   Console.WriteLine("PASS create mods");
   File.Delete(paths[0]);
   Setup.Install(root,0,true);
   File.WriteAllText(other,"other");
   Setup.Uninstall(root);
   Assert(Setup.SameLoader(root)&&File.Exists(other)&&!Setup.Installed(root));
   File.WriteAllText(paths[1],"manual");
   Assert(Setup.Installed(root)&&Setup.InstalledMode(root)==-1);
   Setup.Uninstall(root);
   Assert(!Setup.Installed(root)&&Setup.SameLoader(root)&&File.Exists(other));
   Assert(File.ReadAllText(Directory.GetFiles(root,"*.dll.disabled").Single())=="manual");
   Console.WriteLine("PASS manual uninstall and shared loader preservation");
  }finally{Directory.Delete(root,true);}
 }
}


