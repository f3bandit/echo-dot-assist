/* See ui.h: the Echo's own Settings screen, from the Settings button in the drawer.  The same settings as the settings
 * page (hassmic's table, asked for as "sl", each an "S" line: hassmic's screen.c settings_list), on the same pages,
 * with the same words: each one's line under its name, its help behind the (i), its choices' names (settings_text.h,
 * made from web/app.js by tools/mksettext.py).  A change is "ss <name>\t<value>", as the page sets it (saved, Home
 * Assistant told); the list comes again after it.
 *
 *   left   the pages (Voice, Wake word, Sound, Lights, Screen, Music & Bluetooth, Features, Thread & Zigbee, System:
 *          those with a setting here), Back on top
 *   right  the page's settings: a switch, a choice (a list to pick from), a number (- and +); an (i) where it has help
 * Left alone for three minutes, the screen goes back to the home app. */
#include "ui.h"
#include "settings_text.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SET_MAX   200
#define NPAGE     12
#define RAIL      236
#define ROWH      86
#define IDLE_MS   180000

struct srow { char name[48], group[24], value[96], unit[12], label[80], choices[1100]; char type; int min, max, page; const struct settext *t; };
static struct srow rows[SET_MAX], inc[SET_MAX]; static int nrows, ninc, asked;
static struct { const char *id, *title; } pg[NPAGE]; static int npg;
static int cur;                                        /* the page shown (index into pg) */
static struct scroller list_sc, pop_sc;
static int pop, pop_row;                               /* 0 none, 1 help, 2 a choice's list; which row */
static long long opened_at;

static const struct settext *text_of(const char *name)
{
    for (int i = 0; settexts[i].name; i++) if (!strcmp(settexts[i].name, name)) return &settexts[i];
    return NULL;
}

/* the page a setting is on, as the settings page's pageOf: MOVED by its name (or its parent's), else its group's */
static const char *page_of(const struct srow *r)
{
    const char *key = r->t && r->t->parent[0] ? r->t->parent : r->name;
    for (int i = 0; setmoved[i].name; i++) if (!strcmp(setmoved[i].name, key)) return setmoved[i].page;
    if (!strcmp(r->name, "home_app")) return "screen";
    for (int i = 0; setpages[i].id; i++) {
        char g[120]; snprintf(g, sizeof g, ",%s,", setpages[i].groups); char k[40]; snprintf(k, sizeof k, ",%s,", r->group);
        if (strstr(g, k)) return setpages[i].id;
    }
    return NULL;
}

static void build_pages(void)
{
    npg = 0;
    for (int i = 0; setpages[i].id && npg < NPAGE; i++) {
        int any = 0;
        for (int k = 0; k < nrows && !any; k++) { const char *p = page_of(&rows[k]); any = p && !strcmp(p, setpages[i].id) && !(rows[k].t && rows[k].t->hidden); }
        if (any) { pg[npg].id = setpages[i].id; pg[npg].title = setpages[i].title; npg++; }
    }
    for (int k = 0; k < nrows; k++) {
        const char *p = page_of(&rows[k]); rows[k].page = -1;
        if (rows[k].t && rows[k].t->hidden) continue;
        for (int i = 0; p && i < npg; i++) if (!strcmp(pg[i].id, p)) rows[k].page = i;
    }
    if (cur >= npg) cur = 0;
}

/* ---------------------------------------------------------------- hassmic's lines */

static void field(char *out, size_t n, const char **p)
{
    size_t k = 0;
    while (**p && **p != '\t') { if (k + 1 < n) out[k++] = **p; (*p)++; }
    out[k] = 0;
    if (**p == '\t') (*p)++;
}

int settings_msg(struct scene *s, const char *cmd, const char *a)
{
    (void)s;
    if (eq(cmd, "S.")) {
        nrows = 0;
        for (int i = 0; i < ninc; i++) if (eq(inc[i].name, "home_app")) rows[nrows++] = inc[i];   /* (first on its page, as on the page) */
        for (int i = 0; i < ninc; i++) if (!eq(inc[i].name, "home_app")) rows[nrows++] = inc[i];
        ninc = 0;
        build_pages();
        return 1;
    }
    if (!eq(cmd, "S")) return 0;
    if (ninc >= SET_MAX) return 1;
    struct srow *r = &inc[ninc]; memset(r, 0, sizeof *r); char t[4], mn[16], mx[16];
    field(r->name, sizeof r->name, &a); field(r->group, sizeof r->group, &a); field(t, sizeof t, &a); field(r->value, sizeof r->value, &a);
    field(mn, sizeof mn, &a); field(mx, sizeof mx, &a); field(r->unit, sizeof r->unit, &a); field(r->choices, sizeof r->choices, &a);
    field(r->label, sizeof r->label, &a);
    r->type = t[0]; r->min = atoi(mn); r->max = atoi(mx); r->t = text_of(r->name);
    ninc++;
    return 1;
}

/* ---------------------------------------------------------------- opening, closing */

void settings_open(struct scene *s)
{
    if (!asked) { asked = 1; }
    send(s, "sl");
    cur = 0; pop = 0; scroll_to(&list_sc, 0);
    opened_at = s->now;
    go_home(s, V_SETTINGS); ask_own(s);
    scene_active(s, "the settings screen");
}

static void close_settings(struct scene *s) { pop = 0; go_home(s, home_view(s)); }

/* ---------------------------------------------------------------- the words */

/* a choice's name as the page names it: CHOICE_NAMES, the home app's own, else the value, its first letter capital */
static void choice_label(struct scene *s, const struct srow *r, const char *v, char *out, size_t n)
{
    for (int i = 0; setchoices[i].name; i++) if (!strcmp(setchoices[i].name, r->name) && !strcmp(setchoices[i].value, v)) { snprintf(out, n, "%s", setchoices[i].label); return; }
    if (!strcmp(r->name, "home_app")) {
        if (!strcmp(v, "@dash")) { snprintf(out, n, "The dashboard"); return; }
        if (!strcmp(v, "@music")) { snprintf(out, n, "The music page"); return; }
        if (!v[0]) { snprintf(out, n, "The face"); return; }
        if (!strcmp(v, "-")) { snprintf(out, n, "Not chosen"); return; }
        for (int i = 0; i < s->napps; i++) if (!strcmp(s->apps[i].pkg, v)) { snprintf(out, n, "%s", s->apps[i].label); return; }
    }
    if (!strcmp(r->name, "music_player") && !strcmp(v, "music_assistant")) { snprintf(out, n, "Music Assistant"); return; }
    if (!strcmp(r->name, "music_player") && !strncmp(v, "otogakure:", 10)) { snprintf(out, n, "Otogakure – %s", v + 10); return; }   /* (as the page */
    if (!strcmp(r->name, "music_player") && !strncmp(v, "media_player.", 13)) { snprintf(out, n, "Home Assistant: %s", v + 13); return; }   /* names them) */
    if (!strcmp(r->name, "otogakure_profile")) { snprintf(out, n, "%s", v); return; }   /* (a name as Otogakure has it) */
    snprintf(out, n, "%s", v);
    for (char *c = out; *c; c++) if (*c == '_') *c = ' ';
    if (out[0] >= 'a' && out[0] <= 'z') out[0] -= 32;
}

static void value_text(struct scene *s, const struct srow *r, char *out, size_t n)
{
    if (r->type == 'c') { choice_label(s, r, r->value, out, n); return; }
    int v = atoi(r->value);
    if (!strcmp(r->name, "timer_ring")) { if (!v) snprintf(out, n, "until stopped"); else if (v < 60) snprintf(out, n, "%d s", v); else snprintf(out, n, "%d min%s", v / 60, v % 60 ? " +" : ""); return; }
    if (r->unit[0]) snprintf(out, n, "%d %s", v, r->unit); else snprintf(out, n, "%d", v);
}

/* words on up to max lines of maxw, cut at spaces; the y under the last */
static float wrap(struct scene *s, int id, const char *p, float px, float maxw, float x, float y, float lh, int max, uint32_t rgb, int idmax)
{
    char line[400]; int lines = 0;
    while (*p && lines < max && id < idmax) {
        size_t n = 0, cut = 0; const char *q = p;
        while (*q && n < sizeof line - 1) {
            line[n] = *q; line[n + 1] = 0;
            if (text_measure(s, line, px, 0) > maxw) break;
            if (*q == ' ') cut = n;
            n++; q++;
        }
        if (*q && cut && n < sizeof line - 1) { n = cut; q = p + cut + 1; }
        line[n] = 0;
        text(s, id++, line, px, 0, maxw + 4, x, y, 0, rgb, 255);
        y += lh; lines++; p = q;
        while (*p == ' ') p++;
    }
    return y;
}

/* ---------------------------------------------------------------- drawing */

static void toggle(struct scene *s, int id, float cx, float cy, int on)
{
    float w = U(56), h = U(30), kr = U(12);
    rrect(s, id, cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2, h / 2, on ? 0x1E6E8C : 0x3A3E45, 255);
    float kx = on ? cx + w / 2 - h / 2 : cx - w / 2 + h / 2;
    rrect(s, id + 1, kx - kr, cy - kr, kx + kr, cy + kr, kr, on ? ACCENT : 0xC9CCD1, 255);
}

static void row_draw(struct scene *s, int k, int slot, float x0, float x1, float y)
{
    struct srow *r = &rows[k];
    int id = ID_SET + 200 + slot * 16;
    float cy = y + U(ROWH) / 2, ctl = U(230);
    rrect(s, id, x0, y + U(4), x1, y + U(ROWH) - U(4), U(14), SURF, 255);
    float tx = x0 + U(22), tw = x1 - x0 - U(44) - ctl;
    int has_help = r->t && r->t->help[0];
    float lw = fminf((float)text_width(s, r->label, U(19), 1, tw - (has_help ? U(40) : 0)), tw - (has_help ? U(40) : 0));
    text(s, id + 1, r->label, U(19), 1, tw - (has_help ? U(40) : 0), tx, cy - U(26), 0, FG, 255);
    if (has_help) {
        icon(s, id + 2, IC_INFO, tx + lw + U(20), cy - U(14), U(11), DIM, SURF);
        hit(s, tx + lw + U(4), cy - U(36), tx + lw + U(40), cy + U(6), A_S_BASE + 3, k);
    }
    if (r->t && r->t->sub[0]) text(s, id + 10, r->t->sub, U(15), 0, tw, tx, cy + U(4), 0, DIM, 255);

    char v[160];
    if (r->type == 'b') {
        toggle(s, id + 11, x1 - U(56), cy, atoi(r->value) != 0);
        hit(s, x1 - ctl, y, x1, y + U(ROWH), A_S_BASE + 4, k);
    } else if (r->type == 'c') {
        value_text(s, r, v, sizeof v);
        text(s, id + 11, v, U(17), 0, ctl - U(40), x1 - U(48), cy - U(12), 2, ACCENT, 255);
        icon(s, id + 12, IC_CHEVRON, x1 - U(28), cy, U(9), DIM, SURF);
        hit(s, x1 - ctl, y, x1, y + U(ROWH), A_S_BASE + 5, k);
    } else {
        value_text(s, r, v, sizeof v);
        float bx1 = x1 - U(42), bx0 = x1 - ctl + U(20);
        round_button(s, id + 3, bx0, cy, U(20), IC_MINUS, SURF2, FG, A_S_BASE + 6, k);
        text(s, id + 13, v, U(17), 1, ctl - U(110), (bx0 + bx1) / 2, cy - U(12), 1, FG, 255);
        round_button(s, id + 6, bx1, cy, U(20), IC_PLUS, SURF2, FG, A_S_BASE + 7, k);
    }
}

void settings_view(struct scene *s, float dt, int *moving, long long *due)
{
    (void)dt;
    float w = s->w, h = s->h, rw = U(RAIL);
    if (s->now - s->active_at >= IDLE_MS && s->now - opened_at >= IDLE_MS) { close_settings(s); return; }
    long long back = (s->active_at > opened_at ? s->active_at : opened_at) + IDLE_MS;
    if (!*due || back < *due) *due = back;
    fill(s, ID_SET, (struct rect){ 0, 0, s->w, s->h }, BG);
    /* the pages */
    fill(s, ID_SET + 1, (struct rect){ 0, 0, (int)rw, s->h }, 0x0B0D10);
    round_button(s, ID_SET + 2, U(40), U(40), U(22), IC_BACK, SURF2, FG, A_S_BASE + 1, 0);
    text(s, ID_SET + 11, "Settings", U(24), 1, rw - U(80), U(76), U(25), 0, FG, 255);
    for (int i = 0; i < npg; i++) {
        float y = U(92) + i * U(54);
        int on = i == cur, p = pressed(s, A_S_BASE + 2, i);
        if (on || p) rrect(s, ID_SET + 20 + i * 3, U(12), y, rw - U(12), y + U(46), U(23), on ? 0x123D4F : SURF2, 255);
        text(s, ID_SET + 21 + i * 3, pg[i].title, U(17), on, rw - U(48), U(32), y + U(11), 0, on ? FG : DIM, 255);
        hit(s, 0, y, rw, y + U(46), A_S_BASE + 2, i);
    }
    if (!nrows) {
        text(s, ID_SET + 90, asked ? "Loading the settings…" : "", U(20), 0, w - rw - U(80), rw + U(40), U(40), 0, DIM, 255);
        return;
    }
    /* the page's settings */
    float x0 = rw + U(24), x1 = w - U(24);
    text(s, ID_SET + 91, npg ? pg[cur].title : "", U(28), 1, x1 - x0, x0 + U(6), U(22), 0, FG, 255);
    struct rect r = { (int)x0, (int)U(76), (int)x1 + 1, s->h }, saved;
    int on_page[SET_MAX], n = 0;
    for (int k = 0; k < nrows; k++) if (rows[k].page == cur) on_page[n++] = k;
    scroll_area(s, r, &list_sc, 1, n * U(ROWH) + U(20));
    clip_push(s, r, &saved);
    int slots = (MAXID - (ID_SET + 200)) / 16 - 12;           /* (the ids rows may use, the popups' after them) */
    for (int i = 0, slot = 0; i < n && slot < slots; i++) {
        float y = r.y0 - list_sc.pos + i * U(ROWH);
        if (y + U(ROWH) < r.y0 || y > h) continue;
        row_draw(s, on_page[i], slot++, x0, x1, y);
    }
    clip_pop(s, saved);
    /* a popup: the help, or a choice's list */
    if (pop && pop_row < nrows) {
        struct srow *pr = &rows[pop_row]; int pid = MAXID - 190;
        rrect(s, pid, 0, 0, w, h, 0, 0x000000, 170);
        hit(s, 0, 0, w, h, A_S_BASE + 8, 0);
        float cw = fminf(w - U(120), U(720)), cx0 = (w - cw) / 2, cy0 = U(50), cy1 = h - U(50);
        rrect(s, pid + 1, cx0, cy0, cx0 + cw, cy1, U(20), SURF, 255);
        hit(s, cx0, cy0, cx0 + cw, cy1, A_NONE, 0);
        text(s, pid + 2, pr->label, U(22), 1, cw - U(110), cx0 + U(28), cy0 + U(22), 0, FG, 255);
        round_button(s, pid + 3, cx0 + cw - U(40), cy0 + U(38), U(20), IC_CLOSE, SURF2, FG, A_S_BASE + 8, 0);
        struct rect pr_r = { (int)cx0, (int)(cy0 + U(74)), (int)(cx0 + cw), (int)(cy1 - U(14)) }, ps;
        if (pop == 1) {
            const char *help = pr->t ? pr->t->help : "";
            clip_push(s, pr_r, &ps);
            float y = pr_r.y0 - pop_sc.pos;
            float end = wrap(s, pid + 20, help, U(18), cw - U(56), cx0 + U(28), y, U(28), 60, 0xC8CDD3, MAXID - 2);
            clip_pop(s, ps);
            scroll_area(s, pr_r, &pop_sc, 1, end - y + U(10));
        } else {
            char names[1100]; snprintf(names, sizeof names, "%s", pr->choices);
            const char *opt[64]; int no = 0;
            for (char *c = names, *e; c && no < 64; c = e ? e + 1 : NULL) { e = strchr(c, ','); if (e) *e = 0; opt[no++] = c; }
            scroll_area(s, pr_r, &pop_sc, 1, no * U(58) + U(10));
            clip_push(s, pr_r, &ps);
            for (int i = 0; i < no && i < 60; i++) {
                float y = pr_r.y0 - pop_sc.pos + i * U(58);
                char lb[160]; choice_label(s, pr, opt[i], lb, sizeof lb);
                int sel = !strcmp(opt[i], pr->value), p = pressed(s, A_S_BASE + 9, i);
                if (sel || p) rrect(s, pid + 20 + i * 3, cx0 + U(14), y + U(4), cx0 + cw - U(14), y + U(54), U(14), sel ? 0x123D4F : SURF2, 255);
                text(s, pid + 21 + i * 3, lb, U(18), sel, cw - U(110), cx0 + U(32), y + U(17), 0, sel ? FG : 0xC8CDD3, 255);
                if (sel) icon(s, pid + 22 + i * 3, IC_CHECK, cx0 + cw - U(46), y + U(29), U(10), ACCENT, 0x123D4F);
                hit(s, cx0, y, cx0 + cw, y + U(58), A_S_BASE + 9, i);
            }
            clip_pop(s, ps);
        }
    }
    (void)moving;
}

/* ---------------------------------------------------------------- touches */

static void set(struct scene *s, struct srow *r, const char *v)
{
    snprintf(r->value, sizeof r->value, "%s", v);              /* shows at once; the list again after it says how it went */
    send(s, "ss %s\t%s", r->name, v);
}

int settings_act(struct scene *s, int a, int arg, int ev)
{
    if (ev != EV_TAP) return 1;
    int k = arg; struct srow *r = k >= 0 && k < nrows ? &rows[k] : NULL;
    switch (a - A_S_BASE) {
    case 1: close_settings(s); break;
    case 2: if (arg >= 0 && arg < npg) { cur = arg; scroll_to(&list_sc, 0); } break;
    case 3: if (r) { pop = 1; pop_row = k; scroll_to(&pop_sc, 0); } break;
    case 4: if (r) set(s, r, atoi(r->value) ? "off" : "on"); break;
    case 5: if (r) { pop = 2; pop_row = k; scroll_to(&pop_sc, 0); } break;
    case 6: case 7: if (r) {
        int range = r->max - r->min, step = range > 300 ? 10 : range > 100 ? 5 : 1;
        int v = atoi(r->value) + (a - A_S_BASE == 7 ? step : -step);
        if (v < r->min) v = r->min;
        if (v > r->max) v = r->max;
        char b[16]; snprintf(b, sizeof b, "%d", v); set(s, r, b);
    } break;
    case 8: pop = 0; break;
    case 9: if (pop == 2 && pop_row < nrows) {
        struct srow *pr = &rows[pop_row]; char names[1100]; snprintf(names, sizeof names, "%s", pr->choices);
        int i = 0; char *c = names, *e;
        for (; c; c = e ? e + 1 : NULL, i++) { e = strchr(c, ','); if (e) *e = 0; if (i == arg) { set(s, pr, c); break; } }
        pop = 0;
    } break;
    }
    return 1;
}
