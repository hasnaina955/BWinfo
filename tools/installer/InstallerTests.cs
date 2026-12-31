using System;
using System.IO;
using System.Reflection;
using System.Text;

namespace BWinfoSetup
{
    // Only the in-memory feed and the temporary installation are reachable from this test.
    internal static class InstallerTests
    {
        private static byte[] app, sums;
        private static string metadata;
        private static Version version;
        private static int requests, passed;

        private static void Assert(bool ok, string name)
        {
            if (!ok) throw new Exception("FAILED: " + name);
            Console.WriteLine("PASS " + name);
            passed++;
        }

        private static void Reject(Action action, string name)
        {
            try { action(); }
            catch (InvalidDataException) { Assert(true, name); return; }
            throw new Exception("Accepted " + name);
        }

        private static string Asset(string name, byte[] bytes)
        {
            return "{\"name\":\"" + name + "\",\"browser_download_url\":\"" +
                Release.Downloads + "v" + version + "/" + name + "\",\"state\":\"uploaded\",\"size\":" +
                bytes.Length + ",\"digest\":\"sha256:" + Release.Hash(bytes) + "\"}";
        }

        private static void Feed(string checksums)
        {
            sums = Encoding.ASCII.GetBytes(checksums);
            metadata = "{\"tag_name\":\"v" + version + "\",\"draft\":false,\"prerelease\":false,\"assets\":[" +
                Asset("bwinfo.exe", app) + "," + Asset("SHA256SUMS.txt", sums) + "]}";
        }

        private static byte[] Fetch(string url, int limit)
        {
            requests++;
            if (url == Release.Latest && limit == 1024 * 1024) return Encoding.UTF8.GetBytes(metadata);
            string prefix = Release.Downloads + "v" + version + "/";
            if (url == prefix + "bwinfo.exe" && limit == app.Length) return app;
            if (url == prefix + "SHA256SUMS.txt" && limit == sums.Length) return sums;
            throw new Exception("Unexpected request or size cap " + url);
        }

        private static byte[] Resource(Assembly setup, string name, string field)
        {
            using (var stream = setup.GetManifestResourceStream(name))
            using (var buffer = new MemoryStream())
            {
                stream.CopyTo(buffer);
                string expected = (string)setup.GetType("BWinfoSetup.Build").GetField(field,
                    BindingFlags.Static | BindingFlags.NonPublic).GetRawConstantValue();
                byte[] bytes = buffer.ToArray();
                Assert(Release.Hash(bytes) == expected, "embedded " + name + " digest");
                return bytes;
            }
        }

        private static void Gui(byte[] image, string name)
        {
            int pe = BitConverter.ToInt32(image, 60);
            Assert(BitConverter.ToUInt16(image, pe + 4) == 0x8664 &&
                BitConverter.ToUInt16(image, pe + 24) == 0x20b &&
                BitConverter.ToUInt16(image, pe + 24 + 68) == 2, name + " is x64 GUI");
        }

        private static void TestSchedule()
        {
            bool enabled = true, scheduled = true;
            Action<bool> save = delegate(bool value) { enabled = value; };
            string warning = UpdateSchedule.Apply(false, save, delegate(bool value) {
                Assert(!enabled && !value, "disable persists before task cleanup");
                throw new IOException("service unavailable");
            });
            Assert(!enabled && scheduled && warning == "service unavailable", "uninstall can report an inert leftover task");
            Action<bool> reconcile = delegate(bool value) { scheduled = value; };
            UpdateSchedule.Apply(false, save, reconcile);
            Assert(!enabled && !scheduled, "retry reconciles stale task even when already disabled");
            bool failed = false;
            try
            {
                UpdateSchedule.Apply(true, delegate(bool value) {
                    enabled = value;
                    if (value) throw new IOException("flag write failed");
                }, reconcile);
            }
            catch (IOException e) { failed = e.Message == "flag write failed"; }
            Assert(failed && !enabled && !scheduled, "failed enable rolls back flag and task");
            UpdateSchedule.Apply(true, save, reconcile);
            Assert(enabled && scheduled, "enable after successful task registration");
        }

        public static int Main(string[] args)
        {
            try
            {
                TestSchedule();
                app = File.ReadAllBytes(args[0]);
                version = Release.Inspect(args[0]);
                byte[] image = File.ReadAllBytes(args[1]);
                Assembly setup = Assembly.ReflectionOnlyLoad(image);
                Gui(image, "Setup");
                byte[] manager = Resource(setup, "BWinfoUpdate.exe", "ManagerHash");
                Gui(manager, "Manager");
                Assert(Release.Hash(Resource(setup, "bwinfo.exe", "AppHash")) == Release.Hash(app),
                    "packaged application matches release");
                string hash = Release.Hash(app);
                string checksum = hash + "  bwinfo.exe\n";
                string folder = Path.Combine(args[2], "install");
                Directory.CreateDirectory(folder);
                var install = new Installation(folder);
                byte[] old = File.ReadAllBytes(Path.Combine(args[2], "bwinfo.exe"));
                Version previous = Release.Stable("0.0.0");
                install.PutApp(previous, old, delegate { });
                Installation.Replace(install.Manager, manager, delegate { }, delegate { });
                string recording = Path.Combine(folder, "keep.ndjson");
                File.WriteAllText(recording, "my recording");
                Assert(Release.Inspect(install.App) == previous, "offline installation");
                Action update = delegate { install.Update(Fetch, delegate { }); };
                Reject(delegate { install.Update(Fetch, delegate { }, version); }, "installed version floor");

                Feed(checksum);
                metadata = metadata.Replace("\"draft\":false", "\"draft\":true");
                Reject(update, "draft");
                Feed(checksum);
                metadata = metadata.Replace("\"prerelease\":false", "\"prerelease\":true");
                Reject(update, "prerelease");
                Feed(checksum);
                metadata = metadata.Replace("v" + version, "v" + version + "-rc1");
                Reject(update, "unstable tag");
                Feed(checksum);
                metadata = metadata.Replace("github.com/", "example.com/");
                Reject(update, "foreign asset URL");
                Assert(!Release.IsAssetRedirect(new Uri("http://release-assets.githubusercontent.com/x")) &&
                    !Release.IsAssetRedirect(new Uri("https://release-assets.githubusercontent.com.example.org/x")) &&
                    Release.IsAssetRedirect(new Uri("https://release-assets.githubusercontent.com/a?token=example")),
                    "redirect allowlist");
                Feed(checksum);
                metadata = metadata.Replace("sha256:" + hash, "md5:" + hash);
                Reject(update, "unusable GitHub digest");
                Feed(checksum);
                metadata = metadata.Replace("\"size\":" + app.Length, "\"size\":200000000");
                Reject(update, "oversized asset");
                Feed(checksum + checksum);
                Reject(update, "ambiguous checksums");
                Feed(new string('0', 64) + "  bwinfo.exe\n");
                Reject(update, "conflicting checksums");
                Feed(checksum);
                sums[0] ^= 1;
                Reject(update, "tampered checksum file");
                Feed(checksum);
                app[10] ^= 1;
                Reject(update, "tampered application");
                app[10] ^= 1;
                byte[] wrong = (byte[])app.Clone();
                wrong[BitConverter.ToInt32(wrong, 60) + 4] = 0;
                Reject(delegate { install.PutApp(version, wrong, delegate { }); }, "wrong machine");
                Reject(delegate { install.PutApp(version, old, delegate { }); }, "wrong file version");
                using (File.Open(install.App, FileMode.Open, FileAccess.Read, FileShare.Read))
                {
                    bool refused = false;
                    try { update(); }
                    catch (IOException) { refused = true; }
                    Assert(refused, "busy application deferred");
                }
                bool rolledBack = false;
                try { install.Update(Fetch, delegate { throw new IOException("simulated registration error"); }); }
                catch (IOException e) { rolledBack = e.Message == "simulated registration error"; }
                Assert(rolledBack && Release.Hash(File.ReadAllBytes(install.App)) == Release.Hash(old),
                    "rollback preserves the previous installation");
                Version recorded = null;
                install.Update(Fetch, delegate(Version v) { recorded = v; });
                Assert(recorded == version && Release.Hash(File.ReadAllBytes(install.App)) == hash, "stable upgrade");
                requests = 0;
                update();
                Assert(requests == 1, "current version skips payload");
                metadata = metadata.Replace("v" + version, "v0.0.0");
                requests = 0;
                update();
                Assert(requests == 1 && Release.Inspect(install.App) == version, "older release ignored");
                Reject(delegate { install.PutApp(previous, old, delegate { }); }, "installer downgrade");
                install.RemoveFiles(null);
                Assert(File.ReadAllText(recording) == "my recording" && Directory.GetFiles(folder).Length == 1,
                    "uninstall preserves user files and leaves no staged executables");
                File.WriteAllText(install.App, "unrecognised file");
                Reject(delegate { install.PrepareRegisteredChange(previous, version, delegate { return true; }); },
                    "registered version protects damaged application from downgrade");
                Assert(!install.PrepareRegisteredChange(version, version, delegate { return false; }) &&
                    File.ReadAllText(install.App) == "unrecognised file", "cancel preserves original file");
                string first = null, second = null;
                Assert(install.PrepareRegisteredChange(version, version, delegate(string path) { first = path; return true; }) &&
                    Path.GetDirectoryName(first) == folder && first.EndsWith(".preserved") &&
                    !File.Exists(install.App) && File.ReadAllText(first) == "unrecognised file", "confirmed preservation for repair");
                install.PutApp(version, app, delegate { });
                Assert(Release.Inspect(install.App) == version, "repair after preservation");
                File.WriteAllText(install.App, "another file");
                Assert(install.PrepareRegisteredChange(null, null, delegate(string path) { second = path; return true; }),
                    "confirmed preservation for uninstall");
                install.RemoveFiles(null);
                Assert(first != second && File.ReadAllText(first) == "unrecognised file" &&
                    File.ReadAllText(second) == "another file" && File.ReadAllText(recording) == "my recording",
                    "removal retains both unique originals and user recordings");
                Console.WriteLine("{0} offline installer checks passed.", passed);
                return 0;
            }
            catch (Exception e) { Console.Error.WriteLine(e); return 1; }
        }
    }
}
