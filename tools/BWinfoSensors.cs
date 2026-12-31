// Optional, one-way sensor publisher for the current Windows logon session.
// Compile with tools/build-sensors.ps1. No hardware control or command channel.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.IO.MemoryMappedFiles;
using System.Runtime.InteropServices;
using System.Security.AccessControl;
using System.Security.Principal;
using System.Text;
using System.Threading;
using LibreHardwareMonitor.Hardware;
using DiskInfoToolkit.Enums.Interop;
using DiskInfoToolkit.Interop.Enums;

internal static class BWinfoSensors
{
    const int Capacity = 256, RowBytes = 224, Size = 24 + RowBytes * Capacity;
    const string Name = @"Local\BWinfoSensors-v1";
    static readonly byte[] Frame = new byte[Size];
    static readonly ManualResetEvent Stop = new ManualResetEvent(false);
    static readonly HashSet<string> Ids = new HashSet<string>(StringComparer.Ordinal);
    static readonly List<Reading> Clocks = new List<Reading>();
    static readonly List<Reading> Details = new List<Reading>();
    static readonly string[] SpdTiming = { "tCK", null, "tAA", "tRCD", "tRP", "tRAS", "tRC" };
    static bool hasInterval;
    static int count;

    [DllImport("kernel32.dll")]
    static extern ulong GetTickCount64();

    struct Reading
    {
        public readonly string Type, Id, Channel;
        public readonly float Value;

        public Reading(string type, string id, string channel, float value)
        {
            Type = type;
            Id = id;
            Channel = channel;
            Value = value;
        }
    }

    static bool PutText(int pos, int length, string text)
    {
        int bytes = Encoding.UTF8.GetByteCount(text);
        if (bytes == 0 || bytes >= length) return false;
        Encoding.UTF8.GetBytes(text, 0, text.Length, Frame, pos);
        return true;
    }

    static void Add(Reading row)
    {
        if (count == Capacity || String.IsNullOrEmpty(row.Channel) || Ids.Contains(row.Id)) return;
        int offset = 24 + count * RowBytes;
        Array.Clear(Frame, offset, RowBytes);
        if (!PutText(offset + 4, 20, row.Type) || !PutText(offset + 24, 104, row.Id) ||
            !PutText(offset + 128, 96, row.Channel)) return;
        BitConverter.GetBytes(row.Value).CopyTo(Frame, offset);
        Ids.Add(row.Id);
        count++;
    }

    static void Collect(IHardware hardware)
    {
        bool memory = hardware.HardwareType == HardwareType.Memory;
        string dimmId = memory ? hardware.Identifier.ToString() : null;
        if (memory && !dimmId.StartsWith("/memory/dimm/", StringComparison.Ordinal)) return;
        hardware.Update();
        foreach (ISensor sensor in hardware.Sensors)
        {
            if (count == Capacity) return;
            float? sample = sensor.Value;
            if (!sample.HasValue) continue;
            float value = sample.Value;
            if (Single.IsNaN(value) || Single.IsInfinity(value)) continue;
            if (memory)
            {
                // Only the common DDR4/DDR5 SPD minima have these indices in 0.9.6.
                // They are specifications, distinct from the active memory clock.
                if (sensor.SensorType == SensorType.Timing && Details.Count < Capacity)
                {
                    int timing = sensor.Index - 20;
                    if (timing >= 0 && timing < SpdTiming.Length && SpdTiming[timing] != null &&
                        value > 0 && value <= 100)
                    {
                        string label = "DIMM #" + dimmId.Substring("/memory/dimm/".Length) +
                                       " SPD " + SpdTiming[timing] + " min";
                        Details.Add(new Reading("Timing", sensor.Identifier.ToString(), label, value));
                    }
                }
                // Other DIMM temperature indices are fixed SPD resolution and limits.
                if (sensor.SensorType != SensorType.Temperature || sensor.Index != 0) continue;
            }
            switch (sensor.SensorType)
            {
                case SensorType.Control:
                    // Read only the reported Super I/O output, never the control object.
                    if (hardware.HardwareType == HardwareType.SuperIO && value >= 0 && value <= 100 &&
                        Details.Count < Capacity)
                        Details.Add(new Reading("Control", sensor.Identifier.ToString(),
                                                sensor.Name + " control level", value));
                    continue;
                case SensorType.Load:
                    // GenericCpu's index 1 is the maximum logical thread load. Total and
                    // individual thread loads already come from the native reader.
                    if (hasInterval && hardware.HardwareType == HardwareType.Cpu && sensor.Index == 1 &&
                        sensor.Name == "CPU Core Max" && value >= 0 && value <= 100 && Details.Count < Capacity)
                        Details.Add(new Reading("Load", sensor.Identifier.ToString(), "Busiest thread load", value));
                    continue;
                case SensorType.Temperature: if (value <= 0 || value > (memory ? 125 : 200)) continue; break;
                case SensorType.Fan: if (value < 0 || value > 100000) continue; break;
                case SensorType.Flow: if (value < 0 || value > 10000) continue; break;
                case SensorType.Power: if (value < 0 || value > 5000) continue; break;
                case SensorType.Current: if (value < 0 || value > 2000) continue; break;
                case SensorType.Voltage: if (value <= 0 || value > 60) continue; break;
                case SensorType.Clock:
                    if (value < 0 || value > 20000) continue;
                    break;
                case SensorType.Factor:
                    // In 0.9.6 AMD Zen core factors are clock multipliers.
                    if (value <= 0 || value > 256 ||
                        !sensor.Identifier.ToString().StartsWith("/amdcpu/", StringComparison.Ordinal) ||
                        !sensor.Name.StartsWith("Core #", StringComparison.Ordinal)) continue;
                    break;
                default: continue;
            }
            var row = new Reading(sensor.SensorType.ToString(), sensor.Identifier.ToString(), sensor.Name, value);
            if (sensor.SensorType == SensorType.Clock || sensor.SensorType == SensorType.Factor)
                Clocks.Add(row);
            else Add(row);
        }
        foreach (IHardware child in hardware.SubHardware) TryCollect(child);
    }

    static void TryCollect(IHardware hardware)
    {
        try { Collect(hardware); }
        catch (Exception ex) { Console.Error.WriteLine("Hardware update failed. " + ex.Message); }
    }

    // Use LHM's bundled disk library directly. LHM's generic disk sensors
    // collapse absent nullable temperature and remaining life into zero.
    sealed class DiskSample
    {
        public readonly ulong Tick = GetTickCount64();
        public readonly List<Reading> Rows = new List<Reading>();

        public void Read(DiskInfoToolkit.Storage disk)
        {
            if (disk.IsNVMe || disk.DriveNumber < 0 || disk.DriveNumber > 65535 ||
                (disk.BusType != StorageBusType.BusTypeAta && disk.BusType != StorageBusType.BusTypeSata)) return;
            // DiskInfoToolkit 1.1.2 replaces the attribute objects after a successful
            // ATA refresh. A failed request can return with the old list intact.
            var before = disk.Smart == null ? null : disk.Smart.SmartAttributes;
            var previous = before != null && before.Count != 0 ? before[0] : null;
            disk.Update();
            var smart = disk.Smart;
            if (smart == null || smart.SmartAttributes == null || smart.SmartAttributes.Count == 0 ||
                Object.ReferenceEquals(previous, smart.SmartAttributes[0])) return;
            string number = disk.DriveNumber.ToString(CultureInfo.InvariantCulture);
            string id = "/ata/" + number + "/";
            string label = "Disk " + number + " ";
            int? temp = smart.Temperature;
            int? life = smart.Life;
            if (temp >= 0 && temp <= 125)
                Rows.Add(new Reading("Temperature", id + "temperature/0", label + "Temperature", temp.Value));
            if (life >= 0 && life <= 100 && Rows.Count < Capacity)
                Rows.Add(new Reading("Life", id + "life/0", label + "Life remaining", life.Value));
            foreach (var item in smart.SmartAttributes)
            {
                if (Rows.Count >= Capacity) break;
                if (item == null || item.Info == null || item.Attribute.RawValue == null ||
                    item.Attribute.RawValue.Length < 6 || item.Info.ID != item.Attribute.ID) continue;
                string description;
                switch (item.Info.Type)
                {
                    case SmartAttributeType.PowerOnHours:
                        // The toolkit cannot resolve every vendor's time base. Do not
                        // label unknown units or its default zero as measured hours.
                        if (item.Info.ID == 9 && disk.DetectedTimeUnitType == TimeUnitType.PowerOnHours &&
                            smart.DetectedPowerOnHours > 0 && smart.DetectedPowerOnHours <= 16777216 &&
                            smart.DetectedPowerOnHours == item.Attribute.RawValueULong)
                            Rows.Add(new Reading("PowerOnHours", id + "hours/0",
                                                 label + "Power on", smart.DetectedPowerOnHours));
                        continue;
                    case SmartAttributeType.ReallocatedSectorsCount: description = "Reallocated sectors"; break;
                    case SmartAttributeType.PendingSectorCount: description = "Pending sectors"; break;
                    case SmartAttributeType.UncorrectableSectorCount: description = "Uncorrectable sectors"; break;
                    case SmartAttributeType.CRCErrorCount: description = "CRC errors"; break;
                    case SmartAttributeType.ReallocationEventCount: description = "Reallocation events"; break;
                    case SmartAttributeType.PowerCycleCount: description = "Power cycles"; break;
                    case SmartAttributeType.StartStopCount:
                    case SmartAttributeType.SpinRetryCount:
                    case SmartAttributeType.RecalibrationRetries:
                    case SmartAttributeType.PowerOffRetractCount:
                    case SmartAttributeType.LoadUnloadCycleCount:
                    case SmartAttributeType.EndToEndError:
                    case SmartAttributeType.UncorrectableErrors:
                    case SmartAttributeType.OfflineUncorrectableErrors:
                    case SmartAttributeType.UnsafeShutdownCount:
                    case SmartAttributeType.UnexpectedPowerLoss:
                    case SmartAttributeType.ProgramFailCount:
                    case SmartAttributeType.EraseFailCount:
                    case SmartAttributeType.BadBlockCount:
                    case SmartAttributeType.WearLevelingCount:
                    case SmartAttributeType.SATADownshiftCount:
                        // Preserve the toolkit's vendor mapping, e.g. factory vs grown bad blocks.
                        description = item.Info.Name;
                        if (String.IsNullOrEmpty(description)) continue;
                        break;
                    default: continue;
                }
                // The v1 float must represent the complete integer exactly.
                ulong raw = item.Attribute.RawValueULong;
                if (raw > 16777216 || item.Info.ID == 0 || item.Info.ID == 255) continue;
                string attr = item.Info.ID.ToString(CultureInfo.InvariantCulture);
                string channel = label + "SMART " + attr + " " + description;
                Rows.Add(new Reading("SmartRaw", id + "smart/" + attr, channel, raw));
            }
        }
    }

    static volatile DiskSample latestDisk;

    static void ReadDisks(object state)
    {
        var stop = (EventWaitHandle)state;
        try
        {
            DiskInfoToolkit.StorageManager.ReloadStorages();
            do
            {
                var sample = new DiskSample();
                foreach (var disk in DiskInfoToolkit.StorageManager.Storages.ToArray())
                {
                    if (stop.WaitOne(0) || sample.Rows.Count >= Capacity) break;
                    try { sample.Read(disk); }
                    catch (Exception ex) { Console.Error.WriteLine("Disk update failed. " + ex.Message); }
                }
                latestDisk = sample;
            } while (!stop.WaitOne(1000));
        }
        catch (Exception ex) { Console.Error.WriteLine("Disk reader unavailable. " + ex.Message); }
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
                    if (parent == null) Console.WriteLine("BWinfo  |  Advanced sensors  |  Ctrl+C to stop");
                    computer.Open();
                    new Thread(ReadDisks) { IsBackground = true }.Start(stop);
                    Stopwatch lifetime = Stopwatch.StartNew();
                    int previous = -1;
                    do
                    {
                        ulong start = GetTickCount64();
                        count = 0;
                        Ids.Clear();
                        Clocks.Clear();
                        Details.Clear();
                        var devices = computer.Hardware;
                        foreach (IHardware hardware in devices)
                            if (hardware.HardwareType != HardwareType.Memory) TryCollect(hardware);
                        foreach (IHardware hardware in devices)
                            if (hardware.HardwareType == HardwareType.Memory) TryCollect(hardware);
                        // Never refresh an old disk sample's timestamp. A blocked drive
                        // must neither stall nor prematurely expire the main reader.
                        DiskSample disk = latestDisk;
                        if (disk != null && disk.Rows.Count != 0 && count < Capacity &&
                            GetTickCount64() - disk.Tick <= 1500)
                        {
                            foreach (var row in disk.Rows) Add(row);
                            start = Math.Min(start, disk.Tick);
                        }
                        // Preserve live CPU, board and disk readings on large systems.
                        foreach (var clock in Clocks) Add(clock);
                        foreach (var detail in Details) Add(detail);
                        Publish(view, version = unchecked(version + 2), start);
                        hasInterval = true;
                        if (previous < 0)
                        {
                            try { computer.IsMemoryEnabled = true; }
                            catch (Exception ex) { Console.Error.WriteLine("DIMM reader unavailable. " + ex.Message); }
                        }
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
