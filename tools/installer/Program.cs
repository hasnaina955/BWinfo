using System;
using System.Drawing;
using System.IO;
using System.Net;
using System.Reflection;
using System.Security.Principal;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace BWinfoSetup
{
    internal static class Program
    {
        private const string Title = "BWinfo";
        private const string AutomaticLabel = "Automatically install stable updates from GitHub each day";
        private static readonly Installation install = Windows.Install;

        private static bool? Choose(bool setup, bool enabled)
        {
            using (var dialog = new Form())
            {
                dialog.Text = setup ? "Install BWinfo " + Build.Number : "BWinfo update settings";
                dialog.Font = SystemFonts.MessageBoxFont;
                dialog.AutoScaleMode = AutoScaleMode.Font;
                dialog.StartPosition = FormStartPosition.CenterScreen;
                dialog.FormBorderStyle = FormBorderStyle.FixedDialog;
                dialog.MaximizeBox = dialog.MinimizeBox = false;
                dialog.ClientSize = new Size(470, 215);
                dialog.Icon = Icon.ExtractAssociatedIcon(Application.ExecutablePath);
                var description = new Label { Left = 20, Top = 16, Width = 430, Height = 65, UseMnemonic = false,
                    Text = setup ? "Install for this Windows account and add Start menu shortcuts?\r\n" + install.Root :
                        "BWinfo checks for updates while you are signed in. To update once, use BWinfo - Check and install updates in Start." };
                var automatic = new CheckBox { Text = AutomaticLabel, Checked = enabled, Left = 20, Top = 82,
                    Width = 430, Height = 32 };
                var note = new Label { Left = 40, Top = 116, Width = 405, Height = 45,
                    Text = "Uses Windows Task Scheduler. Updates wait until BWinfo is closed. You can change this choice in Start." };
                var ok = new Button { Left = 252, Top = 168, Width = 94, Height = 30, Text = setup ? "Install" : "Save",
                    DialogResult = DialogResult.OK };
                var cancel = new Button { Left = 356, Top = 168, Width = 94, Height = 30, Text = "Cancel",
                    DialogResult = DialogResult.Cancel };
                dialog.Controls.AddRange(new Control[] { description, automatic, note, ok, cancel });
                dialog.AcceptButton = ok;
                dialog.CancelButton = cancel;
                if (dialog.ShowDialog() != DialogResult.OK) return null;
                return automatic.Checked;
            }
        }

        private static bool ConfirmPreservation(string destination)
        {
            return MessageBox.Show("Windows cannot verify the installed bwinfo.exe. It might be damaged or belong to another program.\r\n\r\n" +
                "Keep the original file here and continue?\r\n" + destination +
                "\r\n\r\nChoose No to leave the installation unchanged.", Title, MessageBoxButtons.YesNo,
                MessageBoxIcon.Warning, MessageBoxDefaultButton.Button2) == DialogResult.Yes;
        }

#if SETUP
        private static byte[] Resource(string name, string digest)
        {
            using (var source = Assembly.GetExecutingAssembly().GetManifestResourceStream(name))
            using (var data = new MemoryStream())
            {
                if (source == null || source.Length > Release.MaxExe)
                    throw new InvalidDataException("Missing or oversized setup resource.");
                source.CopyTo(data);
                byte[] bytes = data.ToArray();
                if (Release.Hash(bytes) != digest)
                    throw new InvalidDataException("Setup is damaged. Download a fresh copy from GitHub.");
                return bytes;
            }
        }

        private static void Setup()
        {
            bool existing = Windows.Registered();
            if (!existing && (File.Exists(install.App) || File.Exists(install.Manager)))
                throw new IOException("A file already exists in " + install.Root + ". Move it before installing.");
            Version version = Release.Stable(Build.Number);
            if (existing && Windows.RegisteredVersion() > version)
                throw new InvalidDataException("A newer BWinfo version is already installed.");
            bool? automatic = Choose(true, !existing || Windows.Automatic);
            if (!automatic.HasValue) return;
            byte[] app = Resource("bwinfo.exe", Build.AppHash);
            byte[] updater = Resource("BWinfoUpdate.exe", Build.ManagerHash);
            if (existing && !install.PrepareRegisteredChange(version, Windows.RegisteredVersion(), ConfirmPreservation))
                return;
            Directory.CreateDirectory(install.Root);
            install.PutApp(version, app, delegate {
                Installation.Replace(install.Manager, updater, delegate { }, delegate {
                    Windows.Register(version, existing);
                });
            });
            try
            {
                Windows.Schedule(automatic.Value);
            }
            catch (Exception e)
            {
                MessageBox.Show("BWinfo was installed. Windows could not save the update schedule.\r\n" +
                    e.Message + "\r\nUse BWinfo - Update settings in Start to retry, or check for updates manually.",
                    Title, MessageBoxButtons.OK, MessageBoxIcon.Warning);
                return;
            }
            MessageBox.Show("BWinfo " + version + " is installed. Open BWinfo from the Start menu.\r\n\r\n" +
                "Automatic updates are " + (automatic.Value ? "on." : "off."), Title);
        }
#else
        private static string Check()
        {
            Version recorded = Windows.RegisteredVersion();
            Version manager = Release.Stable(Build.Number);
            return install.Update(Release.Fetch, Windows.SetVersion, recorded > manager ? recorded : manager);
        }

        private static void CheckWithProgress()
        {
            string result = null;
            Exception error = null;
            using (var progress = new Form())
            {
                progress.Text = "BWinfo updates";
                progress.Font = SystemFonts.MessageBoxFont;
                progress.AutoScaleMode = AutoScaleMode.Font;
                progress.StartPosition = FormStartPosition.CenterScreen;
                progress.FormBorderStyle = FormBorderStyle.FixedDialog;
                progress.ControlBox = false;
                progress.ClientSize = new Size(380, 96);
                progress.Controls.Add(new Label { Left = 20, Top = 17, Width = 340, Height = 30,
                    Text = "Checking GitHub for stable BWinfo updates..." });
                progress.Controls.Add(new ProgressBar { Left = 20, Top = 52, Width = 340, Height = 16,
                    Style = ProgressBarStyle.Marquee });
                progress.Shown += async delegate {
                    try { result = await Task.Run(new Func<string>(Check)); }
                    catch (Exception e) { error = e; }
                    finally { progress.Close(); }
                };
                progress.ShowDialog();
            }
            if (error != null) throw error;
            MessageBox.Show(result, Title);
        }

        private static void Manage(string option)
        {
            if (!String.Equals(Application.ExecutablePath, install.Manager, StringComparison.OrdinalIgnoreCase) ||
                !Windows.Registered()) throw new InvalidOperationException("Run BWinfo Setup first.");
            switch (option)
            {
                case "--auto":
                    if (Windows.Automatic) Check();
                    break;
                case "--check":
                    CheckWithProgress();
                    break;
                case "--settings":
                    bool? automatic = Choose(false, Windows.Automatic);
                    if (automatic.HasValue) Windows.Schedule(automatic.Value);
                    break;
                case "--uninstall":
                    if (MessageBox.Show("Remove BWinfo, its shortcuts and its update schedule for this account?\r\n" +
                        "Your recordings and settings will be kept.", "Uninstall BWinfo", MessageBoxButtons.YesNo,
                        MessageBoxIcon.Question, MessageBoxDefaultButton.Button2) == DialogResult.Yes)
                    {
                        if (!install.PrepareRegisteredChange(null, null, ConfirmPreservation)) return;
                        string warning = Windows.Uninstall();
                        MessageBox.Show("BWinfo has been removed." + (warning == null ? "" : "\r\n\r\n" + warning),
                            Title, MessageBoxButtons.OK, warning == null ? MessageBoxIcon.Information : MessageBoxIcon.Warning);
                    }
                    break;
                default: throw new ArgumentException("Use the BWinfo shortcuts in Start.");
            }
        }
#endif

        [STAThread]
        private static int Main(string[] args)
        {
            bool silent = args.Length == 1 && args[0] == "--auto";
            try
            {
                Application.EnableVisualStyles();
                if (new WindowsPrincipal(WindowsIdentity.GetCurrent()).IsInRole(WindowsBuiltInRole.Administrator))
                    throw new InvalidOperationException("Run BWinfo as a standard user, without elevation.");
                ServicePointManager.SecurityProtocol = SecurityProtocolType.Tls12;
                using (var mutex = new Mutex(false, @"Local\BWinfo-Setup-" + WindowsIdentity.GetCurrent().User.Value))
                {
                    bool acquired;
                    try { acquired = mutex.WaitOne(0); }
                    catch (AbandonedMutexException) { acquired = true; }
                    if (!acquired) throw new IOException("Another BWinfo setup or update is in progress.");
                    try
                    {
#if SETUP
                        if (args.Length != 0) throw new ArgumentException("Open BWinfo Setup without arguments.");
                        Setup();
#else
                        Manage(args.Length == 1 ? args[0] : "");
#endif
                    }
                    finally { mutex.ReleaseMutex(); }
                }
                return 0;
            }
            catch (Exception e)
            {
                if (!silent) MessageBox.Show(e.Message, Title, MessageBoxButtons.OK, MessageBoxIcon.Error);
                return 1;
            }
        }
    }
}
