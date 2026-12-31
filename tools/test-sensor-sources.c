// Native Windows tests. All data is synthetic, with no public mapping or WMI writes.
#include "../win_probe.c"
#include <assert.h>
#include <math.h>

static void test_wall_source(void) {
    HwinfoReading_t sample = {0};
    strcpy_s(sample.szLabelUser, sizeof(sample.szLabelUser), "PSU Input Power");
    strcpy_s(sample.szLabelOrig, sizeof(sample.szLabelOrig), "GPU Power");
    strcpy_s(sample.szUnit, sizeof(sample.szUnit), "W");
    assert(!strcmp(hwinfo_power_kind(&sample, 100, 101), "hwinfo-power"));
    strcpy_s(sample.szLabelOrig, sizeof(sample.szLabelOrig), "AC Input Power");
    assert(!strcmp(hwinfo_power_kind(&sample, 100, 110), "wall-power"));
    assert(!hwinfo_power_kind(&sample, 100, 111));
    assert(!hwinfo_power_kind(&sample, 100, 99));
    assert(!hwinfo_power_kind(&sample, 0, 0));
    strcpy_s(sample.szUnit, sizeof(sample.szUnit), "Wh");
    assert(!strcmp(hwinfo_power_kind(&sample, 100, 101), "hwinfo-power"));
}

static void test_json_runs(void) {
    StrBuf text = {0};
    sb_json_str(&text, "a\"b\\c\b\f\n\r\t\x01" "d\xc2\xb0");
    assert(!text.oom && !strcmp(text.data, "\"a\\\"b\\\\c\\b\\f\\n\\r\\t\\u0001d\xc2\xb0\""));
    free(text.data);
}

static DWORD counter_bytes = 128, counter_calls;
static PDH_STATUS WINAPI fake_read_array(PDH_HCOUNTER handle, DWORD format, DWORD *bytes, DWORD *count,
                                         PDH_FMT_COUNTERVALUE_ITEM_W *items) {
    (void)handle;
    assert(format == PDH_FMT_DOUBLE);
    ++counter_calls;
    if (!counter_bytes) return PDH_INVALID_DATA;
    if (*bytes < counter_bytes) {
        *bytes = items ? 0 : counter_bytes;
        return (PDH_STATUS)PDH_MORE_DATA;
    }
    *count = 1;
    items[0].FmtValue.doubleValue = counter_calls;
    return ERROR_SUCCESS;
}

static void test_counter_buffer(void) {
    DWORD count;
    PDH_FMT_COUNTERVALUE_ITEM_W *items = read_counter_array(fake_read_array, NULL, PDH_FMT_DOUBLE, &count);
    assert(items && count == 1 && counter_calls == 2 && items->FmtValue.doubleValue == 2);
    assert(read_counter_array(fake_read_array, NULL, PDH_FMT_DOUBLE, &count) == items);
    assert(counter_calls == 3 && items->FmtValue.doubleValue == 3);
    counter_bytes = pdh_capacity + 1;
    items = read_counter_array(fake_read_array, NULL, PDH_FMT_DOUBLE, &count);
    assert(items && count == 1 && counter_calls == 6 && items->FmtValue.doubleValue == 6);
    counter_bytes = 4 * 1024 * 1024 + 1;
    assert(!read_counter_array(fake_read_array, NULL, PDH_FMT_DOUBLE, &count));
    counter_bytes = 0;
    assert(!read_counter_array(fake_read_array, NULL, PDH_FMT_DOUBLE, &count));
    free(pdh_items);
    pdh_items = NULL;
    pdh_capacity = 0;
}

static int adapter_count = 3, discoveries, discovery_failed, temperatures, adl_stops, nvml_stops;
static int fake_num(void *ctx, int *count) {
    assert(ctx == &adl);
    *count = adapter_count;
    return 0;
}

static int fake_info(void *ctx, ADLAdapterInfo_t *rows, int bytes) {
    assert(ctx == &adl && bytes == (int)sizeof(*rows) * adapter_count);
    ++discoveries;
    if (discovery_failed) return -1;
    for (int i = 0; i < adapter_count; ++i) {
        rows[i].iPresent = 1;
        rows[i].iAdapterIndex = i + 10;
        rows[i].iBusNumber = i / 2;
    }
    memcpy(rows[0].strAdapterName, " Radeon ", 8);
    return 0;
}

static int fake_temp(void *ctx, int index, int sensor, ADLTemp_t *temp) {
    assert(ctx == &adl && (index == 10 || index == 12) && sensor == 0);
    temp->iTemperature = 50000 + ++temperatures * 1000;
    return 0;
}

static int fake_adl_stop(void *ctx) { assert(ctx == &adl); ++adl_stops; return 0; }
static int fake_nvml_stop(void) { ++nvml_stops; return 0; }

static void test_gpu_cache(void) {
    adl.attempted = 1;
    adl.ctx = &adl;
    adl.pNum = fake_num;
    adl.pInfo = fake_info;
    adl.pTemp = fake_temp;
    adl.destroy = fake_adl_stop;
    nvml.ready = 1;
    nvml.shutdown = fake_nvml_stop;
    StrBuf rows = {0};
    int first = 1;
    emit_amd_adl_sensors(&rows, &first, 0);
    assert(discoveries == 1 && temperatures == 2);
    assert(strstr(rows.data, "\"Radeon Temp\"") && strstr(rows.data, "\"AMD GPU 1 Temp\""));
    assert(strstr(rows.data, "gpu0/temp") && strstr(rows.data, "gpu1/temp") && strstr(rows.data, "51.0 "));
    adl.refresh_at = UINT64_MAX;
    emit_amd_adl_sensors(&rows, &first, 1);
    assert(discoveries == 1 && temperatures == 4 && strstr(rows.data, "54.0 "));
    refresh_adl(0, 100);
    refresh_adl(1, 15099);
    assert(discoveries == 2);
    refresh_adl(1, 15100);
    assert(discoveries == 3);
    adapter_count = 2;
    refresh_adl(1, 15101);
    assert(discoveries == 4 && adl.gpu_count == 1);
    discovery_failed = 1;
    size_t len = rows.len;
    emit_amd_adl_sensors(&rows, &first, 0);
    assert(!adl.gpu_count && rows.len == len);
    discovery_failed = 0;
    emit_amd_adl_sensors(&rows, &first, 1);
    assert(rows.len > len && discoveries == 6);
    adapter_count = 129;
    refresh_adl(1, 15102);
    assert(!adl.gpu_count && discoveries == 6);
    stop_gpu_drivers();
    stop_gpu_drivers();
    assert(adl_stops == 1 && nvml_stops == 1 && !adl.attempted && !nvml.ready);
    free(rows.data);
}

static void test_core_temp(void) {
    CoreTempPrefix data = {0};
    data.cores = 2;
    data.sockets = 2;
    data.fahrenheit = 1;
    data.temperature[0] = 104;
    data.temperature[1] = NAN;
    data.temperature[2] = 122;
    data.temperature[3] = INFINITY;
    HANDLE h = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof(data), NULL);
    assert(h);
    void *view = MapViewOfFile(h, FILE_MAP_WRITE, 0, 0, sizeof(data));
    assert(view);
    memcpy(view, &data, sizeof(data));
    UnmapViewOfFile(view);
    StrBuf rows = {0};
    int first = 1;
    emit_core_temp_mapping(&rows, &first, h);
    CloseHandle(h);
    assert(!first && !rows.oom);
    assert(strstr(rows.data, "coretemp/cpu/0/core/0") && strstr(rows.data, "40.0 °C"));
    assert(strstr(rows.data, "coretemp/cpu/1/core/0") && strstr(rows.data, "50.0 °C"));
    assert(!strstr(rows.data, "/core/1") && strstr(rows.data, "},{"));
    free(rows.data);
    rows = (StrBuf){0};
    first = 1;
    data.delta = 1;
    emit_core_temp_data(&rows, &first, &data);
    data.delta = 0;
    data.fahrenheit = 2;
    emit_core_temp_data(&rows, &first, &data);
    data.fahrenheit = 0;
    data.cores = UINT32_MAX;
    emit_core_temp_data(&rows, &first, &data);
    data.cores = 129;
    emit_core_temp_data(&rows, &first, &data);
    data.sockets = 0;
    emit_core_temp_data(&rows, &first, &data);
    assert(first && !rows.len);
}

static const wchar_t *test_channel = L"Core \"Tctl/Tdie\"";
static VARTYPE test_type = VT_R4;
static HRESULT STDMETHODCALLTYPE sensor_get(IWbemClassObject *self, LPCWSTR key, LONG flags,
                                             VARIANT *out, CIMTYPE *type, LONG *flavor) {
    (void)self; (void)flags; (void)type; (void)flavor;
    if (!wcscmp(key, L"Value")) {
        V_VT(out) = test_type;
        if (test_type == VT_R4) V_R4(out) = 61.5f;
    } else {
        V_VT(out) = VT_BSTR;
        V_BSTR(out) = SysAllocString(!wcscmp(key, L"Identifier") ? L"/amdcpu/0/temperature/2" :
                                     !wcscmp(key, L"SensorType") ? L"Temperature" : test_channel);
    }
    return S_OK;
}

static void test_monitor(void) {
    IWbemClassObjectVtbl vtable = {0};
    vtable.Get = sensor_get;
    IWbemClassObject row = {&vtable};
    const MonitorSource *lhm = &monitor_sources[0], *ohm = &monitor_sources[1];
    StrBuf rows = {0};
    int first = 1;
    monitor_row(&rows, &first, lhm, &row);
    assert(!first && strstr(rows.data, "lhm/amdcpu/0/temperature/2"));
    assert(strstr(rows.data, "cpu-temp") && strstr(rows.data, "61.5 °C"));
    assert(strstr(rows.data, "LHM CPU Core \\\"Tctl/Tdie\\\""));
    emit_monitor_data(&rows, &first, ohm, "/lpc/nct/0/temperature/1", "Temperature", "CPU", 36);
    emit_monitor_data(&rows, &first, ohm, "/lpc/nct/0/fan/1", "Fan", "Pump", 1864);
    emit_monitor_data(&rows, &first, lhm, "/intelcpu/0/voltage/1", "Voltage", "VID", 1.125);
    assert(strstr(rows.data, "OHM Board CPU") && strstr(rows.data, "board-temp"));
    assert(strstr(rows.data, "1864 RPM") && strstr(rows.data, "1.125 V"));
    size_t len = rows.len;
    test_type = VT_NULL;
    monitor_row(&rows, &first, lhm, &row);
    test_type = VT_R4;
    test_channel = L"Bad\x1b[2J";
    monitor_row(&rows, &first, lhm, &row);
    emit_monitor_data(&rows, &first, ohm, "/gpu/0/temperature/0", "Temperature", "CPU", 35);
    emit_monitor_data(&rows, &first, lhm, "/lpc/nct/fan/1", "Fan", "Case", 0);
    emit_monitor_data(&rows, &first, lhm, "/amdcpu/0/clock/1", "Clock", "Core", 3200);
    emit_monitor_data(&rows, &first, lhm, "/amdcpu/0/load/1", "Load", "Busiest thread", 60);
    emit_monitor_data(&rows, &first, lhm, "/lpc/nct6687d/0/control/1", "Control", "Pump", 50);
    emit_monitor_data(&rows, &first, lhm, "/memory/dimm/0/timing/20", "Timing", "tCK", 0.625);
    emit_monitor_data(&rows, &first, lhm, "/ata/2/hours/0", "PowerOnHours", "Power on", 888);
    emit_monitor_data(&rows, &first, lhm, "/amdcpu/0/temperature/2", "Temperature", "Die", NAN);
    emit_monitor_data(&rows, &first, lhm, "/amdcpu/0/temperature/2", "Temperature", "Die", 999);
    assert(rows.len == len);

    StrBuf out = {0};
    monitor_cache.rows = rows;
    monitor_cache.state = MONITOR_READY;
    monitor_cache.sampled = GetTickCount64() - 3001;
    emit_monitor_snapshot(&out, &first);
    monitor_cache.sampled = GetTickCount64();
    monitor_cache.state = MONITOR_FAILED;
    emit_monitor_snapshot(&out, &first);
    monitor_cache.state = MONITOR_STARTING;
    emit_monitor_snapshot(&out, &first);
    monitor_cache.state = MONITOR_EMPTY;
    emit_monitor_snapshot(&out, &first);
    assert(!out.len);
    monitor_cache.state = MONITOR_READY;
    emit_monitor_snapshot(&out, &first);
    assert(out.len == rows.len + 1 && out.data[0] == ',' && !strcmp(out.data + 1, rows.data));
    stop_independent_sensors();
    emit_monitor_snapshot(&out, &first);
    assert(out.len == rows.len + 1);
    free(out.data);
    free(rows.data);
}

static void test_core_delta(void) {
    CpuTimes a = {0}, b = {0};
    double value;
    assert(!cpu_interval(&a, &b, &value));
    b.KernelTime.QuadPart = 75; b.UserTime.QuadPart = 25; b.IdleTime.QuadPart = 55;
    assert(cpu_interval(&a, &b, &value) && value == 45);
    assert(!cpu_interval(&b, &a, &value));
    b.IdleTime.QuadPart = 101;
    assert(!cpu_interval(&a, &b, &value));
    b.IdleTime.QuadPart = b.KernelTime.QuadPart = 100; b.UserTime.QuadPart = 0;
    assert(cpu_interval(&a, &b, &value) && value == 0);
}

static void test_provider(void) {
    SensorFrame frame = {2, 0x31535742, 11000, 1};
    frame.rows[0] = (SensorRecord){68.5f, "Temperature", "/amdcpu/0/temperature/0", "Tctl/Tdie"};
    int first = 1;
    StrBuf rows = {0};
    assert(!emit_sensor_frame(&rows, &first, &frame, 14001));
    assert(!emit_sensor_frame(&rows, &first, &frame, 10000));
    frame.seq = 1;
    assert(!emit_sensor_frame(&rows, &first, &frame, 11000));
    frame.seq = 2;
    frame.count = UINT32_MAX;
    assert(!emit_sensor_frame(&rows, &first, &frame, 11000));
    frame.count = 2;
    memset(&frame.rows[1], 'A', sizeof(SensorRecord));
    frame.magic++;
    assert(!emit_sensor_frame(&rows, &first, &frame, 11000));
    assert(!rows.len && first);
    frame.magic--;
    assert(emit_sensor_frame(&rows, &first, &frame, 11000));
    assert(strstr(rows.data, "68.5 °C") && !strstr(rows.data, "},{"));
    assert(strstr(rows.data, "lhm/amdcpu/0/temperature/0") && strstr(rows.data, "LHM CPU Tctl/Tdie"));
    free(rows.data);
}

static void test_advanced_channels(void) {
    SensorFrame frame = {2, 0x31535742, 11000};
    const SensorRecord examples[] = {
        { 0, "Fan", "/lpc/nct/0/fan/0", "Stopped fan" },
        { 0, "Flow", "/lpc/ec/flow/0", "Water Flow" },
        { 0, "Power", "/amdcpu/0/power/3", "Core #1" },
        { 0, "Current", "/lpc/ec/current/1", "Rail" },
        { 0, "Clock", "/amdcpu/0/clock/1", "Core #1 (Effective)" },
        { 3825.5f, "Clock", "/intelcpu/0/clock/1", "Core #1" },
        { 100, "Clock", "/motherboard/clock/0", "Bus" },
        { 38.25f, "Factor", "/amdcpu/0/factor/1", "Core #1" },
        { 44.5f, "Temperature", "/memory/dimm/2/temperature/0", "DIMM #2" },
        { 39, "Temperature", "/ata/2/temperature/0", "Disk 2 Temperature" },
        { 0, "Life", "/ata/2/life/0", "Disk 2 Life remaining" },
        { 0, "SmartRaw", "/ata/2/smart/197", "Disk 2 SMART 197 Pending sectors" },
        { 16777216, "SmartRaw", "/ata/2/smart/12", "Disk 2 SMART 12 Power cycles" },
        { 0, "Control", "/lpc/nct6687d/0/control/0", "CPU Fan control level" },
        { 42.5f, "Control", "/lpc/nct6687d/0/control/1", "Pump Fan control level" },
        { 100, "Load", "/amdcpu/0/load/1", "Busiest thread load" },
        { 0.625f, "Timing", "/memory/dimm/2/timing/20", "DIMM #2 SPD tCK min" },
        { 13.75f, "Timing", "/memory/dimm/2/timing/22", "DIMM #2 SPD tAA min" },
        { 45, "Timing", "/memory/dimm/2/timing/26", "DIMM #2 SPD tRC min" },
        { 6284, "PowerOnHours", "/ata/2/hours/0", "Disk 2 Power on" },
        { 14, "SmartRaw", "/ata/2/smart/193", "Disk 2 SMART 193 Load/Unload Cycle Count" },
        { 99, "Control", "/lpc/nct6687d/0/control/0", "Duplicate" },
        { 800, "Fan", "/lpc/nct/0/fan/0", "Duplicate" },
        { 100, "Life", "/ata/2/life/0", "Duplicate" }
    };
    memcpy(frame.rows, examples, sizeof(examples));
    frame.count = ARRAYSIZE(examples);
    int first = 1;
    StrBuf rows = {0};
    assert(emit_sensor_frame(&rows, &first, &frame, 14000));
    assert(strstr(rows.data, "0 RPM") && strstr(rows.data, "0.0 L/h"));
    assert(strstr(rows.data, "0.0 W") && strstr(rows.data, "0.000 A"));
    assert(strstr(rows.data, "0.0 MHz") && strstr(rows.data, "3825.5 MHz"));
    assert(strstr(rows.data, "cpu-clock") && strstr(rows.data, "board-clock"));
    assert(strstr(rows.data, "cpu-multiplier") && strstr(rows.data, "38.25 x"));
    assert(strstr(rows.data, "memory-temp") && strstr(rows.data, "44.5 °C"));
    assert(strstr(rows.data, "disk-temp") && strstr(rows.data, "39.0 °C"));
    assert(strstr(rows.data, "disk-life") && strstr(rows.data, "0 %"));
    assert(strstr(rows.data, "disk-smart") && strstr(rows.data, "lhm/ata/2/smart/197"));
    assert(strstr(rows.data, "0 raw") && strstr(rows.data, "16777216 raw"));
    assert(strstr(rows.data, "board-fan-control") && strstr(rows.data, "LHM Board Pump Fan control level"));
    assert(strstr(rows.data, "\"value\":\"0.0 %\"") && strstr(rows.data, "42.5 %"));
    assert(strstr(rows.data, "cpu-max-load") && strstr(rows.data, "100.0 %"));
    assert(strstr(rows.data, "memory-spd-timing") && strstr(rows.data, "0.625 ns"));
    assert(strstr(rows.data, "13.750 ns") && strstr(rows.data, "45.000 ns"));
    assert(strstr(rows.data, "disk-power-hours") && strstr(rows.data, "6284 h"));
    assert(strstr(rows.data, "lhm/ata/2/smart/193") && strstr(rows.data, "14 raw"));
    assert(!strstr(rows.data, "Duplicate"));
    free(rows.data);

    const SensorRecord invalid[] = {
        { 20001, "Clock", "/amdcpu/0/clock/0", "High" },
        { NAN, "Clock", "/amdcpu/0/clock/1", "Not finite" },
        { INFINITY, "Flow", "/lpc/ec/flow/1", "Not finite" },
        { 38, "Factor", "/intelcpu/0/factor/1", "Not a Zen multiplier" },
        { 70, "Load", "/amdcpu/0/load/0", "Duplicate total load" },
        { 70, "Load", "/amdcpu/0/load/2", "Duplicate thread load" },
        { 101, "Load", "/amdcpu/0/load/1", "Invalid maximum" },
        { 70, "Load", "/gpu-amd/0/load/1", "Duplicate GPU load" },
        { 70, "Load", "/amdcpu/0/load/01", "Ambiguous" },
        { 101, "Control", "/lpc/nct6687d/0/control/1", "High" },
        { -1, "Control", "/lpc/nct6687d/0/control/2", "Negative" },
        { 50, "Control", "/lpc/nct6687d/0/fan/1", "RPM channel" },
        { 50, "Control", "/lpc/ec/control/1", "Missing slot" },
        { 50, "Control", "/lpc//0/control/0", "Missing chip" },
        { 50, "Control", "/lpc/nct6687d/00/control/1", "Ambiguous slot" },
        { 50, "Control", "/lpc/nct6687d/0/control/1/2", "Extra segment" },
        { 50, "Control", "/amdcpu/0/control/1", "CPU control" },
        { 50, "Control", "/gpu-amd/0/control/1", "GPU control" },
        { 0, "Timing", "/memory/dimm/1/timing/20", "Missing timing" },
        { 1, "Timing", "/memory/dimm/1/timing/21", "Maximum" },
        { 1, "Timing", "/memory/dimm/1/timing/27", "Different DDR indices" },
        { 101, "Timing", "/memory/dimm/1/timing/22", "High" },
        { 1, "Timing", "/memory/dimm/1/temperature/0", "Not a timing" },
        { 0, "PowerOnHours", "/ata/0/hours/0", "Missing hours" },
        { 7.5f, "PowerOnHours", "/ata/0/hours/0", "Fractional hours" },
        { 7, "PowerOnHours", "/ata/0/smart/9", "Wrong unit" },
        { 7, "PowerOnHours", "/nvme/0/hours/0", "Duplicate NVMe" },
        { 70, "Clock", "/gpu/0/clock/0", "GPU" },
        { 99, "Temperature", "/memory/dimm/2/temperature/4", "Critical limit" },
        { 70, "Temperature", "/memory/dimm/2/temperature/00", "Ambiguous" },
        { 12, "Power", "/amdcpu/0/voltage/1", "Mismatched" },
        { 12, "Power", "/amdcpu/-1/power/1", "Bad socket" },
        { 12, "Power", "/amdcpu/0/extra/power/1", "Bad path" },
        { -1, "Fan", "/lpc/ec/fan/1", "Negative" },
        { 61, "Voltage", "/lpc/ec/voltage/1", "High" },
        { 0, "Temperature", "/amdcpu/0/temperature/0", "Invalid die" },
        { 77, "Temperature", "/nvme/0/temperature/0", "Duplicate NVMe" },
        { 101, "Life", "/ata/2/life/0", "High" },
        { 0, "Life", "/ata//life/0", "Missing index" },
        { 0, "SmartRaw", "/ata/1/smart/255", "Reserved" },
        { 1.5f, "SmartRaw", "/ata/2/smart/5", "Fraction" },
        { 16777218, "SmartRaw", "/ata/2/smart/12", "Lossy range" },
        { 0, "SmartRaw", "/ata/2/smart/5/0", "Trailing fields" }
    };
    memcpy(frame.rows, invalid, sizeof(invalid));
    frame.count = ARRAYSIZE(invalid);
    rows = (StrBuf){0};
    first = 1;
    assert(!emit_sensor_frame(&rows, &first, &frame, 11000) && !rows.len && first);
    frame.rows[frame.count++] = (SensorRecord){42, "SmartRaw", "/ata/2/smart/5", "Valid after invalid"};
    assert(emit_sensor_frame(&rows, &first, &frame, 11000));
    assert(strstr(rows.data, "42 raw") && !strstr(rows.data, "},{"));
    free(rows.data);
}

// Exercise the job and shutdown path without UAC, a driver, or any
// connection to a live sensor process. The only child is this test binary.
static void test_provider_lifetime(void) {
    wchar_t app[32768], cmd[32800];
    DWORD n = GetModuleFileNameW(NULL, app, ARRAYSIZE(app));
    assert(n && n < ARRAYSIZE(app));
    assert(provider_owner(GetCurrentProcess()));
    assert(bwinfo_win_provider_host(0) != 0);
    assert(bwinfo_win_provider_host(GetCurrentProcessId()) != 0);
    assert(bwinfo_win_helper(0) == PROVIDER_ABSENT);
    HANDLE stop = CreateEventW(NULL, TRUE, FALSE, NULL);
    HANDLE parent = CreateEventW(NULL, TRUE, FALSE, NULL);
    assert(stop && parent);
    assert(SUCCEEDED(StringCchPrintfW(cmd, ARRAYSIZE(cmd), L"\"%s\" --test-return", app)));
    assert(provider_run(parent, stop, app, cmd, NULL) == 17);
    assert(SetEvent(parent));
    assert(SUCCEEDED(StringCchPrintfW(cmd, ARRAYSIZE(cmd), L"\"%s\" --test-stall", app)));
    ULONGLONG started = GetTickCount64();
    assert(provider_run(parent, stop, app, cmd, NULL) == 1);
    ULONGLONG elapsed = GetTickCount64() - started;
    assert(elapsed >= 7500 && elapsed < 20000);
    CloseHandle(stop);
    CloseHandle(parent);
}

int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "--test-return")) return 17;
    if (argc == 2 && !strcmp(argv[1], "--test-stall")) { Sleep(30000); return 18; }
    test_json_runs();
    test_wall_source();
    test_counter_buffer();
    test_gpu_cache();
    test_provider_lifetime();
    test_provider();
    test_advanced_channels();
    test_core_delta();
    test_core_temp();
    test_monitor();
    puts("Independent Windows sensor tests passed");
    return 0;
}
