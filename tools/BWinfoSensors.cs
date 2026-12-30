// Optional, one-way sensor publisher for the current Windows logon session.
// Compile with tools/build-sensors.ps1. No hardware control or command channel.
using System;
using System.Diagnostics;
using System.IO;
using System.IO.MemoryMappedFiles;
using System.Runtime.InteropServices;
using System.Security.AccessControl;
using System.Security.Principal;
using System.Text;
using System.Threading;
using LibreHardwareMonitor.Hardware;

internal static class BWinfoSensors
{
    const int Capacity = 256, RowBytes = 224, Size = 24 + RowBytes * Capacity;
    const string Name = @"Local\BWinfoSensors-v1";
    static readonly byte[] Frame = new byte[Size];
    static readonly ManualResetEvent Stop = new ManualResetEvent(false);
    static int count;

    [DllImport("kernel32.dll")]
    static extern ulong GetTickCount64();

    static bool PutText(int pos, int length, string text)
    {
        int bytes = Encoding.UTF8.GetByteCount(text);
        if (bytes == 0 || bytes >= length) return false;
        Encoding.UTF8.GetBytes(text, 0, text.Length, Frame, pos);
        return true;
    }

    static void Collect(IHardware hardware)
    {
        hardware.Update();
        foreach (ISensor sensor in hardware.Sensors)
        {
            if (count == Capacity) return;
            switch (sensor.SensorType)
            {
                case SensorType.Temperature:
                case SensorType.Fan:
                case SensorType.Power:
                case SensorType.Current:
                case SensorType.Voltage: break;
                default: continue;
            }
            float? value = sensor.Value;
            if (!value.HasValue || !(value.Value > 0 && value.Value <= 100000)) continue;
            int offset = 24 + count * RowBytes;
            Array.Clear(Frame, offset, RowBytes);
            if (!PutText(offset + 4, 20, sensor.SensorType.ToString()) ||
                !PutText(offset + 24, 104, sensor.Identifier.ToString()) ||
                !PutText(offset + 128, 96, sensor.Name)) continue;
            BitConverter.GetBytes(value.Value).CopyTo(Frame, offset);
            count++;
        }
        foreach (IHardware child in hardware.SubHardware) Collect(child);
    }

    static void Publish(MemoryMappedViewAccessor view, int version, ulong tick)
    {
        // Bracket the entire payload with a 32-bit sequence. Never hold the
        // write in progress flag during slow hardware calls.
        view.Write(0, unchecked(version - 1));
        Thread.MemoryBarrier();
        view.Write(4, 0x31535742); // BWS1
        view.Write(8, tick);
        view.Write(16, count);
        view.WriteArray(24, Frame, 24, count * RowBytes);
        Thread.MemoryBarrier();
        view.Write(0, version);
    }

    // The bundled GUI helper has no console. It follows the original window
    // process and an explicit stop event, even if BWinfo exits unexpectedly.
    static int Main(string[] args)
    {
        int pid;
        if (args.Length == 2 && args[0] == "--session" && int.TryParse(args[1], out pid) && pid > 0)
        {
            try
            {
                using (Process parent = Process.GetProcessById(pid))
                using (EventWaitHandle stop = EventWaitHandle.OpenExisting(
                    @"Local\BWinfo-Stop-" + pid, EventWaitHandleRights.Synchronize))
                {
                    if (parent.HasExited || stop.WaitOne(0)) return 0;
                    return Run(0, parent, stop);
                }
            }
            catch (Exception) { return 4; }
        }
        int seconds = 0;
        if (args.Length != 0 && (args.Length != 2 || args[0] != "--seconds" ||
            !int.TryParse(args[1], out seconds) || seconds < 1 || seconds > 86400))
        {
            Console.Error.WriteLine("Usage: BWinfoSensors.exe [--seconds 1..86400]");
            return 2;
        }
        Console.CancelKeyPress += delegate(object sender, ConsoleCancelEventArgs e) {
            e.Cancel = true;
            Stop.Set();
        };
        return Run(seconds, null, Stop);
    }

    static int Run(int seconds, Process parent, EventWaitHandle stop)
    {
        WindowsIdentity owner = WindowsIdentity.GetCurrent();
        if (!new WindowsPrincipal(owner).IsInRole(WindowsBuiltInRole.Administrator))
        {
            Console.Error.WriteLine("Start BWinfoSensors as administrator to access PawnIO.");
            return 3;
        }
        var security = new MemoryMappedFileSecurity();
        security.SetAccessRuleProtection(true, false);
        security.AddAccessRule(new AccessRule<MemoryMappedFileRights>(
            owner.User, MemoryMappedFileRights.Read, AccessControlType.Allow));
        try
        {
            using (var map = MemoryMappedFile.CreateNew(Name, Size, MemoryMappedFileAccess.ReadWrite,
                MemoryMappedFileOptions.None, security, HandleInheritability.None))
            using (var view = map.CreateViewAccessor())
            {
                // Reserved v1 field. Zero identifies a standalone publisher.
                view.Write(20, parent == null ? 0 : parent.Id);
                var computer = new Computer { IsCpuEnabled = true, IsMotherboardEnabled = true };
                int version = 0;
                try
                {
                    if (parent == null) Console.WriteLine("BWinfo  |  CPU and motherboard sensors  |  Ctrl+C to stop");
                    computer.Open();
                    Stopwatch lifetime = Stopwatch.StartNew();
                    int previous = -1;
                    do
                    {
                        ulong start = GetTickCount64();
                        count = 0;
                        foreach (IHardware hardware in computer.Hardware) Collect(hardware);
                        Publish(view, version = unchecked(version + 2), start);
                        if (parent == null && previous != count)
                            Console.WriteLine("{0:HH:mm:ss}    {1,3} active channels    1 s interval", DateTime.Now, count);
                        previous = count;
                    }
                    while (!stop.WaitOne(1000) && (parent == null || !parent.HasExited) &&
                           (seconds == 0 || lifetime.Elapsed.TotalSeconds < seconds));
                }
                finally
                {
                    count = 0;
                    Publish(view, unchecked(version + 2), 0);
                    computer.Close();
                }
            }
            return 0;
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine("Sensor provider stopped. " + ex.Message);
            return 1;
        }
    }
}
