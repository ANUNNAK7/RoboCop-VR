using System;
using System.IO;
using System.Reflection;

internal class AdapterTest {
    static int Main(string[] args) {
        if (args.Length != 5 || (args[4] != "install" && args[4] != "remove")) return 2;
        // Never point a release check at an actual game installation.
        string root = AppDomain.CurrentDomain.BaseDirectory;
        foreach (int index in new int[] {1,2,3})
            if (!Path.GetFullPath(args[index]).StartsWith(root, StringComparison.OrdinalIgnoreCase)) return 3;
        if (new FileInfo(args[1]).Length != 7 || File.ReadAllText(args[1]) != "fixture") return 4;
        bool remove = args[4] == "remove";
        Assembly launcher = Assembly.LoadFrom(Path.Combine(args[2], "RCVR.exe"));
        string[] order = { "Adapter", "DirectInstall" };
        if (remove) Array.Reverse(order);
        foreach (string module in order) {
            Type type = launcher.GetType("RCVR." + module, true);
            MethodInfo change = type.GetMethod("Change", BindingFlags.Static | BindingFlags.NonPublic);
            change.Invoke(null, new object[]{args[0],args[1],args[2],args[3],remove});
        }
        return 0;
    }
}
