// CPU equivalents of the pipelines used by ui_app.blood. Blood's geometry
// is in points, glyph positions in physical pixels, inks linear-premultiplied.
static inline Color unpack4(blood_f16x4 v) {
    float f[4];
    unpack_f16x4_cpu(&v, f);
    return (Color){ f[0], f[1], f[2], f[3] };
}

static inline Point unpack2(blood_f16x2 v) {
    float f[2];
    unpack_f16x2_cpu(&v, f);
    return (Point){ f[0], f[1] };
}

static inline float sat(float x) { return x > 0 ? (x < 1 ? x : 1) : 0; }
static inline float dot(Point p, Point q) { return p.x*q.x + p.y*q.y; }
static inline float cross(Point p, Point q) { return p.x*q.y - p.y*q.x; }
static inline float norm(Point v) { return sqrtf(dot(v, v)); }
static inline float peak(Color v) { return fmaxf(fmaxf(v.x, v.y), fmaxf(v.z, v.w)); }

static inline uint32_t gamma_byte(Canvas *c, float x) {
    return c->encode[(unsigned)(sat(x) * 16384 + 0.5f)];
}

static inline uint32_t pack(Canvas *c, Color v) {
    return 0xff000000u | gamma_byte(c, v.x) << 16 |
           gamma_byte(c, v.y) << 8 | gamma_byte(c, v.z);
}

static inline Color background(Canvas *c, uint32_t px) {
    return (Color){ c->decode[(px >> 16) & 255], c->decode[(px >> 8) & 255],
                    c->decode[px & 255], 1 };
}

static inline void blend(Canvas *c, uint32_t *px, Color ink, float cov) {
    float alpha = ink.w * cov;
    if (alpha > 0.0005f) {
        Color out = ink * cov;
        if (alpha != 1) out += background(c, *px) * (1.f - alpha);
        *px = pack(c, out);
    }
}

typedef struct {
    int left, top, right, bottom;
    blood_f32x4 box, radii;
    bool rounded;
} Bounds;

static inline int bound(float v, uint32_t limit) {
    return v > 0 ? (int)(v < limit ? v : limit) : 0;
}

static Bounds bounds(Canvas *c, float x0, float y0, float x1, float y1, ClipRect clip) {
    blood_f32x4 r = clip.rect;
    bool clipped = r.x || r.y || r.z || r.w;
    if (clipped) {
        if (!(r.z > 0 && r.w > 0)) return (Bounds){0};
        x0 = fmaxf(x0, r.x);
        y0 = fmaxf(y0, r.y);
        x1 = fminf(x1, r.x + r.z);
        y1 = fminf(y1, r.y + r.w);
    }
    return (Bounds){
        bound(ceilf(x0 * c->kx - .5f), c->gpu.px_w),
        bound(ceilf(y0 * c->ky - .5f), c->gpu.px_h),
        bound(floorf(x1 * c->kx + .5f), c->gpu.px_w),
        bound(floorf(y1 * c->ky + .5f), c->gpu.px_h),
        r, clip.radii, clipped && peak(clip.radii) > .01f
    };
}

static inline ClipRect clip_at(Canvas *c, uint32_t ix) {
    return ix < c->clip_count ? c->gpu.clips[ix] : (ClipRect){0};
}

static inline Point sample_at(Canvas *c, int x, int y) {
    return (Point){ (x + .5f) / c->kx, (y + .5f) / c->ky };
}

static inline float clip_alpha(Canvas *c, const Bounds *b, Point pt) {
    if (!b->rounded) return 1;
    Point a = pt - b->box.xy, z = b->box.zw - a;
    float d = fminf(fminf(a.x, a.y), fminf(z.x, z.y));
    for (int i = 0; i < 4; i++) {
        float r = b->radii[i];
        Point v = {i == 0 || i == 3 ? a.x : z.x, i < 2 ? a.y : z.y};
        if (v.x < r && v.y < r) d = fminf(d, r - norm(v - r));
    }
    return sat(.5f + d * c->gpu.scale);
}

static inline float rounded_distance(Point p, Point half, Color radii, bool smooth) {
    float r = radii[p.y > 0 ? (p.x > 0 ? 2 : 3) : (p.x > 0 ? 1 : 0)];
    float lim = fminf(half.x, half.y);
    r = fminf(r, lim);
    float x = fabsf(p.x) - half.x, y = fabsf(p.y) - half.y;
    if (x <= -r || y <= -r) return fmaxf(x, y);
    x += r;
    y += r;
    if (smooth && r > 1.5f && r < lim * .95f) {
        float t = sat((r/lim - .55f) * 2.5f);
        float e = 2.7f - .7f*t*t*(3-2*t);
        return powf(powf(x, e) + powf(y, e), 1.f/e) - r;
    }
    return sqrtf(x*x + y*y) - r;
}

// Both startup and dashboard normally begin with an opaque root. Skip the
// theme clear and default rail only when the existing flat span covers the DIB.
static bool quad_clears_canvas(Canvas *c, QuadInst q, unsigned first_band) {
    if (q.kind != 0 || (q.flags & UI_FLAG_OVERLAY) || ui_draw_band(q.flags) != first_band ||
        !inst_clip_ok(q.flags, c->clip_count) || !(q.rect.z > 0 && q.rect.w > 0)) return false;
    snap_hairline_quads(&q, 1, c->kx, c->ky);
    if (q.rect.x != 0 || q.rect.y != 0 || q.rect.z != c->gpu.width_pt ||
        q.rect.w != c->gpu.height_pt || unpack4(q.fill).w != 1 ||
        peak(unpack4(q.radii)) != 0 || unpack4(q.border).x != 0) return false;
    ClipRect clip = (q.flags & UI_FLAG_CLIP_INDEX) ? clip_at(c, q.flags >> 16) : (ClipRect){.rect=q.clip};
    Bounds b = bounds(c, 0, 0, q.rect.z, q.rect.w, clip);
    return !b.rounded && !b.left && !b.top && b.right == (int)c->gpu.px_w &&
           b.bottom == (int)c->gpu.px_h && (b.bottom - .5f) / c->ky <= q.rect.w;
}

typedef struct { int left, right; } QuadSpan;

static QuadSpan quad_span(Canvas *c, Bounds b, float left, float right, float edge) {
    int l = bound(ceilf((left + edge) * c->kx - .5f), c->gpu.px_w);
    int r = bound(floorf((right - edge) * c->kx + .5f), c->gpu.px_w);
    return (QuadSpan){ l < b.left ? b.left : l, r > b.right ? b.right : r };
}

static void draw_quad(Canvas *c, QuadInst q) {
    if (!(q.rect.z > 0 && q.rect.w > 0)) return;
    snap_hairline_quads(&q, 1, c->kx, c->ky);
    Color fill = unpack4(q.fill), ink = unpack4(q.second_ink), radii = unpack4(q.radii);
    Color sh = unpack4(q.shadow);
    float bw = unpack4(q.border).x;
    bool shadow = q.kind == 0 && sh.x > .01f && sh.w > .001f;
    float pad = shadow ? sh.x * 2.4f + fabsf(sh.y) + 2 : 0;
    ClipRect clip = (q.flags & UI_FLAG_CLIP_INDEX) ? clip_at(c, q.flags >> 16) : (ClipRect){.rect=q.clip};
    Point lo = q.rect.xy, hi = lo + q.rect.zw;
    Bounds b = bounds(c, lo.x-pad, lo.y-pad, hi.x+pad, hi.y+pad, clip);
    if (b.left >= b.right || b.top >= b.bottom) return;
    Point half = q.rect.zw * .5f, center = lo + half;
    float scale = c->gpu.scale, rmax = peak(radii);
    uint32_t solid = pack(c, fill);
    // Most dashboard pixels are flat interiors. Only shade the perimeter.
    bool flat = !b.rounded && q.kind == 0 && fill.w >= 1;
    float inset = (bw > .01f ? bw : 0) + .5f/scale;
    if (rmax <= .01f && bw <= .01f) inset = 0;
    QuadSpan empty = {b.right, b.right}, middle = empty, corner = empty;
    if (flat) {
        middle = quad_span(c, b, lo.x, hi.x, inset);
        if (rmax > inset) corner = quad_span(c, b, lo.x, hi.x, rmax + inset);
    }
    for (int y = b.top; y < b.bottom; y++) {
        uint32_t *row = c->pixels + (size_t)y * c->gpu.px_w;
        float py = (y + .5f) / c->ky;
        float dy = fminf(py-lo.y, hi.y-py);
        QuadSpan span = dy >= inset ? (dy >= rmax ? middle : corner) : empty;
        for (int x = b.left; x < b.right;) {
            if (x == span.left && span.right > span.left) {
                for (; x < span.right; x++) row[x] = solid;
                continue;
            }
            Point pt = {(x + .5f) / c->kx, py}, p = pt - center;
            float d = rounded_distance(p, half, radii, (q.flags & 1) != 0);
            float cov = rmax > .01f ? sat(.5f - d*scale) : (float)(d <= 0);
            Color color = fill;
            if (q.kind == 5) {
                float t = sh.x > .5f ? (pt.y-lo.y)/q.rect.w : (pt.x-lo.x)/q.rect.z;
                color += (ink - color)*sat(t);
            }
            color *= cov;
            if (bw > .01f && ink.w > 0 && q.kind != 5) {
                float ring = sat(cov - sat(.5f - (d+bw)*scale));
                color = ink * ring + fill * fmaxf(0, cov - ink.w * ring);
            }
            if (shadow && cov < 1) {
                p.y -= sh.y;
                float dist = rounded_distance(p, half, radii, false);
                color.w += (1-cov) * sh.w * .5f * erfcf(dist / fmaxf(.7071f, .7071f*sh.x));
            }
            blend(c, row+x, color, clip_alpha(c, &b, pt));
            x++;
        }
    }
}

static void draw_triangle(Canvas *c, const TriInst *tri) {
    Point v[] = {tri->a, tri->b, tri->c};
    Point e[] = {v[1]-v[0], v[2]-v[1], v[0]-v[2]};
    float area = cross(e[0], v[2]-v[0]);
    if (fabsf(area) < 1e-5f) return;
    float sign = area > 0 ? 1 : -1;
    float k[3];
    Point lo = v[0], hi = v[0];
    for (int i = 0; i < 3; i++) {
        k[i] = c->gpu.scale / fmaxf(norm(e[i]), 1e-5f);
        lo.x = fminf(lo.x, v[i].x); lo.y = fminf(lo.y, v[i].y);
        hi.x = fmaxf(hi.x, v[i].x); hi.y = fmaxf(hi.y, v[i].y);
    }
    Bounds b = bounds(c, lo.x-1, lo.y-1, hi.x+1, hi.y+1, clip_at(c, tri->meta[0]));
    Color a = unpack4(tri->ink_a), mid = unpack4(tri->ink_b), z = unpack4(tri->ink_c);
    for (int y = b.top; y < b.bottom; y++) {
        uint32_t *row = c->pixels + (size_t)y*c->gpu.px_w;
        for (int x = b.left; x < b.right; x++) {
            Point pt = sample_at(c, x, y);
            float w[3], cov = 1;
            for (int i = 0; i < 3; i++) {
                float d = sign * cross(e[i], pt-v[i]);
                if (tri->meta[1] & (8u << i)) {
                    bool top = e[i].y*sign < 0 || (e[i].y == 0 && e[i].x*sign > 0);
                    if (d < 0 || (d == 0 && !top)) cov = 0;
                } else cov = fminf(cov, .5f + d*k[i]);
                if (cov <= 0) break;
                w[i] = fmaxf(0, d);
            }
            if (cov <= 0) continue;
            Color ink = (a*w[1] + mid*w[2] + z*w[0]) / (w[0]+w[1]+w[2]);
            blend(c, row+x, ink, cov*clip_alpha(c, &b, pt));
        }
    }
}


// The dashboard emits lines as midpoint quadratics, plus circular chart markers.
static void draw_stroke(Canvas *c, const StrokeInst *s) {
    Point start = s->ctrl.xy, end = s->end_w.xy;
    float hw = s->end_w.z, len = s->end_w.w, pad = hw + 1;
    Color ink = unpack4(s->ink), arc = unpack4(s->arc);
    float a0 = s->ctrl.z, sweep = s->ctrl.w-a0;
    bool ring = s->meta[3] == 2, round_cap = s->meta[2] & 1;
    Point lo = {fminf(start.x,end.x), fminf(start.y,end.y)};
    Point hi = {fmaxf(start.x,end.x), fmaxf(start.y,end.y)};
    if (ring) {
        lo = start-end.x;
        hi = start+end.x;
    }
    Bounds b = bounds(c, lo.x-pad, lo.y-pad, hi.x+pad, hi.y+pad, clip_at(c, s->meta[0]));
    Point line = end-start;
    float inv = 1.f / fmaxf(dot(line,line), 1e-8f);
    float aa = .75f / fmaxf(c->gpu.scale,1);
    for (int y = b.top; y < b.bottom; y++) {
        uint32_t *row = c->pixels + (size_t)y*c->gpu.px_w;
        for (int x = b.left; x < b.right; x++) {
            Point pt = sample_at(c, x, y), v = pt-start;
            float d, t;
            if (ring) {
                d = fabsf(norm(v) - end.x);
                float angle = fmodf(atan2f(v.y, v.x) - a0, 6.2831853f);
                if (sweep >= 0 && angle < 0) angle += 6.2831853f;
                if (sweep < 0 && angle > 0) angle -= 6.2831853f;
                t = sweep ? angle/sweep : 0;
                if (t < arc.x || t > arc.y) {
                    if (!round_cap) continue;
                    float a = a0 + sweep * arc.x, z = a0 + sweep * arc.y;
                    d = fminf(norm(v-end.x*(Point){cosf(a),sinf(a)}),
                              norm(v-end.x*(Point){cosf(z),sinf(z)}));
                }
            } else {
                t = dot(v,line)*inv;
                if (!round_cap && (t < arc.x || t > arc.y)) continue;
                t = fmaxf(arc.x, fminf(arc.y,t));
                d = norm(v-line*t);
            }
            float cov = sat(.5f + (hw-d)/aa);
            if (cov <= 0) continue;
            if ((s->meta[2] & 16) && arc.w > .01f) {
                float phase = t*len/arc.w;
                if (phase - floorf(phase) > s->meta[1]/255.f) continue;
            }
            if (arc.z > .01f) {
                float fade = sat((t-arc.x)*len*c->gpu.scale/arc.z);
                cov *= fade*fade;
            }
            blend(c, row+x, ink, cov * clip_alpha(c, &b, pt));
        }
    }
}

// Same transfer as the grayscale and ClearType shaders, cached per ink to
// avoid repeated power functions across the pixels in a DirectWrite run.
static float glyph_transfer(float a, float lum, float ink, float bg, float gamma) {
    float base = bg == .94f ? .8688994f : .00489631f;
    if (fabsf(lum-base) < .02f) return a;
    float mid = gamma == 1 ? bg + (ink-bg)*a :
        powf(powf(bg,gamma)*(1-a) + powf(ink,gamma)*a, 1.f/gamma);
    float target = mid <= .04045f ? mid/12.92f : powf((mid+.055f)/1.055f,2.4f);
    return sat((target-base)/(lum-base));
}

static const float *transfer_table(Canvas *c, Color col, uint32_t pol, uint32_t contrast) {
    float lum = sat((.2126f*col.x + .7152f*col.y + .0722f*col.z)/fmaxf(col.w,1e-6f));
    unsigned gray = gamma_byte(c, lum);
    uint32_t key = (contrast << 10) | (pol << 8) | gray;
    unsigned slot = (gray*13 + pol*7 + (contrast > 1000)*5) % 32;
    float *table = c->coverage[slot];
    if (c->keys[slot] != key) {
        c->keys[slot] = key;
        float gamma = contrast * .001f;
        float ink = gray/255.f;
        float t = sat((ink-.35f)/.30f);
        float weight = pol == 1 ? 0 : pol == 2 ? 1 : t*t*(3-2*t);
        for (int j = 0; j < 256; j++) {
            float a = j/255.f;
            if (weight == 0) table[j] = glyph_transfer(a, lum, ink, .94f, gamma);
            else if (weight == 1) table[j] = glyph_transfer(a, lum, ink, .06f, gamma);
            else table[j] = (1-weight)*glyph_transfer(a, lum, ink, .94f, gamma)
                          + weight*glyph_transfer(a, lum, ink, .06f, gamma);
        }
    }
    return table;
}

static float glyph_sample(const uint8_t *atlas, int x, int y, int w, int h) {
    return (unsigned)x < (unsigned)w && (unsigned)y < (unsigned)h ?
        atlas[y*UI_ATLAS_DIM + x] : 0;
}

static void draw_glyph(Canvas *c, const GlyphInst *gl, const uint8_t *atlas, const uint8_t *ct) {
    Point uv = unpack2(gl->uv_pos)*UI_ATLAS_DIM, span = unpack2(gl->uv_size)*UI_ATLAS_DIM;
    Point size = unpack2(gl->size), pos = gl->pos;
    if (!(size.x > 0 && size.y > 0 && span.x > 0 && span.y > 0 &&
          uv.x >= 0 && uv.y >= 0 && uv.x+span.x <= UI_ATLAS_DIM &&
          uv.y+span.y <= UI_ATLAS_DIM)) return;
    Point origin = {floorf(pos.x), floorf(pos.y)};
    bool exact = pos.x == origin.x && pos.y == origin.y && size.x == span.x && size.y == span.y;
    if (!exact) ct = NULL;
    Point far_edge = pos + size;
    ClipRect clip = clip_at(c, gl->clip_ix & 65535);
    Bounds b = bounds(c, origin.x/c->kx, origin.y/c->ky,
                      ceilf(far_edge.x)/c->kx, ceilf(far_edge.y)/c->ky, clip);
    if (b.left >= b.right || b.top >= b.bottom) return;
    Color col = unpack4(gl->color);
    const float *lut = transfer_table(c, col, gl->clip_ix >> 30, ct ? c->contrast : 1000);
    unsigned feather = (gl->clip_ix >> 16) & 0x3fff;
    unsigned offset = (unsigned)uv.y * UI_ATLAS_DIM + (unsigned)uv.x;
    atlas += offset;
    if (ct) ct += 4*offset;
    unsigned red = c->bgr ? 2 : 0, blue = 2 - red;
    for (int y = b.top; y < b.bottom; y++) {
        uint32_t *row = c->pixels + (size_t)y*c->gpu.px_w;
        float py = (y + .5f) / c->ky;
        float fade = 1;
        if (feather && clip.rect.w > 0) {
            float dy = py - clip.rect.y;
            fade = sat(fminf(dy,clip.rect.w-dy)*64/feather);
            if (fade <= 0) continue;
        }
        // Pixel-aligned glyphs walk consecutive atlas texels, even if clipped.
        unsigned ix = exact ? (unsigned)(y-origin.y)*UI_ATLAS_DIM + (unsigned)(b.left-origin.x) : 0;
        for (int x = b.left; x < b.right; x++, ix++) {
            float cov = fade;
            if (b.rounded) cov *= clip_alpha(c, &b, (Point){(x + .5f) / c->kx, py});
            if (cov <= 0) continue;
            if (ct) {
                const uint8_t *p = ct + ix*4;
                if (!(p[0] | p[1] | p[2])) continue;
                Color mask = {lut[p[red]], lut[p[1]], lut[p[blue]], 1};
                mask *= cov;
                row[x] = pack(c, col*mask + background(c,row[x])*(1.f - col.w*mask));
            } else if (exact) {
                blend(c, row+x, col, lut[atlas[ix]]*cov);
            } else {
                Point f = (((Point){x+.5f, y+.5f} - pos)*span/size) - .5f;
                int u = (int)floorf(f.x), v = (int)floorf(f.y);
                float a = f.x-u, btm = f.y-v;
                float top = (1-a)*glyph_sample(atlas,u,v,span.x,span.y)
                          + a*glyph_sample(atlas,u+1,v,span.x,span.y);
                float low = (1-a)*glyph_sample(atlas,u,v+1,span.x,span.y)
                          + a*glyph_sample(atlas,u+1,v+1,span.x,span.y);
                unsigned sample = (unsigned)(top*(1-btm)+low*btm+.5f);
                blend(c, row+x, col, lut[sample]*cov);
            }
        }
    }
}
