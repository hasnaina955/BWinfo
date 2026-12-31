using Microsoft.Win32;
using System;
using System.Globalization;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Principal;

namespace BWinfoSetup
{
    internal static class Windows
    {
        private const string Key = @"Software\Microsoft\Windows\CurrentVersion\Uninstall\BWinfo";
        private static readonly string Menu = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Programs), "BWinfo");
        internal static readonly Installation Install = new Installation(Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Programs", "BWinfo"));
        private static readonly string Command = "\"" + Install.Manager + "\" --uninstall";
        private static readonly string Sid = WindowsIdentity.GetCurrent().User.Value;
        private static readonly string TaskName = "BWinfo update " + Sid;

        internal static bool Registered()
        {
            Install.CheckPaths();
            using (RegistryKey key = Registry.CurrentUser.OpenSubKey(Key))
            {
                if (key == null) return false;
                if ((string)key.GetValue("InstallLocation") != Install.Root ||
                    (string)key.GetValue("UninstallString") != Command)
                    throw new IOException("An unrelated uninstall entry already exists.");
                return true;
            }
        }

        internal static Version RegisteredVersion()
        {
            using (RegistryKey key = Registry.CurrentUser.OpenSubKey(Key))
                return Release.Stable((string)key.GetValue("DisplayVersion"));
        }

        internal static void SetVersion(Version version)
        {
            using (RegistryKey key = Registry.CurrentUser.OpenSubKey(Key, true))
                key.SetValue("DisplayVersion", version.ToString());
        }

        private static void Shortcut(string label, string target, string args, bool remove)
        {
            string path = Path.Combine(Menu, label + ".lnk");
            Installation.RejectLink(path);
            if (remove && !File.Exists(path)) return;
            dynamic shell = Activator.CreateInstance(Type.GetTypeFromProgID("WScript.Shell", true));
            dynamic link = shell.CreateShortcut(path);
            if (File.Exists(path) && (!String.Equals((string)link.TargetPath, target, StringComparison.OrdinalIgnoreCase) ||
                (string)link.Arguments != args))
            {
                if (remove) return;
                throw new IOException("An unrelated shortcut already exists at " + path + ".");
            }
            if (remove) File.Delete(path);
            else
            {
                link.TargetPath = target;
                link.Arguments = args;
                link.WorkingDirectory = Install.Root;
                link.Save();
            }
        }

        private static void Shortcuts(bool remove)
        {
            Installation.RejectLink(Menu);
            if (!remove) Directory.CreateDirectory(Menu);
            Shortcut("BWinfo", Install.App, "", remove);
            Shortcut("BWinfo - Check and install updates", Install.Manager, "--check", remove);
            Shortcut("BWinfo - Update settings", Install.Manager, "--settings", remove);
            if (remove && Directory.Exists(Menu))
            {
                try { Directory.Delete(Menu, false); }
                catch (IOException) { }
            }
        }

        internal static void Register(Version version, bool existing)
        {
            try
            {
                Shortcuts(false);
                using (RegistryKey key = Registry.CurrentUser.CreateSubKey(Key))
                {
                    key.SetValue("DisplayName", "BWinfo");
                    key.SetValue("InstallLocation", Install.Root);
                    key.SetValue("DisplayIcon", Install.App);
                    key.SetValue("UninstallString", Command);
                    key.SetValue("NoModify", 1);
                    key.SetValue("NoRepair", 1);
                    key.SetValue("DisplayVersion", version.ToString());
                }
            }
            catch
            {
                if (!existing)
                {
                    Registry.CurrentUser.DeleteSubKey(Key, false);
                    Shortcuts(true);
                }
                throw;
            }
        }

        private static dynamic FindTask(dynamic folder)
        {
            dynamic task;
            try { task = folder.GetTask(TaskName); }
            catch (FileNotFoundException) { return null; }
            catch (COMException e)
            {
                if (e.ErrorCode == unchecked((int)0x80070002)) return null;
                throw;
            }
            dynamic actions = task.Definition.Actions;
            dynamic principal = task.Definition.Principal;
            string user = (string)principal.UserId;
            if (actions.Count != 1 || actions[1].Type != 0 ||
                !String.Equals((string)actions[1].Path, Install.Manager, StringComparison.OrdinalIgnoreCase) ||
                !String.Equals((string)actions[1].WorkingDirectory, Install.Root, StringComparison.OrdinalIgnoreCase) ||
                (string)actions[1].Arguments != "--auto" || principal.LogonType != 3 || principal.RunLevel != 0 ||
                (user != Sid && !String.Equals(user, WindowsIdentity.GetCurrent().Name, StringComparison.OrdinalIgnoreCase)))
                throw new IOException("An unrelated scheduled task already uses this name.");
            return task;
        }

        // TASK_LOGON_INTERACTIVE_TOKEN, TASK_RUNLEVEL_LUA. No saved credentials or service.
        internal static bool Automatic
        {
            get
            {
                using (RegistryKey key = Registry.CurrentUser.OpenSubKey(Key))
                    return key != null && (int)key.GetValue("AutomaticUpdates", 0) == 1;
            }
        }

        private static void SaveAutomatic(bool enable)
        {
            using (RegistryKey key = Registry.CurrentUser.OpenSubKey(Key, true))
                key.SetValue("AutomaticUpdates", enable ? 1 : 0);
        }

        internal static void Schedule(bool enable)
        {
            string warning = UpdateSchedule.Apply(enable, SaveAutomatic, ReconcileTask);
            if (warning != null) throw new IOException(TaskWarning(warning));
        }

        private static string TaskWarning(string reason)
        {
            return "Automatic updates are off. Windows could not confirm removal of the scheduled task \"" +
                TaskName + "\". It may remain in Task Scheduler.\r\n" + reason;
        }

        private static void ReconcileTask(bool enable)
        {
            dynamic service = Activator.CreateInstance(Type.GetTypeFromProgID("Schedule.Service", true));
            service.Connect();
            dynamic folder = service.GetFolder(@"\");
            dynamic task = FindTask(folder);
            if (!enable)
            {
                if (task != null) folder.DeleteTask(TaskName, 0);
                return;
            }
            dynamic definition = service.NewTask(0);
            definition.RegistrationInfo.Description = "Check for stable BWinfo updates once a day while signed in.";
            definition.Principal.UserId = Sid;
            definition.Principal.LogonType = 3;
            definition.Principal.RunLevel = 0;
            definition.Settings.StartWhenAvailable = true;
            definition.Settings.DisallowStartIfOnBatteries = false;
            definition.Settings.StopIfGoingOnBatteries = false;
            definition.Settings.ExecutionTimeLimit = "PT10M";
            dynamic trigger = definition.Triggers.Create(2); // TASK_TRIGGER_DAILY
            trigger.StartBoundary = DateTime.Now.AddMinutes(15).ToString("yyyy-MM-dd'T'HH:mm:ss", CultureInfo.InvariantCulture);
            trigger.DaysInterval = 1;
            dynamic action = definition.Actions.Create(0); // TASK_ACTION_EXEC
            action.Path = Install.Manager;
            action.Arguments = "--auto";
            action.WorkingDirectory = Install.Root;
            folder.RegisterTaskDefinition(TaskName, definition, task == null ? 2 : 4, Sid, null, 3);
        }

        internal static string Uninstall()
        {
            Install.RequireClosed();
            if (File.Exists(Install.App)) Release.Inspect(Install.App);
            string taskError = UpdateSchedule.Apply(false, SaveAutomatic, ReconcileTask);
            Shortcuts(true);
            // Windows can rename a running image but may hold it until process exit.
            string temp = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Temp");
            Directory.CreateDirectory(temp);
            string retired = Path.Combine(temp, "BWinfo-" + Guid.NewGuid().ToString("N") + ".tmp");
            Install.RemoveFiles(retired);
            Registry.CurrentUser.DeleteSubKey(Key, false);
            try { File.Delete(retired); }
            catch (IOException) { } // Windows Temp cleanup can reclaim the retired image.
            catch (UnauthorizedAccessException) { }
            return taskError == null ? null : TaskWarning(taskError);
        }
    }
}
