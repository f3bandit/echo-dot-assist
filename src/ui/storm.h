/* Data Storm by f3bandit: clusters of round bits, packed in staggered rows, drifting across the screen at different
 * depths.  The C core of Rinnegan's Data Storm Path: the same simulation and cluster atlas as the Kiosk Satellite
 * plugin (DataStorm.java), with no platform in it.  The atlas is painted once (premultiplied RGBA); every frame the
 * caller asks for the visible clusters as quads and draws them, additively, from that one texture (gl.c on the Echo,
 * tools/stormshot.c on the PC).
 *
 * Works in dp as the Java version does; zoom out makes the world bigger and draws it smaller. */
#ifndef DATASTORM_STORM_H
#define DATASTORM_STORM_H
#include <stdint.h>

struct storm_settings {
    int packets;            /* "Packets" 50..2000 (170) */
    int cluster;            /* "Cluster size" in bits across: Small 4, Medium 6, Large 8, Huge 10 */
    float bit;              /* "Bit size": Fine 3, Normal 5, Bold 7, Chunky 9 */
    float speed;            /* "Speed": Drift 0.5, Calm 0.75, Normal 1, Quick 1.4, Rush 2 */
    int direction;          /* 0 all four ways, 1 sideways only, 2 up and down only */
    int square, hollow;     /* "Bit shape": Circles, Rings, Squares, Square outlines */
    float hexes;            /* "Empty hexagons": None 0, A few 0.08, Some 0.17, Lots 0.3 */
    float reshuffle;        /* "Reshuffle bits": Off 0, Slow 0.004, Normal 0.01, Fast 0.03 */
    int depth;              /* "Depth (far bits smaller and slower)" */
    int glow;               /* "Glow" */
    int mixed;              /* "Mixed colours" */
    uint32_t color;         /* 0xRRGGBB */
    uint32_t background;    /* 0xRRGGBB */
    float zoom;             /* "Zoom out": 1, 0.75, 0.5, 0.33, 0.25 */
};

/* The plugin's defaults */
void storm_defaults(struct storm_settings *s);
/* One setting by the plugin's key and value as the plugin's settings.json has them (numbers as text, booleans
 * "true"/"false", choices by label, colours "#RRGGBB"): 0 taken, -1 unknown key or value */
int storm_set(struct storm_settings *s, const char *key, const char *value);

struct storm;
/* A storm for a w x h pixel surface at density (pixels per dp, 1.33 on the Echo Show 8); seed 0 = from the clock */
struct storm *storm_new(const struct storm_settings *s, int w, int h, float density, uint32_t seed);
void storm_free(struct storm *st);
/* Moves everything on by dt seconds (capped at 0.1 s, as the Steam version) */
void storm_step(struct storm *st, float dt);
/* The atlas: premultiplied RGBA, 4 bytes a pixel, row after row */
const uint8_t *storm_atlas(const struct storm *st, int *w, int *h);
/* The visible clusters as quads: 16 floats each, four corners of (x, y, u, v) in surface and atlas pixels, in the
 * order top-left, top-right, bottom-right, bottom-left.  Returns how many were written (at most max) */
int storm_quads(const struct storm *st, float *out, int max);
int storm_count(const struct storm *st);
uint32_t storm_background(const struct storm *st);
#endif
