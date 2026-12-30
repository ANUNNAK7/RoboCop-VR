// RCVR Native • Windows x64, C# 5, .NET Framework. Adapter changes require explicit confirmation.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Globalization;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Windows.Forms;
using Microsoft.Win32;

[assembly: System.Reflection.AssemblyTitle("RCVR Native")]
[assembly: System.Reflection.AssemblyVersion("0.9.22.0")]
[assembly: System.Reflection.AssemblyFileVersion("0.9.22.0")]

namespace RCVR {
    // The launcher language is independent of the games and of wire formats.
    internal static class Ui {
        internal static bool Russian { get; private set; }
        internal static string T(string en, string ru) { return Russian ? ru : en; }
        internal static CultureInfo NumberFormat {
            get { return Russian ? CultureInfo.GetCultureInfo("ru-RU") : CultureInfo.InvariantCulture; }
        }
        static string FileName(string settings) {
            return settings == null ? null : Path.Combine(settings,"launcher-language.txt");
        }
        internal static void Load(string settings) { Russian = Preference.Read(FileName(settings)) == "1"; }
        internal static bool Choose(string settings, bool russian) {
            Russian = russian;
            return Preference.Save(FileName(settings),russian ? 1 : 0);
        }
    }

    internal sealed class Game {
        [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
        [DllImport("user32.dll")] static extern bool SetForegroundWindow(IntPtr window);
        [DllImport("user32.dll")] static extern bool IsIconic(IntPtr window);
        [DllImport("user32.dll")] static extern bool ShowWindowAsync(IntPtr window, int command);
        [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr window, out int pid);
        [DllImport("user32.dll",CharSet=CharSet.Unicode)] static extern int GetClassName(IntPtr window, StringBuilder name, int length);
        // A failed headset handshake can leave a cold Steam launch pending.
        // Keep this small, UI-thread-only guard across refreshes and retries.
        static readonly Dictionary<string,Stopwatch> pending =
            new Dictionary<string,Stopwatch>(StringComparer.OrdinalIgnoreCase);
        internal readonly string Id, Key, Name, Binary;
        internal string FileName, Manifest, SteamExe;
        internal Game(string id, string key, string name, string binary) {
            Id = id; Key = key; Name = name; Binary = binary;
        }
        internal bool Installed { get { return FileName != null; } }
        internal string Uri { get { return "steam://rungameid/" + Id; } }
        internal static string AdapterHint { get { return Ui.T("Install the adapter for this game to enable stereo.", "Для двух камер установите адаптер этой игры."); } }
        internal static string FamilyRestart { get { return Ui.T("Close the game and reopen it from the launcher. Stereo mode is set at startup.", "Закройте игру и запустите её заново из лаунчера. Режим стерео задаётся при запуске."); } }
        internal static string FamilyDirect { get { return Ui.T("Family mode requires Direct and the latest game adapter.", "Для общей сцены установите Direct и актуальный адаптер этой игры."); } }
        internal static string FamilySteam { get { return Ui.T("Family mode requires Steam.exe. Open Steam and refresh.", "Для общей сцены нужен Steam.exe. Откройте Steam и обновите список."); } }
        internal bool HasAdapter { get { return AdapterPresent(FileName, File.Exists); } }
        internal bool HasDirect {
            get {
                if (!DirectInstall.Present(FileName)) return false;
                string dir = Path.GetDirectoryName(FileName);
                return File.Exists(Path.Combine(dir,"RCVR.addon64")) && File.Exists(Path.Combine(dir,"dxgi.dll"));
            }
        }
        // Compare every distributed Lua module, including ones predating Direct's
        // receipt checks. rcvr_paths.lua is generated per installation.
        static string ScriptHash(SHA256 sha, string dir, string module) {
            string path = Path.Combine(dir, module);
            if ((File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
                throw new InvalidDataException(Ui.T("Expected a module but found a link at ", "Ссылка вместо модуля ") + module);
            using (var stream = File.OpenRead(path)) {
                if (stream.Length == 0 || stream.Length > 4194304) throw new InvalidDataException(module);
                if (module == "main.lua") {
                    string version = typeof(Game).Assembly.GetName().Version.ToString(3);
                    using (var reader = new StreamReader(stream, Encoding.UTF8, true, 4096, true))
                        if (!reader.ReadToEnd().Contains("\"READY " + version + "\""))
                            throw new InvalidDataException(Ui.T("Adapter version mismatch.", "Другая версия адаптера."));
                    stream.Position = 0;
                }
                return Convert.ToBase64String(sha.ComputeHash(stream));
            }
        }
        bool SameScripts(string package) {
            string installed = Path.Combine(Path.GetDirectoryName(FileName), @"ue4ss\Mods\RCVRStereo\Scripts");
            string supplied = Path.Combine(package, @"RCVRStereo\Scripts");
            try {
                using (var sha = SHA256.Create()) {
                    foreach (string module in Adapter.Scripts)
                        if (ScriptHash(sha, supplied, module) != ScriptHash(sha, installed, module)) return false;
                }
                return true;
            } catch (IOException) { } catch (UnauthorizedAccessException) { }
              catch (InvalidDataException) { } catch (CryptographicException) { }
            return false;
        }
        internal enum Setup { Install, InstallBoth, AddDirect, Remove, RemoveBoth, Reinstall }
        internal Setup PlanSetup(string package) {
            bool available = DirectInstall.Available(package);
            if (!HasAdapter) return available ? Setup.InstallBoth : Setup.Install;
            if (DirectInstall.Present(FileName)) return Setup.RemoveBoth;
            if (!available) return Setup.Remove;
            return SameScripts(package) ? Setup.AddDirect : Setup.Reinstall;
        }
        internal static bool AdapterPresent(string shipping, Func<string,bool> exists) {
            if (String.IsNullOrEmpty(shipping) || !exists(shipping)) return false;
            string win64 = Path.GetDirectoryName(shipping);
            string adapter = Path.Combine(win64, @"ue4ss\Mods\RCVRStereo");
            foreach (var script in Adapter.Scripts)
                if (!exists(Path.Combine(adapter, "Scripts",script))) return false;
            return exists(Path.Combine(win64, "DWMAPI.dll")) &&
                exists(Path.Combine(win64, @"ue4ss\UE4SS.dll")) &&
                exists(Path.Combine(adapter, "RCVR-v2.txt")) &&
                exists(Path.Combine(adapter, @"Scripts\main.lua")) &&
                exists(Path.Combine(adapter, @"Scripts\rig.lua")) &&
                exists(Path.Combine(adapter, @"Scripts\display.lua")) &&
                exists(Path.Combine(adapter, @"Scripts\stream.lua")) &&
                exists(Path.Combine(adapter, @"Scripts\avatar.lua")) &&
                exists(Path.Combine(adapter, @"Scripts\grasp.lua")) &&
                exists(Path.Combine(adapter, @"Scripts\controls.lua")) &&
                exists(Path.Combine(adapter, @"Scripts\rcvr_paths.lua")) &&
                exists(Path.Combine(adapter, "frame.rcvr"));
        }

        internal bool Running() {
            // Only inspect the configured Steam title, including its initial bootstrap executable.
            if (!Installed) return false;
            string root = Path.GetFullPath(Path.Combine(Path.GetDirectoryName(FileName), @"..\..\.."));
            string bootstrap = Path.Combine(root, Binary.Replace("-Win64-Shipping", ""));
            foreach (string exe in new string[] { FileName, bootstrap }) {
                Process[] candidates = Process.GetProcessesByName(Path.GetFileNameWithoutExtension(exe));
                try {
                    foreach (Process proc in candidates) {
                        try {
                            if (String.Equals(proc.MainModule.FileName, exe, StringComparison.OrdinalIgnoreCase))
                                return true;
                        } catch (InvalidOperationException) { /* process exited during enumeration */ }
                        catch (System.ComponentModel.Win32Exception) {
                            if (!proc.HasExited) return true; // do not relaunch an inaccessible instance
                        }
                    }
                } finally { foreach (Process proc in candidates) proc.Dispose(); }
            }
            return false;
        }
        internal bool DispatchOnce(bool running, Action dispatch) {
            if (running) { pending.Remove(FileName); return false; }
            Stopwatch recent;
            if (pending.TryGetValue(FileName,out recent) && recent.Elapsed.TotalSeconds < 60) return false;
            dispatch();
            pending[FileName] = Stopwatch.StartNew();
            return true;
        }
        internal bool DispatchPending {
            get {
                Stopwatch timer;
                return Installed && pending.TryGetValue(FileName,out timer) && timer.Elapsed.TotalSeconds<60;
            }
        }
        internal void Seen() { if (Installed) pending.Remove(FileName); }
        internal ProcessStartInfo SteamStartInfo(bool stereo, bool family, bool hasExe) {
            if (family && (!stereo || !hasExe)) throw new InvalidOperationException(FamilySteam);
            if (!stereo || !hasExe) return new ProcessStartInfo(Uri) { UseShellExecute = true };
            string args = "-applaunch " + Id + " -windowed -noborder" + (family ? " -emulatestereo" : "");
            var start = new ProcessStartInfo(SteamExe, args) { UseShellExecute = false };
            GraphicsPreferences.ClearFlags(start);
            return start;
        }
        internal bool OpenSteam(bool stereo = false, bool family = false) {
            if (!File.Exists(FileName)) throw new FileNotFoundException(Ui.T("Game not found. Refresh the list.", "Игра не найдена. Обновите список."));
            if (stereo && !HasAdapter) throw new FileNotFoundException(AdapterHint);
            if (family && (!HasDirect || !SameScripts(AppDomain.CurrentDomain.BaseDirectory)))
                throw new InvalidOperationException(FamilyDirect);
            // A borderless window keeps the game's viewport available when
            // Virtual Desktop changes focus. Do not edit the game's INI file.
            var start = SteamStartInfo(stereo, family, File.Exists(SteamExe));
            return DispatchOnce(Running(),delegate { using (Process shell = Process.Start(start)) { } });
        }
        // Probe only during startup. The Steam bootstrapper, splash and
        // unrelated windows must never receive focus or a restore request.
        internal bool FindGameWindow(IntPtr launcher) {
            var candidates = Process.GetProcessesByName(Path.GetFileNameWithoutExtension(FileName));
            try {
                foreach (var proc in candidates) {
                    try {
                        IntPtr w = proc.MainWindowHandle;
                        if (w == IntPtr.Zero ||
                            !String.Equals(proc.MainModule.FileName,FileName,StringComparison.OrdinalIgnoreCase)) continue;
                        var name = new StringBuilder(96);
                        int owner;
                        if (GetClassName(w,name,name.Capacity)==0 || name.ToString()!="UnrealWindow" ||
                            GetWindowThreadProcessId(w,out owner)==0 || owner!=proc.Id) continue;
                        pending.Remove(FileName);
                        // Respect Alt+Tab. Do not steal focus from another app.
                        if (GetForegroundWindow()==launcher) {
                            if (IsIconic(w)) ShowWindowAsync(w,9); // SW_RESTORE
                            SetForegroundWindow(w);
                        }
                        return true;
                    } catch (InvalidOperationException) { }
                      catch (System.ComponentModel.Win32Exception) { }
                }
            } finally { foreach (var proc in candidates) proc.Dispose(); }
            return false;
        }
    }

    internal sealed class Inventory {
        internal readonly Game[] Games = {
            new Game("1681430", "rc", "Rogue City", "RoboCop-Win64-Shipping.exe"),
            new Game("3527760", "ub", "Unfinished Business", "RoboCopUnfinishedBusiness-Win64-Shipping.exe")
        };
        internal readonly string Host = Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "RCVR-Host.exe");
        internal string Runtime, RuntimeName, Loader;
        readonly List<string> roots = new List<string>();
        static readonly Regex Vdf = new Regex(
            @"(?m)^[ \t]*""(?<key>[^""\r\n]+)""[ \t]+""(?<val>(?:\\.|[^""\\\r\n])*)""");
        internal static IEnumerable<KeyValuePair<string,string>> Pairs(string content) {
            foreach (Match m in Vdf.Matches(content)) {
                string v = m.Groups["val"].Value.Replace(@"\\", @"\").Replace("\\\"", "\"");
                yield return new KeyValuePair<string,string>(m.Groups["key"].Value, v);
            }
        }
        static string Read(string path) {
            try { if (File.Exists(path)) return File.ReadAllText(path, Encoding.UTF8); }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { }
            return "";
        }
        static string Value(string key, string name) {
            try { return Registry.GetValue(key, name, null) as string; }
            catch (UnauthorizedAccessException) { return null; }
            catch (System.Security.SecurityException) { return null; }
            catch (IOException) { return null; }
        }
        void AddRoot(string path) {
            if (String.IsNullOrWhiteSpace(path) || !Regex.IsMatch(path, @"^[a-zA-Z]:[\\/]")) return;
            try {
                string full = Path.GetFullPath(path).TrimEnd('\\') + "\\";
                if (!roots.Exists(r => String.Equals(r, full, StringComparison.OrdinalIgnoreCase)))
                    roots.Add(full);
            } catch (ArgumentException) { }
            catch (NotSupportedException) { }
            catch (PathTooLongException) { }
        }
        internal static string InstallDirectory(string content, string gameId) {
            string id = null, folder = null;
            foreach (var pair in Pairs(content)) {
                if (pair.Key == "appid" && id == null) id = pair.Value;
                if (pair.Key == "installdir" && folder == null) folder = pair.Value;
            }
            if (id != gameId || String.IsNullOrWhiteSpace(folder) || folder.Trim('.', ' ').Length == 0
                || folder.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0) return null;
            return folder;
        }
        internal Inventory() {
            const string steam = @"HKEY_CURRENT_USER\Software\Valve\Steam";
            AddRoot(Value(steam, "SteamPath"));
            string exe = Value(steam, "SteamExe");
            if (!String.IsNullOrEmpty(exe) && File.Exists(exe)) {
                AddRoot(Path.GetDirectoryName(exe));
                if (Path.IsPathRooted(exe) && String.Equals(Path.GetFileName(exe), "steam.exe", StringComparison.OrdinalIgnoreCase))
                    foreach (var target in Games) target.SteamExe = exe;
            }
            AddRoot(Value(@"HKEY_LOCAL_MACHINE\SOFTWARE\WOW6432Node\Valve\Steam", "InstallPath"));
            // Steam records custom libraries in libraryfolders.vdf. Also
            // support the standard Steam folder before its first registry refresh.
            AddRoot(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86), "Steam"));
            foreach (string root in roots.ToArray()) {
                foreach (string folder in new string[] { "steamapps", "config" }) {
                    foreach (var pair in Pairs(Read(Path.Combine(root, folder, "libraryfolders.vdf")))) {
                        if (pair.Key == "path" || Regex.IsMatch(pair.Key, @"^\d+$")) AddRoot(pair.Value);
                    }
                }
            }
            foreach (string root in roots) {
                string common = Path.Combine(root, @"steamapps\common");
                string loader = Path.Combine(common, @"SteamVR\bin\win64\openxr_loader.dll");
                if (Loader == null && File.Exists(loader)) Loader = loader;
                foreach (Game game in Games) {
                    if (game.Installed) continue;
                    string manifest = Path.Combine(root, "steamapps", "appmanifest_" + game.Id + ".acf");
                    string install = InstallDirectory(Read(manifest), game.Id);
                    if (install == null) continue;
                    string binary = Path.Combine(common, install, @"Game\Binaries\Win64", game.Binary);
                    if (File.Exists(binary)) { game.FileName = binary; game.Manifest = manifest; }
                }
            }
            Runtime = Environment.GetEnvironmentVariable("XR_RUNTIME_JSON");
            if (String.IsNullOrWhiteSpace(Runtime))
                Runtime = Value(@"HKEY_LOCAL_MACHINE\SOFTWARE\Khronos\OpenXR\1", "ActiveRuntime");
            if (File.Exists(Runtime)) {
                Match name = Regex.Match(Read(Runtime), @"""name""\s*:\s*""([^""\\\r\n]+)""");
                RuntimeName = name.Success ? name.Groups[1].Value : Path.GetFileNameWithoutExtension(Runtime);
            }
        }
        internal string VrIssue {
            get {
                if (!File.Exists(Loader)) return Ui.T("OpenXR loader not found. Check your SteamVR installation.", "Не найден загрузчик OpenXR. Проверьте установку SteamVR.");
                if (!File.Exists(Runtime) || RuntimeName == null) return Ui.T("No active OpenXR runtime found. Check the headset connection.", "Не найдена активная среда OpenXR. Проверьте подключение шлема.");
                if (!File.Exists(Host)) return Ui.T("Place RCVR-Host.exe next to RCVR.exe.", "Рядом с RCVR.exe нужен файл RCVR-Host.exe.");
                return null;
            }
        }
    }

    internal static class Preference {
        internal static string Read(string path) {
            try {
                if (path != null && File.Exists(path) && new FileInfo(path).Length <= 32)
                    return File.ReadAllText(path).Trim();
            } catch (IOException) { } catch (UnauthorizedAccessException) { }
            return null;
        }
        internal static bool Save(string path, int value) {
            if (path == null) return true;
            try {
                Directory.CreateDirectory(Path.GetDirectoryName(path));
                File.WriteAllText(path, value.ToString(CultureInfo.InvariantCulture));
                return true;
            } catch (IOException) { } catch (UnauthorizedAccessException) { }
            return false;
        }
    }

    // Informational replay results never authorize a provider. The release
    // separately approves the live path for this title and host version.
    internal sealed class ProviderStatus {
        internal const string Flag = "RCVR_VENDOR_PROVIDER";
        internal readonly string Id, Caption, Replay;
        internal readonly bool Ready;
        internal static bool Valid(string id) { return id=="amd" || id=="nvidia"; }
        static string Note(string path) {
            try {
                var file = new FileInfo(path);
                if (!file.Exists || file.Length==0 || file.Length>512 ||
                    (file.Attributes&FileAttributes.ReparsePoint)!=0 ||
                    (file.Directory.Attributes&FileAttributes.ReparsePoint)!=0) return null;
                var value = new UTF8Encoding(false,true).GetString(File.ReadAllBytes(path)).TrimStart('\uFEFF').Trim();
                return value.Length==0 || Regex.IsMatch(value,@"[\p{C}]") ? null : value;
            } catch (IOException) { } catch (UnauthorizedAccessException) { } catch (DecoderFallbackException) { }
            return null;
        }
        internal ProviderStatus(string directory,string game,string id) {
            if (!Valid(id) || (game!="rc" && game!="ub")) throw new ArgumentOutOfRangeException();
            Id=id; Caption=id=="nvidia" ? "NVIDIA DLSS-G" : "AMD FI";
            if (String.IsNullOrEmpty(directory)) return;
            string dir=Path.Combine(directory,"providers");
            Replay=Note(Path.Combine(dir,id+".tested"));
            string marker=Note(Path.Combine(dir,game+"-"+id+".ready"));
            Ready=marker=="RCVR-FG-1 "+Program.Version+" "+game+" "+id;
        }
        internal static string Name(string id) {
            return id=="nvidia" ? "DLSS-G" : id=="amd" ? "AMD FI" : Ui.T("Off", "Выкл");
        }
        internal static bool Geometry(GraphicsPreferences profile) {
            return !profile.Dense && !profile.Scale80;
        }
    }

    // Per title and per renderer. The dialog owns a copy until the user applies it.
    // Never use arbitrary ini keys or inherited strings as process variables.
    internal sealed class GraphicsPreferences {
        internal static readonly int[] Eyes = { 1280, 1536, 1792, 2048, 2560, 0, Session.FullXRRequest, 110, Session.DetailRequest };
        internal static readonly int[] Rates = { 30, 36, 60, 72 };
        internal static readonly string[] Policies = { "auto", "0", "short", "hybrid", "smooth" };
        internal static readonly string[] Flags = {
            Session.FamilyFlag, Session.CinematicFlag, Session.ScaleFlag, ProviderStatus.Flag, "RCVR_QA_FAMILY",
            "RCVR_FAMILY_DENSITY", "RCVR_FAMILY_LATENCY", "RCVR_FAMILY_TAGS", "RCVR_FAMILY_MIRROR",
            "RCVR_FAMILY_TEXTURES", "RCVR_FAMILY_TAA", "RCVR_FAMILY_SELECTION", "RCVR_FAMILY_PACE",
            "RCVR_MIRROR_HZ", "RCVR_DETAIL_LEVEL", "RCVR_STEREO_MOTION", "RCVR_VSM", "RCVR_FULL_FX"
        };
        internal int Eye, Detail = 1, Rate = 30;
        internal bool Motion, LiteLighting, FastShadows, FullFX = true;
        internal bool Dense, Mirror = true, Cinema, Scale80, Textures, TaaEdges, Pace;
        internal bool LegacyFamily;
        internal string Latency = "auto";
        internal string Vendor;
        internal GraphicsPreferences Copy() { return (GraphicsPreferences)MemberwiseClone(); }
        internal static void ClearFlags(ProcessStartInfo start) {
            foreach (string flag in Flags) start.EnvironmentVariables.Remove(flag);
        }
        internal static string FilePath(string directory, bool family, string key) {
            if (directory == null) return null;
            if (key != "rc" && key != "ub") throw new ArgumentOutOfRangeException("key");
            return Path.Combine(directory,"graphics-" + (family ? "family-" : "direct-") + key + ".ini");
        }
        static int Number(string text, int[] choices, int fallback) {
            int value;
            return Int32.TryParse(text, NumberStyles.None, CultureInfo.InvariantCulture, out value)
                   && Array.IndexOf(choices,value)>=0 ? value : fallback;
        }
        static bool Toggle(string value, bool fallback) {
            return value == "1" || (value != "0" && fallback);
        }
        static string Bit(bool value) { return value ? "1" : "0"; }
        internal static GraphicsPreferences Defaults(bool family) {
            return new GraphicsPreferences { Detail = family ? 2 : 1 };
        }
        internal static GraphicsPreferences Read(string path, bool cinema, bool scale80, bool family=false) {
            var p = Defaults(family);
            p.Cinema = cinema;
            p.Scale80 = scale80;
            if (path == null) return p;
            try {
                var file = new FileInfo(path);
                if (!file.Exists || file.Length > 1024 || (file.Attributes & FileAttributes.ReparsePoint)!=0) return p;
                bool revised=false;
                foreach (string line in File.ReadAllLines(path)) {
                    int i = line.IndexOf('=');
                    if (i <= 0) continue;
                    string value = line.Substring(i+1);
                    switch (line.Substring(0,i)) {
                        case "detail": p.Detail = Number(value, new[]{0,1,2}, p.Detail); break;
                        case "motion": p.Motion = Toggle(value,p.Motion); break;
                        case "family_profile": revised=value=="2";break;
                        case "vendor": if (family && ProviderStatus.Valid(value)) p.Vendor=value; break;
                        case "mirror": p.Mirror = Toggle(value,p.Mirror); break;
                        case "mirror_hz": p.Rate = Number(value,Rates,p.Rate); break;
                        case "density": p.Dense = Toggle(value,p.Dense); break;
                        case "cinema": p.Cinema = Toggle(value,p.Cinema); break;
                        case "scale80": p.Scale80 = Toggle(value,p.Scale80); break;
                        case "textures": p.Textures = Toggle(value,p.Textures); break;
                        case "taa": p.TaaEdges = Toggle(value,p.TaaEdges); break;
                        case "pace": p.Pace = family && Toggle(value,p.Pace); break;
                        case "latency": if (Array.IndexOf(Policies,value)>=0) p.Latency = value; break;
                        case "eye": p.Eye = Number(value,Eyes,p.Eye); break;
                        case "lite": p.LiteLighting = Toggle(value,p.LiteLighting); break;
                        case "vsm": p.FastShadows = Toggle(value,p.FastShadows); break;
                        case "full_fx": p.FullFX = Toggle(value,p.FullFX); break;
                    }
                }
                // 125% may trigger driver error 153 on exit. Never re-arm it automatically.
                if (p.Eye == Session.DetailRequest) p.Eye = Session.FullXRRequest;
                if (family && !revised && (p.Dense || p.Motion || p.Vendor!=null)) {
                    // Older Family profiles could start with both a larger UE
                    // viewport and extrapolation. Respect fresh opt-ins only.
                    p.LegacyFamily=true;
                    p.Dense=p.Motion=false;
                    p.Vendor=null;
                }
                if (p.Motion || !ProviderStatus.Geometry(p)) p.Vendor=null;
            } catch (IOException) { } catch (UnauthorizedAccessException) { }
            return p;
        }
        internal bool Save(string path, bool family) {
            if (path == null) return true;
            string tmp = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
            try {
                Directory.CreateDirectory(Path.GetDirectoryName(path));
                var lines = new List<string> { "detail="+Detail, "motion="+Bit(Motion) };
                if (family) lines.AddRange(new[] { "family_profile=2", "mirror="+Bit(Mirror), "mirror_hz="+Rate,
                    "latency="+Latency, "density="+Bit(Dense), "cinema="+Bit(Cinema), "scale80="+Bit(Scale80),
                    "textures="+Bit(Textures), "taa="+Bit(TaaEdges) });
                else lines.AddRange(new[] { "eye="+(Eye == Session.DetailRequest ? Session.FullXRRequest : Eye),
                    "lite="+Bit(LiteLighting), "vsm="+Bit(FastShadows), "full_fx="+Bit(FullFX) });
                if (family && Pace) lines.Add("pace=1");
                if (family && !Motion && ProviderStatus.Valid(Vendor) && ProviderStatus.Geometry(this))
                    lines.Add("vendor="+Vendor);
                File.WriteAllLines(tmp,lines,Encoding.ASCII);
                if (File.Exists(path)) {
                    if ((File.GetAttributes(path)&FileAttributes.ReparsePoint)!=0) return false;
                    File.Replace(tmp,path,null);
                } else File.Move(tmp,path);
                return true;
            } catch (IOException) { } catch (UnauthorizedAccessException) { }
            finally {
                try { File.Delete(tmp); } catch (IOException) { } catch (UnauthorizedAccessException) { }
            }
            return false;
        }
        // The supplied .cmd launch modes override the saved profile for this run only.
        internal void ApplyStartup(string density, string latency, string key) {
            if (key == "rc") Dense = Toggle(density,Dense);
            else Dense = Pace = false;
            if (Array.IndexOf(Policies,latency)>=0) Latency = latency;
        }
    }

    internal static class WristPitch {
        internal const int Default = -40;
        internal static int Read(string path) {
            int value;
            return Int32.TryParse(Preference.Read(path), NumberStyles.AllowLeadingSign, CultureInfo.InvariantCulture, out value)
                && value >= -60 && value <= -20 && value % 5 == 0 ? value : Default;
        }
    }

    // The host emits one ASCII message per line. All state transitions run on the UI thread.
    internal sealed class Session : IDisposable {
        internal readonly Game Game; // null for the standalone room
        internal readonly bool Stereo, ScreenTest, LiteLighting, FastShadows, StereoMotion, FullFX, Family, Cinematic;
        internal const string FamilyFlag = "RCVR_UE_FAMILY";
        internal const string CinematicFlag = "RCVR_FAMILY_CINEMATIC";
        internal const string ScaleFlag = "RCVR_FAMILY_SCALE";
        internal readonly bool Scale80;
        readonly GraphicsPreferences graphics;
        bool familyConfirmed;
        internal readonly string EventName = @"Local\RCVR-" + Guid.NewGuid().ToString("N");
        readonly EventWaitHandle stop;
        internal bool Ready, Captured, Stopping;
        internal string Runtime, Error, XrFps, GameFps, Prep, Gpu, ViewMode, Age95, Surface, OutputEye;
        internal string GeneratedFps, Interval95, QueuePolicy;
        internal string Vendor, VendorState;
        internal bool VendorFallback;
        internal bool MotionUnavailable;
        long statsAt, ageAt, motionAt, cadenceAt;
        internal bool GameRequested, SteamSent, WindowSeen, NeedsFocus;
        internal readonly Stopwatch Startup = Stopwatch.StartNew();
        internal bool OneClick { get { return Stereo && !ScreenTest; } }
        internal bool SharedGpu, UeEyes;
        internal string Status = Ui.T("Connecting to OpenXR…", "Подключение к OpenXR…");
        internal static string AutoXR { get { return Ui.T("Auto XR", "Авто XR"); } }
        internal const int DetailRequest = 125;
        internal static string DetailXR { get { return Ui.T("XR Detail", "XR Детали"); } }
        internal const string NeuralXR = "XR+ 110%";
        internal const string FullXR = "XR 100%";
        internal const int FullXRRequest = 100; // host mode, never a 100 × 100 camera
        internal readonly int Eye, Wrist;
        internal string Camera { get; private set; }
        internal Session(Game game, bool stereo = false, bool screenTest = false, int eye = 1536, bool liteLighting = false,
                         int wrist = WristPitch.Default, bool fastShadows = false, bool motion = false, bool effects = true,
                         bool family = false, bool cinematic = false, bool scale80 = false,
                         GraphicsPreferences preferences = null) {
            if (game == null && (stereo || screenTest)) throw new ArgumentNullException("game");
            Game = game; Stereo = stereo || screenTest; ScreenTest = screenTest;
            Family = family && OneClick;
            Cinematic = Family && cinematic;
            Scale80 = Family && scale80;
            Eye = Family ? FullXRRequest : eye;
            Camera = Eye == 0 ? AutoXR : Eye == 110 ? NeuralXR : Eye == FullXRRequest ? FullXR : Eye == DetailRequest ? DetailXR : Eye + " × " + Eye;
            LiteLighting = OneClick && !Family && liteLighting;
            FastShadows = OneClick && !Family && fastShadows;
            graphics = preferences == null ? GraphicsPreferences.Defaults(Family) : preferences.Copy();
            StereoMotion = OneClick && (Family ? graphics.Motion : motion);
            FullFX = OneClick && (Family || effects);
            Wrist = OneClick || game == null ? wrist : WristPitch.Default;
            if (screenTest) Status = Ui.T("Preparing both cameras…", "Подготовка двух камер…");
            stop = new EventWaitHandle(false, EventResetMode.ManualReset, EventName);
        }
        internal string Arguments(string loader) {
            if (ScreenTest) return "--preview \"" + EventName + "\" " + Game.Key + " \"" + Game.FileName + "\"";
            string common = "\"" + loader + "\" \"" + EventName + "\"";
            string pitch = Wrist == WristPitch.Default ? "" : " wrist=" + Wrist.ToString(CultureInfo.InvariantCulture);
            return Game == null ? "--room " + common + pitch
                : (Stereo ? "--stereo " : "--theater ") + common + " " + Game.Key + " \"" + Game.FileName + "\"" +
                    (Stereo ? " " + Eye.ToString(CultureInfo.InvariantCulture) : "") +
                    (LiteLighting ? " lite" : "") + pitch;
        }
        internal void Stop(string error) {
            if (error != null) Error = error;
            Stopping = true;
            Status = Error ?? Ui.T("Ending session…", "Завершение сеанса…");
            stop.Set();
        }
        internal void BeginLaunch(Func<bool> openGame, Action startHost) {
            if (Stopping || HostRequested) return;
            HostRequested = true;
            if (OneClick) LaunchGame(openGame);
            if (!Stopping) startHost();
        }
        bool HostRequested;
        void LaunchGame(Func<bool> openGame) {
            if (Game == null || Stopping || GameRequested) return;
            GameRequested = true;
            try {
                SteamSent = openGame();
                if (Family && !SteamSent) { Stop(RCVR.Game.FamilyRestart); return; }
                Status = OneClick ? Ui.T("Opening the game and connecting your headset…", "Открываем игру и подключаем шлем…") :
                    SteamSent ? Ui.T("Starting the game in Steam…", "Запуск игры в Steam…") : Ui.T("Waiting for the game image…", "Ждём изображение открытой игры…");
            } catch (Exception ex) { Stop("Steam • " + ex.Message); }
        }
        internal void Progress() {
            if (Stopping || Captured || !OneClick) return;
            if (Ready) Status = WindowSeen ? Ui.T("Game window found. Waiting for the first frame…", "Окно игры найдено. Ждём первый кадр…") : Ui.T("Headset connected. Waiting for the game window…", "Шлем подключён. Ждём окно игры…");
            else Status = WindowSeen ? Ui.T("The game is open. Connect and put on your headset.", "Игра открыта. Подключите и наденьте шлем.") : Ui.T("Starting the game and connecting your headset…", "Запускаем игру и подключаем шлем…");
        }
        static string Dimensions(string line, int min = 16, int max = 16384) {
            string[] parts = line.Split(' ');
            int width, height;
            if (parts.Length != 3 || !Int32.TryParse(parts[1],NumberStyles.None,CultureInfo.InvariantCulture,out width)
                || !Int32.TryParse(parts[2],NumberStyles.None,CultureInfo.InvariantCulture,out height)
                || width<min || height<min || width>max || height>max) return null;
            return width + " × " + height;
        }
        static string Fps(string value) {
            double result;
            return Double.TryParse(value, NumberStyles.AllowDecimalPoint, CultureInfo.InvariantCulture, out result)
                && result >= 0 && result < 10000 ? result.ToString("0.#", Ui.NumberFormat) : null;
        }
        static string Milliseconds(string value) {
            double ms;
            if (!Double.TryParse(value, NumberStyles.AllowDecimalPoint, CultureInfo.InvariantCulture, out ms)
                || Double.IsNaN(ms) || ms < 0 || ms > 60000) return "—";
            return ms.ToString("0.00", Ui.NumberFormat) + Ui.T(" ms", " мс");
        }
        void ClearMetrics() {
            XrFps = GameFps = GeneratedFps = Interval95 = Age95 = Prep = Gpu = null;
        }
        // STATS arrives every 1.5 s, AGE95 and CADENCE every 3 s. Don't show
        // the last burst of gameplay indefinitely after a stall or focus loss.
        internal bool ExpireMetrics(long now) {
            bool changed = false;
            if (GameFps != null && now - statsAt > 4000) {
                XrFps = GameFps = Prep = Gpu = null; changed = true;
            }
            if (Age95 != null && now - ageAt > 6500) { Age95 = null; changed = true; }
            if (GeneratedFps != null && now - motionAt > 6500) { GeneratedFps = null; changed = true; }
            if (Interval95 != null && now - cadenceAt > 6500) { Interval95 = null; changed = true; }
            return changed;
        }
        string CaptureStatus() {
            if (!Stereo) return Ui.T("Game visible in the headset.", "Изображение игры в шлеме.");
            if (Family && ViewMode == "STEREO") return Ui.T("STEREO  ·  Shared scene in UE  ·  Direct → OpenXR", "STEREO  ·  Общая сцена UE  ·  Direct → OpenXR") +
                (QueuePolicy==null ? "" : "  ·  " + QueuePolicy);
            if (ViewMode == "STEREO") return ScreenTest ? Ui.T("STEREO  ·  Both cameras active.", "STEREO  ·  Адаптер включил обе камеры.")
                : UeEyes ? Ui.T("STEREO  ·  Direct  ·  Both Unreal Engine cameras → OpenXR", "STEREO  ·  Direct  ·  Текстуры двух камер Unreal Engine → OpenXR")
                : (SharedGpu ? "STEREO  ·  DirectX 12 → OpenXR" : Ui.T("STEREO  ·  Windows capture → OpenXR", "STEREO  ·  Захват окна Windows → OpenXR"));
            if (ViewMode == "MONO") return Ui.T("MONO  ·  In a menu or waiting for stereo.", "MONO  ·  Меню или ожидание стереопары.");
            return Ui.T("Checking both camera views…", "Проверка изображения двух камер…");
        }
        internal void Receive(string message, Func<bool> openGame) {
            if (Stopping || String.IsNullOrEmpty(message)) return;
            if (Family) {
                if (Vendor!=null) {
                    if (message=="FG_READY "+Vendor) {
                        VendorState=Ui.T("Ready", "Готов к работе"); VendorFallback=false;
                    } else if (message=="FG_ACTIVE "+Vendor) {
                        VendorState=Ui.T("Pair displayed", "Пара выведена"); VendorFallback=false;
                    } else if (message.StartsWith("FG_FALLBACK ",StringComparison.Ordinal)) {
                        string reason=message.Substring(12).ToLowerInvariant();
                        VendorState=reason.Contains("size") || reason.Contains("resolution") || reason.Contains("geometry") ?
                            Ui.T("Needs 2112×2376", "Нужны 2112×2376") : reason.Contains("input") || reason.Contains("source") ?
                            Ui.T("No UE data", "Нет данных UE") : Ui.T("Disabled by host", "Отключено хостом");
                        VendorFallback=true;
                    } else if (message=="WAITING" || message=="MONO" || message=="SURFACE restored") {
                        if (!VendorFallback) VendorState=Ui.T("Waiting", "Ожидание");
                    }
                }
                switch (message) {
                    case "FAMILY latency=game": QueuePolicy = Ui.T("Game queue", "Очередь игры"); break;
                    case "FAMILY latency=reflex": QueuePolicy = Ui.T("Reflex requested", "Запрос Reflex"); break;
                    case "FAMILY latency=short": QueuePolicy = Ui.T("Short queue", "Короткая очередь"); break;
                    case "FAMILY latency=hybrid": QueuePolicy = Ui.T("Reflex + short queue", "Reflex + короткая очередь"); break;
                }
                if (message.StartsWith("FAMILY UE viewport",StringComparison.Ordinal)) familyConfirmed = true;
                if ((message == "READY" && !familyConfirmed) || message == "WINDOW" || message == "UE EYES") {
                    Stop(Ui.T("The host did not confirm Family Direct. Close the game and check the build version.", "Хост не подтвердил общую сцену Direct. Закройте игру и проверьте версию сборки."));
                    return;
                }
            }
            if (message.StartsWith("ERROR ", StringComparison.Ordinal)) {
                Stop(message.Substring(6));
            } else if (message.StartsWith("RUNTIME ", StringComparison.Ordinal)) {
                Runtime = message.Substring(8);
            } else if (message == "WAITING") {
                Status = ScreenTest ? Ui.T("Preparing both cameras…", "Подготовка двух камер…") : Ui.T("Put on your headset and connect to OpenXR.", "Наденьте шлем и подключитесь к OpenXR.");
                ClearMetrics();
                ViewMode = Surface = OutputEye = null;
                Progress();
            } else if (message == "READY" && !Ready) {
                Ready = true;
                if (Game == null) { Status = Ui.T("Hand tracking test started.", "Проверка рук запущена."); return; }
                LaunchGame(openGame);
                Progress();
            } else if (OneClick && (Eye == 0 || Eye == 110 || Eye == FullXRRequest || Eye == DetailRequest) &&
                       message.StartsWith("CAMERA ",StringComparison.Ordinal)) {
                // The OpenXR recommendation, game surface, and submitted eye
                // can differ. Only CAMERA describes the selected render target.
                Camera = Dimensions(message, 128, Eye == DetailRequest ? 3072 : 2560) ?? Camera;
            } else if (OneClick && message == "SURFACE restored") {
                Surface = OutputEye = null;
            } else if (OneClick && message.StartsWith("SURFACE ",StringComparison.Ordinal)) {
                string size = Dimensions(message);
                if (size != null) { Surface = size; OutputEye = null; }
            } else if (OneClick && message.StartsWith("EYE ",StringComparison.Ordinal)) {
                OutputEye = Dimensions(message) ?? OutputEye;
            } else if (OneClick && message == "UI waiting for foreground game") {
                NeedsFocus = true;
            } else if (OneClick && (message == "UI game" || message == "UI menu" || message == "UI dialogue")) {
                NeedsFocus = false;
            } else if (OneClick && (message == "DIRECT" || message == "WINDOW" || message == "UE EYES")) {
                // The host can report UE EYES before STEREO and DIRECT on the first frame.
                if (message != "DIRECT") UeEyes = message == "UE EYES";
                SharedGpu = message != "WINDOW";
                ClearMetrics();
                if (Captured) Status = CaptureStatus();
            } else if ((message == "CAPTURED" && Game != null) ||
                       (Stereo && (message == "STEREO" || message == "MONO"))) {
                if (message != "CAPTURED" && ViewMode != message) { ClearMetrics(); ViewMode = message; }
                if (message == "MONO") Surface = OutputEye = null;
                Captured = true; Status = CaptureStatus();
            } else if (ViewMode == "STEREO" && !ScreenTest && message.StartsWith("AGE95 ", StringComparison.Ordinal)) {
                Age95 = Milliseconds(message.Substring(6));
                ageAt = Startup.ElapsedMilliseconds;
            } else if (ViewMode == "STEREO" && OneClick && message.StartsWith("CADENCE ", StringComparison.Ordinal)) {
                foreach (string part in message.Split(' ')) {
                    if (!part.StartsWith("p95=",StringComparison.Ordinal)) continue;
                    Interval95 = Milliseconds(part.Substring(4));
                    cadenceAt = Startup.ElapsedMilliseconds;
                    break;
                }
            } else if (StereoMotion && (message == "MOTION resumed" || message == "MOTION unavailable history")) {
                MotionUnavailable = message != "MOTION resumed";
                GeneratedFps = null;
            } else if (ViewMode == "STEREO" && StereoMotion && !MotionUnavailable && message.StartsWith("MOTION rate=",StringComparison.Ordinal)) {
                GeneratedFps = Fps(message.Substring(12).Split(' ')[0]);
                motionAt = Startup.ElapsedMilliseconds;
            } else if (message.StartsWith("MOTION disabled",StringComparison.Ordinal)) {
                MotionUnavailable = true;
                GeneratedFps = null;
            } else if (message.StartsWith("P95 ", StringComparison.Ordinal)) {
                string[] times = message.Split(' ');
                if (times.Length == 3) { Prep = Milliseconds(times[1]); Gpu = Milliseconds(times[2]); }
            } else if (message.StartsWith("STATS ", StringComparison.Ordinal)) {
                string[] parts = message.Split(new char[] {' '}, StringSplitOptions.RemoveEmptyEntries);
                if (parts.Length != 3) return;
                string xr = Fps(parts[1]), fps = Fps(parts[2]);
                if (xr == null || fps == null) return;
                XrFps = xr; GameFps = fps;
                statsAt = Startup.ElapsedMilliseconds;
                // A MOTION rate belongs to this STATS interval only. When the host
                // falls back to another path, never carry forward an old estimate.
                Prep = Gpu = GeneratedFps = null;
                if (Game == null) Status = xr == "0" ? Ui.T("Check your headset connection and position.", "Проверьте подключение и положение шлема.")
                    : Ui.T("Move your hands into view.", "Двигайте руками в поле зрения шлема.");
                else if (Captured) Status = !ScreenTest && xr == "0" ? Ui.T("Check your headset and restore the game window.", "Проверьте шлем и разверните окно игры.")
                    : CaptureStatus();
            }
        }
        // Keep only local performance counters. Avoid writing keys, poses,
        // paths and identifying information. A locked log must never stop VR.
        void Trace(string line) {
            if (!OneClick || line == null || line.Length>224) return;
            int split = line.IndexOf(' ');
            switch (split<0 ? line : line.Substring(0,split)) {
                case "CONFIG": case "READY": case "CAPTURED": case "MONO": case "STEREO":
                case "CAMERA": case "XR_SIZE": case "MIRROR_SIZE": case "MIRROR": case "MIRROR_HZ": case "STEREO_PREP":
                case "SURFACE": case "EYE": case "STATS": case "P95": case "AGE95": case "DETAIL": case "MOTION": break;
                case "UI":
                    if (line!="UI skip hold" && line!="UI skip release" && line!="UI cinema" && line!="UI movie") return;
                    break;
                case "ERROR":
                    if (!line.StartsWith("ERROR UE stereo ",StringComparison.Ordinal) &&
                        !line.StartsWith("ERROR GPU ",StringComparison.Ordinal)) return;
                    break;
                case "CACHE": case "RECOVERY": case "EXIT": case "TRANSPORT": case "EYE_PROBE":
                case "PAIR": case "INPUT": case "DIRECT": case "WINDOW": case "CADENCE": case "FAMILY": case "OPTICS": break;
                case "UE": if (line != "UE EYES") return; break;
                default: return;
            }
            try {
                string dir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"RCVR");
                Directory.CreateDirectory(dir);
                string path = Path.Combine(dir,"last-session.log");
                var f = new FileInfo(path);
                if (f.Exists && (f.Attributes & FileAttributes.ReparsePoint)!=0) return;
                if (line.StartsWith("CONFIG ",StringComparison.Ordinal) || (f.Exists && f.Length>512*1024)) {
                    string prior = Path.Combine(dir,"previous-session.log");
                    if (File.Exists(prior) && (File.GetAttributes(prior)&FileAttributes.ReparsePoint)!=0) return;
                    if (f.Exists) {
                        if (File.Exists(prior)) File.Replace(path,prior,null);
                        else File.Move(path,prior);
                    }
                }
                File.AppendAllText(path,DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss.fff")+" "+line+Environment.NewLine);
            } catch (IOException) { } catch (UnauthorizedAccessException) { }
        }
        internal ProcessStartInfo HostStartInfo(string host, string loader) {
            var info = new ProcessStartInfo(host, Arguments(loader)) {
                WorkingDirectory = Path.GetDirectoryName(host),
                UseShellExecute = false, CreateNoWindow = true,
                WindowStyle = ProcessWindowStyle.Hidden, RedirectStandardOutput = true
            };
            GraphicsPreferences.ClearFlags(info);
            Vendor=VendorState=null; VendorFallback=false;
            if (!OneClick) return info;
            var env = info.EnvironmentVariables;
            env["RCVR_DETAIL_LEVEL"] = graphics.Detail.ToString(CultureInfo.InvariantCulture);
            if (FastShadows) env["RCVR_VSM"] = "1";
            if (StereoMotion) env["RCVR_STEREO_MOTION"] = "1";
            if (FullFX) env["RCVR_FULL_FX"] = "1";
            if (Family) {
                if (!StereoMotion && ProviderStatus.Valid(graphics.Vendor)) {
                    Vendor=graphics.Vendor;
                    var state=new ProviderStatus(info.WorkingDirectory,Game.Key,Vendor);
                    if (state.Ready && !Scale80 && ProviderStatus.Geometry(graphics)) {
                        env[ProviderStatus.Flag]=Vendor;
                        VendorState=Ui.T("Waiting", "Ожидание");
                    } else {
                        VendorState=Ui.T("Unavailable", "Недоступно"); VendorFallback=true;
                    }
                }
                env[FamilyFlag] = "1";
                env["RCVR_FAMILY_TAGS"] = "1";
                bool smooth = graphics.Latency=="smooth";
                env["RCVR_FAMILY_LATENCY"] = smooth ? "auto" : graphics.Latency;
                if (smooth) env["RCVR_FAMILY_SELECTION"] = "2";
                env["RCVR_FAMILY_MIRROR"] = graphics.Mirror ? "1" : "0";
                env["RCVR_MIRROR_HZ"] = graphics.Rate.ToString(CultureInfo.InvariantCulture);
                if (graphics.Dense && Game.Key=="rc") env["RCVR_FAMILY_DENSITY"] = "1";
                if (graphics.Pace && Game.Key=="rc") env["RCVR_FAMILY_PACE"] = "1";
                if (Cinematic) env[CinematicFlag] = "1";
                if (Scale80) env[ScaleFlag] = "80";
                if (graphics.Textures) env["RCVR_FAMILY_TEXTURES"] = "1";
                // Keep the user's choice while upscaling. The host checks native TAA and actual scale.
                if (graphics.TaaEdges && !Scale80) env["RCVR_FAMILY_TAA"] = "1";
            }
            return info;
        }
        internal void Start(Inventory files, Action<string,int> post) {
            var process = new Process();
            process.StartInfo = HostStartInfo(files.Host, files.Loader);
            try {
                if (!process.Start()) throw new InvalidOperationException(Ui.T("Could not start RCVR-Host.exe.", "Не удалось запустить RCVR-Host.exe."));
            } catch { process.Dispose(); throw; }
            // Drain the pipe before reporting exit. A quick ERROR followed by exit must stay visible.
            ThreadPool.QueueUserWorkItem(delegate(object ignored) {
                int code = -1;
                using (process) {
                    try {
                        string line;
                        while ((line = process.StandardOutput.ReadLine()) != null) { Trace(line); post(line, 0); }
                        process.WaitForExit();
                        code = process.ExitCode;
                    } catch (Exception ex) { post("ERROR " + ex.Message, 0); }
                    finally { Trace("EXIT " + code); post(null, code); }
                }
            });
        }
        public void Dispose() { stop.Dispose(); }
    }

    internal sealed class ActionButton : Button {
        internal bool Hover;
        internal Action<Graphics> Draw;
        internal ActionButton(string caption, Action clicked) {
            Text = AccessibleName = caption;
            SetStyle(ControlStyles.UserPaint | ControlStyles.AllPaintingInWmPaint |
                     ControlStyles.OptimizedDoubleBuffer, true);
            FlatStyle = FlatStyle.Flat; FlatAppearance.BorderSize = 0;
            Cursor = Cursors.Hand;
            Click += delegate { clicked(); };
        }
        protected override void OnMouseEnter(EventArgs e) { base.OnMouseEnter(e); Hover = true; Invalidate(); }
        protected override void OnMouseLeave(EventArgs e) { base.OnMouseLeave(e); Hover = false; Invalidate(); }
        protected override void OnPaint(PaintEventArgs e) {
            Draw(e.Graphics);
            if (Focused && ShowFocusCues)
                ControlPaint.DrawFocusRectangle(e.Graphics, Rectangle.Inflate(ClientRectangle, -4, -4));
        }
    }

    internal sealed class Launcher : Form {
        [DllImport("dwmapi.dll")]
        static extern int DwmSetWindowAttribute(IntPtr handle, int attribute, ref int value, int size);
        const int W = 680, H = 627;
        static readonly Color Canvas = Rgb(0x10181F), Panel = Rgb(0x1C2A34), Raised = Rgb(0x263945),
            Accent = Rgb(0x78F5BE), Ink = Rgb(0x092D24), Bright = Rgb(0xF1F7FA), Mid = Rgb(0xB4C7D2),
            Faint = Rgb(0x8B9FAB), Edge = Rgb(0x32424C), Warning = Rgb(0xFFC085);
        readonly ActionButton[] tabs = new ActionButton[2];
        readonly ActionButton[] renderers = new ActionButton[2];
        readonly ActionButton[] languages = new ActionButton[2];
        readonly List<Action> localize = new List<Action>();
        readonly List<Action> directTiles = new List<Action>();
        readonly ActionButton stereo, desktopTest, theater, room, monitor, end, refresh, setup, quality, lighting, shadows, wrist, motion, effects;
        readonly ActionButton graphicsButton;
        readonly string settingsDir;
        readonly GraphicsPreferences[][] working = {new GraphicsPreferences[2],new GraphicsPreferences[2]};
        readonly GraphicsPreferences[][] stored = {new GraphicsPreferences[2],new GraphicsPreferences[2]};
        GraphicsPreferences[] profiles { get { return working[familyRequested ? 1 : 0]; } }
        GraphicsPreferences[] saved { get { return stored[familyRequested ? 1 : 0]; } }
        readonly string gameFile;
        GraphicsPreferences Current { get { return profiles[selected]; } }
        bool loadingGraphics;
        readonly string wristFile;
        readonly CheckBox cinematic, scale80;
        readonly bool[] gameScale = new bool[2];
        int wristAngle;
        readonly int[] sizes = GraphicsPreferences.Eyes;
        string[] tiers;
        void UpdateTiers() { tiers = new[] { Ui.T("Smooth", "Плавность"), Ui.T("Balanced", "Баланс"), Ui.T("Sharp", "Чёткость"), Ui.T("Ultra", "Ультра"), Ui.T("Super", "Супер"), Session.AutoXR, Session.FullXR, Session.NeuralXR, Session.DetailXR }; }
        readonly string[] surfaces = { null, "3072 × 1728", "3648 × 2052", "4224 × 2376", "5120 × 2880", null, null, null, null };
        readonly System.Windows.Forms.Timer startup = new System.Windows.Forms.Timer { Interval=800 };
        int tier = 5; // Auto XR. One step to full runtime resolution.
        bool liteLighting, fastShadows, synthesize, fullFX=true;
        bool familyRequested;
        Game familyOwner;
        readonly System.Windows.Forms.Timer waitForExit = new System.Windows.Forms.Timer { Interval=1800 };
        readonly ToolTip tip = new ToolTip { AutoPopDelay = 15000, InitialDelay = 500, ReshowDelay = 250 };
        Inventory files;
        Session session;
        int selected;
        float scale;
        bool closing, hasWarning, preview, adapterPresent, setupBusy, pendingPaint;
        Game.Setup setupPlan;
        internal static string ReinstallHint { get { return Ui.T("The installed scripts do not match this build. Remove the adapter and reinstall it from this launcher to use Direct.", "Скрипты адаптера и комплекта не совпадают. Для Direct снимите адаптер и установите его заново из актуального комплекта."); } }
        string note, vrIssue, familyIssue;
        Game Chosen { get { return files.Games[selected]; } }
        static Color Rgb(int n) { return Color.FromArgb(255, (n >> 16) & 255, (n >> 8) & 255, n & 255); }
        int P(float n) { return (int)Math.Round(n * scale); }
        Rectangle Rect(int x, int y, int w, int h) { return new Rectangle(P(x), P(y), P(w), P(h)); }

        internal Launcher(Inventory inventory, string wristPath = null, bool family = false, string cinematicPath = null,
                          string scalePrefix = null, string settings = null, string density = null, string latency = null) {
            files = inventory; vrIssue = files.VrIssue;
            familyRequested = family;
            settingsDir = settings;
            gameFile = settings==null ? null : Path.Combine(settings,"last-title.txt");
            if (family) tier = Array.IndexOf(sizes, Session.FullXRRequest);
            wristFile = wristPath;
            wristAngle = WristPitch.Read(wristFile);
            Text = Program.Brand;
            FormBorderStyle = FormBorderStyle.FixedSingle;
            StartPosition = FormStartPosition.CenterScreen;
            ShowIcon = MaximizeBox = false;
            AutoScaleMode = AutoScaleMode.None;
            BackColor = Canvas; ForeColor = Bright;
            DoubleBuffered = true;
            OnLanguage(UpdateTiers);
            for (int i=0; i<languages.Length; ++i) {
                bool ru=i==1;
                var button=languages[i]=Add(ru ? "RU" : "EN", () => SwitchLanguage(ru));
                button.Name=ru ? "languageRU" : "languageEN";
                button.AccessibleRole=AccessibleRole.RadioButton;
                string language=ru ? "Русский" : "English";
                tip.SetToolTip(button,language);
                button.Draw=g => {
                    bool current=Ui.Russian==ru;
                    g.Clear(current ? Rgb(0x1C3938) : button.Hover ? Raised : Panel);
                    Caption(g,button.Text,0,0,42,39,14,current ? Accent : Mid,true,1);
                    if (current) Fill(g,Accent,0,37,42,3);
                };
                OnLanguage(delegate {
                    button.AccessibleName=language+(Ui.Russian==ru ? Ui.T(", selected",", выбрано") : "");
                });
            }
            tabs[0] = Add(files.Games[0].Name, () => SelectGame(0));
            tabs[1] = Add(files.Games[1].Name, () => SelectGame(1));
            renderers[0] = LocalButton(() => Ui.T("Direct · Two cameras", "Direct · две камеры"), () => SwitchRenderer(false));
            renderers[1] = LocalButton(() => Ui.T("Family · Shared scene", "Family · общая сцена"), () => SwitchRenderer(true));
            for(int i=0;i<renderers.Length;i++){
                int index=i;
                var button=renderers[i];
                button.Name=i==0?"rendererDirect":"rendererFamily";
                button.AccessibleRole=AccessibleRole.RadioButton;
                button.Draw=g=>DrawRenderer(g,index);
                OnLanguage(delegate {
                    button.AccessibleDescription=index==0 ?
                        Ui.T("Default mode for both games. Uses two Unreal Engine cameras.", "Основной режим для обеих игр. Две камеры Unreal Engine.") :
                        Ui.T("Both eyes share an Unreal Engine scene. Close the game before switching modes.", "Общий стереорендер Unreal Engine. Перед сменой режима закройте игру.");
                    tip.SetToolTip(button,button.AccessibleDescription);
                });
            }
            startup.Tick += delegate { WatchStartup(); };
            waitForExit.Tick += delegate { CheckFamilyExit(); };
            stereo = Add(family ? Ui.T("Launch VR · Shared scene", "Запустить VR · общая сцена") : Ui.T("Launch in VR", "Запустить в VR"), () => Begin(Chosen, true));
            desktopTest = LocalButton(() => Ui.T("Desktop test", "Тест без шлема"), () => Begin(Chosen, true, true));
            theater = LocalButton(() => Ui.T("Virtual screen · 2D", "Экран в шлеме · 2D"), () => Begin(Chosen));
            room = LocalButton(() => Ui.T("Hand test · 3D", "Проверка рук · 3D"), () => Begin(null));
            wrist = LocalButton(() => Ui.T("Wrist angle", "Наклон кистей"), NextWrist);
            OnLanguage(delegate {
                wrist.AccessibleDescription = Ui.T("Click to adjust both wrists from −60° to −20° in 5° steps.\n", "Нажимайте для смены угла обеих кистей от −60° до −20° с шагом 5°.\n") +
                    Ui.T("If your fingers point up, decrease the angle. If they point down, increase it.\n", "Если пальцы смотрят вверх, уменьшите угол. Если вниз, увеличьте.\n") +
                    Ui.T("Default is −40°. Use Hand test to check the angle without starting the game.", "По умолчанию −40°. Проверить угол можно в «Проверке рук» без запуска игры.");
                tip.SetToolTip(wrist, wrist.AccessibleDescription);
            });
            WristHint();
            monitor = LocalButton(() => Ui.T("Play on monitor", "Запуск на мониторе"), MonitorOnly);
            end = LocalButton(() => Ui.T("End VR", "Завершить VR"), () => { if (session != null) { session.Stop(null); Sync(); } });
            refresh = LocalButton(() => Ui.T("Refresh", "Обновить"), Reload);
            graphicsButton = LocalButton(() => Ui.T("VR graphics", "Графика VR"), EditGraphics);
            graphicsButton.Name = "graphics";
            OnLanguage(() => tip.SetToolTip(graphicsButton, Ui.T("Stereo settings for the selected game. Changes apply at the next VR launch.", "Настройки стерео для выбранной игры. Действуют при следующем запуске VR.")));
            graphicsButton.Draw = g => {
                g.Clear(graphicsButton.Hover ? Raised : Panel);
                for (int i=0; i<3; ++i) {
                    int y = 13+7*i;
                    Stroke(g,Accent,1.7f,17,y,35,y);
                    using (var dot = new SolidBrush(Accent)) g.FillEllipse(dot,Rect(i==1 ? 27 : 19,y-3,6,6));
                }
                Caption(g, graphicsButton.Text, 45, 0, 95, 40, 15, Accent, true);
            };
            setup = Add(Ui.T("Install adapter", "Установить адаптер"), ChangeAdapter);
            quality = LocalButton(() => Ui.T("Stereo quality", "Качество стерео"), () => { if (familyRequested) EditGraphics(); else NextQuality(); });
            QualityHint();
            quality.Draw = g => {
                g.Clear(quality.Hover ? Raised : Panel);
                Caption(g, Ui.T("PER EYE  ·  ", "НА ГЛАЗ  ·  ") + tiers[tier], 10, 3, 143, 20, 12, Mid, true);
                string size = sizes[tier] == 0 ? Ui.T("Headset", "По шлему") :
                    sizes[tier] == 110 ? Ui.T("Neural detail", "Нейродеталь") :
                    sizes[tier] == Session.DetailRequest ? Ui.T("Test · up to 3072", "Тест · до 3072") :
                    sizes[tier] == Session.FullXRRequest ? Ui.T("Up to 2560 px", "До 2560 пикс.") : sizes[tier] + " × " + sizes[tier];
                Caption(g, size + "   ›", 10, 22, 143, 25, 16, Accent, true);
            };
            motion = LocalButton(() => Ui.T("Frame prediction", "Генерация пар"), () => { synthesize = !synthesize; motion.Invalidate(); SaveQuick(); });
            {
                // Family reuses the space of the Direct quick controls.
                cinematic = FamilyOption("cinematic", () => Ui.T("Camera", "Киноэффекты"), () => Ui.T("effects", "камеры"),
                    () => Ui.T("Keep the game's film grain, motion blur and chromatic aberration settings.", "Оставить исходные настройки зерна, размытия в движении и хроматических аберраций игры"));
                cinematic.Checked = Preference.Read(cinematicPath) == "1";
                cinematic.CheckedChanged += delegate {
                    if (loadingGraphics) return;
                    if (settingsDir!=null) { SaveQuick(); return; }
                    if (!Preference.Save(cinematicPath, cinematic.Checked ? 1 : 0)) {
                        note = Ui.T("Could not save camera effects. This choice lasts until you close the launcher.", "Не удалось сохранить выбор киноэффектов. Настройка действует до закрытия лаунчера.");
                        Invalidate();
                    }
                };
                scale80 = FamilyOption("scale80", () => Ui.T("UE scale", "Масштаб UE"), () => "80%",
                    () => Ui.T("Renders at 80% width and height, then upscales with TAAU.\n", "Игра рисует 80% ширины и высоты и восстанавливает размер через TAAU.\n") +
                    Ui.T("Fine detail may be lost. Inactive with DLSS and other incompatible modes.", "Возможна потеря мелких деталей. Не действует при DLSS и других несовместимых режимах"));
                Func<Game,string> scalePath = game => scalePrefix == null ? null : scalePrefix + game.Key + ".txt";
                for (int i=0; i<files.Games.Length; ++i) gameScale[i] = Preference.Read(scalePath(files.Games[i])) == "80";
                scale80.CheckedChanged += delegate {
                    if (loadingGraphics) return;
                    if (gameScale[selected] == scale80.Checked) return; // selecting a tab
                    gameScale[selected] = scale80.Checked;
                    if (settingsDir!=null) { SaveQuick(); return; }
                    if (!Preference.Save(scalePath(Chosen), scale80.Checked ? 80 : 0)) {
                        note = Ui.T("Could not save UE scale. This choice lasts until you close the launcher.", "Не удалось сохранить масштаб UE. Настройка действует до закрытия лаунчера.");
                        Invalidate();
                    }
                };
            }
            effects = LocalButton(() => Ui.T("VR effects", "Эффекты VR"), () => { fullFX = !fullFX; effects.Invalidate(); SaveQuick(); });
            OnLanguage(() => tip.SetToolTip(motion, Ui.T("Experimental. Predicts motion per eye if a new stereo pair is late.\nMay cause ghosting. Game physics run at the original rate.", "Эксперимент. Если свежая пара опаздывает, прогнозирует движение для каждого глаза.\nМожет давать шлейфы. Не ускоряет физику игры.")));
            OnLanguage(() => tip.SetToolTip(effects, Ui.T("Full effects restore lens flares and bloom and update lighting and particles more often.\nEconomy reduces GPU load.", "Полные эффекты возвращают блики и свечение сцены, ускоряют обновление света и частиц.\nРежим экономии уменьшает нагрузку на видеокарту.")));
            motion.Draw = g => {
                g.Clear(motion.Hover ? Raised : Panel);
                Caption(g, Ui.T("Frame prediction", "Генерация пар"), 4, 9, 154, 25, 15, Bright, true, 1);
                Caption(g, synthesize ? Ui.T("Test · On", "Тест · вкл") : Ui.T("Test · Off", "Тест · выкл"), 4, 36, 154, 25, 15, Accent, true, 1);
            };
            effects.Draw = g => {
                g.Clear(effects.Hover ? Raised : Panel);
                Caption(g, Ui.T("VR effects", "Эффекты VR"), 4, 9, 154, 25, 15, Bright, true, 1);
                Caption(g, fullFX ? Ui.T("Full", "Полные") : Ui.T("Economy", "Экономия"), 4, 36, 154, 25, 15, Accent, true, 1);
            };
            shadows = LocalButton(() => Ui.T("Shadows", "Тени"), () => { if (familyRequested) EditGraphics(); else { SetShadows(!fastShadows); SaveQuick(); } });
            OnLanguage(delegate {
                shadows.AccessibleDescription = Ui.T("Fast shadows increase local shadow detail in VR.\n", "В VR быстрые тени повышают детализацию локальных теней.\n") +
                    Ui.T("Choose Stable if you see banding. Conventional shadow maps need more GPU resources.", "Если появятся полосы, выберите «Стабильные». Обычные карты теней требуют больше ресурсов.");
                tip.SetToolTip(shadows, shadows.AccessibleDescription);
            });
            SetShadows(false);
            shadows.Draw = g => {
                g.Clear(shadows.Hover ? Raised : Panel);
                Caption(g, Ui.T("SHADOWS", "ТЕНИ"), 10, 3, 118, 20, 12, Mid, true);
                Caption(g, fastShadows ? Ui.T("Fast", "Быстрые") : Ui.T("Stable", "Стабильные"), 10, 22, 107, 25, 15, Accent, true);
                Caption(g, "›", 117, 22, 14, 25, 16, fastShadows ? Accent : Bright, true);
            };
            lighting = LocalButton(() => Ui.T("Lightweight lighting", "Облегчённый свет"), () => { if (familyRequested) EditGraphics(); else { SetLighting(!liteLighting); SaveQuick(); } });
            OnLanguage(delegate {
                lighting.AccessibleDescription = Ui.T("Disables Lumen and reflections when launching in VR.\n", "При запуске в VR отключает Lumen и отражения.\n") +
                    Ui.T("Keeps the per-eye resolution. Scene brightness may change.", "Сохраняет разрешение каждого глаза, но может изменить яркость сцены.");
                tip.SetToolTip(lighting, lighting.AccessibleDescription);
            });
            SetLighting(false);
            lighting.Draw = g => {
                g.Clear(lighting.Hover ? Raised : Panel);
                Caption(g, Ui.T("LIGHTING", "ЛЁГКИЙ СВЕТ"), 10, 3, 126, 20, 12, Mid, true);
                Caption(g, liteLighting ? Ui.T("No Lumen", "Без Lumen") : "Lumen",
                    10, 22, 88, 25, 15, liteLighting ? Accent : Bright, true);
                Stroke(g, liteLighting ? Accent : Faint, 16, 108,34, 126,34);
                using (var knob = new SolidBrush(liteLighting ? Ink : Canvas))
                    g.FillEllipse(knob, Rect(liteLighting ? 121 : 103, 29, 10, 10));
            };
            setup.Draw = g => {
                g.Clear(setup.Hover && setup.Enabled ? Raised : Panel);
                Caption(g, setup.Text, 0, 0, 188, 28, 13, setup.Enabled ? Accent : Faint, true, 1);
            };
            for (int i = 0; i < tabs.Length; i++) {
                int index = i; tabs[i].Draw = g => DrawTab(g, index);
            }
            for (int mode=0;mode<2;++mode) for (int i=0; i<files.Games.Length; ++i) {
                bool shared=mode==1;
                string key = files.Games[i].Key;
                string path = GraphicsPreferences.FilePath(settingsDir,shared,key);
                var preferences = GraphicsPreferences.Read(path,shared && cinematic.Checked,shared && gameScale[i],shared);
                stored[mode][i] = preferences;
                var active=working[mode][i]=preferences.Copy();
                if (shared) {
                    active.ApplyStartup(family?density:null,family?latency:null,key);
                    ValidateVendor(active,key);
                }
            }
            stereo.Draw = g => DrawMode(g, stereo, 4, familyRequested ?
                ((Current.Dense ? Ui.T("Scene +23%", "Сцена +23%") : "XR 100%") +
                    (Current.Mirror ? Ui.T(" · mirror up to ", " · зеркало до ") + Current.Rate + " FPS" : Ui.T(" · mirror off", " · без зеркала"))) :
                adapterPresent ? Ui.T("Launch Steam and OpenXR together.", "Steam и OpenXR запустятся вместе.") : Game.AdapterHint);
            foreach(var quick in new[]{quality,shadows,lighting}) {
                var draw=quick.Draw;
                directTiles.Add(delegate { quick.Draw=draw; });
            }
            RenderMode();
            desktopTest.Draw = g => {
                g.Clear(desktopTest.Enabled && desktopTest.Hover ? Raised : Panel);
                Caption(g, desktopTest.Text, 0, 10, 162, 28, 16, desktopTest.Enabled ? Accent : Faint, true, 1);
                Caption(g, Ui.T("On monitor", "На мониторе"), 0, 37, 162, 24, 14, desktopTest.Enabled ? Mid : Faint, false, 1);
            };
            theater.Draw = g => DrawMode(g, theater, 0, Ui.T("Large screen. Use a keyboard or gamepad.", "Большой экран. Клавиатура или геймпад."));
            room.Draw = g => DrawMode(g, room, 1, Ui.T("Check your hands without starting the game.", "Проверьте положение кистей без запуска игры."));
            wrist.Draw = g => {
                g.Clear(wrist.Hover ? Raised : Panel);
                Caption(g, wrist.Text, 0, 10, 162, 28, 16, Bright, true, 1);
                Caption(g, "−" + (-wristAngle) + "°   ›", 0, 37, 162, 24, 16, Accent, true, 1);
            };
            monitor.Draw = g => DrawMode(g, monitor, 2, Ui.T("Launch via Steam without a headset.", "Обычный запуск через Steam без шлема."));
            end.Draw = g => DrawMode(g, end, 3, session != null && session.ScreenTest ?
                Ui.T("Restore the normal camera and leave the game open.", "Вернуть обычную камеру и оставить игру открытой.") : session != null && session.Game != null ?
                Ui.T("The game window will stay open.", "Окно игры останется открытым.") : Ui.T("Close the stereo scene and disconnect from OpenXR.", "Закрыть стереосцену и отключиться от OpenXR."));
            refresh.Draw = g => {
                g.Clear(refresh.Hover && refresh.Enabled ? Raised : Panel);
                Caption(g, refresh.Text, 0, 0, 90, 40, 14, refresh.Enabled ? Bright : Faint, true, 1);
            };
            foreach (Control c in Controls) { c.BackColor = Canvas; c.TabIndex = Controls.GetChildIndex(c); }
            using (Graphics g = CreateGraphics()) LayoutAt(g.DpiX / 96f);
            int preferred=Preference.Read(gameFile)=="1"?1:0;
            int initial=!files.Games[preferred].Installed&&files.Games[1-preferred].Installed?1-preferred:preferred;
            SelectGame(initial,false);
        }
        static void ValidateVendor(GraphicsPreferences profile,string key){
            if (profile.Vendor!=null && (!ProviderStatus.Geometry(profile) ||
                !new ProviderStatus(AppDomain.CurrentDomain.BaseDirectory,key,profile.Vendor).Ready)) profile.Vendor=null;
        }
        void OnLanguage(Action refreshText) {
            localize.Add(refreshText);
            refreshText();
        }
        internal void SwitchLanguage(bool russian) {
            if (session!=null || setupBusy || closing || russian==Ui.Russian) return;
            bool savedLanguage=Ui.Choose(settingsDir,russian);
            note=savedLanguage ? null : Ui.T("Could not save the language. This choice lasts until you close the launcher.",
                "Не удалось сохранить язык. Выбор действует до закрытия лаунчера.");
            hasWarning=!savedLanguage;
            vrIssue=files.VrIssue;
            RenderMode();
            LoadGraphics();
            Sync();
        }
        void RenderMode() {
            foreach (var update in localize) update();
            WristHint();
            stereo.Text=stereo.AccessibleName=familyRequested ? Ui.T("Launch VR · Shared scene", "Запустить VR · общая сцена") : Ui.T("Launch in VR", "Запустить в VR");
            tip.SetToolTip(stereo,familyRequested ? Ui.T("Close both games first. Steam will launch the selected game in stereo.", "Сначала закройте обе игры. Steam запустит выбранную игру в стерео.") :
                Ui.T("Open the selected game in Steam and connect the headset.", "Открыть выбранную игру в Steam и подключить шлем."));
            for (int i=0;i<renderers.Length;++i)
                renderers[i].AccessibleName=renderers[i].Text + (familyRequested==(i==1) ? Ui.T(", selected", ", выбрано") : "");
            if (familyRequested) {
                FamilyTile(quality,Ui.T("SHARPNESS", "ЧЁТКОСТЬ"),() => GraphicsDialog.Details[Current.Detail]);
                FamilyTile(shadows,Ui.T("GPU QUEUE", "ОЧЕРЕДЬ"),() => GraphicsDialog.Queues[Array.IndexOf(GraphicsPreferences.Policies,Current.Latency)]);
                FamilyTile(lighting,Ui.T("FRAME GEN", "ГЕНЕРАЦИЯ"),() => Current.Motion ? Ui.T("RCVR · Test", "RCVR · тест") : ProviderStatus.Name(Current.Vendor));
            } else foreach (var restore in directTiles) restore();
        }
        internal void SwitchRenderer(bool family) {
            if (session!=null || setupBusy || family==familyRequested) return;
            familyRequested=family;
            note=null;hasWarning=false;
            RenderMode();LoadGraphics();Sync();
        }
        void FamilyTile(ActionButton button, string heading, Func<string> value) {
            button.Text = button.AccessibleName = heading;
            button.AccessibleDescription = Ui.T("Open VR graphics settings", "Открыть настройки графики VR");
            button.Enabled = true;
            tip.SetToolTip(button,button.AccessibleDescription);
            button.Draw = g => {
                g.Clear(button.Hover ? Raised : Panel);
                int width = (int)Math.Round(button.Width / scale);
                Caption(g,heading,10,3,width-15,20,12,Mid,true);
                Caption(g,value(),10,22,width-30,25,15,Accent,true);
                Caption(g,"›",width-19,22,14,25,16,Bright,true);
            };
        }
        void LoadGraphics() {
            loadingGraphics = true;
            try {
                tier = Array.IndexOf(sizes,familyRequested ? Session.FullXRRequest : Current.Eye);
                if (familyRequested) {
                    ValidateVendor(Current,Chosen.Key);
                    gameScale[selected] = scale80.Checked = Current.Scale80;
                    cinematic.Checked = Current.Cinema;
                } else {
                    QualityHint();
                    SetLighting(Current.LiteLighting);
                    SetShadows(Current.FastShadows);
                    synthesize = Current.Motion;
                    fullFX = Current.FullFX;
                }
            } finally { loadingGraphics = false; }
            Invalidate(true);
        }
        void SaveQuick() {
            if (Current == null || loadingGraphics || session != null) return;
            if (familyRequested) {
                Current.Cinema = cinematic.Checked;
                Current.Scale80 = scale80.Checked;
                if (!ProviderStatus.Geometry(Current)) Current.Vendor=null;
                lighting.Invalidate();
            } else {
                Current.Eye = sizes[tier];
                Current.LiteLighting = liteLighting;
                Current.FastShadows = fastShadows;
                Current.Motion = synthesize;
                Current.FullFX = fullFX;
            }
            StoreGraphics(false,false);
        }
        void StoreGraphics(bool densityChanged, bool latencyChanged) {
            var next = Current.Copy();
            if (!densityChanged) next.Dense = saved[selected].Dense;
            if (!latencyChanged) next.Latency = saved[selected].Latency;
            saved[selected] = next;
            string path = GraphicsPreferences.FilePath(settingsDir,familyRequested,Chosen.Key);
            if (!next.Save(path,familyRequested)) {
                note = Ui.T("Could not save this profile. Settings will last until you close the launcher.", "Не удалось записать профиль. Выбор действует до закрытия лаунчера.");
                hasWarning = true;
            } else Current.LegacyFamily=saved[selected].LegacyFamily=false;
            Invalidate();
        }
        void EditGraphics() {
            if (session != null || setupBusy) return;
            using (var editor = new GraphicsDialog(Chosen, familyRequested, Current)) {
                if (editor.ShowDialog(this) != DialogResult.OK) return;
                CommitGraphics(editor);
            }
        }
        internal void CommitGraphics(GraphicsDialog editor) {
            profiles[selected] = editor.Value.Copy();
            LoadGraphics();
            StoreGraphics(editor.EditedDensity,editor.EditedLatency);
        }
        CheckBox FamilyOption(string name, Func<string> title, Func<string> secondLine, Func<string> description) {
            var box = new CheckBox {
                Name = name,
                Cursor = Cursors.Hand, FlatStyle = FlatStyle.Flat
            };
            OnLanguage(delegate {
                box.AccessibleName=box.Text=title()+" "+secondLine();
                box.AccessibleDescription=description();
                tip.SetToolTip(box,box.AccessibleDescription);
            });
            box.Paint += delegate(object sender, PaintEventArgs e) {
                var g = e.Graphics;
                g.Clear(box.ClientRectangle.Contains(box.PointToClient(Cursor.Position)) ? Raised : Panel);
                Caption(g, title(), 41, 12, 118, 24, 15, Bright, true);
                Caption(g, secondLine(), 41, 34, 118, 24, 15, Bright, true);
                Fill(g, box.Checked ? Accent : Mid, 12, 27, 19, 19);
                if (box.Checked) Stroke(g, Ink, 2.4f, 16,36, 20,40, 27,32);
                else Fill(g, Canvas, 14, 29, 15, 15);
                if (box.Focused) ControlPaint.DrawFocusRectangle(g, Rectangle.Inflate(box.ClientRectangle,-4,-4));
            };
            Controls.Add(box);
            return box;
        }
        void WristHint() {
            wrist.AccessibleName = wrist.Text + ", " + wristAngle + "°";
            wrist.Invalidate();
        }
        internal void NextWrist() {
            if (session != null) return;
            wristAngle = wristAngle == -20 ? -60 : wristAngle + 5;
            WristHint();
            if (!Preference.Save(wristFile, wristAngle)) {
                note = Ui.T("Could not save the wrist angle. It will last until you close the launcher.", "Не удалось сохранить наклон кистей. Он действует до закрытия лаунчера.");
                Invalidate();
            }
        }
        internal void SetShadows(bool fast) {
            if (session != null) return;
            fastShadows = fast;
            shadows.AccessibleName = shadows.Text + (fast ? Ui.T(", fast", ", быстрые") : Ui.T(", stable", ", стабильные"));
            shadows.Invalidate();
        }
        internal void SetLighting(bool enabled) {
            if (session != null) return;
            liteLighting = enabled;
            lighting.AccessibleName = lighting.Text + (enabled ? Ui.T(", on", ", включён") : Ui.T(", off", ", выключен"));
            lighting.Invalidate();
        }
        internal void NextQuality() {
            if (session != null || familyRequested) return;
            tier = (tier + 1) % sizes.Length;
            QualityHint();
            SaveQuick();
        }
        void QualityHint() {
            bool detail = sizes[tier] == Session.DetailRequest;
            bool full = sizes[tier] == Session.FullXRRequest || sizes[tier] == 110;
            quality.AccessibleName = Ui.T("Per-eye camera, ", "Камера на глаз, ") + tiers[tier] +
                (full || detail || sizes[tier] == 0 ? Ui.T(", headset recommendation", ", по рекомендации шлема") : ", " + sizes[tier] + Ui.T(" by ", " на ") + sizes[tier]);
            string surface = detail ? Ui.T("Direct · up to 125% on each axis, up to 8.7 million pixels per eye.\n", "Direct · до 125% по каждой оси, до 8,7 млн пикселей на глаз.\n") +
                Ui.T("Experimental. NVIDIA error 153 has occurred on exit.\n", "Экспериментальный режим. При выходе зарегистрированы ошибки NVIDIA 153.\n") +
                Ui.T("XR 100% is recommended and is used without Direct.", "Рекомендуем XR 100%. Без Direct используется XR 100%.") :
                sizes[tier]==110 ? Ui.T("Direct · up to 110% per axis, capped at 2560. A local neural network restores detail.\nRequires more GPU power. Uses XR 100% without Direct.", "Direct · до 110% по каждой оси, предел 2560. Локальная нейросеть восстанавливает детали.\nТребует больше ресурсов GPU. Без Direct используется XR 100%.") :
                full ? Ui.T("Full OpenXR recommendation, up to 2560 pixels on each axis.\n", "Полный размер по рекомендации OpenXR, до 2560 пикселей по каждой оси.\n") +
                Ui.T("Larger frames use more VRAM and GPU time. FPS may drop.", "Большие кадры требуют больше видеопамяти и времени GPU. FPS может снизиться.") :
                sizes[tier] == 0 ? Ui.T("OpenXR recommendation, up to 3.69 million pixels per eye.", "По рекомендации OpenXR, до 3,69 млн пикселей на глаз.") :
                surfaces[tier] == null ? Ui.T("Keeps the current game window size.", "Размер игрового окна сохраняется.") :
                Ui.T("Target window size for both eyes during gameplay ", "В уровне целевой размер окна на оба глаза ") + surfaces[tier] + ".";
            quality.AccessibleDescription = Ui.T("Click to change each camera's resolution.\n", "Нажмите для смены разрешения каждой камеры.\n") + surface +
                Ui.T("\nAfter launch, the actual camera and output sizes per eye appear below.", "\nПосле запуска внизу появятся фактические размеры камеры и выхода на глаз.");
            tip.SetToolTip(quality,quality.AccessibleDescription);
            quality.Invalidate();
        }
        ActionButton LocalButton(Func<string> title, Action run) {
            var button=Add("",run);
            OnLanguage(delegate { button.Text=button.AccessibleName=title(); });
            return button;
        }
        ActionButton Add(string title, Action run) {
            var button = new ActionButton(title, run);
            Controls.Add(button);
            return button;
        }
        internal void LayoutAt(float factor) {
            scale = factor;
            ClientSize = new Size(P(W), P(H));
            setup.Bounds = Rect(246, 78, 188, 28);
            tabs[0].Bounds = Rect(30, 111, 310, 46); tabs[1].Bounds = Rect(340, 111, 310, 46);
            renderers[0].Bounds = Rect(186,166,224,36);
            renderers[1].Bounds = Rect(415,166,235,36);
            stereo.Bounds = Rect(30, 214, 450, 65); desktopTest.Bounds = Rect(488, 214, 162, 65);
            theater.Bounds = Rect(30, 285, 450, 65);
            motion.Bounds = Rect(488, 285, 162, 65);
            if (cinematic != null) cinematic.Bounds = motion.Bounds;
            room.Bounds = Rect(30, 356, 450, 65); wrist.Bounds = Rect(488, 356, 162, 65);
            end.Bounds = Rect(30, 421, 620, 73);
            monitor.Bounds = Rect(30, 427, 450, 65);
            effects.Bounds = Rect(488, 427, 162, 65);
            if (scale80 != null) scale80.Bounds = effects.Bounds;
            quality.Bounds = Rect(189, 558, 162, 51);
            shadows.Bounds = Rect(359, 558, 138, 51);
            lighting.Bounds = Rect(505, 558, 145, 51);
            languages[0].Bounds = Rect(312, 16, 42, 40);
            languages[1].Bounds = Rect(355, 16, 42, 40);
            graphicsButton.Bounds = Rect(407, 16, 143, 40);
            refresh.Bounds = Rect(560, 16, 90, 40);
            Invalidate(true);
        }
        void FitScreen(float dpiScale) {
            // Keep the controls accessible on low-resolution displays with a large Windows text scale.
            Size available = Screen.FromControl(this).WorkingArea.Size;
            float maxWidth = (available.Width - Width + ClientSize.Width) / (float)W;
            float maxHeight = (available.Height - Height + ClientSize.Height) / (float)H;
            LayoutAt(Math.Max(0.75f, Math.Min(dpiScale, Math.Min(maxWidth, maxHeight))));
        }
        protected override void OnLoad(EventArgs e) {
            base.OnLoad(e);
            int dark = 1;
            DwmSetWindowAttribute(Handle, 20, ref dark, sizeof(int));
            FitScreen(scale);
            CenterToScreen();
        }
        protected override void WndProc(ref Message m) {
            base.WndProc(ref m);
            if (m.Msg == 0x02E0 && refresh != null && Visible) FitScreen((m.WParam.ToInt64() & 0xFFFF) / 96f);
        }
        internal void SelectGame(int index,bool remember=true) {
            if (session != null || setupBusy) return;
            selected = index;
            if (settingsDir != null) LoadGraphics();
            else if (familyRequested) scale80.Checked = gameScale[selected];
            note = null; hasWarning = false;
            if (remember && !Preference.Save(gameFile,selected)) {
                note=Ui.T("Game selection will last until you close the launcher.", "Выбор игры действует до закрытия лаунчера.");hasWarning=true;
            }
            Sync();
        }
        internal int SelectedGame {get{return selected;}}
        void Reload() {
            if (session != null) return;
            files = new Inventory(); vrIssue = files.VrIssue; SelectGame(selected,false);
        }
        void CheckFamilyExit() {
            if (closing || familyOwner==null || session!=null) {waitForExit.Stop();return;}
            if (familyOwner.Running()) {familyOwner.Seen();return;}
            if (familyOwner.DispatchPending) return;
            familyOwner=null;waitForExit.Stop();
            if (!hasWarning) note=null;
            Sync();
        }
        void Sync() {
            bool idle = session == null;
            bool familyLaunched=familyOwner!=null;
            if (idle && familyLaunched && !closing) waitForExit.Start();
            refresh.Visible = refresh.Enabled = idle;
            foreach (var language in languages) {
                language.Visible=idle;
                language.Enabled=idle && !setupBusy;
            }
            graphicsButton.Visible = idle;
            graphicsButton.Enabled = idle && !setupBusy;
            for (int i = 0; i < tabs.Length; i++) {
                tabs[i].Enabled = idle && !setupBusy;
                renderers[i].Visible=idle;
                renderers[i].Enabled=idle && !setupBusy;
                tip.SetToolTip(tabs[i], files.Games[i].FileName ?? Ui.T("Game not found in Steam.", "Игра не найдена в Steam."));
            }
            stereo.Visible = desktopTest.Visible = theater.Visible = monitor.Visible = room.Visible = idle;
            if (idle) {
                setupPlan = Chosen.PlanSetup(AppDomain.CurrentDomain.BaseDirectory);
                adapterPresent = setupPlan != Game.Setup.Install && setupPlan != Game.Setup.InstallBoth;
                familyIssue = familyLaunched ? Ui.T("Close the game before starting another session. You can leave the launcher open.", "Закройте игру, чтобы запустить другой сеанс. Лаунчер можно оставить открытым.") :
                    !familyRequested ? null :
                    !Chosen.HasDirect || !adapterPresent ? Game.FamilyDirect :
                    !File.Exists(Chosen.SteamExe) ? Game.FamilySteam : null;
            }
            quality.Visible = lighting.Visible = shadows.Visible = wrist.Visible = idle;
            motion.Visible = effects.Visible = idle && !familyRequested;
            cinematic.Visible = scale80.Visible = idle && familyRequested;
            setup.Visible = idle;
            setup.Enabled = Chosen.Installed && !setupBusy;
            setup.AccessibleName = setup.Text = setupPlan == Game.Setup.AddDirect ? Ui.T("Add Direct", "Добавить Direct") :
                adapterPresent ? Ui.T("Remove adapter", "Снять адаптер") : Ui.T("Install adapter", "Установить адаптер");
            tip.SetToolTip(setup, setupPlan == Game.Setup.AddDirect ? Ui.T("Add RCVR Direct and local ReShade to the installed adapter.", "Добавить RCVR Direct и локальный ReShade к установленному адаптеру.") :
                setupPlan == Game.Setup.Reinstall ? ReinstallHint :
                setupPlan == Game.Setup.RemoveBoth ? Ui.T("Back up and remove the adapter, Direct and local ReShade.", "Сохранить копию и снять адаптер вместе с Direct и локальным ReShade.") :
                adapterPresent ? Ui.T("Back up and remove the selected game's adapter.", "Сохранить копию и снять адаптер выбранной игры.") :
                Ui.T("Install UE4SS 4.0.0 and both cameras in the selected game only.", "Установить UE4SS 4.0.0 и две камеры только в выбранную игру."));
            stereo.Enabled = !familyLaunched && adapterPresent && vrIssue == null && familyIssue == null;
            desktopTest.Enabled = !familyLaunched && adapterPresent && File.Exists(files.Host);
            theater.Enabled = !familyLaunched && Chosen.Installed && vrIssue == null;
            monitor.Enabled = !familyLaunched && Chosen.Installed;
            room.Enabled = vrIssue == null;
            end.Visible = !idle; end.Enabled = !idle && !session.Stopping;
            end.Text = end.AccessibleName = !idle && session.ScreenTest ? Ui.T("End test", "Завершить") : Ui.T("End VR", "Завершить VR");
            string detail = (files.Runtime ?? Ui.T("OpenXR runtime not found", "Среда OpenXR не найдена")) + Environment.NewLine +
                            (files.Loader ?? Ui.T("SteamVR loader not found", "Загрузчик SteamVR не найден"));
            if (note != null) detail = note + Environment.NewLine + detail;
            tip.SetToolTip(this, detail);
            tip.SetToolTip(desktopTest, Ui.T("Two camera views on your monitor. No headset required.", "Два ракурса на мониторе. Шлем не нужен."));
            tip.SetToolTip(refresh, Ui.T("Check installed games and OpenXR", "Проверить установленные игры и OpenXR"));
            Invalidate(true);
        }
        async void ChangeAdapter() {
            if (session != null || setupBusy || preview || !Chosen.Installed) return;
            Game target = Chosen;
            string package = AppDomain.CurrentDomain.BaseDirectory;
            string backup = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                                         "RCVR", "Adapter backups");
            try {
                if (target.Running()) throw new InvalidOperationException(Ui.T("First close ", "Сначала закройте ") + target.Name + ".");
                Game.Setup plan = setupPlan;
                string changed = Ui.T("The installation or package changed. Review the updated action and try again.", "Комплект или установка изменились. Проверьте обновлённое действие и повторите попытку.");
                if (target.PlanSetup(package) != plan) throw new InvalidOperationException(changed);
                bool add = plan == Game.Setup.AddDirect;
                bool remove = plan == Game.Setup.Remove || plan == Game.Setup.RemoveBoth || plan == Game.Setup.Reinstall;
                bool direct = add || plan == Game.Setup.InstallBoth || plan == Game.Setup.RemoveBoth;
                string text = add
                    ? Ui.T("Add Direct to ", "Добавить Direct для ") + target.Name + Ui.T("?\n\nDirect sends both camera views to OpenXR via DirectX 12. Existing UE4SS and adapter scripts will stay in place.", "?\n\nDirect передаёт изображение двух камер в OpenXR через DirectX 12. Установленные UE4SS и скрипты адаптера останутся на месте.")
                    : remove
                    ? Ui.T("Remove the adapter and UE4SS from ", "Снять адаптер и UE4SS для ") + target.Name + Ui.T("?\n\nA backup will be saved in\n", "?\n\nКопия будет сохранена в\n") + backup
                    : Ui.T("Install UE4SS 4.0.0 and the experimental stereo adapter for ", "Установить UE4SS 4.0.0 и экспериментальный мод двух камер для ") + target.Name +
                      Ui.T("?\n\nUE4SS also loads when playing on a monitor. Crashes are possible. ", "?\n\nUE4SS будет загружаться и при обычном запуске игры. Возможны сбои. ") +
                      Ui.T("Disable UEVR auto-injection. You can remove the adapter here after testing.", "Отключите автозапуск UEVR. После проверки можно снять адаптер здесь.");
                if (plan == Game.Setup.Reinstall) text = ReinstallHint + "\n\n" + text;
                if (direct) text += remove
                    ? Ui.T("\n\nRCVR Direct and local ReShade will also be removed.", "\n\nТакже будут сняты RCVR Direct и локальный ReShade.")
                    : Ui.T("\n\nRCVR Direct and ReShade 6.9.1 with add-on support will be installed only for this game and will load on every launch, including desktop mode. A previous standalone DX12 hardware test froze the PC. The game or graphics driver could crash.", "\n\nRCVR Direct и ReShade 6.9.1 с поддержкой дополнений будут установлены только в эту игру и загружаться при каждом её запуске, включая обычный режим. При отдельном аппаратном тесте DX12 ранее завис компьютер. Возможен сбой игры или драйвера.");
                else if (!remove) text += Ui.T("\n\nWindow capture mode. For Direct, place ReShade_Setup_6.9.1_Addon.exe next to the launcher.", "\n\nРежим захвата окна. Для прямой передачи нужен ReShade_Setup_6.9.1_Addon.exe рядом с лаунчером.");
                if (add) text += Ui.T("\n\nRemove adapter will remove both the base adapter and Direct.", "\n\nКнопка «Снять адаптер» затем удалит и базовый адаптер, и Direct.");
                text += Ui.T("\n\nGame folder\n", "\n\nПапка игры\n") + Path.GetDirectoryName(target.FileName) + Ui.T("\n\nThe game will not start automatically.", "\n\nИгра не запустится автоматически.");
                if (MessageBox.Show(this, text, target.Name, MessageBoxButtons.YesNo,
                        direct && !remove ? MessageBoxIcon.Warning : MessageBoxIcon.Question,
                        MessageBoxDefaultButton.Button2) != DialogResult.Yes) return;
                setupBusy = true; Enabled = false; UseWaitCursor = true;
                note = add ? Ui.T("Checking the adapter and adding Direct…", "Проверяем адаптер и добавляем Direct…") :
                    remove ? Ui.T("Backing up and removing the adapter…", "Сохраняем копию и снимаем адаптер…") : Ui.T("Checking files and installing the adapter…", "Проверяем файлы и устанавливаем адаптер…");
                hasWarning = false; Invalidate(true);
                await System.Threading.Tasks.Task.Run(() => {
                    if (target.PlanSetup(package) != plan) throw new InvalidOperationException(changed);
                    if (add) {
                        // The existing base predates this operation. Never roll it back.
                        DirectInstall.Change(target.Key, target.FileName, package, backup, false);
                        return;
                    }
                    if (remove && direct) DirectInstall.Change(target.Key, target.FileName, package, backup, true);
                    Adapter.Change(target.Key, target.FileName, package, backup, remove);
                    if (!remove && direct) {
                        try { DirectInstall.Change(target.Key, target.FileName, package, backup, false); }
                        catch {
                            Adapter.Change(target.Key, target.FileName, package, backup, true);
                            throw;
                        }
                    }
                });
                if (target.HasAdapter == remove || (direct && DirectInstall.Present(target.FileName) == remove))
                    throw new IOException(Ui.T("Check the adapter files in the game folder.", "Проверьте комплект адаптера в папке игры."));
                note = add ? Ui.T("Direct added. Connect your headset and select Launch in VR.", "Direct добавлен. Подключите шлем и нажмите «Запустить в VR».") :
                       remove ? Ui.T("Adapter removed. Backup saved in %LOCALAPPDATA%\\RCVR\\Adapter backups.", "Адаптер снят. Копия в папке %LOCALAPPDATA%\\RCVR\\Adapter backups.") :
                                Ui.T("Adapter installed. Connect your headset and select Launch in VR.", "Адаптер установлен. Подключите шлем и нажмите «Запустить в VR».");
            } catch (Exception ex) {
                note = Ui.T("Could not update the adapter. Hover for details.\n", "Не удалось изменить адаптер. Подробности во всплывающей подсказке.\n") + ex.Message;
                hasWarning = true;
                MessageBox.Show(this, ex.Message, target.Name, MessageBoxButtons.OK, MessageBoxIcon.Warning);
            } finally {
                setupBusy = false; Enabled = true; UseWaitCursor = false; Sync();
            }
        }
        void MonitorOnly() {
            if (session != null || !Chosen.Installed) return;
            try {
                hasWarning = false;
                note = Chosen.OpenSteam() ? Ui.T("Launch request sent to Steam.", "Запрос отправлен в Steam.") : Ui.T("The game is already open.", "Игра уже открыта.");
            } catch (Exception ex) { hasWarning = true; note = ex.Message; }
            Sync();
        }
        void Begin(Game game, bool useStereo = false, bool screenTest = false) {
            if (session != null || (game != null && !game.Installed)) return;
            if (game != null && familyOwner!=null) return;
            note = null; hasWarning = false; vrIssue = files.VrIssue;
            if (screenTest ? !File.Exists(files.Host) : vrIssue != null) { Sync(); return; }
            if (useStereo && (game == null || !game.HasAdapter)) { Sync(); return; }
            try {
                if (familyRequested && useStereo && !screenTest) {
                    foreach (var target in files.Games)
                        if (target.Running()) throw new InvalidOperationException(Game.FamilyRestart);
                }
                Session current = session = NewSession(game, useStereo, screenTest);
                // Dispatch to Steam immediately. Waiting for the headset to
                // have focus before dispatch wastes the entire loading phase.
                current.BeginLaunch(delegate {
                    bool sent = game.OpenSteam(useStereo,current.Family);
                    if (sent && current.Family) familyOwner = game;
                    return sent;
                }, () => current.Start(files, delegate(string message, int exit) {
                    try {
                        BeginInvoke((MethodInvoker)delegate { HostMessage(current, message, exit); });
                    } catch (InvalidOperationException) { /* launcher already closed */ }
                }));
                if (current.Stopping) throw new InvalidOperationException(current.Error);
                if (current.OneClick) {
                    WatchStartup();
                    if (!current.Stopping) startup.Start();
                }
            } catch (Exception ex) {
                if (session != null) { session.Stop(null); session.Dispose(); session = null; }
                note = ex.Message; hasWarning = true;
            }
            Sync();
        }
        void WatchStartup() {
            var current = session;
            if (closing || preview || current == null || !current.OneClick || current.Stopping) {
                startup.Stop();
                return;
            }
            if (current.Captured) {
                if (!current.WindowSeen) { current.WindowSeen=true;current.Game.Seen(); }
                // Counters arrive in bursts. Paint once, not once per line, and
                // never poll for game processes after the first image arrives.
                if ((current.ExpireMetrics(current.Startup.ElapsedMilliseconds) || pendingPaint)
                    && WindowState!=FormWindowState.Minimized) Invalidate();
                pendingPaint = false;
                return;
            }
            if (!current.WindowSeen && current.Game.FindGameWindow(Handle)) {
                current.WindowSeen=true;
                current.Game.Seen();
            }
            // The host enforces its own window/headset timeouts. Avoid
            // continuous process polling after the first frame or a stall.
            if (current.Startup.Elapsed.TotalMinutes>=3) startup.Stop();
            current.Progress();
            Invalidate();
        }
        void HostMessage(Session current, string message, int exit) {
            if (closing || session != current) return;
            if (message == null) {
                startup.Stop();
                hasWarning = current.Error != null || (!current.Stopping && exit != 0);
                note = current.Error ?? (hasWarning ? Ui.T("The host exited with code ", "Хост завершился с кодом ") + exit + "." :
                    current.Family ? Ui.T("Session ended. Close the game before launching again.", "Сеанс завершён. Закройте игру перед следующим запуском.") :
                    current.ScreenTest ? Ui.T("Camera test ended.", "Тест камер завершён.") : Ui.T("VR session ended.", "Сеанс VR завершён."));
                session.Dispose(); session = null; if (wristFile != null) { wristAngle = WristPitch.Read(wristFile); WristHint(); } Sync();
            } else {
                current.Receive(message, () => current.Game.OpenSteam(current.Stereo,current.Family));
                if (current.Stopping) Sync();
                else if (current.OneClick && current.Captured) {
                    pendingPaint = true;
                    if (!startup.Enabled) startup.Start();
                } else Invalidate();
            }
        }
        // Keep the full diagnostic available through the tooltip.
        static string ErrorHint(string raw) {
            if (raw.StartsWith("Family resolution") || raw.StartsWith("Family 16:9"))
                return Ui.T("Unsupported shared scene size. Check your OpenXR resolution.", "Размер общей сцены не поддерживается. Проверьте разрешение в OpenXR.");
            if (raw.StartsWith("Family requires")) return Game.FamilyDirect;
            if (raw.StartsWith("UE stereo")) return Ui.T("No stereo pair from Direct. Close the game and check the adapter and Direct.", "Нет стереопары Direct. Закройте игру и проверьте адаптер и Direct.");
            if (raw.StartsWith("Stereo module is not installed")) return Game.AdapterHint;
            if (raw.StartsWith("Game camera adapter failed")) return Ui.T("Camera adapter error. See UE4SS.log for details.", "Ошибка адаптера камер. Подробности в UE4SS.log.");
            if (raw.StartsWith("Cannot publish game pose")) return Ui.T("Could not send camera poses to the game.", "Не удалось передать положение камер в игру.");
            if (raw.IndexOf("stereo channel", StringComparison.OrdinalIgnoreCase) >= 0)
                return Ui.T("Check the adapter version and access to frame.rcvr. See README.txt.", "Проверьте версию адаптера и доступ к frame.rcvr. См. README.txt.");
            if (raw.StartsWith("Launch from RCVR.exe")) return Ui.T("Start the session through RCVR.exe.", "Запустите сеанс через RCVR.exe.");
            if (raw.StartsWith("Game window not found")) return Ui.T("Game window not found. Check Steam and restore the game window.", "Окно игры не найдено. Проверьте Steam и разверните игру.");
            if (raw.StartsWith("Game window changed")) return Ui.T("Game window changed. Restart this mode.", "Окно игры изменилось. Запустите режим повторно.");
            if (raw.StartsWith("Game image unavailable")) return Ui.T("No game frames. Try borderless windowed mode.", "Нет кадров игры. Попробуйте оконный режим без рамки.");
            if (raw.StartsWith("OpenXR runtime unavailable") || raw.StartsWith("OpenXR initialization"))
                return Ui.T("OpenXR unavailable. Check your headset connection and active runtime.", "OpenXR недоступен. Проверьте подключение шлема и выбранную среду.");
            if (raw.StartsWith("OpenXR session")) return Ui.T("Could not open an OpenXR session. Check your headset.", "Не удалось открыть сеанс OpenXR. Проверьте шлем.");
            if (raw.StartsWith("Cannot load OpenXR loader")) return Ui.T("Could not load OpenXR. Check the SteamVR files.", "Не удалось загрузить OpenXR. Проверьте файлы SteamVR.");
            if (raw.StartsWith("HMD") || raw.StartsWith("Headset not connected"))
                return Ui.T("No headset found. Check the PC connection.", "Не найден шлем. Проверьте подключение к компьютеру.");
            if (raw.StartsWith("Headset not ready")) return Ui.T("No headset response for one minute. Put it on and try again.", "Шлем не ответил за минуту. Наденьте его и повторите запуск.");
            if (raw.StartsWith("Invalid game path")) return Ui.T("Game path changed. Refresh the list.", "Путь к игре изменился. Обновите список.");
            return raw;
        }
        internal Session NewSession(Game game, bool useStereo, bool screenTest) {
            return new Session(game, useStereo, screenTest, sizes[tier], liteLighting, wristAngle,
                fastShadows, synthesize, fullFX, familyRequested, cinematic != null && cinematic.Checked,
                scale80 != null && game == Chosen && scale80.Checked, Current);
        }
        internal void PreviewSession(bool screenTest) {
            if (Visible || (session != null && !preview)) throw new InvalidOperationException("Preview requires a hidden form.");
            if (session != null) session.Dispose();
            preview = true;
            session = NewSession(Chosen, true, screenTest);
            session.BeginLaunch(delegate { return true; }, delegate { });
            string[] messages = screenTest ? new string[] { "READY", "MONO", "STEREO" } :
                new string[] { "WAITING", "RUNTIME " + (files.RuntimeName ?? "OpenXR"),
                               familyRequested ? "FAMILY latency=hybrid" : "CAMERA 1536 1536",
                               familyRequested ? "FAMILY UE viewport test" : "DIRECT",
                               "READY", "CAPTURED", "MONO", "SURFACE 3072 1664", "EYE 1503 1586",
                               familyRequested ? "DIRECT" : "UE EYES", "STEREO", "DIRECT", "STATS 90 60",
                               "P95 0.310 0.121", "AGE95 93.6", "MOTION rate=16.5",
                               "CADENCE period_ms=11.11 real_gaps=90 long=5 p95=22.22 max=33.33" };
            foreach (string line in messages)
                session.Receive(line, delegate { return false; });
            Sync();
        }
        protected override void OnFormClosing(FormClosingEventArgs e) {
            if (setupBusy && e.CloseReason == CloseReason.UserClosing) { e.Cancel = true; return; }
            base.OnFormClosing(e);
            if (e.Cancel) return;
            closing = true;
            if (session != null) session.Stop(null);
        }
        protected override void Dispose(bool disposing) {
            if (disposing) {
                closing = true;
                if (session != null) { session.Stop(null); session.Dispose(); session = null; }
                startup.Dispose();
                waitForExit.Dispose();
                tip.Dispose();
            }
            base.Dispose(disposing);
        }

        void Caption(Graphics g, string text, int x, int y, int w, int h, int px, Color color,
                     bool bold = false, int align = 0) {
            DrawCaption(g,text,Rect(x,y,w,h),px*scale,color,bold,align);
        }
        static void DrawCaption(Graphics g, string text, Rectangle bounds, float pixels, Color color,
                                bool bold, int align) {
            TextFormatFlags flags = TextFormatFlags.NoPadding | TextFormatFlags.VerticalCenter |
                TextFormatFlags.NoPrefix | TextFormatFlags.EndEllipsis | TextFormatFlags.SingleLine;
            if (align == 1) flags |= TextFormatFlags.HorizontalCenter;
            if (align == 2) flags |= TextFormatFlags.Right;
            using (var font = new Font(bold ? "Segoe UI Semibold" : "Segoe UI", pixels, GraphicsUnit.Pixel))
                TextRenderer.DrawText(g, text, font, bounds, color, flags);
        }
        void Fill(Graphics g, Color color, int x, int y, int w, int h) {
            using (var brush = new SolidBrush(color)) g.FillRectangle(brush, Rect(x, y, w, h));
        }
        void Stroke(Graphics g, Color color, float weight, params int[] points) {
            var path = new PointF[points.Length / 2];
            for (int i = 0; i < path.Length; i++)
                path[i] = new PointF(points[i*2] * scale, points[i*2+1] * scale);
            g.SmoothingMode = SmoothingMode.AntiAlias;
            using (var pen = new Pen(color, weight * scale) { LineJoin = LineJoin.Round,
                StartCap = LineCap.Round, EndCap = LineCap.Round }) g.DrawLines(pen, path);
        }
        void DrawTab(Graphics g, int index) {
            bool active = index == selected;
            g.Clear(active ? Rgb(0x1B3936) : tabs[index].Hover && tabs[index].Enabled ? Raised : Panel);
            if (active) Fill(g, Accent, 0, 43, 310, 3);
            Caption(g, tabs[index].Text, 0, 0, 310, 44, 16, active ? Accent : Mid, true, 1);
        }
        void DrawRenderer(Graphics g,int index){
            var button=renderers[index];
            bool active=familyRequested==(index==1);
            g.Clear(active?Rgb(0x1B3936):button.Hover?Raised:Panel);
            using (var dot=new SolidBrush(active?Accent:Faint)) {
                g.SmoothingMode=SmoothingMode.AntiAlias;
                g.FillEllipse(dot,Rect(15,13,10,10));
                if (!active) using(var center=new SolidBrush(button.Hover?Raised:Panel)) g.FillEllipse(center,Rect(17,15,6,6));
            }
            Caption(g,button.Text,33,0,200,36,14,active?Accent:Bright,true);
        }
        void DrawMode(Graphics g, ActionButton button, int mode, string subtitle) {
            bool primary = mode == (stereo.Enabled ? 4 : 0) && button.Enabled;
            bool enabled = button.Enabled, hover = enabled && button.Hover;
            Color icon = primary ? Ink : !enabled ? Faint : mode == 3 ? Warning : Accent;
            g.Clear(primary ? (hover ? Rgb(0x9EFFD5) : Accent) : hover ? Raised : Panel);
            switch (mode) {
                case 0:
                    Stroke(g, icon, 2.3f, 20,46, 22,30, 25,27, 49,27, 52,30, 54,46, 46,46, 40,41, 34,41, 28,46, 20,46);
                    Stroke(g, icon, 2, 29,33, 45,33);
                    break;
                case 1:
                    Stroke(g, icon, 2, 32,51, 22,38, 22,35, 25,34, 31,39, 31,24, 33,22, 36,24, 36,34,
                        36,20, 39,19, 41,21, 41,34, 41,24, 44,22, 46,24, 46,35, 46,29, 49,27, 51,29, 51,43, 46,51, 32,51);
                    break;
                case 2:
                    Stroke(g, icon, 2, 22,43, 22,24, 52,24, 52,43, 22,43);
                    Stroke(g, icon, 2, 37,43, 37,49); Stroke(g, icon, 2, 30,49, 44,49);
                    break;
                case 3: Fill(g, icon, 28, 27, 19, 19); break;
                case 4:
                    Stroke(g, icon, 2, 19,25, 55,25, 55,47, 19,47, 19,25);
                    Stroke(g, icon, 2, 37,25, 37,47);
                    Stroke(g, icon, 2, 23,36, 28,32, 33,36, 28,40, 23,36);
                    Stroke(g, icon, 2, 41,36, 46,32, 51,36, 46,40, 41,36);
                    break;
            }
            int width = mode == 3 ? 620 : 450;
            Caption(g, button.Text, 72, 10, width-130, 28, 18, primary ? Ink : enabled ? Bright : Faint, true);
            Caption(g, subtitle, 72, 37, width-95, 24, 14, primary ? Ink : enabled ? Mid : Faint);
            if (enabled && mode != 3) {
                Stroke(g, icon, 2, width-42,36, width-24,36);
                Stroke(g, icon, 2, width-31,29, width-24,36, width-31,43);
            }
        }
        protected override void OnPaint(PaintEventArgs e) {
            base.OnPaint(e);
            Graphics g = e.Graphics;
            bool active = session != null, screenTest = active && session.ScreenTest;
            Stroke(g, Accent, 4, 33,32, 38,23, 65,23, 71,32, 33,32);
            Stroke(g, Accent, 4, 35,41, 69,41);
            Stroke(g, Accent, 4, 42,49, 62,49);
            Caption(g, "RCVR Native", 87, 13, 158, 44, 25, Bright, true);
            Caption(g, "•  "+Program.Version, 242, 19, 68, 38, 14, Mid, true);
            if (!active) Caption(g,Ui.T("VR RENDERER", "РЕНДЕР VR"),30,166,150,36,13,Mid,true);
            if (active) {
                string status = preview ? Ui.T("Session preview", "Пример сеанса") : session.Stopping ? Ui.T("Ending session", "Завершение") :
                    screenTest ? Ui.T("Camera test", "Тест камер") : session.Ready ? Ui.T("VR session", "Сеанс VR") : Ui.T("Connecting", "Подключение");
                Caption(g,status,343,17,307,39,14,Accent,true,2);
            }
            Fill(g, Edge, 0, 70, W, 1);
            Caption(g, Ui.T("STEAM GAME", "ИГРА В STEAM"), 30, 79, 205, 26, 13, Mid, true);
            Caption(g, Chosen.Installed ? Ui.T("Installed on ", "Установлена на ") + Chosen.FileName.Substring(0, 2) : Ui.T("Game not found", "Игра не найдена"),
                355, 79, 295, 26, 13, Chosen.Installed ? Mid : Warning, false, 2);
            if (active) {
                Caption(g, screenTest ? desktopTest.Text : session.Game == null ? room.Text : session.Stereo ?
                    session.Game.Name + "   ·   " + tiers[tier] + (session.Family ? Ui.T("   ·   Shared scene", "   ·   Общая сцена") :
                    session.LiteLighting ? Ui.T("   ·   No Lumen", "   ·   Без Lumen") : "") : theater.Text,
                    30, 190, 620, 36, 22, Bright, true);
                Caption(g, session.Status, 30, 232, 620, 27, 16, session.Error != null ? Warning : Mid);
            }
            if (screenTest) {
                Caption(g, Ui.T("Two camera views on your monitor. No headset required.", "Два ракурса на мониторе. Шлем не нужен."), 30, 292, 620, 31, 18, Accent, true);
                Caption(g, Ui.T("Menus may show a single view. Load a level to check stereo.", "В меню может отображаться один ракурс. Загрузите игровой уровень."),
                    30, 329, 620, 27, 15, Mid);
            } else if (active && session.OneClick && !session.Captured) {
                Caption(g, Ui.T("STEAM GAME", "ИГРА В STEAM"), 30, 285, 290, 22, 13, Mid, true);
                Caption(g, session.WindowSeen ? Ui.T("Window found", "Окно найдено") : session.SteamSent ? Ui.T("Launching…", "Запускается…") : Ui.T("Waiting for window…", "Ждём окно…"),
                    30, 312, 288, 33, 21, session.WindowSeen ? Accent : Bright, true);
                Caption(g, Ui.T("OPENXR HEADSET", "ШЛЕМ OPENXR"), 340, 285, 284, 22, 13, Mid, true);
                Caption(g, session.Ready ? Ui.T("Connected", "Подключён") : Ui.T("Connecting…", "Подключение…"), 340, 312, 285, 33, 21,
                    session.Ready ? Accent : Bright, true);
                Caption(g, Ui.T("Time since launch   ", "От начала запуска   ") + (int)session.Startup.Elapsed.TotalSeconds + Ui.T(" s", " с"),
                    30, 363, 620, 25, 14, Mid);
            } else if (active && session.OneClick && session.ViewMode == "STEREO") {
                Caption(g,Ui.T("NEW STEREO PAIRS/S", "НОВЫХ СТЕРЕОПАР/С"),30,270,218,23,13,Mid,true);
                Caption(g,session.GameFps ?? "—",30,292,218,47,34,Accent,true);
                Caption(g,Ui.T("OPENXR  ·  FPS", "В OPENXR  ·  КАДРОВ/С"),248,270,218,23,13,Mid,true);
                Caption(g,session.XrFps ?? "—",248,292,218,47,34,Bright,true);
                Caption(g,Ui.T("POSE AGE  ·  P95", "ВОЗРАСТ ПОЗЫ  ·  P95"),466,270,184,23,13,Mid,true);
                Caption(g,session.Age95 ?? "—",466,292,184,47,27,Bright,true);
                Caption(g,Ui.T("Time between new pairs  ·  P95   ", "Интервал между новыми парами  ·  P95   ") + (session.Interval95 ?? "—"),
                    30,349,398,25,14,Mid);
                if (session.StereoMotion)
                    Caption(g,session.MotionUnavailable ? Ui.T("Prediction unavailable", "Прогноз недоступен") : Ui.T("RCVR prediction  ·  pairs/s   ", "Прогноз RCVR  ·  пар/с   ") + (session.GeneratedFps ?? "—"),430,349,220,25,14,Accent,true,2);
                else if(session.Vendor!=null)
                    Caption(g,ProviderStatus.Name(session.Vendor)+" · "+session.VendorState,
                        408,349,242,25,14,session.VendorFallback?Warning:Accent,true,2);
                if (session.Prep != null)
                    Caption(g,Ui.T("VR host  ·  P95     Frame prep  ", "Хост VR  ·  P95     Подготовка кадра  ") + session.Prep + "      GPU  " + session.Gpu,
                        30,376,620,25,14,Mid);
            } else if (active) {
                Caption(g, Ui.T("OPENXR  ·  FPS", "В OPENXR  ·  КАДРОВ/С"), 30, 288, 284, 21, 13, Mid, true);
                Caption(g, session.XrFps ?? "—", 30, 309, 284, 47, 34, Accent, true);
                if (session.OneClick) {
                    Caption(g, Ui.T("DISPLAY MODE", "РЕЖИМ ИЗОБРАЖЕНИЯ"),340,288,310,21,13,Mid,true);
                    Caption(g, session.ViewMode=="MONO" ? Ui.T("Mono", "Моно") : Ui.T("Connecting…", "Подключение…"),340,309,310,47,28,Bright,true);
                } else if (session.Game != null) {
                    Caption(g, Ui.T("GAME WINDOW  ·  NEW FPS", "ОКНО ИГРЫ  ·  НОВЫХ КАДРОВ/С"), 340, 288, 310, 21, 13, Mid, true);
                    Caption(g, session.GameFps ?? "—", 340, 309, 310, 47, 34, Accent, true);
                }
                if (session.Prep != null)
                    Caption(g, Ui.T("VR host  ·  P95     Frame prep  ", "Хост VR  ·  P95     Подготовка кадра  ") + session.Prep + "      GPU  " + session.Gpu,
                        30, 368, 620, 25, 14, Mid);
            }
            string warning = active ? session.Error : note ?? vrIssue;
            string menuHint = Ui.T("Left stick moves the pointer. Right stick scrolls. A selects. B goes back.", "Левый стик — курсор, правый — прокрутка. A — выбор, B — назад.");
            string hint = menuHint;
            if (!active && (familyRequested || familyIssue!=null))
                hint = familyIssue ?? (Current.LegacyFamily && !Current.Dense ?
                    Ui.T("Family now defaults to XR 100% without prediction. Save changes in VR graphics.", "Обновление Family · XR 100% без прогноза. Свой выбор сохраните в «Графика VR».") :
                    Current.Dense ? Ui.T("+23% is on. For standard density, choose XR 100% in VR graphics.", "Включено +23%. Для обычной плотности откройте «Графика VR» → «XR 100%».") :
                    Ui.T("Close both games for Family mode. We recommend 72 Hz and XR 100%.", "Для Family закройте обе игры. Рекомендуем 72 Гц и XR 100%."));
            if (active && session.Ready)
                hint = session.Stereo ? (screenTest ? Ui.T("Use a mouse and keyboard on the monitor.", "На мониторе управляйте мышью и клавиатурой.")
                                               : session.ViewMode == "MONO" ? menuHint
                                               : Ui.T("Hold both stick clicks for 0.8 s to recenter.", "Удерживайте оба стика нажатыми 0,8 с для возврата центра."))
                     : session.Game != null ? Ui.T("Hold both grips for 0.8 s to bring the screen in front of you.", "Удерживайте оба хвата 0,8 с, чтобы вернуть экран перед собой.")
                                             : Ui.T("Hold both grips for 0.8 s to recenter the scene.", "Удерживайте оба хвата 0,8 с, чтобы заново центрировать сцену.");
            if (active && session.ViewMode == "STEREO" && session.Age95 != null)
                hint = Ui.T("Pose age ends at the new stereo pair and excludes headset display time.", "Возраст позы измерен до новой стереопары, без учёта вывода в шлем.");
            if (active && session.OneClick && !session.Captured)
                hint = Ui.T("If Steam asks you to sign in or confirm launch, open its window.", "Если Steam запросит вход или подтверждение запуска, откройте его окно.");
            if (active && session.NeedsFocus)
                hint = Ui.T("Switch to the game window to regain control.", "Чтобы вернуть управление, переключитесь в окно игры.");
            Caption(g, warning != null ? ErrorHint(warning) : hint,
                30, 502, 620, 34, 14, hasWarning || (warning != null && note == null) ? Warning : Mid);
            Fill(g, Edge, 30, 544, 620, 1);
            string runtime = (active ? session.Runtime : null) ?? files.RuntimeName;
            if (!active && runtime!=null && runtime.EndsWith(" (Bundled)", StringComparison.Ordinal))
                runtime = runtime.Substring(0,runtime.Length-" (Bundled)".Length);
            int runtimeWidth = !active ? 151 : session.OneClick ? 198 : 250;
            Caption(g, Ui.T("OPENXR RUNTIME", "СРЕДА OPENXR"), 30, 558, runtimeWidth, 22, 12, Faint, true);
            Caption(g, runtime ?? Ui.T("Not found", "Не найдена"), 30, 578, runtimeWidth, 27,
                runtimeWidth < 250 ? 14 : 15, runtime != null ? Bright : Warning, true);
            if (active && session.OneClick) {
                Caption(g, session.Family ? Ui.T("XR TARGET", "ЦЕЛЬ XR") : Ui.T("CAMERA", "КАМЕРА"), 238, 558, 122, 22, 12, Faint, true);
                Caption(g, session.Camera, 238, 578, 122, 27, 15, Bright, true);
                Caption(g, Ui.T("GAME WINDOW", "ОКНО ИГРЫ"), 372, 558, 143, 22, 12, Faint, true);
                Caption(g, session.Surface ?? "—", 372, 578, 143, 27, 15, Bright, true);
                Caption(g, Ui.T("OUTPUT PER EYE", "ВЫХОД НА ГЛАЗ"), 523, 558, 127, 22, 12, Faint, true);
                Caption(g, session.OutputEye ?? "—", 523, 578, 127, 27, 15, Accent, true);
            } else if (active) {
                Caption(g, Ui.T("LOADER", "ЗАГРУЗЧИК"), 311, 558, 207, 22, 12, Faint, true);
                Caption(g, files.Loader != null ? "SteamVR  ·  x64" : Ui.T("Not found", "Не найден"), 311, 578, 202, 27, 15, Bright, true);
            }
        }
        internal sealed class GraphicsDialog : Form {
            static readonly string[] DetailsEn = { "Soft", "Standard", "Sharp" };
            static readonly string[] DetailsRu = { "Мягкая", "Стандарт", "Чёткая" };
            internal static string[] Details { get { return Ui.Russian ? DetailsRu : DetailsEn; } }
            static readonly string[] QueuesEn = { "Auto", "Game", "Short", "Hybrid", "Smooth" };
            static readonly string[] QueuesRu = { "Авто", "Игра", "Короткая", "Гибрид", "Плавно" };
            internal static string[] Queues { get { return Ui.Russian ? QueuesRu : QueuesEn; } }
            internal GraphicsPreferences Value { get; private set; }
            internal bool EditedDensity, EditedLatency;
            readonly bool family, rc;
            readonly ProviderStatus nvidia, amd;
            readonly string subtitle;
            readonly ActionButton reset, help, apply, cancel;
            readonly CheckBox[] extras;
            readonly List<ActionButton[]> groups = new List<ActionButton[]>();
            readonly Dictionary<int,string> labels = new Dictionary<int,string>();
            readonly List<Action> update = new List<Action>();
            const int WidthBase = 680, HeightBase = 632, LeftEdge = 30, OptionsX = 217;
            const int Gap = 5, Last = 650, ExtrasY = 266, RateY = 451;
            int RowHeight { get { return family ? 34 : 36; } }
            float scale = 1;
            bool showHelp;
            string hintTitle, hintDetail;
            Color hintColor;
            int Px(int n) { return (int)Math.Round(n*scale); }
            Rectangle Box(int x, int y, int w, int h) {
                return Rectangle.FromLTRB(Px(x),Px(y),Px(x+w),Px(y+h));
            }
            void Label(Graphics g, string text, int x, int y, int w, int h, int px, Color color,
                       bool bold=false, int align=0) {
                DrawCaption(g,text,Box(x,y,w,h),px*scale,color,bold,align);
            }
            void Rule(Graphics g, int y) {
                using (var brush = new SolidBrush(Edge)) g.FillRectangle(brush,Box(LeftEdge,y,620,1));
            }
            internal GraphicsDialog(Game game, bool shared, GraphicsPreferences input, string package=null) {
                Value = input.Copy();
                family = shared; rc = game.Key=="rc";
                string baseDir=package??AppDomain.CurrentDomain.BaseDirectory;
                nvidia=new ProviderStatus(baseDir,game.Key,"nvidia");
                amd=new ProviderStatus(baseDir,game.Key,"amd");
                if (!CanUse(Value.Vendor=="amd" ? amd : nvidia) || !ProviderStatus.Valid(Value.Vendor) || Value.Motion)
                    Value.Vendor=null;
                subtitle = game.Name + (shared ? "   ·   Family" : "   ·   Direct");
                Text = Ui.T("VR graphics   •   ", "Графика VR   •   ") + game.Name;
                FormBorderStyle = FormBorderStyle.FixedDialog;
                StartPosition = FormStartPosition.CenterParent;
                ShowIcon = ShowInTaskbar = MaximizeBox = MinimizeBox = false;
                AutoScaleMode = AutoScaleMode.None;
                BackColor = Canvas; ForeColor = Bright;
                DoubleBuffered = true;
                reset = Command("defaults",Ui.T("Defaults", "По умолчанию"),() => {
                    Value = GraphicsPreferences.Defaults(family);
                    EditedDensity = EditedLatency = true;
                    UpdateChoices();
                    Hint(Ui.T("Defaults restored", "Восстановлены исходные значения"),Ui.T("Select Apply to save them for this profile only.", "Нажмите «Применить», чтобы сохранить их только для этого профиля."));
                });
                if (family) {
                    if (rc) Row("density",110,Ui.T("Scene density", "Плотность сцены"),new[]{"XR 100%",Ui.T("Scene +23% · Test", "Сцена +23% · тест")},
                        () => Value.Dense ? 1 : 0, i => { Value.Dense = i==1; EditedDensity=true; },
                        i => i==0 ? Ui.T("Uses the OpenXR recommended scene size.|The final size for each eye appears after launch.", "Размер сцены по рекомендации OpenXR.|Итоговый размер каждого глаза виден после запуска.")
                                   : Ui.T("!About 23% more pixels on each axis.|In Rogue City this needs more VRAM and may lower FPS.", "!Плотность выше примерно на 23% по каждой оси.|Режим Rogue City требует больше видеопамяти и может снизить FPS."));
                    else labels[110] = Ui.T("Scene density", "Плотность сцены");
                    Row("scale",149,Ui.T("UE rendering", "Рендер UE"),new[]{Ui.T("Game scale", "Масштаб игры"),"TAAU 80%"},
                        () => Value.Scale80 ? 1 : 0, i => Value.Scale80 = i==1,
                        i => i==0 ? Ui.T("Uses the game's own resolution settings.|No additional downscaling is applied.", "Без принудительного уменьшения изображения.|Сохраняются настройки разрешения самой игры.")
                                   : Ui.T("!TAAU renders at 80% width and height. Fine details may be lost.|TAAU disables Sharp TAA and is unavailable with DLSS.", "!TAAU рисует 80% ширины и высоты, мелкие детали могут теряться.|При TAAU «Чёткие края TAA» неактивны. TAAU недоступен при DLSS."));
                } else {
                    Row("xr",110,Ui.T("Headset", "По шлему"),new[]{Ui.T("Auto XR", "Авто XR"),"XR 100%","XR+ 110%",Ui.T("125% · Test", "125% · тест")},
                        () => Array.IndexOf(GraphicsPreferences.Eyes,Value.Eye)-5,
                        i => Value.Eye = GraphicsPreferences.Eyes[i+5],
                        i => new[] {
                            Ui.T("OpenXR recommendation, up to 3.69 million pixels per eye.|Choose one setting across Headset and Per eye.", "По рекомендации OpenXR, до 3,69 млн пикселей на глаз.|Выберите один режим в строках «По шлему» и «На глаз»."),
                            Ui.T("Full OpenXR resolution, up to 2560 pixels on each axis.|Larger frames use more VRAM and GPU time.", "Полное разрешение OpenXR, до 2560 пикселей по каждой оси.|Большие кадры требуют больше памяти и времени GPU."),
                            Ui.T("Direct increases density up to 110% and restores detail.|Capped at 2560 pixels per axis. Uses XR 100% without Direct.", "Direct повышает плотность до 110% и восстанавливает детали.|Предел 2560 пикселей по оси. Без Direct применяется XR 100%."),
                            Ui.T("!NVIDIA error 153 has occurred on exit in this mode.|Applies for this launch only. Next time it returns to XR 100%.", "!В этом режиме при выходе наблюдалась ошибка NVIDIA 153.|Только на этот запуск лаунчера. Далее вернётся XR 100%.")
                        }[i]);
                    Row("fixed",153,Ui.T("Per eye", "На глаз"),new[]{"1280²","1536²","1792²","2048²","2560²"},
                        () => Array.IndexOf(GraphicsPreferences.Eyes,Value.Eye),
                        i => Value.Eye = GraphicsPreferences.Eyes[i],
                        i => Ui.T("Fixed camera size of ", "Фиксированная камера ") + GraphicsPreferences.Eyes[i] + " × " + GraphicsPreferences.Eyes[i] + Ui.T(" per eye.|This overrides automatic headset sizing.", " на глаз.|Этот выбор заменяет автоматическую настройку по шлему."));
                }
                Row("detail",family ? 188 : 196,Ui.T("Sharpness", "Чёткость"),Details,() => Value.Detail, i => Value.Detail = i,
                    i => new[] {
                        Ui.T("Softer edges.|Try this if you notice grain or shimmering in motion.", "Мягкие контуры.|Попробуйте при заметной зернистости или ряби в движении."),
                        Ui.T("Standard processing for edges and fine detail.|Preserves the resolution of both eyes.", "Стандартная обработка контуров и мелких деталей.|Этот фильтр сохраняет разрешение обоих глаз."),
                        Ui.T("Stronger edges and fine detail.|Switch back to Standard if the image looks too sharp.", "Выразительнее мелкие детали и границы объектов.|При избытке резкости верните «Стандарт».")
                    }[i]);
                if (family) {
                    Row("cinema",227,Ui.T("Camera effects", "Эффекты камеры"),new[]{Ui.T("No grain", "Без зерна"),Ui.T("Game default", "Как в игре")},
                        () => Value.Cinema ? 1 : 0, i => Value.Cinema = i==1,
                        i => Ui.T("Film grain, motion blur and chromatic aberration.|Game default keeps Unreal Engine camera settings.", "Зерно, размытие в движении и хроматические аберрации.|«Как в игре» оставляет настройки камеры Unreal Engine."));
                    extras = new CheckBox[rc ? 3 : 2];
                    if (!rc) labels[ExtrasY] = Ui.T("Advanced", "Дополнительно");
                    Extra(0,"textures",Ui.T("2.5 GB textures", "Текстуры 2,5 ГБ"),() => Value.Textures, on => Value.Textures=on,
                        Ui.T("!For GPUs with at least 16 GB of VRAM and room to spare.|Temporarily raises the texture cache limit to 2.5 GB.", "!Только для карт с видеопамятью от 16 ГБ и запасом свободной памяти.|Временно увеличивает лимит кеша текстур до 2,5 ГБ."));
                    Extra(1,"taa",Ui.T("Sharp TAA", "Чёткие края TAA"),() => Value.TaaEdges, on => Value.TaaEdges=on,
                        Ui.T("!Catmull-Rom only works with standard TAA at 100% UE scale.|Edges may shimmer in motion.", "!Фильтр Catmull-Rom работает только со штатным TAA при масштабе UE 100%.|Края объектов могут мерцать в движении."), () => !Value.Scale80);
                    if (rc) Extra(2,"pace",Ui.T("72 Hz · Test", "72 Гц · тест"),() => Value.Pace, on => Value.Pace=on,
                        Ui.T("!Caps the game at 72 FPS only if OpenXR confirms 72 Hz.|Does not guarantee 72 FPS. Inactive with VSync or another FPS limit.", "!Ограничивает частоту игры до 72 FPS, только если OpenXR подтверждает 72 Гц.|Не гарантирует 72 кадра/с. При VSync или заданном лимите не действует."));
                    Row("queue",334,Ui.T("GPU queue", "Очередь GPU"),Queues,
                        () => Array.IndexOf(GraphicsPreferences.Policies,Value.Latency),
                        i => { Value.Latency = GraphicsPreferences.Policies[i]; EditedLatency=true; },
                        i => new[] {
                            Ui.T("Auto selects Reflex on supported NVIDIA cards.|Other GPUs keep the game's settings.", "Авто выбирает Reflex на совместимой NVIDIA.|На остальных видеокартах остаются настройки игры."),
                            Ui.T("Leaves latency control to the game.|Use this to compare with Auto.", "Управление задержкой остаётся у игры.|Подходит для сравнения с автоматическим режимом."),
                            Ui.T("Shortens the Unreal Engine frame queue.|Compare pose age and the time between new stereo pairs.", "Сокращает очередь кадров Unreal Engine.|Сравнивайте возраст позы и интервалы между новыми стереопарами."),
                            Ui.T("!Reflex with a short queue is experimental.|AMD uses the short queue only.", "!Reflex + короткая очередь · эксперимент.|На AMD применяется только короткая очередь."),
                            Ui.T("!Auto prioritizes real stereo pairs to reduce repeats.|Our tests showed up to one extra frame of median latency.", "!Режим «Авто» с приоритетом реальных стереопар для снижения повторов.|В наших замерах прибавка к медианной задержке — до одного периода кадра.")
                        }[i]);
                    Row("mirror",412,Ui.T("Mirror right eye", "Правый глаз на ПК"),new[]{Ui.T("Off", "Выкл"),Ui.T("On", "Вкл")},
                        () => Value.Mirror ? 1 : 0, i => Value.Mirror = i==1,
                        i => Ui.T("A separate view for spectators and recording, up to 1280 × 720.|Keeps the headset resolution unchanged.", "Отдельный вид для зрителя и записи, до 1280 × 720.|Разрешение изображения в шлеме сохраняется."));
                    Row("rate",RateY,Ui.T("Mirror rate", "Частота зеркала"),new[]{"30 FPS","36 FPS","60 FPS","72 FPS"},
                        () => Array.IndexOf(GraphicsPreferences.Rates,Value.Rate),
                        i => Value.Rate = GraphicsPreferences.Rates[i],
                        i => Ui.T("Limits monitor refresh rate. Higher rates increase GPU load.|Headset refresh rate is set separately.", "Предел частоты обновления на мониторе.|Чем он выше, тем больше работы у GPU. Частота шлема задаётся отдельно."),
                        () => Value.Mirror);
                } else {
                    Row("light",239,Ui.T("Lighting", "Освещение"),new[]{"Lumen",Ui.T("Lightweight", "Облегчённое")},
                        () => Value.LiteLighting ? 1 : 0, i => Value.LiteLighting = i==1,
                        i => Ui.T("Lightweight disables Lumen and reflections.|Scene brightness may change.", "Облегчённый режим отключает Lumen и отражения.|Яркость сцены может измениться."));
                    Row("shadows",316,Ui.T("Shadows", "Тени"),new[]{Ui.T("Stable", "Стабильные"),Ui.T("Fast", "Быстрые")},
                        () => Value.FastShadows ? 1 : 0, i => Value.FastShadows = i==1,
                        i => Ui.T("Stable shadows are recommended for VR.|Fast shadows can cause banding and flicker.", "Стабильные тени рекомендованы для VR.|В режиме быстрых теней возможны полосы и мерцание."));
                    Row("effects",359,Ui.T("VR effects", "Эффекты VR"),new[]{Ui.T("Full", "Полные"),Ui.T("Economy", "Экономия")},
                        () => Value.FullFX ? 0 : 1, i => Value.FullFX = i==0,
                        i => Ui.T("Full effects restore lens flares and bloom.|Lighting and particles update more often.", "Полные эффекты возвращают блики и свечение сцены.|Освещение и частицы обновляются чаще."));
                }
                Row("motion", family ? 373 : 402, Ui.T("Frame generation", "Генерация кадров"),
                    family ? new[]{Ui.T("Off", "Выкл"),"RCVR","DLSS-G","AMD FI"} : new[]{Ui.T("Off", "Выкл"),Ui.T("RCVR prediction · Test", "Прогноз RCVR · тест")},
                    () => Value.Motion ? 1 : Value.Vendor=="nvidia" ? 2 : Value.Vendor=="amd" ? 3 : 0,
                    i => {Value.Motion = i==1; Value.Vendor=i==2?"nvidia":i==3?"amd":null;},
                    i => new[]{
                        Ui.T("Use real stereo pairs.|See FG check for NVIDIA and AMD test requirements.", "Использовать реальные стереопары.|Условия испытаний NVIDIA и AMD доступны в окне «Проверка FG»."),
                        Ui.T("!RCVR predicts motion for each eye separately.|Ghosting is possible. Real stereo pairs are counted separately.", "!RCVR прогнозирует движение отдельно для каждого глаза.|Возможны шлейфы. Реальные стереопары считаются отдельно."),
                        Ui.T("!Experimental NVIDIA DLSS Frame Generation.|Requires 2112×2376 per eye. The host checks the size at launch.", "!NVIDIA DLSS Frame Generation · эксперимент.|Для двух глаз 2112×2376. Фактический размер хост проверит после запуска."),
                        Ui.T("!Experimental AMD FidelityFX Frame Interpolation.|Requires 2112×2376 per eye. The host checks the size at launch.", "!AMD FidelityFX Frame Interpolation · эксперимент.|Для двух глаз 2112×2376. Фактический размер хост проверит после запуска.")
                    }[i], null, i => i<2 || CanUse(i==2?nvidia:amd));
                help = Command("technology",Ui.T("FG check", "Проверка FG"),ToggleHelp);
                cancel = Command("cancel",Ui.T("Cancel", "Отмена"),() => DialogResult = DialogResult.Cancel);
                apply = Command("apply",Ui.T("Apply", "Применить"),() => DialogResult = DialogResult.OK,true);
                AcceptButton = apply;
                CancelButton = cancel;
                DefaultHint();
                UpdateChoices();
                using (Graphics g = CreateGraphics()) LayoutAt(g.DpiX/96f);
            }
            bool CanUse(ProviderStatus state) {
                return family && state.Ready && ProviderStatus.Geometry(Value);
            }
            void Hint(string title, string second, bool caution=false) {
                hintTitle = title; hintDetail = second;
                hintColor = caution ? Warning : Bright;
                Invalidate(Box(LeftEdge,493,620,67));
            }
            void DefaultHint() {
                if (family && (!CanUse(nvidia)||!CanUse(amd)))
                    Hint(Ui.T("Stereo frame generation   ·   FG check", "Генерация кадров для двух глаз   ·   «Проверка FG»"),
                        !ProviderStatus.Geometry(Value) ? Ui.T("This test needs XR 100% and Game scale.", "Для теста нужны XR 100% и «Масштаб игры».") :
                        Ui.T("Gray options are unavailable. Open FG check for details.", "Серые режимы пока недоступны. Откройте проверку для диагностики."));
                else Hint(Ui.T("Changes apply on the next VR launch.", "Профиль действует при следующем запуске VR."),
                    Ui.T("Each game and renderer has a separate profile.", "Выбор сохраняется отдельно для каждой игры и режима рендера."));
            }
            void Explain(string value) {
                string[] parts = value.TrimStart('!').Split('|');
                Hint(parts[0],parts[1],value[0]=='!');
            }
            void ToggleHelp() {
                showHelp = !showHelp;
                reset.Visible = apply.Visible = cancel.Visible = !showHelp;
                help.Text = help.AccessibleName = showHelp ? Ui.T("Back to settings", "К настройкам") : Ui.T("FG check", "Проверка FG");
                AcceptButton = showHelp ? help : apply;
                CancelButton = showHelp ? null : cancel;
                UpdateChoices();
                Invalidate(true);
            }
            protected override bool ProcessDialogKey(Keys keyData) {
                if (showHelp && keyData==Keys.Escape) { ToggleHelp(); return true; }
                return base.ProcessDialogKey(keyData);
            }
            ActionButton Command(string name, string text, Action run, bool primary=false) {
                var button = new ActionButton(text,run) { Name=name,BackColor=Canvas };
                button.Draw = g => {
                    g.Clear(primary ? (button.Hover ? Color.FromArgb(153,255,207) : Accent) :
                        button.Hover ? Raised : Panel);
                    DrawCaption(g,button.Text,button.ClientRectangle,15*scale,
                        primary ? Ink : button==help ? Accent : Bright,true,1);
                };
                button.TabIndex = Controls.Count;
                Controls.Add(button);
                return button;
            }
            void Extra(int column, string id, string text, Func<bool> read, Action<bool> set,
                       string description, Func<bool> enabled=null) {
                var box = new CheckBox {
                    Name=id, Text=text, AccessibleName=text, TabIndex=ExtrasY*10+column,
                    AccessibleDescription=description.TrimStart('!').Replace('|',' '),
                    BackColor=Canvas, Cursor=Cursors.Hand, FlatStyle=FlatStyle.Flat
                };
                extras[column] = box;
                bool hover = false;
                box.MouseEnter += delegate { hover=true; if (box.Enabled) Explain(description); box.Invalidate(); };
                box.MouseLeave += delegate { hover=false; box.Invalidate(); };
                box.Enter += delegate { Explain(description); };
                box.CheckedChanged += delegate {
                    if (box.Checked==read()) return; // profile reset or initial display
                    set(box.Checked);
                    Explain(description);
                };
                box.Paint += delegate(object sender, PaintEventArgs e) {
                    var g = e.Graphics;
                    bool on = box.Enabled && box.Checked;
                    g.Clear(on ? Rgb(hover ? 0x254942 : 0x1B3936) : hover && box.Enabled ? Raised : Panel);
                    Color mark = !box.Enabled ? Faint : on ? Accent : Mid;
                    using (var brush = new SolidBrush(mark)) g.FillRectangle(brush,Box(12,9,16,16));
                    if (box.Checked) {
                        g.SmoothingMode = SmoothingMode.AntiAlias;
                        using (var pen = new Pen(Ink,2*scale) { LineJoin=LineJoin.Round })
                            g.DrawLines(pen,new[]{new Point(Px(15),Px(17)),new Point(Px(19),Px(21)),new Point(Px(25),Px(13))});
                    } else using (var brush = new SolidBrush(Canvas)) g.FillRectangle(brush,Box(14,11,12,12));
                    Label(g,text,38,0,170,RowHeight,14,!box.Enabled ? Faint : on ? Accent : Bright,true);
                    if (box.Focused) ControlPaint.DrawFocusRectangle(g,Rectangle.Inflate(box.ClientRectangle,-3,-3));
                };
                Controls.Add(box);
                update.Add(() => {
                    box.Visible = !showHelp;
                    box.Enabled = !showHelp && (enabled==null || enabled());
                    box.Checked = read();
                    box.Invalidate();
                });
            }
            void Row(string id, int y, string title, string[] options, Func<int> read, Action<int> set,
                     Func<int,string> explain, Func<bool> enabled=null,Func<int,bool> choice=null) {
                labels[y] = title;
                var group = new ActionButton[options.Length];
                groups.Add(group);
                for (int i=0; i<options.Length; ++i) {
                    int index = i;
                    string description = explain(index);
                    var item = new ActionButton(options[i],() => {
                        if(choice!=null && !choice(index))return;
                        bool hadVendor=Value.Vendor!=null;
                        set(index);
                        bool incompatible=hadVendor && Value.Vendor!=null && !ProviderStatus.Geometry(Value);
                        if (incompatible) Value.Vendor=null;
                        UpdateChoices();
                        if (incompatible) Hint(Ui.T("Frame generation is off for this resolution.", "Генерация отключена для выбранной геометрии."),
                            Ui.T("Restore XR 100% and Game scale to select it again.", "Для повторного выбора верните XR 100% и «Масштаб игры»."),true);
                        else Explain(description);
                    }) { Name=id+i, BackColor=Canvas, AccessibleRole=AccessibleRole.RadioButton,
                        AccessibleDescription=description.TrimStart('!').Replace('|',' ') };
                    group[i] = item;
                    item.Draw = g => {
                        bool active = read()==index;
                        g.Clear(active && item.Enabled ? Rgb(item.Hover ? 0x254942 : 0x1B3936) :
                            item.Hover && item.Enabled ? Raised : Panel);
                        if (active) {
                            int edge = Math.Max(1,Px(2));
                            using (var mark = new SolidBrush(item.Enabled ? Accent : Faint))
                                g.FillRectangle(mark,0,item.Height-edge,item.Width,edge);
                        }
                        DrawCaption(g,item.Text,item.ClientRectangle,14*scale,!item.Enabled ? Faint :
                            active ? Accent : Bright,true,1);
                    };
                    item.MouseEnter += delegate { if (item.Enabled) Explain(description); };
                    item.Enter += delegate { Explain(description); };
                    item.PreviewKeyDown += delegate(object sender,PreviewKeyDownEventArgs e) {
                        if (e.KeyCode==Keys.Left || e.KeyCode==Keys.Right) e.IsInputKey=true;
                    };
                    item.KeyDown += delegate(object sender,KeyEventArgs e) {
                        if (e.KeyCode!=Keys.Left && e.KeyCode!=Keys.Right) return;
                        int target=index;
                        do { target=(target+(e.KeyCode==Keys.Left?-1:1)+group.Length)%group.Length; }
                        while (target!=index && !group[target].Enabled);
                        group[target].Focus();
                        group[target].PerformClick();
                        e.Handled=e.SuppressKeyPress=true;
                    };
                    item.TabIndex = y*10+i;
                    item.Tag = y;
                    Controls.Add(item);
                }
                update.Add(() => {
                    int value = read();
                    for (int i=0; i<group.Length; ++i) {
                        var item = group[i];
                        item.Visible = !showHelp;
                        item.Enabled = !showHelp && (enabled==null || enabled()) && (choice==null || choice(i));
                        item.TabStop = i==value || (i==0 && (value<0 || value>=group.Length));
                        item.AccessibleName = title + ", " + options[i] + (i==value ? Ui.T(", selected", ", выбрано") : "") +
                            (!showHelp&&!item.Enabled&&choice!=null ? Ui.T(", unavailable, see FG check", ", недоступно, см. Проверка FG") : "");
                        item.Invalidate();
                    }
                });
            }
            void UpdateChoices() {
                foreach (var sync in update) sync();
                Invalidate();
            }
            internal void LayoutAt(float factor) {
                scale = factor;
                ClientSize = new Size(Px(WidthBase),Px(HeightBase));
                reset.Bounds = Box(494,19,156,40);
                help.Bounds = Box(LeftEdge,574,166,42);
                cancel.Bounds = Box(346,574,138,42);
                apply.Bounds = Box(494,574,156,42);
                help.TabIndex = 5000; cancel.TabIndex = 5001; apply.TabIndex = 5002;
                if (family) {
                    int start = rc ? LeftEdge : OptionsX, span = Last-start+Gap;
                    for (int i=0; i<extras.Length; ++i) {
                        int x = start + span*i/extras.Length;
                        int end = start + span*(i+1)/extras.Length - Gap;
                        extras[i].Bounds = Box(x,ExtrasY,end-x,RowHeight);
                    }
                }
                foreach (var group in groups) {
                    int span = Last-OptionsX+Gap;
                    for (int i=0; i<group.Length; ++i) {
                        int x = OptionsX + span*i/group.Length;
                        int right = OptionsX + span*(i+1)/group.Length - Gap;
                        group[i].Bounds = Box(x,(int)group[i].Tag,right-x,RowHeight);
                    }
                }
                Invalidate(true);
            }
            void Fit(float factor) {
                Size available = Screen.FromControl(this).WorkingArea.Size;
                float w = (available.Width-Width+ClientSize.Width)/(float)WidthBase;
                float h = (available.Height-Height+ClientSize.Height)/(float)HeightBase;
                LayoutAt(Math.Max(0.75f,Math.Min(factor,Math.Min(w,h))));
            }
            protected override void OnLoad(EventArgs e) {
                base.OnLoad(e);
                int dark = 1;
                DwmSetWindowAttribute(Handle,20,ref dark,sizeof(int));
                Fit(scale);
                CenterToParent();
            }
            protected override void WndProc(ref Message m) {
                base.WndProc(ref m);
                if (m.Msg==0x02E0 && apply!=null && Visible) Fit((m.WParam.ToInt64()&0xFFFF)/96f);
            }
            protected override void OnPaint(PaintEventArgs e) {
                base.OnPaint(e);
                var g = e.Graphics;
                Label(g,showHelp ? Ui.T("Frame generation check", "Проверка генерации кадров") : Ui.T("VR graphics", "Графика VR"),30,8,454,36,25,Bright,true);
                Label(g,subtitle,30,44,454,22,14,Mid);
                Rule(g,76);
                if (showHelp) { ExplainTech(g); return; }
                Label(g,Ui.T("IMAGE", "ИЗОБРАЖЕНИЕ"),LeftEdge,82,500,24,13,Accent,true);
                Label(g,family ? Ui.T("MOTION AND RECORDING", "ПЛАВНОСТЬ И ЗАПИСЬ") : Ui.T("EFFECTS AND MOTION", "ЭФФЕКТЫ И ПЛАВНОСТЬ"),LeftEdge,family ? 304 : 286,600,26,13,Accent,true);
                foreach (var entry in labels)
                    Label(g,entry.Value,LeftEdge,entry.Key,OptionsX-LeftEdge-5,RowHeight,15,
                        family && entry.Key==RateY && !Value.Mirror ? Faint : Bright,true);
                if (family && !rc)
                    Label(g,Ui.T("XR 100%   ·   headset recommendation", "XR 100%   ·   по рекомендации шлема"),OptionsX,110,430,RowHeight,15,Mid,true);
                if (!family) {
                    bool experimental = Value.Eye==Session.DetailRequest;
                    Label(g,experimental ? Ui.T("125% · Risk of NVIDIA error 153. Reverts to XR 100% next launch.", "125% · риск ошибки NVIDIA 153. При новом запуске вернётся XR 100%.") :
                        Ui.T("XR+, 125% and RCVR prediction require Direct.", "Для XR+, 125% и генерации RCVR нужен Direct."),LeftEdge,445,620,RowHeight,14,experimental ? Warning : Mid);
                }
                Rule(g,495);
                Label(g,hintTitle,LeftEdge,504,620,24,14,hintColor,true);
                Label(g,hintDetail,LeftEdge,529,620,24,14,Mid);
            }
            void ExplainTech(Graphics g) {
                Label(g,Ui.T("Local build test results. This check runs no game or GPU workload.", "Локальные результаты тестов сборки. Проверка не запускает игру или GPU."),
                    LeftEdge,84,620,26,14,Mid);
                ProviderBlock(g,122,nvidia);
                ProviderBlock(g,241,amd);
                HelpBlock(g,366,Ui.T("In-game stereo", "Стерео в игре"),
                    family ? Ui.T("Both eyes need HUD-free color, depth and motion from the same frame.", "Нужны цвет без интерфейса, глубина и движение для обоих глаз из одного кадра.") :
                        Ui.T("Select Family for NVIDIA and AMD. Direct supports RCVR prediction.", "Для NVIDIA и AMD выберите Family в главном окне. В Direct доступен прогноз RCVR."),
                    Ui.T("Test size is 2112 × 2376 per eye. OpenXR size is checked at launch.", "Тестовый размер 2112 × 2376 на глаз. Размер в OpenXR проверяется при запуске."));
                HelpBlock(g,457,Ui.T("Reading the FPS counters", "Как читать FPS"),
                    Ui.T("New pairs count Unreal Engine frames. 72 FPS needs 13.89 ms per pair.", "Счётчик новых пар учитывает кадры Unreal Engine. Для 72 FPS нужно 13,89 мс на пару."),
                    Ui.T("OpenXR may repeat or predict frames. DLSS 5 Neural Rendering is not enabled.", "В OpenXR возможны повторы и прогнозы. DLSS 5 Neural Rendering не подключён."));
            }
            void ProviderBlock(Graphics g,int y,ProviderStatus provider){
                string status=!provider.Ready?Ui.T("Game feed unverified", "Поток игры не проверен"):
                    !family?Ui.T("Available in Family", "Доступен в Family"):!ProviderStatus.Geometry(Value)?Ui.T("Needs XR 100% and game scale", "Нужны XR 100% и масштаб игры"):Ui.T("Available for testing", "Доступен для теста");
                Label(g,provider.Caption,LeftEdge,y,242,25,17,Bright,true);
                Label(g,status,270,y,380,25,14,CanUse(provider)?Accent:Warning,true,2);
                var area=Box(LeftEdge,y+31,620,48);
                string detail=provider.Replay==null ? Ui.T("No confirmed SDK replay test.", "Тест SDK на записи не подтверждён.") :
                    Ui.T("SDK replay test  ·  ", "Тест SDK на записи  ·  ")+provider.Replay;
                using(var font=new Font("Segoe UI",14*scale,FontStyle.Regular,GraphicsUnit.Pixel))
                    TextRenderer.DrawText(g,detail,font,area,Mid,TextFormatFlags.NoPrefix|TextFormatFlags.WordBreak|
                        TextFormatFlags.EndEllipsis|TextFormatFlags.NoPadding);
                Rule(g,y+96);
            }
            void HelpBlock(Graphics g, int y, string title, string line1, string line2) {
                Label(g,title,LeftEdge,y,620,25,17,Accent,true);
                Label(g,line1,LeftEdge,y+29,620,22,14,Bright);
                Label(g,line2,LeftEdge,y+52,620,22,14,Mid);
            }
        }
    }

    internal static class Program {
        internal const string Version = "0.9.22";
        internal const string Brand = "RCVR Native • " + Version;
        [DllImport("user32.dll")] static extern bool SetProcessDpiAwarenessContext(IntPtr context);
        [DllImport("user32.dll")] static extern bool SetProcessDPIAware();

        [STAThread]
        static int Main(string[] args) {
            try { if (!SetProcessDpiAwarenessContext(new IntPtr(-4))) SetProcessDPIAware(); }
            catch (EntryPointNotFoundException) { SetProcessDPIAware(); }
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            if (args.Length != 0) {
                if ((args[0] != "--selftest" && args[0] != "--selftest-ru") || args.Length < 2 || args.Length > 6) return 2;
                Ui.Choose(null,args[0]=="--selftest-ru");
                return SelfTest(args[1], args.Length >= 3 ? args[2] : null, args.Length >= 4 ? args[3] : null,
                    args.Length >= 5 ? args[4] : null, args.Length == 6 ? args[5] : null);
            }
            string settings = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"RCVR");
            Ui.Load(settings);
            bool only;
            using (var guard = new Mutex(true, @"Local\RCVR-Native-Launcher", out only)) {
                if (!only) {
                    MessageBox.Show(Ui.T("The launcher is already open. End the current session and close its window before launching again.", "Лаунчер уже открыт. Завершите текущий сеанс и закройте его окно перед новым запуском."),
                                    Brand, MessageBoxButtons.OK, MessageBoxIcon.Information);
                    return 0;
                }
                bool family = Environment.GetEnvironmentVariable(Session.FamilyFlag) == "1";
                string density = Environment.GetEnvironmentVariable("RCVR_FAMILY_DENSITY");
                string latency = Environment.GetEnvironmentVariable("RCVR_FAMILY_LATENCY");
                // Steam must never inherit VR overrides, even when launched via shell.
                foreach (string flag in GraphicsPreferences.Flags) Environment.SetEnvironmentVariable(flag,null);
                Application.Run(new Launcher(new Inventory(), Path.Combine(settings,"wrist-pitch.txt"), family,
                    Path.Combine(settings,"family-cinematic.txt"), Path.Combine(settings,"family-scale-"),settings,density,latency));
            }
            return 0;
        }
        static void Require(bool ok, string check) {
            if (!ok) throw new InvalidOperationException("Failed " + check);
        }
        static void TestProtocol(Inventory inventory) {
            string vdf = "\"appid\" \"1681430\"\n\"installdir\" \"RoboCop Rogue City\"";
            Require(Inventory.InstallDirectory(vdf, "1681430") == "RoboCop Rogue City", "manifest");
            Require(Inventory.InstallDirectory(vdf, "3527760") == null, "wrong game");
            Require(Inventory.InstallDirectory(vdf.Replace("RoboCop Rogue City", @"..\bad"), "1681430") == null,
                "invalid folder");
            string library = null;
            foreach (var p in Inventory.Pairs("\t\"path\"\t\"E:\\\\Steam Library\"")) library = p.Value;
            Require(library == @"E:\Steam Library", "VDF quoted path");
            Require(inventory.Games[0].Uri == "steam://rungameid/1681430" &&
                    inventory.Games[1].Uri == "steam://rungameid/3527760", "Steam ids");
            int calls = 0;
            Func<bool> steam = delegate { ++calls; return true; };
            foreach (Game game in inventory.Games) {
                int baseline = calls;
                using (var session = new Session(game))
                using (var peer = EventWaitHandle.OpenExisting(session.EventName)) {
                    string start = session.Arguments(@"C:\Open XR\openxr_loader.dll");
                    Require(start == "--theater \"C:\\Open XR\\openxr_loader.dll\" \"" + session.EventName +
                        "\" " + game.Key + " \"" + game.FileName + "\"", "theater arguments");
                    session.Receive("WAITING", steam);
                    session.Receive("RUNTIME Test XR", steam);
                    Require(calls == baseline && session.Runtime == "Test XR", "no game before READY");
                    session.Receive("READY", steam); session.Receive("READY", steam);
                    session.Receive("CAPTURED", steam); session.Receive("STATS 90 60", steam);
                    session.Receive("STEREO", steam);
                    Require(session.ViewMode == null && !session.Stereo, "isolated theater");
                    session.Receive("STATS invalid 6", steam);
                    session.Receive("P95 0.257 -1", steam);
                    Require(session.Prep == Ui.T("0.26 ms", "0,26 мс") && session.Gpu == "—", "host timing");
                    Require(calls == baseline + 1 && session.Captured && session.XrFps == "90" &&
                        session.GameFps == "60" && !peer.WaitOne(0), "READY once and STATS");
                    session.Stop(null);
                    Require(peer.WaitOne(0) && peer.WaitOne(0), "manual stop");
                }
                using (var cancelled = new Session(game)) {
                    cancelled.Stop(null); cancelled.Receive("READY", steam);
                }
                using (var failed = new Session(game)) {
                    failed.Receive("ERROR controller", steam); failed.Receive("READY", steam);
                    Require(failed.Error == "controller" && failed.Stopping, "failure before READY");
                }
                using (var running = new Session(game)) {
                    running.Receive("READY", delegate { return false; });
                    running.Receive("READY", steam);
                    Require(running.Ready && !running.Stopping && calls == baseline + 1, "already running");
                }
            }
            using (var room = new Session(null))
            using (var peer = new Session(null)) {
                Require(room.EventName != peer.EventName && room.EventName.StartsWith(@"Local\RCVR-"), "unique event");
                Require(room.Arguments("loader") == "--room \"loader\" \"" + room.EventName + "\"", "room arguments");
                room.Receive("READY", steam); room.Receive("STATS 72 0", steam);
                Require(calls == 2 && room.XrFps == "72", "room without game");
            }
        }
        static void TestFamily(Inventory inventory) {
            const string host = @"C:\RCVR\RCVR-Host.exe";
            foreach (Game title in inventory.Games) {
                var game = new Game(title.Id,title.Key,title.Name,title.Binary) {
                    FileName=@"D:\Steam\Game\Binaries\Win64\" + title.Binary,
                    SteamExe=@"D:\Steam\Steam.exe"
                };
                var start = game.SteamStartInfo(true,true,true);
                Require(start.FileName==game.SteamExe && !start.UseShellExecute &&
                    start.Arguments=="-applaunch " + game.Id + " -windowed -noborder -emulatestereo" &&
                    start.EnvironmentVariables[Session.FamilyFlag]==null &&
                    start.EnvironmentVariables[Session.CinematicFlag]==null &&
                    start.EnvironmentVariables[Session.ScaleFlag]==null,"family Steam dispatch");
                Require(!game.SteamStartInfo(true,false,true).Arguments.Contains("emulatestereo") &&
                    game.SteamStartInfo(false,false,true).FileName==game.Uri,"ordinary Steam mode");
                bool refused=false;
                try { game.SteamStartInfo(true,true,false); }
                catch (InvalidOperationException) { refused=true; }
                Require(refused,"family must not use a Steam URI");
                using (var vr = new Session(game,true,false,125,true,-35,false,true,true,true)) {
                    var info=vr.HostStartInfo(host,"loader");
                    Require(vr.Family && !vr.LiteLighting && !vr.StereoMotion && vr.Eye==100 &&
                        info.Arguments.EndsWith(" 100 wrist=-35") && info.EnvironmentVariables[Session.FamilyFlag]=="1" &&
                        info.EnvironmentVariables["RCVR_QA_FAMILY"]==null &&
                        info.EnvironmentVariables[Session.CinematicFlag]==null &&
                        info.EnvironmentVariables[Session.ScaleFlag]==null,"family host profile");
                    int launches=0,hosts=0;
                    Func<bool> launch=delegate { ++launches; return true; };
                    vr.BeginLaunch(launch,delegate { ++hosts; });
                    foreach (string line in new[]{"FAMILY UE viewport, no SceneCapture, WGC disabled","READY",
                            "DIRECT","STEREO","SURFACE 4224 2376","EYE 2112 2314"})
                        vr.Receive(line,launch);
                    Require(launches==1 && hosts==1 && vr.SharedGpu && !vr.Stopping &&
                        vr.Status.Contains(Ui.T("Shared scene", "Общая сцена")) && vr.OutputEye=="2112 × 2314","family confirmation");
                    vr.Receive("WINDOW",launch);
                    Require(vr.Stopping && vr.Error!=null,"family rejects window fallback");
                }
                using (var refusedVR = new Session(game,true,family:true)) {
                    int hosts=0;
                    refusedVR.BeginLaunch(delegate { return false; },delegate { ++hosts; });
                    Require(hosts==0 && refusedVR.Stopping && refusedVR.Error==Game.FamilyRestart,
                        "family refuses active or pending game");
                }
                using (var legacy = new Session(game,true,family:true)) {
                    legacy.BeginLaunch(delegate { return true; },delegate {});
                    legacy.Receive("READY",null);
                    Require(legacy.Stopping && legacy.Error!=null,"family refuses legacy host");
                }
                using (var plain = new Session(game,true,cinematic:true,scale80:true))
                using (var preview = new Session(game,true,true,family:true,cinematic:true,scale80:true))
                using (var theater = new Session(game,family:true,cinematic:true,scale80:true))
                using (var room = new Session(null,family:true,cinematic:true,scale80:true))
                    foreach (var other in new[]{plain,preview,theater,room})
                        Require(!other.Family && other.HostStartInfo(host,"loader").EnvironmentVariables[Session.FamilyFlag]==null &&
                            other.HostStartInfo(host,"loader").EnvironmentVariables[Session.CinematicFlag]==null &&
                            other.HostStartInfo(host,"loader").EnvironmentVariables[Session.ScaleFlag]==null,
                            "family isolated from other sessions");
            }
        }
        static void TestCinematic(Inventory inventory) {
            const string host = @"C:\RCVR\RCVR-Host.exe";
            string path = Path.GetTempFileName();
            string old = Environment.GetEnvironmentVariable(Session.CinematicFlag);
            string oldScale = Environment.GetEnvironmentVariable(Session.ScaleFlag);
            string prefix = path + ".scale-";
            try {
                // Simulate an inherited flag. The checkbox alone controls the stereo child.
                Environment.SetEnvironmentVariable(Session.CinematicFlag, "1");
                Environment.SetEnvironmentVariable(Session.ScaleFlag, "80");
                TestFamily(inventory);
                using (var window = new Launcher(inventory, family:true, cinematicPath:path, scalePrefix:prefix)) {
                    var box = window.Controls["cinematic"] as CheckBox;
                    Require(box != null && !box.Checked && box.Text==Ui.T("Camera effects", "Киноэффекты камеры"), "camera default");
                    var scaling = (CheckBox)window.Controls["scale80"];
                    window.SelectGame(0);
                    Require(!scaling.Checked && scaling.Text==Ui.T("UE scale 80%", "Масштаб UE 80%"), "scale default");
                    scaling.Checked = true;
                    window.SelectGame(1);
                    Require(!scaling.Checked, "scale separate per title");
                    window.SelectGame(0);
                    Require(scaling.Checked && !scaling.Bounds.IntersectsWith(box.Bounds), "scale switching");
                    foreach (float factor in new[]{.75f,1f,1.25f,1.5f,2f}) {
                        window.LayoutAt(factor);
                        using (var image = new Bitmap(box.Width, box.Height)) {
                            box.Checked = false;
                            box.DrawToBitmap(image, box.ClientRectangle);
                            Rectangle icon = new Rectangle(0,0,(int)(37*factor),box.Height);
                            int off = CountTextPixels(image,icon);
                            box.Checked = true;
                            box.DrawToBitmap(image, box.ClientRectangle);
                            Require(off > 0 && CountTextPixels(image,icon)>off, "camera checkbox painting");
                        }
                    }
                }
                using (var saved = new Launcher(inventory, family:true, cinematicPath:path, scalePrefix:prefix)) {
                    var box = (CheckBox)saved.Controls["cinematic"];
                    Require(box.Checked, "camera persistence");
                    var scaling = (CheckBox)saved.Controls["scale80"];
                    for (int i=0; i<inventory.Games.Length; ++i) {
                        saved.SelectGame(i);
                        Require(scaling.Checked == (i==0), "scale persisted for selected title");
                        foreach (bool on in new[]{true,false}) {
                            scaling.Checked = on;
                            using (var test = saved.NewSession(inventory.Games[i],true,false))
                                Require(test.HostStartInfo(host,"loader").EnvironmentVariables[Session.ScaleFlag]==(on?"80":null),
                                    "scale host override per game");
                        }
                    }
                    foreach (Game game in inventory.Games) {
                        using (var vr = saved.NewSession(game,true,false))
                            Require(vr.Cinematic && vr.HostStartInfo(host,"loader").EnvironmentVariables[Session.CinematicFlag]=="1",
                                "camera enabled for both games");
                    }
                    box.Checked = false;
                    using (var vr = saved.NewSession(inventory.Games[0],true,false))
                        Require(vr.HostStartInfo(host,"loader").EnvironmentVariables[Session.CinematicFlag]==null,
                            "camera disabled clears inherited override");
                }
                Require(Preference.Read(path)=="0", "camera disabled persists");
                using (var normal = new Launcher(inventory, cinematicPath:path))
                    Require(!normal.Controls["cinematic"].Visible && !normal.Controls["scale80"].Visible,"ordinary launcher hides Family");
            } finally {
                Environment.SetEnvironmentVariable(Session.CinematicFlag, old);
                Environment.SetEnvironmentVariable(Session.ScaleFlag, oldScale);
                foreach (Game game in inventory.Games) File.Delete(prefix + game.Key + ".txt");
                File.Delete(path);
            }
        }
        static void TestStereo(Inventory inventory) {
            // Simulate file presence and Steam dispatch. These tests never write to the games.
            foreach (Game game in inventory.Games) {
                string folder = Path.Combine(@"C:\Test Games", game.Key, @"Game\Binaries\Win64");
                string binary = Path.Combine(folder, game.Binary);
                var bundle = new HashSet<string>(StringComparer.OrdinalIgnoreCase) {
                    binary, Path.Combine(folder, "DWMAPI.dll"), Path.Combine(folder, @"ue4ss\UE4SS.dll")
                };
                foreach (string part in new string[] { "RCVR-v2.txt", "frame.rcvr", @"Scripts\main.lua",
                    @"Scripts\rig.lua", @"Scripts\display.lua", @"Scripts\stream.lua", @"Scripts\avatar.lua", @"Scripts\grasp.lua", @"Scripts\controls.lua", @"Scripts\rcvr_paths.lua" })
                    bundle.Add(Path.Combine(folder, @"ue4ss\Mods\RCVRStereo", part));
                foreach (var file in Adapter.Scripts) bundle.Add(Path.Combine(folder, @"ue4ss\Mods\RCVRStereo\Scripts",file));
                Require(Game.AdapterPresent(binary, bundle.Contains), "complete adapter");
                foreach (string absent in bundle)
                    Require(!Game.AdapterPresent(binary, file => file != absent && bundle.Contains(file)),
                        "partial adapter");
                foreach (bool screen in new bool[] { false, true }) {
                    int launches = 0;
                    Func<bool> steam = delegate { ++launches; return true; };
                    using (var test = new Session(game, true, screen))
                    using (var signal = EventWaitHandle.OpenExisting(test.EventName)) {
                        string expected = (screen ? "--preview " : "--stereo \"C:\\XR Tools\\loader.dll\" ") +
                            "\"" + test.EventName + "\" " + game.Key + " \"" + game.FileName + "\"";
                        if (!screen) expected += " 1536";
                        Require(test.Arguments(screen ? null : @"C:\XR Tools\loader.dll") == expected, "stereo arguments");
                        int hosts = 0;
                        Action host = delegate {
                            Require(launches==(screen?0:1),"Steam dispatch order");
                            ++hosts;
                        };
                        test.BeginLaunch(steam,host);
                        test.BeginLaunch(steam,host);
                        test.Receive("WAITING", steam);
                        Require(hosts==1 && launches==(screen?0:1) && !test.Ready,"single dispatch before READY");
                        test.Receive("READY", steam); test.Receive("READY", steam);
                        foreach (string mode in new string[] {"MONO", "STEREO", "MONO"}) {
                            if (mode=="STEREO") {
                                test.Receive("SURFACE 4224 2376",steam);
                                test.Receive("EYE 2069 2205",steam);
                                test.Receive("EYE capture=2048 output=2069x2205 offsetZ=-8.0",steam);
                                test.Receive("SURFACE requested 4608 2496",steam);
                                test.Receive("SURFACE -200 10",steam);
                                test.Receive("EYE 4096 16385",steam);
                            }
                            test.Receive(mode, steam); test.Receive("STATS 90 60", steam);
                            test.Receive("AGE95 93.6",steam);
                            bool sizes=!screen && mode=="STEREO";
                            Require(test.Surface==(sizes?"4224 × 2376":null) &&
                                test.OutputEye==(sizes?"2069 × 2205":null),"measured surface and eye");
                            Require((test.Age95!=null)==(!screen&&mode=="STEREO"),"latency only for paired VR");
                            Require(test.ViewMode == mode && test.Status.StartsWith(mode), "stable stereo indication");
                        }
                        foreach (string line in new[] { "UE EYES", "STEREO", "DIRECT", "STATS 72 60" })
                            test.Receive(line, steam);
                        Require(test.SharedGpu == !screen && test.UeEyes == !screen &&
                            test.Status.Contains("Unreal Engine") == !screen, "UE texture status survives DIRECT");
                        test.Receive("WINDOW", steam);
                        Require(!test.SharedGpu && !test.UeEyes && !test.Status.Contains("Unreal Engine"), "window fallback");
                        test.Receive("DIRECT", steam);
                        Require(!test.UeEyes && test.Status.Contains("DirectX 12") == !screen, "ordinary Direct");
                        test.Receive("UE EYES", steam);
                        Require(test.Status.Contains("Unreal Engine") == !screen, "late UE texture status");
                        test.Stop(null);
                        Require(launches == 1 && signal.WaitOne(0), "stereo stop");
                    }
                }
                var fake = new Game(game.Id,game.Key,game.Name,game.Binary) {FileName=binary};
                int requests = 0;
                Action dispatch = delegate { ++requests; };
                Require(fake.DispatchOnce(false,dispatch) && !fake.DispatchOnce(false,dispatch) && requests==1,
                    "cold Steam pending");
                using (var auto = new Session(fake,true,false,0)) {
                    Require(auto.Arguments("loader").EndsWith(" 0") && auto.Camera==Ui.T("Auto XR", "Авто XR"),"Auto XR request");
                    auto.Receive("XR_SIZE 2100 2336",null);
                    auto.Receive("CAMERA 0 0",null);
                    Require(auto.Camera==Ui.T("Auto XR", "Авто XR"),"wait for a valid camera size");
                    auto.Receive("CAMERA 1920 1920",null);
                    auto.Receive("CAMERA 16385 128",null);
                    auto.Receive("SURFACE 3840 2160",null);
                    auto.Receive("EYE 1884 2068",null);
                    auto.Receive("MIRROR_SIZE 1280 720",null);
                    Require(auto.Camera=="1920 × 1920" && auto.Surface=="3840 × 2160" &&
                        auto.OutputEye=="1884 × 2068","camera independent of mirror and output");
                    auto.Receive("MONO",null);
                    Require(auto.Camera=="1920 × 1920" && auto.Surface==null && auto.OutputEye==null,
                        "preserve selected camera in menus");
                }
                using (var full = new Session(fake,true,false,Session.FullXRRequest)) {
                    Require(full.Arguments("loader").EndsWith(" 100") && full.Camera=="XR 100%", "full XR request");
                    full.Receive("XR_SIZE 2112 2304 2112 2304",null);
                    full.Receive("CAMERA 100 100",null);
                    Require(full.Camera=="XR 100%", "full XR waits for measured camera");
                    full.Receive("CAMERA 2112 2304",null);
                    full.Receive("SURFACE 4320 2430",null);
                    full.Receive("EYE 2117 2314",null);
                    full.Receive("CAMERA 2561 2304",null);
                    full.Receive("MIRROR_SIZE 1250 720",null);
                    Require(full.Camera=="2112 × 2304" && full.Surface=="4320 × 2430" &&
                        full.OutputEye=="2117 × 2314","full XR camera and output independent");
                    full.Receive("MONO",null);
                    Require(full.Camera=="2112 × 2304" && full.OutputEye==null, "full XR retains camera in menu");
                    full.Receive("CAMERA 2352 2560",null);
                    Require(full.Camera=="2352 × 2560","full XR capped camera");
                    full.Receive("CAMERA 1536 1536",null);
                    Require(full.Camera=="1536 × 1536","full XR fallback measurement");
                }
                using (var detail = new Session(fake,true,false,Session.DetailRequest)) {
                    Require(detail.Arguments("loader").EndsWith(" 125") && detail.Camera==Session.DetailXR,"detail XR startup");
                    detail.Receive("CAMERA 2801 3057",null);
                    detail.Receive("CAMERA 3000 3073",null);
                    Require(detail.Camera=="2801 × 3057","detail XR measured camera and cap");
                }
                using (var running = new Session(fake,true,false,2560)) {
                    Require(running.Arguments("loader").EndsWith(" 2560"),"Super arguments");
                    running.Receive("CAMERA 1920 1920",null);
                    Require(running.Camera=="2560 × 2560","manual camera preset");
                    int hosts=0;
                    running.BeginLaunch(()=>fake.DispatchOnce(true,dispatch),()=>++hosts);
                    running.WindowSeen = true;
                    foreach (string line in new string[] { "WAITING", "READY", "READY", "CAPTURED" })
                        running.Receive(line,delegate { ++requests; return true; });
                    Require(hosts==1 && requests==1 && running.Captured && !running.SteamSent,"reuse open game");
                    running.Receive("UI waiting for foreground game",null);
                    Require(running.NeedsFocus,"focus hint");
                    running.Receive("UI menu",null);
                    Require(!running.NeedsFocus,"focus restored");
                }
                using (var denied = new Session(fake,true)) {
                    denied.BeginLaunch(delegate { throw new IOException("fixture"); },dispatch);
                    denied.Receive("READY",delegate { ++requests; return true; });
                    Require(denied.Stopping && requests==1 && denied.Error.Contains("fixture"),"Steam launch failed safely");
                }
                using (var failed = new Session(fake,true)) {
                    failed.BeginLaunch(()=>fake.DispatchOnce(false,dispatch),delegate { });
                    failed.Receive("ERROR Headset not connected",null);
                    Require(failed.Stopping && requests==2 && !fake.DispatchOnce(false,dispatch),
                        "early host exit does not relaunch the title");
                }
            }
        }
        static void TestWrist(Launcher window, Inventory inventory) {
            string path = Path.GetTempFileName();
            try {
                Require(WristPitch.Read(path) == -40, "empty wrist preference");
                File.WriteAllText(path, "-43");
                Require(WristPitch.Read(path) == -40, "invalid wrist preference");
                window.SetLighting(true);
                foreach (int pitch in new int[] { -35,-30,-25,-20,-60,-55,-50,-45,-40 }) {
                    window.NextWrist();
                    Require(Preference.Save(path, pitch) && WristPitch.Read(path) == pitch, "saved wrist preference");
                    using (var room = window.NewSession(null, false, false))
                    using (var vr = window.NewSession(inventory.Games[0], true, false))
                    using (var preview = window.NewSession(inventory.Games[0], true, true))
                    using (var theater = window.NewSession(inventory.Games[0], false, false)) {
                        string arg = pitch == -40 ? "" : " wrist=" + pitch.ToString(CultureInfo.InvariantCulture);
                        Require(room.Wrist == pitch && vr.Wrist == pitch &&
                            room.Arguments("loader").EndsWith("\"" + arg) &&
                            vr.Arguments("loader").EndsWith(" 0 lite" + arg), "room/game wrist option");
                        Require(!preview.Arguments(null).Contains("wrist=") && !theater.Arguments("loader").Contains("wrist="),
                            "no wrist correction in flat modes");
                    }
                }
                window.SetLighting(false);
            } finally { File.Delete(path); }
        }
        static void TestLighting(Launcher window, Inventory inventory) {
            foreach (Game game in inventory.Games) {
                using (var initial = window.NewSession(game, true, false))
                    Require(!initial.LiteLighting && initial.Eye==0 && initial.Arguments("loader").EndsWith(" 0"), "default Auto XR lighting");
                window.SetLighting(true);
                foreach (int eye in new int[] {0, 100, 110, 125, 1280, 1536, 1792, 2048, 2560}) {
                    using (var vr = window.NewSession(game, true, false)) {
                        string expected = "--stereo \"loader\" \"" + vr.EventName + "\" " + game.Key +
                            " \"" + game.FileName + "\" " + eye.ToString(CultureInfo.InvariantCulture) + " lite";
                        Require(vr.LiteLighting && vr.Eye == eye && vr.Arguments("loader") == expected,
                                "independent lighting for " + eye);
                    }
                    if (eye == Session.FullXRRequest) {
                        using (var room = window.NewSession(null, false, false))
                        using (var theater = window.NewSession(game, false, false))
                        using (var preview = window.NewSession(game, true, true))
                            foreach (var other in new Session[] {room, theater, preview})
                                Require(!other.LiteLighting && !other.Arguments("loader").EndsWith(" 100"),
                                    "full XR only for stereo game");
                    }
                    window.NextQuality();
                }
                using (var room = window.NewSession(null, false, false))
                using (var theater = window.NewSession(game, false, false))
                using (var preview = window.NewSession(game, true, true))
                    foreach (var other in new Session[] {room, theater, preview})
                        Require(!other.LiteLighting && !other.Arguments("loader").EndsWith(" lite"), "VR only");
                window.SetLighting(false);
                using (var normal = window.NewSession(game, true, false))
                    Require(!normal.LiteLighting && normal.Eye==0 && normal.Arguments("loader").EndsWith(" 0"), "lighting reset");
            }
        }
        static int CountTextPixels(Bitmap image, Rectangle area) {
            int count=0;
            for (int y=area.Top;y<area.Bottom;y++)
                for (int x=area.Left;x<area.Right;x++)
                    if (image.GetPixel(x,y).G>120) count++;
            return count;
        }
        static void TestShadows(Launcher window, Inventory inventory) {
            const string host = @"C:\VR\RCVR-Host.exe";
            foreach (Game game in inventory.Games) {
                using (var initial = window.NewSession(game, true, false))
                    Require(!initial.FastShadows && initial.HostStartInfo(host,"loader").EnvironmentVariables["RCVR_VSM"]==null,
                        "default stable shadows");
                using (var test = new Session(game,true,false,1536,false,-40,false,true,false)) {
                    var opts=test.HostStartInfo(host,"loader").EnvironmentVariables;
                    Require(opts["RCVR_FULL_FX"]==null && opts["RCVR_STEREO_MOTION"]=="1", "motion opt in");
                }
                using (var test = window.NewSession(game,true,false)) {
                    var opts=test.HostStartInfo(host,"loader").EnvironmentVariables;
                    Require(opts["RCVR_FULL_FX"]=="1" && opts["RCVR_STEREO_MOTION"]==null, "scene fx default");
                }
                foreach (bool lite in new bool[] { false, true }) {
                    window.SetLighting(lite);
                    foreach (bool fast in new bool[] { true, false }) {
                        window.SetShadows(fast);
                        using (var vr = window.NewSession(game, true, false)) {
                            var info = vr.HostStartInfo(host, "loader");
                            Require(!info.UseShellExecute && info.RedirectStandardOutput && info.CreateNoWindow &&
                                vr.LiteLighting==lite && vr.FastShadows==fast &&
                                info.EnvironmentVariables["RCVR_VSM"]==(fast ? "1" : null) &&
                                info.Arguments==vr.Arguments("loader") && info.Arguments.EndsWith(lite ? " 0 lite" : " 0"),
                                "independent shadow and lighting controls");
                        }
                        using (var room = window.NewSession(null, false, false))
                        using (var theater = window.NewSession(game, false, false))
                        using (var preview = window.NewSession(game, true, true))
                            foreach (var other in new Session[] {room, theater, preview})
                                Require(!other.FastShadows && other.HostStartInfo(host,"loader").EnvironmentVariables["RCVR_VSM"]==null,
                                    "no VSM request outside stereo game");
                    }
                }
                window.SetLighting(false);
                window.SetShadows(false);
            }
        }
        static void TestCounters(Inventory inventory) {
            using (var test = new Session(inventory.Games[0],true,motion:true)) {
                test.Receive("STEREO",null);
                test.Receive("STATS 72 49",null);
                test.Receive("CADENCE period_ms=13.889 real_gaps=134 long=25 p95=27.78 max=74.43",null);
                test.Receive("AGE95 55.65",null);
                test.Receive("MOTION experimental stereo extrapolation",null);
                Require(test.GeneratedFps==null && test.Interval95==Ui.T("27.78 ms", "27,78 мс") && test.Age95==Ui.T("55.65 ms", "55,65 мс"),
                        "honest motion and cadence");
                test.Receive("MOTION rate=20.7",null);
                Require(test.GeneratedFps==Ui.T("20.7", "20,7") && test.GameFps=="49" && test.XrFps=="72","motion counted separately");
                test.Receive("STATS 72 50",null);
                Require(test.GeneratedFps==null && test.GameFps=="50","no prediction rate from a previous interval");
                test.Receive("AGE95 NaN",null);
                Require(test.Age95=="—","no invalid pose age");
                test.Receive("MOTION unavailable history",null);
                test.Receive("MOTION rate=0.0",null);
                Require(test.MotionUnavailable && test.GeneratedFps==null,"no forecast on unsupported surface");
                test.Receive("MOTION resumed",null);
                test.Receive("MOTION rate=2.0",null);
                Require(!test.MotionUnavailable && test.GeneratedFps!=null,"motion restored after resize");
                test.Receive("MOTION rate=-1",null);
                Require(test.GeneratedFps==null,"invalid estimates ignored");
                test.Receive("MOTION rate=11.0",null);
                test.Receive("MONO",null);
                Require(test.Age95==null && test.Interval95==null && test.GeneratedFps==null && test.GameFps==null,
                    "mono clears stereo data");
                test.Receive("STATS 72 68",null);
                test.Receive("STEREO",null);
                Require(test.GameFps==null,"mono frames cannot be reported as stereo");
                test.Receive("STATS 72 48",null);
                test.Receive("AGE95 46.7",null);
                test.Receive("MOTION rate=11.0",null);
                Require(test.ExpireMetrics(test.Startup.ElapsedMilliseconds+7000) &&
                        test.Age95==null && test.XrFps==null && test.GameFps==null && test.GeneratedFps==null,
                        "stale counters expire");
            }
        }
        static void ClickChoice(Form pane,string name) {
            // A hidden form cannot take focus. Exercise each choice's normal OnClick
            // without showing the dialog or sending input to any running application.
            var button = (ActionButton)pane.Controls[name];
            Require(button!=null && button.Enabled,"choice " + name);
            typeof(Button).GetMethod("OnClick",System.Reflection.BindingFlags.NonPublic |
                System.Reflection.BindingFlags.Instance).Invoke(button,new object[] { EventArgs.Empty });
        }
        static void TestLanguages(Inventory inventory) {
            bool original=Ui.Russian;
            string dir=Path.Combine(Path.GetTempPath(),"RCVR-lang-"+Guid.NewGuid().ToString("N"));
            string file=Path.Combine(dir,"launcher-language.txt");
            Directory.CreateDirectory(dir);
            try {
                Ui.Load(dir);
                Require(!Ui.Russian,"English on first launch");
                File.WriteAllText(file,"unknown");
                Ui.Load(dir);
                Require(!Ui.Russian,"unknown preference falls back to English");
                using(var window=new Launcher(inventory,settings:dir)) {
                    var en=window.Controls["languageEN"];
                    var ru=window.Controls["languageRU"];
                    var graphics=window.Controls["graphics"];
                    Require(graphics.Text=="VR graphics" && en.Text=="EN" && ru.Text=="RU","English header");
                    foreach(float factor in new float[] {.75f,1f,1.25f,1.5f,2f}) {
                        window.LayoutAt(factor);
                        Require(en.Right<=ru.Left && ru.Right<=graphics.Left,"language button spacing");
                    }
                    window.SelectGame(1,false);
                    foreach(bool family in new[]{true,false}) {
                        window.SwitchRenderer(family);
                        window.SwitchLanguage(true);
                        Require(graphics.Text=="Графика VR" && window.Controls["rendererFamily"].Text=="Family · общая сцена"
                            && window.Controls["cinematic"].Text=="Киноэффекты камеры","live Russian controls");
                        Ui.Choose(null,false);
                        Ui.Load(dir);
                        Require(Ui.Russian && Launcher.GraphicsDialog.Details[2]=="Чёткая","saved Russian setting");
                        window.SwitchLanguage(false);
                        Require(graphics.Text=="VR graphics" && window.Controls["rendererFamily"].Text=="Family · Shared scene"
                            && window.Controls["cinematic"].Text=="Camera effects","live English controls");
                        Require(window.SelectedGame==1,"language change preserves title");
                        using(var session=window.NewSession(inventory.Games[1],true,false))
                            Require(session.Family==family,"language change preserves renderer");
                    }
                    Ui.Choose(null,true);
                    Ui.Load(dir);
                    Require(!Ui.Russian && Directory.GetFiles(dir).Length==1,"language saved separately");
                }
            } finally {
                Ui.Choose(null,original);
                File.Delete(file);
                Directory.Delete(dir,false);
            }
        }
        static void TestUnified(Inventory inventory,string prefix) {
            string dir=Path.Combine(Path.GetTempPath(),"RCVR-selector-"+Guid.NewGuid().ToString("N"));
            string host=Path.Combine(dir,"RCVR-Host.exe");
            string statuses=Path.Combine(dir,"providers");
            string last=Path.Combine(dir,"last-title.txt");
            string family=GraphicsPreferences.FilePath(dir,true,"rc");
            string direct=GraphicsPreferences.FilePath(dir,false,"rc");
            string oldFlag=Environment.GetEnvironmentVariable(ProviderStatus.Flag);
            string[] testFiles={"nvidia.tested","amd.tested","rc-nvidia.ready","rc-amd.ready","ub-amd.ready"};
            Directory.CreateDirectory(statuses);
            try {
                var rc=inventory.Games[0];var ub=inventory.Games[1];
                string oldProfile="density=1\nmotion=1\nmirror_hz=60\ncinema=1";
                File.WriteAllText(family,oldProfile);
                var old=GraphicsPreferences.Read(family,false,false,true);
                Require(old.LegacyFamily&&!old.Dense&&!old.Motion&&old.Cinema&&old.Rate==60,"safe first Family view");
                File.WriteAllText(direct,"eye=2560\nmotion=1");
                Environment.SetEnvironmentVariable(ProviderStatus.Flag,"nvidia");
                using(var window=new Launcher(inventory,settings:dir)){
                    window.SelectGame(0);
                    for(int i=0;i<3;i++){
                        ClickChoice(window,"rendererDirect");
                        using(var vr=window.NewSession(rc,true,false)){
                            var env=vr.HostStartInfo(host,"loader").EnvironmentVariables;
                            Require(!vr.Family&&vr.Eye==2560&&vr.StereoMotion&&env[Session.FamilyFlag]==null&&
                                env[ProviderStatus.Flag]==null&&env["RCVR_FAMILY_TAGS"]==null,"Direct profile restored");
                        }
                        ClickChoice(window,"rendererFamily");
                        using(var vr=window.NewSession(rc,true,false)){
                            var env=vr.HostStartInfo(host,"loader").EnvironmentVariables;
                            Require(vr.Family&&vr.Eye==100&&!vr.StereoMotion&&vr.Cinematic&&env[Session.FamilyFlag]=="1"&&
                                env["RCVR_FAMILY_TAGS"]=="1"&&env["RCVR_FAMILY_DENSITY"]==null&&
                                env["RCVR_STEREO_MOTION"]==null&&env[ProviderStatus.Flag]==null,"Family mode from Direct");
                        }
                    }
                    Require(File.ReadAllText(family)==oldProfile,"no migration write on tab switch");
                    if(prefix!=null){
                        window.FormBorderStyle=FormBorderStyle.None;
                        window.LayoutAt(1f);
                        foreach(Control c in window.Controls)Require(c.Handle!=IntPtr.Zero,"family controls");
                        using(var bmp=new Bitmap(window.Width,window.Height)){
                            window.DrawToBitmap(bmp,window.ClientRectangle);
                            bmp.Save(prefix+"-unified-family.png",ImageFormat.Png);
                        }
                    }
                    using(var pane=new Launcher.GraphicsDialog(rc,true,old,dir)){
                        ClickChoice(pane,"density1");ClickChoice(pane,"motion1");
                        window.CommitGraphics(pane);
                    }
                    var fresh=GraphicsPreferences.Read(family,false,false,true);
                    Require(fresh.Dense&&fresh.Motion&&!fresh.LegacyFamily,"user projection and density persist");
                    window.SelectGame(1);
                    Require(Preference.Read(last)=="1","store chosen game");
                }
                using(var window=new Launcher(inventory,settings:dir)){
                    Require(window.SelectedGame==(!ub.Installed&&rc.Installed ? 0 : 1),"restore title");
                    using(var next=window.NewSession(inventory.Games[window.SelectedGame],true,false))
                        Require(!next.Family,"ordinary startup uses Direct");
                }
                foreach(string id in new[]{"nvidia","amd"}){
                    File.WriteAllText(Path.Combine(statuses,id+".tested"),"SDK replay only",Encoding.UTF8);
                    string marker=Path.Combine(statuses,"rc-"+id+".ready");
                    string valid="RCVR-FG-1 "+Version+" rc "+id;
                    var state=new ProviderStatus(dir,"rc",id);
                    Require(state.Replay=="SDK replay only"&&!state.Ready,"SDK alone cannot enable "+id);
                    foreach(var text in new[]{valid.Replace(" rc "," ub "),valid+" unknown",valid.Replace(Version,"0.9.18"),
                                              valid.Replace(id,id=="amd"?"nvidia":"amd")}){
                        File.WriteAllText(marker,text);
                        Require(!new ProviderStatus(dir,"rc",id).Ready,"reject unverified provider");
                    }
                    File.WriteAllText(marker,valid);
                    Require(new ProviderStatus(dir,"rc",id).Ready&&!new ProviderStatus(dir,"ub",id).Ready,"title gate");
                    using(var pane=new Launcher.GraphicsDialog(rc,true,GraphicsPreferences.Defaults(true),dir)){
                        string choice=id=="amd"?"motion3":"motion2";
                        ClickChoice(pane,choice);
                        Require(!pane.Value.Motion&&pane.Value.Vendor==id,"one exclusive provider");
                        using(var vr=new Session(rc,true,family:true,preferences:pane.Value)){
                            var env=vr.HostStartInfo(host,"loader").EnvironmentVariables;
                            Require(env[ProviderStatus.Flag]==id&&env["RCVR_STEREO_MOTION"]==null,"verified provider request");
                            vr.Receive("FG_READY "+id,null);
                            Require(vr.VendorState==Ui.T("Ready", "Готов к работе"),"ready");
                            vr.Receive("FG_ACTIVE "+(id=="amd"?"nvidia":"amd"),null);
                            Require(vr.VendorState==Ui.T("Ready", "Готов к работе"),"wrong provider signal");
                            vr.Receive("FG_ACTIVE "+id,null);
                            Require(vr.VendorState==Ui.T("Pair displayed", "Пара выведена")&&!vr.VendorFallback,"actual pair");
                            vr.Receive("FG_FALLBACK size",null);
                            Require(vr.VendorFallback&&vr.VendorState.Contains("2112"),"geometry fallback");
                            File.Delete(marker);
                            Require(vr.HostStartInfo(host,"loader").EnvironmentVariables[ProviderStatus.Flag]==null&&
                                vr.VendorFallback,"release revoked at start");
                            File.WriteAllText(marker,valid);
                        }
                        using(var other=new Session(ub,true,family:true,preferences:pane.Value))
                        using(var regular=new Session(rc,true,preferences:pane.Value))
                        using(var lab=new Session(rc,true,true,family:true,preferences:pane.Value))
                            foreach(var vr in new[]{other,regular,lab})
                                Require(vr.HostStartInfo(host,"loader").EnvironmentVariables[ProviderStatus.Flag]==null,"provider isolation");
                        Require(rc.SteamStartInfo(true,true,true).EnvironmentVariables[ProviderStatus.Flag]==null,"clean Steam");
                        ClickChoice(pane,"scale1");
                        Require(!pane.Controls[choice].Enabled&&pane.Value.Vendor==null,"TAAU blocks "+id);
                        ClickChoice(pane,"scale0");ClickChoice(pane,choice);ClickChoice(pane,"density1");
                        Require(!pane.Controls[choice].Enabled&&pane.Value.Vendor==null,"wrong geometry "+id);
                        ClickChoice(pane,"density0");ClickChoice(pane,choice);
                        Require(pane.Value.Save(family,true)&&GraphicsPreferences.Read(family,false,false,true).Vendor==id,
                            "save validated profile");
                        ClickChoice(pane,"motion1");
                        Require(pane.Value.Vendor==null&&pane.Value.Motion,"prediction excludes provider");
                    }
                }
                File.WriteAllText(Path.Combine(statuses,"ub-amd.ready"),"RCVR-FG-1 "+Version+" ub amd");
                using(var pane=new Launcher.GraphicsDialog(ub,true,GraphicsPreferences.Defaults(true),dir)){
                    Require(!pane.Controls["motion2"].Enabled&&pane.Controls["motion3"].Enabled,"UB independent provider switch");
                    ClickChoice(pane,"motion3");
                    using(var vr=new Session(ub,true,family:true,preferences:pane.Value))
                        Require(vr.HostStartInfo(host,"loader").EnvironmentVariables[ProviderStatus.Flag]=="amd","UB request");
                }
            } finally {
                Environment.SetEnvironmentVariable(ProviderStatus.Flag,oldFlag);
                foreach(string name in testFiles)File.Delete(Path.Combine(statuses,name));
                File.Delete(family);File.Delete(direct);File.Delete(last);
                Directory.Delete(statuses,false);Directory.Delete(dir,false);
            }
        }
        static void TestGraphics(Inventory inventory, string prefix) {
            const string host = @"C:\RCVR\RCVR-Host.exe";
            string dir = Path.Combine(Path.GetTempPath(),"RCVR-profile-"+Guid.NewGuid().ToString("N"));
            string rc = GraphicsPreferences.FilePath(dir,true,"rc");
            string ub = GraphicsPreferences.FilePath(dir,true,"ub");
            var defaults = new GraphicsPreferences();
            try {
                foreach (bool family in new[]{true,false}) foreach (Game game in inventory.Games) {
                    using (var pane = new Launcher.GraphicsDialog(game,family,defaults)) {
                        pane.FormBorderStyle = FormBorderStyle.None;
                        foreach (Control c in pane.Controls) Require(c.Handle!=IntPtr.Zero,"graphics child");
                        string name = (family ? "family-" : "direct-")+game.Key;
                        foreach (float factor in new[]{.75f,1f,1.25f,1.5f,2f}) {
                            pane.LayoutAt(factor);
                            foreach (Control button in pane.Controls) {
                                Require(pane.ClientRectangle.Contains(button.Bounds),"graphics bounds " + button.Name);
                                foreach (Control other in pane.Controls)
                                    if (button!=other) Require(!button.Bounds.IntersectsWith(other.Bounds),"graphics overlap");
                            }
                            using (var bmp = new Bitmap(pane.Width,pane.Height)) {
                                pane.DrawToBitmap(bmp,pane.ClientRectangle);
                                if (prefix!=null) bmp.Save(prefix+"-"+name+"-"+(int)(100*factor)+".png",ImageFormat.Png);
                                var pick = pane.Controls["detail1"].Bounds;
                                Require(bmp.GetPixel(pick.X+2,pick.Bottom-1).G>200,"graphics selection");
                            }
                        }
                        ClickChoice(pane,"technology");
                        Require(!pane.Controls["detail2"].Enabled &&
                            (!family || (!pane.Controls["textures"].Enabled && !pane.Controls["taa"].Enabled)),
                            "help excludes choices");
                        if (prefix!=null) {
                            pane.LayoutAt(1f);
                            using (var bmp = new Bitmap(pane.Width,pane.Height)) {
                                pane.DrawToBitmap(bmp,pane.ClientRectangle);
                                bmp.Save(prefix+"-"+name+"-help.png",ImageFormat.Png);
                            }
                        }
                        ClickChoice(pane,"technology");
                        ClickChoice(pane,"detail2");
                        var pace = pane.Controls["pace"] as CheckBox;
                        Require((pace!=null)==(family && game.Key=="rc"),"pacing only available for Family RC");
                        if (pace!=null) {
                            Require(pace.Enabled && !pace.Checked && !pane.Value.Pace,"pacing defaults off");
                            pace.Checked=true;
                            Require(pane.Value.Pace && !defaults.Pace,"independent pacing draft");
                            if (prefix!=null) foreach(float dpi in new[]{1.25f,1.5f}) {
                                pane.LayoutAt(dpi);
                                using (var bmp=new Bitmap(pane.Width,pane.Height)) {
                                    pane.DrawToBitmap(bmp,pane.ClientRectangle);
                                    bmp.Save(prefix+"-"+name+"-pace-"+(int)(100*dpi)+".png",ImageFormat.Png);
                                }
                            }
                        }
                        ClickChoice(pane,"motion1");
                        Require(pane.Value.Motion && pane.Value.Detail==2 && !defaults.Motion &&
                            defaults.Detail==1,"edits isolated until apply");
                        if (family) {
                            var tex = (CheckBox)pane.Controls["textures"];
                            var taa = (CheckBox)pane.Controls["taa"];
                            Require(!tex.Checked && !taa.Checked && taa.Enabled && tex.Enabled,"family extras opt in");
                            tex.Checked=true;
                            Require(pane.Value.Textures && !pane.Value.TaaEdges,"independent texture choice");
                            taa.Checked=true;
                            ClickChoice(pane,"scale1");
                            Require(taa.Checked && !taa.Enabled && tex.Enabled,"TAA dormant with TAAU");
                            ClickChoice(pane,"scale0");
                            Require(taa.Checked && taa.Enabled && pane.Value.TaaEdges && !defaults.Textures &&
                                !defaults.TaaEdges,"native TAA restored without draft leakage");
                            Require((pane.Controls["density1"]!=null)==(game.Key=="rc"),"density limited to RC");
                            if (game.Key=="rc") ClickChoice(pane,"density1");
                            ClickChoice(pane,"rate3");
                            ClickChoice(pane,"mirror0");
                            Require(pane.Value.Rate==72 && !pane.Controls["rate1"].Enabled,"mirror choices independent");
                            foreach (int i in new[]{4,0,1,2,3}) {
                                ClickChoice(pane,"queue"+i);
                                using (var vr = new Session(game,true,family:true,preferences:pane.Value)) {
                                    var env=vr.HostStartInfo(host,"loader").EnvironmentVariables;
                                    Require(env["RCVR_FAMILY_LATENCY"]==new[]{"auto","0","short","hybrid","auto"}[i] &&
                                        env["RCVR_FAMILY_SELECTION"]==(i==4?"2":null),"queue policy "+i);
                                }
                                if (prefix!=null && i==4) {
                                    float factor=game.Key=="rc" ? 1.25f : 1.5f;
                                    pane.LayoutAt(factor);
                                    using (var bmp=new Bitmap(pane.Width,pane.Height)) {
                                        pane.DrawToBitmap(bmp,pane.ClientRectangle);
                                        bmp.Save(prefix+"-"+name+"-smooth-"+(int)(100*factor)+".png",ImageFormat.Png);
                                    }
                                }
                            }
                            if (game.Key=="rc") ClickChoice(pane,"queue4");
                            ClickChoice(pane,"cinema1");
                        } else {
                            Require(pane.Controls["textures"]==null && pane.Controls["taa"]==null,"Family options only");
                            ClickChoice(pane,"xr3");
                            ClickChoice(pane,"light1");
                            ClickChoice(pane,"effects1");
                        }
                        string path = GraphicsPreferences.FilePath(dir,family,game.Key);
                        Require(pane.Value.Save(path,family),"save graphics");
                        ClickChoice(pane,"defaults");
                        Require(!pane.Value.Pace && (pace==null || !pace.Checked),"pacing reset");
                        Require(!pane.Value.Motion && !pane.Value.Dense && pane.Value.Mirror && !pane.Value.Scale80 &&
                            !pane.Value.Textures && !pane.Value.TaaEdges &&
                            (!family || (!((CheckBox)pane.Controls["textures"]).Checked && !((CheckBox)pane.Controls["taa"]).Checked)) &&
                            pane.Value.Detail==(family?2:1) && pane.Value.Latency=="auto" && pane.Value.Rate==30 &&
                            !pane.Value.LiteLighting && !pane.Value.FastShadows && pane.Value.FullFX,"graphics defaults");
                    }
                }
                foreach (bool family in new[]{true,false}) using (var window = new Launcher(inventory,family:family,settings:dir)) {
                    window.FormBorderStyle = FormBorderStyle.None;
                    foreach (Control child in window.Controls) Require(child.Handle!=IntPtr.Zero,"graphics launcher");
                    for (int i=0; i<2; ++i) {
                        window.SelectGame(i);
                        using (var vr = window.NewSession(inventory.Games[i],true,false)) {
                            var env = vr.HostStartInfo(host,"loader").EnvironmentVariables;
                            Require(vr.StereoMotion && env["RCVR_STEREO_MOTION"]=="1" && env["RCVR_DETAIL_LEVEL"]=="2" &&
                                vr.Eye==100,"motion, detail and unsafe tier fallback");
                            Require(env["RCVR_FAMILY_DENSITY"]==(family&&i==0?"1":null) &&
                                env["RCVR_FAMILY_PACE"]==(family&&i==0?"1":null) &&
                                env["RCVR_FAMILY_TEXTURES"]==(family?"1":null) &&
                                env["RCVR_FAMILY_TAA"]==(family?"1":null) &&
                                env["RCVR_FAMILY_SELECTION"]==(family&&i==0?"2":null) &&
                                env["RCVR_FAMILY_LATENCY"]==(family?(i==0?"auto":"hybrid"):null) &&
                                env["RCVR_FAMILY_MIRROR"]==(family?"0":null) &&
                                env["RCVR_MIRROR_HZ"]==(family?"72":null) && vr.Cinematic==family &&
                                vr.FullFX==family && vr.LiteLighting!=family,"per renderer and title");
                        }
                        if (family) {
                            var scale=(CheckBox)window.Controls["scale80"];
                            foreach(bool upscaled in new[]{true,false}) {
                                scale.Checked=upscaled;
                                using (var vr=window.NewSession(inventory.Games[i],true,false)) {
                                    var env=vr.HostStartInfo(host,"loader").EnvironmentVariables;
                                    Require(env["RCVR_FAMILY_TAA"]==(upscaled?null:"1") &&
                                        env["RCVR_FAMILY_TEXTURES"]=="1","only send native TAA without TAAU");
                                }
                            }
                        }
                        using (var flat = window.NewSession(inventory.Games[i],true,true)) {
                            var env = flat.HostStartInfo(host,"loader").EnvironmentVariables;
                            foreach (string flag in GraphicsPreferences.Flags)
                                Require(env[flag]==null,"clean preview environment " + flag);
                        }
                    }
                    if (family && prefix!=null) {
                        window.LayoutAt(1f);
                        foreach (bool active in new[]{false,true}) {
                            if (active) window.PreviewSession(false);
                            using (var bmp = new Bitmap(window.Width,window.Height)) {
                                window.DrawToBitmap(bmp,window.ClientRectangle);
                                bmp.Save(prefix+(active?"-active":"-launcher")+".png",ImageFormat.Png);
                            }
                        }
                    }
                }
                Require(defaults.Save(rc,true),"replace existing graphics");
                using (var window = new Launcher(inventory,family:true,settings:dir,density:"1",latency:"0")) {
                    window.SelectGame(0);
                    var box = (CheckBox)window.Controls["cinematic"];
                    box.Checked = true;
                    var p = GraphicsPreferences.Read(rc,false,false);
                    Require(p.Cinema && !p.Dense && p.Latency=="auto","do not persist .cmd overrides");
                    using (var vr = window.NewSession(inventory.Games[0],true,false)) {
                        var env = vr.HostStartInfo(host,"loader").EnvironmentVariables;
                        Require(env["RCVR_FAMILY_DENSITY"]=="1" && env["RCVR_FAMILY_LATENCY"]=="0" &&
                            env["RCVR_FAMILY_TEXTURES"]==null && env["RCVR_FAMILY_TAA"]==null &&
                            env["RCVR_FAMILY_SELECTION"]==null && env["RCVR_FAMILY_PACE"]==null,
                            "honour .cmd overrides without inactive effects");
                    }
                    using (var editor = new Launcher.GraphicsDialog(inventory.Games[0],true,defaults)) {
                        ClickChoice(editor,"queue2");
                        ClickChoice(editor,"detail0");
                        window.CommitGraphics(editor);
                    }
                    window.SelectGame(1);
                    Require(box.Checked,"profiles separate across games");
                    window.SelectGame(0);
                    p = GraphicsPreferences.Read(rc,false,false);
                    Require(!box.Checked && !p.Cinema && p.Latency=="short" && p.Detail==0 &&
                        GraphicsPreferences.Read(ub,false,false).Detail==2,"profile switch and commit");
                }
                File.WriteAllText(rc,"detail=-1\nmirror_hz=17\nlatency=unsafe\nmotion=true\neye=125\nscale80=yes\ntextures=12\ntaa=auto");
                var invalid = GraphicsPreferences.Read(rc,false,false);
                Require(invalid.Latency=="auto" && invalid.Rate==30 && invalid.Detail==1 && !invalid.Motion &&
                    !invalid.Scale80 && !invalid.Textures && !invalid.TaaEdges && invalid.Eye==100,"invalid settings fenced");
            } finally {
                if (Directory.Exists(dir)) {
                    foreach (Game game in inventory.Games) foreach (bool family in new[]{true,false})
                        File.Delete(GraphicsPreferences.FilePath(dir,family,game.Key));
                    File.Delete(Path.Combine(dir,"last-title.txt"));
                    Directory.Delete(dir,false);
                }
            }
        }
        static int SelfTest(string report, string image, string activeImage, string desktopImage, string graphicsPrefix) {
            var log = new StringBuilder(Brand + Environment.NewLine);
            int result = 0;
            try {
                Inventory inventory = new Inventory();
                foreach (Game game in inventory.Games) {
                    log.AppendLine(game.Key + " " + game.Name + " " + game.Uri);
                    log.AppendLine("manifest=" + (game.Manifest ?? "missing"));
                    log.AppendLine("shipping=" + (game.FileName ?? "missing"));
                    log.AppendLine("stereoAdapter=" + game.HasAdapter);
                }
                log.AppendLine("runtime=" + inventory.RuntimeName + " " + inventory.Runtime);
                log.AppendLine("loader=" + (inventory.Loader ?? "missing"));
                log.AppendLine("host=" + inventory.Host + " present=" + File.Exists(inventory.Host));
                TestProtocol(inventory);
                log.AppendLine("PASS manifest, room, theater, READY once, already running, cancel, ERROR, STATS, manual stop");
                TestStereo(inventory);
                TestCinematic(inventory);
                TestCounters(inventory);
                log.AppendLine("PASS live stereo, submitted and forecast rates, P95 cadence, mode changes, stale values");
                TestLanguages(inventory);
                log.AppendLine("PASS English default, live EN/RU controls, saved choice and renderer isolation");
                TestUnified(inventory,graphicsPrefix);
                log.AppendLine("PASS one launcher, remembered game, legacy migration, repeated Direct/Family switch and Family tags");
                log.AppendLine("PASS independent NVIDIA/AMD replay and live markers, geometry, host reports, revoke, Steam isolation");
                TestGraphics(inventory,graphicsPrefix);
                log.AppendLine("PASS graphics dialog RC/UB, Direct/Family, 75-200% DPI, choices, profiles and command overrides");
                log.AppendLine("PASS Family texture and TAA opt-ins, reset, host isolation and TAAU suppression");
                log.AppendLine("PASS five GPU queues, smooth persistence and isolated pair selection");
                log.AppendLine("PASS RC Family pacing opt-in, profile persistence, reset and child flag isolation");
                log.AppendLine("PASS UE family opt-in, exact Steam flags, Direct XR 100, active-game refusal and host isolation");
                log.AppendLine("PASS family camera checkbox, default off, persistence, painting and isolated host flag");
                log.AppendLine("PASS family UE scale default off, per-title persistence and host isolation");
                log.AppendLine("PASS stereo, preview without XR, adapter files, READY once, STEREO/MONO transitions");
                log.AppendLine("PASS UE EYES before and after DIRECT, WINDOW fallback, preview unaffected");
                log.AppendLine("PASS VR launch order, duplicate guard, Steam/host failure, 2560, Auto XR, focus and output dimensions");
                log.AppendLine("PASS XR 100% request, measured camera, output, cap and fallback");
                // Render a hidden form without Show(), a message loop, Steam calls or an OpenXR session.
                using (var window = new Launcher(inventory)) {
                    window.FormBorderStyle = FormBorderStyle.None;
                    foreach (Control child in window.Controls)
                        Require(child.Handle != IntPtr.Zero, "offscreen control");
                    TestWrist(window, inventory);
                    log.AppendLine("PASS wrist pitch persistence, bounds, 9 presets, room and stereo only");
                    TestLighting(window, inventory);
                    log.AppendLine("PASS optional lite lighting for all stereo presets, excluded from room, theater, preview");
                    TestShadows(window, inventory);
                    log.AppendLine("PASS stable shadows default, child VSM environment only in VR, independent of Lumen");
                    foreach (float factor in new float[] {.75f, 1f, 1.25f, 1.5f, 2f}) {
                        window.LayoutAt(factor);
                        using (var bitmap = new Bitmap(window.Width, window.Height)) {
                            window.DrawToBitmap(bitmap, new Rectangle(Point.Empty, bitmap.Size));
                            if (factor == 1f && image != null) bitmap.Save(image, ImageFormat.Png);
                            Require(bitmap.GetPixel(0, 0) != bitmap.GetPixel(bitmap.Width / 4, (int)(factor*130)),
                                "game selector painting");
                            int x = (int)Math.Round(factor*613), y = (int)Math.Round(factor*592);
                            Color off = bitmap.GetPixel(x, y);
                            Rectangle area = new Rectangle((int)(369*factor),(int)(581*factor),(int)(104*factor),(int)(23*factor));
                            int stable = CountTextPixels(bitmap,area);
                            window.SetShadows(true);
                            window.DrawToBitmap(bitmap, new Rectangle(Point.Empty, bitmap.Size));
                            Require(stable != CountTextPixels(bitmap,area) && off == bitmap.GetPixel(x, y),
                                "shadow toggle independent painting");
                            window.SetShadows(false);
                            window.SetLighting(true);
                            window.DrawToBitmap(bitmap, new Rectangle(Point.Empty, bitmap.Size));
                            Require(off != bitmap.GetPixel(x, y) && stable == CountTextPixels(bitmap,area), "lighting toggle painting");
                            window.SetLighting(false);
                            log.AppendLine("PASS DrawToBitmap " + bitmap.Width + "x" + bitmap.Height);
                        }
                    }
                    window.LayoutAt(1f);
                    window.SetLighting(true);
                    foreach (bool screen in new bool[] { false, true }) {
                        window.PreviewSession(screen);
                        using (var bitmap = new Bitmap(window.Width, window.Height)) {
                            window.DrawToBitmap(bitmap, new Rectangle(Point.Empty, bitmap.Size));
                            string path = screen ? desktopImage : activeImage;
                            if (path != null) bitmap.Save(path, ImageFormat.Png);
                            Require(bitmap.GetPixel(0, 0) == bitmap.GetPixel(620, 200) &&
                                bitmap.GetPixel(0, 0) != bitmap.GetPixel(40, 432), "active mode controls");
                            log.AppendLine(screen ? "PASS simulated desktop test" :
                                "PASS simulated stereo session preview (synthetic counters only)");
                        }
                    }
                }
                log.AppendLine("PASS no games, Steam, host or VR sessions launched");
            } catch (Exception ex) { log.AppendLine("FAIL " + ex); result = 1; }
            try { File.WriteAllText(report, log.ToString(), new UTF8Encoding(true)); }
            catch { return 3; }
            return result;
        }
    }
}
