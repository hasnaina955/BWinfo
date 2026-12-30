// Only an explicit UI action requests elevation. The child accepts a PID,
// never a command, file, library search path or download URL.
#include <shellapi.h>
#include <sddl.h>
#include <winsvc.h>
#include <strsafe.h>

static const struct { WORD id; const wchar_t *name; } provider_files[] = {
#define SENSOR_FILE(id, name) {id, L##name},
#include "tools/sensor-files.inc"
#undef SENSOR_FILE
};

static const BYTE *provider_resource(WORD id, DWORD *size) {
    HRSRC r = FindResourceW(NULL, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
    if (!r || !(*size = SizeofResource(NULL, r))) return NULL;
    return (const BYTE *)LockResource(LoadResource(NULL, r));
}

uint64_t bwinfo_win_sensor_notices(void) {
    DWORD size, written;
    const BYTE *p = provider_resource(420, &size);
    return p && WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), p, size, &written, NULL) && written == size;
}

static BOOL provider_admin(void) {
    BYTE sid[SECURITY_MAX_SID_SIZE];
    DWORD size = sizeof(sid);
    BOOL admin = FALSE;
    return CreateWellKnownSid(WinBuiltinAdministratorsSid, NULL, sid, &size) &&
        CheckTokenMembership(NULL, sid, &admin) && admin;
}

static BOOL provider_owner(HANDLE parent) {
    wchar_t self[32768], other[32768];
    DWORD length = ARRAYSIZE(other), n = GetModuleFileNameW(NULL, self, ARRAYSIZE(self));
    if (!n || n >= ARRAYSIZE(self) || !QueryFullProcessImageNameW(parent, 0, other, &length) ||
        _wcsicmp(self, other)) return FALSE;
    HANDLE mine = NULL, theirs = NULL;
    BYTE a[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE], b[sizeof(a)];
    DWORD used;
    BOOL same = OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &mine) &&
        OpenProcessToken(parent, TOKEN_QUERY, &theirs) &&
        GetTokenInformation(mine, TokenUser, a, sizeof(a), &used) &&
        GetTokenInformation(theirs, TokenUser, b, sizeof(b), &used) &&
        EqualSid(((TOKEN_USER *)a)->User.Sid, ((TOKEN_USER *)b)->User.Sid);
    if (mine) CloseHandle(mine);
    if (theirs) CloseHandle(theirs);
    return same;
}

// Create a new, administrator-owned directory below the system Windows
// directory. Never elevate an executable unpacked by the caller in %TEMP%.
static BOOL provider_directory(wchar_t *dir, size_t cap) {
    wchar_t windows[MAX_PATH], suffix[40];
    GUID guid;
    UINT n = GetSystemWindowsDirectoryW(windows, ARRAYSIZE(windows));
    if (!n || n >= ARRAYSIZE(windows) || FAILED(CoCreateGuid(&guid)) ||
        !StringFromGUID2(&guid, suffix, ARRAYSIZE(suffix)) ||
        FAILED(StringCchPrintfW(dir, cap, L"%s\\Temp\\BWinfo-%s", windows, suffix))) return FALSE;
    SECURITY_ATTRIBUTES sa = {sizeof(sa), NULL, FALSE};
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"O:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)", SDDL_REVISION_1, &sa.lpSecurityDescriptor, NULL))
        return FALSE;
    BOOL created = CreateDirectoryW(dir, &sa);
    LocalFree(sa.lpSecurityDescriptor);
    return created;
}

static BOOL provider_write(const wchar_t *path, WORD id) {
    DWORD bytes, written;
    const BYTE *data = provider_resource(id, &bytes);
    if (!data || bytes < 2 || data[0] != 'M' || data[1] != 'Z') return FALSE;
    HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return FALSE;
    BOOL ok = WriteFile(file, data, bytes, &written, NULL) && written == bytes;
    CloseHandle(file);
    return ok;
}

// Keep a blocked hardware call from orphaning an elevated reader. The
// managed helper normally closes the hardware itself within one poll.
static DWORD provider_run(HANDLE parent, HANDLE stop, const wchar_t *path, wchar_t *cmd, const wchar_t *dir) {
    HANDLE job = CreateJobObjectW(NULL, NULL);
    if (!job) return 1;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {0};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    STARTUPINFOW si = {sizeof(si)};
    PROCESS_INFORMATION pi = {0};
    DWORD code = 1;
    if (SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) &&
        CreateProcessW(path, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW | CREATE_SUSPENDED, NULL, dir, &si, &pi)) {
        HANDLE waits[] = {pi.hProcess, parent, stop};
        if (!AssignProcessToJobObject(job, pi.hProcess) || ResumeThread(pi.hThread) == (DWORD)-1) {
            TerminateProcess(pi.hProcess, 1);
        } else if (WaitForMultipleObjects(ARRAYSIZE(waits), waits, FALSE, INFINITE) != WAIT_OBJECT_0 &&
                   WaitForSingleObject(pi.hProcess, 8000) != WAIT_OBJECT_0) {
            TerminateJobObject(job, 1);
        }
        if (WaitForSingleObject(pi.hProcess, 2000) == WAIT_OBJECT_0)
            GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    CloseHandle(job);
    return code;
}

uint64_t bwinfo_win_provider_host(uint64_t pid) {
    if (!pid || pid > MAXDWORD || pid == GetCurrentProcessId() || !provider_admin()) return 3;
    if (!SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32)) return 3;
    DWORD us, them;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &us) ||
        !ProcessIdToSessionId((DWORD)pid, &them) || us != them) return 3;
    HANDLE parent = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, (DWORD)pid);
    if (!parent) return 3;
    DWORD code = 1;
    wchar_t dir[MAX_PATH], path[MAX_PATH], cmd[MAX_PATH + 64], event_name[64];
    StringCchPrintfW(event_name, ARRAYSIZE(event_name), L"Local\\BWinfo-Stop-%lu", (DWORD)pid);
    HANDLE stop = OpenEventW(SYNCHRONIZE, FALSE, event_name);
    if (!stop || !provider_owner(parent) || !provider_directory(dir, ARRAYSIZE(dir))) goto done;
    for (size_t i = 0; i < ARRAYSIZE(provider_files); i++) {
        if (FAILED(StringCchPrintfW(path, ARRAYSIZE(path), L"%s\\%s", dir, provider_files[i].name)) ||
            !provider_write(path, provider_files[i].id)) goto cleanup;
    }
    if (WaitForSingleObject(parent, 0) != WAIT_TIMEOUT ||
        FAILED(StringCchPrintfW(path, ARRAYSIZE(path), L"%s\\BWinfoSensors.exe", dir)) ||
        FAILED(StringCchPrintfW(cmd, ARRAYSIZE(cmd), L"\"%s\" --session %lu", path, (DWORD)pid))) goto cleanup;
    code = provider_run(parent, stop, path, cmd, dir);
cleanup:
    // Only remove known files from the directory created by this process.
    for (size_t i = 0; i < ARRAYSIZE(provider_files); i++) {
        if (SUCCEEDED(StringCchPrintfW(path, ARRAYSIZE(path), L"%s\\%s", dir, provider_files[i].name)))
            DeleteFileW(path);
    }
    RemoveDirectoryW(dir);
done:
    if (stop) CloseHandle(stop);
    CloseHandle(parent);
    return code;
}

// Values shared with the Blood UI. No elevated operation is triggered by polling.
enum ProviderState {
    PROVIDER_ABSENT, PROVIDER_OFF, PROVIDER_STARTING, PROVIDER_LIVE, PROVIDER_STOPPING,
    PROVIDER_CANCELLED, PROVIDER_FAILED, PROVIDER_NO_DRIVER, PROVIDER_EXTERNAL,
    PROVIDER_EMPTY, PROVIDER_STALE, PROVIDER_DRIVER_STOPPED, PROVIDER_OCCUPIED
};
static struct {
    HANDLE host, stop;
    enum ProviderState state;
    ULONGLONG started, next_poll;
} provider;

static enum ProviderState provider_driver(void) {
    SC_HANDLE manager = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    if (!manager) return PROVIDER_OFF; // Let the elevated helper try if access is restricted.
    SC_HANDLE svc = OpenServiceW(manager, L"PawnIO", SERVICE_QUERY_STATUS);
    enum ProviderState result = PROVIDER_OFF;
    SERVICE_STATUS status;
    if (!svc && GetLastError() == ERROR_SERVICE_DOES_NOT_EXIST) result = PROVIDER_NO_DRIVER;
    if (svc && QueryServiceStatus(svc, &status) && status.dwCurrentState == SERVICE_STOPPED)
        result = PROVIDER_DRIVER_STOPPED;
    if (svc) CloseServiceHandle(svc);
    CloseServiceHandle(manager);
    return result;
}

static enum ProviderState provider_reading(ULONGLONG now) {
    enum ProviderState state = !provider.host ? PROVIDER_OCCUPIED :
        now - provider.started < 10000 ? PROVIDER_STARTING : PROVIDER_STALE;
    HANDLE h = OpenFileMappingW(FILE_MAP_READ, FALSE, L"Local\\BWinfoSensors-v1");
    if (!h) return !provider.host && GetLastError() == ERROR_FILE_NOT_FOUND ? PROVIDER_OFF : state;
    const volatile SensorFrame *f = MapViewOfFile(h, FILE_MAP_READ, 0, 0, sizeof(SensorFrame));
    if (f) {
        uint32_t seq = f->seq;
        MemoryBarrier();
        uint32_t count = f->count, magic = f->magic, owner = f->reserved;
        ULONGLONG tick = f->tick;
        MemoryBarrier();
        if (seq && !(seq & 1) && seq == f->seq && magic == 0x31535742 && count <= 256 &&
            tick && GetTickCount64() - tick <= 3000) {
            // The tag only identifies the source for the UI. Never use it for permissions.
            if (!provider.host) state = PROVIDER_EXTERNAL;
            else if (owner == GetCurrentProcessId()) state = count ? PROVIDER_LIVE : PROVIDER_EMPTY;
        }
        UnmapViewOfFile((LPCVOID)f);
    }
    CloseHandle(h);
    return state;
}

static void provider_release(void) {
    if (provider.stop) CloseHandle(provider.stop);
    if (provider.host) CloseHandle(provider.host);
    provider.stop = provider.host = NULL;
}

static enum ProviderState provider_start(void) {
    wchar_t app[32768], args[64], event_name[64];
    DWORD pid = GetCurrentProcessId(), n = GetModuleFileNameW(NULL, app, ARRAYSIZE(app));
    if (!n || n >= ARRAYSIZE(app)) return PROVIDER_FAILED;
    StringCchPrintfW(event_name, ARRAYSIZE(event_name), L"Local\\BWinfo-Stop-%lu", pid);
    StringCchPrintfW(args, ARRAYSIZE(args), L"--bwinfo-provider %lu", pid);
    provider.stop = CreateEventW(NULL, TRUE, FALSE, event_name);
    if (!provider.stop || GetLastError() == ERROR_ALREADY_EXISTS) {
        provider_release();
        return PROVIDER_FAILED;
    }
    SHELLEXECUTEINFOW launch = {sizeof(launch)};
    launch.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    launch.hwnd = GetActiveWindow();
    launch.lpVerb = L"runas";
    launch.lpFile = app;
    launch.lpParameters = args;
    launch.nShow = SW_HIDE;
    if (!ShellExecuteExW(&launch) || !launch.hProcess) {
        DWORD error = GetLastError();
        provider_release();
        return error == ERROR_CANCELLED ? PROVIDER_CANCELLED : PROVIDER_FAILED;
    }
    provider.host = launch.hProcess;
    provider.started = GetTickCount64();
    return PROVIDER_STARTING;
}

uint64_t bwinfo_win_helper(uint64_t action) {
    if (!FindResourceW(NULL, MAKEINTRESOURCEW(401), MAKEINTRESOURCEW(10))) return PROVIDER_ABSENT;
    ULONGLONG now = GetTickCount64();
    if (!action && now < provider.next_poll) return provider.state;
    provider.next_poll = now + (provider.host ? 500 : 3000);
    if (provider.host) {
        if (WaitForSingleObject(provider.host, 0) == WAIT_OBJECT_0) {
            DWORD code = 1;
            GetExitCodeProcess(provider.host, &code);
            provider.state = !code && provider.state == PROVIDER_STOPPING ? PROVIDER_OFF : PROVIDER_FAILED;
            provider_release();
        } else if (action == 2 || provider.state == PROVIDER_STOPPING) {
            if (action == 2) SetEvent(provider.stop);
            provider.state = PROVIDER_STOPPING;
        } else provider.state = provider_reading(now);
        return provider.state;
    }
    enum ProviderState other = provider_reading(now);
    if (other != PROVIDER_OFF) return provider.state = other;
    enum ProviderState driver = provider_driver();
    if (driver == PROVIDER_NO_DRIVER && action == 3)
        ShellExecuteW(GetActiveWindow(), L"open", L"https://github.com/namazso/PawnIO.Setup/releases/tag/2.2.0",
                      NULL, NULL, SW_SHOWNORMAL);
    if (driver == PROVIDER_OFF && action == 1) {
        provider.state = provider_start();
        provider.next_poll = 0;
    } else if (driver != PROVIDER_OFF || (provider.state != PROVIDER_CANCELLED && provider.state != PROVIDER_FAILED))
        provider.state = driver;
    return provider.state;
}

static void provider_shutdown(void) {
    if (provider.stop) SetEvent(provider.stop);
    provider_release();
}
