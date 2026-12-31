using System;
using System.IO;

namespace BWinfoSetup
{
    // The registry flag gates every automated request, even when the scheduler is offline.
    internal static class UpdateSchedule
    {
        internal static string Apply(bool enable, Action<bool> save, Action<bool> reconcile)
        {
            save(false);
            if (enable)
            {
                try
                {
                    reconcile(true);
                    save(true);
                    return null;
                }
                catch (Exception registration)
                {
                    // The scheduled action remains inert until both writes succeed.
                    try { save(false); }
                    finally
                    {
                        try { reconcile(false); }
                        catch (Exception cleanup)
                        {
                            throw new IOException("Update setup failed. Task cleanup also failed. " +
                                registration.Message + " " + cleanup.Message, registration);
                        }
                    }
                    throw;
                }
            }
            // Always reconcile, even if a previous attempt already cleared the flag.
            try { reconcile(false); }
            catch (Exception cleanup) { return cleanup.Message; }
            return null;
        }
    }

    // Only these two files belong to the installation. Never recursively delete a folder.
    internal sealed class Installation
    {
        internal readonly string Root, App, Manager;

        internal Installation(string root)
        {
            Root = root;
            App = Path.Combine(root, "bwinfo.exe");
            Manager = Path.Combine(root, "BWinfoUpdate.exe");
        }

        internal static void RejectLink(string path)
        {
            try
            {
                if ((File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
                    throw new IOException("Refusing to modify a link at " + path + ".");
            }
            catch (FileNotFoundException) { }
            catch (DirectoryNotFoundException) { }
        }

        internal void CheckPaths()
        {
            RejectLink(Path.GetDirectoryName(Root));
            RejectLink(Root);
            RejectLink(App);
            RejectLink(Manager);
        }

        internal void RequireClosed()
        {
            CheckPaths();
            if (!File.Exists(App)) return;
            try
            {
                using (File.Open(App, FileMode.Open, FileAccess.ReadWrite, FileShare.None)) { }
            }
            catch (IOException)
            {
                throw new IOException("BWinfo is in use. Close it and try again.");
            }
        }

        // Only interactive repair and removal may set aside an unrecognised file.
        // A null requested version means uninstall. The registered floor applies even
        // when the existing image is missing or its version can no longer be read.
        internal bool PrepareRegisteredChange(Version requested, Version registered, Func<string, bool> confirm)
        {
            CheckPaths();
            if (requested != null && (registered == null || registered > requested))
                throw new InvalidDataException("A newer BWinfo version is already installed.");
            if (!File.Exists(App)) return true;
            Version current = null;
            try { current = Release.Inspect(App); }
            catch (InvalidDataException) { }
            catch (UnauthorizedAccessException) { }
            catch (System.ComponentModel.Win32Exception) { }
            catch (IOException error)
            {
                int reason = error.HResult & 0xffff;
                if (reason == 32 || reason == 33) throw new IOException("BWinfo is in use. Close it and try again.");
            }
            if (current != null)
            {
                if (requested != null && current > requested)
                    throw new InvalidDataException("A newer BWinfo version is already installed.");
                RequireClosed();
                return true;
            }
            string saved = App + "." + Guid.NewGuid().ToString("N") + ".preserved";
            if (!confirm(saved)) return false;
            CheckPaths();
            RejectLink(saved);
            File.Move(App, saved); // Never overwrite an existing destination.
            return true;
        }

        // Write next to the destination so replacement and rollback stay on the same volume.
        // Recheck after the swap before updating Windows' installed version.
        internal static void Replace(string path, byte[] payload, Action<string> validate, Action commit)
        {
            string temp = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
            string backup = temp + ".bak";
            bool existed = File.Exists(path);
            bool changed = false;
            string digest = Release.Hash(payload);
            try
            {
                using (var output = new FileStream(temp, FileMode.CreateNew, FileAccess.Write, FileShare.None))
                {
                    output.Write(payload, 0, payload.Length);
                    output.Flush(true);
                }
                validate(temp);
                if (Release.Hash(File.ReadAllBytes(temp)) != digest) throw new IOException("Staging failed.");
                if (existed) File.Replace(temp, path, backup);
                else File.Move(temp, path);
                changed = true;
                validate(path);
                if (Release.Hash(File.ReadAllBytes(path)) != digest) throw new IOException("Verification failed.");
                commit();
            }
            catch
            {
                if (existed && File.Exists(backup))
                {
                    if (File.Exists(path)) File.Replace(backup, path, null);
                    else File.Move(backup, path);
                }
                else if (!existed && changed) File.Delete(path);
                throw;
            }
            finally
            {
                TryDelete(temp);
            }
            TryDelete(backup);
        }

        private static void TryDelete(string path)
        {
            try { File.Delete(path); }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { }
        }

        internal void PutApp(Version version, byte[] payload, Action commit)
        {
            RequireClosed();
            if (File.Exists(App) && Release.Inspect(App) > version)
                throw new InvalidDataException("A newer version of BWinfo is installed.");
            Replace(App, payload, delegate(string path) {
                if (Release.Inspect(path) != version)
                    throw new InvalidDataException("BWinfo file version does not match the release version.");
            }, commit);
        }

        internal string Update(Func<string, int, byte[]> fetch, Action<Version> recordVersion, Version minimum = null)
        {
            RequireClosed();
            Version previous = Release.Inspect(App);
            if (minimum != null && previous < minimum)
                throw new InvalidDataException("The app is older than the installed version. Run the latest BWinfo Setup.");
            Release next = Release.Read(fetch(Release.Latest, 1024 * 1024));
            if (next.Number <= previous) return "BWinfo " + previous + " is up to date.";
            byte[] bytes = next.Download(fetch);
            PutApp(next.Number, bytes, delegate { recordVersion(next.Number); });
            return "Updated BWinfo from " + previous + " to " + next.Number + ".";
        }

        internal void RemoveFiles(string retiredManager)
        {
            RequireClosed();
            if (File.Exists(App)) Release.Inspect(App);
            File.Delete(App);
            if (retiredManager == null) File.Delete(Manager);
            else File.Move(Manager, retiredManager);
            try { Directory.Delete(Root, false); }
            catch (IOException) { } // Keep recordings and other user files.
        }
    }
}
