// cl /nologo /W4 /std:c11 tools\test-win-health.c /Fe:test-win-health.exe
// No live log access by default. Pass --live for an optional read-only smoke
// test that prints only the same event counters and status as the app.
#define WIN32_LEAN_AND_MEAN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0a00
#endif
#include <windows.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

typedef struct {
    int print;
    unsigned emitted;
    char values[5][24];
} StrBuf;

static void emit_sensor_item(StrBuf *out, int *first, const char *name, const char *kind,
                             const char *label, const char *value) {
    static const char *kinds[] = {
        "event-log-status", "whea-errors", "disk-errors", "display-resets", "unexpected-shutdowns"
    };
    assert(out->emitted < ARRAYSIZE(kinds) && !strcmp(kind, kinds[out->emitted]));
    assert(!strncmp(name, "events/", 7) && !strcmp(name + 7, kind));
    assert(strstr(label, "24 h") && *first == !out->emitted);
    *first = 0;
    assert(strlen(value) < sizeof(out->values[0]));
    snprintf(out->values[out->emitted++], sizeof(out->values[0]), "%s", value);
    if (out->print) printf("%s %s\n", kind, value);
}

#include "../win_health.h"

static struct {
    DWORD available, returned, closed, error, malformed, delay;
    int no_query, no_context;
    ULONGLONG now;
} fixture;
static char query_tag, context_tag, record_tag;

static EVT_HANDLE WINAPI fake_query(EVT_HANDLE session, LPCWSTR channel, LPCWSTR filter, DWORD flags) {
    assert(!session && !wcscmp(channel, L"System"));
    assert(flags == (EvtQueryChannelPath | EvtQueryReverseDirection));
    assert(wcsstr(filter, L"timediff(@SystemTime) <= 86400000"));
    assert(wcsstr(filter, L"timediff(@SystemTime) >= 0"));
    return fixture.no_query ? NULL : &query_tag;
}

static EVT_HANDLE WINAPI fake_context(DWORD count, LPCWSTR *paths, DWORD flags) {
    assert(count == 2 && flags == EvtRenderContextValues);
    assert(!wcscmp(paths[0], L"Event/System/Provider/@Name"));
    assert(!wcscmp(paths[1], L"Event/System/EventID"));
    return fixture.no_context ? NULL : &context_tag;
}

static BOOL WINAPI fake_next(EVT_HANDLE query, DWORD size, PEVT_HANDLE rows, DWORD wait,
                             DWORD flags, PDWORD n) {
    assert(query == &query_tag && !flags && wait && wait <= HEALTH_SCAN_MS);
    assert(size > 0 && size <= 16);
    if (fixture.returned == fixture.available) {
        SetLastError(fixture.error);
        return FALSE;
    }
    *n = fixture.available - fixture.returned;
    if (*n > size) *n = size;
    for (DWORD i = 0; i < *n; i++) rows[i] = &record_tag;
    fixture.returned += *n;
    fixture.now += fixture.delay;
    return TRUE;
}

static BOOL WINAPI fake_render(EVT_HANDLE context, EVT_HANDLE event, DWORD flags, DWORD size,
                               PVOID buffer, PDWORD used, PDWORD count) {
    assert(context == &context_tag && event == &record_tag && flags == EvtRenderEventValues);
    EVT_VARIANT *fields = buffer;
    *used = 2 * sizeof(*fields);
    assert(size >= *used);
    *count = 2;
    fields[0].StringVal = L"Display";
    fields[0].Type = EvtVarTypeString;
    fields[1].UInt16Val = 4101;
    fields[1].Type = fixture.closed < fixture.malformed ? EvtVarTypeNull : EvtVarTypeUInt16;
    return TRUE;
}

static BOOL WINAPI fake_close(EVT_HANDLE handle) {
    assert(handle == &query_tag || handle == &context_tag || handle == &record_tag);
    fixture.closed++;
    return TRUE;
}

static ULONGLONG WINAPI fake_ticks(void) { return fixture.now; }

static void check_scan(unsigned state, unsigned resets) {
    const HealthApi api = { fake_query, fake_context, fake_next, fake_render, fake_close, fake_ticks };
    HealthSample sample = health_scan(&api);
    assert(sample.state == state && sample.counts[HEALTH_DISPLAY] == resets);
    assert(fixture.closed == fixture.returned + (fixture.no_query ? 0u : fixture.no_context ? 1u : 2u));
    memset(&fixture, 0, sizeof(fixture));
    fixture.error = ERROR_NO_MORE_ITEMS;
}

static void test_scan(void) {
    fixture.no_query = 1;
    check_scan(HEALTH_UNAVAILABLE, 0);
    fixture.no_context = 1;
    check_scan(HEALTH_UNAVAILABLE, 0);
    fixture.error = ERROR_ACCESS_DENIED;
    check_scan(HEALTH_UNAVAILABLE, 0);
    check_scan(HEALTH_COMPLETE, 0);
    fixture.available = 17;
    check_scan(HEALTH_COMPLETE, 17);
    fixture.available = 3;
    fixture.error = ERROR_TIMEOUT;
    check_scan(HEALTH_PARTIAL, 3);
    fixture.available = 2;
    fixture.malformed = 1;
    check_scan(HEALTH_PARTIAL, 1);
    fixture.available = fixture.malformed = 1;
    check_scan(HEALTH_UNAVAILABLE, 0);
    fixture.available = HEALTH_LIMIT + 10;
    check_scan(HEALTH_PARTIAL, HEALTH_LIMIT);
    fixture.available = 40;
    fixture.delay = HEALTH_SCAN_MS;
    check_scan(HEALTH_PARTIAL, 16);
}

static void test_records(void) {
    HealthSample s = {0};
    health_record(&s, L"Other", 17);
    health_record(&s, L"Microsoft-Windows-WHEA-Logger", 4101);
    health_record(&s, L"disk", 41);
    health_record(&s, L"Display", 129);
    health_record(&s, L"storahci-other", 129);
    health_record(&s, L"EventLog", 6008);
    health_record(&s, L"Microsoft-Windows-Kernel-Power", 42);
    for (unsigned i = 0; i < HEALTH_KINDS; i++) assert(!s.counts[i]);
    health_record(&s, L"Microsoft-Windows-WHEA-Logger", 17);
    health_record(&s, L"Microsoft-Windows-WHEA-Logger", 18);
    health_record(&s, L"disk", 7);
    health_record(&s, L"Disk", 153);
    health_record(&s, L"stornvme", 129);
    health_record(&s, L"iaStorAC", 129);
    health_record(&s, L"Display", 4101);
    health_record(&s, L"Microsoft-Windows-Kernel-Power", 41);
    assert(s.counts[HEALTH_WHEA] == 2 && s.counts[HEALTH_DISK] == 4);
    assert(s.counts[HEALTH_DISPLAY] == 1 && s.counts[HEALTH_SHUTDOWN] == 1);
}

static void test_cache(void) {
    static const char *states[] = { "0 unavailable", "1 complete", "2 partial", "3 loading" };
    for (unsigned state = 0; state < ARRAYSIZE(states); state++) {
        // A populated cache must never requery or expose old counts during a
        // failed or in-progress sample, even on repeated inventory calls.
        health_due = ~(ULONGLONG)0;
        health_cache.state = state;
        health_cache.counts[HEALTH_WHEA] = 12;
        for (int live = 0; live <= 1; live++) {
            StrBuf out = {0};
            int first = 1;
            start_windows_health();
            assert(!health_busy);
            emit_windows_health(&out, &first, live);
            assert(!strcmp(out.values[0], states[state]));
            if (state == HEALTH_PARTIAL) {
                assert(out.emitted == 2 && !strcmp(out.values[1], ">=12"));
            } else if (state == HEALTH_COMPLETE) {
                assert(out.emitted == 5 && !strcmp(out.values[1], "12"));
                for (int i = 2; i <= 4; i++) assert(!strcmp(out.values[i], "0"));
            } else assert(out.emitted == 1);
        }
    }
    health_cache.state = HEALTH_COMPLETE;
    health_due = 70000;
    assert(health_snapshot(69999).state == HEALTH_COMPLETE);
    assert(health_snapshot(70000).state == HEALTH_UNAVAILABLE);
    health_busy = 1;
    health_started = health_due = 60000;
    health_cache.state = HEALTH_COMPLETE;
    assert(health_snapshot(60001).state == HEALTH_COMPLETE);
    assert(health_snapshot(65000).state == HEALTH_UNAVAILABLE);
    health_started = 81000;
    assert(health_snapshot(81001).state == HEALTH_LOADING);
    health_cache.state = HEALTH_UNAVAILABLE;
    health_due = 81000;
    assert(health_snapshot(81001).state == HEALTH_LOADING);
    stop_windows_health();
    assert(!health_due && !health_cache.counts[HEALTH_WHEA] && health_discard);
    assert(health_snapshot(81001).state == HEALTH_UNAVAILABLE);
    health_busy = 0;
}

int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "--live")) {
        HealthSample sample = read_windows_health();
        StrBuf out = {0};
        out.print = 1;
        int first = 1;
        health_emit(&out, &first, &sample);
        return sample.state == HEALTH_COMPLETE ? 0 : 1;
    }
    test_records();
    test_scan();
    test_cache();
    puts("Windows health tests passed");
    return 0;
}
