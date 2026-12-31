// Read-only System event counts. Included by win_probe.c after emit_sensor_item.
#ifndef BWINFO_WIN_HEALTH_H
#define BWINFO_WIN_HEALTH_H

#include <winevt.h>

enum { HEALTH_UNAVAILABLE, HEALTH_COMPLETE, HEALTH_PARTIAL, HEALTH_LOADING };
enum { HEALTH_WHEA, HEALTH_DISK, HEALTH_DISPLAY, HEALTH_SHUTDOWN, HEALTH_KINDS };
enum { HEALTH_LIMIT = 512, HEALTH_SCAN_MS = 250, HEALTH_REFRESH_MS = 60000, HEALTH_GRACE_MS = 5000 };

typedef struct {
    unsigned state;
    unsigned counts[HEALTH_KINDS];
} HealthSample;

// Event IDs are provider-local. Count records, including corrected WHEA errors
// and disk retries. Kernel-Power 41 and EventLog 6008 can describe the same
// restart, so use only the former.
static void health_record(HealthSample *sample, LPCWSTR provider, unsigned id) {
    if (!_wcsicmp(provider, L"Microsoft-Windows-WHEA-Logger")) {
        if (id == 1 || id == 17 || id == 18 || id == 19 || id == 20 || id == 46 || id == 47)
            sample->counts[HEALTH_WHEA]++;
    } else if (!_wcsicmp(provider, L"disk")) {
        if (id == 7 || id == 11 || id == 51 || id == 153) sample->counts[HEALTH_DISK]++;
    } else if (id == 129) {
        static LPCWSTR const drivers[] = {
            L"storahci", L"stornvme", L"storport", L"Microsoft-Windows-StorPort",
            L"iaStor", L"iaStorA", L"iaStorAC", L"iaStorAVC", L"iaStorVD"
        };
        for (unsigned i = 0; i < ARRAYSIZE(drivers); i++) {
            if (!_wcsicmp(provider, drivers[i])) {
                sample->counts[HEALTH_DISK]++;
                break;
            }
        }
    } else if (id == 4101 && !_wcsicmp(provider, L"Display")) {
        sample->counts[HEALTH_DISPLAY]++;
    } else if (id == 41 && !_wcsicmp(provider, L"Microsoft-Windows-Kernel-Power")) {
        sample->counts[HEALTH_SHUTDOWN]++;
    }
}

typedef EVT_HANDLE (WINAPI *HealthQuery)(EVT_HANDLE, LPCWSTR, LPCWSTR, DWORD);
typedef EVT_HANDLE (WINAPI *HealthContext)(DWORD, LPCWSTR *, DWORD);
typedef BOOL (WINAPI *HealthNext)(EVT_HANDLE, DWORD, PEVT_HANDLE, DWORD, DWORD, PDWORD);
typedef BOOL (WINAPI *HealthRender)(EVT_HANDLE, EVT_HANDLE, DWORD, DWORD, PVOID, PDWORD, PDWORD);
typedef BOOL (WINAPI *HealthClose)(EVT_HANDLE);

typedef struct {
    HealthQuery query;
    HealthContext context;
    HealthNext next;
    HealthRender render;
    HealthClose close;
    ULONGLONG (WINAPI *ticks)(void);
} HealthApi;

static HealthSample health_scan(const HealthApi *api) {
    // Filter at the service. Render only these two fields, never XML, message
    // text, computer/user names or event payloads. No handles leave this thread.
    static const wchar_t filter[] =
        L"*[System[TimeCreated[timediff(@SystemTime) >= 0 and timediff(@SystemTime) <= 86400000]"
        L" and (Provider[@Name='Microsoft-Windows-WHEA-Logger'] or EventID=7 or EventID=11"
        L" or EventID=51 or EventID=129 or EventID=153 or EventID=4101 or EventID=41)]]";
    LPCWSTR paths[] = { L"Event/System/Provider/@Name", L"Event/System/EventID" };
    HealthSample sample = {0};
    ULONGLONG deadline = api->ticks() + HEALTH_SCAN_MS;
    EVT_HANDLE query = api->query(NULL, L"System", filter, EvtQueryChannelPath | EvtQueryReverseDirection);
    if (!query) return sample;
    EVT_HANDLE context = api->context(ARRAYSIZE(paths), paths, EvtRenderContextValues);
    unsigned seen = 0, valid = 0;
    while (context && seen < HEALTH_LIMIT) {
        EVT_HANDLE batch[16];
        DWORD n = 0;
        ULONGLONG now = api->ticks();
        if (now >= deadline) break;
        DWORD room = HEALTH_LIMIT - seen;
        if (!api->next(query, room < ARRAYSIZE(batch) ? room : ARRAYSIZE(batch),
                       batch, (DWORD)(deadline - now), 0, &n)) {
            // A successfully exhausted empty query is a genuine zero.
            if (GetLastError() == ERROR_NO_MORE_ITEMS && seen == valid)
                sample.state = HEALTH_COMPLETE;
            break;
        }
        if (!n) break;
        for (DWORD i = 0; i < n; i++) {
            EVT_VARIANT fields[64];
            DWORD used, count;
            if (api->render(context, batch[i], EvtRenderEventValues, sizeof(fields), fields, &used, &count)
                && count == 2 && fields[0].Type == EvtVarTypeString && fields[0].StringVal
                && fields[0].StringVal[0] && fields[1].Type == EvtVarTypeUInt16) {
                health_record(&sample, fields[0].StringVal, fields[1].UInt16Val);
                valid++;
            }
            api->close(batch[i]);
        }
        seen += n;
    }
    if (context) api->close(context);
    api->close(query);
    // At the cap, on timeout or on a malformed record, report lower bounds
    // only if some records were actually read. Never synthesize a clean log.
    if (sample.state != HEALTH_COMPLETE && valid) sample.state = HEALTH_PARTIAL;
    return sample;
}

static HealthSample read_windows_health(void) {
    HealthSample result = {0};
    HMODULE dll = LoadLibraryExW(L"wevtapi.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (dll) {
        HealthApi api = {
            (HealthQuery)GetProcAddress(dll, "EvtQuery"),
            (HealthContext)GetProcAddress(dll, "EvtCreateRenderContext"),
            (HealthNext)GetProcAddress(dll, "EvtNext"),
            (HealthRender)GetProcAddress(dll, "EvtRender"),
            (HealthClose)GetProcAddress(dll, "EvtClose"),
            GetTickCount64
        };
        if (api.query && api.context && api.next && api.render && api.close) result = health_scan(&api);
        FreeLibrary(dll);
    }
    return result;
}

// One short-lived callback at a time. No scanner holds the lock during I/O.
// Only process-lifetime storage is shared, never an inventory or Blood buffer.
static SRWLOCK health_lock = SRWLOCK_INIT;
static CONDITION_VARIABLE health_ready = CONDITION_VARIABLE_INIT;
static HealthSample health_cache;
static ULONGLONG health_due, health_started;
static int health_busy, health_discard;

static void CALLBACK health_worker(PTP_CALLBACK_INSTANCE instance, void *unused) {
    (void)instance;
    (void)unused;
    HealthSample result = read_windows_health();
    AcquireSRWLockExclusive(&health_lock);
    if (!health_discard) {
        ULONGLONG now = GetTickCount64();
        if (now - health_started >= HEALTH_GRACE_MS) result.state = HEALTH_UNAVAILABLE;
        health_cache = result;
        health_due = now + HEALTH_REFRESH_MS;
    }
    health_busy = 0;
    WakeAllConditionVariable(&health_ready);
    ReleaseSRWLockExclusive(&health_lock);
}

static void start_windows_health(void) {
    AcquireSRWLockExclusive(&health_lock);
    ULONGLONG now = GetTickCount64();
    if (!health_busy && now >= health_due) {
        health_discard = 0;
        health_busy = TrySubmitThreadpoolCallback(health_worker, NULL, NULL);
        health_started = now;
        if (!health_busy) {
            health_cache.state = HEALTH_UNAVAILABLE;
            health_due = now + HEALTH_REFRESH_MS;
        }
    }
    ReleaseSRWLockExclusive(&health_lock);
}

static void stop_windows_health(void) {
    // No join on an unresponsive event service. Drop late results and don't
    // queue a second scan while the previous one is still finishing.
    AcquireSRWLockExclusive(&health_lock);
    health_discard = 1;
    health_due = 0;
    memset(&health_cache, 0, sizeof(health_cache));
    ReleaseSRWLockExclusive(&health_lock);
}

static void health_emit(StrBuf *sb, int *first, const HealthSample *sample) {
    static const char *states[] = { "0 unavailable", "1 complete", "2 partial", "3 loading" };
    static const struct { const char *kind, *label; } rows[] = {
        { "whea-errors", "WHEA hardware errors (24 h)" },
        { "disk-errors", "Disk I/O errors, retries and resets (24 h)" },
        { "display-resets", "Display driver resets (24 h)" },
        { "unexpected-shutdowns", "Unexpected shutdowns (24 h)" }
    };
    emit_sensor_item(sb, first, "events/event-log-status", "event-log-status",
                     "System event log (24 h)", states[sample->state]);
    if (sample->state != HEALTH_COMPLETE && sample->state != HEALTH_PARTIAL) return;
    for (unsigned i = 0; i < ARRAYSIZE(rows); i++) {
        char name[48], value[16];
        snprintf(name, sizeof(name), "events/%s", rows[i].kind);
        // A lower bound must not feed exact counters, means or --below rules.
        if (sample->state == HEALTH_PARTIAL && !sample->counts[i]) continue;
        snprintf(value, sizeof(value), sample->state == HEALTH_PARTIAL ? ">=%u" : "%u", sample->counts[i]);
        emit_sensor_item(sb, first, name, rows[i].kind, rows[i].label, value);
    }
}

// Retain the previous sample during a normal refresh for at most five
// seconds. After sleep or a long polling gap never reuse expired readings.
static HealthSample health_snapshot(ULONGLONG now) {
    HealthSample sample = health_cache;
    if (health_busy) {
        if (health_discard || now - health_started >= HEALTH_GRACE_MS)
            sample.state = HEALTH_UNAVAILABLE;
        else if (sample.state == HEALTH_UNAVAILABLE || now >= health_due + HEALTH_GRACE_MS)
            sample.state = HEALTH_LOADING;
    } else if (now >= health_due) {
        sample.state = HEALTH_UNAVAILABLE;
    }
    return sample;
}

static void emit_windows_health(StrBuf *sb, int *first, int live) {
    AcquireSRWLockExclusive(&health_lock);
    if (!live && health_busy && !health_discard)
        SleepConditionVariableSRW(&health_ready, &health_lock, 25, 0);
    HealthSample sample = health_snapshot(GetTickCount64());
    ReleaseSRWLockExclusive(&health_lock);
    health_emit(sb, first, &sample);
}

#endif
