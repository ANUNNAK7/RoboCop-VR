// C# 5 / .NET Framework. Same files, hashes and ownership receipt as
// tools/Install-RCVRStereo.ps1. Called only after explicit UI confirmation.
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
    internal static class Adapter {
        const string ZipHash = "251AD0D1381A241750E036F5918CBF2B5D7EC58EBC608CB2DD09D459D0C81E45";
        const string BinDir = "Game/Binaries/Win64", Mod = "ue4ss/Mods/RCVRStereo", Receipt = Mod + "/RCVR-v2.txt";
        const string Paths = Mod + "/Scripts/rcvr_paths.lua";
        const string Frame = Mod + "/frame.rcvr", Loader = "dwmapi.dll";
        static readonly Encoding Utf8 = new UTF8Encoding(false, true);
        internal static readonly string[] Scripts = { "main.lua", "display.lua", "rig.lua", "family_camera.lua", "stream.lua", "avatar.lua", "grasp.lua", "controls.lua", "equipment_vr.lua","weapon.lua","fire.lua","hud.lua","story_hud.lua","cast_vr.lua","weapon_hud.lua","surface_grip.lua","grip_fingers.lua","rack_vr.lua","cartridge_vr.lua","holster_vr.lua","scanner.lua","action.lua","hands_vr.lua","contact_vr.lua","props_vr.lua","glass_vr.lua","armor_vr.lua","impact_vr.lua","audio_vr.lua","menu_vr.lua","arms.lua","pose.lua","support.lua","motion.lua","palms.lua","prop.lua","sweep.lua","inventory.lua","reload.lua","reload_visual.lua","view_aim.lua","holster.lua","shoulder.lua","gait.lua","armor.lua","impact.lua" };
        static readonly string[] Folders = { "ue4ss", "ue4ss/Mods", "ue4ss/Mods/shared",
            "ue4ss/Mods/shared/UEHelpers", Mod, Mod+"/Scripts", Mod+"/QA" };
        static readonly string[] Conflicts = { "ue4ss", Loader, "UE4SS.dll", "UE4SS-settings.ini", "UE4SS_Signatures",
            "Mods/mods.txt", "xinput1_3.dll", "xinput1_4.dll", "dinput8.dll", "version.dll", "winhttp.dll",
            "winmm.dll", "dxgi.dll", "dsound.dll", "UEVRBackend.dll" };
        static readonly Dictionary<string,string> Vendor = new Dictionary<string,string> {
            { Loader, "21FAFB3E49958E2B16721D57D5C1AF3EFCAAAE6D91A430BB6124A67E80F5FB42" },
            { "ue4ss/UE4SS.dll", "3843D81A8280096B0DE3C750EEBF15507E374C250DC551CBF07E7BE7ACC1E2BA" },
            { "ue4ss/LICENSE", "99E1D8F8B7CB68E8B2313380AE3B0C8115E39DFBC443FCF21FD67AB74CE1D57E" },
            { "ue4ss/Mods/shared/UEHelpers/UEHelpers.lua", "7476F02EEF0C87BFEAB169F2FFE2E704363FAEAAE4BF9F1BDA574B1E34F4A0E9" },
            { "ue4ss/UE4SS-settings.ini", "248F786E8DE85A7C2C9D6BA7B08493485D854C3B16C7D9BF8CAFCB16A469C348" }
        };
        static readonly Dictionary<string,string> Runtime = new Dictionary<string,string> {
            { "ue4ss", @"^(UE4SS([_-][0-9.-]+)?\.log(\.\d+|\.bak)?|imgui\.ini)$" },
            { "ue4ss/cache", @"^([A-Za-z0-9_-][A-Za-z0-9_.-]*\.cache|[a-f0-9]{8,64}(\.(bin|aob|dat))?|(UE4SS|cache|index|aob|signatures|vtable|offsets)[A-Za-z0-9_.-]*\.(bin|aob|dat))$" },
            { "ue4ss/VS", @"^(UE4SS|Output)[A-Za-z0-9_.-]*\.log$" },
            { "ue4ss/Output", @"^UE4SS[A-Za-z0-9_.-]*\.log$" },
            { Mod+"/QA", @"^(pair_[0-9]{1,10}_[LR]\.png|state\.txt|bind\.rcvr)$" }
        };

        static void Require(bool ok, string why) { if (!ok) throw new InvalidOperationException(why); }
        static bool Same(string a, string b) { return String.Equals(a,b,StringComparison.OrdinalIgnoreCase); }
        static bool Inside(string parent, string path) {
            return path.StartsWith(parent+@"\", StringComparison.OrdinalIgnoreCase);
        }
        // Check the components from the drive root down before descending.
        static void CheckPath(string path) {
            string parent=Path.GetDirectoryName(path);
            if (!String.IsNullOrEmpty(parent)) CheckPath(parent);
            try {
                Require((File.GetAttributes(path) & FileAttributes.ReparsePoint)==0,
                    Ui.T("Path contains a link or mount point. ", "Путь проходит через ссылку или точку подключения. ") + path);
            } catch (FileNotFoundException) {} catch (DirectoryNotFoundException) {}
        }
        static string Local(string raw) {
            Require(!String.IsNullOrWhiteSpace(raw) && Regex.IsMatch(raw,@"^[a-zA-Z]:[\\/]") &&
                !raw.Contains("]]") && !Regex.IsMatch(raw.Substring(2),@"[\x00-\x1f:*?""<>|]|[. ]([\\/]|$)"),
                Ui.T("Expected an absolute local path. ", "Нужен абсолютный путь на локальном диске. ") + raw);
            string path=Path.GetFullPath(raw).TrimEnd('\\');
            Require(path.Length>3 && new DriveInfo(path.Substring(0,3)).DriveType!=DriveType.Network,
                Ui.T("Select a folder on a local drive.", "Выберите папку на локальном диске."));
            CheckPath(path);
            return path;
        }
        static string Child(string dir, string name) {
            string path=Path.GetFullPath(Path.Combine(dir,name));
            Require(Inside(dir,path),Ui.T("Path leaves the selected folder. ", "Путь выходит за пределы папки. ") + name);
            CheckPath(path);
            return path;
        }
        static void Closed(string exe) {
            foreach (string name in new[]{exe,exe+"-Win64-Shipping"}) {
                var processes=Process.GetProcessesByName(name);
                foreach (var proc in processes) proc.Dispose();
                Require(processes.Length==0,Ui.T("First close the game ", "Сначала закройте игру ") + exe + ".");
            }
        }
        static void Clean(string bin) {
            foreach (string name in Conflicts) {
                string path=Child(bin,name);
                Require(!File.Exists(path) && !Directory.Exists(path),Ui.T("Existing loader, mod or conflicting file found. ", "Уже есть загрузчик, мод или конфликтующий файл. ") + path);
            }
        }
        static string Hash(Stream stream) {
            using (var sha=SHA256.Create()) return BitConverter.ToString(sha.ComputeHash(stream)).Replace("-","");
        }
        static string Digest(byte[] bytes) { using (var s=new MemoryStream(bytes,false)) return Hash(s); }
        static byte[] PathsFile(string root) {
            return Utf8.GetBytes("return {root=[["+root.Replace('\\','/')+"/"+BinDir+"/"+Mod+"]]}\n");
        }
        static string FileHash(string path) {
            CheckPath(path);
            using (var s=File.OpenRead(path)) return Hash(s);
        }
        static void Verify(string path, string expected) {
            Require(Same(FileHash(path),expected),Ui.T("File changed. Check it before continuing. ", "Файл изменён. Проверьте его перед продолжением. ") + path);
        }
        static void ReadPackage(string dir, Dictionary<string,byte[]> files) {
            using (var stream=File.OpenRead(Child(dir,"UE4SS_v4.0.0.zip"))) {
                Require(Hash(stream)==ZipHash,Ui.T("UE4SS 4.0.0 archive SHA-256 mismatch.", "Не совпадает SHA-256 исходного архива UE4SS 4.0.0."));
                stream.Position=0;
                using (var zip=new ZipArchive(stream,ZipArchiveMode.Read)) foreach (var file in Vendor) {
                    var entry=zip.GetEntry(file.Key);
                    Require(entry!=null,Ui.T("Missing from the archive: ", "В архиве отсутствует ") + file.Key);
                    byte[] data;
                    using (var source=entry.Open()) using (var buffer=new MemoryStream()) {
                        source.CopyTo(buffer); data=buffer.ToArray();
                    }
                    if (file.Key=="ue4ss/UE4SS-settings.ini")
                        data=Utf8.GetBytes(Utf8.GetString(data).Replace("EnableDumping = 1","EnableDumping = 0"));
                    Require(Digest(data)==file.Value,Ui.T("Component SHA-256 mismatch for ", "Не совпадает SHA-256 компонента ") + file.Key);
                    files.Add(file.Key,data);
                }
            }
            foreach (string lua in Scripts) {
                string path=Child(dir,"RCVRStereo/Scripts/"+lua);
                Require(File.Exists(path) && new FileInfo(path).Length<=4194304,Ui.T("Missing or damaged module ", "Не найден или повреждён модуль ") + lua);
                byte[] script=File.ReadAllBytes(path);
                Require(!String.IsNullOrWhiteSpace(Utf8.GetString(script)),Ui.T("Empty module ", "Пустой модуль ") + lua);
                files.Add(Mod+"/Scripts/"+lua,script);
            }
        }
        static void EmptyFolders(string root) {
            var dirs=new List<string>(Folders);
            dirs.AddRange(Runtime.Keys);
            dirs.Sort((a,b)=>b.Length.CompareTo(a.Length));
            foreach (string dir in dirs) {
                string path=Child(root,dir);
                if (Directory.Exists(path) && Directory.GetFileSystemEntries(path).Length==0)
                    Directory.Delete(path,false);
            }
        }
        static void Install(string bin, string exe, Dictionary<string,byte[]> files, Dictionary<string,string> hashes) {
            string stage=Child(bin,".RCVR-stage-"+Guid.NewGuid().ToString("N"));
            Require(!Directory.Exists(stage),Ui.T("Temporary folder already exists.", "Временная папка уже существует."));
            bool published=false;
            try {
                foreach (string folder in Folders) Directory.CreateDirectory(Child(stage,folder));
                foreach (var item in files) {
                    string path=Child(stage,item.Key);
                    using (var s=File.Open(path,FileMode.CreateNew,FileAccess.Write,FileShare.None))
                        s.Write(item.Value,0,item.Value.Length);
                    Verify(path,hashes[item.Key]);
                }
                Closed(exe);
                Clean(bin);
                Directory.Move(Child(stage,"ue4ss"),Child(bin,"ue4ss"));
                published=true;
                Closed(exe);
                File.Move(Child(stage,Loader),Child(bin,Loader));
            } catch {
                foreach (var item in hashes) {
                    string path=Child(published && item.Key!=Loader ? bin : stage,item.Key);
                    if (File.Exists(path) && Same(FileHash(path),item.Value)) File.Delete(path);
                }
                if (published) EmptyFolders(bin);
                EmptyFolders(stage);
                throw;
            } finally {
                CheckPath(stage);
                if (Directory.Exists(stage) && Directory.GetFileSystemEntries(stage).Length==0)
                    Directory.Delete(stage,false);
            }
        }
        static bool Header(string path, int length, string magic) {
            return new FileInfo(path).Length==length && Encoding.ASCII.GetString(File.ReadAllBytes(path),0,4)==magic;
        }
        static void AddRuntime(string bin, Dictionary<string,string> owned) {
            foreach (var rule in Runtime) {
                string dir=Child(bin,rule.Key);
                if (!Directory.Exists(dir)) continue;
                foreach (string path in Directory.GetFiles(dir)) {
                    string name=Path.GetFileName(path);
                    if (!Regex.IsMatch(name,rule.Value,RegexOptions.IgnoreCase|RegexOptions.CultureInvariant)) continue;
                    CheckPath(path);
                    if (Same(name,"state.txt") && (new FileInfo(path).Length>64 ||
                        !Regex.IsMatch(File.ReadAllText(path),@"^\d{1,10} (MONO(?: VRP?| MOVIE| POPUP| TABS| CUT| DIALOG)?|STEREO(?: DIALOG| CUT| ACTION| (?:DASH|MELEE|SHIELD|INVENTORY|WAVE|SKILLS|TIME|FIREMODE|HEAL|NIGHT) [0-9]{1,10})?|ERROR)\r?\n?$"))) continue;
                    if (Same(name,"bind.rcvr") && !Header(path,328,"BND2")) continue;
                    owned.Add(rule.Key+"/"+name,FileHash(path));
                }
            }
        }
        static Dictionary<string,string> Owned(string root, string bin, string key, Dictionary<string,string> pins) {
            string path=Child(bin,Receipt);
            string error=Ui.T("Could not verify that these files belong to RCVR.", "Не удалось подтвердить, что файлы принадлежат RCVR.");
            Require(File.Exists(path) && new FileInfo(path).Length<=32768,error);
            byte[] receipt=File.ReadAllBytes(path);
            var json=new JavaScriptSerializer {MaxJsonLength=32768,RecursionLimit=6};
            Dictionary<string,object> data;
            try { data=json.DeserializeObject(Utf8.GetString(receipt).TrimStart('\uFEFF')) as Dictionary<string,object>; }
            catch (ArgumentException) { throw new InvalidDataException(error); }
            Require(data!=null && data.ContainsKey("owner") && data.ContainsKey("game") && data.ContainsKey("root") &&
                data.ContainsKey("archive") && data.ContainsKey("files") && data["owner"] as string=="RCVR-Stereo-v2" &&
                Same(data["game"] as string,key) && Same(data["root"] as string,root) &&
                Same(data["archive"] as string,ZipHash),error);
            // Steam and the caller can spell the same Windows path with different case.
            // Recreate the pinned bytes with the original spelling, never use it for I/O.
            pins[Paths]=Digest(PathsFile((string)data["root"]));
            var files=data["files"] as Dictionary<string,object>;
            var expected=new List<string>(pins.Keys);
            foreach (string lua in Scripts) expected.Add(Mod+"/Scripts/"+lua);
            // Releases through 0.9.8 did not ship the viewport camera.
            string family=Mod+"/Scripts/family_camera.lua";
            if(files!=null&&!files.ContainsKey(family)&&!File.Exists(Child(bin,family)))expected.Remove(family);
            Require(files!=null && files.Count==expected.Count,error);
            var owned=new Dictionary<string,string>();
            owned.Add(Receipt,Digest(receipt));
            // The on-disk manifest never supplies paths to copy or remove.
            foreach (string name in expected) {
                string hash=files.ContainsKey(name) ? files[name] as string : null;
                Require(hash!=null && Regex.IsMatch(hash,@"\A[0-9A-Fa-f]{64}\z") &&
                    (!pins.ContainsKey(name) || Same(hash,pins[name])),error+" "+name);
                string file=Child(bin,name);
                if (name==Frame) Require(Header(file,512,"RCV2"),Ui.T("Damaged stereo frame channel.", "Повреждён канал стереокадров."));
                string actual=FileHash(file);
                Require(name==Frame || Same(actual,hash),Ui.T("File changed. Installation kept intact. ", "Файл изменён, установка сохранена. ") + file);
                owned.Add(name,actual);
            }
            AddRuntime(bin,owned);
            return owned;
        }
        static void Remove(string bin, string exe, string backup, Dictionary<string,string> owned) {
            Require(!Directory.Exists(backup),Ui.T("Backup folder already exists.", "Резервная папка уже существует."));
            foreach (var item in owned) {
                string to=Child(backup,item.Key);
                Directory.CreateDirectory(Path.GetDirectoryName(to));
                CheckPath(to);
                File.Copy(Child(bin,item.Key),to,false);
                Verify(to,item.Value);
            }
            var order=new List<string>(owned.Keys);
            order.Remove(Loader); order.Remove(Receipt); order.Insert(0,Loader); order.Add(Receipt);
            foreach (string name in order) Verify(Child(bin,name),owned[name]);
            Closed(exe);
            foreach (string name in order) {
                string from=Child(bin,name);
                Verify(from,owned[name]);
                File.Delete(from);
            }
            EmptyFolders(bin);
        }

        internal static void Change(string key, string shipping, string packageDir, string backupRoot, bool remove) {
            Require(key=="rc" || key=="ub",Ui.T("Unknown game version.", "Неизвестная версия игры."));
            string exe=key=="rc" ? "RoboCop" : "RoboCopUnfinishedBusiness";
            string end=@"\Game\Binaries\Win64\"+exe+"-Win64-Shipping.exe";
            string path=Local(shipping);
            Require(path.EndsWith(end,StringComparison.OrdinalIgnoreCase) && File.Exists(path),
                Ui.T("Expected Steam executable not found for ", "Не найден ожидаемый исполняемый файл Steam для ")+exe+".");
            string root=Local(path.Substring(0,path.Length-end.Length));
            Require(File.Exists(Child(root,exe+".exe")),Ui.T("Missing from the game folder: ", "В корне игры нет файла ")+exe+".exe.");
            string bin=Child(root,BinDir);
            Closed(exe);
            var files=new Dictionary<string,byte[]>();
            var channel=new byte[512];
            Encoding.ASCII.GetBytes("RCV2").CopyTo(channel,0);
            files.Add(Frame,channel);
            files.Add("ue4ss/Mods/mods.txt",Utf8.GetBytes("RCVRStereo : 1\n"));
            files.Add(Paths,PathsFile(root));
            var hashes=new Dictionary<string,string>(Vendor);
            foreach (var item in files) hashes.Add(item.Key,Digest(item.Value));
            if (remove) {
                string parent=Local(backupRoot);
                Require(!Same(root,parent) && !Inside(root,parent),Ui.T("The backup folder must be outside the game.", "Резервная папка должна находиться за пределами игры."));
                Remove(bin,exe,Child(parent,"RCVR-"+key+"-"+Guid.NewGuid().ToString("N")),Owned(root,bin,key,hashes));
                return;
            }
            Clean(bin);
            ReadPackage(Local(packageDir),files);
            foreach (string lua in Scripts) {
                string name=Mod+"/Scripts/"+lua;
                hashes.Add(name,Digest(files[name]));
            }
            var manifest=new {owner="RCVR-Stereo-v2",game=key,root=root,archive=ZipHash,files=hashes};
            files.Add(Receipt,Utf8.GetBytes(new JavaScriptSerializer().Serialize(manifest)));
            hashes.Add(Receipt,Digest(files[Receipt]));
            Install(bin,exe,files,hashes);
        }
    }
}
