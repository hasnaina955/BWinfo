// CPU presenter for BWinfo's opaque Blood scene. Keep the bundled D3D12 path
// intact for headless rendering, WARP and BWINFO_D3D12=1. This file is compiled
// in place of d3d12_win.c with the same headers, ABI, DirectWrite and clip code.
#include "ui_win.h"
void bw_d3d_destroy(UiGpu *);
#define ui_gpu_create                 bw_d3d_create
#define ui_gpu_destroy                bw_d3d_destroy
#define ui_gpu_resize                 bw_d3d_resize
#define ui_gpu_render                 bw_d3d_render
#define ui_gpu_read_pixels            bw_d3d_read
#define ui_gpu_save_png               bw_d3d_save
#define ui_gpu_upload_image           bw_d3d_upload
#define ui_gpu_upload_external_pixels bw_d3d_external
#include "d3d12_win.c"
#undef ui_gpu_create
#undef ui_gpu_destroy
#undef ui_gpu_resize
#undef ui_gpu_render
#undef ui_gpu_read_pixels
#undef ui_gpu_save_png
#undef ui_gpu_upload_image
#undef ui_gpu_upload_external_pixels
#include <commctrl.h>

bool bw_use_d3d12(void) {
    return env_is_one("BWINFO_D3D12") || env_is_one("BLOOD_UI_FORCE_WARP") || env_is_one("BLOOD_UI_PREFER_WARP");
}

typedef blood_f32x2 Point;
typedef blood_f32x4 Color;
typedef struct {
    UiGpu gpu; // shared ABI, face slots, glyph and clip scratch
    HDC dc;
    HBITMAP bitmap;
    uint32_t *pixels;
    bool presented, bgr;
    float decode[256];
    uint8_t encode[16385];
    uint32_t clip_count, contrast, keys[32];
    float coverage[32][256];
    float kx, ky;
} Canvas;

// Every native surface owns a fence event, even across device recreation.
static bool software(UiGpu *g) {
    return g && !g->fence_ev && g->surf.kind == UI_WIN_SURFACE_HWND;
}

static bool present(Canvas *c, HDC dest) {
    UiGpu *g = &c->gpu;
    BOOL ok = BitBlt(dest, 0, 0, g->px_w, g->px_h, c->dc, 0, 0, SRCCOPY);
    GdiFlush(); // complete pending GDI reads before touching the DIB again
    return ok != FALSE;
}

static LRESULT CALLBACK repaint(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                UINT_PTR id, DWORD_PTR data) {
    Canvas *c = (Canvas *)data;
    if (msg == WM_PAINT && c->presented) {
        PAINTSTRUCT ps;
        HDC dest = BeginPaint(hwnd, &ps);
        if (dest) present(c, dest);
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, repaint, id);
        c->gpu.surf.hwnd = NULL;
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

bool ui_gpu_resize(UiGpu *g, uint32_t w, uint32_t h, float scale) {
    if (!software(g)) return bw_d3d_resize(g, w, h, scale);
    Canvas *c = (Canvas *)g;
    if (!isfinite(scale) || scale < 0.5f) scale = 1;
    if (!w) w = 1;
    if (!h) h = 1;
    uint32_t pw = (uint32_t)fminf(MAX_IMAGE_DIM, fmaxf(1, roundf(w * scale)));
    uint32_t ph = (uint32_t)fminf(MAX_IMAGE_DIM, fmaxf(1, roundf(h * scale)));
    if (pw != g->px_w || ph != g->px_h) {
        BITMAPINFO info = { .bmiHeader = {
            .biSize = sizeof(BITMAPINFOHEADER), .biWidth = (LONG)pw, .biHeight = -(LONG)ph,
            .biPlanes = 1, .biBitCount = 32, .biCompression = BI_RGB
        }};
        void *pixels = NULL;
        HBITMAP next = CreateDIBSection(c->dc, &info, DIB_RGB_COLORS, &pixels, NULL, 0);
        if (!next) return false;
        if (!SelectObject(c->dc, next)) {
            DeleteObject(next);
            return false;
        }
        if (c->bitmap) DeleteObject(c->bitmap);
        c->bitmap = next;
        c->pixels = pixels;
        c->presented = false;
        g->target_fresh = false;
        g->px_w = pw;
        g->px_h = ph;
    }
    c->kx = (float)pw / w;
    c->ky = (float)ph / h;
    g->width_pt = w;
    g->height_pt = h;
    g->scale = scale;
    ui_text_set_scale(g->text, scale);
    return true;
}

void ui_gpu_destroy(UiGpu *g) {
    if (!software(g)) return bw_d3d_destroy(g);
    Canvas *c = (Canvas *)g;
    if (g->surf.hwnd) RemoveWindowSubclass(g->surf.hwnd, repaint, (UINT_PTR)c);
    if (c->dc) DeleteDC(c->dc);
    if (c->bitmap) DeleteObject(c->bitmap);
    if (g->text) ui_text_destroy(g->text);
    free(g->glyphs);
    free(g->clips);
    free(c);
}

UiGpu *ui_gpu_create(const UiWinSurface *surf, uint32_t w, uint32_t h, float scale) {
    if (!surf || surf->kind != UI_WIN_SURFACE_HWND || surf->prefer_warp ||
        surf->is_overlay || bw_use_d3d12()) return bw_d3d_create(surf, w, h, scale);
    Canvas *c = calloc(1, sizeof(*c));
    if (!c) return NULL;
    UiGpu *g = &c->gpu;
    g->surf = *surf;
    g->theme_light = surf->theme_light;
    c->dc = CreateCompatibleDC(NULL);
    g->text = ui_text_create(scale);
    g->glyphs = malloc(MAX_GLYPHS * sizeof(GlyphInst));
    g->clips = malloc(MAX_CLIPS * sizeof(ClipRect));
    if (!c->dc || !g->text || !g->glyphs || !g->clips ||
        !ui_gpu_resize(g, w, h, scale) ||
        !SetWindowSubclass(surf->hwnd, repaint, (UINT_PTR)c, (DWORD_PTR)c)) {
        ui_gpu_destroy(g);
        return bw_d3d_create(surf, w, h, scale);
    }
    for (int i = 0; i < 256; i++) c->decode[i] = ui_win_srgb_to_lin((uint8_t)i);
    for (int i = 0; i <= 16384; i++) c->encode[i] = lin_to_srgb_u8(i / 16384.f);
    ui_gpu_refresh_cleartype();
    return g;
}

// BWinfo uses no texture uploads. Decline these explicitly to avoid initiating
// the native device-recovery path on a CPU surface.
uint32_t ui_gpu_upload_image(UiGpu *g, uint32_t id, const uint8_t *rgba,
                             uint64_t len, uint32_t w, uint32_t h) {
    return software(g) ? 0 : bw_d3d_upload(g, id, rgba, len, w, h);
}

bool ui_gpu_upload_external_pixels(UiGpu *g, uint32_t id, const uint8_t *pixels,
                                   uint64_t len, uint32_t w, uint32_t h,
                                   uint32_t stride, uint32_t order) {
    return !software(g) && bw_d3d_external(g, id, pixels, len, w, h, stride, order);
}

uint64_t ui_gpu_read_pixels(UiGpu *g, uint8_t *dst, uint64_t cap) {
    if (!software(g)) return bw_d3d_read(g, dst, cap);
    if (!dst || !cap) return ((uint64_t)g->px_w << 32) | g->px_h;
    size_t n = (size_t)g->px_w * g->px_h * 4;
    if (!g->target_fresh || cap < n) return 0;
    memcpy(dst, ((Canvas *)g)->pixels, n);
    return n;
}

bool ui_gpu_save_png(UiGpu *g, const char *path) {
    if (!software(g)) return bw_d3d_save(g, path);
    if (!path || !*path || !g->target_fresh) return false;
    size_t bytes = (size_t)g->px_w * g->px_h * 4;
    uint8_t *rgba = malloc(bytes);
    if (!rgba) return false;
    ui_gpu_read_pixels(g, rgba, bytes);
    for (size_t i = 0; i < bytes; i += 4) {
        uint8_t b = rgba[i];
        rgba[i] = rgba[i+2];
        rgba[i+2] = b;
    }
    bool ok = write_png_rgba(path, rgba, g->px_w, g->px_h);
    free(rgba);
    return ok;
}

#include "windows-software-raster.h"


// Visit the same base/overlay draw bands as draw_layer(). BWinfo emits a
// small number of bands, so scanning the original arrays avoids allocating
// and copying a second set of instances and a vertex upload ring.
uint64_t ui_gpu_render(
    UiGpu *g, const QuadInst *qs, uint32_t nq, const TriInst *ts, uint32_t nt,
    const TextRun *runs, uint32_t nr, const uint8_t *text, uint64_t text_len,
    const StrokeInst *ss, uint32_t ns, const ImageInst *imgs, uint32_t ni,
    const ClipRect *clips, uint32_t nc, float sidebar, uint64_t flags
) {
    if (!software(g)) {
        return bw_d3d_render(g, qs, nq, ts, nt, runs, nr, text, text_len,
                             ss, ns, imgs, ni, clips, nc, sidebar, flags);
    }
    uint64_t start = now_us();
    Canvas *c = (Canvas *)g;
    if (!qs) nq = 0;
    if (!ts) nt = 0;
    if (!ss) ns = 0;
    if (!runs || !text) nr = 0;
    if (!clips) nc = 0;
    if (nc > MAX_CLIPS) nc = MAX_CLIPS;
    if (nc) memcpy(g->clips, clips, nc * sizeof(*clips));
    c->clip_count = nc;
    uint32_t prefix = g->icon_run_prefix < nr ? g->icon_run_prefix : nr;
    g->icon_run_prefix = 0;
    bool os_ct;
    int env;
    ct_read_cfg(&os_ct, &c->bgr, &c->contrast, &env);
    bool ct = env == 1 || (env != 0 && os_ct);
    ui_text_set_cleartype(g->text, ct);
    ui_text_begin_frame(g->text);
    if (ct) ui_text_set_ct_mask(g->text, g->glyph_ct_bits, MAX_GLYPHS);

    uint32_t masks[2][UI_BAND_MASK_WORDS] = {0};
    for (uint32_t i = 0; i < nq; i++)
        ui_band_mask_set(masks[!!(qs[i].flags & UI_FLAG_OVERLAY)], ui_draw_band(qs[i].flags));
    for (uint32_t i = 0; i < nt; i++)
        ui_band_mask_set(masks[!!(ts[i].meta[1] & UI_FLAG_OVERLAY)], ui_tri_band(ts+i));
    for (uint32_t i = 0; i < ns; i++)
        ui_band_mask_set(masks[!!(ss[i].meta[2] & UI_STROKE_OVERLAY)], ui_stroke_band(ss+i));
    for (uint32_t i = 0; i < nr; i++)
        ui_band_mask_set(masks[!!(runs[i].align & UI_RUN_OVERLAY)], ui_run_band(runs+i));

    if (!nq || !quad_clears_canvas(c, qs[0], ui_band_mask_next(masks[0], 0))) {
        uint32_t clear = g->theme_light ? 0xffecececu : 0xff161618u;
        size_t count = (size_t)g->px_w * g->px_h;
        for (size_t i = 0; i < count; i++) c->pixels[i] = clear;
        if (sidebar > 0 && isfinite(sidebar)) {
            QuadInst rail = { .rect = {0, 0, sidebar, g->height_pt},
                .fill = ui_f16x4(c->decode[24], c->decode[24], c->decode[26], 1) };
            draw_quad(c, rail);
        }
    }

    for (unsigned layer = 0; layer < 2; layer++) {
        uint32_t *mask = masks[layer];
        for (unsigned band = ui_band_mask_next(mask,0); band <= UI_MAX_DRAW_BAND;
             band = ui_band_mask_next(mask,band+1)) {
            for (uint32_t i = 0; i < nq; i++) {
                uint32_t f = qs[i].flags;
                if (!!(f & UI_FLAG_OVERLAY) == layer && ui_draw_band(f) == band &&
                    inst_clip_ok(f,nc)) draw_quad(c,qs[i]);
            }
            for (uint32_t i = 0; i < nt; i++) {
                if (!!(ts[i].meta[1] & UI_FLAG_OVERLAY) == layer && ui_tri_band(ts+i) == band &&
                    clip_ok(ts[i].meta[0],nc)) draw_triangle(c,ts+i);
            }
            for (uint32_t i = 0; i < ns; i++) {
                if (!!(ss[i].meta[2] & UI_STROKE_OVERLAY) == layer && ui_stroke_band(ss+i) == band &&
                    clip_ok(ss[i].meta[0],nc)) draw_stroke(c,ss+i);
            }
            if (!nr) continue;
            // The shell prepends lowered icons. Shape caller text first and
            // paint icons behind it, preserving the kit's text priority.
            uint32_t n = ui_text_shape_band(g->text, runs+prefix, nr-prefix, text, text_len,
                layer, band, g->glyphs, 0, MAX_GLYPHS, g->clips, &c->clip_count, MAX_CLIPS, nc);
            uint32_t icons = prefix ? ui_text_shape_band(g->text, runs, prefix, text, text_len,
                layer, band, g->glyphs, n, MAX_GLYPHS, g->clips, &c->clip_count, MAX_CLIPS, nc) : 0;
            const uint8_t *atlas = ui_text_atlas(g->text);
            const uint8_t *rgb = ct ? ui_text_atlas_rgba(g->text) : NULL;
            for (uint32_t i = n; i < n+icons; i++) draw_glyph(c, g->glyphs+i, atlas, NULL);
            for (uint32_t i = 0; i < n; i++)
                draw_glyph(c, g->glyphs+i, atlas, glyph_ct_get(g->glyph_ct_bits,i) ? rgb : NULL);
        }
    }
    ui_text_set_ct_mask(g->text, NULL, 0);
    g->target_fresh = true;
    c->presented = false;
    if (!(flags & UI_PRESENT_OFFSCREEN)) {
        HWND hwnd = g->surf.hwnd;
        HDC dc = hwnd ? GetDC(hwnd) : NULL;
        if (!dc) return 0;
        c->presented = present(c, dc);
        ReleaseDC(hwnd, dc);
        if (!c->presented) return 0;
    }
    uint64_t elapsed = now_us() - start;
    return elapsed ? elapsed : 1;
}
