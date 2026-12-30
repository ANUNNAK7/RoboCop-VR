// Optional, per-game ReShade add-on. Never execute the setup package or
// alter a system layer. The base adapter owns a completely separate receipt.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Web.Script.Serialization;

namespace RCVR {
    internal static class DirectInstall {
        internal const string Setup = "ReShade_Setup_6.9.1_Addon.exe";
        const string SetupHash = "BBC176D567B1C4F68B91F1362FB24F3F607104A494F431D99427C2D819551F5A";
        const string LoaderHash = "DF86E94E6ED75C8CC19866A33064CA6467E6122F8BCDB595F8D234241540852B";
        const string Addon = "RCVR.addon64", Loader = "dxgi.dll", Ini = "ReShade.ini";
        const string Owner = "RCVR-Direct-v1", Receipt = Owner+".txt";
        const string Mod = "ue4ss/Mods/RCVRStereo/";
        static readonly Encoding Utf8 = new UTF8Encoding(false,true);

        // These are lightweight UI hints. Change revalidates paths and content.
        internal static bool Present(string shipping) {
            return !String.IsNullOrEmpty(shipping) && File.Exists(Path.Combine(Path.GetDirectoryName(shipping),Receipt));
        }
        internal static bool Available(string packageDir) {
            return !String.IsNullOrEmpty(packageDir) && File.Exists(Path.Combine(packageDir,Setup))
                && File.Exists(Path.Combine(packageDir,Addon));
        }

        static void Require(bool ok,string why) { if (!ok) throw new InvalidOperationException(why); }
        static bool Same(string a,string b) { return String.Equals(a,b,StringComparison.OrdinalIgnoreCase); }
        static void CheckPath(string path) {
            string parent=Path.GetDirectoryName(path);
            if (!String.IsNullOrEmpty(parent)) CheckPath(parent);
            try {
                Require((File.GetAttributes(path)&FileAttributes.ReparsePoint)==0,Ui.T("Path contains a link. ", "Путь содержит ссылку. ")+path);
            } catch (FileNotFoundException) {} catch (DirectoryNotFoundException) {}
        }
        static string Local(string raw) {
            Require(!String.IsNullOrWhiteSpace(raw) && Regex.IsMatch(raw,@"^[a-zA-Z]:[\\/]")
                && !Regex.IsMatch(raw.Substring(2),@"[\x00-\x1f:*?""<>|]|[. ]([\\/]|$)"),
                Ui.T("Enter an absolute path on a local drive.", "Укажите абсолютный путь на локальном диске."));
            string path=Path.GetFullPath(raw).TrimEnd('\\');
            Require(path.Length>3 && new DriveInfo(path.Substring(0,3)).DriveType!=DriveType.Network,
                Ui.T("A local folder is required.", "Требуется локальная папка."));
            CheckPath(path);
            return path;
        }
        static string Child(string dir,string name) {
            string path=Path.GetFullPath(Path.Combine(dir,name));
            Require(path.StartsWith(dir+@"\",StringComparison.OrdinalIgnoreCase),Ui.T("Invalid file name.", "Недопустимое имя файла."));
            CheckPath(path);
            return path;
        }
        static void Closed(string exe) {
            foreach (string name in new[]{exe,exe+"-Win64-Shipping"}) {
                var processes=Process.GetProcessesByName(name);
                foreach (var proc in processes) proc.Dispose();
                Require(processes.Length==0,Ui.T("First close the game ", "Сначала закройте игру ")+exe+".");
            }
        }
        static string Hash(Stream stream) {
            using (var sha=SHA256.Create()) return BitConverter.ToString(sha.ComputeHash(stream)).Replace("-","");
        }
        static string Hash(byte[] bytes) { using (var stream=new MemoryStream(bytes,false)) return Hash(stream); }
        static string Hash(string path) {
            CheckPath(path);
            using (var file=File.OpenRead(path)) return Hash(file);
        }
        static byte[] Read(string path,int maxLength) {
            CheckPath(path);
            Require(File.Exists(path) && new FileInfo(path).Length<=maxLength,Ui.T("Missing or damaged file ", "Отсутствует или повреждён файл ")+path);
            return File.ReadAllBytes(path);
        }
        static void Verify(string path,string expected) {
            Require(File.Exists(path) && Same(Hash(path),expected),Ui.T("Missing or modified file. ", "Файл отсутствует или изменён. ")+path);
        }
        static string PinnedAddon() {
            using (var s=typeof(DirectInstall).Assembly.GetManifestResourceStream("DirectSHA256")) {
                Require(s!=null && s.Length==64,Ui.T("The launcher has no hash for the Direct module.", "В лаунчере отсутствует хеш модуля Direct."));
                using (var reader=new StreamReader(s,Encoding.ASCII)) return reader.ReadToEnd();
            }
        }
        static byte[] ReadLoader(string package) {
            var bytes=Read(Child(package,Setup),4426008);
            Require(Hash(bytes)==SetupHash,Ui.T("Place the original ", "Нужен оригинальный установщик ")+Setup+Ui.T(" next to the launcher.", " рядом с лаунчером."));
            // The first PK signature is padding. Resolve the real start from
            // the central directory offsets, excluding Authenticode data.
            const int eocd=4418022;
            int start=eocd-BitConverter.ToInt32(bytes,eocd+12)-BitConverter.ToInt32(bytes,eocd+16);
            Require(start==156160 && BitConverter.ToUInt32(bytes,eocd)==0x06054B50,Ui.T("Invalid ReShade ZIP structure.", "Ошибка структуры ZIP ReShade."));
            using (var payload=new MemoryStream(bytes,start,eocd+22-start,false))
            using (var zip=new ZipArchive(payload,ZipArchiveMode.Read)) {
                var entry=zip.GetEntry("ReShade64.dll");
                Require(entry!=null && entry.Length==5757440,Ui.T("ReShade64.dll not found.", "Не найден компонент ReShade64.dll."));
                using (var source=entry.Open()) using (var output=new MemoryStream()) {
                    source.CopyTo(output);
                    var loader=output.ToArray();
                    Require(Hash(loader)==LoaderHash,Ui.T("ReShade64.dll hash mismatch.", "Не совпадает хеш ReShade64.dll."));
                    return loader;
                }
            }
        }
        static Dictionary<string,object> Manifest(string path,string owner,string root,string key) {
            var json=new JavaScriptSerializer {MaxJsonLength=32768,RecursionLimit=6};
            var text=Utf8.GetString(Read(path,32768)).TrimStart('\uFEFF');
            var data=json.DeserializeObject(text) as Dictionary<string,object>;
            Require(data!=null && data.ContainsKey("owner") && data["owner"] as string==owner &&
                data.ContainsKey("root") && Same(data["root"] as string,root) &&
                data.ContainsKey("game") && Same(data["game"] as string,key),Ui.T("Could not verify installation of ", "Не удалось подтвердить установку ")+owner+".");
            return data;
        }
        static void AdapterReady(string root,string bin,string key) {
            var data=Manifest(Child(bin,Mod+"RCVR-v2.txt"),"RCVR-Stereo-v2",root,key);
            var files=data.ContainsKey("files") ? data["files"] as Dictionary<string,object> : null;
            Verify(Child(bin,"dwmapi.dll"),"21FAFB3E49958E2B16721D57D5C1AF3EFCAAAE6D91A430BB6124A67E80F5FB42");
            Verify(Child(bin,"ue4ss/UE4SS.dll"),"3843D81A8280096B0DE3C750EEBF15507E374C250DC551CBF07E7BE7ACC1E2BA");
            foreach (var module in new[]{"main","rig","stream","display","controls","avatar","grasp","equipment_vr","weapon","fire","hud","holster_vr","scanner","action","arms","pose","support","motion","prop","sweep","inventory","reload","reload_visual","view_aim","holster","shoulder","gait","rcvr_paths"}) {
                string name=Mod+"Scripts/"+module+".lua";
                Require(files!=null && files.ContainsKey(name),Ui.T("Install the latest base adapter first.", "Сначала установите актуальный базовый адаптер."));
                Verify(Child(bin,name),files[name] as string);
            }
            byte[] frame=Read(Child(bin,Mod+"frame.rcvr"),512);
            Require(frame.Length==512 && Encoding.ASCII.GetString(frame,0,4)=="RCV2",Ui.T("Damaged camera channel.", "Повреждён канал камер."));
        }
        static void Clean(string bin) {
            foreach (var path in Directory.GetFileSystemEntries(bin)) {
                string name=Path.GetFileName(path);
                Require(!name.StartsWith("ReShade",StringComparison.OrdinalIgnoreCase)
                    && name.IndexOf(".addon",StringComparison.OrdinalIgnoreCase)<0
                    && !Same(name,Loader) && !Same(name,Receipt) && !Same(name,"dxgi.ini") && !Same(name,"dxgi.log"),
                    Ui.T("Graphics mod or conflicting file found. ", "Уже установлен графический мод или найден конфликтующий файл. ")+name);
            }
        }
        static string Stage(string bin) {
            string stage=Child(bin,".RCVR-direct-"+Guid.NewGuid().ToString("N"));
            Require(!Directory.Exists(stage),Ui.T("Temporary folder already exists.", "Временная папка уже существует."));
            Directory.CreateDirectory(stage);
            CheckPath(stage);
            return stage;
        }
        static void Finish(string stage) {
            CheckPath(stage);
            if (Directory.Exists(stage) && Directory.GetFileSystemEntries(stage).Length==0)
                Directory.Delete(stage,false);
        }
        static void Install(string root,string bin,string exe,string key,string package) {
            Clean(bin);
            AdapterReady(root,bin,key);
            byte[] addon=Read(Child(package,Addon),16777216);
            string hash=PinnedAddon();
            Require(Hash(addon)==hash,Ui.T("RCVR.addon64 does not match the launcher build.", "Модуль RCVR.addon64 не соответствует сборке лаунчера."));
            string id=Guid.NewGuid().ToString("N");
            var manifest=new {owner=Owner,root=root,game=key,archive=SetupHash,addon=hash,install=id};
            var ini="[GENERAL]\r\nNoDebugInfo=1\r\nPerformanceMode=1\r\n"+
                    "[INPUT]\r\nKeyOverlay=0,0,0,0\r\nKeyScreenshot=0,0,0,0\r\n"+
                    "[OVERLAY]\r\nShowFPS=0\r\nTutorialProgress=4\r\n"+
                    "[RCVR]\r\nDirect=1\r\nInstall="+id+"\r\n";
            var files=new Dictionary<string,byte[]> {
                {Receipt,Utf8.GetBytes(new JavaScriptSerializer().Serialize(manifest))},
                {Ini,Utf8.GetBytes(ini)}, {Addon,addon}, {Loader,ReadLoader(package)}
            };
            var stage=Stage(bin);
            var written=new Dictionary<string,string>();
            try {
                foreach (var item in files) {
                    var path=Child(stage,item.Key);
                    using (var stream=File.Open(path,FileMode.CreateNew,FileAccess.Write,FileShare.None))
                        stream.Write(item.Value,0,item.Value.Length);
                    written.Add(item.Key,path);
                    Verify(path,Hash(item.Value));
                }
                Clean(bin);
                foreach (var name in new[]{Receipt,Ini,Addon,Loader}) {
                    Closed(exe);
                    var path=Child(bin,name);
                    File.Move(written[name],path);
                    written[name]=path;
                }
            } catch {
                foreach (var item in written)
                    if (File.Exists(item.Value) && Hash(item.Value)==Hash(files[item.Key])) File.Delete(item.Value);
                throw;
            } finally { Finish(stage); }
        }
        static bool OurIni(string path,string id) {
            if (!File.Exists(path) || new FileInfo(path).Length>1048576) return false;
            bool section=false,active=false,install=false;
            foreach (var raw in File.ReadLines(path)) {
                string line=raw.Trim();
                if (line.StartsWith("[")) section=Same(line,"[RCVR]");
                if (!section) continue;
                if (Same(line,"Direct=1")) active=true;
                if (Same(line,"Install="+id)) install=true;
            }
            return active && install;
        }
        static bool OurLog(string path,string bin,string ship) {
            if (!File.Exists(path)) return false;
            var bytes=new byte[4096];
            using (var stream=File.OpenRead(path)) {
                var prefix=Encoding.UTF8.GetString(bytes,0,stream.Read(bytes,0,bytes.Length));
                return prefix.Contains("Initializing crosire's ReShade version '6.9.1") &&
                    prefix.IndexOf("(64-bit) loaded from '"+Path.Combine(bin,Loader)+"' into '"+ship+"'",
                        StringComparison.OrdinalIgnoreCase)>=0;
            }
        }
        static void Remove(string root,string bin,string exe,string ship,string key,string parent) {
            Require(!Same(root,parent) && !parent.StartsWith(root+@"\",StringComparison.OrdinalIgnoreCase),
                Ui.T("The backup folder must be outside the game.", "Резервная папка должна находиться за пределами игры."));
            string receipt=Child(bin,Receipt);
            var data=Manifest(receipt,Owner,root,key);
            string id=data.ContainsKey("install") ? data["install"] as string : null;
            string addon=data.ContainsKey("addon") ? data["addon"] as string : null;
            Require(id!=null && Regex.IsMatch(id,@"\A[a-f0-9]{32}\z") &&
                addon!=null && Regex.IsMatch(addon,@"\A[A-F0-9]{64}\z")
                && data.ContainsKey("archive") && data["archive"] as string==SetupHash,
                Ui.T("Could not verify the origin of the Direct files.", "Не удалось подтвердить происхождение файлов Direct."));
            // File paths never come from the receipt. Keep unfamiliar logs,
            // presets and replaced settings in place.
            var hashes=new Dictionary<string,string> {{Loader,LoaderHash},{Addon,addon},{Receipt,Hash(receipt)}};
            var names=new List<string> {Loader,Addon};
            string ini=Child(bin,Ini);
            if (OurIni(ini,id)) { names.Add(Ini); hashes.Add(Ini,Hash(ini)); }
            for (int i=0;i<=10;i++) {
                string name="ReShade.log"+(i==0?"":i.ToString());
                string log=Child(bin,name);
                if (OurLog(log,bin,ship)) { names.Add(name); hashes.Add(name,Hash(log)); }
            }
            names.Add(Receipt);
            foreach (var name in names) Verify(Child(bin,name),hashes[name]);
            string backup=Child(parent,"Direct-"+key+"-"+Guid.NewGuid().ToString("N"));
            Require(!Directory.Exists(backup),Ui.T("Backup folder already exists.", "Резервная папка уже существует."));
            Directory.CreateDirectory(backup);
            foreach (var name in names) {
                var copy=Child(backup,name);
                File.Copy(Child(bin,name),copy,false);
                Verify(copy,hashes[name]);
            }
            // Move to same-volume staging first. A locked file must not
            // leave half the add-on installed. Deactivate the loader first.
            string stage=Stage(bin);
            var moved=new List<string>();
            try {
                Closed(exe);
                foreach (var name in names) {
                    var path=Child(bin,name);
                    Verify(path,hashes[name]);
                    File.Move(path,Child(stage,name));
                    moved.Add(name);
                }
            } catch {
                moved.Reverse();
                foreach (var name in moved) File.Move(Child(stage,name),Child(bin,name));
                Finish(stage);
                throw;
            }
            foreach (var name in moved) {
                string path=Child(stage,name);
                Verify(path,hashes[name]);
                File.Delete(path);
            }
            Finish(stage);
        }
        internal static void Change(string key,string shipping,string packageDir,string backupRoot,bool remove) {
            Require(key=="rc" || key=="ub",Ui.T("Unknown game version.", "Неизвестная версия игры."));
            string exe=key=="rc"?"RoboCop":"RoboCopUnfinishedBusiness";
            string suffix=@"\Game\Binaries\Win64\"+exe+"-Win64-Shipping.exe";
            string path=Local(shipping);
            Require(path.EndsWith(suffix,StringComparison.OrdinalIgnoreCase) && File.Exists(path),
                Ui.T("Expected Steam executable not found for ", "Не найден ожидаемый исполняемый файл Steam для ")+exe+".");
            string root=Local(path.Substring(0,path.Length-suffix.Length));
            Require(File.Exists(Child(root,exe+".exe")),Ui.T("Missing from the game folder: ", "В корне игры нет файла ")+exe+".exe.");
            string bin=Child(root,"Game/Binaries/Win64");
            Closed(exe);
            if (remove) Remove(root,bin,exe,path,key,Local(backupRoot));
            else Install(root,bin,exe,key,Local(packageDir));
        }
    }
}
