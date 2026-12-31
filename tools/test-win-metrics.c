// Build as a separate native test with the same flags as test-sensor-sources.c.
// These fixtures never open live PDH providers, drives, or GPU drivers.
#include "../win_probe.c"
#include <assert.h>

static const Metric *metric_for(const char *kind, unsigned section) {
    for (size_t i = 0; i < ARRAYSIZE(metrics); i++) {
        if (strcmp(metrics[i].kind, kind)) continue;
        assert(metrics[i].section == section);
        return &metrics[i];
    }
    assert(0 && "missing metric");
    return NULL;
}

static void test_counter_values(void) {
    for (size_t i = 0; i < ARRAYSIZE(metrics); i++) {
        for (size_t j = 0; j < i; j++) {
            assert(strcmp(metrics[i].kind, metrics[j].kind));
            assert(wcscmp(metrics[i].path, metrics[j].path));
        }
    }
    StrBuf out = {0};
    int first = 1;
    PDH_FMT_COUNTERVALUE reading = {0};
    const Metric *latency = metric_for("disk-read-latency", W_DISK_RATES);
    emit_metric_value(&out, &first, latency, L"2 C:", &reading);
    reading.doubleValue = 0.000125;
    emit_metric_value(&out, &first, latency, L"_Total", &reading);
    emit_metric_value(&out, &first, latency, L"2bad", &reading);
    emit_metric_value(&out, &first, latency, NULL, &reading);
    emit_metric_value(&out, &first, metric_for("cpu-user", W_CPU_RATES), L"0,_Total", &reading);
    emit_metric_value(&out, &first, metric_for("cpu-dpc", W_CPU_RATES), L"0,1bad", &reading);
    reading.CStatus = PDH_CSTATUS_NO_INSTANCE;
    emit_metric_value(&out, &first, latency, L"2 C:", &reading);
    reading.CStatus = PDH_CSTATUS_NEW_DATA;
    reading.doubleValue = -1;
    emit_metric_value(&out, &first, latency, L"2 C:", &reading);
    reading.doubleValue = NAN;
    emit_metric_value(&out, &first, latency, L"2 C:", &reading);
    reading.doubleValue = INFINITY;
    emit_metric_value(&out, &first, latency, L"2 C:", &reading);
    assert(first && !out.len);

    reading.doubleValue = 0.000125;
    emit_metric_value(&out, &first, latency, L"2 C:", &reading);
    assert(!first && strstr(out.data, "\"PhysicalDrive2\"") && strstr(out.data, "\"0.125 ms\""));
    reading.doubleValue = 551;
    emit_metric_value(&out, &first, metric_for("disk-write-iops", W_DISK_RATES), L"3", &reading);
    assert(strstr(out.data, "\"PhysicalDrive3\"") && strstr(out.data, "\"551.0 IOPS\""));
    reading.doubleValue = 8.125;
    emit_metric_value(&out, &first, metric_for("cpu-kernel", W_CPU_RATES), L"1,2", &reading);
    assert(strstr(out.data, "\"cpu1,2\"") && strstr(out.data, "\"8.1%\""));
    reading.doubleValue = 0;
    emit_metric_value(&out, &first, metric_for("net-rx-errors", W_NET_RATES), L"Ethernet", &reading);
    assert(strstr(out.data, "\"net-rx-errors/Ethernet\"") && strstr(out.data, "\"0 packets\""));
    reading.doubleValue = 17;
    emit_metric_value(&out, &first, metric_for("memory-pages-in", W_SENSORS), NULL, &reading);
    assert(strstr(out.data, "\"memory/pages-in\"") && strstr(out.data, "\"17.0 pages/s\""));
    free(out.data);
}

static void test_memory_pages(void) {
    PERFORMANCE_INFORMATION pi = {0};
    StrBuf out = {0};
    int first = 1;
    pi.CommitTotal = 768;
    emit_memory_metrics(&out, &first, NULL);
    emit_memory_metrics(&out, &first, &pi);
    assert(first && !out.len);
    pi.PageSize = 4096;
    emit_memory_metrics(&out, &first, &pi);
    assert(strstr(out.data, "\"3.0 MiB\"") && !strstr(out.data, "commit-load"));
    pi.CommitLimit = 1024;
    pi.KernelNonpaged = 128;
    emit_memory_metrics(&out, &first, &pi);
    assert(strstr(out.data, "\"75.0%\"") && strstr(out.data, "\"0.5 MiB\""));
    free(out.data);
}

static void test_adapter_memory(void) {
    GpuAdapter gpu[2] = {0};
    gpu[0].luid.LowPart = gpu[1].luid.LowPart = 0x123;
    gpu[1].luid.HighPart = 1;
    gpu[0].dedicated = 4 * 1048576;
    StrBuf out = {0};
    int first = 1;
    PDH_FMT_COUNTERVALUE_ITEM_W item = {0};
    item.FmtValue.largeValue = 1572864;
    item.szName = L"luid_0x1_0x123_phys_1";
    emit_gpu_memory(&out, &first, gpu, 2, &item, 1);
    item.szName = L"luid_0x1_0x123_phys_0_bad";
    emit_gpu_memory(&out, &first, gpu, 2, &item, 1);
    item.szName = L"luid_0x1_0x123_phys_0";
    emit_gpu_memory(&out, &first, gpu, 2, &item, 0);
    assert(!out.len);
    emit_gpu_memory(&out, &first, gpu, 2, &item, 1);
    assert(strstr(out.data, "\"gpu1/shared\"") && strstr(out.data, "\"1.5 MiB\""));
    item.szName = L"luid_0x0_0x123_phys_0";
    emit_gpu_memory(&out, &first, gpu, 2, &item, 0);
    assert(strstr(out.data, "\"gpu0/vram\"") && strstr(out.data, "\"1.5 / 4.0 MiB\""));
    free(out.data);
}

static void test_nvme_log(void) {
    uint8_t page[512] = {0};
    page[4] = 10;
    page[65] = 1;
    page[88] = 1; // Host write command count exceeds 64 bits.
    page[196] = 5;
    StrBuf out = {0};
    int first = 1;
    emit_nvme_lifetime(&out, &first, "PhysicalDrive2", page);
    assert(strstr(out.data, "\"256 commands\"") && !strstr(out.data, "disk-write-commands"));
    assert(strstr(out.data, "\"10%\"") && strstr(out.data, "\"5 min\""));
    assert(!strstr(out.data, "disk-warning-time"));
    free(out.data);
}

int main(void) {
    test_counter_values();
    test_memory_pages();
    test_adapter_memory();
    test_nvme_log();
    puts("Windows native metric tests passed");
    return 0;
}
