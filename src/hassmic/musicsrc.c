/* See musicsrc.h: the music sources, the setting music_player, and the worker that runs what may not run under the
 * locks of those who call in (Home Assistant's watch list: core_lock; a cover's download: the network). */
#include "musicsrc.h"
#include "core.h"
#include "ha_link.h"
#include "mass.h"
#include "screen.h"
#include "sendspin.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MAXSRC  8
#define MAXPL   16
#define PLAYER_MA "music_assistant"

static pthread_mutex_t lk = PTHREAD_MUTEX_INITIALIZER;
static const struct music_player *srcs[MAXSRC]; static int nsrc;
static const struct music_player *active;           /* (lk) */
static char player[96] = PLAYER_MA;                 /* (lk) the setting's value */
static char saved[96];                              /* what the state file said at start (kept in the choices) */
static char ha_url[160];
static void state_path(char *out, size_t n, const char *f)
{
    const char *d = getenv("HASSMIC_STATE");
    snprintf(out, n, "%s/%s", d ? d : "/data/local/hassmic/state", f);
}
static char choice_buf[MAXPL][96]; static const char *choice_ptr[MAXPL]; static int nchoice;

/* ---------------------------------------------------------------- Music Assistant: Sendspin plays, mass.c browses */

static int ma_claims(const char *p) { return !strcmp(p, PLAYER_MA); }
static void ma_select(const char *p) { if (p) mass_replay(); }   /* (its lines were held back while another was active) */
static int ma_control(const char *cmd, long long arg) { return sendspin_control(cmd, arg); }
static const char *ma_label(void) { return "Music Assistant"; }
static const struct music_player musicsrc_ma = {
    .name = "Music Assistant", .claims = ma_claims, .select = ma_select, .control = ma_control, .ui = mass_ui,
    .tabs = "now queue library search speakers", .cats = "", .label = ma_label,
};

/* ---------------------------------------------------------------- the registry and the setting */

static void builtins(void);
void musicsrc_register(const struct music_player *s)
{
    pthread_mutex_lock(&lk);
    builtins();
    if (nsrc < MAXSRC) srcs[nsrc++] = s;
    pthread_mutex_unlock(&lk);
}

static const struct music_player *owner(const char *p)       /* (lk) */
{
    for (int i = 0; i < nsrc; i++) if (srcs[i]->claims(p)) return srcs[i];
    return NULL;
}

/* "msrc": what the page shows of the active source.  Never under lk: a source's label takes its own lock, and a
 * source calls in here (musicsrc_replay) with its lock held */
static void tell_screen(void)
{
    char l[400];
    pthread_mutex_lock(&lk); const struct music_player *s = active; pthread_mutex_unlock(&lk);
    if (!s) return;
    snprintf(l, sizeof l, "msrc %d\t%s\t%s\t%s", s == &musicsrc_ma ? -1 : 1, s->tabs, s->label ? s->label() : s->name, s->cats);
    screen_line(l);
}

static void save_player(void)
{
    char p[300]; state_path(p, sizeof p, "music_player");
    FILE *f = fopen(p, "w");
    if (f) { fprintf(f, "%s\n", player); fclose(f); }
}

/* the choices: Music Assistant, the media players the dashboard's file names (and its Home Assistant address), and
 * Otogakure's rooms */
static void read_dash(void)
{
    const char *path = getenv("HMUI_DASH"); char l[640];   /* (web.c dash_check: lines of up to 600) */
    FILE *f = fopen(path ? path : "/data/local/hassmic/dash.conf", "r");
    nchoice = 0;
    snprintf(choice_buf[nchoice], sizeof choice_buf[0], "%s", PLAYER_MA); choice_ptr[nchoice] = choice_buf[nchoice]; nchoice++;
    while (f && fgets(l, sizeof l, f)) {
        l[strcspn(l, "\r\n")] = 0;
        char *tab = strchr(l, '\t'); if (!tab) continue;
        *tab++ = 0; char *end = strchr(tab, '\t'); if (end) *end = 0;
        if (!strcmp(l, "ha")) { snprintf(ha_url, sizeof ha_url, "%s", tab); size_t k = strlen(ha_url); if (k && ha_url[k - 1] == '/') ha_url[k - 1] = 0; }
        else if ((!strcmp(l, "media") || !strcmp(l, "player")) && !strncmp(tab, "media_player.", 13)) {
            int dup = 0; for (int i = 0; i < nchoice; i++) dup |= !strcmp(choice_ptr[i], tab);
            if (!dup && nchoice < MAXPL) { snprintf(choice_buf[nchoice], sizeof choice_buf[0], "%s", tab); choice_ptr[nchoice] = choice_buf[nchoice]; nchoice++; }
        }
    }
    if (f) fclose(f);
    char oto[8][96]; int no = musicsrc_oto_rooms(oto, 8);       /* Otogakure's rooms, as it last named them */
    for (int i = 0; i < no && nchoice < MAXPL; i++) { snprintf(choice_buf[nchoice], sizeof choice_buf[0], "%s", oto[i]); choice_ptr[nchoice] = choice_buf[nchoice]; nchoice++; }
    const char *keep[2] = { player, saved };                    /* the value set, and the one saved: always choosable */
    for (int k = 0; k < 2; k++) {
        if (!keep[k][0]) continue;
        int dup = 0; for (int i = 0; i < nchoice; i++) dup |= !strcmp(choice_ptr[i], keep[k]);
        if (!dup && nchoice < MAXPL) { snprintf(choice_buf[nchoice], sizeof choice_buf[0], "%s", keep[k]); choice_ptr[nchoice] = choice_buf[nchoice]; nchoice++; }
    }
}

const char *musicsrc_player(void) { return player; }
const char *musicsrc_ha_url(void) { return ha_url; }

int musicsrc_choices(const char *const **names)
{
    pthread_mutex_lock(&lk); read_dash(); pthread_mutex_unlock(&lk);
    *names = choice_ptr; return nchoice;
}

static void builtins(void)                                       /* (lk) */
{
    if (nsrc) return;
    srcs[nsrc++] = &musicsrc_ma; srcs[nsrc++] = &musicsrc_ha; srcs[nsrc++] = &musicsrc_oto;
}

int musicsrc_set(const char *p)
{
    if (!p || !p[0]) return -1;
    pthread_mutex_lock(&lk);
    builtins();                                                 /* (the settings may come before musicsrc_init) */
    const struct music_player *was = active, *now = owner(p);
    if (!now) now = &musicsrc_ma;                               /* (a player no source takes: Music Assistant's) */
    int same = was == now && !strcmp(player, p);
    snprintf(player, sizeof player, "%s", p);
    active = now;
    pthread_mutex_unlock(&lk);
    if (same) return 0;
    save_player();
    fprintf(stderr, "music: the music player is %s (%s)\n", p, now->name);
    if (was && was != now && was->select) was->select(NULL);
    screen_music_feed_gone();                                   /* the old one's track: the new one tells its own */
    tell_screen();
    if (now->select) now->select(p);
    return 0;
}

int musicsrc_is_ma(void)
{
    pthread_mutex_lock(&lk); int r = !active || active == &musicsrc_ma; pthread_mutex_unlock(&lk);
    return r;
}

int musicsrc_control(const char *cmd, long long arg)
{
    pthread_mutex_lock(&lk); const struct music_player *s = active; pthread_mutex_unlock(&lk);
    return s && s->control ? s->control(cmd, arg) : -1;
}

void musicsrc_ui(const char *line)
{
    pthread_mutex_lock(&lk); const struct music_player *s = active; pthread_mutex_unlock(&lk);
    if (s && s->ui) s->ui(line);
    else if (!strncmp(line, "ml ", 3)) {                        /* a list it has none of: none, so the page stops waiting */
        char l[64]; snprintf(l, sizeof l, "E %d", atoi(line + 3)); screen_line(l);
    }
}

void musicsrc_replay(void)
{
    char p[96];
    tell_screen();
    pthread_mutex_lock(&lk); const struct music_player *s = active; snprintf(p, sizeof p, "%s", player); pthread_mutex_unlock(&lk);
    if (s && s != &musicsrc_ma && s->select) s->select(p);      /* (Music Assistant replays itself: mass_replay) */
}

void musicsrc_relabel(void) { tell_screen(); }

void musicsrc_init(void)
{
    static int done;
    if (done) return;
    done = 1;
    pthread_mutex_lock(&lk); builtins(); pthread_mutex_unlock(&lk);
    char p[300]; state_path(p, sizeof p, "music_player");
    FILE *f = fopen(p, "r");
    if (f) { if (fgets(saved, sizeof saved, f)) saved[strcspn(saved, "\r\n")] = 0; fclose(f); }
    pthread_mutex_lock(&lk); active = &musicsrc_ma; read_dash(); pthread_mutex_unlock(&lk);
    if (saved[0]) musicsrc_set(saved);
}
