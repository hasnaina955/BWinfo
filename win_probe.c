#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winioctl.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <setupapi.h>
#include <psapi.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <dxgi.h>
#include <intrin.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

typedef struct {
    char *data;
    size_t len;
    size_t cap;
    int oom;
} StrBuf;

static void sb_reserve(StrBuf *sb, size_t extra) {
    if (sb->oom) return;
    if (sb->len + extra + 1 <= sb->cap) return;
    size_t ncap = sb->cap ? sb->cap * 2 : 16384;
    while (ncap < sb->len + extra + 1) {
        if (ncap > (16u << 20)) { sb->oom = 1; return; }
        ncap *= 2;
    }
    char *p = (char *)realloc(sb->data, ncap);
    if (!p) { sb->oom = 1; return; }
    sb->data = p;
    sb->cap = ncap;
}

static void sb_raw(StrBuf *sb, const char *s, size_t n) {
    sb_reserve(sb, n);
    if (sb->oom) return;
    memcpy(sb->data + sb->len, s, n);
    sb->len += n;
    sb->data[sb->len] = '\0';
}

static void sb_str(StrBuf *sb, const char *s) {
    if (!s) return;
    sb_raw(sb, s, strlen(s));
}

static void sb_json_str(StrBuf *sb, const char *s) {
    sb_raw(sb, "\"", 1);
    if (s) {
        for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
            unsigned char c = *p;
            if (c == '"') sb_raw(sb, "\\\"", 2);
            else if (c == '\\') sb_raw(sb, "\\\\", 2);
            else if (c == '\b') sb_raw(sb, "\\b", 2);
            else if (c == '\f') sb_raw(sb, "\\f", 2);
            else if (c == '\n') sb_raw(sb, "\\n", 2);
            else if (c == '\r') sb_raw(sb, "\\r", 2);
            else if (c == '\t') sb_raw(sb, "\\t", 2);
            else if (c < 0x20) {
                char esc[8];
                snprintf(esc, sizeof(esc), "\\u%04x", (unsigned)c);
                sb_raw(sb, esc, 6);
            } else {
                sb_raw(sb, (const char *)p, 1);
            }
        }
    }
    sb_raw(sb, "\"", 1);
}

static void sb_u64(StrBuf *sb, uint64_t v) {
    char tmp[32];
    int n = snprintf(tmp, sizeof(tmp), "%llu", (unsigned long long)v);
    if (n > 0) sb_raw(sb, tmp, (size_t)n);
}

static void trim_inplace(char *s) {
    if (!s) return;
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' || s[len - 1] == '\r' || s[len - 1] == '\n')) {
        s[--len] = '\0';
    }
    size_t start = 0;
    while (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n') start++;
    if (start > 0) memmove(s, s + start, len - start + 1);
}

static void wide_to_utf8(const wchar_t *w, char *out, size_t out_cap) {
    if (!out || out_cap == 0) return;
    out[0] = '\0';
    if (!w || !w[0]) return;
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)out_cap, NULL, NULL);
    if (n <= 0) out[0] = '\0';
    out[out_cap - 1] = '\0';
    trim_inplace(out);
}

static int reg_read_str(HKEY root, const wchar_t *subkey, const wchar_t *value, char *out, size_t out_cap) {
    out[0] = '\0';
    wchar_t wbuf[512];
    DWORD sz = sizeof(wbuf) - sizeof(wchar_t);
    DWORD type = 0;
    LONG rc = RegGetValueW(root, subkey, value, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, &type, wbuf, &sz);
    if (rc != ERROR_SUCCESS) return 0;
    wbuf[511] = L'\0';
    wide_to_utf8(wbuf, out, out_cap);
    return out[0] != '\0';
}

static int reg_read_dword(HKEY root, const wchar_t *subkey, const wchar_t *value, DWORD *out) {
    DWORD sz = sizeof(DWORD);
    DWORD type = 0;
    LONG rc = RegGetValueW(root, subkey, value, RRF_RT_REG_DWORD, &type, out, &sz);
    return rc == ERROR_SUCCESS;
}

static int reg_read_bytes(HKEY root, const wchar_t *subkey, const wchar_t *value, uint8_t *out, DWORD *inout_sz) {
    DWORD type = 0;
    LONG rc = RegGetValueW(root, subkey, value, RRF_RT_REG_BINARY, &type, out, inout_sz);
    return rc == ERROR_SUCCESS;
}

static void to_lower_str(char *s) {
    for (; *s; s++) {
        if (*s >= 'A' && *s <= 'Z') *s = (char)(*s + 32);
    }
}

static int extract_hex_tag(const char *src, const char *tag, size_t digits, char *out, size_t out_cap) {
    if (!src || !tag || out_cap <= digits) return 0;
    size_t tlen = strlen(tag);
    for (const char *p = src; *p; p++) {
        int match = 1;
        for (size_t i = 0; i < tlen; i++) {
            char a = p[i];
            char b = tag[i];
            if (a >= 'a' && a <= 'z') a = (char)(a - 32);
            if (b >= 'a' && b <= 'z') b = (char)(b - 32);
            if (!a || a != b) { match = 0; break; }
        }
        if (!match) continue;
        const char *v = p + tlen;
        size_t ok = 1;
        for (size_t i = 0; i < digits; i++) {
            char c = v[i];
            int is_hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
            if (!is_hex) { ok = 0; break; }
        }
        if (ok) {
            memcpy(out, v, digits);
            out[digits] = '\0';
            to_lower_str(out);
            return 1;
        }
    }
    return 0;
}

typedef struct {
    ULONG dwOSVersionInfoSize;
    ULONG dwMajorVersion;
    ULONG dwMinorVersion;
    ULONG dwBuildNumber;
    ULONG dwPlatformId;
    WCHAR szCSDVersion[128];
} RTL_OSVER;

typedef LONG (WINAPI *RtlGetVersionFn)(RTL_OSVER *);

static void emit_system(StrBuf *sb) {
    char hostname[256] = "";
    wchar_t whost[256] = L"";
    DWORD hlen = 256;
    if (GetComputerNameExW(ComputerNameDnsHostname, whost, &hlen)) {
        wide_to_utf8(whost, hostname, sizeof(hostname));
    }

    DWORD major = 0, minor = 0, build = 0, ubr = 0;
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (ntdll) {
        RtlGetVersionFn fn = (RtlGetVersionFn)GetProcAddress(ntdll, "RtlGetVersion");
        if (fn) {
            RTL_OSVER v;
            memset(&v, 0, sizeof(v));
            v.dwOSVersionInfoSize = sizeof(v);
            if (fn(&v) == 0) {
                major = v.dwMajorVersion;
                minor = v.dwMinorVersion;
                build = v.dwBuildNumber;
            }
        }
    }
    reg_read_dword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"UBR", &ubr);

    char prod[128] = "";
    char disp[64] = "";
    reg_read_str(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"ProductName", prod, sizeof(prod));
    reg_read_str(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"DisplayVersion", disp, sizeof(disp));
    if (build >= 22000 && strstr(prod, "Windows 10")) {
        char fixed[128];
        const char *pos = strstr(prod, "Windows 10");
        snprintf(fixed, sizeof(fixed), "Windows 11%s", pos + strlen("Windows 10"));
        strncpy(prod, fixed, sizeof(prod) - 1);
        prod[sizeof(prod) - 1] = '\0';
    }

    char os_name[256] = "";
    if (prod[0] && disp[0]) {
        snprintf(os_name, sizeof(os_name), "%s %s", prod, disp);
    } else if (prod[0]) {
        snprintf(os_name, sizeof(os_name), "%s", prod);
    } else {
        snprintf(os_name, sizeof(os_name), "Windows");
    }

    SYSTEM_INFO si;
    GetNativeSystemInfo(&si);
    const char *arch = "unknown";
    if (si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64) arch = "x86_64";
    else if (si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64) arch = "arm64";
    else if (si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_INTEL) arch = "x86";

    char kernel[256];
    if (build > 0) {
        snprintf(kernel, sizeof(kernel), "Windows NT %lu.%lu Build %lu.%lu (%s)",
                 (unsigned long)major, (unsigned long)minor, (unsigned long)build, (unsigned long)ubr, arch);
    } else {
        snprintf(kernel, sizeof(kernel), "Windows NT (%s)", arch);
    }

    uint64_t uptime_secs = GetTickCount64() / 1000u;

    char vendor[128] = "", product[128] = "", bios_vendor[128] = "", bios_ver[128] = "", bios_date[64] = "", board_vendor[128] = "", board_name[128] = "";
    const wchar_t *bios_key = L"HARDWARE\\DESCRIPTION\\System\\BIOS";
    reg_read_str(HKEY_LOCAL_MACHINE, bios_key, L"SystemManufacturer", vendor, sizeof(vendor));
    reg_read_str(HKEY_LOCAL_MACHINE, bios_key, L"SystemProductName", product, sizeof(product));
    reg_read_str(HKEY_LOCAL_MACHINE, bios_key, L"BIOSVendor", bios_vendor, sizeof(bios_vendor));
    reg_read_str(HKEY_LOCAL_MACHINE, bios_key, L"BIOSVersion", bios_ver, sizeof(bios_ver));
    reg_read_str(HKEY_LOCAL_MACHINE, bios_key, L"BIOSReleaseDate", bios_date, sizeof(bios_date));
    reg_read_str(HKEY_LOCAL_MACHINE, bios_key, L"BaseBoardManufacturer", board_vendor, sizeof(board_vendor));
    reg_read_str(HKEY_LOCAL_MACHINE, bios_key, L"BaseBoardProduct", board_name, sizeof(board_name));

    sb_str(sb, "\"system\":{");
    sb_str(sb, "\"hostname\":"); sb_json_str(sb, hostname);
    sb_str(sb, ",\"os_name\":"); sb_json_str(sb, os_name);
    sb_str(sb, ",\"kernel\":"); sb_json_str(sb, kernel);
    sb_str(sb, ",\"uptime_secs\":"); sb_u64(sb, uptime_secs);
    sb_str(sb, ",\"load_1\":\"0.00\",\"load_5\":\"0.00\",\"load_15\":\"0.00\"");
    sb_str(sb, ",\"vendor\":"); sb_json_str(sb, vendor);
    sb_str(sb, ",\"product\":"); sb_json_str(sb, product);
    sb_str(sb, ",\"bios_vendor\":"); sb_json_str(sb, bios_vendor);
    sb_str(sb, ",\"bios_version\":"); sb_json_str(sb, bios_ver);
    sb_str(sb, ",\"bios_date\":"); sb_json_str(sb, bios_date);
    sb_str(sb, ",\"board_vendor\":"); sb_json_str(sb, board_vendor);
    sb_str(sb, ",\"board_name\":"); sb_json_str(sb, board_name);
    sb_str(sb, "}");
}

static void emit_cpu(StrBuf *sb) {
    char vendor[64] = "", model[256] = "", family[32] = "", model_num[32] = "", stepping[32] = "";
    char microcode[64] = "", mhz[32] = "", addr_sizes[96] = "", virt[64] = "";
    uint64_t sockets = 0, phys_cores = 0, log_threads = 0, cache_kb = 0, flags_count = 0;
    int has_sse4_2 = 0, has_aes = 0, has_avx2 = 0, has_avx512 = 0;

    const wchar_t *cpu_key = L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0";
    reg_read_str(HKEY_LOCAL_MACHINE, cpu_key, L"ProcessorNameString", model, sizeof(model));
    reg_read_str(HKEY_LOCAL_MACHINE, cpu_key, L"VendorIdentifier", vendor, sizeof(vendor));
    DWORD mhz_dw = 0;
    if (reg_read_dword(HKEY_LOCAL_MACHINE, cpu_key, L"~MHz", &mhz_dw)) {
        snprintf(mhz, sizeof(mhz), "%lu", (unsigned long)mhz_dw);
    }
    uint8_t urev[16] = {0};
    DWORD urev_sz = sizeof(urev);
    if (reg_read_bytes(HKEY_LOCAL_MACHINE, cpu_key, L"Update Revision", urev, &urev_sz) && urev_sz >= 4) {
        uint32_t rev = 0;
        memcpy(&rev, urev, 4);
        if (rev == 0 && urev_sz >= 8) memcpy(&rev, urev + 4, 4);
        if (rev != 0) snprintf(microcode, sizeof(microcode), "0x%x", (unsigned)rev);
    }

#if defined(_M_X64) || defined(_M_IX86)
    int info[4] = {0};
    __cpuid(info, 0);
    int max_leaf = info[0];
    if (!vendor[0]) {
        memcpy(vendor + 0, &info[1], 4);
        memcpy(vendor + 4, &info[3], 4);
        memcpy(vendor + 8, &info[2], 4);
        vendor[12] = '\0';
    }
    if (max_leaf >= 1) {
        __cpuid(info, 1);
        int base_fam = (info[0] >> 8) & 0xf;
        int ext_fam = (info[0] >> 20) & 0xff;
        int base_mod = (info[0] >> 4) & 0xf;
        int ext_mod = (info[0] >> 16) & 0xf;
        int fam_val = (base_fam == 15) ? (base_fam + ext_fam) : base_fam;
        int mod_val = (base_fam == 6 || base_fam == 15) ? ((ext_mod << 4) | base_mod) : base_mod;
        int step_val = info[0] & 0xf;
        snprintf(family, sizeof(family), "%d", fam_val);
        snprintf(model_num, sizeof(model_num), "%d", mod_val);
        snprintf(stepping, sizeof(stepping), "%d", step_val);

        uint32_t ecx = (uint32_t)info[2];
        uint32_t edx = (uint32_t)info[3];
        for (int b = 0; b < 32; b++) {
            if ((ecx >> b) & 1u) flags_count++;
            if ((edx >> b) & 1u) flags_count++;
        }
        if ((ecx >> 20) & 1u) has_sse4_2 = 1;
        if ((ecx >> 25) & 1u) has_aes = 1;
        if ((ecx >> 5) & 1u) { if (!virt[0]) strcpy(virt, "VT-x"); }
        if ((ecx >> 31) & 1u) { strcpy(virt, "Hypervisor guest"); }
    }
    if (max_leaf >= 7) {
        __cpuidex(info, 7, 0);
        uint32_t ebx = (uint32_t)info[1];
        uint32_t ecx = (uint32_t)info[2];
        for (int b = 0; b < 32; b++) {
            if ((ebx >> b) & 1u) flags_count++;
            if ((ecx >> b) & 1u) flags_count++;
        }
        if ((ebx >> 5) & 1u) has_avx2 = 1;
        if ((ebx >> 16) & 1u) has_avx512 = 1;
    }
    __cpuid(info, (int)0x80000000u);
    uint32_t max_ext = (uint32_t)info[0];
    if (max_ext >= 0x80000001u) {
        __cpuid(info, (int)0x80000001u);
        uint32_t ecx = (uint32_t)info[2];
        if ((ecx >> 2) & 1u) { if (!virt[0]) strcpy(virt, "AMD-V"); }
    }
    if (max_ext >= 0x80000008u) {
        __cpuid(info, (int)0x80000008u);
        unsigned phys_b = (unsigned)(info[0] & 0xff);
        unsigned virt_b = (unsigned)((info[0] >> 8) & 0xff);
        if (phys_b > 0 && virt_b > 0) {
            snprintf(addr_sizes, sizeof(addr_sizes), "%u bits physical, %u bits virtual", phys_b, virt_b);
        }
    }
#endif

    DWORD len = 0;
    GetLogicalProcessorInformationEx(RelationAll, NULL, &len);
    uint64_t l3_kb = 0, l2_kb = 0;
    if (len > 0) {
        uint8_t *buf = (uint8_t *)malloc(len);
        if (buf && GetLogicalProcessorInformationEx(RelationAll, (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)buf, &len)) {
            DWORD off = 0;
            while (off + sizeof(DWORD) * 2 <= len) {
                PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX p = (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)(buf + off);
                if (p->Size == 0) break;
                if (p->Relationship == RelationProcessorPackage) {
                    sockets++;
                } else if (p->Relationship == RelationProcessorCore) {
                    phys_cores++;
                    for (WORD g = 0; g < p->Processor.GroupCount; g++) {
                        KAFFINITY m = p->Processor.GroupMask[g].Mask;
                        while (m) { log_threads += (m & 1); m >>= 1; }
                    }
                } else if (p->Relationship == RelationCache) {
                    if (p->Cache.Level == 3) l3_kb += p->Cache.CacheSize / 1024u;
                    else if (p->Cache.Level == 2) l2_kb += p->Cache.CacheSize / 1024u;
                }
                off += p->Size;
            }
        }
        free(buf);
    }
    if (log_threads == 0) {
        SYSTEM_INFO si;
        GetNativeSystemInfo(&si);
        log_threads = si.dwNumberOfProcessors;
    }
    if (phys_cores == 0) phys_cores = log_threads;
    if (sockets == 0 && log_threads > 0) sockets = 1;
    cache_kb = l3_kb > 0 ? l3_kb : l2_kb;

    sb_str(sb, ",\"cpu\":{");
    sb_str(sb, "\"vendor\":"); sb_json_str(sb, vendor);
    sb_str(sb, ",\"model\":"); sb_json_str(sb, model);
    sb_str(sb, ",\"family\":"); sb_json_str(sb, family);
    sb_str(sb, ",\"model_num\":"); sb_json_str(sb, model_num);
    sb_str(sb, ",\"stepping\":"); sb_json_str(sb, stepping);
    sb_str(sb, ",\"microcode\":"); sb_json_str(sb, microcode);
    sb_str(sb, ",\"sockets\":"); sb_u64(sb, sockets);
    sb_str(sb, ",\"physical_cores\":"); sb_u64(sb, phys_cores);
    sb_str(sb, ",\"logical_threads\":"); sb_u64(sb, log_threads);
    sb_str(sb, ",\"mhz\":"); sb_json_str(sb, mhz);
    sb_str(sb, ",\"cache_kb\":"); sb_u64(sb, cache_kb);
    sb_str(sb, ",\"bogomips\":\"\"");
    sb_str(sb, ",\"address_sizes\":"); sb_json_str(sb, addr_sizes);
    sb_str(sb, ",\"virtualization\":"); sb_json_str(sb, virt);
    sb_str(sb, ",\"flags_count\":"); sb_u64(sb, flags_count);
    sb_str(sb, ",\"has_sse4_2\":"); sb_str(sb, has_sse4_2 ? "true" : "false");
    sb_str(sb, ",\"has_aes\":"); sb_str(sb, has_aes ? "true" : "false");
    sb_str(sb, ",\"has_avx2\":"); sb_str(sb, has_avx2 ? "true" : "false");
    sb_str(sb, ",\"has_avx512\":"); sb_str(sb, has_avx512 ? "true" : "false");
    sb_str(sb, "}");
}

static void emit_memory(StrBuf *sb) {
    MEMORYSTATUSEX ms;
    memset(&ms, 0, sizeof(ms));
    ms.dwLength = sizeof(ms);
    GlobalMemoryStatusEx(&ms);

    uint64_t total_kb = ms.ullTotalPhys / 1024u;
    uint64_t avail_kb = ms.ullAvailPhys / 1024u;
    uint64_t used_kb = total_kb >= avail_kb ? total_kb - avail_kb : 0;
    uint64_t cached_kb = 0;

    uint64_t swap_total_kb = ms.ullTotalPageFile > ms.ullTotalPhys ? (ms.ullTotalPageFile - ms.ullTotalPhys) / 1024u : 0;
    uint64_t swap_free_kb = ms.ullAvailPageFile > ms.ullAvailPhys ? (ms.ullAvailPageFile - ms.ullAvailPhys) / 1024u : 0;
    if (swap_free_kb > swap_total_kb) swap_free_kb = swap_total_kb;
    uint64_t swap_used_kb = swap_total_kb >= swap_free_kb ? swap_total_kb - swap_free_kb : 0;

    PERFORMANCE_INFORMATION pi;
    memset(&pi, 0, sizeof(pi));
    if (GetPerformanceInfo(&pi, sizeof(pi)) && pi.PageSize > 0) {
        cached_kb = ((uint64_t)pi.SystemCache * (uint64_t)pi.PageSize) / 1024u;
    }

    sb_str(sb, ",\"memory\":{");
    sb_str(sb, "\"total_kb\":"); sb_u64(sb, total_kb);
    sb_str(sb, ",\"free_kb\":"); sb_u64(sb, avail_kb);
    sb_str(sb, ",\"available_kb\":"); sb_u64(sb, avail_kb);
    sb_str(sb, ",\"used_kb\":"); sb_u64(sb, used_kb);
    sb_str(sb, ",\"buffers_kb\":0");
    sb_str(sb, ",\"cached_kb\":"); sb_u64(sb, cached_kb);
    sb_str(sb, ",\"swap_total_kb\":"); sb_u64(sb, swap_total_kb);
    sb_str(sb, ",\"swap_free_kb\":"); sb_u64(sb, swap_free_kb);
    sb_str(sb, ",\"swap_used_kb\":"); sb_u64(sb, swap_used_kb);
    sb_str(sb, ",\"huge_pages_total\":0,\"huge_page_size_kb\":0");
    sb_str(sb, "}");
}

typedef struct {
    DWORD disk_num;
    char mount[8];
} VolMap;

static const char *bus_type_kind(STORAGE_BUS_TYPE bt, int rotational, int has_seek) {
    if (bt == BusTypeNvme) return "NVMe";
    if (bt == BusTypeUsb) return "USB";
    if (bt == BusTypeVirtual || bt == BusTypeFileBackedVirtual) return "Virtual";
    if (bt == BusTypeSd || bt == BusTypeMmc) return "eMMC/SD";
    if (has_seek) return rotational ? "HDD" : "SSD";
    if (bt == BusTypeSata || bt == BusTypeAta || bt == BusTypeSas || bt == BusTypeScsi) return "Disk";
    return rotational ? "HDD" : "SSD";
}

static void emit_disks(StrBuf *sb) {
    VolMap maps[26];
    int nmaps = 0;
    DWORD drives = GetLogicalDrives();
    for (int i = 0; i < 26; i++) {
        if (!((drives >> i) & 1u)) continue;
        wchar_t vol_path[16];
        swprintf(vol_path, 16, L"\\\\.\\%c:", (wchar_t)(L'A' + i));
        wchar_t root_path[8];
        swprintf(root_path, 8, L"%c:\\", (wchar_t)(L'A' + i));
        UINT dtype = GetDriveTypeW(root_path);
        if (dtype != DRIVE_FIXED && dtype != DRIVE_REMOVABLE) continue;
        HANDLE vh = CreateFileW(vol_path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (vh == INVALID_HANDLE_VALUE) continue;
        uint8_t ext_buf[512];
        DWORD ret = 0;
        if (DeviceIoControl(vh, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, NULL, 0, ext_buf, sizeof(ext_buf), &ret, NULL) && ret >= sizeof(VOLUME_DISK_EXTENTS)) {
            VOLUME_DISK_EXTENTS *vde = (VOLUME_DISK_EXTENTS *)ext_buf;
            for (DWORD e = 0; e < vde->NumberOfDiskExtents && nmaps < 26; e++) {
                maps[nmaps].disk_num = vde->Extents[e].DiskNumber;
                snprintf(maps[nmaps].mount, sizeof(maps[nmaps].mount), "%c:\\", 'A' + i);
                nmaps++;
            }
        }
        CloseHandle(vh);
    }

    sb_str(sb, ",\"disks\":[");
    int first = 1;
    for (DWORD idx = 0; idx < 32; idx++) {
        wchar_t path[64];
        swprintf(path, 64, L"\\\\.\\PhysicalDrive%lu", (unsigned long)idx);
        HANDLE h = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (h == INVALID_HANDLE_VALUE) continue;

        uint64_t size_bytes = 0;
        DISK_GEOMETRY_EX dg;
        DWORD ret = 0;
        if (DeviceIoControl(h, IOCTL_DISK_GET_DRIVE_GEOMETRY_EX, NULL, 0, &dg, sizeof(dg), &ret, NULL)) {
            size_bytes = (uint64_t)dg.DiskSize.QuadPart;
        }

        char vendor[128] = "", model[256] = "";
        int removable = 0, rotational = 0, has_seek = 0;
        STORAGE_BUS_TYPE bt = BusTypeUnknown;

        STORAGE_PROPERTY_QUERY q;
        memset(&q, 0, sizeof(q));
        q.PropertyId = StorageDeviceProperty;
        q.QueryType = PropertyStandardQuery;
        uint8_t dbuf[1024];
        memset(dbuf, 0, sizeof(dbuf));
        if (DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &q, sizeof(q), dbuf, sizeof(dbuf), &ret, NULL) && ret >= sizeof(STORAGE_DEVICE_DESCRIPTOR)) {
            STORAGE_DEVICE_DESCRIPTOR *dd = (STORAGE_DEVICE_DESCRIPTOR *)dbuf;
            removable = dd->RemovableMedia ? 1 : 0;
            bt = dd->BusType;
            if (dd->VendorIdOffset && dd->VendorIdOffset < ret) {
                strncpy(vendor, (const char *)(dbuf + dd->VendorIdOffset), sizeof(vendor) - 1);
                trim_inplace(vendor);
            }
            if (dd->ProductIdOffset && dd->ProductIdOffset < ret) {
                strncpy(model, (const char *)(dbuf + dd->ProductIdOffset), sizeof(model) - 1);
                trim_inplace(model);
            }
        }

        memset(&q, 0, sizeof(q));
        q.PropertyId = StorageDeviceSeekPenaltyProperty;
        q.QueryType = PropertyStandardQuery;
        DEVICE_SEEK_PENALTY_DESCRIPTOR spd;
        memset(&spd, 0, sizeof(spd));
        if (DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &q, sizeof(q), &spd, sizeof(spd), &ret, NULL) && ret >= sizeof(spd)) {
            has_seek = 1;
            rotational = spd.IncursSeekPenalty ? 1 : 0;
        }

        CloseHandle(h);

        char name[32];
        snprintf(name, sizeof(name), "PhysicalDrive%lu", (unsigned long)idx);
        const char *kind = bus_type_kind(bt, rotational, has_seek);

        if (!first) sb_raw(sb, ",", 1);
        first = 0;
        sb_str(sb, "{\"name\":"); sb_json_str(sb, name);
        sb_str(sb, ",\"kind\":"); sb_json_str(sb, kind);
        sb_str(sb, ",\"size_bytes\":"); sb_u64(sb, size_bytes);
        sb_str(sb, ",\"rotational\":"); sb_str(sb, rotational ? "true" : "false");
        sb_str(sb, ",\"removable\":"); sb_str(sb, removable ? "true" : "false");
        sb_str(sb, ",\"vendor\":"); sb_json_str(sb, vendor);
        sb_str(sb, ",\"model\":"); sb_json_str(sb, model);
        sb_str(sb, ",\"mounts\":[");
        int mfirst = 1;
        for (int m = 0; m < nmaps; m++) {
            if (maps[m].disk_num != idx) continue;
            if (!mfirst) sb_raw(sb, ",", 1);
            mfirst = 0;
            sb_json_str(sb, maps[m].mount);
        }
        sb_str(sb, "]}");
    }
    sb_str(sb, "]");
}

static void emit_network(StrBuf *sb) {
    ULONG buflen = 32768;
    IP_ADAPTER_ADDRESSES *addrs = NULL;
    ULONG rc = ERROR_BUFFER_OVERFLOW;
    for (int tries = 0; tries < 3 && rc == ERROR_BUFFER_OVERFLOW; tries++) {
        free(addrs);
        addrs = (IP_ADAPTER_ADDRESSES *)malloc(buflen);
        if (!addrs) { rc = ERROR_OUTOFMEMORY; break; }
        rc = GetAdaptersAddresses(AF_UNSPEC, 0, NULL, addrs, &buflen);
    }

    sb_str(sb, ",\"network\":[");
    int first = 1;
    if (rc == NO_ERROR && addrs) {
        for (IP_ADAPTER_ADDRESSES *a = addrs; a; a = a->Next) {
            if (a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
            if (a->IfType == IF_TYPE_TUNNEL) continue;
            MIB_IF_ROW2 row;
            memset(&row, 0, sizeof(row));
            row.InterfaceIndex = a->IfIndex;
            int has_row = (GetIfEntry2(&row) == NO_ERROR);
            if (has_row && row.InterfaceAndOperStatusFlags.FilterInterface) continue;
            char name[256] = "", desc[256] = "", mac[64] = "", speed[64] = "";
            wide_to_utf8(a->FriendlyName, name, sizeof(name));
            wide_to_utf8(a->Description, desc, sizeof(desc));
            if (a->PhysicalAddressLength == 6) {
                snprintf(mac, sizeof(mac), "%02x:%02x:%02x:%02x:%02x:%02x",
                         a->PhysicalAddress[0], a->PhysicalAddress[1], a->PhysicalAddress[2],
                         a->PhysicalAddress[3], a->PhysicalAddress[4], a->PhysicalAddress[5]);
            }
            const char *state = "unknown";
            if (a->OperStatus == IfOperStatusUp) state = "up";
            else if (a->OperStatus == IfOperStatusDown) state = "down";
            else if (a->OperStatus == IfOperStatusDormant) state = "dormant";

            uint64_t rx_b = 0, tx_b = 0, rx_p = 0, tx_p = 0;
            uint64_t mbps = 0;
            if (a->TransmitLinkSpeed != (ULONG64)-1 && a->TransmitLinkSpeed > 0) {
                mbps = a->TransmitLinkSpeed / 1000000u;
            }
            if (has_row) {
                rx_b = row.InOctets;
                tx_b = row.OutOctets;
                rx_p = row.InUcastPkts + row.InNUcastPkts;
                tx_p = row.OutUcastPkts + row.OutNUcastPkts;
                if (mbps == 0 && row.TransmitLinkSpeed != (ULONG64)-1 && row.TransmitLinkSpeed > 0) {
                    mbps = row.TransmitLinkSpeed / 1000000u;
                }
            }
            if (mbps > 0) snprintf(speed, sizeof(speed), "%llu Mb/s", (unsigned long long)mbps);

            if (!first) sb_raw(sb, ",", 1);
            first = 0;
            sb_str(sb, "{\"name\":"); sb_json_str(sb, name);
            sb_str(sb, ",\"mac\":"); sb_json_str(sb, mac);
            sb_str(sb, ",\"mtu\":"); sb_u64(sb, a->Mtu);
            sb_str(sb, ",\"state\":"); sb_json_str(sb, state);
            sb_str(sb, ",\"speed_mbps\":"); sb_json_str(sb, speed);
            sb_str(sb, ",\"driver\":"); sb_json_str(sb, desc);
            sb_str(sb, ",\"rx_bytes\":"); sb_u64(sb, rx_b);
            sb_str(sb, ",\"tx_bytes\":"); sb_u64(sb, tx_b);
            sb_str(sb, ",\"rx_packets\":"); sb_u64(sb, rx_p);
            sb_str(sb, ",\"tx_packets\":"); sb_u64(sb, tx_p);
            sb_str(sb, "}");
        }
    }
    free(addrs);
    sb_str(sb, "]");
}

static void get_dev_prop_str(HDEVINFO devs, SP_DEVINFO_DATA *did, DWORD prop, char *out, size_t out_cap) {
    out[0] = '\0';
    wchar_t wbuf[1024];
    DWORD sz = 0, type = 0;
    if (SetupDiGetDeviceRegistryPropertyW(devs, did, prop, &type, (PBYTE)wbuf, sizeof(wbuf) - sizeof(wchar_t), &sz)) {
        wbuf[1023] = L'\0';
        wide_to_utf8(wbuf, out, out_cap);
    }
}

static void get_dev_multisz_joined(HDEVINFO devs, SP_DEVINFO_DATA *did, DWORD prop, char *out, size_t out_cap) {
    out[0] = '\0';
    wchar_t wbuf[2048];
    DWORD sz = 0, type = 0;
    if (!SetupDiGetDeviceRegistryPropertyW(devs, did, prop, &type, (PBYTE)wbuf, sizeof(wbuf) - 2 * sizeof(wchar_t), &sz)) {
        return;
    }
    wbuf[2046] = L'\0';
    wbuf[2047] = L'\0';
    size_t used = 0;
    for (const wchar_t *p = wbuf; *p && used + 2 < out_cap; ) {
        char item[512];
        wide_to_utf8(p, item, sizeof(item));
        size_t ilen = strlen(item);
        if (ilen > 0 && used + ilen + 2 < out_cap) {
            if (used > 0) out[used++] = ' ';
            memcpy(out + used, item, ilen);
            used += ilen;
            out[used] = '\0';
        }
        p += wcslen(p) + 1;
    }
}

static void format_pci_slot(const char *loc, char *out, size_t out_cap) {
    out[0] = '\0';
    unsigned bus = 0, dev = 0, fn = 0;
    if (loc && sscanf(loc, "PCI bus %u, device %u, function %u", &bus, &dev, &fn) == 3) {
        snprintf(out, out_cap, "0000:%02x:%02x.%u", bus & 0xffu, dev & 0xffu, fn & 0x7u);
    } else if (loc && loc[0]) {
        strncpy(out, loc, out_cap - 1);
        out[out_cap - 1] = '\0';
    }
}

typedef struct {
    char slot[64];
    char vid[16];
    char dev_id[16];
    char cls[16];
    char driver[128];
    char subsys[32];
} PciRow;

static int cmp_pci_row(const void *a, const void *b) {
    return strcmp(((const PciRow *)a)->slot, ((const PciRow *)b)->slot);
}

static void emit_pci(StrBuf *sb) {
    sb_str(sb, ",\"pci\":[");
    HDEVINFO devs = SetupDiGetClassDevsW(NULL, L"PCI", NULL, DIGCF_ALLCLASSES | DIGCF_PRESENT);
    PciRow *rows = NULL;
    size_t nrows = 0, cap = 0;
    if (devs != INVALID_HANDLE_VALUE) {
        SP_DEVINFO_DATA did;
        did.cbSize = sizeof(did);
        for (DWORD i = 0; SetupDiEnumDeviceInfo(devs, i, &did); i++) {
            char hwids[2048], loc[256], slot[64], driver[128];
            get_dev_multisz_joined(devs, &did, SPDRP_HARDWAREID, hwids, sizeof(hwids));
            get_dev_prop_str(devs, &did, SPDRP_LOCATION_INFORMATION, loc, sizeof(loc));
            get_dev_prop_str(devs, &did, SPDRP_SERVICE, driver, sizeof(driver));
            format_pci_slot(loc, slot, sizeof(slot));
            if (!slot[0]) snprintf(slot, sizeof(slot), "pci#%lu", (unsigned long)i);

            char vid[16] = "", dev_id[16] = "", cls[16] = "", subsys_raw[16] = "", subsys[32] = "";
            if (!extract_hex_tag(hwids, "VEN_", 4, vid, sizeof(vid))) continue;
            if (!extract_hex_tag(hwids, "DEV_", 4, dev_id, sizeof(dev_id))) continue;
            if (!extract_hex_tag(hwids, "CC_", 6, cls, sizeof(cls))) {
                char cc4[8] = "";
                if (extract_hex_tag(hwids, "CC_", 4, cc4, sizeof(cc4))) {
                    snprintf(cls, sizeof(cls), "%s00", cc4);
                }
            }
            if (extract_hex_tag(hwids, "SUBSYS_", 8, subsys_raw, sizeof(subsys_raw))) {
                snprintf(subsys, sizeof(subsys), "%.4s:%.4s", subsys_raw + 4, subsys_raw);
            }

            if (nrows == cap) {
                size_t ncap = cap ? cap * 2 : 64;
                PciRow *nr = (PciRow *)realloc(rows, ncap * sizeof(PciRow));
                if (!nr) break;
                rows = nr;
                cap = ncap;
            }
            PciRow *r = &rows[nrows++];
            memset(r, 0, sizeof(*r));
            strncpy(r->slot, slot, sizeof(r->slot) - 1);
            strncpy(r->vid, vid, sizeof(r->vid) - 1);
            strncpy(r->dev_id, dev_id, sizeof(r->dev_id) - 1);
            strncpy(r->cls, cls, sizeof(r->cls) - 1);
            strncpy(r->driver, driver, sizeof(r->driver) - 1);
            strncpy(r->subsys, subsys, sizeof(r->subsys) - 1);
        }
        SetupDiDestroyDeviceInfoList(devs);
    }
    if (rows && nrows > 1) qsort(rows, nrows, sizeof(PciRow), cmp_pci_row);
    for (size_t i = 0; i < nrows; i++) {
        if (i > 0) sb_raw(sb, ",", 1);
        sb_str(sb, "{\"slot\":"); sb_json_str(sb, rows[i].slot);
        sb_str(sb, ",\"vendor_id\":"); sb_json_str(sb, rows[i].vid);
        sb_str(sb, ",\"device_id\":"); sb_json_str(sb, rows[i].dev_id);
        sb_str(sb, ",\"class_code\":"); sb_json_str(sb, rows[i].cls);
        sb_str(sb, ",\"vendor_name\":\"\"");
        sb_str(sb, ",\"class_name\":\"\"");
        sb_str(sb, ",\"driver\":"); sb_json_str(sb, rows[i].driver);
        sb_str(sb, ",\"subsys_id\":"); sb_json_str(sb, rows[i].subsys);
        sb_str(sb, "}");
    }
    free(rows);
    sb_str(sb, "]");
}

static void emit_usb(StrBuf *sb) {
    sb_str(sb, ",\"usb\":[");
    HDEVINFO devs = SetupDiGetClassDevsW(NULL, L"USB", NULL, DIGCF_ALLCLASSES | DIGCF_PRESENT);
    int first = 1;
    if (devs != INVALID_HANDLE_VALUE) {
        SP_DEVINFO_DATA did;
        did.cbSize = sizeof(did);
        for (DWORD i = 0; SetupDiEnumDeviceInfo(devs, i, &did); i++) {
            wchar_t winst[512] = L"";
            char inst[512] = "";
            if (SetupDiGetDeviceInstanceIdW(devs, &did, winst, 512, NULL)) {
                wide_to_utf8(winst, inst, sizeof(inst));
            }
            if (strstr(inst, "&MI_") || strstr(inst, "&mi_")) continue;

            char vid[16] = "", pid[16] = "";
            if (!extract_hex_tag(inst, "VID_", 4, vid, sizeof(vid))) continue;
            if (!extract_hex_tag(inst, "PID_", 4, pid, sizeof(pid))) continue;

            char loc[256], mfr[256], prod[256], friendly[256];
            get_dev_prop_str(devs, &did, SPDRP_LOCATION_INFORMATION, loc, sizeof(loc));
            get_dev_prop_str(devs, &did, SPDRP_MFG, mfr, sizeof(mfr));
            get_dev_prop_str(devs, &did, SPDRP_FRIENDLYNAME, friendly, sizeof(friendly));
            get_dev_prop_str(devs, &did, SPDRP_DEVICEDESC, prod, sizeof(prod));
            const char *pname = friendly[0] ? friendly : prod;
            char bus_id[128];
            if (loc[0]) {
                snprintf(bus_id, sizeof(bus_id), "%s", loc);
            } else {
                snprintf(bus_id, sizeof(bus_id), "usb#%lu", (unsigned long)i);
            }

            if (!first) sb_raw(sb, ",", 1);
            first = 0;
            sb_str(sb, "{\"bus_id\":"); sb_json_str(sb, bus_id);
            sb_str(sb, ",\"vendor_id\":"); sb_json_str(sb, vid);
            sb_str(sb, ",\"product_id\":"); sb_json_str(sb, pid);
            sb_str(sb, ",\"manufacturer\":"); sb_json_str(sb, mfr);
            sb_str(sb, ",\"product\":"); sb_json_str(sb, pname);
            sb_str(sb, ",\"speed\":\"\"");
            sb_str(sb, "}");
        }
        SetupDiDestroyDeviceInfoList(devs);
    }
    sb_str(sb, "]");
}

/* --- Windows Live Sensors: CPU Load, DXGI VRAM, PDH Thermal, AMD ADL, NVML, HWiNFO SHM --- */

static uint64_t ft_to_u64(FILETIME ft) {
    return ((uint64_t)ft.dwHighDateTime << 32) | (uint64_t)ft.dwLowDateTime;
}

static int sample_cpu_load_pct(double *out_pct) {
    static int has_prev = 0;
    static uint64_t prev_idle = 0, prev_kern = 0, prev_user = 0;
    FILETIME fi, fk, fu;
    if (!GetSystemTimes(&fi, &fk, &fu)) return 0;
    uint64_t idle = ft_to_u64(fi), kern = ft_to_u64(fk), user = ft_to_u64(fu);
    if (!has_prev) {
        prev_idle = idle; prev_kern = kern; prev_user = user;
        has_prev = 1;
        Sleep(60);
        if (!GetSystemTimes(&fi, &fk, &fu)) return 0;
        idle = ft_to_u64(fi); kern = ft_to_u64(fk); user = ft_to_u64(fu);
    }
    uint64_t di = idle - prev_idle;
    uint64_t dt = (kern - prev_kern) + (user - prev_user);
    prev_idle = idle; prev_kern = kern; prev_user = user;
    if (dt == 0) return 0;
    double busy = (dt > di) ? (double)(dt - di) / (double)dt * 100.0 : 0.0;
    if (busy < 0.0) busy = 0.0;
    if (busy > 100.0) busy = 100.0;
    *out_pct = busy;
    return 1;
}

static void emit_sensor_item(StrBuf *sb, int *first, const char *name, const char *kind, const char *label, const char *value) {
    if (!*first) sb_raw(sb, ",", 1);
    *first = 0;
    sb_str(sb, "{\"name\":"); sb_json_str(sb, name);
    sb_str(sb, ",\"kind\":"); sb_json_str(sb, kind);
    sb_str(sb, ",\"label\":"); sb_json_str(sb, label);
    sb_str(sb, ",\"value\":"); sb_json_str(sb, value);
    sb_str(sb, "}");
}

/* AMD ADL (atiadlxx.dll) */
typedef void *(*ADL_Alloc_Fn)(int);
typedef int (*ADL2_Main_Control_Create_Fn)(ADL_Alloc_Fn, int, void **);
typedef int (*ADL2_Adapter_Num_Fn)(void *, int *);
typedef struct {
    int iSize;
    int iAdapterIndex;
    char strUDID[256];
    int iBusNumber;
    int iDeviceNumber;
    int iFunctionNumber;
    int iVendorID;
    char strAdapterName[256];
    char strDisplayName[256];
    int iPresent;
    int iExist;
    char strDriverPath[256];
    char strDriverPathExt[256];
    char strPNPString[256];
    int iOSDisplayIndex;
} ADLAdapterInfo_t;
typedef int (*ADL2_Adapter_Info_Fn)(void *, ADLAdapterInfo_t *, int);
typedef struct { int iSize; int iTemperature; } ADLTemp_t;
typedef int (*ADL2_OD5_Temp_Fn)(void *, int, int, ADLTemp_t *);
typedef struct { int iSize; int iSpeedType; int iFanSpeed; int iFlags; } ADLFan_t;
typedef int (*ADL2_OD5_Fan_Fn)(void *, int, int, ADLFan_t *);
typedef struct {
    int iSize;
    int iEngineClock;
    int iMemoryClock;
    int iVddc;
    int iActivityPercent;
    int iCurrentPerformanceLevel;
    int iCurrentBusSpeed;
    int iCurrentBusLanes;
    int iMaximumBusLanes;
    int iReserved;
} ADLPMAct_t;
typedef int (*ADL2_OD5_Act_Fn)(void *, int, ADLPMAct_t *);
typedef int (*ADL2_OD6_Pwr_Fn)(void *, int, int, int *);

static void *adl_malloc(int sz) {
    return malloc((size_t)(sz > 0 ? sz : 1));
}

static void emit_amd_adl_sensors(StrBuf *sb, int *first) {
    static int init_done = 0;
    static void *ctx = NULL;
    static ADL2_Adapter_Num_Fn pNum = NULL;
    static ADL2_Adapter_Info_Fn pInfo = NULL;
    static ADL2_OD5_Temp_Fn pTemp = NULL;
    static ADL2_OD5_Fan_Fn pFan = NULL;
    static ADL2_OD5_Act_Fn pAct = NULL;
    static ADL2_OD6_Pwr_Fn pPwr = NULL;

    if (!init_done) {
        init_done = 1;
        HMODULE mod = LoadLibraryW(L"atiadlxx.dll");
        if (mod) {
            ADL2_Main_Control_Create_Fn pCreate = (ADL2_Main_Control_Create_Fn)GetProcAddress(mod, "ADL2_Main_Control_Create");
            pNum = (ADL2_Adapter_Num_Fn)GetProcAddress(mod, "ADL2_Adapter_NumberOfAdapters_Get");
            pInfo = (ADL2_Adapter_Info_Fn)GetProcAddress(mod, "ADL2_Adapter_AdapterInfo_Get");
            pTemp = (ADL2_OD5_Temp_Fn)GetProcAddress(mod, "ADL2_Overdrive5_Temperature_Get");
            pFan = (ADL2_OD5_Fan_Fn)GetProcAddress(mod, "ADL2_Overdrive5_FanSpeed_Get");
            pAct = (ADL2_OD5_Act_Fn)GetProcAddress(mod, "ADL2_Overdrive5_CurrentActivity_Get");
            pPwr = (ADL2_OD6_Pwr_Fn)GetProcAddress(mod, "ADL2_Overdrive6_CurrentPower_Get");
            if (pCreate && pNum && pInfo) {
                if (pCreate(adl_malloc, 1, &ctx) != 0) ctx = NULL;
            }
        }
    }
    if (!ctx || !pNum || !pInfo) return;

    int count = 0;
    if (pNum(ctx, &count) != 0 || count <= 0 || count > 128) return;
    ADLAdapterInfo_t *arr = (ADLAdapterInfo_t *)calloc((size_t)count, sizeof(ADLAdapterInfo_t));
    if (!arr) return;
    if (pInfo(ctx, arr, count * (int)sizeof(ADLAdapterInfo_t)) == 0) {
        int seen_bus[32];
        int nseen = 0;
        int gpu_num = 0;
        for (int i = 0; i < count; i++) {
            if (!arr[i].iPresent) continue;
            int dup = 0;
            for (int j = 0; j < nseen; j++) {
                if (seen_bus[j] == arr[i].iBusNumber) { dup = 1; break; }
            }
            if (dup || nseen >= 32) continue;
            seen_bus[nseen++] = arr[i].iBusNumber;

            int idx = arr[i].iAdapterIndex;
            char gname[256];
            strncpy(gname, arr[i].strAdapterName, sizeof(gname) - 1);
            gname[sizeof(gname) - 1] = '\0';
            trim_inplace(gname);
            if (!gname[0]) snprintf(gname, sizeof(gname), "AMD GPU %d", gpu_num);

            char sname[64], label[320], val[64];
            if (pTemp) {
                ADLTemp_t t;
                memset(&t, 0, sizeof(t));
                t.iSize = sizeof(t);
                if (pTemp(ctx, idx, 0, &t) == 0 && t.iTemperature > 0) {
                    snprintf(sname, sizeof(sname), "gpu%d/temp", gpu_num);
                    snprintf(label, sizeof(label), "%s Temp", gname);
                    snprintf(val, sizeof(val), "%.1f °C", (double)t.iTemperature / 1000.0);
                    emit_sensor_item(sb, first, sname, "gpu-temp", label, val);
                }
            }
            if (pFan) {
                ADLFan_t fpct, frpm;
                memset(&fpct, 0, sizeof(fpct)); fpct.iSize = sizeof(fpct); fpct.iSpeedType = 1;
                memset(&frpm, 0, sizeof(frpm)); frpm.iSize = sizeof(frpm); frpm.iSpeedType = 2;
                int ok_p = (pFan(ctx, idx, 0, &fpct) == 0);
                int ok_r = (pFan(ctx, idx, 0, &frpm) == 0);
                if (ok_p || ok_r) {
                    snprintf(sname, sizeof(sname), "gpu%d/fan", gpu_num);
                    snprintf(label, sizeof(label), "%s Fan", gname);
                    if (ok_r && ok_p) snprintf(val, sizeof(val), "%d RPM (%d%%)", frpm.iFanSpeed, fpct.iFanSpeed);
                    else if (ok_r) snprintf(val, sizeof(val), "%d RPM", frpm.iFanSpeed);
                    else snprintf(val, sizeof(val), "%d%%", fpct.iFanSpeed);
                    emit_sensor_item(sb, first, sname, "gpu-fan", label, val);
                }
            }
            if (pAct) {
                ADLPMAct_t a;
                memset(&a, 0, sizeof(a));
                a.iSize = sizeof(a);
                if (pAct(ctx, idx, &a) == 0) {
                    snprintf(sname, sizeof(sname), "gpu%d/load", gpu_num);
                    snprintf(label, sizeof(label), "%s Load", gname);
                    snprintf(val, sizeof(val), "%d%%", a.iActivityPercent);
                    emit_sensor_item(sb, first, sname, "gpu-load", label, val);

                    if (a.iEngineClock > 0) {
                        snprintf(sname, sizeof(sname), "gpu%d/clk_core", gpu_num);
                        snprintf(label, sizeof(label), "%s Core Clock", gname);
                        snprintf(val, sizeof(val), "%.0f MHz", (double)a.iEngineClock / 100.0);
                        emit_sensor_item(sb, first, sname, "gpu-clock", label, val);
                    }
                    if (a.iMemoryClock > 0) {
                        snprintf(sname, sizeof(sname), "gpu%d/clk_mem", gpu_num);
                        snprintf(label, sizeof(label), "%s Memory Clock", gname);
                        snprintf(val, sizeof(val), "%.0f MHz", (double)a.iMemoryClock / 100.0);
                        emit_sensor_item(sb, first, sname, "gpu-clock", label, val);
                    }
                    if (a.iVddc > 0) {
                        snprintf(sname, sizeof(sname), "gpu%d/vddc", gpu_num);
                        snprintf(label, sizeof(label), "%s Voltage", gname);
                        snprintf(val, sizeof(val), "%.3f V", (double)a.iVddc / 1000.0);
                        emit_sensor_item(sb, first, sname, "gpu-volt", label, val);
                    }
                }
            }
            if (pPwr) {
                int raw = 0;
                if (pPwr(ctx, idx, 0, &raw) == 0 && raw >= 0) {
                    snprintf(sname, sizeof(sname), "gpu%d/power", gpu_num);
                    snprintf(label, sizeof(label), "%s Power", gname);
                    snprintf(val, sizeof(val), "%.1f W", (double)raw / 256.0);
                    emit_sensor_item(sb, first, sname, "gpu-power", label, val);
                }
            }
            gpu_num++;
        }
    }
    free(arr);
}

/* NVIDIA NVML (nvml.dll, optional) */
typedef int (*nvmlInit_Fn)(void);
typedef int (*nvmlCount_Fn)(unsigned int *);
typedef int (*nvmlHandle_Fn)(unsigned int, void **);
typedef int (*nvmlName_Fn)(void *, char *, unsigned int);
typedef int (*nvmlTemp_Fn)(void *, int, unsigned int *);
typedef int (*nvmlFan_Fn)(void *, unsigned int *);
typedef int (*nvmlPwr_Fn)(void *, unsigned int *);
typedef int (*nvmlClk_Fn)(void *, int, unsigned int *);
typedef struct { unsigned int gpu; unsigned int memory; } nvmlUtil_t;
typedef int (*nvmlUtil_Fn)(void *, nvmlUtil_t *);

static void emit_nvml_sensors(StrBuf *sb, int *first) {
    static int init_done = 0;
    static int ready = 0;
    static nvmlCount_Fn pCount = NULL;
    static nvmlHandle_Fn pHandle = NULL;
    static nvmlName_Fn pName = NULL;
    static nvmlTemp_Fn pTemp = NULL;
    static nvmlFan_Fn pFan = NULL;
    static nvmlPwr_Fn pPwr = NULL;
    static nvmlClk_Fn pClk = NULL;
    static nvmlUtil_Fn pUtil = NULL;

    if (!init_done) {
        init_done = 1;
        HMODULE mod = LoadLibraryW(L"nvml.dll");
        if (mod) {
            nvmlInit_Fn pInit = (nvmlInit_Fn)GetProcAddress(mod, "nvmlInit_v2");
            pCount = (nvmlCount_Fn)GetProcAddress(mod, "nvmlDeviceGetCount_v2");
            pHandle = (nvmlHandle_Fn)GetProcAddress(mod, "nvmlDeviceGetHandleByIndex_v2");
            pName = (nvmlName_Fn)GetProcAddress(mod, "nvmlDeviceGetName");
            pTemp = (nvmlTemp_Fn)GetProcAddress(mod, "nvmlDeviceGetTemperature");
            pFan = (nvmlFan_Fn)GetProcAddress(mod, "nvmlDeviceGetFanSpeed");
            pPwr = (nvmlPwr_Fn)GetProcAddress(mod, "nvmlDeviceGetPowerUsage");
            pClk = (nvmlClk_Fn)GetProcAddress(mod, "nvmlDeviceGetClockInfo");
            pUtil = (nvmlUtil_Fn)GetProcAddress(mod, "nvmlDeviceGetUtilizationRates");
            if (pInit && pCount && pHandle && pInit() == 0) ready = 1;
        }
    }
    if (!ready) return;
    unsigned int n = 0;
    if (pCount(&n) != 0 || n == 0 || n > 16) return;
    for (unsigned int i = 0; i < n; i++) {
        void *dev = NULL;
        if (pHandle(i, &dev) != 0 || !dev) continue;
        char gname[128] = "NVIDIA GPU";
        if (pName) pName(dev, gname, sizeof(gname));
        char sname[64], label[192], val[64];
        unsigned int u = 0;
        if (pTemp && pTemp(dev, 0, &u) == 0) {
            snprintf(sname, sizeof(sname), "nv%u/temp", i);
            snprintf(label, sizeof(label), "%s Temp", gname);
            snprintf(val, sizeof(val), "%u.0 °C", u);
            emit_sensor_item(sb, first, sname, "gpu-temp", label, val);
        }
        if (pFan && pFan(dev, &u) == 0) {
            snprintf(sname, sizeof(sname), "nv%u/fan", i);
            snprintf(label, sizeof(label), "%s Fan", gname);
            snprintf(val, sizeof(val), "%u%%", u);
            emit_sensor_item(sb, first, sname, "gpu-fan", label, val);
        }
        if (pUtil) {
            nvmlUtil_t ut;
            if (pUtil(dev, &ut) == 0) {
                snprintf(sname, sizeof(sname), "nv%u/load", i);
                snprintf(label, sizeof(label), "%s Load", gname);
                snprintf(val, sizeof(val), "%u%%", ut.gpu);
                emit_sensor_item(sb, first, sname, "gpu-load", label, val);
            }
        }
        if (pPwr && pPwr(dev, &u) == 0) {
            snprintf(sname, sizeof(sname), "nv%u/power", i);
            snprintf(label, sizeof(label), "%s Power", gname);
            snprintf(val, sizeof(val), "%.1f W", (double)u / 1000.0);
            emit_sensor_item(sb, first, sname, "gpu-power", label, val);
        }
        if (pClk && pClk(dev, 0, &u) == 0) {
            snprintf(sname, sizeof(sname), "nv%u/clk_core", i);
            snprintf(label, sizeof(label), "%s Core Clock", gname);
            snprintf(val, sizeof(val), "%u MHz", u);
            emit_sensor_item(sb, first, sname, "gpu-clock", label, val);
        }
    }
}

/* DXGI Dedicated VRAM + PDH Dedicated Usage & ACPI Thermal Zones (cached query) */
static void emit_dxgi_and_pdh_sensors(StrBuf *sb, int *first) {
    static int dxgi_done = 0;
    static char gpu_name[256] = "";
    static uint64_t total_vram = 0;
    if (!dxgi_done) {
        dxgi_done = 1;
        IDXGIFactory1 *fac = NULL;
        if (SUCCEEDED(CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&fac)) && fac) {
            IDXGIAdapter1 *adp = NULL;
            for (UINT i = 0; fac->lpVtbl->EnumAdapters1(fac, i, &adp) != DXGI_ERROR_NOT_FOUND; i++) {
                DXGI_ADAPTER_DESC1 desc;
                if (SUCCEEDED(adp->lpVtbl->GetDesc1(adp, &desc))) {
                    if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0 && desc.DedicatedVideoMemory > total_vram) {
                        total_vram = (uint64_t)desc.DedicatedVideoMemory;
                        wide_to_utf8(desc.Description, gpu_name, sizeof(gpu_name));
                    }
                }
                adp->lpVtbl->Release(adp);
            }
            fac->lpVtbl->Release(fac);
        }
    }

    static int pdh_done = 0;
    static PDH_HQUERY q = NULL;
    static PDH_HCOUNTER hc_vram = NULL;
    static PDH_HCOUNTER hc_tz = NULL;
    if (!pdh_done) {
        pdh_done = 1;
        if (PdhOpenQueryW(NULL, 0, &q) == ERROR_SUCCESS && q) {
            if (PdhAddEnglishCounterW(q, L"\\GPU Adapter Memory(*)\\Dedicated Usage", 0, &hc_vram) != ERROR_SUCCESS) {
                hc_vram = NULL;
            }
            if (PdhAddEnglishCounterW(q, L"\\Thermal Zone Information(*)\\High Precision Temperature", 0, &hc_tz) != ERROR_SUCCESS) {
                hc_tz = NULL;
            }
        } else {
            q = NULL;
        }
    }

    uint64_t used_vram = 0;
    if (q && PdhCollectQueryData(q) == ERROR_SUCCESS) {
        if (hc_vram) {
            DWORD bsz = 0, icnt = 0;
            PdhGetFormattedCounterArrayW(hc_vram, PDH_FMT_LARGE, &bsz, &icnt, NULL);
            if (bsz > 0) {
                PDH_FMT_COUNTERVALUE_ITEM_W *items = (PDH_FMT_COUNTERVALUE_ITEM_W *)malloc(bsz);
                if (items && PdhGetFormattedCounterArrayW(hc_vram, PDH_FMT_LARGE, &bsz, &icnt, items) == ERROR_SUCCESS) {
                    for (DWORD i = 0; i < icnt; i++) {
                        if (items[i].FmtValue.CStatus == ERROR_SUCCESS && items[i].FmtValue.largeValue > 0) {
                            if ((uint64_t)items[i].FmtValue.largeValue > used_vram) {
                                used_vram = (uint64_t)items[i].FmtValue.largeValue;
                            }
                        }
                    }
                }
                free(items);
            }
        }
        /* ACPI Thermal Zones (if motherboard exposes them) */
        if (hc_tz) {
            DWORD bsz = 0, icnt = 0;
            PdhGetFormattedCounterArrayW(hc_tz, PDH_FMT_DOUBLE, &bsz, &icnt, NULL);
            if (bsz > 0) {
                PDH_FMT_COUNTERVALUE_ITEM_W *items = (PDH_FMT_COUNTERVALUE_ITEM_W *)malloc(bsz);
                if (items && PdhGetFormattedCounterArrayW(hc_tz, PDH_FMT_DOUBLE, &bsz, &icnt, items) == ERROR_SUCCESS) {
                    for (DWORD i = 0; i < icnt; i++) {
                        if (items[i].FmtValue.CStatus == ERROR_SUCCESS && items[i].FmtValue.doubleValue > 2000.0) {
                            double c = (items[i].FmtValue.doubleValue / 10.0) - 273.15;
                            char tzname[128], label[160], val[32];
                            wide_to_utf8(items[i].szName, tzname, sizeof(tzname));
                            snprintf(label, sizeof(label), "ACPI %s", tzname);
                            snprintf(val, sizeof(val), "%.1f °C", c);
                            emit_sensor_item(sb, first, tzname, "thermal", label, val);
                        }
                    }
                }
                free(items);
            }
        }
    }

    if (total_vram > 0) {
        char label[320], val[96];
        snprintf(label, sizeof(label), "%s VRAM", gpu_name[0] ? gpu_name : "GPU");
        double total_gib = (double)total_vram / (1024.0 * 1024.0 * 1024.0);
        if (used_vram > 0) {
            double used_gib = (double)used_vram / (1024.0 * 1024.0 * 1024.0);
            snprintf(val, sizeof(val), "%.1f / %.1f GiB", used_gib, total_gib);
        } else {
            snprintf(val, sizeof(val), "%.1f GiB", total_gib);
        }
        emit_sensor_item(sb, first, "gpu0/vram", "gpu-vram", label, val);
    }
}

/* Optional HWiNFO64 Shared Memory (Global\HWiNFO_SENS_SM2) */
#pragma pack(push, 1)
typedef struct {
    DWORD dwSignature;
    DWORD dwVersion;
    DWORD dwRevision;
    int64_t poll_time;
    DWORD dwOffsetOfSensorSection;
    DWORD dwSizeOfSensorElement;
    DWORD dwNumSensorElements;
    DWORD dwOffsetOfReadingSection;
    DWORD dwSizeOfReadingElement;
    DWORD dwNumReadingElements;
} HwinfoHeader_t;

typedef struct {
    DWORD tReading;
    DWORD dwSensorIndex;
    DWORD dwReadingID;
    char szLabelOrig[128];
    char szLabelUser[128];
    char szUnit[16];
    double Value;
    double ValueMin;
    double ValueMax;
    double ValueAvg;
} HwinfoReading_t;
#pragma pack(pop)

static void emit_hwinfo_shm_sensors(StrBuf *sb, int *first) {
    HANDLE h = OpenFileMappingW(FILE_MAP_READ, FALSE, L"Global\\HWiNFO_SENS_SM2");
    if (!h) h = OpenFileMappingW(FILE_MAP_READ, FALSE, L"Local\\HWiNFO_SENS_SM2");
    if (!h) return;
    const uint8_t *base = (const uint8_t *)MapViewOfFile(h, FILE_MAP_READ, 0, 0, 0);
    if (base) {
        MEMORY_BASIC_INFORMATION mbi;
        if (VirtualQuery(base, &mbi, sizeof(mbi)) && mbi.RegionSize >= sizeof(HwinfoHeader_t)) {
            const HwinfoHeader_t *hdr = (const HwinfoHeader_t *)base;
            if (hdr->dwSignature == 0x53695748u && hdr->dwSizeOfReadingElement >= sizeof(HwinfoReading_t) && hdr->dwNumReadingElements <= 4096) {
                size_t total = (size_t)hdr->dwOffsetOfReadingSection + (size_t)hdr->dwSizeOfReadingElement * (size_t)hdr->dwNumReadingElements;
                if (total <= mbi.RegionSize) {
                    DWORD limit = hdr->dwNumReadingElements;
                    if (limit > 64) limit = 64;
                    for (DWORD i = 0; i < limit; i++) {
                        const HwinfoReading_t *rd = (const HwinfoReading_t *)(base + hdr->dwOffsetOfReadingSection + (size_t)i * hdr->dwSizeOfReadingElement);
                        const char *kind = NULL;
                        if (rd->tReading == 1) kind = "hwinfo-temp";
                        else if (rd->tReading == 2) kind = "hwinfo-volt";
                        else if (rd->tReading == 3) kind = "hwinfo-fan";
                        else if (rd->tReading == 5) kind = "hwinfo-power";
                        else if (rd->tReading == 6) kind = "hwinfo-clock";
                        else if (rd->tReading == 7) kind = "hwinfo-usage";
                        else continue;
                        char lbl[129], unit[17], sname[32], val[64];
                        memcpy(lbl, rd->szLabelUser[0] ? rd->szLabelUser : rd->szLabelOrig, 128);
                        lbl[128] = '\0';
                        memcpy(unit, rd->szUnit, 16);
                        unit[16] = '\0';
                        snprintf(sname, sizeof(sname), "hwinfo/%lu", (unsigned long)i);
                        if (rd->tReading == 3 || rd->tReading == 6) snprintf(val, sizeof(val), "%.0f %s", rd->Value, unit);
                        else snprintf(val, sizeof(val), "%.1f %s", rd->Value, unit);
                        emit_sensor_item(sb, first, sname, kind, lbl, val);
                    }
                }
            }
        }
        UnmapViewOfFile(base);
    }
    CloseHandle(h);
}

static void emit_sensors(StrBuf *sb) {
    sb_str(sb, ",\"sensors\":[");
    int first = 1;
    double cpu_pct = 0.0;
    if (sample_cpu_load_pct(&cpu_pct)) {
        char val[32];
        snprintf(val, sizeof(val), "%.1f%%", cpu_pct);
        emit_sensor_item(sb, &first, "cpu/load", "cpu-load", "CPU Load", val);
    }
    emit_amd_adl_sensors(sb, &first);
    emit_nvml_sensors(sb, &first);
    emit_dxgi_and_pdh_sensors(sb, &first);
    emit_hwinfo_shm_sensors(sb, &first);
    sb_str(sb, "]");
}

static void emit_power(StrBuf *sb) {
    sb_str(sb, ",\"power\":[");
    SYSTEM_POWER_STATUS sps;
    if (GetSystemPowerStatus(&sps)) {
        int first = 1;
        if (sps.ACLineStatus != 255) {
            const char *st = sps.ACLineStatus == 1 ? "Online" : "Offline";
            sb_str(sb, "{\"name\":\"AC\",\"kind\":\"Mains\",\"status\":");
            sb_json_str(sb, st);
            sb_str(sb, ",\"capacity_pct\":\"\"}");
            first = 0;
        }
        if ((sps.BatteryFlag & 128) == 0 && sps.BatteryFlag != 255) {
            if (!first) sb_raw(sb, ",", 1);
            const char *st = "Unknown";
            if (sps.BatteryFlag & 8) st = "Charging";
            else if (sps.ACLineStatus == 0) st = "Discharging";
            else if (sps.BatteryLifePercent == 100) st = "Full";
            char pct[16] = "";
            if (sps.BatteryLifePercent <= 100) {
                snprintf(pct, sizeof(pct), "%u%%", (unsigned)sps.BatteryLifePercent);
            }
            sb_str(sb, "{\"name\":\"BAT0\",\"kind\":\"Battery\",\"status\":");
            sb_json_str(sb, st);
            sb_str(sb, ",\"capacity_pct\":");
            sb_json_str(sb, pct);
            sb_str(sb, "}");
        }
    }
    sb_str(sb, "]");
}

uint64_t bhwinfo_win_probe_json(uint8_t *buf, size_t len) {
    StrBuf sb;
    memset(&sb, 0, sizeof(sb));
    sb_raw(&sb, "{", 1);
    emit_system(&sb);
    emit_cpu(&sb);
    emit_memory(&sb);
    emit_disks(&sb);
    emit_network(&sb);
    emit_pci(&sb);
    emit_usb(&sb);
    emit_sensors(&sb);
    emit_power(&sb);
    sb_raw(&sb, "}", 1);

    uint64_t need = 0;
    if (!sb.oom && sb.data) {
        need = (uint64_t)sb.len;
        if (buf && len >= sb.len) {
            memcpy(buf, sb.data, sb.len);
        }
    }
    free(sb.data);
    return need;
}

uint64_t bhwinfo_win_enable_vt(void) {
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    if (h == INVALID_HANDLE_VALUE || !h) return 0;
    DWORD mode = 0;
    if (!GetConsoleMode(h, &mode)) return 1;
    if (mode & ENABLE_VIRTUAL_TERMINAL_PROCESSING) return 1;
    if (SetConsoleMode(h, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 1;
    return 0;
}

void bhwinfo_win_pause_if_standalone(void) {
    HANDLE h_out = GetStdHandle(STD_OUTPUT_HANDLE);
    HANDLE h_in = GetStdHandle(STD_INPUT_HANDLE);
    if (h_out == INVALID_HANDLE_VALUE || h_in == INVALID_HANDLE_VALUE) return;
    DWORD mode_out = 0, mode_in = 0;
    if (!GetConsoleMode(h_out, &mode_out) || !GetConsoleMode(h_in, &mode_in)) return;
    DWORD pids[2] = {0, 0};
    DWORD count = GetConsoleProcessList(pids, 2);
    if (count == 1) {
        const char *msg = "\r\nPress Enter to exit...";
        DWORD written = 0;
        WriteConsoleA(h_out, msg, (DWORD)strlen(msg), &written, NULL);
        char ch = 0;
        DWORD nread = 0;
        while (ReadConsoleA(h_in, &ch, 1, &nread, NULL) && nread == 1) {
            if (ch == '\r' || ch == '\n') break;
        }
    }
}

void bhwinfo_win_detach_console_if_standalone(void) {
    DWORD pids[2] = {0, 0};
    DWORD count = GetConsoleProcessList(pids, 2);
    if (count == 1) {
        FreeConsole();
    }
}

#else

#include <stddef.h>
#include <stdint.h>

uint64_t bhwinfo_win_probe_json(uint8_t *buf, size_t len) {
    (void)buf;
    (void)len;
    return 0;
}

uint64_t bhwinfo_win_enable_vt(void) {
    return 1;
}

void bhwinfo_win_pause_if_standalone(void) {}

void bhwinfo_win_detach_console_if_standalone(void) {}

#endif
