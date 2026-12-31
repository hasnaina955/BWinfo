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
#include <winternl.h>
#include <winioctl.h>
#include <batclass.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <setupapi.h>
#include <psapi.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <dxgi.h>
#include <intrin.h>
#include <stdint.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <process.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <time.h>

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
        const unsigned char *p = (const unsigned char *)s;
        while (*p) {
            const unsigned char *start = p;
            while (*p >= 0x20 && *p != '"' && *p != '\\') ++p;
            if (p != start) sb_raw(sb, (const char *)start, (size_t)(p - start));
            if (!*p) break;
            unsigned char c = *p++;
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
    LONG rc = RegGetValueW(root, subkey, value, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND, &type, wbuf, &sz);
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

// Keep only aggregate topology from the full scan. Windows numbers heterogeneous
// core classes by relative performance, without assigning marketing names.
typedef struct {
    struct {
        uint64_t bytes;
        unsigned count;
    } caches[5][3];  // Levels 1–4, indexed by CacheUnified/Instruction/Data.
    unsigned classes[256];
} CpuTopology;

static void emit_cpu(StrBuf *sb, CpuTopology *topology) {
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
    // ProcessorNameString can be absent in a guest or a restricted session.
    // CPUID reports the brand as three consecutive 16-byte ASCII chunks.
    if (!model[0] && max_ext >= 0x80000004u) {
        for (uint32_t i = 0; i < 3; ++i) {
            __cpuid(info, (int)(0x80000002u + i));
            memcpy(model + 16 * i, info, 16);
        }
        model[48] = 0;
        trim_inplace(model);
    }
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
            while (len - off >= 2 * sizeof(DWORD)) {
                PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX p = (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)(buf + off);
                if (p->Size < 2 * sizeof(DWORD) || p->Size > len - off) break;
                if (p->Relationship == RelationProcessorPackage) {
                    sockets++;
                } else if (p->Relationship == RelationProcessorCore) {
                    const size_t masks = offsetof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX, Processor.GroupMask);
                    if (p->Size < masks || p->Processor.GroupCount > (p->Size - masks) / sizeof(GROUP_AFFINITY))
                        break;
                    phys_cores++;
                    topology->classes[p->Processor.EfficiencyClass]++;
                    for (WORD g = 0; g < p->Processor.GroupCount; g++) {
                        KAFFINITY m = p->Processor.GroupMask[g].Mask;
                        while (m) { log_threads += (m & 1); m >>= 1; }
                    }
                } else if (p->Relationship == RelationCache) {
                    if (p->Size < offsetof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX, Cache) + sizeof(CACHE_RELATIONSHIP))
                        break;
                    unsigned level = p->Cache.Level, type = (unsigned)p->Cache.Type;
                    if (level > 0 && level < ARRAYSIZE(topology->caches) && type <= CacheData && p->Cache.CacheSize) {
                        topology->caches[level][type].count++;
                        topology->caches[level][type].bytes += p->Cache.CacheSize;
                    }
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

static void emit_memory(StrBuf *sb, const PERFORMANCE_INFORMATION *pi) {
    MEMORYSTATUSEX ms;
    memset(&ms, 0, sizeof(ms));
    ms.dwLength = sizeof(ms);
    if (!GlobalMemoryStatusEx(&ms)) {
        sb_str(sb, ",\"memory\":null");
        return;
    }

    uint64_t total_kb = ms.ullTotalPhys / 1024u;
    uint64_t avail_kb = ms.ullAvailPhys / 1024u;
    uint64_t used_kb = total_kb >= avail_kb ? total_kb - avail_kb : 0;
    uint64_t cached_kb = 0;

    uint64_t swap_total_kb = ms.ullTotalPageFile > ms.ullTotalPhys ? (ms.ullTotalPageFile - ms.ullTotalPhys) / 1024u : 0;
    uint64_t swap_free_kb = ms.ullAvailPageFile > ms.ullAvailPhys ? (ms.ullAvailPageFile - ms.ullAvailPhys) / 1024u : 0;
    if (swap_free_kb > swap_total_kb) swap_free_kb = swap_total_kb;
    uint64_t swap_used_kb = swap_total_kb >= swap_free_kb ? swap_total_kb - swap_free_kb : 0;

    if (pi) cached_kb = ((uint64_t)pi->SystemCache * (uint64_t)pi->PageSize) / 1024u;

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

// Read the standard NVMe SMART/health page for drives discovered in emit_disks.
// Keep health checks off the fast path between polls, even at high UI refresh rates.
typedef struct {
    int present;
    int valid;
    ULONGLONG next_poll;
    uint8_t log[512];
} NvmeHealth;

static NvmeHealth nvme[32];

static void emit_disks(StrBuf *sb) {
    memset(nvme, 0, sizeof(nvme));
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
    for (DWORD idx = 0; idx < ARRAYSIZE(nvme); idx++) {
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
            nvme[idx].present = bt == BusTypeNvme;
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
        // Only adapter metadata is consumed. Skip per-address linked lists.
        rc = GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_SKIP_UNICAST | GAA_FLAG_SKIP_ANYCAST |
                                  GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, NULL, addrs, &buflen);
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

static int has_prev = 0;
static uint64_t prev_idle = 0, prev_kern = 0, prev_user = 0;

// Use time spent enumerating hardware as the first CPU measurement window.
static void prime_cpu_load(void) {
    FILETIME fi, fk, fu;
    if (!has_prev && GetSystemTimes(&fi, &fk, &fu)) {
        prev_idle = ft_to_u64(fi);
        prev_kern = ft_to_u64(fk);
        prev_user = ft_to_u64(fu);
        has_prev = 1;
    }
}

static int sample_cpu_load_pct(double *out_pct) {
    FILETIME fi, fk, fu;
    if (!GetSystemTimes(&fi, &fk, &fu)) {
        has_prev = 0;
        return 0;
    }
    uint64_t idle = ft_to_u64(fi), kern = ft_to_u64(fk), user = ft_to_u64(fu);
    if (!has_prev || idle < prev_idle || kern < prev_kern || user < prev_user) {
        prev_idle = idle; prev_kern = kern; prev_user = user;
        has_prev = 1;
        return 0;
    }
    uint64_t di = idle - prev_idle;
    uint64_t dt = (kern - prev_kern) + (user - prev_user);
    prev_idle = idle; prev_kern = kern; prev_user = user;
    if (!dt || di > dt) return 0;
    *out_pct = (double)(dt - di) / (double)dt * 100.0;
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

// GetPerformanceInfo returns page counts for system-wide commit and kernel
// pools. Commit includes backed virtual memory even when it isn't resident.
static void emit_memory_metrics(StrBuf *sb, int *first, const PERFORMANCE_INFORMATION *pi) {
    if (!pi || !pi->PageSize) return;
    const struct { const char *suffix, *label; SIZE_T pages; } values[] = {
        {"commit", "Committed memory", pi->CommitTotal},
        {"commit-limit", "Commit limit", pi->CommitLimit},
        {"commit-peak", "Peak commit since boot", pi->CommitPeak},
        {"paged-pool", "Kernel paged pool", pi->KernelPaged},
        {"nonpaged-pool", "Kernel nonpaged pool", pi->KernelNonpaged},
    };
    char name[48], kind[48], value[64];
    for (size_t i = 0; i < ARRAYSIZE(values); i++) {
        if (!values[i].pages) continue;
        snprintf(name, sizeof(name), "memory/%s", values[i].suffix);
        snprintf(kind, sizeof(kind), "memory-%s", values[i].suffix);
        snprintf(value, sizeof(value), "%.1f MiB", (double)values[i].pages * (double)pi->PageSize / 1048576.0);
        emit_sensor_item(sb, first, name, kind, values[i].label, value);
    }
    if (pi->CommitTotal && pi->CommitLimit) {
        snprintf(value, sizeof(value), "%.1f%%", 100.0 * (double)pi->CommitTotal / (double)pi->CommitLimit);
        emit_sensor_item(sb, first, "memory/commit-load", "memory-commit-load", "Commit load", value);
    }
}

static void emit_topology(StrBuf *sb, int *first, const CpuTopology *topology) {
    static const char *types[] = { "unified", "instruction", "data" };
    char name[48], label[80], value[96];
    for (unsigned level = 1; level < ARRAYSIZE(topology->caches); level++) {
        for (unsigned type = 0; type < ARRAYSIZE(types); type++) {
            unsigned count = topology->caches[level][type].count;
            if (!count) continue;
            snprintf(name, sizeof(name), "cpu/l%u/%s", level, types[type]);
            snprintf(label, sizeof(label), "L%u %s cache", level, types[type]);
            snprintf(value, sizeof(value), "%llu KiB total across %u instance%s",
                     (unsigned long long)(topology->caches[level][type].bytes / 1024), count, count == 1 ? "" : "s");
            emit_sensor_item(sb, first, name, "cache-info", label, value);
        }
    }
    unsigned classes = 0;
    for (unsigned i = 0; i < ARRAYSIZE(topology->classes); i++) {
        if (topology->classes[i]) classes++;
    }
    if (classes < 2) return;
    for (unsigned i = 0; i < ARRAYSIZE(topology->classes); i++) {
        unsigned count = topology->classes[i];
        if (!count) continue;
        snprintf(name, sizeof(name), "cpu/class%u", i);
        snprintf(label, sizeof(label), "CPU efficiency class %u", i);
        snprintf(value, sizeof(value), "%u physical core%s", count, count == 1 ? "" : "s");
        emit_sensor_item(sb, first, name, "topology-info", label, value);
    }
}

#include "win_sensors.h"
#define STRSAFE_NO_DEPRECATE
#include "win_bundle.h"

// Shared with windows_mask in win_probe.blood. The four high bits request
// rate/health channels for filtered CSV without collecting unrelated devices.
enum WinSections {
    W_SYS = 1, W_CPU = 2, W_MEM = 4, W_DISK = 8, W_NET = 16, W_PCI = 32,
    W_USB = 64, W_SENSORS = 128, W_POWER = 256, W_CPU_RATES = 512,
    W_DISK_RATES = 1024, W_NET_RATES = 2048, W_BATTERY = 4096, W_FULL = 8191
};

// At short intervals PDH's formatted inverse timer drops cores when its
// measured idle delta overshoots wall time. Use the scheduler's own total
// (kernel includes idle) so both deltas are in the same clock domain.
typedef SYSTEM_PROCESSOR_PERFORMANCE_INFORMATION CpuTimes;
typedef NTSTATUS (NTAPI *QuerySystemFn)(SYSTEM_INFORMATION_CLASS, PVOID, ULONG, PULONG);

static int cpu_interval(const CpuTimes *a, const CpuTimes *b, double *value) {
    if (b->KernelTime.QuadPart < a->KernelTime.QuadPart ||
        b->UserTime.QuadPart < a->UserTime.QuadPart ||
        b->IdleTime.QuadPart < a->IdleTime.QuadPart) return 0;
    uint64_t kernel = b->KernelTime.QuadPart - a->KernelTime.QuadPart;
    uint64_t user = b->UserTime.QuadPart - a->UserTime.QuadPart;
    uint64_t idle = b->IdleTime.QuadPart - a->IdleTime.QuadPart;
    if (!(kernel + user) || idle > kernel + user) return 0;
    *value = 100.0 * (double)(kernel + user - idle) / (double)(kernel + user);
    return 1;
}

static ULONG previous_core_size;

static int emit_core_times(StrBuf *sb, int *first) {
    static CpuTimes previous[64];
    // A single group has an unambiguous mapping to PDH's cpu0,N IDs.
    // Larger systems and unrecognized SDK structures use the PDH fallback.
    if (GetActiveProcessorGroupCount() != 1) {
        previous_core_size = 0;
        return 0;
    }
    QuerySystemFn query = (QuerySystemFn)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation");
    CpuTimes times[64];
    ULONG bytes = 0;
    if (!query || query(SystemProcessorPerformanceInformation, times, sizeof(times), &bytes) < 0 ||
        !bytes || bytes > sizeof(times) || bytes != GetActiveProcessorCount(0) * sizeof(CpuTimes)) {
        previous_core_size = 0;
        return 0;
    }
    if (previous_core_size == bytes) {
        for (unsigned i = 0; i < bytes / sizeof(CpuTimes); ++i) {
            double pct;
            if (!cpu_interval(&previous[i], &times[i], &pct)) continue;
            char id[32], label[32], value[32];
            snprintf(id, sizeof(id), "cpu0,%u", i);
            snprintf(label, sizeof(label), "CPU 0,%u", i);
            snprintf(value, sizeof(value), "%.1f%%", pct);
            emit_sensor_item(sb, first, id, "cpu-core-load", label, value);
        }
    }
    memcpy(previous, times, bytes);
    previous_core_size = bytes;
    return 1;
}

// A single cached PDH query feeds all instances, including multi-socket systems.
// Rate counters have no valid reading until two samples have been collected.
typedef struct {
    unsigned section;
    const wchar_t *path;
    const char *kind;
    const char *description;
    const char *unit;
    double divisor;
    int decimals;
    PDH_HCOUNTER handle;
} Metric;

static Metric metrics[] = {
    {W_CPU_RATES, L"\\Processor Information(*)\\% Processor Time", "cpu-core-load", "CPU", "%", 1, 1, NULL},
    // The OS request and the measured clock can diverge on autonomous boost.
    {W_CPU_RATES, L"\\Processor Information(*)\\Processor Frequency", "cpu-clock", "CPU requested clock", " MHz", 1, 1, NULL},
    {W_CPU_RATES, L"\\Processor Information(*)\\Actual Frequency", "cpu-actual-clock", "CPU measured clock", " MHz", 1, 1, NULL},
    {W_CPU_RATES, L"\\Processor Information(*)\\% Processor Utility", "cpu-utility", "CPU utility vs nominal", "%", 1, 2, NULL},
    {W_CPU_RATES, L"\\Processor Information(*)\\% Processor Performance", "cpu-performance", "CPU active performance vs nominal", "%", 1, 2, NULL},
    {W_CPU_RATES, L"\\Processor Information(*)\\Parking Status", "cpu-parked", "CPU parked (1 = yes)", "", 1, 0, NULL},
    {W_CPU_RATES, L"\\Processor Information(*)\\Idle Break Events/sec", "cpu-idle-breaks", "CPU idle wakeups", " /s", 1, 1, NULL},
    {W_CPU_RATES, L"\\Processor Information(*)\\Interrupts/sec", "cpu-interrupt-rate", "CPU interrupts", " /s", 1, 1, NULL},
    {W_CPU_RATES, L"\\Processor Information(*)\\DPCs Queued/sec", "cpu-dpc-rate", "CPU DPCs queued", " /s", 1, 1, NULL},
    {W_CPU_RATES, L"\\Processor Information(*)\\% User Time", "cpu-user", "CPU user time", "%", 1, 1, NULL},
    // Privileged time includes time servicing interrupts and DPCs.
    {W_CPU_RATES, L"\\Processor Information(*)\\% Privileged Time", "cpu-kernel", "CPU kernel time", "%", 1, 1, NULL},
    {W_CPU_RATES, L"\\Processor Information(*)\\% Interrupt Time", "cpu-interrupt", "CPU interrupt time", "%", 1, 2, NULL},
    {W_CPU_RATES, L"\\Processor Information(*)\\% DPC Time", "cpu-dpc", "CPU DPC time", "%", 1, 2, NULL},
    {W_DISK_RATES, L"\\PhysicalDisk(*)\\Disk Read Bytes/sec", "disk-read", "Read", " MiB/s", 1048576, 3, NULL},
    {W_DISK_RATES, L"\\PhysicalDisk(*)\\Disk Write Bytes/sec", "disk-write", "Write", " MiB/s", 1048576, 3, NULL},
    {W_DISK_RATES, L"\\PhysicalDisk(*)\\Current Disk Queue Length", "disk-queue", "Disk queue", "", 1, 1, NULL},
    {W_DISK_RATES, L"\\PhysicalDisk(*)\\Disk Reads/sec", "disk-read-iops", "Disk reads", " IOPS", 1, 1, NULL},
    {W_DISK_RATES, L"\\PhysicalDisk(*)\\Disk Writes/sec", "disk-write-iops", "Disk writes", " IOPS", 1, 1, NULL},
    {W_DISK_RATES, L"\\PhysicalDisk(*)\\Avg. Disk sec/Read", "disk-read-latency", "Mean read latency", " ms", 0.001, 3, NULL},
    {W_DISK_RATES, L"\\PhysicalDisk(*)\\Avg. Disk sec/Write", "disk-write-latency", "Mean write latency", " ms", 0.001, 3, NULL},
    {W_DISK_RATES, L"\\PhysicalDisk(*)\\% Idle Time", "disk-active", "Disk active time", "%", 1, 2, NULL},
    {W_DISK_RATES, L"\\PhysicalDisk(*)\\Avg. Disk Read Queue Length", "disk-read-queue", "Mean outstanding reads", "", 1, 3, NULL},
    {W_DISK_RATES, L"\\PhysicalDisk(*)\\Avg. Disk Write Queue Length", "disk-write-queue", "Mean outstanding writes", "", 1, 3, NULL},
    {W_DISK_RATES, L"\\PhysicalDisk(*)\\Avg. Disk Bytes/Read", "disk-read-size", "Mean read size", " KiB", 1024, 3, NULL},
    {W_DISK_RATES, L"\\PhysicalDisk(*)\\Avg. Disk Bytes/Write", "disk-write-size", "Mean write size", " KiB", 1024, 3, NULL},
    {W_DISK_RATES, L"\\PhysicalDisk(*)\\Split IO/Sec", "disk-splits", "Split disk operations", " /s", 1, 1, NULL},
    {W_NET_RATES, L"\\Network Interface(*)\\Bytes Received/sec", "net-rx", "Receive", " MiB/s", 1048576, 1, NULL},
    {W_NET_RATES, L"\\Network Interface(*)\\Bytes Sent/sec", "net-tx", "Transmit", " MiB/s", 1048576, 1, NULL},
    {W_NET_RATES, L"\\Network Interface(*)\\Packets Received/sec", "net-rx-pps", "Receive rate", " packets/s", 1, 1, NULL},
    {W_NET_RATES, L"\\Network Interface(*)\\Packets Sent/sec", "net-tx-pps", "Transmit rate", " packets/s", 1, 1, NULL},
    {W_NET_RATES, L"\\Network Interface(*)\\Packets Received Errors", "net-rx-errors", "Receive errors", " packets", 1, 0, NULL},
    {W_NET_RATES, L"\\Network Interface(*)\\Packets Outbound Errors", "net-tx-errors", "Transmit errors", " packets", 1, 0, NULL},
    {W_NET_RATES, L"\\Network Interface(*)\\Packets Received Discarded", "net-rx-discards", "Receive discards", " packets", 1, 0, NULL},
    {W_NET_RATES, L"\\Network Interface(*)\\Packets Outbound Discarded", "net-tx-discards", "Transmit discards", " packets", 1, 0, NULL},
    {W_SENSORS, L"\\Memory\\Pages Input/sec", "memory-pages-in", "Pages read from disk", " pages/s", 1, 1, NULL},
    {W_SENSORS, L"\\Memory\\Pages Output/sec", "memory-pages-out", "Pages written to disk", " pages/s", 1, 1, NULL},
    {W_SENSORS, L"\\Memory\\Page Faults/sec", "memory-page-faults", "Page faults (soft and hard)", " faults/s", 1, 1, NULL},
    {W_SENSORS, L"\\Memory\\Page Reads/sec", "memory-page-reads", "Page read operations", " /s", 1, 1, NULL},
    {W_SENSORS, L"\\Memory\\Page Writes/sec", "memory-page-writes", "Page write operations", " /s", 1, 1, NULL},
    {W_SENSORS, L"\\Memory\\Modified Page List Bytes", "memory-modified", "Modified pages", " MiB", 1048576, 2, NULL},
    {W_SENSORS, L"\\Memory\\Free & Zero Page List Bytes", "memory-free-zero", "Free and zeroed pages", " MiB", 1048576, 2, NULL},
    {W_SENSORS, L"\\Memory\\Standby Cache Reserve Bytes", "memory-standby-reserve", "Standby cache (reserve)", " MiB", 1048576, 2, NULL},
    {W_SENSORS, L"\\Memory\\Standby Cache Normal Priority Bytes", "memory-standby-normal", "Standby cache (normal)", " MiB", 1048576, 2, NULL},
    {W_SENSORS, L"\\Memory\\Standby Cache Core Bytes", "memory-standby-core", "Standby cache (core)", " MiB", 1048576, 2, NULL},
    {W_SENSORS, L"\\Memory\\System Driver Resident Bytes", "memory-drivers", "Resident system drivers", " MiB", 1048576, 2, NULL},
};

// PDH writes the names and values into caller-owned memory. Consume all
// entries before reading the next counter. Only the joined sampler uses it.
static PDH_FMT_COUNTERVALUE_ITEM_W *pdh_items;
static DWORD pdh_capacity;

typedef PDH_STATUS (WINAPI *ReadCounterFn)(PDH_HCOUNTER, DWORD, DWORD *, DWORD *, PDH_FMT_COUNTERVALUE_ITEM_W *);

static PDH_FMT_COUNTERVALUE_ITEM_W *read_counter_array(ReadCounterFn read_array, PDH_HCOUNTER counter,
                                                        DWORD format, DWORD *count) {
    *count = 0;
    DWORD bytes = pdh_capacity;
    PDH_STATUS status = read_array(counter, format, &bytes, count, pdh_items);
    if (status == ERROR_SUCCESS) return pdh_items;
    if (status != (PDH_STATUS)PDH_MORE_DATA) return NULL;
    // A too-small nonzero buffer need not report the required size. Measure
    // again only when the instance set has outgrown the shared buffer.
    if (pdh_capacity) {
        bytes = 0;
        if (read_array(counter, format, &bytes, count, NULL) != (PDH_STATUS)PDH_MORE_DATA)
            return NULL;
    }
    if (!bytes || bytes > 4 * 1024 * 1024) return NULL;
    if (bytes > pdh_capacity) {
        DWORD capacity = bytes < 4096 ? 4096 : bytes;
        PDH_FMT_COUNTERVALUE_ITEM_W *items = realloc(pdh_items, capacity);
        if (!items) return NULL;
        pdh_items = items;
        pdh_capacity = capacity;
    }
    bytes = pdh_capacity;
    return read_array(counter, format, &bytes, count, pdh_items) == ERROR_SUCCESS
        ? pdh_items : NULL;
}

static PDH_FMT_COUNTERVALUE_ITEM_W *read_counter_items(PDH_HCOUNTER counter, DWORD format, DWORD *count) {
    return read_counter_array(PdhGetFormattedCounterArrayW, counter, format, count);
}

// Parse only group,logical-processor. These ASCII identifiers are used on
// every per-CPU counter, so avoid a Windows UTF-8 conversion for each row.
static int cpu_instance(const wchar_t *src, char id[16]) {
    unsigned n = 0, start = 0;
    for (unsigned part = 0; part < 2; ++part) {
        while (src[n] >= L'0' && src[n] <= L'9') {
            if (n - start >= 5) return 0;
            id[n] = (char)src[n];
            n++;
        }
        if (n == start) return 0;
        if (!part) {
            if (src[n] != L',') return 0;
            id[n++] = ',';
            start = n;
        }
    }
    id[n] = 0;
    return src[n] == 0;
}

static void emit_metric_value(StrBuf *sb, int *first, const Metric *metric, const wchar_t *source,
                              const PDH_FMT_COUNTERVALUE *reading) {
    if (reading->CStatus != PDH_CSTATUS_VALID_DATA && reading->CStatus != PDH_CSTATUS_NEW_DATA) return;
    double raw = reading->doubleValue;
    if (!isfinite(raw) || raw < 0) return;
    // Average timers and sizes have no denominator on an idle drive.
    if (!raw && (!strcmp(metric->unit, " ms") || !strcmp(metric->unit, " KiB")
                 || !strcmp(metric->unit, " MHz") || !strcmp(metric->kind, "cpu-performance"))) return;
    if (!strcmp(metric->kind, "cpu-parked") && raw != 0 && raw != 1) return;
    if (!strcmp(metric->kind, "disk-active")) {
        // % Disk Time can exceed 100 with concurrent I/O. Use the time
        // during which at least one request was outstanding instead.
        if (raw > 100) return;
        raw = 100.0 - raw;
    }
    char instance[512], name[544], label[544], value[64];
    if (metric->section == W_SENSORS) {
        snprintf(name, sizeof(name), "memory/%s", metric->kind + strlen("memory-"));
        snprintf(label, sizeof(label), "%s", metric->description);
    } else if (metric->section == W_CPU_RATES) {
        if (!source || !cpu_instance(source, instance)) return;
        snprintf(name, sizeof(name), "cpu%s", instance);
        snprintf(label, sizeof(label), "%s %s", metric->description, instance);
    } else {
        if (!source || wcsstr(source, L"_Total")) return;
        wide_to_utf8(source, instance, sizeof(instance));
        if (!instance[0]) return;
        if (metric->section == W_DISK_RATES) {
            char *end;
            if (instance[0] < '0' || instance[0] > '9') return;
            unsigned long disk = strtoul(instance, &end, 10);
            if ((*end && *end != ' ') || disk == MAXDWORD) return;
            snprintf(name, sizeof(name), "PhysicalDrive%lu", disk);
        } else {
            snprintf(name, sizeof(name), "%s/%s", metric->kind, instance);
        }
        snprintf(label, sizeof(label), "%s %s", metric->description, instance);
    }
    int n = snprintf(value, sizeof(value), "%.*f%s", metric->decimals, raw / metric->divisor, metric->unit);
    if (n > 0 && (size_t)n < sizeof(value)) emit_sensor_item(sb, first, name, metric->kind, label, value);
}

static DWORD counter_format(const Metric *metric) {
    DWORD format = PDH_FMT_DOUBLE | PDH_FMT_NOSCALE;
    // Utility and performance are relative to nominal speed, including boost.
    if (strcmp(metric->unit, "%") || !strcmp(metric->kind, "cpu-utility") ||
        !strcmp(metric->kind, "cpu-performance") || !strcmp(metric->kind, "disk-active"))
        format |= PDH_FMT_NOCAP100;
    return format;
}

static void emit_metric(StrBuf *sb, int *first, const Metric *metric) {
    if (!metric->handle) return;
    DWORD format = counter_format(metric);
    if (metric->section == W_SENSORS) {
        PDH_FMT_COUNTERVALUE reading;
        if (PdhGetFormattedCounterValue(metric->handle, format, NULL, &reading) == ERROR_SUCCESS)
            emit_metric_value(sb, first, metric, NULL, &reading);
        return;
    }
    DWORD count;
    PDH_FMT_COUNTERVALUE_ITEM_W *items = read_counter_items(metric->handle, format, &count);
    if (!items) return;
    for (DWORD i = 0; i < count; i++)
        emit_metric_value(sb, first, metric, items[i].szName, &items[i].FmtValue);
}

static int read_nvme_health(DWORD index, uint8_t log[512]) {
    wchar_t path[64];
    swprintf(path, 64, L"\\\\.\\PhysicalDrive%lu", (unsigned long)index);
    HANDLE drive = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (drive == INVALID_HANDLE_VALUE) return 0;
    struct {
        STORAGE_PROTOCOL_DATA_DESCRIPTOR descriptor;
        uint8_t page[512];
    } response = {0};
    STORAGE_PROPERTY_QUERY *query = (STORAGE_PROPERTY_QUERY *)&response;
    query->PropertyId = StorageDeviceProtocolSpecificProperty;
    query->QueryType = PropertyStandardQuery;
    STORAGE_PROTOCOL_SPECIFIC_DATA *p = &response.descriptor.ProtocolSpecificData;
    p->ProtocolType = ProtocolTypeNvme;
    p->DataType = NVMeDataTypeLogPage;
    p->ProtocolDataRequestValue = 2;
    p->ProtocolDataOffset = sizeof(*p);
    p->ProtocolDataLength = sizeof(response.page);
    DWORD bytes = 0;
    BOOL ok = DeviceIoControl(drive, IOCTL_STORAGE_QUERY_PROPERTY, &response, sizeof(response),
                               &response, sizeof(response), &bytes, NULL);
    CloseHandle(drive);
    if (!ok || bytes < sizeof(response) || response.descriptor.Version != sizeof(response.descriptor) ||
        response.descriptor.Size < sizeof(response.descriptor) || p->ProtocolDataOffset != sizeof(*p) ||
        p->ProtocolDataLength < sizeof(response.page)) return 0;
    // Some USB/RAID bridges succeed with a dummy page of zeroes or all ones.
    unsigned different = 0;
    for (size_t i = 1; i < sizeof(response.page); i++) different |= response.page[0] ^ response.page[i];
    if (!different) return 0;
    memcpy(log, response.page, sizeof(response.page));
    return 1;
}

static void emit_nvme_lifetime(StrBuf *sb, int *first, const char *drive, const uint8_t page[512]) {
    // NVMe SMART / Health Information log page 02h. These fields are unsigned
    // 128-bit little-endian values. Refuse an out-of-range high word instead
    // of wrapping it into a plausible 64-bit lifetime counter.
    static const struct {
        unsigned offset;
        const char *kind;
        const char *label;
        const char *unit;
    } counters[] = {
        { 32, "disk-total-read", "host reads", "TB" },
        { 48, "disk-total-written", "host writes", "TB" },
        { 64, "disk-read-commands", "host read commands", "commands" },
        { 80, "disk-write-commands", "host write commands", "commands" },
        { 96, "disk-busy-time", "controller busy", "min" },
        { 112, "disk-power-cycles", "power cycles", "cycles" },
        { 128, "disk-power-hours", "power on", "h" },
        { 144, "disk-unsafe-shutdowns", "unsafe shutdowns", "events" },
        { 160, "disk-media-errors", "media errors", "errors" },
        { 176, "disk-error-entries", "error log entries", "entries" },
    };
    char name[64], label[96], value[64];
    for (size_t i = 0; i < ARRAYSIZE(counters); i++) {
        uint64_t low = 0, high = 0;
        memcpy(&low, page + counters[i].offset, sizeof(low));
        memcpy(&high, page + counters[i].offset + 8, sizeof(high));
        if (high != 0) continue;
        if (counters[i].offset == 32 || counters[i].offset == 48) {
            // Each unit is 1,000 x 512 bytes. Zero means not reported.
            if (!low) continue;
            snprintf(value, sizeof(value), "%.3f TB", (double)low * 512000.0 / 1.0e12);
        } else {
            snprintf(value, sizeof(value), "%llu %s", (unsigned long long)low, counters[i].unit);
        }
        snprintf(label, sizeof(label), "%s %s", drive, counters[i].label);
        emit_sensor_item(sb, first, drive, counters[i].kind, label, value);
    }
    if (page[4] <= 100) {
        snprintf(label, sizeof(label), "%s spare threshold", drive);
        snprintf(value, sizeof(value), "%u%%", (unsigned)page[4]);
        emit_sensor_item(sb, first, drive, "disk-spare-threshold", label, value);
    }
    // Zero may mean the controller has no configured thermal threshold.
    for (unsigned i = 0; i < 2; i++) {
        uint32_t minutes;
        memcpy(&minutes, page + 192 + i * 4, sizeof(minutes));
        if (!minutes) continue;
        snprintf(label, sizeof(label), "%s time at %s temperature", drive, i ? "critical" : "warning");
        snprintf(value, sizeof(value), "%lu min", (unsigned long)minutes);
        emit_sensor_item(sb, first, drive, i ? "disk-critical-time" : "disk-warning-time", label, value);
    }
    // Optional temperature sensors 1–8 are integer kelvin, zero if unsupported.
    for (unsigned i = 0; i < 8; i++) {
        unsigned offset = 200 + i * 2;
        unsigned kelvin = page[offset] | ((unsigned)page[offset + 1] << 8);
        if (!kelvin || kelvin == 65535) continue;
        snprintf(name, sizeof(name), "%s/temp%u", drive, i + 1);
        snprintf(label, sizeof(label), "%s sensor %u", drive, i + 1);
        snprintf(value, sizeof(value), "%.1f °C", (double)kelvin - 273.15);
        emit_sensor_item(sb, first, name, "disk-temp", label, value);
    }
    // NVMe 1.4 SMART / Health log bytes 216-231. The two host-controlled
    // thermal management levels have independent transition counts and times.
    // Zero is also how controllers report an unsupported feature.
    for (unsigned i = 0; i < 4; i++) {
        uint32_t total;
        memcpy(&total, page + 216 + i * 4, sizeof(total));
        if (!total) continue;
        unsigned level = 1 + (i & 1);
        snprintf(name, sizeof(name), "%s/tmt%u", drive, level);
        snprintf(label, sizeof(label), "%s thermal management %u %s", drive, level, i < 2 ? "transitions" : "time");
        snprintf(value, sizeof(value), "%lu %s", (unsigned long)total, i < 2 ? "events" : "s");
        emit_sensor_item(sb, first, name, i < 2 ? "disk-tmt-transitions" : "disk-tmt-time", label, value);
    }
}

static void emit_drive_health(StrBuf *sb, int *first) {
    ULONGLONG now = GetTickCount64();
    for (DWORD i = 0; i < ARRAYSIZE(nvme); i++) {
        NvmeHealth *drive = &nvme[i];
        if (!drive->present) continue;
        if (now >= drive->next_poll) {
            drive->valid = read_nvme_health(i, drive->log);
            drive->next_poll = now + 30000;
        }
        if (!drive->valid) continue;
        const uint8_t *page = drive->log;
        char name[48], label[96], value[64];
        snprintf(name, sizeof(name), "PhysicalDrive%lu", (unsigned long)i);
        unsigned kelvin = page[1] | ((unsigned)page[2] << 8);
        if (kelvin > 0 && kelvin != 65535) {
            snprintf(value, sizeof(value), "%.1f °C", (double)kelvin - 273.15);
            snprintf(label, sizeof(label), "%s composite", name);
            emit_sensor_item(sb, first, name, "disk-temp", label, value);
        }
        snprintf(label, sizeof(label), "%s endurance used", name);
        snprintf(value, sizeof(value), "%u%%", (unsigned)page[5]);
        emit_sensor_item(sb, first, name, "disk-wear", label, value);
        if (page[3] <= 100) {
            snprintf(label, sizeof(label), "%s available spare", name);
            snprintf(value, sizeof(value), "%u%%", (unsigned)page[3]);
            emit_sensor_item(sb, first, name, "disk-spare", label, value);
        }
        snprintf(label, sizeof(label), "%s SMART warning flags", name);
        snprintf(value, sizeof(value), "%u", (unsigned)page[0]);
        emit_sensor_item(sb, first, name, "disk-warning", label, value);
        emit_nvme_lifetime(sb, first, name, page);
    }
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
// AMD ADL SDK, ADLODNPerformanceStatus. No configuration or logging session
// is required for this read-only snapshot. Clocks are in 10 kHz, voltage in mV.
typedef struct {
    int core, memory, dcef, gfx, uvd, vce, activity;
    int core_level, memory_level, dcef_level, gfx_level, uvd_level, vce_level;
    int bus_speed, lanes, max_lanes, vddc, vddci;
} AdlStatus;
typedef int (*ADL2_ODN_Status_Fn)(void *, int, AdlStatus *);

static void *adl_malloc(int sz) {
    return malloc((size_t)(sz > 0 ? sz : 1));
}

typedef struct {
    int index;
    int no_status;
    char name[256];
} AdlGpu;

// The inventory producer owns the drivers until join_inventory(). Thereafter
// only the sampling thread can refresh the topology, read sensors or stop.
static struct {
    HMODULE module;
    int attempted;
    void *ctx;
    int (*destroy)(void *);
    ADL2_Adapter_Num_Fn pNum;
    ADL2_Adapter_Info_Fn pInfo;
    ADL2_OD5_Temp_Fn pTemp;
    ADL2_OD5_Fan_Fn pFan;
    ADL2_OD5_Act_Fn pAct;
    ADL2_ODN_Status_Fn pStatus;
    ADL2_OD6_Pwr_Fn pPwr;
    int adapter_count;
    int gpu_count;
    AdlGpu gpus[32];
    ULONGLONG refresh_at;
} adl;

static void start_adl(void) {
    adl.attempted = 1;
    HMODULE mod = adl.module = LoadLibraryW(L"atiadlxx.dll");
    if (!mod) return;
    ADL2_Main_Control_Create_Fn create = (ADL2_Main_Control_Create_Fn)GetProcAddress(mod, "ADL2_Main_Control_Create");
    adl.destroy = (int (*)(void *))GetProcAddress(mod, "ADL2_Main_Control_Destroy");
    adl.pNum = (ADL2_Adapter_Num_Fn)GetProcAddress(mod, "ADL2_Adapter_NumberOfAdapters_Get");
    adl.pInfo = (ADL2_Adapter_Info_Fn)GetProcAddress(mod, "ADL2_Adapter_AdapterInfo_Get");
    adl.pTemp = (ADL2_OD5_Temp_Fn)GetProcAddress(mod, "ADL2_Overdrive5_Temperature_Get");
    adl.pFan = (ADL2_OD5_Fan_Fn)GetProcAddress(mod, "ADL2_Overdrive5_FanSpeed_Get");
    adl.pAct = (ADL2_OD5_Act_Fn)GetProcAddress(mod, "ADL2_Overdrive5_CurrentActivity_Get");
    adl.pStatus = (ADL2_ODN_Status_Fn)GetProcAddress(mod, "ADL2_OverdriveN_PerformanceStatus_Get");
    adl.pPwr = (ADL2_OD6_Pwr_Fn)GetProcAddress(mod, "ADL2_Overdrive6_CurrentPower_Get");
    if (create && adl.destroy && adl.pNum && adl.pInfo && create(adl_malloc, 1, &adl.ctx) != 0)
        adl.ctx = NULL;
}

static void refresh_adl(int live, ULONGLONG now) {
    int count = 0;
    if (adl.pNum(adl.ctx, &count) != 0 || count <= 0 || count > 128) {
        adl.gpu_count = 0;
        return;
    }
    // Adapter names and bus mapping are inventory. Recheck same-size changes
    // periodically and always on rescan. Never retain a failed discovery.
    if (live && adl.gpu_count && count == adl.adapter_count && now < adl.refresh_at) return;
    adl.gpu_count = 0;
    ADLAdapterInfo_t *arr = calloc((size_t)count, sizeof(*arr));
    if (!arr) return;
    if (adl.pInfo(adl.ctx, arr, count * (int)sizeof(*arr)) == 0) {
        int seen_bus[ARRAYSIZE(adl.gpus)];
        for (int i = 0; i < count && adl.gpu_count < (int)ARRAYSIZE(adl.gpus); i++) {
            if (!arr[i].iPresent) continue;
            int j = 0;
            while (j < adl.gpu_count && seen_bus[j] != arr[i].iBusNumber) ++j;
            if (j != adl.gpu_count) continue;
            seen_bus[j] = arr[i].iBusNumber;
            AdlGpu *gpu = &adl.gpus[j];
            gpu->index = arr[i].iAdapterIndex;
            gpu->no_status = 0;
            memcpy(gpu->name, arr[i].strAdapterName, sizeof(gpu->name) - 1);
            gpu->name[sizeof(gpu->name) - 1] = 0;
            trim_inplace(gpu->name);
            if (!gpu->name[0]) snprintf(gpu->name, sizeof(gpu->name), "AMD GPU %d", j);
            adl.gpu_count++;
        }
        adl.adapter_count = count;
        adl.refresh_at = now + 15000;
    }
    free(arr);
}

static int read_adl_activity(AdlGpu *gpu, AdlStatus *out) {
    AdlStatus status = {0};
    status.activity = status.core_level = status.memory_level = -1;
    if (adl.pStatus && !gpu->no_status) {
        if (adl.pStatus(adl.ctx, gpu->index, &status) == 0 &&
            (status.core > 0 || status.memory > 0)) {
            *out = status;
            return 1;
        }
        // Some drivers export the ODN symbol for cards without support.
        // Retry on adapter rediscovery, never replay the previous sample.
        gpu->no_status = 1;
    }
    ADLPMAct_t old = {0};
    old.iSize = sizeof(old);
    old.iActivityPercent = old.iCurrentPerformanceLevel = -1;
    if (!adl.pAct || adl.pAct(adl.ctx, gpu->index, &old) != 0) return 0;
    memset(out, 0, sizeof(*out));
    out->activity = old.iActivityPercent;
    out->core = old.iEngineClock;
    out->memory = old.iMemoryClock;
    out->vddc = old.iVddc;
    out->core_level = old.iCurrentPerformanceLevel;
    out->memory_level = -1;
    out->lanes = old.iCurrentBusLanes;
    out->max_lanes = old.iMaximumBusLanes;
    return 1;
}

static void emit_adl_activity(StrBuf *sb, int *first, int gpu, const char *model, const AdlStatus *a) {
    const struct { const char *id, *kind, *label, *format; int raw, min, max, divisor; } fields[] = {
        {"load", "gpu-load", "Load", "%.0f%%", a->activity, 0, 100, 1},
        {"clk_core", "gpu-clock", "Core Clock", "%.2f MHz", a->core, 1, 1000000, 100},
        {"clk_mem", "gpu-clock", "Memory Clock", "%.2f MHz", a->memory, 1, 1000000, 100},
        {"clk_dcef", "gpu-clock", "Display controller clock", "%.2f MHz", a->dcef, 1, 1000000, 100},
        {"clk_uvd", "gpu-clock", "Video decode clock", "%.2f MHz", a->uvd, 1, 1000000, 100},
        {"clk_vce", "gpu-clock", "Video encode clock", "%.2f MHz", a->vce, 1, 1000000, 100},
        {"vddc", "gpu-volt", "Voltage", "%.3f V", a->vddc, 1, 3000, 1000},
        {"vddci", "gpu-volt", "Memory controller voltage", "%.3f V", a->vddci, 1, 3000, 1000},
        {"core_level", "gpu-perf-level", "Core performance level", "%.0f", a->core_level, a->core > 0 ? 0 : 1, 31, 1},
        {"mem_level", "gpu-perf-level", "Memory performance level", "%.0f", a->memory_level, a->memory > 0 ? 0 : 1, 31, 1},
    };
    char name[64], label[320], value[64];
    for (size_t i = 0; i < ARRAYSIZE(fields); i++) {
        if (fields[i].raw < fields[i].min || fields[i].raw > fields[i].max) continue;
        snprintf(name, sizeof(name), "gpu%d/%s", gpu, fields[i].id);
        snprintf(label, sizeof(label), "%s %s", model, fields[i].label);
        snprintf(value, sizeof(value), fields[i].format, (double)fields[i].raw / fields[i].divisor);
        emit_sensor_item(sb, first, name, fields[i].kind, label, value);
    }
    if (a->lanes > 0 && a->lanes <= 32 && (a->max_lanes <= 0 || a->lanes <= a->max_lanes)) {
        snprintf(name, sizeof(name), "gpu%d/pcie", gpu);
        snprintf(label, sizeof(label), "%s PCIe link width", model);
        if (a->max_lanes >= a->lanes && a->max_lanes <= 32)
            snprintf(value, sizeof(value), "%d / %d lanes", a->lanes, a->max_lanes);
        else snprintf(value, sizeof(value), "%d lanes", a->lanes);
        emit_sensor_item(sb, first, name, "gpu-pcie-width", label, value);
    }
}

static void emit_amd_adl_sensors(StrBuf *sb, int *first, int live) {
    if (!adl.attempted) start_adl();
    if (!adl.ctx) return;
    refresh_adl(live, GetTickCount64());
    for (int gpu_num = 0; gpu_num < adl.gpu_count; gpu_num++) {
        int idx = adl.gpus[gpu_num].index;
        const char *gname = adl.gpus[gpu_num].name;
        char sname[64], label[320], val[64];
        if (adl.pTemp) {
            ADLTemp_t t;
            memset(&t, 0, sizeof(t));
            t.iSize = sizeof(t);
            if (adl.pTemp(adl.ctx, idx, 0, &t) == 0 && t.iTemperature > 0 && t.iTemperature <= 200000) {
                snprintf(sname, sizeof(sname), "gpu%d/temp", gpu_num);
                snprintf(label, sizeof(label), "%s Temp", gname);
                snprintf(val, sizeof(val), "%.1f °C", (double)t.iTemperature / 1000.0);
                emit_sensor_item(sb, first, sname, "gpu-temp", label, val);
            }
        }
        if (adl.pFan) {
            ADLFan_t fpct, frpm;
            memset(&fpct, 0, sizeof(fpct)); fpct.iSize = sizeof(fpct); fpct.iSpeedType = 1;
            memset(&frpm, 0, sizeof(frpm)); frpm.iSize = sizeof(frpm); frpm.iSpeedType = 2;
            fpct.iFanSpeed = frpm.iFanSpeed = -1;
            int ok_p = adl.pFan(adl.ctx, idx, 0, &fpct) == 0 && fpct.iFanSpeed >= 0 && fpct.iFanSpeed <= 100;
            int ok_r = adl.pFan(adl.ctx, idx, 0, &frpm) == 0 && frpm.iFanSpeed >= 0 && frpm.iFanSpeed < 65535;
            if (ok_p || ok_r) {
                snprintf(sname, sizeof(sname), "gpu%d/fan", gpu_num);
                snprintf(label, sizeof(label), "%s Fan", gname);
                if (ok_r && ok_p) snprintf(val, sizeof(val), "%d RPM (%d%%)", frpm.iFanSpeed, fpct.iFanSpeed);
                else if (ok_r) snprintf(val, sizeof(val), "%d RPM", frpm.iFanSpeed);
                else snprintf(val, sizeof(val), "%d%%", fpct.iFanSpeed);
                emit_sensor_item(sb, first, sname, "gpu-fan", label, val);
            }
        }
        AdlStatus activity;
        if (read_adl_activity(&adl.gpus[gpu_num], &activity))
            emit_adl_activity(sb, first, gpu_num, gname, &activity);
        if (adl.pPwr) {
            int raw = 0;
            if (adl.pPwr(adl.ctx, idx, 0, &raw) == 0 && raw >= 0) {
                snprintf(sname, sizeof(sname), "gpu%d/power", gpu_num);
                snprintf(label, sizeof(label), "%s Power", gname);
                snprintf(val, sizeof(val), "%.3f W", (double)raw / 256.0);
                emit_sensor_item(sb, first, sname, "gpu-power", label, val);
            }
        }
    }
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

static struct {
    HMODULE module;
    int (*shutdown)(void);
    int init_done;
    int ready;
    nvmlCount_Fn pCount;
    nvmlHandle_Fn pHandle;
    nvmlName_Fn pName;
    nvmlTemp_Fn pTemp;
    nvmlFan_Fn pFan;
    nvmlPwr_Fn pPwr;
    nvmlClk_Fn pClk;
    nvmlUtil_Fn pUtil;
} nvml;

static void start_nvml(void) {
    nvml.init_done = 1;
    HMODULE mod = nvml.module = LoadLibraryW(L"nvml.dll");
    if (!mod) return;
    nvml.shutdown = (int (*)(void))GetProcAddress(mod, "nvmlShutdown");
    nvmlInit_Fn pInit = (nvmlInit_Fn)GetProcAddress(mod, "nvmlInit_v2");
    nvml.pCount = (nvmlCount_Fn)GetProcAddress(mod, "nvmlDeviceGetCount_v2");
    nvml.pHandle = (nvmlHandle_Fn)GetProcAddress(mod, "nvmlDeviceGetHandleByIndex_v2");
    nvml.pName = (nvmlName_Fn)GetProcAddress(mod, "nvmlDeviceGetName");
    nvml.pTemp = (nvmlTemp_Fn)GetProcAddress(mod, "nvmlDeviceGetTemperature");
    nvml.pFan = (nvmlFan_Fn)GetProcAddress(mod, "nvmlDeviceGetFanSpeed");
    nvml.pPwr = (nvmlPwr_Fn)GetProcAddress(mod, "nvmlDeviceGetPowerUsage");
    nvml.pClk = (nvmlClk_Fn)GetProcAddress(mod, "nvmlDeviceGetClockInfo");
    nvml.pUtil = (nvmlUtil_Fn)GetProcAddress(mod, "nvmlDeviceGetUtilizationRates");
    if (pInit && nvml.shutdown && nvml.pCount && nvml.pHandle && pInit() == 0) nvml.ready = 1;
}

static void stop_gpu_drivers(void) {
    if (adl.ctx) adl.destroy(adl.ctx);
    if (adl.module) FreeLibrary(adl.module);
    memset(&adl, 0, sizeof(adl));
    if (nvml.ready) nvml.shutdown();
    if (nvml.module) FreeLibrary(nvml.module);
    memset(&nvml, 0, sizeof(nvml));
}

static void emit_nvml_sensors(StrBuf *sb, int *first) {
    if (!nvml.init_done) start_nvml();
    if (!nvml.ready) return;
    unsigned int n = 0;
    if (nvml.pCount(&n) != 0 || n == 0 || n > 16) return;
    for (unsigned int i = 0; i < n; i++) {
        void *dev = NULL;
        if (nvml.pHandle(i, &dev) != 0 || !dev) continue;
        char gname[128] = "NVIDIA GPU";
        if (nvml.pName) nvml.pName(dev, gname, sizeof(gname));
        char sname[64], label[192], val[64];
        unsigned int u = 0;
        if (nvml.pTemp && nvml.pTemp(dev, 0, &u) == 0) {
            snprintf(sname, sizeof(sname), "nv%u/temp", i);
            snprintf(label, sizeof(label), "%s Temp", gname);
            snprintf(val, sizeof(val), "%u.0 °C", u);
            emit_sensor_item(sb, first, sname, "gpu-temp", label, val);
        }
        if (nvml.pFan && nvml.pFan(dev, &u) == 0) {
            snprintf(sname, sizeof(sname), "nv%u/fan", i);
            snprintf(label, sizeof(label), "%s Fan", gname);
            snprintf(val, sizeof(val), "%u%%", u);
            emit_sensor_item(sb, first, sname, "gpu-fan", label, val);
        }
        if (nvml.pUtil) {
            nvmlUtil_t ut;
            if (nvml.pUtil(dev, &ut) == 0) {
                snprintf(sname, sizeof(sname), "nv%u/load", i);
                snprintf(label, sizeof(label), "%s Load", gname);
                snprintf(val, sizeof(val), "%u%%", ut.gpu);
                emit_sensor_item(sb, first, sname, "gpu-load", label, val);
                snprintf(sname, sizeof(sname), "nv%u/memory_load", i);
                snprintf(label, sizeof(label), "%s Memory controller", gname);
                snprintf(val, sizeof(val), "%u%%", ut.memory);
                emit_sensor_item(sb, first, sname, "gpu-memory-load", label, val);
            }
        }
        if (nvml.pPwr && nvml.pPwr(dev, &u) == 0) {
            snprintf(sname, sizeof(sname), "nv%u/power", i);
            snprintf(label, sizeof(label), "%s Power", gname);
            snprintf(val, sizeof(val), "%.1f W", (double)u / 1000.0);
            emit_sensor_item(sb, first, sname, "gpu-power", label, val);
        }
        if (nvml.pClk && nvml.pClk(dev, 0, &u) == 0) {
            snprintf(sname, sizeof(sname), "nv%u/clk_core", i);
            snprintf(label, sizeof(label), "%s Core Clock", gname);
            snprintf(val, sizeof(val), "%u MHz", u);
            emit_sensor_item(sb, first, sname, "gpu-clock", label, val);
        }
        if (nvml.pClk && nvml.pClk(dev, 2, &u) == 0) { // NVML_CLOCK_MEM
            snprintf(sname, sizeof(sname), "nv%u/clk_mem", i);
            snprintf(label, sizeof(label), "%s Memory Clock", gname);
            snprintf(val, sizeof(val), "%u MHz", u);
            emit_sensor_item(sb, first, sname, "gpu-clock", label, val);
        }
    }
}

/* DXGI + PDH adapter memory and ACPI Thermal Zones (cached query) */
typedef struct {
    LUID luid;
    uint64_t dedicated;
    char description[512];
} GpuAdapter;

enum { GPU_DEDICATED, GPU_SHARED, GPU_COMMITTED, GPU_MEMORY_KINDS };
static const struct {
    const wchar_t *path;
    const char *suffix, *kind, *label;
} gpu_counters[GPU_MEMORY_KINDS] = {
    {L"\\GPU Adapter Memory(*)\\Dedicated Usage", "vram", "gpu-vram", "VRAM"},
    {L"\\GPU Adapter Memory(*)\\Shared Usage", "shared", "gpu-shared", "shared memory"},
    {L"\\GPU Adapter Memory(*)\\Total Committed", "committed", "gpu-committed", "committed memory"},
};

// Match both halves of the adapter LUID. Shared and committed memory
// are independent of discrete VRAM capacity and valid for integrated GPUs.
static void emit_gpu_memory(StrBuf *sb, int *first, const GpuAdapter *adapters, unsigned count,
                            const PDH_FMT_COUNTERVALUE_ITEM_W *item, unsigned type) {
    if (type >= GPU_MEMORY_KINDS) return;
    const PDH_FMT_COUNTERVALUE *reading = &item->FmtValue;
    if (reading->CStatus != PDH_CSTATUS_VALID_DATA && reading->CStatus != PDH_CSTATUS_NEW_DATA) return;
    if (reading->largeValue < 0 || !item->szName) return;
    unsigned hi, lo, physical;
    wchar_t trailing;
    if (swscanf(item->szName, L"luid_%x_%x_phys_%u%lc", &hi, &lo, &physical, &trailing) != 3 || physical != 0)
        return;
    for (unsigned j = 0; j < count; j++) {
        const GpuAdapter *gpu = &adapters[j];
        if ((DWORD)gpu->luid.HighPart != hi || gpu->luid.LowPart != lo) continue;
        if (type == GPU_DEDICATED && !gpu->dedicated) return;
        char name[48], label[544], value[96];
        double mib = (double)reading->largeValue / 1048576.0;
        snprintf(name, sizeof(name), "gpu%u/%s", j, gpu_counters[type].suffix);
        snprintf(label, sizeof(label), "%s %s", gpu->description, gpu_counters[type].label);
        if (type != GPU_DEDICATED) snprintf(value, sizeof(value), "%.1f MiB", mib);
        else snprintf(value, sizeof(value), "%.1f / %.1f MiB", mib, (double)gpu->dedicated / 1048576.0);
        emit_sensor_item(sb, first, name, gpu_counters[type].kind, label, value);
        return;
    }
}

static void signal_measurement(const wchar_t *variable);
enum { COUNTER_BITS = W_SENSORS | W_CPU_RATES | W_NET_RATES | W_DISK_RATES };
static HANDLE counter_start;
static int counter_start_sync;
static int dxgi_scanned;
static unsigned pdh_mask = 0;
static PDH_HQUERY pdh_query = NULL;
static PDH_HCOUNTER gpu_memory[GPU_MEMORY_KINDS];
static PDH_HCOUNTER hc_tz = NULL;

static void prepare_counters(unsigned mask) {
    unsigned active = mask & COUNTER_BITS;
    int detailed = (mask & W_SENSORS) != 0;
    if (!active) return;
    if (pdh_mask != active) {
        if (pdh_query) PdhCloseQuery(pdh_query);
        pdh_query = NULL;
        memset(gpu_memory, 0, sizeof(gpu_memory));
        hc_tz = NULL;
        pdh_mask = active;
        if (PdhOpenQueryW(NULL, 0, &pdh_query) == ERROR_SUCCESS && pdh_query) {
            for (size_t i = 0; i < ARRAYSIZE(metrics); i++) {
                metrics[i].handle = NULL;
                if (!(active & metrics[i].section)) continue;
                if (PdhAddEnglishCounterW(pdh_query, metrics[i].path, 0, &metrics[i].handle) != ERROR_SUCCESS)
                    metrics[i].handle = NULL;
            }
            for (unsigned i = 0; detailed && i < GPU_MEMORY_KINDS; ++i) {
                if (PdhAddEnglishCounterW(pdh_query, gpu_counters[i].path, 0, &gpu_memory[i]) != ERROR_SUCCESS)
                    gpu_memory[i] = NULL;
            }
            if (detailed && PdhAddEnglishCounterW(pdh_query, L"\\Thermal Zone Information(*)\\High Precision Temperature", 0, &hc_tz) != ERROR_SUCCESS) {
                hc_tz = NULL;
            }
        } else {
            pdh_query = NULL;
        }
    }
}

// PDH initializes Windows performance providers on the first AddCounter.
// This worker owns the query and all metric handles until the join below.
// It never touches DXGI, the sensor buffer, or the app's history.
static unsigned __stdcall prepare_first_query(void *unused) {
    (void)unused;
    prepare_counters(W_FULL);
    return 0;
}

static unsigned __stdcall start_counters(void *unused) {
    prepare_first_query(unused);
    if (pdh_query && PdhCollectQueryData(pdh_query) == ERROR_SUCCESS)
        signal_measurement(L"BWINFO_COUNTERS_EVENT");
    return 0;
}

static int finish_counter_start(DWORD timeout) {
    if (!counter_start) return 1;
    if (WaitForSingleObject(counter_start, timeout) != WAIT_OBJECT_0) return 0;
    CloseHandle(counter_start);
    counter_start = NULL;
    counter_start_sync = 0;
    return 1;
}

static void emit_dxgi_and_pdh_sensors(StrBuf *sb, int *first, int live, unsigned mask) {
    int detailed = (mask & W_SENSORS) != 0;
    int native_cores = (mask & W_CPU_RATES) && emit_core_times(sb, first);
    static GpuAdapter adapters[16];
    static unsigned count = 0;
    if (detailed && (!live || !dxgi_scanned)) {
        count = 0;
        dxgi_scanned = 1;
        IDXGIFactory1 *fac = NULL;
        if (SUCCEEDED(CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&fac)) && fac) {
            for (UINT i = 0; count < ARRAYSIZE(adapters); i++) {
                IDXGIAdapter1 *adp = NULL;
                if (FAILED(fac->lpVtbl->EnumAdapters1(fac, i, &adp)) || !adp) break;
                DXGI_ADAPTER_DESC1 desc;
                if (SUCCEEDED(adp->lpVtbl->GetDesc1(adp, &desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
                    GpuAdapter *gpu = &adapters[count];
                    gpu->luid = desc.AdapterLuid;
                    gpu->dedicated = desc.DedicatedVideoMemory;
                    wide_to_utf8(desc.Description, gpu->description, sizeof(gpu->description));
                    char name[48], label[64], value[640];
                    snprintf(name, sizeof(name), "gpu%u", count);
                    snprintf(label, sizeof(label), "GPU %u memory", count);
                    snprintf(value, sizeof(value), "%s • %llu MiB dedicated • %llu MiB shared limit",
                             gpu->description, (unsigned long long)(gpu->dedicated >> 20),
                             (unsigned long long)(desc.SharedSystemMemory >> 20));
                    if (!live) emit_sensor_item(sb, first, name, "graphics-info", label, value);
                    count++;
                }
                adp->lpVtbl->Release(adp);
            }
            fac->lpVtbl->Release(fac);
        }
    }

    // UI startup can defer warm-up. A synchronous full inventory must
    // include its ordinary first PDH collection before returning.
    if (!finish_counter_start(counter_start_sync ? INFINITE : 0)) return;
    prepare_counters(mask);
    if (!(mask & COUNTER_BITS)) return;
    if (pdh_query && PdhCollectQueryData(pdh_query) == ERROR_SUCCESS) {
        for (size_t i = 0; i < ARRAYSIZE(metrics); i++) {
            if (native_cores && !strcmp(metrics[i].kind, "cpu-core-load")) continue;
            emit_metric(sb, first, &metrics[i]);
        }
        for (unsigned type = 0; type < GPU_MEMORY_KINDS; type++) {
            if (!gpu_memory[type]) continue;
            DWORD icnt;
            PDH_FMT_COUNTERVALUE_ITEM_W *items = read_counter_items(gpu_memory[type],
                PDH_FMT_LARGE | PDH_FMT_NOSCALE | PDH_FMT_NOCAP100, &icnt);
            if (!items) continue;
            for (DWORD i = 0; i < icnt; i++)
                emit_gpu_memory(sb, first, adapters, count, &items[i], type);
        }
        /* ACPI Thermal Zones (if motherboard exposes them) */
        if (hc_tz) {
            DWORD icnt;
            PDH_FMT_COUNTERVALUE_ITEM_W *items = read_counter_items(hc_tz, PDH_FMT_DOUBLE, &icnt);
            if (items) {
                for (DWORD i = 0; i < icnt; i++) {
                    if ((items[i].FmtValue.CStatus == PDH_CSTATUS_VALID_DATA || items[i].FmtValue.CStatus == PDH_CSTATUS_NEW_DATA) &&
                        items[i].szName && items[i].FmtValue.doubleValue > 2000.0) {
                        double c = (items[i].FmtValue.doubleValue / 10.0) - 273.15;
                        char tzname[128], label[160], val[32];
                        wide_to_utf8(items[i].szName, tzname, sizeof(tzname));
                        snprintf(label, sizeof(label), "ACPI %s", tzname);
                        snprintf(val, sizeof(val), "%.1f °C", c);
                        emit_sensor_item(sb, first, tzname, "thermal", label, val);
                    }
                }
            }
        }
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

// Reject a stalled publisher. Only original channel metadata identifies AC
// input, since the displayed label can be edited to name any sensor.
static const char *hwinfo_power_kind(const HwinfoReading_t *rd, int64_t poll, int64_t now) {
    if (poll <= 0 || now < poll || now - poll > 10) return NULL;
    if (!strncmp(rd->szUnit, "W", sizeof(rd->szUnit)) &&
        (!strncmp(rd->szLabelOrig, "PSU Input Power", sizeof(rd->szLabelOrig)) ||
         !strncmp(rd->szLabelOrig, "AC Input Power", sizeof(rd->szLabelOrig)))) return "wall-power";
    return "hwinfo-power";
}

static void emit_hwinfo_shm_sensors(StrBuf *sb, int *first) {
    HANDLE h = OpenFileMappingW(FILE_MAP_READ, FALSE, L"Global\\HWiNFO_SENS_SM2");
    if (!h) h = OpenFileMappingW(FILE_MAP_READ, FALSE, L"Local\\HWiNFO_SENS_SM2");
    if (!h) return;
    const uint8_t *base = (const uint8_t *)MapViewOfFile(h, FILE_MAP_READ, 0, 0, 0);
    if (base) {
        MEMORY_BASIC_INFORMATION mbi;
        if (VirtualQuery(base, &mbi, sizeof(mbi)) && mbi.RegionSize >= sizeof(HwinfoHeader_t)) {
            HwinfoHeader_t header;
            memcpy(&header, base, sizeof(header));
            const HwinfoHeader_t *hdr = &header;
            if (hdr->dwSignature == 0x53695748u && hdr->dwSizeOfReadingElement >= sizeof(HwinfoReading_t) && hdr->dwNumReadingElements <= 4096) {
                size_t total = (size_t)hdr->dwOffsetOfReadingSection + (size_t)hdr->dwSizeOfReadingElement * (size_t)hdr->dwNumReadingElements;
                if (total <= mbi.RegionSize) {
                    DWORD limit = hdr->dwNumReadingElements;
                    const int64_t now = (int64_t)time(NULL);
                    for (DWORD i = 0; i < limit; i++) {
                        HwinfoReading_t snapshot;
                        memcpy(&snapshot, base + hdr->dwOffsetOfReadingSection + (size_t)i * hdr->dwSizeOfReadingElement, sizeof(snapshot));
                        const HwinfoReading_t *rd = &snapshot;
                        const char *kind = NULL;
                        if (rd->tReading == 1) kind = "hwinfo-temp";
                        else if (rd->tReading == 2) kind = "hwinfo-volt";
                        else if (rd->tReading == 3) kind = "hwinfo-fan";
                        else if (rd->tReading == 4) kind = "hwinfo-current";
                        else if (rd->tReading == 5) {
                            kind = hwinfo_power_kind(rd, hdr->poll_time, now);
                            if (!kind) continue;
                        }
                        else if (rd->tReading == 6) kind = "hwinfo-clock";
                        else if (rd->tReading == 7) kind = "hwinfo-usage";
                        else if (rd->tReading == 8) kind = "hwinfo-other";
                        else continue;
                        char lbl[129], unit[17], sname[32], val[64];
                        memcpy(lbl, rd->tReading != 5 && rd->szLabelUser[0] ? rd->szLabelUser : rd->szLabelOrig, 128);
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

// Active display modes and adapter names are inventory, independent of GPU vendor APIs.
static void emit_displays(StrBuf *sb, int *first) {
    for (DWORD index = 0; ; index++) {
        DISPLAY_DEVICEW device = {0};
        device.cb = sizeof(device);
        if (!EnumDisplayDevicesW(NULL, index, &device, 0)) break;
        if (!(device.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP)) continue;

        DEVMODEW mode = {0};
        mode.dmSize = sizeof(mode);
        if (!EnumDisplaySettingsW(device.DeviceName, ENUM_CURRENT_SETTINGS, &mode)) continue;
        char name[128], adapter[512], screen[512] = "Display", value[96];
        wide_to_utf8(device.DeviceName, name, sizeof(name));
        wide_to_utf8(device.DeviceString, adapter, sizeof(adapter));
        DISPLAY_DEVICEW monitor = {0};
        monitor.cb = sizeof(monitor);
        if (EnumDisplayDevicesW(device.DeviceName, 0, &monitor, 0))
            wide_to_utf8(monitor.DeviceString, screen, sizeof(screen));
        snprintf(value, sizeof(value), "%lux%lu", (unsigned long)mode.dmPelsWidth, (unsigned long)mode.dmPelsHeight);
        if (mode.dmDisplayFrequency > 1) {
            size_t len = strlen(value);
            snprintf(value + len, sizeof(value) - len, " at %lu Hz", (unsigned long)mode.dmDisplayFrequency);
        }
        emit_sensor_item(sb, first, name, "display-info", screen, value);
        emit_sensor_item(sb, first, name, "graphics-info", name, adapter);
    }
}

uint64_t bwinfo_win_firmware(uint8_t *buf, size_t len) {
    // 'RSMB' is the Windows raw SMBIOS firmware provider.
    return GetSystemFirmwareTable(0x52534D42u, 0, buf, (DWORD)len);
}

typedef struct {
    DWORD index;
    BATTERY_INFORMATION info;
    BATTERY_STATUS status;
    int has_status;
    ULONG temperature;
} BatterySample;

static int read_battery(HANDLE handle, BatterySample *sample) {
    DWORD bytes = 0;
    ULONG timeout = 0;
    BATTERY_QUERY_INFORMATION query = {0};
    if (!DeviceIoControl(handle, IOCTL_BATTERY_QUERY_TAG, &timeout, sizeof(timeout),
                         &query.BatteryTag, sizeof(query.BatteryTag), &bytes, NULL) ||
        bytes != sizeof(query.BatteryTag) || !query.BatteryTag) return 0;

    query.InformationLevel = BatteryInformation;
    if (!DeviceIoControl(handle, IOCTL_BATTERY_QUERY_INFORMATION, &query, sizeof(query),
                         &sample->info, sizeof(sample->info), &bytes, NULL) ||
        bytes != sizeof(sample->info) || !(sample->info.Capabilities & BATTERY_SYSTEM_BATTERY)) return 0;

    BATTERY_WAIT_STATUS wait = {0};
    wait.BatteryTag = query.BatteryTag;
    sample->has_status = DeviceIoControl(handle, IOCTL_BATTERY_QUERY_STATUS, &wait, sizeof(wait),
                                        &sample->status, sizeof(sample->status), &bytes, NULL) &&
                         bytes == sizeof(sample->status);
    query.InformationLevel = BatteryTemperature;
    if (!DeviceIoControl(handle, IOCTL_BATTERY_QUERY_INFORMATION, &query, sizeof(query),
                         &sample->temperature, sizeof(sample->temperature), &bytes, NULL) ||
        bytes != sizeof(sample->temperature)) sample->temperature = 0;
    return 1;
}

static unsigned scan_batteries(BatterySample *samples, unsigned capacity) {
    // GUID_DEVICE_BATTERY, local to avoid requiring the Windows DDK's GUID library.
    static const GUID battery_class = { 0x72631e54, 0x78a4, 0x11d0, {0xbc,0xf7,0x00,0xaa,0x00,0xb7,0xb3,0x2a} };
    HDEVINFO devices = SetupDiGetClassDevsW(&battery_class, NULL, NULL, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (devices == INVALID_HANDLE_VALUE) return 0;
    unsigned count = 0;
    for (DWORD i = 0; count < capacity; i++) {
        SP_DEVICE_INTERFACE_DATA iface = {0};
        iface.cbSize = sizeof(iface);
        if (!SetupDiEnumDeviceInterfaces(devices, NULL, &battery_class, i, &iface)) break;
        DWORD size = 0;
        SetupDiGetDeviceInterfaceDetailW(devices, &iface, NULL, 0, &size, NULL);
        if (size < sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W) || size > 65536) continue;
        SP_DEVICE_INTERFACE_DETAIL_DATA_W *path = malloc(size);
        if (!path) break;
        path->cbSize = sizeof(*path);
        HANDLE handle = INVALID_HANDLE_VALUE;
        if (SetupDiGetDeviceInterfaceDetailW(devices, &iface, path, size, NULL, NULL)) {
            handle = CreateFileW(path->DevicePath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        }
        free(path);
        if (handle == INVALID_HANDLE_VALUE) continue;
        BatterySample sample = {0};
        sample.index = i;
        if (read_battery(handle, &sample)) samples[count++] = sample;
        CloseHandle(handle);
    }
    SetupDiDestroyDeviceInfoList(devices);
    return count;
}

static void battery_metric(StrBuf *sb, int *first, const char *id, const char *kind,
                           const char *metric, double reading, int decimals, const char *unit) {
    char label[96], value[64];
    snprintf(label, sizeof(label), "%s %s", id, metric);
    snprintf(value, sizeof(value), "%.*f%s", decimals, reading, unit);
    emit_sensor_item(sb, first, id, kind, label, value);
}

static void emit_battery(StrBuf *sb, int *first, const BatterySample *sample) {
    char id[32];
    snprintf(id, sizeof(id), "BAT%lu", (unsigned long)sample->index);
    const BATTERY_INFORMATION *info = &sample->info;
    const BATTERY_STATUS *status = &sample->status;
    const int absolute = !(info->Capabilities & BATTERY_CAPACITY_RELATIVE);
    const int design = info->DesignedCapacity && info->DesignedCapacity != BATTERY_UNKNOWN_CAPACITY;
    const int full = info->FullChargedCapacity && info->FullChargedCapacity != BATTERY_UNKNOWN_CAPACITY;
    if (absolute && design && full) {
        battery_metric(sb, first, id, "battery-health", "full vs design",
                       100.0 * info->FullChargedCapacity / info->DesignedCapacity, 1, "%");
    }
    if (absolute && design)
        battery_metric(sb, first, id, "battery-design", "design capacity", info->DesignedCapacity / 1000.0, 2, " Wh");
    if (absolute && full)
        battery_metric(sb, first, id, "battery-full", "full capacity", info->FullChargedCapacity / 1000.0, 2, " Wh");
    if (info->CycleCount && info->CycleCount != MAXDWORD)
        battery_metric(sb, first, id, "battery-cycles", "charge cycles", info->CycleCount, 0, " cycles");
    if (sample->temperature > 0 && sample->temperature != MAXDWORD)
        battery_metric(sb, first, id, "battery-temp", "temperature", sample->temperature / 10.0 - 273.15, 1, " °C");
    if (!sample->has_status) return;
    if (status->Capacity != BATTERY_UNKNOWN_CAPACITY && full)
        battery_metric(sb, first, id, "battery-charge", "charge", 100.0 * status->Capacity / info->FullChargedCapacity, 1, "%");
    if (status->Voltage && status->Voltage != BATTERY_UNKNOWN_VOLTAGE)
        battery_metric(sb, first, id, "battery-volt", "voltage", status->Voltage / 1000.0, 3, " V");
    if (absolute && (ULONG)status->Rate != BATTERY_UNKNOWN_RATE)
        battery_metric(sb, first, id, "battery-power", "charge rate", status->Rate / 1000.0, 2, " W");
}

static void emit_battery_sensors(StrBuf *sb, int *first, int live) {
    // Class-driver queries can touch the embedded controller. Avoid repeating
    // them on every fast poll and never hold handles across suspend or hotplug.
    static BatterySample samples[8];
    static unsigned count = 0;
    static ULONGLONG next = 0;
    ULONGLONG now = GetTickCount64();
    if (!live || now >= next) {
        count = scan_batteries(samples, ARRAYSIZE(samples));
        next = now + 15000;
    }
    for (unsigned i = 0; i < count; i++) emit_battery(sb, first, &samples[i]);
}

#include "win_health.h"

static void emit_sensors(StrBuf *sb, int live, const CpuTopology *topology, unsigned mask,
                         const PERFORMANCE_INFORMATION *pi) {
    sb_str(sb, ",\"sensors\":[");
    int first = 1;
    double cpu_pct = 0.0;
    if ((mask & W_CPU_RATES) && sample_cpu_load_pct(&cpu_pct)) {
        char val[32];
        snprintf(val, sizeof(val), "%.1f%%", cpu_pct);
        emit_sensor_item(sb, &first, "cpu/load", "cpu-load", "CPU Load", val);
    }
    if (mask & W_SENSORS) {
        if (!live) {
            emit_topology(sb, &first, topology);
            emit_displays(sb, &first);
        }
        emit_memory_metrics(sb, &first, pi);
        emit_amd_adl_sensors(sb, &first, live);
        emit_nvml_sensors(sb, &first);
        emit_independent_sensors(sb, &first);
        emit_windows_health(sb, &first, live);
        emit_hwinfo_shm_sensors(sb, &first);
    }
    if (mask & (W_SENSORS | W_DISK_RATES)) emit_drive_health(sb, &first);
    if (mask & W_BATTERY) emit_battery_sensors(sb, &first, live);
    emit_dxgi_and_pdh_sensors(sb, &first, live, mask);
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

static StrBuf collect_json(int live, unsigned mask) {
    if (mask & W_CPU_RATES) prime_cpu_load();
    else {
        has_prev = 0;
        previous_core_size = 0;
    }
    if (mask & W_SENSORS) {
        start_windows_health();
        start_independent_sensors();
    }
    StrBuf sb = {0};
    CpuTopology topology = {0};
    sb_raw(&sb, "{", 1);
    if (live) {
        sb_str(&sb, "\"uptime_secs\":");
        sb_u64(&sb, GetTickCount64() / 1000);
    } else {
        if (mask & W_SYS) emit_system(&sb); else sb_str(&sb, "\"system\":null");
        if (mask & (W_CPU | W_SENSORS)) emit_cpu(&sb, &topology); else sb_str(&sb, ",\"cpu\":null");
        if (mask & (W_DISK | W_SENSORS | W_DISK_RATES)) emit_disks(&sb); else sb_str(&sb, ",\"disks\":[]");
        if (mask & W_PCI) emit_pci(&sb); else sb_str(&sb, ",\"pci\":[]");
        if (mask & W_USB) emit_usb(&sb); else sb_str(&sb, ",\"usb\":[]");
    }
    PERFORMANCE_INFORMATION sample = {0};
    const PERFORMANCE_INFORMATION *pi = NULL;
    if ((mask & (W_MEM | W_SENSORS)) && GetPerformanceInfo(&sample, sizeof(sample)) && sample.PageSize)
        pi = &sample;
    if (mask & W_MEM) emit_memory(&sb, pi); else sb_str(&sb, ",\"memory\":null");
    if (mask & W_NET) emit_network(&sb); else sb_str(&sb, ",\"network\":[]");
    emit_sensors(&sb, live, &topology, mask, pi);
    if (mask & W_POWER) emit_power(&sb); else sb_str(&sb, ",\"power\":[]");
    sb_raw(&sb, "}", 1);

    return sb;
}

// One producer at a time. Until the worker has terminated, only that thread
// touches the sensor caches and initial JSON. Never pass a Blood slice to it.
static HANDLE first_scan;
static StrBuf pending;
static int pending_mode = -1;
static unsigned pending_mask;

static void discard_pending(void) {
    free(pending.data);
    memset(&pending, 0, sizeof(pending));
    pending_mode = -1;
}

static unsigned __stdcall scan_inventory(void *unused) {
    (void)unused;
    if (!counter_start) counter_start = (HANDLE)_beginthreadex(NULL, 0, start_counters, NULL, 0, NULL);
    pending = collect_json(0, W_FULL);
    pending_mask = W_FULL;
    pending_mode = 0;
    return 0;
}

uint64_t bwinfo_win_start_inventory(void) {
    if (first_scan || pending_mode != -1) return 0;
    first_scan = (HANDLE)_beginthreadex(NULL, 0, scan_inventory, NULL, 0, NULL);
    return first_scan != NULL;
}

uint64_t bwinfo_win_inventory_ready(void) {
    return !first_scan || WaitForSingleObject(first_scan, 0) == WAIT_OBJECT_0;
}

static void join_inventory(void) {
    if (!first_scan) return;
    WaitForSingleObject(first_scan, INFINITE);
    CloseHandle(first_scan);
    first_scan = NULL;
}

void bwinfo_win_close_inventory(void) {
    join_inventory();
    finish_counter_start(INFINITE);
    discard_pending();
}

static uint64_t read_sample(uint8_t *buf, size_t len, int live, unsigned mask) {
    join_inventory();
    if (pending_mode != live || pending_mask != mask) {
        discard_pending();
        // Overlap provider startup with full CLI inventory. Leave rate
        // counters unprimed so the first sample has no artificial interval.
        // A failed thread launch falls back to inline prepare_counters.
        if (!live && mask == W_FULL && !counter_start && !pdh_mask) {
            counter_start = (HANDLE)_beginthreadex(NULL, 0, prepare_first_query, NULL, 0, NULL);
            counter_start_sync = counter_start != NULL;
        }
        if (!live && (mask & W_SENSORS)) prime_independent_sensor_snapshot();
        pending = collect_json(live, mask);
        pending_mask = mask;
        pending_mode = live;
    }
    size_t need = pending.oom ? 0 : pending.len;
    // Keep one bounded result on a short-buffer retry. Re-scanning here can
    // change the data and reset CPU deltas on machines with many devices.
    if (need && need <= 4194304 && (!buf || len < need)) return need;
    if (need > 4194304) need = 0;
    if (need) memcpy(buf, pending.data, need);
    discard_pending();
    return need;
}

void bwinfo_win_stop_sensors(void) {
    join_inventory();
    has_prev = 0;
    previous_core_size = 0;
    memset(nvme, 0, sizeof(nvme));
    stop_windows_health();
    discard_pending();
    stop_gpu_drivers();
    dxgi_scanned = 0;
    free(pdh_items);
    pdh_items = NULL;
    pdh_capacity = 0;
    provider_shutdown();
    stop_independent_sensors();
    if (finish_counter_start(INFINITE)) {
        if (pdh_query) PdhCloseQuery(pdh_query);
        pdh_query = NULL;
        pdh_mask = 0;
    }
}

uint64_t bwinfo_win_probe_json(uint64_t mask, uint8_t *buf, size_t len) {
    return read_sample(buf, len, 0, (unsigned)mask);
}

uint64_t bwinfo_win_live_json(uint64_t mask, uint8_t *buf, size_t len) {
    return read_sample(buf, len, 1, (unsigned)mask);
}

uint64_t bwinfo_win_enable_vt(void) {
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    if (h == INVALID_HANDLE_VALUE || !h) return 0;
    DWORD mode = 0;
    if (!GetConsoleMode(h, &mode)) return 1;
    if (mode & ENABLE_VIRTUAL_TERMINAL_PROCESSING) return 1;
    if (SetConsoleMode(h, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 1;
    return 0;
}

// GUI-subsystem processes have no console on double-click. CLI invocations
// can join a parent terminal. Keep redirected stdout and stderr intact.
void bwinfo_win_attach_parent_console(void) {
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    HANDLE err = GetStdHandle(STD_ERROR_HANDLE);
    int have_out = out && out != INVALID_HANDLE_VALUE && GetFileType(out) != FILE_TYPE_UNKNOWN;
    int have_err = err && err != INVALID_HANDLE_VALUE && GetFileType(err) != FILE_TYPE_UNKNOWN;
    if (have_out && have_err) return;
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) return;
    if (have_out) SetStdHandle(STD_OUTPUT_HANDLE, out);
    if (have_err) SetStdHandle(STD_ERROR_HANDLE, err);
}

// Benchmarks can time the first populated presentation, independently of
// window creation. Normal launches allocate no event or timing resources.
static void signal_measurement(const wchar_t *variable) {
    wchar_t name[80];
    const wchar_t prefix[] = L"Local\\BWinfoReady-";
    DWORD n = GetEnvironmentVariableW(variable, name, ARRAYSIZE(name));
    if (n != ARRAYSIZE(prefix) - 1 + 32 || wcsncmp(name, prefix, ARRAYSIZE(prefix) - 1)) return;
    if (wcsspn(name + ARRAYSIZE(prefix) - 1, L"0123456789abcdef") != 32) return;
    HANDLE event = OpenEventW(EVENT_MODIFY_STATE, FALSE, name);
    if (event) {
        SetEvent(event);
        CloseHandle(event);
    }
}

void bwinfo_win_signal_ready(void) { signal_measurement(L"BWINFO_READY_EVENT"); }
void bwinfo_win_signal_first(void) { signal_measurement(L"BWINFO_FIRST_EVENT"); }

#else
#include "win_probe_stubs.c"
#endif
