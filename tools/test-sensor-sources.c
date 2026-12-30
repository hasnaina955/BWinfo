// Native Windows tests. All data is synthetic, with no public mapping or WMI writes.
#include "../win_probe.c"
#include <assert.h>
#include <math.h>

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
    free(rows.data);
}

int main(void) {
    test_provider();
    test_core_delta();
    test_core_temp();
    test_monitor();
    puts("Independent Windows sensor tests passed");
    return 0;
}
