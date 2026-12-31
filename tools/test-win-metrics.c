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
    pi.ProcessCount = 42;
    pi.HandleCount = 880;
    emit_memory_metrics(&out, &first, &pi);
    assert(strstr(out.data, "\"75.0%\"") && strstr(out.data, "\"0.5 MiB\""));
    assert(!strstr(out.data, "system/"));
    free(out.data);
}

static void test_processor_and_disk(void) {
    const Metric *perf = metric_for("cpu-performance", W_CPU_RATES);
    const Metric *utility = metric_for("cpu-utility", W_CPU_RATES);
    const Metric *clock = metric_for("cpu-actual-clock", W_CPU_RATES);
    const Metric *parked = metric_for("cpu-parked", W_CPU_RATES);
    const Metric *size = metric_for("disk-read-size", W_DISK_RATES);
    const Metric *active = metric_for("disk-active", W_DISK_RATES);
    assert(counter_format(perf) & PDH_FMT_NOCAP100);
    assert(counter_format(utility) & PDH_FMT_NOCAP100);
    assert(!(counter_format(metric_for("cpu-user", W_CPU_RATES)) & PDH_FMT_NOCAP100));
    StrBuf out = {0};
    int first = 1;
    PDH_FMT_COUNTERVALUE v = {0};
    emit_metric_value(&out, &first, perf, L"0,0", &v);
    emit_metric_value(&out, &first, clock, L"0,0", &v);
    emit_metric_value(&out, &first, size, L"0", &v);
    v.doubleValue = 124.25;
    emit_metric_value(&out, &first, parked, L"0,0", &v);
    emit_metric_value(&out, &first, active, L"0", &v);
    const wchar_t *bad[] = {L"_Total", L"1,_Total", L"123456,0", L"0,", L",2", L"0", L"0,2 ", L"0,2,3"};
    for (size_t i = 0; i < ARRAYSIZE(bad); i++) emit_metric_value(&out, &first, perf, bad[i], &v);
    assert(first && !out.len);
    emit_metric_value(&out, &first, perf, L"2,16", &v);
    assert(strstr(out.data, "\"cpu2,16\"") && strstr(out.data, "\"124.25%\""));
    v.doubleValue = 0;
    emit_metric_value(&out, &first, utility, L"2,16", &v);
    emit_metric_value(&out, &first, parked, L"2,16", &v);
    assert(strstr(out.data, "\"0.00%\"") && strstr(out.data, "\"cpu-parked\""));
    v.doubleValue = 97.75;
    emit_metric_value(&out, &first, active, L"3", &v);
    v.doubleValue = 4096;
    emit_metric_value(&out, &first, size, L"3", &v);
    emit_metric_value(&out, &first, metric_for("disk-read", W_DISK_RATES), L"3", &v);
    assert(strstr(out.data, "\"2.25%\"") && strstr(out.data, "\"4.000 KiB\""));
    assert(strstr(out.data, "\"0.004 MiB/s\""));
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
    emit_gpu_memory(&out, &first, gpu, 2, &item, GPU_COMMITTED);
    assert(strstr(out.data, "\"gpu1/committed\"") && strstr(out.data, "\"gpu-committed\""));
    size_t len = out.len;
    item.FmtValue.CStatus = PDH_CSTATUS_NO_INSTANCE;
    emit_gpu_memory(&out, &first, gpu, 2, &item, GPU_COMMITTED);
    assert(len == out.len);
    item.FmtValue.CStatus = PDH_CSTATUS_VALID_DATA;
    item.szName = L"luid_0x0_0x123_phys_0";
    emit_gpu_memory(&out, &first, gpu, 2, &item, 0);
    assert(strstr(out.data, "\"gpu0/vram\"") && strstr(out.data, "\"1.5 / 4.0 MiB\""));
    free(out.data);
}

static int status_calls, legacy_calls;

static int fake_status(void *context, int index, AdlStatus *a) {
    assert(context == &adl && index == 8);
    ++status_calls;
    a->core = 130025;
    a->memory = 175000;
    a->activity = 0;
    a->uvd = 40550;
    a->vce = -1;
    a->core_level = 0;
    a->memory_level = 2;
    a->vddci = 875;
    a->lanes = 8;
    a->max_lanes = 16;
    return status_calls == 1 ? 0 : -1;
}

static int fake_legacy(void *context, int index, ADLPMAct_t *a) {
    assert(context == &adl && index == 8 && a->iSize == (int)sizeof(*a));
    ++legacy_calls;
    a->iActivityPercent = 101;
    a->iEngineClock = 30000;
    a->iCurrentPerformanceLevel = 1;
    a->iCurrentBusLanes = 16;
    a->iMaximumBusLanes = 8;
    return legacy_calls == 1 ? 0 : -1;
}

static void test_adl_status(void) {
    AdlGpu gpu = {0};
    gpu.index = 8;
    adl.ctx = &adl;
    adl.pStatus = fake_status;
    adl.pAct = fake_legacy;
    AdlStatus status;
    StrBuf out = {0};
    int first = 1;
    assert(read_adl_activity(&gpu, &status) && !legacy_calls);
    emit_adl_activity(&out, &first, 3, "Test GPU", &status);
    assert(strstr(out.data, "\"1300.25 MHz\"") && strstr(out.data, "\"405.50 MHz\""));
    assert(strstr(out.data, "\"0.875 V\"") && strstr(out.data, "\"8 / 16 lanes\""));
    assert(strstr(out.data, "\"0%\"") && strstr(out.data, "\"gpu3/core_level\""));
    assert(!strstr(out.data, "clk_vce") && !strstr(out.data, "clk_dcef"));
    // A failed newer call may still have overwritten fields. Legacy data
    // must be independent of both the failure and the last good sample.
    out.len = 0;
    first = 1;
    assert(read_adl_activity(&gpu, &status) && gpu.no_status && legacy_calls == 1);
    emit_adl_activity(&out, &first, 3, "Test GPU", &status);
    assert(strstr(out.data, "\"300.00 MHz\"") && !strstr(out.data, "gpu-load"));
    assert(!strstr(out.data, "mem_level") && !strstr(out.data, "vddci"));
    assert(!strstr(out.data, "pcie") && !strstr(out.data, "clk_uvd"));
    assert(!read_adl_activity(&gpu, &status) && status_calls == 2 && legacy_calls == 2);
    memset(&adl, 0, sizeof(adl));
    free(out.data);
}

static void test_nvme_log(void) {
    uint8_t page[512] = {0};
    page[4] = 10;
    page[65] = 1;
    page[88] = 1; // Host write command count exceeds 64 bits.
    page[196] = 5;
    page[216] = 3;
    page[229] = 1;
    StrBuf out = {0};
    int first = 1;
    emit_nvme_lifetime(&out, &first, "PhysicalDrive2", page);
    assert(strstr(out.data, "\"256 commands\"") && !strstr(out.data, "disk-write-commands"));
    assert(strstr(out.data, "\"10%\"") && strstr(out.data, "\"5 min\""));
    assert(!strstr(out.data, "disk-warning-time"));
    assert(strstr(out.data, "\"PhysicalDrive2/tmt1\"") && strstr(out.data, "\"3 events\""));
    assert(strstr(out.data, "\"PhysicalDrive2/tmt2\"") && strstr(out.data, "\"256 s\""));
    assert(!strstr(out.data, "thermal management 1 time") && !strstr(out.data, "thermal management 2 transitions"));
    free(out.data);
}

int main(void) {
    test_counter_values();
    test_processor_and_disk();
    test_memory_pages();
    test_adapter_memory();
    test_adl_status();
    test_nvme_log();
    puts("Windows native metric tests passed");
    return 0;
}
