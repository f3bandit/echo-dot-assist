/* See ui.h: the dashboard (Rinnegan's Dashboard Path): Home Assistant's tiles and switches, in pages swiped sideways,
 * drawn as Phosphor UI's cards are in Kiosk Satellite (its controls.json and tiles.json, the Phosphor skin), sizes in
 * Kiosk's dp, which on the Echo Show 8 are this layer's units (U).
 *
 * The pages come from a file (HMUI_DASH, else /data/local/hassmic/dash.conf; tools/dashimport.py writes it from Kiosk
 * Satellite's dashboard), one line each, tab separated:
 *   skin    key=value ...           the Phosphor skin's colours and radius
 *   view    <path> <title> <icon>   a page
 *   card    controls|tiles <title> [cols=N] [size=X]   its grid of switches (a toggle each) or of tiles; cols: its
 *                                   columns (1..4, default 4), size: its tiles' scale (0.75..1.6, default 1)
 *   item    <label> <entity> [prec] [card=gauge|thermostat] [min= max= green= yellow= red=]   a tile; prec: the
 *                                   entity's display precision (-1: as Home Assistant says it); a gauge's range and
 *                                   colours (each from that value up)
 *   camera  <entity>                a page of a camera: its snapshot, fetched anew as each one comes
 *   media   <entity>                a page of a media player: its art, title, artist, buttons and volume
 *   link    <label> <icon> <url>    a button on a media page, opening the address in Rinnegan's web view
 *   ha      <url>                   Home Assistant's address for the pictures;  start <path>: the first page
 *   pages   end|wrap                the swipe stops at the ends, or goes round (default);  names scroll|cut
 *   saver   key=value ...           the screen saver (Data Storm with its clock): after, showClock, clockColor, ...
 *   storm   key=value ...           Data Storm behind the pages (the Kiosk plugin's settings.json keys and values), on a
 *                                   layer of its own under ours, seen through a window in the black (android.c)
 *   word    <entity> <state> <word> the entity's integration's word for a state (its translation_key's), before the
 *                                   domain's: Z-Wave's "Asleep" for asleep
 * The values come from hassmic (ha_link.h): this asks for them with "hw" at start ("<entity>" its state,
 * "<entity>:<attribute>" an attribute) and gets "hs <entity>\t<attribute>\t<value>" for each, changes too.  A tap is
 * "hc <action>\t<key>=<value>..." (Home Assistant runs it where the device may perform actions).
 *
 * What a tile says and shows is Kiosk Satellite's (dashboard_theme.dart domainIcon/entityIsActive/batteryIcon,
 * dashboard_cards.dart stateText, Home Assistant's own state words), so the two look alike. */
#include "ui.h"
#include "mdi_icons.h"
#include "storm.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define DV      12                       /* pages */
#define DI      24                       /* tiles a page */
#define DE      128                      /* entities */

/* sizes, in Kiosk's dp (= units here), measured on its screen (shots/storm/gl_dash.jpg) */
#define PAGE_X  24
#define PAGE_Y  8
#define TITLE_Y 22
#define TILES_Y 67.5f
#define TILE_W  215
#define GAP     14
#define PAD_X   14
#define PAD_Y   12
#define DISC    40
#define ICON    22
#define TLINE   UI_FONT_LINE            /* Kiosk's text line: 1.45 times its size (its two-line tiles, measured) */
#define CTRL_W  56                      /* a toggle's place in the row (Kiosk's: its names fit "Crate Fan", 62.5 dp, whole) */

/* fonts (the platform's text(): "bold" carries them): Google Sans, as Kiosk ships it, by weight */
#define F_REG   0x10
#define F_MED   0x15
#define F_SEMI  0x16

struct dent { char id[96], state[64], icon[48], unit[16], dc[32], fin[40], dur[16], rem[16]; int have;
              char pic[400], title[128], artist[128]; float vol; int muted;      /* (cameras' and players' too) */
              float cur, tgt, tmin, tmax, tstep; char act[24], modes[96], tunit[8]; int has_cur, has_tgt;   /* climate's */
              float pend; long long pend_at; };          /* a target set here, sent once the presses stop */
/* an item of a page: a tile (Home Assistant's tile card, the default), a gauge (its gauge card: min, max and the
 * severity's green / yellow / red, each "from this value up", as HA's) or a thermostat (its thermostat card) */
enum { K_TILE, K_GAUGE, K_THERMO };
struct ditem { char label[48], entity[96]; int prec, e, card; float gmin, gmax, sev[3]; int has_sev[3]; };
struct dword { int e; char st[32], w[48]; };           /* an integration's own word for a state of an entity */
struct dview { char path[24], title[48], icon[40], card_title[48], card[12], camera[96], media[96], link_label[48], link_url[200],
               link_icon[40]; struct ditem it[DI]; int n, cam_e, media_e;
               int cols; float size; };   /* the card line's cols= (default 4) and size= (the tiles' scale, default 1) */
struct dash {
    int loaded; struct dview v[DV]; int nv, cur;
    struct dent e[DE]; int ne;
    struct dword w[256]; int nw;
    struct storm_settings storm; int has_storm, storm_live;
    /* the screen saver ("saver"): Data Storm over the whole screen with its clock, after so long with nothing touched,
     * as Kiosk Satellite's Data Storm screensaver */
    long long saver_ms; int clock, f24, secs, date, saving; uint32_t clock_rgb; float clock_scale;
    float clk_x, clk_y; long long clk_moved; unsigned rnd;
    /* pictures over HTTP (the platform's fetch): a camera's snapshots, a player's art, one slot a page */
    char ha[128];                               /* Home Assistant's address ("ha" line): its relative urls from it */
    char start[24]; int started;                /* the page it opens on ("start <path>"; the first without) */
    int pages_end;                              /* "pages end": the first and last pages stop the swipe; "wrap" (the
                                                   default): past the last page the first again, and the other way */
    int names_scroll;                           /* "names scroll": a long name slides to show its end; "cut" (the
                                                   default, Home Assistant's tile): one line, cut with an ellipsis */
    struct ui_image pic[DV]; int pic_busy[DV], pic_came[DV]; long long pic_at[DV]; char pic_url[DV][400];
    float vol_drag; int vol_dragging; long long vol_sent;
    uint32_t card, border, box, txt, muted, primary, bg; float radius;
    struct scroller sc; float target; int snapping;
    int sheet, sheet_item, timer_h, timer_m;    /* a question open: SH_*; which tile; the timer's time being set */
    char toast[96]; long long toast_until;
    unsigned sent;
};
static struct dash D;

enum { SH_NONE, SH_CONFIRM, SH_TIMER, SH_INFO };
enum { A_D_TILE = A_D_BASE, A_D_PAGE, A_D_SHEET, A_D_SHADE, A_D_TIME, A_D_WAKE, A_D_MEDIA, A_D_VOL, A_D_LINK, A_D_THERMO };

/* ---------------------------------------------------------------- the file */

static uint32_t hexcol(const char *v, uint32_t dflt)
{
    if (!v || v[0] != '#' || strlen(v) < 7) return dflt;
    char b[7]; memcpy(b, v + 1, 6); b[6] = 0;
    char *end; unsigned long c = strtoul(b, &end, 16);
    return *end ? dflt : (uint32_t)c;
}

static int ent_index(const char *id)
{
    for (int i = 0; i < D.ne; i++) if (eq(D.e[i].id, id)) return i;
    if (D.ne == DE) return -1;
    snprintf(D.e[D.ne].id, sizeof D.e[0].id, "%s", id);
    return D.ne++;
}

static int split(char *l, char **f, int max)
{
    int n = 0;
    while (n < max) { f[n++] = l; char *t = strchr(l, '\t'); if (!t) break; *t = 0; l = t + 1; }
    return n;
}

static void load(void)
{
    D.card = 0x17171B; D.border = 0x2A2A31; D.box = 0x433420; D.txt = 0xECE8E1; D.muted = 0x8D8A85; D.primary = 0xFFB347;
    D.bg = 0x000000; D.radius = 16;
    const char *path = getenv("HMUI_DASH");
    FILE *f = fopen(path ? path : "/data/local/hassmic/dash.conf", "r");
    if (!f) return;
    char l[640]; struct dview *v = NULL;              /* (web.c dash_check: lines of up to 600) */
    while (fgets(l, sizeof l, f)) {
        l[strcspn(l, "\r\n")] = 0;
        if (!l[0] || l[0] == '#') continue;
        char *fl[32]; int n = split(l, fl, 32);
        if (eq(fl[0], "skin")) {
            for (int i = 1; i < n; i++) {
                char *eqs = strchr(fl[i], '='); if (!eqs) continue; *eqs++ = 0;
                if (eq(fl[i], "card")) D.card = hexcol(eqs, D.card); else if (eq(fl[i], "border")) D.border = hexcol(eqs, D.border);
                else if (eq(fl[i], "box")) D.box = hexcol(eqs, D.box); else if (eq(fl[i], "text")) D.txt = hexcol(eqs, D.txt);
                else if (eq(fl[i], "muted")) D.muted = hexcol(eqs, D.muted); else if (eq(fl[i], "primary")) D.primary = hexcol(eqs, D.primary);
                else if (eq(fl[i], "background")) D.bg = hexcol(eqs, D.bg); else if (eq(fl[i], "radius")) D.radius = strtof(eqs, NULL);
            }
        } else if (eq(fl[0], "storm")) {
            storm_defaults(&D.storm); D.has_storm = 1;
            for (int i = 1; i < n; i++) { char *eqs = strchr(fl[i], '='); if (eqs) { *eqs++ = 0; storm_set(&D.storm, fl[i], eqs); } }
        } else if (eq(fl[0], "saver")) {
            D.saver_ms = 60000; D.clock = 1; D.date = 1; D.clock_rgb = 0xFFFFFF; D.clock_scale = 1;
            for (int i = 1; i < n; i++) {
                char *eqs = strchr(fl[i], '='); if (!eqs) continue; *eqs++ = 0;
                int on = eq(eqs, "on") || eq(eqs, "true");
                if (eq(fl[i], "after")) D.saver_ms = atoll(eqs) * 1000;
                else if (eq(fl[i], "showClock")) D.clock = on;
                else if (eq(fl[i], "clockColor")) D.clock_rgb = hexcol(eqs, 0xFFFFFF);
                else if (eq(fl[i], "clockSize")) { float v = strtof(eqs, NULL); D.clock_scale = (v < 50 ? 50 : v > 200 ? 200 : v) / 100; }
                else if (eq(fl[i], "clockFormat")) D.f24 = eq(eqs, "24-hour");
                else if (eq(fl[i], "showSeconds")) D.secs = on;
                else if (eq(fl[i], "showDate")) D.date = on;
            }
        } else if (eq(fl[0], "pages") && n >= 2) {
            D.pages_end = eq(fl[1], "end");
        } else if (eq(fl[0], "names") && n >= 2) {
            D.names_scroll = eq(fl[1], "scroll");
        } else if (eq(fl[0], "start") && n >= 2) {
            snprintf(D.start, sizeof D.start, "%s", fl[1]);
        } else if (eq(fl[0], "ha") && n >= 2) {
            snprintf(D.ha, sizeof D.ha, "%s", fl[1]);
            size_t k = strlen(D.ha); if (k && D.ha[k - 1] == '/') D.ha[k - 1] = 0;
        } else if (eq(fl[0], "view") && n >= 3 && D.nv < DV) {
            v = &D.v[D.nv++]; memset(v, 0, sizeof *v); v->cam_e = v->media_e = -1;
            snprintf(v->path, sizeof v->path, "%s", fl[1]); snprintf(v->title, sizeof v->title, "%s", fl[2]);
            if (n > 3) snprintf(v->icon, sizeof v->icon, "%s", fl[3]);
        } else if (!v) continue;
        else if (eq(fl[0], "card") && n >= 2) {
            snprintf(v->card, sizeof v->card, "%s", fl[1]); if (n > 2) snprintf(v->card_title, sizeof v->card_title, "%s", fl[2]);
            for (int i = 3; i < n; i++) {                       /* key=value: cols (columns, 1..4), size (the tiles' scale) */
                char *eqs = strchr(fl[i], '='); if (!eqs) continue; *eqs++ = 0;
                if (eq(fl[i], "cols")) { int c = atoi(eqs); v->cols = c < 1 ? 1 : c > 4 ? 4 : c; }
                else if (eq(fl[i], "size")) { float z = strtof(eqs, NULL); v->size = z < 0.75f ? 0.75f : z > 1.6f ? 1.6f : z; }
            }
        }
        else if (eq(fl[0], "item") && n >= 3 && v->n < DI) {
            struct ditem *it = &v->it[v->n];
            snprintf(it->label, sizeof it->label, "%s", fl[1]); snprintf(it->entity, sizeof it->entity, "%s", fl[2]);
            it->prec = n > 3 && fl[3][0] && !strchr(fl[3], '=') ? atoi(fl[3]) : -1;
            it->card = K_TILE; it->gmin = 0; it->gmax = 100; memset(it->has_sev, 0, sizeof it->has_sev);
            for (int i = 3; i < n; i++) {                       /* key=value: card=gauge|thermostat, min, max, green, yellow, red */
                char *eqs = strchr(fl[i], '='); if (!eqs) continue; *eqs++ = 0;
                if (eq(fl[i], "card")) it->card = eq(eqs, "gauge") ? K_GAUGE : eq(eqs, "thermostat") ? K_THERMO : K_TILE;
                else if (eq(fl[i], "min")) it->gmin = strtof(eqs, NULL);
                else if (eq(fl[i], "max")) it->gmax = strtof(eqs, NULL);
                else for (int k = 0; k < 3; k++) if (eq(fl[i], (const char *[]){ "green", "yellow", "red" }[k])) { it->sev[k] = strtof(eqs, NULL); it->has_sev[k] = 1; }
            }
            if (it->gmax <= it->gmin) it->gmax = it->gmin + 1;
            if ((it->e = ent_index(it->entity)) >= 0) v->n++;
        } else if (eq(fl[0], "camera") && n >= 2) { snprintf(v->camera, sizeof v->camera, "%s", fl[1]); v->cam_e = ent_index(fl[1]); }
        else if (eq(fl[0], "media") && n >= 2) { snprintf(v->media, sizeof v->media, "%s", fl[1]); v->media_e = ent_index(fl[1]); }
        else if (eq(fl[0], "word") && n >= 4 && D.nw < 256) {
            struct dword *w = &D.w[D.nw];
            if ((w->e = ent_index(fl[1])) >= 0) { snprintf(w->st, sizeof w->st, "%s", fl[2]); snprintf(w->w, sizeof w->w, "%s", fl[3]); D.nw++; }
        }
        else if (eq(fl[0], "link") && n >= 4) { snprintf(v->link_label, sizeof v->link_label, "%s", fl[1]); snprintf(v->link_icon, sizeof v->link_icon, "%s", fl[2]);
                                                snprintf(v->link_url, sizeof v->link_url, "%s", fl[3]); }
    }
    fclose(f);
    D.loaded = D.nv > 0;
}

/* what to watch, in lines short enough for send() */
static void ask(struct scene *s)
{
    char l[520]; size_t n = 0;
    send(s, "hw0");                                     /* (the whole list: what is no longer on it is let go, "hw.") */
    #define ADD(fmt, ...) do { char w[160]; int k = snprintf(w, sizeof w, fmt, __VA_ARGS__); \
        if (n + (size_t)k + 2 > 500) { send(s, "hw %s", l); n = 0; } \
        n += (size_t)snprintf(l + n, sizeof l - n, "%s%s", n ? " " : "", w); } while (0)
    for (int i = 0; i < D.ne; i++) {
        const char *id = D.e[i].id;
        ADD("%s", id); ADD("%s:icon", id);
        if (!strncmp(id, "sensor.", 7)) { ADD("%s:unit_of_measurement", id); ADD("%s:device_class", id); }
        if (!strncmp(id, "binary_sensor.", 14)) ADD("%s:device_class", id);
        if (!strncmp(id, "timer.", 6)) { ADD("%s:finishes_at", id); ADD("%s:duration", id); ADD("%s:remaining", id); }
        if (!strncmp(id, "camera.", 7)) ADD("%s:entity_picture", id);
        if (!strncmp(id, "climate.", 8)) { ADD("%s:current_temperature", id); ADD("%s:temperature", id); ADD("%s:hvac_action", id);
                                           ADD("%s:min_temp", id); ADD("%s:max_temp", id); ADD("%s:target_temp_step", id);
                                           ADD("%s:temperature_unit", id); ADD("%s:hvac_modes", id); }
        if (!strncmp(id, "media_player.", 13)) { ADD("%s:entity_picture", id); ADD("%s:media_title", id); ADD("%s:media_artist", id);
                                                 ADD("%s:volume_level", id); ADD("%s:is_volume_muted", id); }
    }
    if (n) send(s, "hw %s", l);
    send(s, "hw.");
    #undef ADD
}

void dash_init(struct scene *s)
{
    memset(&D, 0, sizeof D);
    D.clk_x = -1; D.rnd = 2463534242u ^ (unsigned)s->now;
    load();
    D.sc.axis = 0;
    if (D.loaded) ask(s);
}

int dash_present(void) { return D.loaded; }

/* Data Storm's window, as Kiosk Satellite's page has it (24 dp in at the sides, 8 above, 5 below): 0 none wanted */
int dash_storm_rect(const struct scene *s, struct rect *r)
{
    if (!D.has_storm) return 0;
    *r = (struct rect){ (int)lroundf(U(24)), (int)lroundf(U(8.25f)), s->w - (int)lroundf(U(24)), s->h - (int)lroundf(U(5)) };
    return 1;
}

/* Data Storm's layer: all of ours (the window above shows through the page; the screen saver, all of it) */
int dash_storm_layer(const struct scene *s, struct rect *r)
{
    if (!D.has_storm) return 0;
    *r = (struct rect){ 0, 0, s->w, s->h };
    return 1;
}

int dash_saving(void) { return D.saving; }

/* Data Storm wanted at all: not while a camera's or the player's page is at rest in front (black behind those, as
 * Kiosk's), unless the screen saver shows */
int dash_storm_needed(const struct scene *s)
{
    if (D.saving || !D.loaded || D.cur < 0 || D.cur >= D.nv) return 1;
    float W = s->w / s->u;
    float m = fmodf(D.sc.pos, U(W));
    int rest = (m < 0.5f || U(W) - m < 0.5f) && !D.sc.held && !D.snapping;
    return !(rest && (D.v[D.cur].camera[0] || D.v[D.cur].media[0]));
}

int dash_fetched(int slot, uint32_t *px, int w, int h)
{
    if (slot < 0 || slot >= DV) { free(px); return 0; }
    D.pic_busy[slot] = 0; D.pic_came[slot] = 1;
    if (!px) return 0;                                         /* (failed: the last picture stays, asked again soon) */
    free(D.pic[slot].px);
    D.pic[slot].px = px; D.pic[slot].w = w; D.pic[slot].h = h; D.pic[slot].ver++;
    return 1;
}
/* the setting screen_saver (hassmic, "sv"): 0 none, 1 the clock (the face's, "Clock when idle"), 2 Data Storm with its
 * clock (this file's, dash.conf's "saver" line): only 2 is this file's to show */
static int saver_kind = 2;
void dash_saver_kind(int k) { saver_kind = k; }
static int storm_saver(void) { return saver_kind == 2 && D.saver_ms > 0; }
int dash_has_saver(void) { return D.loaded && storm_saver(); }

/* the platform's layer is up under ours (1) or not (0): the window see-through only while it is, black otherwise */
void dash_storm_live(int on) { D.storm_live = on; }

/* its settings, for the platform's renderer: 0 none */
int dash_storm_settings(struct storm_settings *out) { if (!D.has_storm) return 0; *out = D.storm; return 1; }

/* "dr": dash.conf changed (web.c /api/dash, the page's editor): read again, on the page it was on.  The values come
 * back at once: hassmic sends again what it has of the ones it watched already, and watches the new ones */
static void reload(struct scene *s)
{
    char cur[24] = "";
    if (D.loaded && D.cur >= 0 && D.cur < D.nv) snprintf(cur, sizeof cur, "%s", D.v[D.cur].path);
    int live = D.storm_live, saving = D.saving; unsigned rnd = D.rnd; long long moved = D.clk_moved; float cx = D.clk_x, cy = D.clk_y;
    for (int i = 0; i < DV; i++) free(D.pic[i].px);
    memset(&D, 0, sizeof D);
    D.storm_live = live; D.saving = saving; D.rnd = rnd; D.clk_moved = moved; D.clk_x = cx; D.clk_y = cy;
    load();
    for (int i = 0; i < D.nv && cur[0]; i++) if (eq(D.v[i].path, cur)) snprintf(D.start, sizeof D.start, "%s", cur);
    D.sc.axis = 0;
    if (D.loaded) ask(s);
    s->full = 1;
}

/* "hs <entity>\t<attribute>\t<value>"; "dr" */
int dash_msg(struct scene *s, const char *cmd, const char *a)
{
    if (eq(cmd, "dr")) { reload(s); return 1; }
    if (!eq(cmd, "hs")) return 0;
    char ent[96], attr[48], val[320]; const char *t1 = strchr(a, '\t'), *t2 = t1 ? strchr(t1 + 1, '\t') : NULL;
    if (!t2) return 1;
    snprintf(ent, sizeof ent, "%.*s", (int)(t1 - a), a); snprintf(attr, sizeof attr, "%.*s", (int)(t2 - t1 - 1), t1 + 1);
    snprintf(val, sizeof val, "%s", t2 + 1);
    int i = -1;
    for (int k = 0; k < D.ne; k++) if (eq(D.e[k].id, ent)) { i = k; break; }
    if (i < 0) return 1;
    struct dent *e = &D.e[i];
    if (!attr[0]) { snprintf(e->state, sizeof e->state, "%s", val); e->have = 1; }
    else if (eq(attr, "icon")) snprintf(e->icon, sizeof e->icon, "%s", val);
    else if (eq(attr, "unit_of_measurement")) snprintf(e->unit, sizeof e->unit, "%s", val);
    else if (eq(attr, "device_class")) snprintf(e->dc, sizeof e->dc, "%s", val);
    else if (eq(attr, "finishes_at")) snprintf(e->fin, sizeof e->fin, "%s", val);
    else if (eq(attr, "duration")) snprintf(e->dur, sizeof e->dur, "%s", val);
    else if (eq(attr, "remaining")) snprintf(e->rem, sizeof e->rem, "%s", val);
    else if (eq(attr, "entity_picture")) snprintf(e->pic, sizeof e->pic, "%s", val);
    else if (eq(attr, "current_temperature")) { e->cur = strtof(val, NULL); e->has_cur = val[0] && !eq(val, "None"); }
    else if (eq(attr, "temperature")) { e->tgt = strtof(val, NULL); e->has_tgt = val[0] && !eq(val, "None");
                                        if (e->pend_at < 0 && fabsf(e->tgt - e->pend) < 0.01f) e->pend_at = 0; }   /* (HA has it now) */
    else if (eq(attr, "hvac_action")) snprintf(e->act, sizeof e->act, "%s", val);
    else if (eq(attr, "min_temp")) e->tmin = strtof(val, NULL);
    else if (eq(attr, "max_temp")) e->tmax = strtof(val, NULL);
    else if (eq(attr, "target_temp_step")) e->tstep = strtof(val, NULL);
    else if (eq(attr, "temperature_unit")) snprintf(e->tunit, sizeof e->tunit, "%s", val);
    else if (eq(attr, "hvac_modes")) snprintf(e->modes, sizeof e->modes, "%s", val);
    else if (eq(attr, "media_title")) snprintf(e->title, sizeof e->title, "%s", val);
    else if (eq(attr, "media_artist")) snprintf(e->artist, sizeof e->artist, "%s", val);
    else if (eq(attr, "volume_level")) e->vol = strtof(val, NULL);
    else if (eq(attr, "is_volume_muted")) e->muted = eq(val, "True") || eq(val, "true") || eq(val, "1");
    D.sent++;
    return 1;
}

/* ---------------------------------------------------------------- Kiosk Satellite's words and icons */

static const char *domain(const char *id, char *b, size_t n) { snprintf(b, n, "%.*s", (int)strcspn(id, "."), id); return b; }
static int unavailable(const struct dent *e) { return !e->have || eq(e->state, "unavailable") || eq(e->state, "unknown"); }

static int active(const struct dent *e)                 /* entityIsActive */
{
    if (unavailable(e)) return 0;
    char d[32]; domain(e->id, d, sizeof d);
    if (eq(d, "cover")) return eq(e->state, "open") || eq(e->state, "opening") || eq(e->state, "closing");
    if (eq(d, "lock")) return eq(e->state, "unlocked");
    if (eq(d, "climate")) return !eq(e->state, "off");
    if (eq(d, "media_player")) return eq(e->state, "playing");
    if (eq(d, "vacuum")) return !eq(e->state, "docked") && !eq(e->state, "idle") && !eq(e->state, "paused") && !eq(e->state, "off");
    return eq(e->state, "on") || eq(e->state, "home");
}

static int have_icon(const char *name)                  /* in the set made for the screen (mdi_icons.h) */
{
    if (!strncmp(name, "mdi:", 4)) name += 4;
    for (int i = 0; mdi_icons[i].name; i++) if (!strcmp(mdi_icons[i].name, name)) return 1;
    return 0;
}

static const char *icon_name(const struct dent *e)      /* its own (where the screen has it), else domainIcon */
{
    if (e->icon[0] && have_icon(e->icon)) return e->icon;
    int on = active(e); char d[32]; domain(e->id, d, sizeof d); const char *dc = e->dc;
    if (eq(d, "light")) return on ? "mdi:lightbulb" : "mdi:lightbulb-outline";
    if (eq(d, "switch") || eq(d, "input_boolean")) return on ? "mdi:toggle-switch" : "mdi:toggle-switch-off-outline";
    if (eq(d, "cover")) return on ? "mdi:window-shutter-open" : "mdi:window-shutter";
    if (eq(d, "lock")) return on ? "mdi:lock-open-variant" : "mdi:lock";
    if (eq(d, "climate")) return "mdi:thermostat";
    if (eq(d, "fan")) return on ? "mdi:fan" : "mdi:fan-off";
    if (eq(d, "script")) return "mdi:script-text";
    if (eq(d, "scene")) return "mdi:palette";
    if (eq(d, "media_player")) return "mdi:speaker";
    if (eq(d, "camera")) return "mdi:cctv";
    if (eq(d, "person")) return "mdi:account";
    if (eq(d, "vacuum")) return "mdi:robot-vacuum";
    if (eq(d, "button") || eq(d, "input_button")) return "mdi:gesture-tap-button";
    if (eq(d, "weather")) return "mdi:weather-partly-cloudy";
    if (eq(d, "binary_sensor")) {
        if (eq(dc, "door")) return on ? "mdi:door-open" : "mdi:door-closed";
        if (eq(dc, "garage_door")) return on ? "mdi:garage-open" : "mdi:garage";
        if (eq(dc, "window")) return on ? "mdi:window-open" : "mdi:window-closed";
        if (eq(dc, "opening")) return on ? "mdi:square-outline" : "mdi:square";
        if (eq(dc, "motion")) return on ? "mdi:motion-sensor" : "mdi:motion-sensor-off";
        if (eq(dc, "occupancy") || eq(dc, "presence")) return on ? "mdi:home" : "mdi:home-outline";
        if (eq(dc, "moisture")) return on ? "mdi:water" : "mdi:water-off";
        if (eq(dc, "smoke")) return on ? "mdi:smoke-detector-variant-alert" : "mdi:smoke-detector-variant";
        if (eq(dc, "connectivity")) return on ? "mdi:check-network-outline" : "mdi:close-network-outline";
        return on ? "mdi:checkbox-marked-circle" : "mdi:radiobox-blank";
    }
    if (eq(d, "sensor")) {
        if (eq(dc, "temperature")) return "mdi:thermometer";
        if (eq(dc, "humidity")) return "mdi:water-percent";
        if (eq(dc, "power")) return "mdi:flash";
        if (eq(dc, "energy")) return "mdi:lightning-bolt";
        if (eq(dc, "battery")) {
            char *end; double lv = strtod(e->state, &end);
            if (end == e->state) return "mdi:battery";
            if (lv <= 5) return "mdi:battery-alert-variant-outline";
            static char b[24]; int st = (int)(lround(lv / 10) * 10); if (st < 10) st = 10;
            if (st >= 100) return "mdi:battery";
            snprintf(b, sizeof b, "mdi:battery-%d", st); return b;
        }
        if (eq(dc, "illuminance")) return "mdi:brightness-5";
        if (eq(dc, "pressure") || eq(dc, "atmospheric_pressure")) return "mdi:gauge";
        if (eq(dc, "voltage")) return "mdi:sine-wave";
        if (eq(dc, "current")) return "mdi:current-ac";
        if (eq(dc, "carbon_dioxide")) return "mdi:molecule-co2";
        if (eq(dc, "pm25") || eq(dc, "pm10")) return "mdi:blur";
        if (eq(dc, "wind_speed")) return "mdi:weather-windy";
        if (eq(dc, "precipitation")) return "mdi:weather-rainy";
        if (eq(dc, "signal_strength")) return "mdi:wifi";
        if (eq(dc, "duration")) return "mdi:progress-clock";
        if (eq(dc, "timestamp")) return "mdi:clock-outline";
    }
    return "mdi:eye";
}

/* Home Assistant's word for a state (frontend/get_translations, English): the domain's, a binary sensor's by its class */
static const char *word(const struct dent *e, char *b, size_t n)
{
    char d[32]; domain(e->id, d, sizeof d); const char *st = e->state, *dc = e->dc;
    if (eq(st, "unavailable")) return "Unavailable";
    if (eq(st, "unknown")) return "Unknown";
    int ei = (int)(e - D.e);
    for (int i = 0; i < D.nw; i++) if (D.w[i].e == ei && eq(D.w[i].st, st)) return D.w[i].w;
    static const char *const bs[][3] = {     /* class, off, on */
        { "battery", "Normal", "Low" }, { "battery_charging", "Not charging", "Charging" }, { "carbon_monoxide", "Clear", "Detected" },
        { "cold", "Normal", "Cold" }, { "connectivity", "Disconnected", "Connected" }, { "door", "Closed", "Open" },
        { "garage_door", "Closed", "Open" }, { "gas", "Clear", "Detected" }, { "glass_break", "Clear", "Glass break detected" },
        { "heat", "Normal", "Hot" }, { "light", "No light", "Light detected" }, { "lock", "Locked", "Unlocked" },
        { "moisture", "Dry", "Wet" }, { "motion", "Clear", "Detected" }, { "moving", "Not moving", "Moving" },
        { "occupancy", "Clear", "Detected" }, { "opening", "Closed", "Open" }, { "plug", "Unplugged", "Plugged in" },
        { "power", "Off", "On" }, { "presence", "Away", "Home" }, { "problem", "OK", "Problem" }, { "running", "Not running", "Running" },
        { "safety", "Safe", "Unsafe" }, { "smoke", "Clear", "Detected" }, { "sound", "Clear", "Detected" },
        { "tamper", "Clear", "Tampering detected" }, { "update", "Up-to-date", "Update available" }, { "vibration", "Clear", "Detected" },
        { "window", "Closed", "Open" } };
    if (eq(d, "binary_sensor") && (eq(st, "on") || eq(st, "off"))) {
        for (size_t i = 0; i < sizeof bs / sizeof bs[0]; i++) if (eq(dc, bs[i][0])) return bs[i][eq(st, "on") ? 2 : 1];
        return eq(st, "on") ? "On" : "Off";
    }
    static const char *const words[][2] = {
        { "on", "On" }, { "off", "Off" }, { "idle", "Idle" }, { "active", "Active" }, { "paused", "Paused" },
        { "auto", "Auto" }, { "cool", "Cool" }, { "dry", "Dry" }, { "fan_only", "Fan only" }, { "heat", "Heat" }, { "heat_cool", "Heat/Cool" },
        { "cleaning", "Cleaning" }, { "docked", "Docked" }, { "error", "Error" }, { "returning", "Returning to dock" },
        { "buffering", "Buffering" }, { "playing", "Playing" }, { "recording", "Recording" }, { "streaming", "Streaming" } };
    if (!eq(d, "sensor") || eq(st, "on") || eq(st, "off"))
        for (size_t i = 0; i < sizeof words / sizeof words[0]; i++) if (eq(st, words[i][0])) return words[i][1];
    snprintf(b, n, "%s", st);                                   /* a sensor's own words: as it says them */
    return b;
}

/* stateText: a number with the entity's display precision (else as many decimals as it came with) and its unit */
static const char *state_text(const struct dent *e, int prec, char *b, size_t n)
{
    char w[80]; const char *t = word(e, w, sizeof w);
    if (!e->unit[0]) { if (t != b) snprintf(b, n, "%s", t); return b; }
    char *end; double v = strtod(e->state, &end);
    if (end == e->state || *end || !isfinite(v)) { snprintf(b, n, "%s %s", e->state, e->unit); return b; }
    const char *dot = strchr(e->state, '.'); int given = dot ? (int)strlen(dot + 1) : 0;
    snprintf(b, n, "%.*f %s", prec >= 0 ? prec : given, v, e->unit);
    return b;
}

/* ---------------------------------------------------------------- timers */

static long long parse_hms(const char *v)           /* "1:05:00" -> seconds; -1 none */
{
    int h, m, sec;
    if (sscanf(v, "%d:%d:%d", &h, &m, &sec) != 3) return -1;
    return (long long)h * 3600 + m * 60 + sec;
}

static long long parse_iso(const char *v)           /* "2026-12-21T17:05:00+00:00" -> epoch seconds; -1 none */
{
    struct tm tm; memset(&tm, 0, sizeof tm); int oh = 0, om = 0; char sign = '+';
    if (sscanf(v, "%d-%d-%dT%d:%d:%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday, &tm.tm_hour, &tm.tm_min, &tm.tm_sec) != 6) return -1;
    const char *z = v + 19;
    while (*z == '.' || (*z >= '0' && *z <= '9')) z++;
    if (*z == '+' || *z == '-') { sign = *z; sscanf(z + 1, "%d:%d", &oh, &om); }
    tm.tm_year -= 1900; tm.tm_mon -= 1;
    long long t = (long long)timegm(&tm);
    return t - (sign == '+' ? 1 : -1) * ((long long)oh * 3600 + om * 60);
}

/* seconds left of a timer, -1 none */
static long long timer_left(const struct dent *e)
{
    if (eq(e->state, "paused")) return parse_hms(e->rem);
    if (!eq(e->state, "active")) return -1;
    long long f = parse_iso(e->fin);
    if (f < 0) return parse_hms(e->rem);
    long long left = f - (long long)time(NULL);
    return left < 0 ? 0 : left;
}

/* ---------------------------------------------------------------- drawing */

static void mdi(struct scene *s, int id, const char *name, float cx, float cy, float size, uint32_t rgb)
{
    if (!strncmp(name, "mdi:", 4)) name += 4;
    int want = (int)lroundf(size), best = -1, bd = 1 << 30;
    for (int i = 0; mdi_icons[i].name; i++) {
        if (!eq(mdi_icons[i].name, name)) continue;
        int d = abs(mdi_icons[i].px - want);
        if (d < bd) { bd = d; best = i; }
    }
    if (best < 0) { name = "eye"; for (int i = 0; mdi_icons[i].name; i++) if (eq(mdi_icons[i].name, name) && mdi_icons[i].px == (want > 25 ? 29 : 22)) best = i; }
    if (best < 0) return;
    /* the masks are made once and never freed: a text cache entry of their own, which the display list draws as text */
    static struct ui_text_e me[512]; static int nme;
    struct ui_text_e *e = NULL;
    for (int i = 0; i < nme; i++) if (me[i].t.m == mdi_icons[best].m) { e = &me[i]; break; }
    if (!e && nme < 512) {
        e = &me[nme++]; e->t.m = (uint8_t *)mdi_icons[best].m; e->t.w = e->t.h = e->t.stride = mdi_icons[best].px; e->ok = 1; e->ver = 1;
    }
    if (!e) return;
    int px = e->t.w, ix = (int)lroundf(cx - px / 2.0f), iy = (int)lroundf(cy - px / 2.0f);
    struct item *it = emit(s, id, K_TEXT);
    if (!it) return;
    it->ref = e; it->ver = e->ver; it->rgb = rgb; it->alpha = 255; it->f[0] = (float)ix; it->f[1] = (float)iy;
    it->box = rect_and((struct rect){ ix, iy, ix + px, iy + px }, it->clip);
    if (rect_empty(it->box)) s->n[s->cur]--;                  /* wholly cut away: not there (as scene.c's place) */
}

static float lineh(float px) { return px * TLINE; }

/* text in the dashboard's font at size sz (Kiosk's sp): the platform gets the line's height, Kiosk's 1.4 times it */
static int dtext(struct scene *s, int id, const char *str, float sz, int font, float maxw, float x, float y, int align, uint32_t rgb)
{
    return text(s, id, str, U(sz * TLINE), font, maxw, x, y, align, rgb, 255);
}



/* one tile's height: Home Assistant's tile card, the name on one line (a long one cut with an ellipsis), so every
 * tile and every row of the grid is the same height, as HA's sections grid has them */
static float tile_h(struct scene *s, const struct ditem *it, int kind, float k)
{
    (void)s; (void)it; (void)kind;
    float th = lineh(14 * k) + 1 + lineh(13 * k);
    return 2 + 2 * PAD_Y * k + (th > DISC * k ? th : DISC * k);
}

static long long page_due;                     /* (the pages' own wake-ups, gathered for dash_view) */

/* A label on its one line.  Cut with an ellipsis (Home Assistant's), or with "names scroll" a label too long for it
 * runs continuously to the left as a ticker, never stopping: the text, a gap, the text again, so its start comes back
 * in on the right as its end goes.  A pixel a frame at the panel's 60 frames a second (SCROLL_PXS): whole pixels each
 * frame, so it glides evenly instead of stepping 0, 1, 0, 2.  Only its own line is redrawn while it moves (the
 * display list's dirty rectangles) */
#define SCROLL_PXS   60.0f                     /* pixels a second, on the screen */
#define SCROLL_FRAME 16                        /* ms: the next frame of a moving line */
#define SCROLL_GAP   "        "                /* between the end and the start coming round again */
/* a line of one size and weight, left-aligned at (tx, ty) in colw (dp), or centred on tx (centre 1): running as above
 * when too long and "names scroll", else cut */
static void scroll_line(struct scene *s, int id, const char *label, float sz, int font, float colw, float tx, float ty, int centre, uint32_t col)
{
    float px = U(sz * TLINE);
    int w = D.names_scroll ? text_measure(s, label, px, font) : 0;
    if (!D.names_scroll || w <= (int)U(colw)) { dtext(s, id, label, sz, font, U(colw), U(tx), U(ty), centre, col); return; }
    if (centre) tx -= colw / 2;                                /* (too long: it runs from the line's left) */
    char loop[400];                                            /* the label, the gap, the label: one text, drawn whole */
    snprintf(loop, sizeof loop, "%s%s%s", label, SCROLL_GAP, label);
    char one[260]; snprintf(one, sizeof one, "%s%s", label, SCROLL_GAP);
    long long lap = text_measure(s, one, px, font);            /* pixels from one start to the next */
    int lw = text_measure(s, loop, px, font);
    if (lap <= 0) lap = w + 1;
    long long step = (long long)(s->now * SCROLL_PXS / 1000);  /* whole pixels: the same for every line, in step */
    float off = (float)(step % lap);
    long long next = s->now + SCROLL_FRAME;
    if (!page_due || next < page_due) page_due = next;
    struct rect saved, r = { (int)floorf(U(tx)), (int)floorf(U(ty)), (int)ceilf(U(tx + colw)), (int)ceilf(U(ty) + px) };
    clip_push(s, r, &saved);
    text(s, id, loop, px, font, (float)lw + 4, U(tx) - off, U(ty), 0, col, 255);
    clip_pop(s, saved);
}

static void tile(struct scene *s, int id, int idx, const struct ditem *it, int kind, float x, float y, float h, float TW, float k)
{
    struct dent *e = &D.e[it->e];
    char d[32]; domain(e->id, d, sizeof d);
    int istimer = eq(d, "timer"), isbutton = eq(d, "button");
    int on = active(e) || (kind == 1 && eq(e->state, "active"));
    float X0 = U(x), Y0 = U(y), X1 = U(x + TW), Y1 = U(y + h), r = U(D.radius);
    rrect(s, id, X0, Y0, X1, Y1, r, D.card, 255);
    stroke(s, id + 1, X0, Y0, X1, Y1, r, U(on ? 1.5f : 1), on ? D.primary : D.border, 255);
    float dx = x + 1 + PAD_X * k, cy = y + h / 2, DK = DISC * k;
    float dcx = dx + DK / 2.0f;
    rrect(s, id + 2, U(dcx - DK / 2.0f), U(cy - DK / 2.0f), U(dcx + DK / 2.0f), U(cy + DK / 2.0f), U(DK / 2.0f),
          on ? gfx_mix(D.card, D.primary, 0.22f) : D.box, 255);
    mdi(s, id + 3, icon_name(e), U(dcx), U(cy), U(ICON * k), on ? D.primary : D.muted);
    float tx = dx + DK + 12 * k, colw = TW - 2 - 2 * PAD_X * k - DK - 12 * k - (kind == 0 ? (12 + CTRL_W) * k : 0);
    float th = lineh(14 * k) + 1 + lineh(13 * k), ty = cy - th / 2;
    scroll_line(s, id + 4, it->label, 14 * k, F_MED, colw, tx, ty, 0, D.txt);
    char st[96];
    if (isbutton && kind == 1) snprintf(st, sizeof st, "Tap to run");
    else if (istimer && kind == 1 && eq(e->state, "active") && e->fin[0]) {
        long long left = timer_left(e);
        if (left >= 0 && left < 60) snprintf(st, sizeof st, "Under a minute");
        else snprintf(st, sizeof st, "%lld min left", left / 60);
    } else state_text(e, it->prec, st, sizeof st);
    scroll_line(s, id + 6, st, 13 * k, F_REG, colw, tx, ty + lineh(14 * k) + 1, 0, D.muted);
    if (kind == 0) {                                /* the toggle: as Flutter's Switch draws it in this skin */
        float tr = x + TW - 22.5f * k, tl = tr - 36 * k, th2 = 19.5f * k, tcy = cy, kr = 9.5f * k;
        rrect(s, id + 7, U(tl), U(tcy - th2 / 2), U(tr), U(tcy + th2 / 2), U(th2 / 2), on ? gfx_mix(D.card, D.primary, 0.5f) : 0x444245, 255);
        float kx = on ? tr - kr - 0.25f : tl + kr + 0.25f;
        rrect(s, id + 8, U(kx - kr), U(tcy - kr), U(kx + kr), U(tcy + kr), U(kr), on ? D.primary : 0xBDBDBD, 255);
    }
    if (istimer && kind == 1 && (eq(e->state, "active") || eq(e->state, "paused"))) {   /* the yellow countdown */
        long long left = timer_left(e), total = parse_hms(e->dur);
        float v = left >= 0 && total > 0 ? clampf((float)left / (float)total, 0, 1) : 0;
        float bx0 = x + 14, bx1 = x + TW - 14, by1 = y + h - 5, by0 = by1 - 4;
        rrect(s, id + 9, U(bx0), U(by0), U(bx1), U(by1), U(2), gfx_mix(D.card, 0xFFD400, 0.15f), 255);
        if (v > 0) rrect(s, id + 10, U(bx0), U(by0), U(bx0 + (bx1 - bx0) * v), U(by1), U(2), 0xFFD400, 255);
    }
    if (pressed(s, A_D_TILE, idx)) rrect(s, id + 11, X0, Y0, X1, Y1, r, 0xFFFFFF, 18);
    hit(s, X0, Y0, X1, Y1, A_D_TILE, idx);
}

/* ---------------------------------------------------------------- cameras and the player */

/* Kiosk's grid: a row 56 dp, 8 between rows; cards 24 dp in at the sides, from 8.25 dp down (as the tiles' page) */
#define ROW_H(n) ((n) * 56.0f + ((n) - 1) * 8.0f)

/* a picture for page vi at w x h (pixels), from Home Assistant's relative url; again every every_ms once one came
 * (0: when the url changes) */
static void want_pic(struct scene *s, int vi, const char *rel, int w, int h, int every_ms, long long *due)
{
    if (!rel[0] || !D.ha[0] || !s->p->fetch) return;
    char url[600]; snprintf(url, sizeof url, "%s%s", D.ha, rel);
    if (D.pic_came[vi]) { D.pic_came[vi] = 0; D.pic_at[vi] = s->now; }
    int changed = strcmp(url, D.pic_url[vi]) != 0 || D.pic[vi].w != w || D.pic[vi].h != h;
    if (D.pic_busy[vi]) return;
    if (changed && every_ms == 0) { /* a new picture */ }
    else if (!changed && every_ms == 0) return;
    else if (!changed || (D.pic[vi].px && D.pic[vi].w == w && D.pic[vi].h == h)) {
        long long t = D.pic_at[vi] + every_ms;
        if (s->now < t) { if (!*due || t < *due) *due = t; return; }
    }
    snprintf(D.pic_url[vi], sizeof D.pic_url[vi], "%s", url);
    D.pic_busy[vi] = 1;
    s->p->fetch(s->ctx, vi, url, w, h);
}


/* picture-entity, fit cover, no name or state: the whole page, Kiosk's live view as snapshots (about 3 a second) */
static void camera_card(struct scene *s, int vi, int base, float ox)
{
    struct dview *v = &D.v[vi];
    float x0 = U(ox + PAGE_X), x1 = U(ox) + s->w - U(PAGE_X), y0 = U(8.25f), y1 = (float)s->h - 1;
    float rad = U(15);
    if (v->cam_e >= 0 && fabsf(ox) < 0.5f)                    /* (only the page in view, at rest: no fetching mid-swipe) */
        want_pic(s, vi, D.e[v->cam_e].pic, (int)lroundf(x1 - x0), (int)lroundf(y1 - y0), 300, &page_due);
    if (D.pic[vi].px) image(s, base + 1, &D.pic[vi], x0, y0, x1 - x0, y1 - y0, rad);
    else {
        rrect(s, base + 1, x0, y0, x1, y1, rad, D.card, 255);
        mdi(s, base + 2, "cctv", (x0 + x1) / 2, (y0 + y1) / 2, U(29), D.muted);
    }
}

/* a round button of the player: Kiosk's 32 dp disc in the box colour */
static void pbutton(struct scene *s, int id, const char *ic, float cx, float cy, int on, int arg)
{
    rrect(s, id, cx - U(16), cy - U(16), cx + U(16), cy + U(16), U(16), pressed(s, A_D_MEDIA, arg) ? D.border : D.box, 255);
    mdi(s, id + 1, ic, cx, cy, U(18), on ? D.txt : gfx_mix(D.box, D.txt, 0.38f));
    hit(s, cx - U(20), cy - U(20), cx + U(20), cy + U(20), A_D_MEDIA, arg);
}

/* mini-media-player (artwork cover, volume) and the link's button under it, as Kiosk draws them */
static void media_page(struct scene *s, int vi, int base, float ox)
{
    struct dview *v = &D.v[vi];
    float x0 = U(ox + PAGE_X), x1 = U(ox) + s->w - U(PAGE_X), y0 = U(8.25f), y1 = y0 + U(ROW_H(4));
    if (v->media_e < 0) return;
    struct dent *e = &D.e[v->media_e];
    rrect(s, base + 1, x0, y0, x1, y1, U(D.radius), D.card, 255);
    stroke(s, base + 2, x0, y0, x1, y1, U(D.radius), U(1), D.border, 255);
    int playing = eq(e->state, "playing"), paused = eq(e->state, "paused"), has = (playing || paused) && (e->title[0] || e->artist[0]);
    /* the art: 72 dp, 10 dp in */
    float ax = x0 + U(10), ay = y0 + U(10), as = U(72.75f);
    if (has && e->pic[0] && fabsf(ox) < 0.5f) want_pic(s, vi, e->pic, (int)lroundf(as), (int)lroundf(as), 0, &page_due);
    if (has && e->pic[0] && D.pic[vi].px) image(s, base + 3, &D.pic[vi], ax, ay, as, as, U(8));
    else { rrect(s, base + 3, ax, ay, ax + as, ay + as, U(8), D.box, 255); mdi(s, base + 4, "music-note", ax + as / 2, ay + as / 2, U(33), D.muted); }
    float tx = ax + as + U(10.5f), tw = x1 - U(10) - tx, cy = ay + as / 2;
    if (has) {
        const char *t1 = e->title[0] ? e->title : e->artist, *t2 = e->title[0] ? e->artist : "";
        if (t2[0]) {
            scroll_line(s, base + 5, t1, 16, F_MED, tw / s->u, tx / s->u, (cy - U(lineh(16)) + U(1)) / s->u, 0, D.txt);
            scroll_line(s, base + 6, t2, 14, F_REG, tw / s->u, tx / s->u, (cy + U(1)) / s->u, 0, D.muted);
        } else scroll_line(s, base + 5, t1, 16, F_MED, tw / s->u, tx / s->u, (cy - U(lineh(16)) / 2) / s->u, 0, D.txt);
    } else dtext(s, base + 5, "Nothing playing", 15.4f, F_REG, tw, tx, cy - U(lineh(15.4f)) / 2, 0, D.muted);
    /* the controls: previous, play or pause, next, 40 dp apart; the volume's icon and slider after them */
    float by = y0 + U(112.5f), bx = x0 + U(25.5f);
    pbutton(s, base + 7, "skip-previous", bx, by, has, 0);
    pbutton(s, base + 9, playing ? "pause" : "play", bx + U(40), by, 1, 1);
    pbutton(s, base + 11, "skip-next", bx + U(80), by, has, 2);
    mdi(s, base + 13, e->muted ? "volume-off" : "volume-high", x0 + U(145), by, U(18), D.muted);
    float sx0 = x0 + U(169.5f), sx1 = x1 - U(18), th = U(6), kr = U(8);
    float vol = D.vol_dragging ? D.vol_drag : e->vol; if (vol < 0) vol = 0; if (vol > 1) vol = 1;
    float kx = sx0 + (sx1 - sx0) * vol;                       /* (Kiosk's: the whole track, the thumb's centre on it) */
    uint32_t act = gfx_mix(D.card, D.primary, 0.55f);
    rrect(s, base + 14, sx0, by - th / 2, sx1, by + th / 2, th / 2, D.box, 255);
    rrect(s, base + 15, sx0, by - th / 2, kx, by + th / 2, th / 2, act, 255);
    rrect(s, base + 16, kx - kr, by - kr, kx + kr, by + kr, kr, act, 255);
    hit_drag(s, sx0 - U(10), by - U(20), sx1 + U(10), by + U(20), A_D_VOL, vi);
    /* the link: its own card, 2 rows, the icon over the label */
    if (v->link_label[0]) {
        float ly0 = y1 + U(8), ly1 = ly0 + U(ROW_H(2));
        int pr = pressed(s, A_D_LINK, vi);
        rrect(s, base + 20, x0, ly0, x1, ly1, U(D.radius), pr ? D.border : D.card, 255);
        stroke(s, base + 21, x0, ly0, x1, ly1, U(D.radius), U(1), D.border, 255);
        mdi(s, base + 22, v->link_icon[0] ? v->link_icon : "link", (x0 + x1) / 2, ly0 + U(43.5f), U(29), D.primary);
        scroll_line(s, base + 23, v->link_label, 14.6f, F_SEMI, (x1 - x0) / s->u - 24, (x0 + x1) / 2 / s->u, (ly0 + U(68)) / s->u, 1, D.txt);
        hit(s, x0, ly0, x1, ly1, A_D_LINK, vi);
    }
}

/* ---------------------------------------------------------------- gauges and thermostats (Home Assistant's cards) */

#define C_GREEN  0x43A047                       /* HA's success, warning and error colours: the gauge's severity */
#define C_YELLOW 0xFFA600
#define C_RED    0xDB4437
#define C_HEAT   0xFF8100                       /* HA's heat colour (the thermostat heating) */

static float num(const char *s, int *ok) { char *end; double v = strtod(s, &end); *ok = end != s && !*end && isfinite(v); return (float)v; }

/* HA's severity: the colour of the highest threshold the value has reached; under them all, the theme's own */
static uint32_t severity(const struct ditem *it, float v)
{
    static const uint32_t col[3] = { C_GREEN, C_YELLOW, C_RED };
    int best = -1;
    for (int k = 0; k < 3; k++) if (it->has_sev[k] && v >= it->sev[k] && (best < 0 || it->sev[k] >= it->sev[best])) best = k;
    return best < 0 ? D.primary : col[best];
}

static void card_bg(struct scene *s, int id, float X0, float Y0, float X1, float Y1, int idx)
{
    rrect(s, id, X0, Y0, X1, Y1, U(D.radius), D.card, 255);
    stroke(s, id + 1, X0, Y0, X1, Y1, U(D.radius), U(1), D.border, 255);
    if (pressed(s, A_D_TILE, idx)) rrect(s, id + 2, X0, Y0, X1, Y1, U(D.radius), 0xFFFFFF, 18);
}

/* the gauge card: a half circle from min to max, the value's part in its severity, the value and unit in it, the
 * name under it; a tap shows what it knows */
static void gauge_card(struct scene *s, int id, int idx, const struct ditem *it, float x, float y, float w, float h)
{
    struct dent *e = &D.e[it->e];
    float X0 = U(x), Y0 = U(y), X1 = U(x + w), Y1 = U(y + h);
    card_bg(s, id, X0, Y0, X1, Y1, idx);
    int ok; float v = num(e->state, &ok);
    float r = U(62), t = U(13), cx = (X0 + X1) / 2, cy = Y0 + U(18) + r;
    const float PI = 3.14159265f;
    int nsev = it->has_sev[0] + it->has_sev[1] + it->has_sev[2];
    if (nsev) {                                                /* HA's severity on the dial (its needle gauge): each colour from its value up */
        static const uint32_t col[3] = { C_GREEN, C_YELLOW, C_RED };
        float from[4]; int k3[3], n3 = 0;
        for (int k = 0; k < 3; k++) if (it->has_sev[k]) k3[n3++] = k;
        for (int a = 0; a < n3; a++) for (int b = a + 1; b < n3; b++) if (it->sev[k3[b]] < it->sev[k3[a]]) { int x = k3[a]; k3[a] = k3[b]; k3[b] = x; }
        for (int a = 0; a < n3; a++) from[a] = clampf((it->sev[k3[a]] - it->gmin) / (it->gmax - it->gmin), 0, 1);
        from[n3] = 1;
        if (from[0] > 0.001f) arc(s, id + 3, cx, cy, r, t, PI, PI + PI * from[0], D.box, 255);   /* (under them all: none) */
        for (int a = 0; a < n3; a++) if (from[a + 1] - from[a] > 0.001f)
            arc(s, id + 7 + a, cx, cy, r, t, PI + PI * from[a], PI + PI * from[a + 1], col[k3[a]], 255);
    } else arc(s, id + 3, cx, cy, r, t, PI, 2 * PI, D.box, 255);
    if (ok) {
        float f = clampf((v - it->gmin) / (it->gmax - it->gmin), 0, 1);
        if (nsev) {                                            /* HA's needle over the coloured dial: the value's marker */
            float a = PI + PI * f, ca = cosf(a), sa = sinf(a), r0 = r - t / 2 - U(5), r1 = r + t / 2 + U(5), hw = U(2);
            float q[8] = { cx + ca * r0 - sa * hw, cy + sa * r0 + ca * hw, cx + ca * r1 - sa * hw, cy + sa * r1 + ca * hw,
                           cx + ca * r1 + sa * hw, cy + sa * r1 - ca * hw, cx + ca * r0 + sa * hw, cy + sa * r0 - ca * hw };
            poly(s, id + 10, q, 4, D.txt, 255);
        } else if (f > 0.002f) arc(s, id + 4, cx, cy, r, t, PI, PI + PI * f, severity(it, v), 255);
        char b[48];
        if (it->prec >= 0) snprintf(b, sizeof b, "%.*f", it->prec, v); else snprintf(b, sizeof b, "%s", e->state);
        if (e->unit[0]) snprintf(b + strlen(b), sizeof b - strlen(b), " %s", e->unit);
        dtext(s, id + 5, b, 22, F_SEMI, U(w - 24), cx, cy - U(lineh(22)) + U(2), 1, D.txt);
    } else dtext(s, id + 5, e->state[0] ? e->state : "-", 18, F_MED, U(w - 24), cx, cy - U(lineh(18)), 1, D.muted);
    scroll_line(s, id + 6, it->label, 14, F_MED, w - 24, x + w / 2, y + h - 12 - lineh(14), 1, D.txt);
    hit(s, X0, Y0, X1, Y1, A_D_TILE, idx);
}

/* climate's hvac_modes, as HA's state gives a list ("['off', 'heat', 'auto']"): the k-th, or 0 */
static int nth_mode(const char *list, int k, char *out, size_t n)
{
    const char *p = list;
    for (int i = 0; (p = strchr(p, '\'')); i++) {
        const char *q = strchr(p + 1, '\''); if (!q) return 0;
        if (i == k) { snprintf(out, n, "%.*s", (int)(q - p - 1), p + 1); return 1; }
        p = q + 1;
    }
    return 0;
}

static const char *mode_icon(const char *m)
{
    return eq(m, "off") ? "power" : eq(m, "heat") ? "fire" : eq(m, "cool") ? "snowflake" : eq(m, "auto") ? "thermostat-auto"
         : eq(m, "heat_cool") ? "sun-snowflake-variant" : eq(m, "dry") ? "water-percent" : eq(m, "fan_only") ? "fan" : "thermostat";
}

/* the thermostat card: the dial (270 degrees, min to max, the part up to the target in the heat colour while it
 * heats), the target big in it with what it is doing above and the room's temperature under, - and + under the dial
 * (the target sent a second after the last press, as HA's), the modes along the bottom */
static void thermo_card(struct scene *s, int id, int id2, int idx, const struct ditem *it, float x, float y, float w, float h)
{
    struct dent *e = &D.e[it->e];
    float X0 = U(x), Y0 = U(y), X1 = U(x + w), Y1 = U(y + h);
    rrect(s, id, X0, Y0, X1, Y1, U(D.radius), D.card, 255);
    stroke(s, id + 1, X0, Y0, X1, Y1, U(D.radius), U(1), D.border, 255);
    float cx = (X0 + X1) / 2;
    scroll_line(s, id + 2, it->label, 16, F_MED, w - 32, x + w / 2, y + 14, 1, D.txt);
    const float PI = 3.14159265f, A0 = 0.75f * PI, A1 = 2.25f * PI;
    float r = U(92), t = U(14), cy = Y0 + U(48) + r;
    float lo = e->tmin < e->tmax ? e->tmin : 45, hi = e->tmin < e->tmax ? e->tmax : 95;
    int off = eq(e->state, "off"), heating = eq(e->act, "heating");
    if (e->pend_at < 0 && s->now + e->pend_at > 5000) e->pend_at = 0;
    float tg = e->pend_at ? e->pend : e->tgt;
    arc(s, id + 3, cx, cy, r, t, A0, A1, D.box, 255);
    if (e->has_tgt && !off) {
        float f = clampf((tg - lo) / (hi - lo), 0, 1);
        uint32_t c = heating ? C_HEAT : gfx_mix(D.box, C_HEAT, 0.55f);
        if (f > 0.002f) arc(s, id + 4, cx, cy, r, t, A0, A0 + (A1 - A0) * f, c, 255);
        float ka = A0 + (A1 - A0) * f;                         /* the target's knob */
        rrect(s, id + 5, cx + r * cosf(ka) - U(9), cy + r * sinf(ka) - U(9), cx + r * cosf(ka) + U(9), cy + r * sinf(ka) + U(9), U(9), D.txt, 255);
    }
    if (e->has_cur && e->tmax > e->tmin) {                     /* the room's temperature: a small mark on the dial */
        float ca = A0 + (A1 - A0) * clampf((e->cur - lo) / (hi - lo), 0, 1);
        rrect(s, id + 6, cx + r * cosf(ca) - U(3), cy + r * sinf(ca) - U(3), cx + r * cosf(ca) + U(3), cy + r * sinf(ca) + U(3), U(3), D.txt, 200);
    }
    char b[48];
    const char *what = off ? "Off" : eq(e->act, "heating") ? "Heating" : eq(e->act, "cooling") ? "Cooling" : eq(e->act, "idle") ? "Idle"
                     : eq(e->act, "off") ? "Off" : e->act[0] ? e->act : "";
    dtext(s, id + 7, what, 14, F_MED, U(160), cx, cy - U(52), 1, heating ? C_HEAT : D.muted);
    if (off || !e->has_tgt) snprintf(b, sizeof b, "%s", off ? "Off" : "-");
    else if (e->tstep > 0 && e->tstep < 1) snprintf(b, sizeof b, "%.1f", tg); else snprintf(b, sizeof b, "%.0f", tg);
    int bw = text_measure(s, b, U(44 * TLINE), F_SEMI);
    dtext(s, id + 8, b, 44, F_SEMI, U(200), cx, cy - U(34), 1, D.txt);
    if (!off && e->has_tgt) dtext(s, id + 9, e->tunit[0] ? e->tunit : "°", 18, F_MED, U(40), cx + bw / 2.0f + U(2), cy - U(26), 0, D.txt);
    if (e->has_cur) {
        snprintf(b, sizeof b, "%.1f %s", e->cur, e->tunit);
        mdi(s, id + 10, "thermometer", cx - U(30), cy + U(32), U(18), D.muted);
        dtext(s, id + 11, b, 14, F_REG, U(120), cx - U(19), cy + U(32) - U(lineh(14)) / 2, 0, D.muted);
    }
    /* - and +: in the dial's gap */
    for (int k = 0; k < 2; k++) {
        float bx = cx + (k ? U(36) : -U(36)), by = cy + r - U(4);
        int pr = pressed(s, A_D_THERMO, idx << 4 | k);
        rrect(s, id2 + k * 2, bx - U(20), by - U(20), bx + U(20), by + U(20), U(20), pr ? D.border : D.box, 255);
        mdi(s, id2 + k * 2 + 1, k ? "plus" : "minus", bx, by, U(18), off ? gfx_mix(D.box, D.txt, 0.38f) : D.txt);
        hit(s, bx - U(24), by - U(24), bx + U(24), by + U(24), A_D_THERMO, idx << 4 | k);
    }
    /* the modes, as HA's mode buttons: the one it is in, in the heat colour */
    char m[24]; int nm = 0; while (nm < 6 && nth_mode(e->modes, nm, m, sizeof m)) nm++;
    float mw = U(48), gap = U(12), mx = cx - (nm * mw + (nm - 1) * gap) / 2, my0 = Y1 - U(14) - U(40);
    for (int k = 0; k < nm; k++) {
        nth_mode(e->modes, k, m, sizeof m);
        int cur = eq(m, e->state), pr = pressed(s, A_D_THERMO, idx << 4 | (k + 2));
        float bx0 = mx + k * (mw + gap);
        rrect(s, id2 + 4 + k * 2, bx0, my0, bx0 + mw, my0 + U(40), U(12), cur ? gfx_mix(D.card, eq(m, "off") ? D.txt : C_HEAT, 0.25f) : pr ? D.border : D.box, 255);
        mdi(s, id2 + 5 + k * 2, mode_icon(m), bx0 + mw / 2, my0 + U(20), U(18), cur ? (eq(m, "off") ? D.txt : C_HEAT) : D.muted);
        hit(s, bx0, my0, bx0 + mw, my0 + U(40), A_D_THERMO, idx << 4 | (k + 2));
    }
}

/* a target set on a thermostat card: to Home Assistant a second after the last press, whichever page is in front */
static void thermo_send(struct scene *s, long long *due)
{
    for (int i = 0; i < D.ne; i++) {
        struct dent *e = &D.e[i];
        if (e->pend_at <= 0) continue;
        long long at = e->pend_at + 1000;
        if (s->now >= at) {
            char v[32]; snprintf(v, sizeof v, "temperature=%g", e->pend);
            send(s, "hc climate.set_temperature\tentity_id=%s\t%s", e->id, v);
            e->pend_at = -s->now;                              /* (shown until HA says it has it, 5 s at most) */
        } else if (!*due || at < *due) *due = at;
    }
}

/* Home Assistant's sections grid, as its CSS grid places cards: four columns, rows of a tile's height, each card in
 * order at the first place after the last one where it fits (a tile 1 x 1, a gauge 1 x 2, a thermostat 2 x 4) */
static void page(struct scene *s, int vi, float ox)
{
    struct dview *v = &D.v[vi];
    int base = ID_DASH + 1 + vi * 300;                         /* (10 + 24 tiles of 12 ids each) */
    if (v->card_title[0]) scroll_line(s, base, v->card_title, 22, F_SEMI, 900, ox + PAGE_X + 1, TITLE_Y, 0, D.txt);
    if (v->camera[0] || v->media[0]) {                       /* no Data Storm behind these, as Kiosk's */
        fill(s, base, (struct rect){ (int)lroundf(U(ox)), 0, (int)lroundf(U(ox) + s->w), s->h }, D.bg);
        if (v->camera[0]) camera_card(s, vi, base, ox); else media_page(s, vi, base, ox);
        return;
    }
    int kind = eq(v->card, "controls") ? 0 : 1;
    enum { MAXC = 4, ROWS = 32 };
    int COLS = v->cols ? v->cols : 4;                          /* the card's columns (cols=), the page's width shared */
    float k = v->size > 0 ? v->size : 1;                       /* its tiles' scale (size=) */
    float TW = (4 * TILE_W + 3 * GAP - (COLS - 1) * GAP) / COLS;
    unsigned char used[ROWS][MAXC]; memset(used, 0, sizeof used);
    float th = tile_h(s, NULL, kind, k);                       /* the grid's row: a tile's height */
    int cr = 0, cc = 0, extra = 0;                             /* the placing cursor (CSS grid's sparse flow) */
    for (int i = 0; i < v->n; i++) {
        const struct ditem *it = &v->it[i];
        int cw = it->card == K_THERMO ? 2 : 1, ch = it->card == K_THERMO ? 4 : it->card == K_GAUGE ? 2 : 1;
        int r = cr, c = cc, found = 0;
        while (!found && r + ch <= ROWS) {
            if (c + cw > COLS) { r++; c = 0; continue; }
            int fit = 1;
            for (int a = 0; a < ch && fit; a++) for (int b = 0; b < cw && fit; b++) fit = !used[r + a][c + b];
            if (fit) found = 1; else c++;
        }
        if (!found) break;
        for (int a = 0; a < ch; a++) for (int b = 0; b < cw; b++) used[r + a][c + b] = 1;
        cr = r; cc = c + cw;
        float x = ox + PAGE_X + c * (TW + GAP), y = TILES_Y + r * (th + GAP);
        float w = cw * TW + (cw - 1) * GAP, h = ch * th + (ch - 1) * GAP;
        int id = base + 10 + i * 12, idx = vi * DI + i;
        if (it->card == K_GAUGE) gauge_card(s, id, idx, it, x, y, w, h);
        else if (it->card == K_THERMO && v->n + extra < DI) { thermo_card(s, id, base + 10 + (DI - 1 - extra) * 12, idx, it, x, y, w, h); extra++; }
        else tile(s, id, idx, it, kind, x, y, th, TW, k);
    }
}

/* the open question: a confirmation, a timer's time, or what a tile knows */
static void sheet_draw(struct scene *s)
{
    if (!D.sheet) return;
    int vi = D.sheet_item / DI, ii = D.sheet_item % DI;
    if (vi >= D.nv || ii >= D.v[vi].n) { D.sheet = SH_NONE; return; }
    struct ditem *it = &D.v[vi].it[ii]; struct dent *e = &D.e[it->e];
    char d[32]; domain(e->id, d, sizeof d); char title[160];
    rrect(s, ID_DASH + 3700, 0, 0, (float)s->w, (float)s->h, 0, 0x000000, 150);
    hit(s, 0, 0, (float)s->w, (float)s->h, A_D_SHADE, 0);
    float w = 420, h = D.sheet == SH_TIMER ? 250 : D.sheet == SH_INFO ? 240 : 170;
    float x0 = (s->w / s->u - w) / 2, y0 = (s->h / s->u - h) / 2;
    rrect(s, ID_DASH + 3701, U(x0), U(y0), U(x0 + w), U(y0 + h), U(D.radius), D.card, 255);
    stroke(s, ID_DASH + 3702, U(x0), U(y0), U(x0 + w), U(y0 + h), U(D.radius), U(1), D.border, 255);
    if (D.sheet == SH_CONFIRM) {
        if (eq(d, "timer")) snprintf(title, sizeof title, "Cancel the %s timer?", it->label);
        else if (eq(d, "vacuum")) snprintf(title, sizeof title, "Start a cleaning cycle on %s?", it->label);
        else snprintf(title, sizeof title, "Run %s?", it->label);
    } else if (D.sheet == SH_TIMER) snprintf(title, sizeof title, "Set the %s timer (hours:minutes)", it->label);
    else snprintf(title, sizeof title, "%s", it->label);
    scroll_line(s, ID_DASH + 3703, title, 18, F_SEMI, w - 40, x0 + 20, y0 + 20, 0, D.txt);
    if (D.sheet == SH_INFO) {
        char st[96]; state_text(e, it->prec, st, sizeof st);
        scroll_line(s, ID_DASH + 3704, st, 28, F_MED, w - 40, x0 + 20, y0 + 62, 0, D.primary);
        scroll_line(s, ID_DASH + 3705, e->id, 13, F_REG, w - 40, x0 + 20, y0 + 110, 0, D.muted);
    }
    if (D.sheet == SH_TIMER) {                                  /* hours and minutes, each with - and + */
        char t[16]; snprintf(t, sizeof t, "%d:%02d", D.timer_h, D.timer_m);
        dtext(s, ID_DASH + 3706, t, 44, F_SEMI, U(w), U(x0 + w / 2), U(y0 + 70), 1, D.txt);
        const char *lb[4] = { "- h", "+ h", "- min", "+ min" };
        for (int k = 0; k < 4; k++) {
            float bx = x0 + 20 + k * ((w - 40) / 4), bw = (w - 40) / 4 - 8;
            rrect(s, ID_DASH + 3710 + k * 2, U(bx), U(y0 + 135), U(bx + bw), U(y0 + 175), U(10), pressed(s, A_D_TIME, k) ? D.border : D.box, 255);
            dtext(s, ID_DASH + 3711 + k * 2, lb[k], 15, F_MED, U(bw), U(bx + bw / 2), U(y0 + 145), 1, D.txt);
            hit(s, U(bx), U(y0 + 135), U(bx + bw), U(y0 + 175), A_D_TIME, k);
        }
    }
    const char *b0 = D.sheet == SH_INFO ? NULL : "Cancel", *b1 = D.sheet == SH_INFO ? "Close" : D.sheet == SH_TIMER ? "Start" : "OK";
    float by = y0 + h - 56;
    if (b0) {
        rrect(s, ID_DASH + 3720, U(x0 + 20), U(by), U(x0 + w / 2 - 6), U(by + 40), U(10), pressed(s, A_D_SHEET, 0) ? D.border : D.box, 255);
        dtext(s, ID_DASH + 3721, b0, 15, F_MED, U(w / 2), U(x0 + w / 4 + 7), U(by + 10), 1, D.txt);
        hit(s, U(x0 + 20), U(by), U(x0 + w / 2 - 6), U(by + 40), A_D_SHEET, 0);
    }
    float bx0 = b0 ? x0 + w / 2 + 6 : x0 + 20;
    rrect(s, ID_DASH + 3722, U(bx0), U(by), U(x0 + w - 20), U(by + 40), U(10), pressed(s, A_D_SHEET, 1) ? gfx_mix(D.primary, 0xFFFFFF, 0.2f) : D.primary, 255);
    dtext(s, ID_DASH + 3723, b1, 15, F_SEMI, U(w / 2), U((bx0 + x0 + w - 20) / 2), U(by + 10), 1, 0x17171B);
    hit(s, U(bx0), U(by), U(x0 + w - 20), U(by + 40), A_D_SHEET, 1);
}

/* ---------------------------------------------------------------- the screen saver */

static float dash_rand(void)                                       /* 0..1 (xorshift: no libc rand state shared) */
{
    D.rnd ^= D.rnd << 13; D.rnd ^= D.rnd >> 17; D.rnd ^= D.rnd << 5;
    return (D.rnd >> 8) / 16777216.0f;
}

/* The text's shadow as Kiosk's (Paint.setShadowLayer(14, 0, 3, 0xE6000000)): its mask blurred, Skia's sigma for a 14 px
 * radius (r * 0.57735 + 0.5), by three box passes; drawn as a text entry of its own, made again when the text is */
struct shadow { char key[64]; float px; int font, pad; struct ui_text_e e; };
static void blur_shadow(struct scene *s, struct shadow *sh, const char *str, float px, int font, float maxw)
{
    if (sh->e.ok && eq(sh->key, str) && sh->px == px && sh->font == font) return;
    const struct ui_text *m = text_mask(s, str, px, font, maxw);
    if (!m || !m->m) return;
    float sigma = 14 * 0.57735f + 0.5f;
    int r = (int)lroundf(sqrtf(12 * sigma * sigma / 3 + 1) / 2), pad = 3 * r + 2;   /* three boxes of 2r+1: that sigma */
    int w = m->w + 2 * pad, h = m->h + 2 * pad;
    uint16_t *a = calloc((size_t)w * h, 2), *b = calloc((size_t)w * h, 2);
    uint8_t *out = malloc((size_t)w * h);
    if (!a || !b || !out) { free(a); free(b); free(out); return; }
    for (int y = 0; y < m->h; y++) for (int x = 0; x < m->w; x++) a[(size_t)(y + pad) * w + x + pad] = m->m[(size_t)y * m->stride + x];
    for (int pass = 0; pass < 3; pass++) {
        for (int y = 0; y < h; y++) {                          /* across, a into b */
            int sum = 0; uint16_t *row = a + (size_t)y * w, *o = b + (size_t)y * w;
            for (int x = -r; x <= r; x++) sum += x >= 0 && x < w ? row[x] : 0;
            for (int x = 0; x < w; x++) {
                o[x] = (uint16_t)(sum / (2 * r + 1));
                int add = x + r + 1, rem = x - r;
                sum += (add < w ? row[add] : 0) - (rem >= 0 ? row[rem] : 0);
            }
        }
        for (int x = 0; x < w; x++) {                          /* down, b into a */
            int sum = 0;
            for (int y = -r; y <= r; y++) sum += y >= 0 && y < h ? b[(size_t)y * w + x] : 0;
            for (int y = 0; y < h; y++) {
                a[(size_t)y * w + x] = (uint16_t)(sum / (2 * r + 1));
                int add = y + r + 1, rem = y - r;
                sum += (add < h ? b[(size_t)add * w + x] : 0) - (rem >= 0 ? b[(size_t)rem * w + x] : 0);
            }
        }
    }
    for (size_t i = 0; i < (size_t)w * h; i++) out[i] = (uint8_t)(a[i] * 0xE6 / 255);
    free(a); free(b);
    free(sh->e.t.m);
    sh->e.t.m = out; sh->e.t.w = w; sh->e.t.h = h; sh->e.t.stride = w; sh->e.ok = 1; sh->e.ver++;
    sh->pad = -pad;                                            /* (where the text's own mask starts in it) */
    snprintf(sh->key, sizeof sh->key, "%s", str); sh->px = px; sh->font = font;
}

static void draw_mask(struct scene *s, int id, struct ui_text_e *e, float x, float y, uint32_t rgb)
{
    struct item *it = emit(s, id, K_TEXT);
    if (!it) return;
    int ix = (int)lroundf(x), iy = (int)lroundf(y);
    it->ref = e; it->ver = e->ver; it->rgb = rgb; it->alpha = 255; it->f[0] = (float)ix; it->f[1] = (float)iy;
    it->box = rect_and((struct rect){ ix, iy, ix + e->t.w, iy + e->t.h }, it->clip);
    if (rect_empty(it->box)) s->n[s->cur]--;
}

/* a line of the clock, centred on cx with its baseline at base (Kiosk's drawText, Paint.Align.CENTER), its shadow under */
static void clock_line(struct scene *s, int id, struct shadow *sh, const char *str, float size, float cx, float base)
{
    float px = size * UI_FONT_LINE;                           /* a line of Google Sans at that size: its baseline is */
    float top = base - 1.065f * size;                          /* 1.065 sizes down it (hhea 966/-286 in the 1.45 line) */
    int font = 0x17;                                           /* (700, as Kiosk's theme.typeface(700)) */
    blur_shadow(s, sh, str, px, font, (float)s->w);
    int w = text_measure(s, str, px, font);
    if (sh->e.ok) draw_mask(s, id, &sh->e, cx - w / 2.0f + sh->pad, top + 3 + sh->pad, 0x000000);
    text(s, id + 1, str, px, font, (float)s->w, cx, top, 1, D.clock_rgb, 255);
}

static void saver_draw(struct scene *s, long long *due)
{
    hole(s, ID_DASH, (struct rect){ 0, 0, s->w, s->h });
    hit(s, 0, 0, (float)s->w, (float)s->h, A_D_WAKE, 0);       /* a touch ends it, and does nothing else */
    if (!D.clock) return;
    time_t t = time(NULL); struct tm tm; localtime_r(&t, &tm);
    char tl[32], dl[64]; int h = tm.tm_hour;
    const char *ampm = "";
    if (!D.f24) { ampm = h >= 12 ? " PM" : " AM"; h %= 12; if (!h) h = 12; }
    if (D.f24) snprintf(tl, sizeof tl, "%02d:%02d", h, tm.tm_min); else snprintf(tl, sizeof tl, "%d:%02d", h, tm.tm_min);
    if (D.secs) snprintf(tl + strlen(tl), sizeof tl - strlen(tl), ":%02d", tm.tm_sec);
    snprintf(tl + strlen(tl), sizeof tl - strlen(tl), "%s", ampm);
    strftime(dl, sizeof dl, "%A, %B %-d", &tm);
    /* Kiosk's sizes: 0.20 and 0.055 of its view's shorter side (its view: the rows between the grip and the band, as
     * ours; measured on the Show 8, Dec 21), at the clock's size setting */
    float dw = (float)s->w, dh = (float)s->h, base = dw < dh ? dw : dh;
    float ts = base * 0.20f * D.clock_scale, ds = base * 0.055f * D.clock_scale, margin = U(40) * 1.0f;
    float bw = (float)text_measure(s, tl, ts * UI_FONT_LINE, 0x17);
    if (D.date) { float w2 = (float)text_measure(s, dl, ds * UI_FONT_LINE, 0x17); if (w2 > bw) bw = w2; }
    float bh = ts * 1.05f + (D.date ? ds * 1.45f : 0);
    /* burn-in protection, as test bench Phosphor's screen saver: a new random place every 20 s, 40 dp from every edge */
    int over = D.clk_x >= 0 && (D.clk_x + bw > dw - margin || D.clk_y + bh > dh - margin);
    if (D.clk_x < 0 || s->now - D.clk_moved >= 20000 || over) {
        float mx = dw - bw - margin, my = dh - bh - margin;
        if (mx < margin + 1) mx = margin + 1;
        if (my < margin + 1) my = margin + 1;
        D.clk_x = margin + dash_rand() * (mx - margin); D.clk_y = margin + dash_rand() * (my - margin); D.clk_moved = s->now;
    }
    float cx = D.clk_x + bw / 2, b0 = D.clk_y + ts * 0.85f;
    static struct shadow st, sd;
    clock_line(s, ID_DASH + 3800, &st, tl, ts, cx, b0);
    if (D.date) clock_line(s, ID_DASH + 3802, &sd, dl, ds, cx, b0 + ds * 1.3f);
    long long next = D.clk_moved + 20000, tick = (s->now / (D.secs ? 1000 : 60000) + 1) * (D.secs ? 1000 : 60000);
    if (tick < next) next = tick;
    if (!*due || next < *due) *due = next;
}

/* the pages wrap ("pages wrap", the default): the scroller runs over LAPS rounds of them, from the middle one, and is
 * put back a whole number of rounds while it rests, so the ends are never reached; a page is its place modulo the
 * pages.  (Without it the scroller is the pages once, its ends stopping the swipe, as before) */
#define LAPS 40
static int page_of(int k) { return D.nv > 0 ? ((k % D.nv) + D.nv) % D.nv : 0; }

void dash_view(struct scene *s, float dt, int *moving, long long *due)
{
    (void)dt;
    float W = s->w / s->u;                                      /* a page, in units */
    int wrap = !D.pages_end && D.nv > 1, laps = wrap ? LAPS : 1;
    D.sc.max = U(W) * (D.nv > 0 ? D.nv * laps - 1 : 0);
    if (!D.started) {                                          /* the page it opens on */
        D.started = 1;
        D.sc.pos = wrap ? U(W) * D.nv * (LAPS / 2) : 0;
        for (int i = 0; i < D.nv && D.start[0]; i++) if (eq(D.v[i].path, D.start)) D.sc.pos += U(W) * i;
    }
    if (wrap && !D.sc.held && !D.snapping && !D.sc.moving && D.sc.vel == 0) {   /* back to the middle round, unseen */
        float lap = U(W) * D.nv, mid = lap * (LAPS / 2);
        while (D.sc.pos < mid - lap) D.sc.pos += lap;
        while (D.sc.pos >= mid + 2 * lap) D.sc.pos -= lap;
    }
    /* snap to a page once the finger lets go: the nearest, or the next one the way it was flicked */
    if (!D.sc.held && !D.snapping && (D.sc.moving || D.sc.vel != 0 || fmodf(D.sc.pos, U(W)) != 0)) {
        float p = D.sc.pos / U(W), v = D.sc.vel;
        int to = (int)lroundf(v > 0.3f ? ceilf(p) : v < -0.3f ? floorf(p) : roundf(p));
        if (to < 0) to = 0;
        if (to > D.nv * laps - 1) to = D.nv * laps - 1;
        D.target = to * U(W); D.snapping = 1; D.sc.vel = 0; D.sc.moving = 0;
    }
    if (D.sc.held) D.snapping = 0;
    if (D.snapping) {
        D.sc.pos += (D.target - D.sc.pos) * 0.3f;
        if (fabsf(D.target - D.sc.pos) < 0.5f) { D.sc.pos = D.target; D.snapping = 0; }
        *moving |= 2;
    }
    D.cur = page_of((int)lroundf(D.sc.pos / U(W)));
    D.saving = D.loaded && storm_saver() && !D.sheet && !D.sc.held && !D.snapping && !s->down && s->now - s->active_at >= D.saver_ms;
    if (D.saving) {
        if (!D.storm_live) fill(s, ID_DASH + 4000, (struct rect){ 0, 0, s->w, s->h }, D.bg);   /* (no storm: black) */
        saver_draw(s, due);
        return;
    }
    if (D.loaded && storm_saver()) { long long t = s->active_at + D.saver_ms; if (t > s->now && (!*due || t < *due)) *due = t; }
    D.clk_x = -1;                                              /* (a new place each time it comes) */
    struct rect win;
    if (D.has_storm && D.storm_live && dash_storm_rect(s, &win)) {                /* black around Data Storm's window, as Kiosk's page */
        fill(s, ID_DASH + 4000, (struct rect){ 0, 0, s->w, win.y0 }, D.bg);
        fill(s, ID_DASH + 4001, (struct rect){ 0, win.y1, s->w, s->h }, D.bg);
        fill(s, ID_DASH + 4002, (struct rect){ 0, win.y0, win.x0, win.y1 }, D.bg);
        fill(s, ID_DASH + 4003, (struct rect){ win.x1, win.y0, s->w, win.y1 }, D.bg);
        hole(s, ID_DASH, win);
    } else fill(s, ID_DASH, (struct rect){ 0, 0, s->w, s->h }, D.bg);
    if (!D.loaded) {
        dtext(s, ID_DASH + 1, "No dashboard here: dash.conf missing", 18, F_REG, U(800), U(PAGE_X), U(TITLE_Y), 0, D.muted);
        return;
    }
    scroll_area(s, (struct rect){ 0, 0, s->w, s->h }, &D.sc, 0, U(W) * D.nv * laps);
    float off = D.sc.pos / s->u;
    page_due = 0;
    thermo_send(s, due);
    int k0 = (int)floorf(off / W);
    for (int k = k0; k <= k0 + 1; k++) {                        /* the (at most) two pages in view */
        float ox = k * W - off;
        if (ox <= -W || ox >= W || k < 0 || k >= D.nv * laps) continue;
        if (k == k0 + 1 && page_of(k) == page_of(k0) && D.nv == 1) continue;
        page(s, page_of(k), ox);
    }
    sheet_draw(s);                                              /* (its scrolling lines' wake-ups too) */
    if (page_due && (!*due || page_due < *due)) *due = page_due;
    /* timers count down: once a second while one runs on a page in view */
    int running = 0;
    for (int i = 0; i < D.ne; i++) if (!strncmp(D.e[i].id, "timer.", 6) && eq(D.e[i].state, "active")) running = 1;
    if (running) { long long t = (s->now / 1000 + 1) * 1000; if (!*due || t < *due) *due = t; }
}

/* ---------------------------------------------------------------- taps */

static void run(struct scene *s, struct ditem *it, const char *action, const char *extra)
{
    send(s, "hc %s\tentity_id=%s%s%s", action, it->entity, extra ? "\t" : "", extra ? extra : "");
}

int dash_act(struct scene *s, int a, int arg, int ev)
{
    if (a == A_D_WAKE) { scene_active(s, "a touch"); return 1; }
    if (a == A_D_VOL) {                                        /* the player's volume: as the finger goes, and where */
        if (arg < 0 || arg >= D.nv || D.v[arg].media_e < 0) return 1;   /* it ends (a tap: there) */
        struct dview *v = &D.v[arg];
        float x0 = U(PAGE_X) + U(169.5f), x1 = s->w - U(PAGE_X) - U(18);
        float val = (s->x - x0) / (x1 - x0); val = val < 0 ? 0 : val > 1 ? 1 : val;
        D.vol_drag = val; D.vol_dragging = ev == EV_DRAG;
        if (ev == EV_DRAG && s->now - D.vol_sent < 300) return 1;
        D.vol_sent = s->now;
        char x[40]; snprintf(x, sizeof x, "volume_level=%.2f", val);
        send(s, "hc media_player.volume_set\tentity_id=%s\t%s", v->media, x);
        if (ev != EV_DRAG) D.e[v->media_e].vol = val;            /* (as Home Assistant will say) */
        return 1;
    }
    if (ev != EV_TAP) return 1;
    if (a == A_D_MEDIA) {
        int vi = D.cur; if (vi < 0 || vi >= D.nv || !D.v[vi].media[0]) return 1;
        static const char *const what[3] = { "media_player.media_previous_track", "media_player.media_play_pause", "media_player.media_next_track" };
        if (arg >= 0 && arg < 3) send(s, "hc %s\tentity_id=%s", what[arg], D.v[vi].media);
        return 1;
    }
    if (a == A_D_THERMO) {                                     /* - / + / a mode, of a thermostat card */
        int idx = arg >> 4, op = arg & 15, vi = idx / DI, ii = idx % DI;
        if (vi >= D.nv || ii >= D.v[vi].n) return 1;
        struct ditem *it = &D.v[vi].it[ii]; struct dent *e = &D.e[it->e];
        if (op < 2) {
            if (eq(e->state, "off") || !e->has_tgt) return 1;
            float step = e->tstep > 0 ? e->tstep : 0.5f, t = (e->pend_at ? e->pend : e->tgt) + (op ? step : -step);
            if (e->tmax > e->tmin) t = clampf(t, e->tmin, e->tmax);
            e->pend = roundf(t / step) * step; e->pend_at = s->now;
        } else {
            char m[24];
            if (nth_mode(e->modes, op - 2, m, sizeof m)) { char x[48]; snprintf(x, sizeof x, "hvac_mode=%s", m); run(s, it, "climate.set_hvac_mode", x); }
        }
        return 1;
    }
    if (a == A_D_LINK) {
        if (arg >= 0 && arg < D.nv && D.v[arg].link_url[0] && s->p->open_url) s->p->open_url(s->ctx, D.v[arg].link_url);
        return 1;
    }
    if (a == A_D_SHADE) { D.sheet = SH_NONE; return 1; }
    if (a == A_D_TIME) {
        if (arg == 0 && D.timer_h > 0) D.timer_h--;
        if (arg == 1 && D.timer_h < 23) D.timer_h++;
        if (arg == 2) { D.timer_m -= 5; if (D.timer_m < 0) { D.timer_m = D.timer_h ? 55 : 0; if (D.timer_h) D.timer_h--; } }
        if (arg == 3) { D.timer_m += 5; if (D.timer_m > 55) { D.timer_m = 0; if (D.timer_h < 23) D.timer_h++; } }
        if (!D.timer_h && D.timer_m < 5) D.timer_m = 5;        /* (5 minutes at least: no timer of no length) */
        return 1;
    }
    if (a == A_D_SHEET) {
        int vi = D.sheet_item / DI, ii = D.sheet_item % DI;
        if (arg == 1 && vi < D.nv && ii < D.v[vi].n) {
            struct ditem *it = &D.v[vi].it[ii]; char d[32]; domain(it->entity, d, sizeof d);
            if (D.sheet == SH_TIMER && (D.timer_h || D.timer_m)) { char x[40]; snprintf(x, sizeof x, "duration=%d:%02d:00", D.timer_h, D.timer_m); run(s, it, "timer.start", x); }
            else if (D.sheet == SH_CONFIRM) run(s, it, eq(d, "timer") ? "timer.cancel" : eq(d, "vacuum") ? "vacuum.start" : "button.press", NULL);
        }
        D.sheet = SH_NONE;
        return 1;
    }
    if (a != A_D_TILE) return 0;
    int vi = arg / DI, ii = arg % DI;
    if (vi >= D.nv || ii >= D.v[vi].n) return 1;
    struct dview *v = &D.v[vi]; struct ditem *it = &v->it[ii]; struct dent *e = &D.e[it->e];
    char d[32]; domain(it->entity, d, sizeof d);
    D.sheet_item = arg;
    if (eq(v->card, "controls")) { run(s, it, "homeassistant.toggle", NULL); return 1; }
    if (eq(d, "timer") && eq(e->state, "idle")) {               /* the time asked for, its last duration to start from */
        long long sec = parse_hms(e->dur); if (sec <= 0) sec = 600;
        D.timer_h = (int)(sec / 3600); D.timer_m = (int)(sec % 3600 / 60 / 5 * 5);   /* (the picker's 5 minute steps) */
        if (!D.timer_h && D.timer_m < 5) D.timer_m = 5;
        D.sheet = SH_TIMER; return 1;
    }
    if (eq(d, "timer") || eq(d, "vacuum") || eq(d, "button")) { D.sheet = SH_CONFIRM; return 1; }
    D.sheet = SH_INFO;
    return 1;
}

int dash_sheet_open(void) { return D.sheet != SH_NONE; }
