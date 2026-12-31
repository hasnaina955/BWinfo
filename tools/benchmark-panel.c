// Use /I<checkout> to benchmark that revision's Win32 table with identical input.
// Times exclude generating TSV, hardware polling and Blood formatting.
// Each iteration includes an explicit paint of the visible control.
#include <win_panel.c>
#include <stdio.h>
#include <assert.h>

static void exercise(int rows) {
    const size_t cap = 128u + 96u * (size_t)rows;
    char *body = malloc(cap);
    assert(body);
    LARGE_INTEGER frequency;
    QueryPerformanceFrequency(&frequency);
    for (int frame = -3; frame < 15; ++frame) {
        size_t pos = (size_t)snprintf(body, cap, "Sensor\tCurrent\tMinimum\tPeak\tAverage\r\n");
        for (int row = 0; row < rows; ++row) {
            int used = snprintf(body + pos, cap - pos,
                "Processor %05d\t%d.3 %%\t0.0\t99.9\t42.6\r\n", row, (row + frame + 100) % 100);
            assert(used > 0 && (size_t)used < cap - pos);
            pos += (size_t)used;
        }
        LARGE_INTEGER start, posted, painted;
        QueryPerformanceCounter(&start);
        bwinfo_win_panel_show(NULL, 0, (const uint8_t *)"BWinfo", 6, (const uint8_t *)body, pos, 16);
        QueryPerformanceCounter(&posted);
        UpdateWindow(panel.table);
        GdiFlush();
        QueryPerformanceCounter(&painted);
        assert(ListView_GetItemCount(panel.table) == rows);
        assert(IsWindowVisible(panel.table));
        if (frame >= 0) printf("%d,%d,%.3f,%.3f\n", rows, frame,
            (posted.QuadPart-start.QuadPart)*1e6/frequency.QuadPart,
            (painted.QuadPart-start.QuadPart)*1e6/frequency.QuadPart);
        assert(bwinfo_win_panel_poll(0) != 1);
    }
    free(body);
}

int main(void) {
    assert(bwinfo_win_panel_open(0));
    // Reserve the same viewport even on revisions without the search row.
    assert(MoveWindow(panel.table, 20, 198, 940, 390, TRUE));
    puts("rows,frame,submitUs,throughPaintUs");
    exercise(64);
    exercise(4096);
    exercise(64);
    bwinfo_win_panel_close();
    return 0;
}
