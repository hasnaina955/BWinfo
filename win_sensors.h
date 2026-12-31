// Included once by win_probe.c, after the JSON sensor writer.
#include <tlhelp32.h>
#include <wbemidl.h>

// Common prefix of CoreTempMappingObject and CoreTempMappingObjectEx.
// https://www.alcpu.com/CoreTemp/developers.html
typedef struct {
    uint32_t load[256], tj_max[128], cores, sockets;
    float temperature[256], vid, speed, bus, multiplier;
    char cpu_name[100];
    uint8_t fahrenheit, delta, reserved[2];
} CoreTempPrefix;
_Static_assert(sizeof(CoreTempPrefix) == 2688, "Core Temp ABI");

static void emit_core_temp_data(StrBuf *sb, int *first, const CoreTempPrefix *data) {
    // A distance from TjMax is not an absolute temperature.
    if (data->delta || data->fahrenheit > 1 || !data->sockets || !data->cores ||
        data->sockets > ARRAYSIZE(data->tj_max) ||
        data->cores > ARRAYSIZE(data->temperature) / data->sockets) return;
    for (uint32_t i = 0; i < data->sockets * data->cores; i++) {
        double c = data->temperature[i];
        if (data->fahrenheit) c = (c - 32.0) * (5.0 / 9.0);
        if (!(c > 0 && c <= 200)) continue;
        char name[64], label[80], value[32];
        unsigned socket = i / data->cores, core = i % data->cores;
        snprintf(name, sizeof(name), "coretemp/cpu/%u/core/%u", socket, core);
        snprintf(label, sizeof(label), "Core Temp CPU %u Core %u", socket, core);
        snprintf(value, sizeof(value), "%.1f °C", c);
        emit_sensor_item(sb, first, name, "cpu-temp", label, value);
    }
}

static void emit_core_temp_mapping(StrBuf *sb, int *first, HANDLE h) {
    // Request only the fixed prefix. Do not pin a mapping after the producer exits.
    const void *view = MapViewOfFile(h, FILE_MAP_READ, 0, 0, sizeof(CoreTempPrefix));
    if (view) {
        CoreTempPrefix data;
        memcpy(&data, view, sizeof(data));
        UnmapViewOfFile(view);
        emit_core_temp_data(sb, first, &data);
    }
}

typedef struct {
    const wchar_t *exe, *path;
    const char *prefix, *label;
} MonitorSource;
static const MonitorSource monitor_sources[] = {
    {L"LibreHardwareMonitor.exe", L"ROOT\\LibreHardwareMonitor", "lhm", "LHM"},
    {L"OpenHardwareMonitor.exe", L"ROOT\\OpenHardwareMonitor", "ohm", "OHM"}
};

// Require a canonical decimal slot and channel index from the local publisher.
static const char *monitor_index(const char *p, unsigned *index) {
    if (*p < '0' || *p > '9' || (*p == '0' && p[1] >= '0' && p[1] <= '9')) return NULL;
    unsigned value = 0;
    do {
        value = 10 * value + (unsigned)(*p++ - '0');
        if (value > 65535) return NULL;
    } while (*p >= '0' && *p <= '9');
    *index = value;
    return p;
}

static int monitor_path(const char *id, const char *segment, unsigned *index) {
    const char *path = strstr(id, segment);
    if (!path) return 0;
    const char *end = monitor_index(path + strlen(segment), index);
    return end && !*end;
}

// LibreHardwareMonitor SuperIOHardware uses /lpc/<chip>/<instance>/control/<channel>.
static int monitor_fan_control(const char *id) {
    if (strncmp(id, "/lpc/", 5)) return 0;
    const char *chip = id + 5;
    const char *end = chip + strspn(chip, "abcdefghijklmnopqrstuvwxyz0123456789_");
    if (end == chip || *end != '/') return 0;
    unsigned index;
    const char *path = monitor_index(end + 1, &index);
    return path && !strncmp(path, "/control/", 9) && monitor_path(path, "/control/", &index);
}

// Only nullable helper readings can distinguish a real zero from missing WMI data.
static void emit_monitor_sample(StrBuf *sb, int *first, const MonitorSource *source,
                                const char *id, const char *type, const char *channel, double reading,
                                int local) {
    int cpu = !strncmp(id, "/amdcpu/", 8) || !strncmp(id, "/intelcpu/", 10) ||
              !strncmp(id, "/genericcpu/", 12);
    int board = !strncmp(id, "/lpc/", 5) || !strncmp(id, "/motherboard/", 13) ||
                !strncmp(id, "/mainboard/", 11);
    int dimm = local && !strncmp(id, "/memory/dimm/", 13);
    int ata = local && !strncmp(id, "/ata/", 5);
    if (!(reading >= 0 && reading <= 16777216) || (!local && !reading) || !*channel) return;
    const char *kind, *format, *device = cpu ? "CPU" : "Board";
    unsigned index = 0;
    if (local && cpu) {
        const char *slot = strchr(id + 1, '/') + 1;
        const char *path = monitor_index(slot, &index);
        if (!path || *path != '/' || !path[1] || strchr(path + 1, '/') != strrchr(path, '/')) return;
    }
    if (ata || dimm) {
        const char *path = monitor_index(id + (ata ? 5 : 13), &index);
        if (!path) return;
        device = ata ? "ATA" : "Memory";
        if (!strcmp(path, "/temperature/0") && !strcmp(type, "Temperature") &&
            reading <= 125 && (ata || reading > 0)) {
            kind = ata ? "disk-temp" : "memory-temp";
            format = "%.1f °C";
        } else if (dimm && !strcmp(type, "Timing") && !strncmp(path, "/timing/", 8) &&
                   monitor_path(path, "/timing/", &index) && (index == 20 || (index >= 22 && index <= 26)) &&
                   reading > 0 && reading <= 100) {
            kind = "memory-spd-timing";
            format = "%.3f ns";
        } else if (ata && !strcmp(path, "/hours/0") && !strcmp(type, "PowerOnHours") &&
                   reading > 0 && reading == (unsigned)reading) {
            kind = "disk-power-hours";
            format = "%.0f h";
        } else if (ata && !strcmp(path, "/life/0") && !strcmp(type, "Life") &&
                   reading <= 100 && reading == (unsigned)reading) {
            kind = "disk-life";
            format = "%.0f %%";
        } else if (ata && !strncmp(path, "/smart/", 7) && monitor_path(path, "/smart/", &index) &&
                   index > 0 && index < 255 && !strcmp(type, "SmartRaw") && reading == (unsigned)reading) {
            kind = "disk-smart";
            format = "%.0f raw";
        } else return;
    } else if (!cpu && !board) {
        return;
    } else if (!strcmp(type, "Temperature") && reading > 0 && reading <= 200 &&
             (!local || monitor_path(id, "/temperature/", &index))) {
        kind = cpu ? "cpu-temp" : "board-temp";
        format = "%.1f °C";
    } else if (board && !strcmp(type, "Fan") && reading <= 100000 &&
               (!local || monitor_path(id, "/fan/", &index))) {
        kind = "board-fan";
        format = "%.0f RPM";
    } else if (local && board && !strcmp(type, "Control") && reading <= 100 && monitor_fan_control(id)) {
        kind = "board-fan-control";
        format = "%.1f %%";
    } else if (local && cpu && !strcmp(type, "Load") && reading <= 100 &&
               monitor_path(id, "/load/", &index) && index == 1) {
        kind = "cpu-max-load";
        format = "%.1f %%";
    } else if (!strcmp(type, "Voltage") && reading > 0 && reading <= 60 &&
               (!local || monitor_path(id, "/voltage/", &index))) {
        kind = cpu ? "cpu-volt" : "board-volt";
        format = "%.3f V";
    } else if (!strcmp(type, "Current") && reading <= 2000 &&
               (!local || monitor_path(id, "/current/", &index))) {
        kind = cpu ? "cpu-current" : "board-current";
        format = "%.3f A";
    } else if (!strcmp(type, "Power") && reading <= 5000 &&
               (!local || monitor_path(id, "/power/", &index))) {
        kind = cpu ? "cpu-power" : "board-power";
        format = "%.1f W";
    } else if (local && !strcmp(type, "Clock") && reading <= 20000 && monitor_path(id, "/clock/", &index)) {
        kind = cpu ? "cpu-clock" : "board-clock";
        format = "%.1f MHz";
    } else if (local && !strncmp(id, "/amdcpu/", 8) && !strcmp(type, "Factor") &&
               reading > 0 && reading <= 256 && monitor_path(id, "/factor/", &index)) {
        kind = "cpu-multiplier";
        format = "%.2f x";
    } else if (local && board && !strcmp(type, "Flow") && reading <= 10000 && monitor_path(id, "/flow/", &index)) {
        kind = "board-flow";
        format = "%.1f L/h";
    } else return;
    char name[200], label[288], value[32];
    snprintf(name, sizeof(name), "%s%s", source->prefix, id);
    snprintf(label, sizeof(label), "%s %s %s", source->label, device, channel);
    snprintf(value, sizeof(value), format, reading);
    emit_sensor_item(sb, first, name, kind, label, value);
}

static void emit_monitor_data(StrBuf *sb, int *first, const MonitorSource *source,
                              const char *id, const char *type, const char *channel, double reading) {
    emit_monitor_sample(sb, first, source, id, type, channel, reading, 0);
}

// Fixed-width, read-only local protocol shared with tools/BWinfoSensors.cs.
// A publisher is untrusted input. Bound every field and never execute commands.
typedef struct {
    float reading;
    char type[20], id[104], channel[96];
} SensorRecord;
typedef struct {
    uint32_t seq, magic;
    uint64_t tick;
    uint32_t count, reserved;
    SensorRecord rows[256];
} SensorFrame;
_Static_assert(sizeof(SensorRecord) == 224 && sizeof(SensorFrame) == 57368, "BWinfo sensor ABI");

static int sensor_field(const char *s, size_t size) {
    const char *end = memchr(s, 0, size);
    if (!end || end == s) return 0;
    for (const char *p = s; p < end; p++)
        if ((unsigned char)*p < 32 || *p == 127) return 0;
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, (int)(end - s), NULL, 0) > 0;
}

static int emit_sensor_frame(StrBuf *sb, int *first, const SensorFrame *view, ULONGLONG now) {
    SensorFrame frame;
    const volatile uint32_t *sequence = &view->seq;
    for (int attempt = 0; attempt < 3; attempt++) {
        uint32_t seq = *sequence;
        if (!seq || (seq & 1)) continue;
        MemoryBarrier();
        memcpy(&frame, view, offsetof(SensorFrame, rows));
        if (frame.count > ARRAYSIZE(frame.rows)) return 0;
        memcpy(frame.rows, view->rows, frame.count * sizeof(SensorRecord));
        MemoryBarrier();
        if (*sequence != seq || frame.seq != seq) continue;
        if (frame.magic != 0x31535742 || !frame.tick || now - frame.tick > 3000) return 0;
        size_t before = sb->len;
        const char *accepted[ARRAYSIZE(frame.rows)];
        size_t used = 0;
        for (uint32_t i = 0; i < frame.count; i++) {
            const SensorRecord *r = &frame.rows[i];
            if (!sensor_field(r->id, sizeof(r->id)) || !sensor_field(r->type, sizeof(r->type)) ||
                !sensor_field(r->channel, sizeof(r->channel))) continue;
            size_t j = 0;
            while (j < used && strcmp(accepted[j], r->id)) j++;
            if (j < used) continue;
            size_t len = sb->len;
            emit_monitor_sample(sb, first, &monitor_sources[0], r->id, r->type, r->channel, r->reading, 1);
            if (sb->len > len) accepted[used++] = r->id;
        }
        return sb->len > before;
    }
    return 0;
}

static int emit_local_provider(StrBuf *sb, int *first) {
    HANDLE h = OpenFileMappingW(FILE_MAP_READ, FALSE, L"Local\\BWinfoSensors-v1");
    if (!h) return 0;
    const SensorFrame *view = MapViewOfFile(h, FILE_MAP_READ, 0, 0, sizeof(SensorFrame));
    int ok = view && emit_sensor_frame(sb, first, view, GetTickCount64());
    if (view) UnmapViewOfFile(view);
    CloseHandle(h);
    return ok;
}

static int monitor_text(IWbemClassObject *row, const wchar_t *key, char *out, size_t cap) {
    VARIANT v;
    VariantInit(&v);
    out[0] = 0;
    if (SUCCEEDED(row->lpVtbl->Get(row, key, 0, &v, NULL, NULL)) &&
        V_VT(&v) == VT_BSTR && V_BSTR(&v) && SysStringLen(V_BSTR(&v)) < cap &&
        SysStringLen(V_BSTR(&v)) == wcslen(V_BSTR(&v))) {
        wide_to_utf8(V_BSTR(&v), out, cap);
    }
    VariantClear(&v);
    for (const unsigned char *s = (const unsigned char *)out; *s; s++) {
        if (*s < 32 || *s == 127) return 0;
    }
    return out[0] != 0;
}

static void monitor_row(StrBuf *sb, int *first, const MonitorSource *source, IWbemClassObject *row) {
    char id[192], type[32], name[256];
    if (!monitor_text(row, L"Identifier", id, sizeof(id)) ||
        !monitor_text(row, L"SensorType", type, sizeof(type)) ||
        !monitor_text(row, L"Name", name, sizeof(name))) return;
    VARIANT v;
    VariantInit(&v);
    if (SUCCEEDED(row->lpVtbl->Get(row, L"Value", 0, &v, NULL, NULL))) {
        if (V_VT(&v) == VT_R4) emit_monitor_data(sb, first, source, id, type, name, V_R4(&v));
        if (V_VT(&v) == VT_R8) emit_monitor_data(sb, first, source, id, type, name, V_R8(&v));
    }
    VariantClear(&v);
}

// Only attempt local WMI when a compatible publisher is running.
static unsigned monitor_processes(void) {
    HANDLE h = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (h == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W p = {0};
    p.dwSize = sizeof(p);
    unsigned mask = 0;
    if (Process32FirstW(h, &p)) {
        do {
            for (unsigned i = 0; i < ARRAYSIZE(monitor_sources); i++) {
                if (!_wcsicmp(p.szExeFile, monitor_sources[i].exe)) mask |= 1u << i;
            }
        } while (Process32NextW(h, &p));
    }
    CloseHandle(h);
    return mask;
}

static IWbemServices *monitor_connect(IWbemLocator *locator, const MonitorSource *source) {
    IWbemServices *service = NULL;
    BSTR path = SysAllocString(source->path);
    if (!path) return NULL;
    HRESULT hr = locator->lpVtbl->ConnectServer(locator, path, NULL, NULL, NULL,
                                               WBEM_FLAG_CONNECT_USE_MAX_WAIT, NULL, NULL, &service);
    SysFreeString(path);
    if (FAILED(hr) || !service) return NULL;
    hr = CoSetProxyBlanket((IUnknown *)service, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, NULL,
                           RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE);
    if (FAILED(hr)) {
        service->lpVtbl->Release(service);
        return NULL;
    }
    return service;
}

// Publish a complete, bounded query or nothing. Never hold the cache lock during COM.
static int monitor_query(IWbemServices *service, const MonitorSource *source, StrBuf *sb) {
    BSTR lang = SysAllocString(L"WQL");
    BSTR query = SysAllocString(L"SELECT Identifier, SensorType, Name, Value FROM Sensor "
                                L"WHERE SensorType='Temperature' OR SensorType='Fan' OR "
                                L"SensorType='Voltage' OR SensorType='Current' OR SensorType='Power'");
    IEnumWbemClassObject *items = NULL;
    HRESULT hr = E_OUTOFMEMORY;
    ULONGLONG started = GetTickCount64();
    if (lang && query) hr = service->lpVtbl->ExecQuery(service, lang, query,
        WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, NULL, &items);
    SysFreeString(lang);
    SysFreeString(query);
    if (FAILED(hr) || !items) return 0;
    int first = 1, complete = 0;
    for (unsigned i = 0; i <= 1024 && GetTickCount64() - started < 1000; i++) {
        IWbemClassObject *row = NULL;
        ULONG count = 0;
        hr = items->lpVtbl->Next(items, 400, 1, &row, &count);
        if (hr != S_OK || !count || !row) {
            if (row) row->lpVtbl->Release(row);
            complete = (hr == S_FALSE && count == 0);
            break;
        }
        monitor_row(sb, &first, source, row);
        row->lpVtbl->Release(row);
        if (sb->oom) break;
    }
    items->lpVtbl->Release(items);
    return complete;
}

enum MonitorState { MONITOR_IDLE, MONITOR_STARTING, MONITOR_EMPTY, MONITOR_FAILED, MONITOR_READY };
static SRWLOCK monitor_lock = SRWLOCK_INIT;
static CONDITION_VARIABLE monitor_change = CONDITION_VARIABLE_INIT;
static struct {
    enum MonitorState state;
    int running, stopping;
    ULONGLONG sampled, retry;
    StrBuf rows;
} monitor_cache;

static int monitor_stopping(void) {
    AcquireSRWLockShared(&monitor_lock);
    int stop = monitor_cache.stopping;
    ReleaseSRWLockShared(&monitor_lock);
    return stop;
}

// A successful result is a JSON fragment with no surrounding brackets.
// The worker owns every COM interface. The cache owns only the latest bytes.
static enum MonitorState monitor_poll(IWbemServices *service, const MonitorSource *source) {
    for (;;) {
        ULONGLONG sampled = GetTickCount64();
        StrBuf rows = {0};
        int ok = monitor_query(service, source, &rows);
        enum MonitorState state = MONITOR_READY;
        if (!ok || GetTickCount64() - sampled > 3000) state = MONITOR_FAILED;
        else if (!rows.len) state = MONITOR_EMPTY;

        AcquireSRWLockExclusive(&monitor_lock);
        if (monitor_cache.stopping) state = MONITOR_IDLE;
        free(monitor_cache.rows.data);
        monitor_cache.rows = (StrBuf){0};
        if (state != MONITOR_READY) {
            monitor_cache.state = MONITOR_STARTING; // Another provider may be available.
            ReleaseSRWLockExclusive(&monitor_lock);
            free(rows.data);
            return state;
        }
        monitor_cache.rows = rows;
        monitor_cache.sampled = sampled;
        monitor_cache.state = MONITOR_READY;
        WakeAllConditionVariable(&monitor_change);
        SleepConditionVariableSRW(&monitor_change, &monitor_lock, 1000, 0);
        int stop = monitor_cache.stopping;
        ReleaseSRWLockExclusive(&monitor_lock);
        if (stop) return MONITOR_IDLE;
    }
}

static enum MonitorState monitor_run(unsigned mask) {
    if (!mask) return MONITOR_EMPTY;
    if (FAILED(CoInitializeEx(NULL, COINIT_MULTITHREADED))) return MONITOR_FAILED;
    IWbemLocator *locator = NULL;
    enum MonitorState result = MONITOR_FAILED;
    HRESULT hr = CoCreateInstance(&CLSID_WbemLocator, NULL, CLSCTX_INPROC_SERVER,
                                  &IID_IWbemLocator, (void **)&locator);
    if (SUCCEEDED(hr) && locator) {
        // Prefer a single working publisher to avoid counting the same chip twice.
        for (unsigned i = 0; i < ARRAYSIZE(monitor_sources) && !monitor_stopping(); i++) {
            if (!(mask & (1u << i))) continue;
            const MonitorSource *source = &monitor_sources[i];
            IWbemServices *service = monitor_connect(locator, source);
            if (!service) continue;
            if (!monitor_stopping()) result = monitor_poll(service, source);
            service->lpVtbl->Release(service);
        }
        locator->lpVtbl->Release(locator);
    }
    CoUninitialize();
    return result;
}

static unsigned __stdcall monitor_worker(void *arg) {
    unsigned mask = (unsigned)(uintptr_t)arg;
    enum MonitorState result = monitor_run(mask ? mask : monitor_processes());
    AcquireSRWLockExclusive(&monitor_lock);
    free(monitor_cache.rows.data);
    monitor_cache.rows = (StrBuf){0};
    monitor_cache.running = 0;
    monitor_cache.state = monitor_cache.stopping ? MONITOR_IDLE : result;
    monitor_cache.retry = monitor_cache.stopping ? 0 : GetTickCount64() + 30000;
    WakeAllConditionVariable(&monitor_change);
    ReleaseSRWLockExclusive(&monitor_lock);
    return 0;
}

static void launch_monitor_worker(unsigned mask) {
    AcquireSRWLockExclusive(&monitor_lock);
    if (!monitor_cache.running && GetTickCount64() >= monitor_cache.retry) {
        monitor_cache.running = 1;
        monitor_cache.stopping = 0;
        monitor_cache.state = MONITOR_STARTING;
        HANDLE h = (HANDLE)_beginthreadex(NULL, 0, monitor_worker, (void *)(uintptr_t)mask, 0, NULL);
        if (h) CloseHandle(h);
        else {
            monitor_cache.running = 0;
            monitor_cache.state = MONITOR_FAILED;
            monitor_cache.retry = GetTickCount64() + 30000;
        }
    }
    ReleaseSRWLockExclusive(&monitor_lock);
}

static void start_independent_sensors(void) {
    launch_monitor_worker(0);
}

// Explicit one-shot --sensors only. Ordinary CLI inventory never waits for WMI.
static void prime_independent_sensor_snapshot(void) {
    unsigned mask = monitor_processes();
    if (!mask) return;
    launch_monitor_worker(mask);
    AcquireSRWLockExclusive(&monitor_lock);
    if (monitor_cache.state == MONITOR_STARTING)
        SleepConditionVariableSRW(&monitor_change, &monitor_lock, 1200, 0);
    ReleaseSRWLockExclusive(&monitor_lock);
}

static void stop_independent_sensors(void) {
    AcquireSRWLockExclusive(&monitor_lock);
    monitor_cache.stopping = 1;
    monitor_cache.retry = 0;
    WakeAllConditionVariable(&monitor_change);
    // A provider can stall in ConnectServer. The worker owns its COM objects
    // and touches only process-lifetime state, even after this bounded wait.
    if (monitor_cache.running)
        SleepConditionVariableSRW(&monitor_change, &monitor_lock, 100, 0);
    ReleaseSRWLockExclusive(&monitor_lock);
}

static void emit_monitor_snapshot(StrBuf *sb, int *first) {
    AcquireSRWLockShared(&monitor_lock);
    if (!monitor_cache.stopping && monitor_cache.state == MONITOR_READY &&
        GetTickCount64() - monitor_cache.sampled <= 3000) {
        if (!*first) sb_raw(sb, ",", 1);
        *first = 0;
        sb_raw(sb, monitor_cache.rows.data, monitor_cache.rows.len);
    }
    ReleaseSRWLockShared(&monitor_lock);
}

static void emit_independent_sensors(StrBuf *sb, int *first) {
    HANDLE h = OpenFileMappingW(FILE_MAP_READ, FALSE, L"CoreTempMappingObjectEx");
    if (!h) h = OpenFileMappingW(FILE_MAP_READ, FALSE, L"CoreTempMappingObject");
    if (h) {
        emit_core_temp_mapping(sb, first, h);
        CloseHandle(h);
    }
    if (!emit_local_provider(sb, first)) emit_monitor_snapshot(sb, first);
}
