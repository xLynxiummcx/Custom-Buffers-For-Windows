using System;
using System.IO;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Windows.Forms;
using System.Linq;
using System.Threading;
using System.Runtime.InteropServices;

class Window : Form {
    static Color bg=Color.FromArgb(10,14,13),panel=Color.FromArgb(22,29,26),
        line=Color.FromArgb(49,62,56), green=Color.FromArgb(97,244,151),
        muted=Color.FromArgb(167,185,175),white=Color.FromArgb(242,248,244);
    TextBox folder=new TextBox();
    Button[] cards=new Button[2];
    Button action;
    bool installed, saved;
    Label status;
    int mode;
    static Font Face(float n,bool bold) {return new Font(bold?"Segoe UI Semibold":"Segoe UI",n,FontStyle.Regular,GraphicsUnit.Pixel);}
    Label Caption(string text,int x,int y,int w,int h,float size,Color ink,bool bold=false) {
        var l=new Label{Text=text,Bounds=new Rectangle(x,y,w,h),ForeColor=ink,BackColor=Color.Transparent,
            Font=Face(size,bold),TextAlign=ContentAlignment.MiddleLeft,AutoEllipsis=true};
        Controls.Add(l);return l;
    }
    Button Btn(string text,int x,int y,int w,int h,Action click) {
        var b=new Button{Text=text,Bounds=new Rectangle(x,y,w,h),BackColor=panel,ForeColor=white,
            Font=Face(15,true),FlatStyle=FlatStyle.Flat,Cursor=Cursors.Hand,UseVisualStyleBackColor=false};
        b.FlatAppearance.BorderColor=line;
        b.Click+=(s,e)=>click();Controls.Add(b);return b;
    }
    static string FindGame() {
        foreach(var d in DriveInfo.GetDrives().Where(x=>x.DriveType==DriveType.Fixed)) {
            var path=Path.Combine(d.Name,@"XboxGames\Minecraft for Windows\Content");
            if(File.Exists(Path.Combine(path,"Minecraft.Windows.exe")))return path;
        }
        return "";
    }
    void Browse() {
        using(var dlg=new OpenFileDialog{Title="Select Minecraft.Windows.exe",Filter="Minecraft GDK|Minecraft.Windows.exe",InitialDirectory=folder.Text}) {
            if(dlg.ShowDialog()==DialogResult.OK)folder.Text=Path.GetDirectoryName(dlg.FileName);
        }
    }
    string Root { get {return folder.Text.Trim().Trim('"');} }
    public Window() {
        Text="Custom Buffers  •  Setup";
        BackColor=bg;ForeColor=white;ClientSize=new Size(622,382);
        StartPosition=FormStartPosition.CenterScreen;FormBorderStyle=FormBorderStyle.FixedSingle;
        MaximizeBox=false;DoubleBuffered=true;AutoScaleMode=AutoScaleMode.None;
        Icon=Icon.ExtractAssociatedIcon(Application.ExecutablePath);
        Caption("Custom Buffers",24,14,300,43,29,white,true);
        Caption("v1   /   Bedrock 1.26.71.1",438,24,162,24,13,muted);
        Caption("Game folder",26,71,270,23,15,white,true);
        var box=new Panel{Bounds=new Rectangle(28,100,468,40),BackColor=panel};
        Controls.Add(box);
        folder.Bounds=new Rectangle(11,10,446,22);folder.BackColor=panel;folder.ForeColor=white;
        folder.Font=Face(14,false);folder.BorderStyle=BorderStyle.None;box.Controls.Add(folder);
        Btn("Browse",504,100,90,40,Browse);
        Caption("Installation type",26,158,120,26,15,white,true);
        var guide=Caption("Choose Direct3D 11 if your PC doesn’t support Vibrant Visuals.\nChoose Direct3D 12 (preview) if it does. This won’t change your game settings.",26,188,574,46,14,muted);
        guide.Visible=false;
        var help=Btn("?",149,159,24,24,()=>{
            expanded=!expanded;
            int shift=expanded?54:-54;
            if(expanded)Height+=shift;
            foreach(Control c in Controls)if(c!=guide && c.Top>=195)c.Top+=shift;
            guide.Visible=expanded;
            if(!expanded)Height+=shift;
            Invalidate();
        });
        help.Name="Help";help.AccessibleName="Which installation type should I choose?";
        help.BackColor=bg;help.ForeColor=green;help.FlatAppearance.BorderSize=0;
        help.Paint+=(s,e)=>{
            e.Graphics.SmoothingMode=SmoothingMode.AntiAlias;
            using(var pen=new Pen(green))e.Graphics.DrawEllipse(pen,2,2,19,19);
        };
        string[] names={"Direct3D 11","Direct3D 12 · Preview"};
        for(int i=0;i<cards.Length;i++) {
            int n=i;
            var b=cards[i]=Btn(names[i],28+288*i,195,278,43,()=>{mode=n;UpdateView();});
            b.AccessibleName=names[i];
        }
        status=Caption("",26,260,570,42,14,muted);
        action=Btn("Install Custom Buffers",354,311,240,44,()=>Run());
        action.BackColor=green;action.ForeColor=bg;action.FlatAppearance.BorderSize=0;
        action.FlatAppearance.MouseOverBackColor=Color.FromArgb(139,255,183);
        action.FlatAppearance.MouseDownBackColor=Color.FromArgb(59,205,110);
        folder.TextChanged+=(s,e)=>UpdateView();
        folder.Text=FindGame();UpdateView();
        Activated+=(s,e)=>UpdateView();
    }
    bool expanded;
    void UpdateView() {
        status.ForeColor=muted;
        bool found=false;
        installed=saved=false;
        try {
            found=Path.IsPathRooted(Root)&&File.Exists(Path.Combine(Root,"Minecraft.Windows.exe"));
            saved=found&&Directory.Exists(Setup.Backup(Root));
            installed=found&&Setup.Installed(Root);
        }catch(ArgumentException){}
        int selected=installed?Setup.InstalledMode(Root):mode;
        for(int i=0;i<cards.Length;i++){
            cards[i].Enabled=!installed&&!saved;
            cards[i].ForeColor=i==selected?green:white;
            cards[i].BackColor=i==selected?Color.FromArgb(16,44,30):panel;
            cards[i].FlatAppearance.BorderColor=i==selected?green:line;
            cards[i].Invalidate();
        }
        action.Enabled=found;
        action.Text=installed?"Uninstall Custom Buffers":saved?"Restore backup":"Install Custom Buffers";
        status.Text=!found?"Select Minecraft.Windows.exe to continue.":
            installed?"Custom Buffers is installed. Close Minecraft before uninstalling.":
            saved?"Backup found. Restore your previous files before reinstalling.":
            "Close Minecraft first. Existing files are backed up automatically.";
        if(installed)status.ForeColor=green;
    }
    void Run() {
        try {
            var root=Root;
            bool undo=installed||saved;
            Setup.Validate(root,undo);
            if(installed!=Setup.Installed(root)||saved!=Directory.Exists(Setup.Backup(root))){
                UpdateView();return;
            }
            if(installed){
                string note=saved?"Setup will restore the files backed up during installation.":
                    "No installer backup was found. The DLL will be moved out of mods and saved in the game folder. The loader and shaders will stay in place.";
                if(MessageBox.Show(this,"Uninstall Custom Buffers from "+root+"?\n\n"+note,
                    "Uninstall Custom Buffers",MessageBoxButtons.YesNo,MessageBoxIcon.Question,
                    MessageBoxDefaultButton.Button2)!=DialogResult.Yes)return;
                string result=Setup.Uninstall(root);
                UpdateView();status.Text=result;status.ForeColor=green;
                return;
            }
            bool load=!undo && !Setup.SameLoader(root);
            if(load) {
                var mods=Path.Combine(root,"mods");
                int count=Directory.Exists(mods)?Directory.GetFiles(mods,"*.dll").Count(p=>!string.Equals(Path.GetFileName(p),"CustomBuffers11.dll",StringComparison.OrdinalIgnoreCase)):0;
                if(MessageBox.Show(this,"Install the supplied unsigned WINHTTP.dll in\n"+root+"?\n\nMinecraft will load all DLLs in mods on startup. Other DLLs currently in that folder: "+count+". Only continue if you trust the loader and those mods.","Confirm mod loader",MessageBoxButtons.OKCancel,MessageBoxIcon.Warning,MessageBoxDefaultButton.Button2)!=DialogResult.OK)return;
            }
            if(undo)Setup.Restore(root);else Setup.Install(root,mode,load);
            UpdateView();
            status.Text=undo?"Previous files restored. Other mods were left in place.":"Installed. Launch Minecraft for Windows to use Custom Buffers.";
            status.ForeColor=green;
        } catch(Exception e) {UpdateView();MessageBox.Show(this,e.Message,"Custom Buffers",MessageBoxButtons.OK,MessageBoxIcon.Warning);}
    }
    protected override void OnPaint(PaintEventArgs e) {
        base.OnPaint(e);
        using(var pen=new Pen(line))e.Graphics.DrawLine(pen,28,expanded?310:256,594,expanded?310:256);
    }
    [DllImport("dwmapi.dll")] static extern int DwmSetWindowAttribute(IntPtr h,int key,ref int value,int size);
    protected override void OnHandleCreated(EventArgs e) {base.OnHandleCreated(e);int yes=1;DwmSetWindowAttribute(Handle,20,ref yes,4);}
    [STAThread] static void Main() {
        bool first;
        using(var gate=new Mutex(true,@"Local\CustomBuffersSetupV6",out first)) {
            if(!first){MessageBox.Show("Custom Buffers Setup is already open.");return;}
            Application.EnableVisualStyles();Application.SetCompatibleTextRenderingDefault(false);
            Application.Run(new Window());
        }
    }
}
