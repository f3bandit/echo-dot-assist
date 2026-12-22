/* Data Storm's simulation and atlas (storm.h).  A line-by-line port of DataStorm.java (the Kiosk Satellite plugin),
 * with Android's Canvas replaced by a small rasterizer of its own for the atlas: anti-aliased circles, squares, their
 * outlines and empty hexagons, and the glow as Android's shadow layer draws it (a Gaussian copy of each bit under it,
 * sigma = radius * 0.57735 + 0.5 as Skia converts it). */
#include "storm.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define MAX_PACKETS 4000
#define DEPTHS      8
#define VARIANTS    8
#define ATLAS_MAX   4096
#define MAX_SIZES   9                   /* cluster sizes 2..10 */

struct pattern { float size; int x0, y0, x1, y1; };
struct packet { float x, y, vx, vy, speed; int level, size; struct pattern *pt; };

struct storm {
    struct storm_settings cfg;
    float world_w, world_h, scale;
    int min_n, max_n;
    uint32_t rng;
    uint8_t *atlas; int aw, ah;
    struct pattern pat[DEPTHS][MAX_SIZES][VARIANTS];
    struct packet *pk; int n;
};

/* --- settings --- */

void storm_defaults(struct storm_settings *s)
{
    memset(s, 0, sizeof *s);
    s->packets = 170; s->cluster = 6; s->bit = 5; s->speed = 1; s->direction = 0;
    s->hexes = 0.17f; s->reshuffle = 0.01f; s->depth = 1; s->glow = 0; s->mixed = 0;
    s->color = 0xFF0000; s->background = 0x000000; s->zoom = 1;
}

static int pick(const char *v, const char *const *names, int n)
{
    for (int i = 0; i < n; i++) if (!strcmp(v, names[i])) return i;
    return -1;
}
static int boolv(const char *v) { return !strcmp(v, "true") ? 1 : !strcmp(v, "false") ? 0 : -1; }
static int colour(const char *v, uint32_t *out)
{
    if (v[0] != '#' || strlen(v) != 7) return -1;
    char *e; unsigned long c = strtoul(v + 1, &e, 16);
    if (*e) return -1;
    *out = (uint32_t)c; return 0;
}

int storm_set(struct storm_settings *s, const char *k, const char *v)
{
    static const char *const sizes[] = { "Small", "Medium", "Large", "Huge" };
    static const char *const bits[] = { "Fine", "Normal", "Bold", "Chunky" };
    static const char *const speeds[] = { "Drift", "Calm", "Normal", "Quick", "Rush" };
    static const char *const dirs[] = { "All four ways", "Sideways only", "Up and down only" };
    static const char *const shapes[] = { "Circles", "Rings", "Squares", "Square outlines" };
    static const char *const hexes[] = { "None", "A few", "Some", "Lots" };
    static const char *const reshuf[] = { "Off", "Slow", "Normal", "Fast" };
    static const char *const zooms[] = { "Off (100%)", "75%", "50%", "33%", "25%" };
    int i;
    if (!strcmp(k, "packets")) {
        char *e; double d = strtod(v, &e);
        if (e == v || !isfinite(d)) return -1;
        s->packets = d < 50 ? 50 : d > 2000 ? 2000 : (int)d; return 0;
    }
    if (!strcmp(k, "clusterSize")) { if ((i = pick(v, sizes, 4)) < 0) return -1; s->cluster = 4 + 2 * i; return 0; }
    if (!strcmp(k, "bitSize")) { if ((i = pick(v, bits, 4)) < 0) return -1; s->bit = 3 + 2 * i; return 0; }
    if (!strcmp(k, "speed")) { static const float f[] = { 0.5f, 0.75f, 1, 1.4f, 2 }; if ((i = pick(v, speeds, 5)) < 0) return -1; s->speed = f[i]; return 0; }
    if (!strcmp(k, "direction")) { if ((i = pick(v, dirs, 3)) < 0) return -1; s->direction = i; return 0; }
    if (!strcmp(k, "shape")) { if ((i = pick(v, shapes, 4)) < 0) return -1; s->square = i >= 2; s->hollow = i == 1 || i == 3; return 0; }
    if (!strcmp(k, "hexes")) { static const float f[] = { 0, 0.08f, 0.17f, 0.3f }; if ((i = pick(v, hexes, 4)) < 0) return -1; s->hexes = f[i]; return 0; }
    if (!strcmp(k, "reshuffle")) { static const float f[] = { 0, 0.004f, 0.01f, 0.03f }; if ((i = pick(v, reshuf, 4)) < 0) return -1; s->reshuffle = f[i]; return 0; }
    if (!strcmp(k, "depth")) { if ((i = boolv(v)) < 0) return -1; s->depth = i; return 0; }
    if (!strcmp(k, "glow")) { if ((i = boolv(v)) < 0) return -1; s->glow = i; return 0; }
    if (!strcmp(k, "mixedColours")) { if ((i = boolv(v)) < 0) return -1; s->mixed = i; return 0; }
    if (!strcmp(k, "color")) return colour(v, &s->color);
    if (!strcmp(k, "background")) return colour(v, &s->background);
    if (!strcmp(k, "zoom")) { static const float f[] = { 1, 0.75f, 0.5f, 0.33f, 0.25f }; if ((i = pick(v, zooms, 5)) < 0) return -1; s->zoom = f[i]; return 0; }
    return -1;
}

/* --- random: xorshift32 --- */

static uint32_t next(struct storm *st) { uint32_t x = st->rng; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return st->rng = x; }
static float frand(struct storm *st) { return (next(st) >> 8) * (1.0f / 16777216.0f); }
static float rnd(struct storm *st, float a, float b) { return a + frand(st) * (b - a); }
static int rnd_int(struct storm *st, int a, int b) { return a + (int)(next(st) % (uint32_t)(b - a + 1)); }

/* --- the atlas painter: a float RGBA (premultiplied) canvas for one pattern at a time --- */

struct canvas { float *p; int w, h; };

/* src-over one colour (straight r, g, b in 0..1, alpha a) through a coverage mask of the canvas' size */
static void blend_mask(struct canvas *c, const float *mask, int x0, int y0, int x1, int y1, float r, float g, float b, float a)
{
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            float m = mask[y * c->w + x] * a;
            if (m <= 0) continue;
            float *d = c->p + 4 * (y * c->w + x), k = 1 - m;
            d[0] = r * m + d[0] * k; d[1] = g * m + d[1] * k; d[2] = b * m + d[2] * k; d[3] = m + d[3] * k;
        }
}

static float clampf(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

/* distance from (px, py) to the segment (ax, ay)-(bx, by) */
static float seg_dist(float px, float py, float ax, float ay, float bx, float by)
{
    float dx = bx - ax, dy = by - ay, t = ((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy);
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    float ex = ax + t * dx - px, ey = ay + t * dy - py;
    return sqrtf(ex * ex + ey * ey);
}

enum { SH_CIRCLE, SH_RING, SH_SQUARE, SH_SQUARE_LINE, SH_HEX };

/* One bit's coverage (in canvas pixels, centre cx, cy, radius r, stroke sw) into mask over its box; returns the box */
static void shape_mask(float *mask, int w, int h, int kind, float cx, float cy, float r, float sw, int box[4])
{
    float pad = r + sw + 2;
    int x0 = (int)floorf(cx - pad), y0 = (int)floorf(cy - pad), x1 = (int)ceilf(cx + pad), y1 = (int)ceilf(cy + pad);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > w) x1 = w;
    if (y1 > h) y1 = h;
    float hx[7], hy[7];
    if (kind == SH_HEX)
        for (int k = 0; k < 7; k++) { double t = M_PI / 6 + (k % 6) * M_PI / 3; hx[k] = cx + r * (float)sin(t); hy[k] = cy - r * (float)cos(t); }
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            float px = x + 0.5f, py = y + 0.5f, dx = px - cx, dy = py - cy, v;
            switch (kind) {
            case SH_CIRCLE: v = clampf(r + 0.5f - sqrtf(dx * dx + dy * dy)); break;
            case SH_RING: v = clampf(sw / 2 + 0.5f - fabsf(sqrtf(dx * dx + dy * dy) - r)); break;
            case SH_SQUARE: v = clampf(r + 0.5f - fabsf(dx)) * clampf(r + 0.5f - fabsf(dy)); break;
            case SH_SQUARE_LINE: {
                float o = clampf(r + sw / 2 + 0.5f - fabsf(dx)) * clampf(r + sw / 2 + 0.5f - fabsf(dy));
                float i = clampf(r - sw / 2 + 0.5f - fabsf(dx)) * clampf(r - sw / 2 + 0.5f - fabsf(dy));
                v = clampf(o - i); break;
            }
            default: {
                float d = 1e9f;
                for (int k = 0; k < 6; k++) { float s = seg_dist(px, py, hx[k], hy[k], hx[k + 1], hy[k + 1]); if (s < d) d = s; }
                v = clampf(sw / 2 + 0.5f - d);
            }
            }
            mask[y * w + x] = v;
        }
    box[0] = x0; box[1] = y0; box[2] = x1; box[3] = y1;
}

/* Gaussian blur of the mask inside box, grown by 3 sigma, into out (both of the canvas' size); grows box */
static void blur_mask(const float *in, float *out, float *tmp, int w, int h, float sigma, int box[4])
{
    int rad = (int)ceilf(sigma * 3);
    float k[64]; if (rad > 31) rad = 31;
    float sum = 0;
    for (int i = -rad; i <= rad; i++) sum += k[i + rad] = expf(-(float)(i * i) / (2 * sigma * sigma));
    for (int i = 0; i <= 2 * rad; i++) k[i] /= sum;
    int x0 = box[0] - rad, y0 = box[1] - rad, x1 = box[2] + rad, y1 = box[3] + rad;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > w) x1 = w;
    if (y1 > h) y1 = h;
    for (int y = box[1]; y < box[3]; y++)
        for (int x = x0; x < x1; x++) {
            float s = 0;
            for (int i = -rad; i <= rad; i++) { int xx = x + i; if (xx >= box[0] && xx < box[2]) s += in[y * w + xx] * k[i + rad]; }
            tmp[y * w + x] = s;
        }
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            float s = 0;
            for (int i = -rad; i <= rad; i++) { int yy = y + i; if (yy >= box[1] && yy < box[3]) s += tmp[yy * w + x] * k[i + rad]; }
            out[y * w + x] = s;
        }
    for (int y = box[1]; y < box[3]; y++) for (int x = x0; x < x1; x++) tmp[y * w + x] = 0;
    box[0] = x0; box[1] = y0; box[2] = x1; box[3] = y1;
}

static void hsv_rgb(struct storm *st, float *r, float *g, float *b)
{
    float h = frand(st) * 6, x = 1 - fabsf(fmodf(h, 2) - 1);
    const float t[6][3] = { { 1, x, 0 }, { x, 1, 0 }, { 0, 1, x }, { 0, x, 1 }, { x, 0, 1 }, { 1, 0, x } };
    int i = (int)h; if (i > 5) i = 5;
    *r = roundf(t[i][0] * 255) / 255; *g = roundf(t[i][1] * 255) / 255; *b = roundf(t[i][2] * 255) / 255;
}

/* One cluster (DataStorm.paint): bits in staggered rows, lit as a connected blob grown from the middle.  px: canvas
 * pixels per dp */
static void paint(struct storm *st, struct canvas *c, float *mask, float *glowm, float *tmp, int n, float r, float light,
                  float cr, float cg, float cb, float px)
{
    int lit[MAX_SIZES + 2][MAX_SIZES + 2] = { { 0 } }, list[(MAX_SIZES + 2) * (MAX_SIZES + 2)], count = 0, mid = (n - 1) / 2;
    lit[mid][mid] = 1; list[count++] = mid * n + mid;
    int want = (int)roundf(n * n * rnd(st, 0.35f, 0.7f)); if (want < 2) want = 2;
    for (int guard = 0; count < want && guard < 400; guard++) {
        int kk = list[next(st) % (uint32_t)count], i = kk / n + rnd_int(st, -1, 1), j = kk % n + rnd_int(st, -1, 1);
        if (i >= 0 && j >= 0 && i < n && j < n && !lit[i][j]) { lit[i][j] = 1; list[count++] = i * n + j; }
    }
    float step = r * 2.35f, glow = st->cfg.glow ? r * 2.2f : 1;
    for (int b = 0; b < count; b++) {
        int i = list[b] / n, j = list[b] % n;
        float cx = glow + r + j * step + ((i % 2) ? step / 2 : 0), cy = glow + r + i * step * 0.87f;
        float a = rnd(st, 0.55f, 1) * light, aa = roundf(255 * a) / 255;
        int kind; float sw = 0;
        if (frand(st) < st->cfg.hexes) { kind = SH_HEX; sw = fmaxf(1, r * 0.3f); r *= 1.08f; }
        else if (st->cfg.hollow) { kind = st->cfg.square ? SH_SQUARE_LINE : SH_RING; sw = fmaxf(1, r * 0.35f); }
        else kind = st->cfg.square ? SH_SQUARE : SH_CIRCLE;
        int box[4];
        shape_mask(mask, c->w, c->h, kind, cx * px, cy * px, r * px, sw * px, box);
        if (kind == SH_HEX) r /= 1.08f;
        if (st->cfg.glow) {                                 /* the shadow layer: under the bit, its own alpha */
            int gb[4] = { box[0], box[1], box[2], box[3] };
            blur_mask(mask, glowm, tmp, c->w, c->h, glow * px * 0.57735f + 0.5f, gb);
            blend_mask(c, glowm, gb[0], gb[1], gb[2], gb[3], cr, cg, cb, roundf(255 * 0.9f * light) / 255);
            for (int y = gb[1]; y < gb[3]; y++) memset(glowm + y * c->w + gb[0], 0, sizeof(float) * (gb[2] - gb[0]));
        }
        blend_mask(c, mask, box[0], box[1], box[2], box[3], cr, cg, cb, aa);
        for (int y = box[1]; y < box[3]; y++) memset(mask + y * c->w + box[0], 0, sizeof(float) * (box[2] - box[0]));
    }
}

/* Lays the patterns out in the atlas (shelf packing, tallest first) and paints them.  -1: no memory */
static int build_atlas(struct storm *st, float shrink)
{
    const struct storm_settings *s = &st->cfg;
    float unit = 1.2f + fmaxf(1, fminf(10, s->bit)) * 0.55f, px = st->scale * shrink;
    int sizes = st->max_n - st->min_n + 1, x = 0, y = 0, row = 0, width = 0;
    for (int l = DEPTHS - 1; l >= 0; l--) {
        float depth = (l + 0.5f) / DEPTHS, r = unit * (0.55f + depth * 1.1f);
        for (int z = sizes - 1; z >= 0; z--) {
            int n = st->min_n + z;
            float step = r * 2.35f, glow = s->glow ? r * 2.2f : 1, size = ceilf(n * step + step / 2 + glow * 2);
            int slot = (int)ceilf(size * px) + 1, painted = (int)ceilf(size * px);
            for (int v = 0; v < VARIANTS; v++) {
                if (x + slot > ATLAS_MAX) { x = 0; y += row; row = 0; }
                struct pattern *p = &st->pat[l][z][v];
                p->size = size; p->x0 = x; p->y0 = y; p->x1 = x + painted; p->y1 = y + painted;
                x += slot; if (slot > row) row = slot;
                if (x > width) width = x;
            }
        }
    }
    int height = y + row;
    if (height > ATLAS_MAX && shrink > 0.3f) return build_atlas(st, shrink * 0.8f);
    if (height > ATLAS_MAX) height = ATLAS_MAX;
    st->aw = width > 0 ? width : 1; st->ah = height > 0 ? height : 1;
    st->atlas = calloc((size_t)st->aw * st->ah, 4);
    if (!st->atlas) return -1;
    /* one pattern's canvas at a time, the largest slot's size */
    int big = 0;
    for (int l = 0; l < DEPTHS; l++) for (int z = 0; z < sizes; z++) { struct pattern *p = &st->pat[l][z][0]; if (p->x1 - p->x0 > big) big = p->x1 - p->x0; }
    size_t cells = (size_t)big * big;
    struct canvas c = { calloc(cells, 4 * sizeof(float)), big, big };
    float *mask = calloc(cells, sizeof(float)), *glowm = calloc(cells, sizeof(float)), *tmp = calloc(cells, sizeof(float));
    if (!c.p || !mask || !glowm || !tmp) { free(c.p); free(mask); free(glowm); free(tmp); return -1; }
    for (int l = 0; l < DEPTHS; l++) {
        float depth = (l + 0.5f) / DEPTHS, r = unit * (0.55f + depth * 1.1f), light = 0.35f + depth * 0.65f;
        for (int z = 0; z < sizes; z++)
            for (int v = 0; v < VARIANTS; v++) {
                struct pattern *p = &st->pat[l][z][v];
                float cr, cg, cb;
                if (s->mixed) hsv_rgb(st, &cr, &cg, &cb);
                else { cr = ((s->color >> 16) & 255) / 255.0f; cg = ((s->color >> 8) & 255) / 255.0f; cb = (s->color & 255) / 255.0f; }
                int pw = p->x1 - p->x0, ph = p->y1 - p->y0;
                memset(c.p, 0, cells * 4 * sizeof(float));
                paint(st, &c, mask, glowm, tmp, st->min_n + z, r, light, cr, cg, cb, px);
                for (int yy = 0; yy < ph && p->y0 + yy < st->ah; yy++)
                    for (int xx = 0; xx < pw; xx++) {
                        const float *f = c.p + 4 * (yy * c.w + xx);
                        uint8_t *d = st->atlas + 4 * ((size_t)(p->y0 + yy) * st->aw + p->x0 + xx);
                        for (int k = 0; k < 4; k++) d[k] = (uint8_t)lroundf(clampf(f[k]) * 255);
                    }
            }
    }
    free(c.p); free(mask); free(glowm); free(tmp);
    return 0;
}

/* --- packets --- */

static float pick_depth(struct storm *st)
{
    if (!st->cfg.depth) return 0.35f + frand(st) * 0.65f;
    return powf(frand(st), 1.7f);                           /* far clusters outnumber near ones */
}

static void spawn(struct storm *st, struct packet *p, int scatter)
{
    float d = pick_depth(st);
    p->level = (int)(d * DEPTHS); if (p->level > DEPTHS - 1) p->level = DEPTHS - 1;
    p->size = rnd_int(st, st->min_n, st->max_n) - st->min_n;
    p->speed = (45 + frand(st) * 55) * (0.35f + d * 1.3f) * st->cfg.speed;
    int dir = st->cfg.direction, way = dir == 1 ? rnd_int(st, 0, 1) : dir == 2 ? 2 + rnd_int(st, 0, 1) : rnd_int(st, 0, 3);
    p->vx = way == 0 ? 1 : way == 1 ? -1 : 0;
    p->vy = way == 2 ? 1 : way == 3 ? -1 : 0;
    p->pt = &st->pat[p->level][p->size][next(st) % VARIANTS];
    float s = p->pt->size;
    if (scatter) { p->x = rnd(st, -s, st->world_w); p->y = rnd(st, -s, st->world_h); return; }
    /* enter from the edge it moves away from, somewhere along that edge */
    p->x = p->vx > 0 ? -s - rnd(st, 0, 200) : p->vx < 0 ? st->world_w + rnd(st, 0, 200) : rnd(st, -s / 2, st->world_w - s / 2);
    p->y = p->vy > 0 ? -s - rnd(st, 0, 200) : p->vy < 0 ? st->world_h + rnd(st, 0, 200) : rnd(st, -s / 2, st->world_h - s / 2);
}

static void reshuffle(struct storm *st, struct packet *p)
{
    struct pattern *v = st->pat[p->level][p->size], *nx = &v[next(st) % VARIANTS];
    if (nx == p->pt) nx = &v[(p->pt - v + 1) % VARIANTS];
    p->pt = nx;
}

struct storm *storm_new(const struct storm_settings *s, int w, int h, float density, uint32_t seed)
{
    struct storm *st = calloc(1, sizeof *st);
    if (!st) return NULL;
    st->cfg = *s;
    float zoom = fminf(1, fmaxf(0.25f, s->zoom)), d = density > 0 ? density : 1;
    st->scale = d * zoom;
    st->world_w = w / st->scale; st->world_h = h / st->scale;
    st->min_n = 2; st->max_n = s->cluster > 3 ? s->cluster : 3;
    if (st->max_n > MAX_SIZES + 1) st->max_n = MAX_SIZES + 1;
    st->rng = seed ? seed : (uint32_t)time(NULL) * 2654435761u | 1;
    if (build_atlas(st, 1) < 0) { storm_free(st); return NULL; }
    int count = (int)roundf(s->packets / (zoom * zoom));     /* the count is per screen at 100 %: zoomed out shows more */
    if (count > MAX_PACKETS) count = MAX_PACKETS;
    st->pk = calloc(count > 0 ? count : 1, sizeof *st->pk);
    if (!st->pk) { storm_free(st); return NULL; }
    st->n = count;
    for (int i = 0; i < count; i++) spawn(st, &st->pk[i], 1);
    return st;
}

void storm_free(struct storm *st)
{
    if (!st) return;
    free(st->atlas); free(st->pk); free(st);
}

void storm_step(struct storm *st, float dt)
{
    dt = fmaxf(0, fminf(0.1f, dt));
    float chance = st->cfg.reshuffle > 0 ? fminf(1, st->cfg.reshuffle * 60 * dt * 3) : 0;
    for (int i = 0; i < st->n; i++) {
        struct packet *p = &st->pk[i];
        p->x += p->vx * p->speed * dt; p->y += p->vy * p->speed * dt;
        if (chance > 0 && frand(st) < chance) reshuffle(st, p);
        float s = p->pt->size;
        if (p->x > st->world_w + s + 220 || p->x < -s - 220 || p->y > st->world_h + s + 220 || p->y < -s - 220) spawn(st, p, 0);
    }
}

const uint8_t *storm_atlas(const struct storm *st, int *w, int *h) { *w = st->aw; *h = st->ah; return st->atlas; }
int storm_count(const struct storm *st) { return st->n; }
uint32_t storm_background(const struct storm *st) { return st->cfg.background; }

int storm_quads(const struct storm *st, float *out, int max)
{
    int q = 0;
    for (int i = 0; i < st->n && q < max; i++) {
        const struct packet *p = &st->pk[i];
        const struct pattern *t = p->pt;
        float s = t->size;
        if (p->x > st->world_w || p->y > st->world_h || p->x < -s || p->y < -s) continue;
        float x0 = p->x * st->scale, y0 = p->y * st->scale, x1 = x0 + s * st->scale, y1 = y0 + s * st->scale;
        float *o = out + q * 16;
        o[0] = x0; o[1] = y0; o[2] = t->x0; o[3] = t->y0;
        o[4] = x1; o[5] = y0; o[6] = t->x1; o[7] = t->y0;
        o[8] = x1; o[9] = y1; o[10] = t->x1; o[11] = t->y1;
        o[12] = x0; o[13] = y1; o[14] = t->x0; o[15] = t->y1;
        q++;
    }
    return q;
}
