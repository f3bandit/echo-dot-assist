/* A Home Assistant media player as the screen's music source (musicsrc.h): any media_player entity, so any player
 * Home Assistant has an integration for (Sonos, Cast, Spotify Connect, a TV), through the keyed ESPHome link.
 *
 *   now playing  the entity's state and attributes, watched (ha_link.h esphome_ha_watch): media_title, media_artist,
 *                media_album_name, entity_picture (the cover, fetched from Home Assistant: dash.conf's "ha" address),
 *                media_position at media_position_updated_at, media_duration, volume_level, is_volume_muted,
 *                shuffle, repeat, supported_features (which buttons it takes)
 *   commands     Home Assistant's media_player actions: media_play, media_pause, media_stop, media_next_track,
 *                media_previous_track, media_seek, volume_set, volume_mute, shuffle_set, repeat_set
 *   library      one list, "favorites": the player's source_list (a Sonos: its favourites, radio included); a tap
 *                plays it (media_player.select_source)
 * Actions need the device's "Allow the device to perform Home Assistant actions" in Home Assistant. */
#include "musicsrc.h"
#include "core.h"
#include "ha_link.h"
#include "http.h"
#include "screen.h"
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define ART_CAP (2 * 1024 * 1024)
#define NFAV    64

static pthread_mutex_t lk = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static char ent[96];                                   /* (lk) "" not active */
static struct {
    char state[24], title[160], artist[160], album[160], pic[600], pos_at[48], repeat[8], name[96];
    double pos, dur, vol; int muted, shuffle, feats, have_pos;
    char fav[NFAV][96]; int nfav;
} st;                                                  /* (lk) */
static int watch_req, art_req; static char art_for[600]; static unsigned art_gen;   /* (lk) the worker's */
static int started;

static int truthy(const char *v) { return !strcasecmp(v, "true") || !strcmp(v, "1") || !strcasecmp(v, "on"); }

/* "2026-12-22T06:16:28.848932+00:00" -> seconds since 1970 (UTC), 0 unknown */
static double iso_time(const char *s)
{
    struct tm tm; memset(&tm, 0, sizeof tm); int Y, M, D, h, m; double sec = 0; char tz[16] = "";
    if (sscanf(s, "%d-%d-%dT%d:%d:%lf%15s", &Y, &M, &D, &h, &m, &sec, tz) < 6) return 0;
    tm.tm_year = Y - 1900; tm.tm_mon = M - 1; tm.tm_mday = D; tm.tm_hour = h; tm.tm_min = m; tm.tm_sec = 0;
    double t = (double)timegm(&tm) + sec;
    int oh = 0, om = 0; char sg = 0;
    if (sscanf(tz, "%c%d:%d", &sg, &oh, &om) >= 2 && (sg == '+' || sg == '-')) t -= (sg == '+' ? 1 : -1) * (oh * 3600 + om * 60);
    return t;
}

/* Home Assistant's list of strings as it gives an attribute: "['Radio X', \"Bob's\"]" (Python's), or JSON's */
static int parse_list(const char *v, char out[][96], int max)
{
    int n = 0;
    for (const char *p = v; *p && n < max; p++) {
        if (*p != '\'' && *p != '"') continue;
        char q = *p++; size_t k = 0;
        while (*p && *p != q) { if (*p == '\\' && p[1]) p++; if (k < 95) out[n][k++] = *p; p++; }
        out[n][k] = 0; if (k) n++;
        if (!*p) break;
    }
    return n;
}

/* what plays, told to the screen (lk held) */
static void tell(void)
{
    if (!ent[0]) return;
    int stv = !strcmp(st.state, "playing") ? 1 : !strcmp(st.state, "paused") ? 2 : 0;
    if (!stv && !st.title[0]) { screen_music_feed_gone(); return; }
    screen_music_feed_meta(st.title, st.artist, st.album);
    long long pos = 0;
    if (st.have_pos) {
        double at = iso_time(st.pos_at), now = (double)time(NULL);
        double p = st.pos + (stv == 1 && at > 0 && now > at ? now - at : 0);
        if (st.dur > 0 && p > st.dur) p = st.dur;
        pos = (long long)(p * 1000);
    }
    screen_music_feed_progress(stv, pos, (long long)(st.dur * 1000), 1000);
    char cmds[200] = ""; int f = st.feats;
    #define ADD(bit, w) if (f & (bit)) { if (cmds[0]) strcat(cmds, ","); strcat(cmds, w); }
    ADD(16384, "play") ADD(1, "pause") ADD(4096, "stop") ADD(32, "next") ADD(16, "previous") ADD(4, "volume") ADD(8, "mute")
    ADD(2, "seek") ADD(32768, "shuffle,unshuffle") ADD(262144, "repeat_off,repeat_one,repeat_all")
    #undef ADD
    screen_music_feed_controller((int)lround(st.vol * 100), st.muted, cmds, st.repeat[0] ? st.repeat : NULL, st.shuffle);
}

void musicsrc_ha_state(const char *e, const char *a, const char *v)
{
    pthread_mutex_lock(&lk);
    if (!ent[0] || strcmp(e, ent)) { pthread_mutex_unlock(&lk); return; }
    int art = 0;
    if (!a[0]) snprintf(st.state, sizeof st.state, "%s", v);
    else if (!strcmp(a, "media_title")) snprintf(st.title, sizeof st.title, "%s", v);
    else if (!strcmp(a, "media_artist")) snprintf(st.artist, sizeof st.artist, "%s", v);
    else if (!strcmp(a, "media_album_name")) snprintf(st.album, sizeof st.album, "%s", v);
    else if (!strcmp(a, "media_position")) { st.pos = atof(v); st.have_pos = v[0] != 0; }
    else if (!strcmp(a, "media_position_updated_at")) snprintf(st.pos_at, sizeof st.pos_at, "%s", v);
    else if (!strcmp(a, "media_duration")) st.dur = atof(v);
    else if (!strcmp(a, "volume_level")) st.vol = atof(v);
    else if (!strcmp(a, "is_volume_muted")) st.muted = truthy(v);
    else if (!strcmp(a, "shuffle")) st.shuffle = truthy(v);
    else if (!strcmp(a, "repeat")) snprintf(st.repeat, sizeof st.repeat, "%s", v);
    else if (!strcmp(a, "supported_features")) st.feats = atoi(v);
    else if (!strcmp(a, "friendly_name")) { if (!strcmp(st.name, v)) { pthread_mutex_unlock(&lk); return; } snprintf(st.name, sizeof st.name, "%s", v); }
    else if (!strcmp(a, "source_list")) st.nfav = parse_list(v, st.fav, NFAV);
    else if (!strcmp(a, "entity_picture")) { if (strcmp(st.pic, v)) { snprintf(st.pic, sizeof st.pic, "%s", v); art = 1; } }
    if (!strcmp(a, "friendly_name")) {                         /* the page's name for it (once each new name) */
        pthread_mutex_unlock(&lk); musicsrc_relabel(); return;
    }
    if (art) { art_req = 1; snprintf(art_for, sizeof art_for, "%s", st.pic); art_gen++; pthread_cond_signal(&cv); }
    tell();
    pthread_mutex_unlock(&lk);
}

/* ---------------------------------------------------------------- the worker: the watch list, the cover */

struct buf { unsigned char *b; size_t n, cap; };
static int got(void *arg, const void *d, size_t n)
{
    struct buf *b = arg;
    if (b->n + n > ART_CAP) return 1;
    if (b->n + n > b->cap) { size_t c = (b->n + n) * 2; if (c > ART_CAP) c = ART_CAP; unsigned char *p = realloc(b->b, c); if (!p) return 1; b->b = p; b->cap = c; }
    memcpy(b->b + b->n, d, n); b->n += n; return 0;
}

static void *worker(void *arg)
{
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&lk);
        while (!watch_req && !art_req) pthread_cond_wait(&cv, &lk);
        int w = watch_req, a = art_req; watch_req = art_req = 0;
        char e[96], pic[600]; unsigned gen = art_gen;
        snprintf(e, sizeof e, "%s", ent); snprintf(pic, sizeof pic, "%s", art_for);
        pthread_mutex_unlock(&lk);
        if (w) {                                        /* this player's list (none: the last one's let go) */
            static const char *const attrs[] = { "", "media_title", "media_artist", "media_album_name", "entity_picture", "media_position",
                "media_position_updated_at", "media_duration", "volume_level", "is_volume_muted", "shuffle", "repeat",
                "supported_features", "source_list", "friendly_name" };
            char list[1400]; size_t k = 0; list[0] = 0;
            for (size_t i = 0; e[0] && i < sizeof attrs / sizeof attrs[0]; i++)
                k += (size_t)snprintf(list + k, sizeof list - k, "%s%s%s%s", k ? " " : "", e, attrs[i][0] ? ":" : "", attrs[i]);
            pthread_mutex_lock(&core_lock);
            esphome_ha_watch_begin(HAW_MUSIC); if (list[0]) esphome_ha_watch_for(HAW_MUSIC, list); esphome_ha_watch_end(HAW_MUSIC);
            pthread_mutex_unlock(&core_lock);
        }
        if (a) {
            if (!pic[0]) {                              /* none: no cover, if this player is still the one asked */
                pthread_mutex_lock(&lk); int still = gen == art_gen && ent[0]; pthread_mutex_unlock(&lk);
                if (still) screen_music_feed_art(NULL, 0);
                continue;
            }
            char url[800];
            if (!strncmp(pic, "http://", 7) || !strncmp(pic, "https://", 8)) snprintf(url, sizeof url, "%s", pic);
            else if (musicsrc_ha_url()[0]) snprintf(url, sizeof url, "%s%s", musicsrc_ha_url(), pic);
            else { fprintf(stderr, "music: no Home Assistant address for the cover (dash.conf's \"ha\" line)\n"); continue; }
            struct buf b = { 0 }; char err[200] = "";
            struct http r = { .url = url, .redirects = 2, .lan = 1, .connect_s = 5, .total_s = 15, .data = got, .arg = &b };
            int rc = http_run(&r, err, sizeof err);
            pthread_mutex_lock(&lk); int still = gen == art_gen && ent[0]; pthread_mutex_unlock(&lk);
            if (still) {
                if (rc == HTTP_OK && r.status == 200 && b.n) screen_music_feed_art(b.b, b.n);
                else { fprintf(stderr, "music: the cover did not come (%d, HTTP %d) %s\n", rc, r.status, err); screen_music_feed_art(NULL, 0); }
            }
            free(b.b);
        }
    }
    return NULL;
}

/* ---------------------------------------------------------------- the source */

static int ha_claims(const char *p) { return !strncmp(p, "media_player.", 13); }

static void ha_select(const char *p)
{
    pthread_mutex_lock(&lk);
    if (!started) { pthread_t t; if (!pthread_create(&t, NULL, worker, NULL)) { pthread_detach(t); started = 1; } }
    if (!p) { ent[0] = 0; memset(&st, 0, sizeof st); art_gen++; watch_req = 1; pthread_cond_signal(&cv); pthread_mutex_unlock(&lk); return; }   /* (a cover on its way: not shown; its watches let go) */
    if (strcmp(ent, p)) { memset(&st, 0, sizeof st); snprintf(ent, sizeof ent, "%s", p); watch_req = 1; }
    else { tell(); if (!st.pic[0]) watch_req = 1; }            /* (again, a UI started anew: what it has, now) */
    art_req = 1; snprintf(art_for, sizeof art_for, "%s", st.pic); art_gen++;
    pthread_cond_signal(&cv);
    pthread_mutex_unlock(&lk);
}

static int act(const char *service, const char *data)
{
    char e[96]; pthread_mutex_lock(&lk); snprintf(e, sizeof e, "%s", ent); pthread_mutex_unlock(&lk);
    if (!e[0]) return -1;
    char d[400]; snprintf(d, sizeof d, "entity_id=%s%s%s", e, data[0] ? "\t" : "", data);
    pthread_mutex_lock(&core_lock); int r = esphome_ha_action(service, d); pthread_mutex_unlock(&core_lock);
    if (r) fprintf(stderr, "music: %s not run (no Home Assistant link that takes actions)\n", service);
    return r ? -1 : 0;
}

static int ha_control(const char *cmd, long long arg)
{
    char d[80] = "";
    if (!strcmp(cmd, "play")) return act("media_player.media_play", "");
    if (!strcmp(cmd, "pause")) return act("media_player.media_pause", "");
    if (!strcmp(cmd, "stop")) return act("media_player.media_stop", "");
    if (!strcmp(cmd, "next")) return act("media_player.media_next_track", "");
    if (!strcmp(cmd, "previous")) return act("media_player.media_previous_track", "");
    if (!strcmp(cmd, "seek") && arg >= 0) { snprintf(d, sizeof d, "seek_position=%.1f", arg / 1000.0); return act("media_player.media_seek", d); }
    if (!strcmp(cmd, "volume") && arg >= 0 && arg <= 100) { snprintf(d, sizeof d, "volume_level=%.2f", arg / 100.0); return act("media_player.volume_set", d); }
    if (!strcmp(cmd, "mute") && arg >= 0) return act("media_player.volume_mute", arg ? "is_volume_muted=true" : "is_volume_muted=false");
    if (!strcmp(cmd, "shuffle") || !strcmp(cmd, "unshuffle")) return act("media_player.shuffle_set", cmd[0] == 's' ? "shuffle=true" : "shuffle=false");
    if (!strncmp(cmd, "repeat_", 7)) { snprintf(d, sizeof d, "repeat=%s", cmd + 7); return act("media_player.repeat_set", d); }
    return -1;
}

/* the page's lists: "favorites" (the player's sources), a page at a time; a play of one of them */
static void ha_ui(const char *line)
{
    if (!strncmp(line, "ml ", 3)) {
        int req = 0, off = 0; char what[32] = "";
        if (sscanf(line + 3, "%d %31s %d", &req, what, &off) < 2) return;
        char l[300];
        if (strcmp(what, "favorites")) { snprintf(l, sizeof l, "E %d", req); screen_line(l); return; }
        pthread_mutex_lock(&lk);
        int n = st.nfav; char fav[NFAV][96]; memcpy(fav, st.fav, sizeof fav);
        char who[96]; snprintf(who, sizeof who, "%s", st.name[0] ? st.name : "Favorite");
        pthread_mutex_unlock(&lk);
        snprintf(l, sizeof l, "L %d %d %d", req, off, n); screen_line(l);
        for (int i = off; i < n && i < off + 60; i++) {
            for (char *c = fav[i]; *c; c++) if (*c == '\t' || *c == '\n') *c = ' ';
            snprintf(l, sizeof l, "I %d o\t%s\t%s\t%s\t\t0\t", req, fav[i], fav[i], who); screen_line(l);
        }
        snprintf(l, sizeof l, "E %d", req); screen_line(l);
    } else if (!strncmp(line, "mplay ", 6)) {
        const char *uri = strchr(line + 6, ' ');
        if (!uri || !uri[1]) return;
        char d[200]; snprintf(d, sizeof d, "source=%s", uri + 1);
        act("media_player.select_source", d);
    } else if (!strncmp(line, "img ", 4)) {
        /* (no pictures of its own for the list: the rows show the radio icon) */
    }
}

static const char *ha_label(void)
{
    static char l[96];
    pthread_mutex_lock(&lk); snprintf(l, sizeof l, "%s", st.name[0] ? st.name : ent[0] ? ent + 13 : "Home Assistant"); pthread_mutex_unlock(&lk);
    return l;
}

const struct music_player musicsrc_ha = {
    .name = "Home Assistant", .claims = ha_claims, .select = ha_select, .control = ha_control, .ui = ha_ui,
    .tabs = "now library", .cats = "favorites:Favorites:o", .label = ha_label,
};
