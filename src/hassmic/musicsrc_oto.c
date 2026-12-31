/* Otogakure as the screen's music source (musicsrc.h): f3bandit's music player on Unraid, which plays the NAS's music
 * on Sonos speakers (github.com/f3bandit/unraid-otogakure), through its own JSON API.  The setting's value is
 * "otogakure:<room>", a Sonos room Otogakure plays in.
 *
 *   connection   its address and API token (state/otogakure, 0600), from the settings page's Connect dialog
 *                (web.c /api/otogakure).  Without an address, dash.conf's link named "Otogakure" gives it.  The token
 *                goes as "Authorization: Bearer", only ever to the address it was given with
 *   now playing  GET /api/now?room=&since=<rev>&wait=25: answered at once the first time, then each time anything
 *                changes (Otogakure watches the speaker; "rev" changes with all but the position moving on)
 *   commands     POST /api/control {"room","action","value","shuffle","repeat"}
 *   queue        GET /api/queue; a tap plays from there ("track"), long press removes ("remove"), Clear ("clear")
 *   library      albums, artists, playlists (GET /api/albums, /api/artists, /api/playlists, of the profile set in
 *                "Otogakure profile": Otogakure asks which when it has profiles); an album, an artist, a playlist
 *                opens its songs or albums; search: GET /api/search.  A tap plays (POST /api/play, or a playlist's
 *                POST /api/playlist {"do":"play"})
 *   pictures     a track's cover: GET /art/<track id> (Otogakure's, no token); the queue's and now playing's: the
 *                speaker's own (http://<speaker>:1400/getaa...)
 * Rooms and profiles, as Otogakure last said them, are kept in the state file, so the choices are there before it
 * answers.  Network work runs on two threads of this file's own, never on the screen's. */
#include "musicsrc.h"
#include "http.h"
#include "https.h"
#include "json.h"
#include "monocond.h"
#include "screen.h"
#include "statefile.h"
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define PREFIX   "otogakure:"
#define BODY_CAP (8 * 1024 * 1024)
#define ART_CAP  (2 * 1024 * 1024)
#define NROOM    16
#define NPROF    16
#define NIMG     512
#define PAGE     100
#define NQ       64

static pthread_mutex_t lk = PTHREAD_MUTEX_INITIALIZER;
MONO_COND(watch_cv)                                 /* (its retry waits a length of time: monocond.h) */
static pthread_cond_t job_cv = PTHREAD_COND_INITIALIZER;

/* (lk) the connection, what Otogakure said of itself, and the room this Echo plays from */
static char url[260], token[600];
static char rooms[NROOM][96]; static int nroom;
static char profs[NPROF][64]; static int nprof;
static char profile[64];                           /* the setting "Otogakure profile" ("" none chosen: the first) */
static char room[96];                              /* "" not the active source */
static enum { O_OFF, O_CONNECTING, O_UP, O_AUTH, O_ERROR } ostate; static char otext[200];
static unsigned gen;                               /* a new room or connection: the long poll asked anew */
static volatile int stop_poll;                     /* ends a long poll at once */
static int loaded, started;

/* (lk) what plays */
static struct { char state[16], title[200], artist[200], album[200], art[600], shuffle[8], repeat[8], source[16], rev[32];
                int pos, dur, track, queue, vol, muted, have; } st;
static char art_shown[600];

/* (lk) the UI's requests, done one at a time */
static char jobs[NQ][600]; static int njob;

/* (lk) pictures: a short key the list names, the address it stands for */
static struct { char key[12], url[400]; } imgs[NIMG];

/* (jobs thread only) albums and artists by a short key: their names would not fit the page's item address
 * (a/<key>: an artist's album; r/<key>: an artist) */
#define NREF 4096
static struct { char key[12], a[200], b[200]; } refs[NREF];

/* (jobs thread only) the last list Otogakure gave, served a page at a time */
static struct oitem { char kind, uri[224], title[200], sub[200], img[12], flags[4]; int secs; } *cache; static int ncache;
static char cache_for[400];

static void wipe(void *p, size_t n) { volatile char *c = p; while (n--) *c++ = 0; }
static void state_path(char *out, size_t n)
{
    const char *d = getenv("HASSMIC_STATE");
    snprintf(out, n, "%s/otogakure", d ? d : "/data/local/hassmic/state");
}

/* ---------------------------------------------------------------- the state file */

static void split_list(const char *v, char out[][96], int max, int *n, size_t w)
{
    *n = 0;
    while (*v && *n < max) {
        const char *e = strchr(v, '\t'); size_t k = e ? (size_t)(e - v) : strlen(v);
        if (k) { snprintf(out[*n], w, "%.*s", (int)(k < w - 1 ? k : w - 1), v); (*n)++; }
        if (!e) break;
        v = e + 1;
    }
}

static void load(void)                              /* (lk) once */
{
    if (loaded) return;
    loaded = 1;
    char p[320], ln[1800]; state_path(p, sizeof p);
    FILE *f = fopen(p, "r");
    if (f) {
        while (fgets(ln, sizeof ln, f)) {
            ln[strcspn(ln, "\r\n")] = 0;
            if (!strncmp(ln, "url=", 4)) snprintf(url, sizeof url, "%.*s", (int)sizeof url - 1, ln + 4);
            else if (!strncmp(ln, "token=", 6)) snprintf(token, sizeof token, "%.*s", (int)sizeof token - 1, ln + 6);
            else if (!strncmp(ln, "profile=", 8)) snprintf(profile, sizeof profile, "%.*s", (int)sizeof profile - 1, ln + 8);
            else if (!strncmp(ln, "rooms=", 6)) split_list(ln + 6, rooms, NROOM, &nroom, sizeof rooms[0]);
            else if (!strncmp(ln, "profiles=", 9)) {
                char t[NPROF][96]; int n; split_list(ln + 9, t, NPROF, &n, sizeof t[0]);
                nprof = n; for (int i = 0; i < n; i++) snprintf(profs[i], sizeof profs[i], "%.*s", (int)sizeof profs[i] - 1, t[i]);
            }
        }
        wipe(ln, sizeof ln);
        fclose(f);
    }
    if (url[0]) return;
    /* no address given: the dashboard's link named Otogakure ("link <label> <icon> <url>") */
    const char *dp = getenv("HMUI_DASH");
    if (!(f = fopen(dp ? dp : "/data/local/hassmic/dash.conf", "r"))) return;
    while (fgets(ln, sizeof ln, f)) {
        ln[strcspn(ln, "\r\n")] = 0;
        char *fl[4] = { 0 }; int n = 0; char *s = ln;
        while (n < 4 && s) { fl[n++] = s; s = strchr(s, '\t'); if (s) *s++ = 0; }
        if (n == 4 && !strcmp(fl[0], "link") && strcasestr(fl[1], "otogakure")) {
            snprintf(url, sizeof url, "%s", fl[3]);
            size_t k = strlen(url); while (k && url[k - 1] == '/') url[--k] = 0;
            break;
        }
    }
    fclose(f);
}

static int save(void)                               /* (lk) */
{
    char p[320], b[4096]; state_path(p, sizeof p);
    int n = snprintf(b, sizeof b, "url=%s\ntoken=%s\nprofile=%s\nrooms=", url, token, profile);
    for (int i = 0; i < nroom && n < (int)sizeof b - 100; i++) n += snprintf(b + n, sizeof b - (size_t)n, "%s%s", i ? "\t" : "", rooms[i]);
    n += snprintf(b + n, sizeof b - (size_t)n, "\nprofiles=");
    for (int i = 0; i < nprof && n < (int)sizeof b - 100; i++) n += snprintf(b + n, sizeof b - (size_t)n, "%s%s", i ? "\t" : "", profs[i]);
    n += snprintf(b + n, sizeof b - (size_t)n, "\n");
    int rc = statefile_write(p, 0600, b, (size_t)n);
    wipe(b, sizeof b);
    return rc;
}

static void set_state(int s, const char *t)          /* (lk) */
{
    ostate = s; snprintf(otext, sizeof otext, "%s", t ? t : "");
    for (char *c = otext; *c; c++) if (*c == '"' || *c == '\\' || (unsigned char)*c < 0x20) *c = ' ';
}

/* ---------------------------------------------------------------- HTTP */

struct buf { char *b; size_t n, cap, max; };
static int got(void *arg, const void *d, size_t n)
{
    struct buf *b = arg;
    if (b->n + n + 1 > b->max) return 1;
    if (b->n + n + 1 > b->cap) { size_t c = (b->n + n + 1) * 2; if (c > b->max) c = b->max; char *p = realloc(b->b, c); if (!p) return 1; b->b = p; b->cap = c; }
    memcpy(b->b + b->n, d, n); b->n += n; b->b[b->n] = 0; return 0;
}

static void enc(char *out, size_t n, const char *in)  /* a query value */
{
    static const char hx[] = "0123456789ABCDEF"; size_t k = 0;
    for (const unsigned char *p = (const unsigned char *)in; *p && k + 4 < n; p++) {
        if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || strchr("-_.~", *p)) out[k++] = (char)*p;
        else { out[k++] = '%'; out[k++] = hx[*p >> 4]; out[k++] = hx[*p & 15]; }
    }
    out[k] = 0;
}

static int dec_hex(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
static void dec(char *out, size_t n, const char *in, size_t len)
{
    size_t k = 0;
    for (size_t i = 0; i < len && in[i] && k + 1 < n; i++) {
        if (in[i] == '%' && i + 2 < len && dec_hex(in[i + 1]) >= 0 && dec_hex(in[i + 2]) >= 0) { out[k++] = (char)(dec_hex(in[i + 1]) * 16 + dec_hex(in[i + 2])); i += 2; }
        else out[k++] = in[i];
    }
    out[k] = 0;
}

/* a request to Otogakure: PATH ("/api/..."), BODY (JSON) or NULL for a GET; the answer's body in OUT (to free), its
 * status the return (0: none came, ERR says why).  STOP may end it. */
static int oto_call(const char *path, const char *body, char **out, size_t *outn, int total_s, const volatile int *stop, char *err, size_t errn)
{
    char u[1400], auth[700], base[260], tok[600];
    pthread_mutex_lock(&lk); snprintf(base, sizeof base, "%s", url); snprintf(tok, sizeof tok, "%s", token); pthread_mutex_unlock(&lk);
    *out = NULL; if (outn) *outn = 0;
    if (!base[0]) { snprintf(err, errn, "no address"); return 0; }
    snprintf(u, sizeof u, "%s%s", base, path);
    const char *hdrs[3] = { NULL, NULL, NULL }; int h = 0;
    if (tok[0]) { snprintf(auth, sizeof auth, "Authorization: Bearer %s", tok); hdrs[h++] = auth; }
    if (body) hdrs[h++] = "Content-Type: application/json";
    struct buf b = { .max = BODY_CAP };
    struct http r = { .url = u, .headers = h ? hdrs : NULL, .agent = "hassmic", .body = body, .body_len = body ? strlen(body) : 0,
                      .redirects = 0, .lan = 1, .verify = https_verify(-1), .connect_s = 5, .total_s = total_s, .low_s = total_s,
                      .low_bytes = 1, .stop = stop, .data = got, .arg = &b };
    err[0] = 0;
    int rc = http_run(&r, err, errn);
    wipe(auth, sizeof auth); wipe(tok, sizeof tok);
    if (rc != HTTP_OK) { free(b.b); if (!err[0]) snprintf(err, errn, rc == HTTP_CANCELLED ? "cancelled" : "no answer"); return 0; }
    *out = b.b ? b.b : calloc(1, 1); if (outn) *outn = b.n;
    return r.status;
}

/* the error Otogakure gave ({"error": "..."}), or the status */
static void why(const char *body, int status, char *out, size_t n)
{
    struct json j = { 0 }; out[0] = 0;
    if (body && !json_parse(&j, body, strlen(body))) { json_str(&j, json_get(&j, 0, "error"), out, n); json_free(&j); }
    if (!out[0]) snprintf(out, n, "HTTP %d", status);
}

/* the profile for the library's requests: "&profile=<it>", or "" with none */
static void prof_q(char *out, size_t n, char sep)
{
    char p[64];
    pthread_mutex_lock(&lk); snprintf(p, sizeof p, "%s", profile[0] ? profile : nprof ? profs[0] : ""); pthread_mutex_unlock(&lk);
    if (!p[0]) { out[0] = 0; return; }
    char e[200]; enc(e, sizeof e, p); snprintf(out, n, "%cprofile=%s", sep, e);
}

/* ---------------------------------------------------------------- now playing, told to the screen */

static void tell(void)                              /* (lk) */
{
    if (!room[0]) return;
    if (!st.have || (!st.title[0] && strcmp(st.state, "playing") && strcmp(st.state, "paused"))) { screen_music_feed_gone(); return; }
    screen_music_feed_meta(st.title, st.artist, st.album);
    int s = !strcmp(st.state, "playing") || !strcmp(st.state, "loading") ? 1 : !strcmp(st.state, "paused") ? 2 : 0;
    screen_music_feed_progress(s, (long long)st.pos * 1000, (long long)st.dur * 1000, 1000);
    screen_music_feed_controller(st.vol, st.muted, "play,pause,stop,next,previous,seek,volume,mute,shuffle,unshuffle,repeat_off,repeat_one,repeat_all",
                                 st.repeat[0] ? st.repeat : "off", !strcmp(st.shuffle, "on"));
}

/* a NowPlaying answer into st (lk held); 1 if the cover changed */
static int take_now(const char *body)
{
    struct json j = { 0 };
    if (!body || json_parse(&j, body, strlen(body))) return 0;
    if (json_type(&j, 0) != J_OBJ) { json_free(&j); return 0; }
    #define S(k, f) json_str(&j, json_get(&j, 0, k), st.f, sizeof st.f)
    S("state", state); S("title", title); S("artist", artist); S("album", album); S("art", art); S("shuffle", shuffle); S("repeat", repeat);
    S("source", source); S("rev", rev);
    #undef S
    st.pos = (int)json_int(&j, json_get(&j, 0, "position"), 0); st.dur = (int)json_int(&j, json_get(&j, 0, "duration"), 0);
    st.track = (int)json_int(&j, json_get(&j, 0, "track"), 0); st.queue = (int)json_int(&j, json_get(&j, 0, "queueLength"), 0);
    st.vol = (int)json_int(&j, json_get(&j, 0, "volume"), 0); st.muted = json_bool(&j, json_get(&j, 0, "muted"), 0);
    st.have = 1;
    json_free(&j);
    int art = strcmp(st.art, art_shown) != 0;
    if (art) snprintf(art_shown, sizeof art_shown, "%s", st.art);
    return art;
}

static void fetch_cover(const char *pic, unsigned g)
{
    if (!pic[0]) { screen_music_feed_art(NULL, 0); return; }
    struct buf b = { .max = ART_CAP }; char err[200] = "";
    struct http r = { .url = pic, .redirects = 2, .lan = 1, .verify = https_verify(-1), .connect_s = 5, .total_s = 15, .data = got, .arg = &b };
    int rc = http_run(&r, err, sizeof err);
    pthread_mutex_lock(&lk);
    if (g == gen && room[0] && !strcmp(pic, art_shown)) {
        if (rc == HTTP_OK && r.status == 200 && b.n) screen_music_feed_art(b.b, b.n);
        else { fprintf(stderr, "otogakure: the cover did not come (%d, HTTP %d) %s\n", rc, r.status, err); screen_music_feed_art(NULL, 0); }
    }
    pthread_mutex_unlock(&lk);
    free(b.b);
}

/* rooms and profiles from /api/status: kept, and the page told when they changed */
static int refresh_status(void)
{
    char *body = NULL, err[200]; int status = oto_call("/api/status", NULL, &body, NULL, 15, NULL, err, sizeof err);
    if (status != 200) {
        char w[200]; if (status) why(body, status, w, sizeof w); else snprintf(w, sizeof w, "%s", err);
        pthread_mutex_lock(&lk); set_state(status == 401 || status == 403 ? O_AUTH : O_ERROR, w); pthread_mutex_unlock(&lk);
        free(body); return -1;
    }
    struct json j = { 0 }; int changed = 0;
    if (!json_parse(&j, body, strlen(body))) {
        char r[NROOM][96] = { { 0 } }; int nr = 0, np = 0; char p[NPROF][64] = { { 0 } };   /* (zeroed: compared whole below) */
        int ra = json_get(&j, 0, "rooms"), pa = json_get(&j, 0, "profiles");
        if (json_type(&j, ra) == J_ARR) JSON_EACH(&j, ra, k) if (nr < NROOM) {
            int t = json_type(&j, k) == J_OBJ ? json_get(&j, k, "name") : k;
            if (t < 0) t = json_get(&j, k, "Name");
            if (json_str(&j, t, r[nr], sizeof r[nr]) && r[nr][0]) nr++;
        }
        if (json_type(&j, pa) == J_ARR) JSON_EACH(&j, pa, k) if (np < NPROF) {
            int t = json_type(&j, k) == J_OBJ ? json_get(&j, k, "name") : k;
            if (t < 0) t = json_get(&j, k, "Name");
            if (json_str(&j, t, p[np], sizeof p[np]) && p[np][0]) np++;
        }
        json_free(&j);
        pthread_mutex_lock(&lk);
        changed = nr != nroom || np != nprof || memcmp(r, rooms, sizeof r[0] * (size_t)nr) || memcmp(p, profs, sizeof p[0] * (size_t)np);
        if (nr) { memcpy(rooms, r, sizeof r); nroom = nr; }
        memcpy(profs, p, sizeof p); nprof = np;
        char t[200]; snprintf(t, sizeof t, "%d room%s%s%s", nroom, nroom == 1 ? "" : "s", nprof ? ", profiles: " : "", "");
        for (int i = 0; i < nprof && strlen(t) < 150; i++) { strcat(t, i ? ", " : ""); strncat(t, profs[i], 40); }
        set_state(O_UP, t);
        if (changed) save();
        pthread_mutex_unlock(&lk);
    }
    free(body);
    return 0;
}

static void *status_now(void *arg) { (void)arg; refresh_status(); return NULL; }   /* (the Connect dialog's: the rooms at once) */

static void *watcher(void *arg)
{
    (void)arg;
    int fails = 0; long long status_at = 0;
    for (;;) {
        pthread_mutex_lock(&lk);
        while (!room[0] || !url[0]) pthread_cond_wait(&watch_cv, &lk);
        unsigned g = gen; char r[96], since[32];
        snprintf(r, sizeof r, "%s", room); snprintf(since, sizeof since, "%s", st.have ? st.rev : "");
        stop_poll = 0;
        if (ostate == O_OFF) set_state(O_CONNECTING, "");
        pthread_mutex_unlock(&lk);
        struct timespec mt; clock_gettime(CLOCK_MONOTONIC, &mt); long long now = (long long)mt.tv_sec;
        if (!status_at || now - status_at > 600) { if (!refresh_status()) status_at = now; }
        char path[400], e[300]; enc(e, sizeof e, r);
        snprintf(path, sizeof path, "/api/now?room=%s%s%s&wait=%d", e, since[0] ? "&since=" : "", since, since[0] ? 25 : 0);
        char *body = NULL, err[200]; int status = oto_call(path, NULL, &body, NULL, since[0] ? 40 : 15, &stop_poll, err, sizeof err);
        pthread_mutex_lock(&lk);
        if (g != gen || (!status && stop_poll)) { pthread_mutex_unlock(&lk); free(body); continue; }   /* (another room or connection
                                                           meanwhile; or a command's answer came first: asked again from it) */
        if (status == 200) {
            fails = 0;
            int art = take_now(body);
            if (ostate != O_UP) set_state(O_UP, "");
            tell();
            char pic[600]; snprintf(pic, sizeof pic, "%s", st.art);
            pthread_mutex_unlock(&lk); free(body);
            if (art) fetch_cover(pic, g);
            continue;
        }
        char w[200]; if (status) why(body, status, w, sizeof w); else snprintf(w, sizeof w, "%s", err);
        set_state(status == 401 || status == 403 ? O_AUTH : O_ERROR, w);
        if (++fails == 2) { st.have = 0; screen_music_feed_gone(); }
        fprintf(stderr, "otogakure: now playing: %s\n", w);
        struct timespec ts = mono_in(fails < 3 ? 5000 : 30000);
        pthread_cond_timedwait(&watch_cv, &lk, &ts);           /* (a new connection or room wakes it) */
        pthread_mutex_unlock(&lk); free(body);
    }
    return NULL;
}

/* ---------------------------------------------------------------- the UI's requests */

static void line(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void line(const char *fmt, ...)
{
    char l[1400]; va_list ap; va_start(ap, fmt); vsnprintf(l, sizeof l, fmt, ap); va_end(ap);
    screen_line(l);
}

static void clean(char *s) { for (; *s; s++) if (*s == '\t' || *s == '\n' || *s == '\r') *s = ' '; }

static void img_key(const char *u, char key[12])     /* a picture's key (FNV-1a), its address kept for "img" */
{
    unsigned h = 2166136261u; for (const unsigned char *p = (const unsigned char *)u; *p; p++) h = (h ^ *p) * 16777619u;
    snprintf(key, 12, "o%08x", h);
    pthread_mutex_lock(&lk);
    int i = (int)(h % NIMG); snprintf(imgs[i].key, sizeof imgs[i].key, "%s", key); snprintf(imgs[i].url, sizeof imgs[i].url, "%s", u);
    pthread_mutex_unlock(&lk);
}

static void art_of(const char *track_id, char key[12])  /* a track's cover on Otogakure */
{
    key[0] = 0;
    if (!track_id || !track_id[0]) return;
    char u[400], b[260], e[200]; pthread_mutex_lock(&lk); snprintf(b, sizeof b, "%s", url); pthread_mutex_unlock(&lk);
    enc(e, sizeof e, track_id); snprintf(u, sizeof u, "%s/art/%s", b, e); img_key(u, key);
}

static struct oitem *add_item(int *cap)
{
    if (ncache == *cap) { int c = *cap ? *cap * 2 : 256; struct oitem *p = realloc(cache, sizeof *p * (size_t)c); if (!p) return NULL; cache = p; *cap = c; }
    struct oitem *it = &cache[ncache++]; memset(it, 0, sizeof *it); return it;
}

/* the uris of this source: t/<track id>, p/<playlist id>, q/<queue position> (ids %-encoded, so a uri has no space
 * or tab), a/<key> an album and r/<key> an artist (ref) */
static int uri_part(const char *uri, int n, char *out, size_t cap)
{
    const char *p = uri;
    for (int i = 0; i < n; i++) { p = strchr(p, '/'); if (!p) { out[0] = 0; return -1; } p++; }
    const char *e = strchr(p, '/'); dec(out, cap, p, e ? (size_t)(e - p) : strlen(p));
    return 0;
}

static void ref(char *uri, size_t n, char kind, const char *a, const char *b)   /* a/<key> for (artist, album), r/<key> */
{
    unsigned h = 2166136261u;
    for (const unsigned char *p = (const unsigned char *)a; *p; p++) h = (h ^ *p) * 16777619u;
    h = (h ^ 0x1f) * 16777619u;
    for (const unsigned char *p = (const unsigned char *)b; *p; p++) h = (h ^ *p) * 16777619u;
    int i = (int)(h % NREF);
    snprintf(refs[i].key, sizeof refs[i].key, "%c%08x", kind, h);
    snprintf(refs[i].a, sizeof refs[i].a, "%s", a); snprintf(refs[i].b, sizeof refs[i].b, "%s", b);
    snprintf(uri, n, "%c/%s", kind, refs[i].key);
}

static int unref(const char *uri, char *a, size_t an, char *b, size_t bn)      /* 0: its names */
{
    if (strlen(uri) < 3 || uri[1] != '/') return -1;
    const char *k = uri + 2; unsigned h = (unsigned)strtoul(k + 1, NULL, 16); int i = (int)(h % NREF);
    if (strcmp(refs[i].key, k)) return -1;              /* (pushed out by another since: the page asks anew) */
    snprintf(a, an, "%s", refs[i].a); if (b) snprintf(b, bn, "%s", refs[i].b);
    return 0;
}

static void track_items(struct json *j, int arr, int *cap)
{
    if (json_type(j, arr) != J_ARR) return;
    JSON_EACH(j, arr, k) {
        struct oitem *it = add_item(cap); if (!it) return;
        char id[200], skip[80] = ""; json_str(j, json_get(j, k, "id"), id, sizeof id);
        char e[260]; enc(e, sizeof e, id); it->kind = 't'; snprintf(it->uri, sizeof it->uri, "t/%s", e);
        json_str(j, json_get(j, k, "title"), it->title, sizeof it->title); json_str(j, json_get(j, k, "artist"), it->sub, sizeof it->sub);
        it->secs = (int)json_int(j, json_get(j, k, "secs"), 0);
        json_str(j, json_get(j, k, "skip"), skip, sizeof skip); if (skip[0]) strcpy(it->flags, "x");
        if (json_bool(j, json_get(j, k, "art"), 0)) art_of(id, it->img);
    }
}

static void album_items(struct json *j, int arr, const char *only_artist, int *cap)
{
    if (json_type(j, arr) != J_ARR) return;
    JSON_EACH(j, arr, k) {
        char name[200], artist[200], art[200]; int year = (int)json_int(j, json_get(j, k, "Year"), 0);
        json_str(j, json_get(j, k, "Name"), name, sizeof name); json_str(j, json_get(j, k, "Artist"), artist, sizeof artist);
        json_str(j, json_get(j, k, "Art"), art, sizeof art);
        if (only_artist && strcasecmp(only_artist, artist)) continue;
        struct oitem *it = add_item(cap); if (!it) return;
        it->kind = 'a'; ref(it->uri, sizeof it->uri, 'a', artist, name);
        snprintf(it->title, sizeof it->title, "%s", name);
        if (year) snprintf(it->sub, sizeof it->sub, "%s · %d", artist, year); else snprintf(it->sub, sizeof it->sub, "%s", artist);
        art_of(art, it->img);
    }
}

/* fill the cache with WHAT (and ARG), unless it already has it; "" or why it failed */
static void fill(const char *what, const char *arg, char *err, size_t errn)
{
    char key[400], pk[64], rk[96];                      /* (another room or profile: another list) */
    pthread_mutex_lock(&lk); snprintf(pk, sizeof pk, "%s", profile); snprintf(rk, sizeof rk, "%s", room); pthread_mutex_unlock(&lk);
    snprintf(key, sizeof key, "%s %s\t%s\t%s", what, arg ? arg : "", pk, rk);
    err[0] = 0;
    if (cache && !strcmp(key, cache_for) && strcmp(what, "queue")) return;   /* (the queue: always anew) */
    ncache = 0; cache_for[0] = 0; int cap = 0; free(cache); cache = NULL;
    char path[1200], pq[260], a1[260], a2[260], e1[600], e2[600], r[96], er[300];
    pthread_mutex_lock(&lk); snprintf(r, sizeof r, "%s", room); pthread_mutex_unlock(&lk); enc(er, sizeof er, r);
    const char *ar = arg ? arg : "";
    if (!strcmp(what, "artist_albums") && unref(ar, a1, sizeof a1, NULL, 0)) { snprintf(err, errn, "that artist is no longer listed: go back and open it again"); return; }
    if (!strcmp(what, "albums") || !strcmp(what, "artist_albums")) { prof_q(pq, sizeof pq, '?'); snprintf(path, sizeof path, "/api/albums%s", pq); }
    else if (!strcmp(what, "artists")) { prof_q(pq, sizeof pq, '?'); snprintf(path, sizeof path, "/api/artists%s", pq); }
    else if (!strcmp(what, "playlists")) { prof_q(pq, sizeof pq, '?'); snprintf(path, sizeof path, "/api/playlists%s", pq); }
    else if (!strcmp(what, "album_tracks")) {
        if (unref(ar, a1, sizeof a1, a2, sizeof a2)) { snprintf(err, errn, "that album is no longer listed: go back and open it again"); return; }
        prof_q(pq, sizeof pq, '&'); enc(e1, sizeof e1, a2); enc(e2, sizeof e2, a1);
        snprintf(path, sizeof path, "/api/tracks?album=%s&artist=%s%s", e1, e2, pq);
    } else if (!strcmp(what, "artist_tracks")) {
        if (unref(ar, a1, sizeof a1, NULL, 0)) { snprintf(err, errn, "that artist is no longer listed: go back and open it again"); return; }
        prof_q(pq, sizeof pq, '&'); enc(e1, sizeof e1, a1); snprintf(path, sizeof path, "/api/tracks?artist=%s%s", e1, pq);
    } else if (!strcmp(what, "playlist_tracks")) {
        if (uri_part(ar, 1, a1, sizeof a1)) { snprintf(err, errn, "not a playlist"); return; }
        prof_q(pq, sizeof pq, '&'); enc(e1, sizeof e1, a1); snprintf(path, sizeof path, "/api/playlist?id=%s%s", e1, pq);
    } else if (!strcmp(what, "search")) {
        prof_q(pq, sizeof pq, '&'); enc(e1, sizeof e1, ar); snprintf(path, sizeof path, "/api/search?q=%s%s", e1, pq);
    } else if (!strcmp(what, "queue")) snprintf(path, sizeof path, "/api/queue?room=%s", er);
    else { snprintf(err, errn, "Otogakure has no %s", what); return; }

    char *body = NULL; int status = oto_call(path, NULL, &body, NULL, 30, NULL, err, errn);
    if (status != 200) { if (status) why(body, status, err, errn); free(body); return; }
    struct json j = { 0 };
    if (json_parse(&j, body, strlen(body))) { free(body); snprintf(err, errn, "Otogakure's answer did not read"); return; }
    if (!strcmp(what, "albums")) album_items(&j, 0, NULL, &cap);
    else if (!strcmp(what, "artist_albums")) album_items(&j, 0, a1, &cap);
    else if (!strcmp(what, "artists") && json_type(&j, 0) == J_ARR) JSON_EACH(&j, 0, k) {
        struct oitem *it = add_item(&cap); if (!it) break;
        char name[200]; json_str(&j, json_get(&j, k, "name"), name, sizeof name); int n = (int)json_int(&j, json_get(&j, k, "tracks"), 0);
        it->kind = 'r'; ref(it->uri, sizeof it->uri, 'r', name, "");
        snprintf(it->title, sizeof it->title, "%s", name); snprintf(it->sub, sizeof it->sub, "%d song%s", n, n == 1 ? "" : "s");
    }
    else if (!strcmp(what, "playlists") && json_type(&j, 0) == J_ARR) JSON_EACH(&j, 0, k) {
        struct oitem *it = add_item(&cap); if (!it) break;
        char id[200], art[200]; json_str(&j, json_get(&j, k, "id"), id, sizeof id); json_str(&j, json_get(&j, k, "art"), art, sizeof art);
        int n = (int)json_int(&j, json_get(&j, k, "tracks"), 0);
        char ei[260]; enc(ei, sizeof ei, id); it->kind = 'p'; snprintf(it->uri, sizeof it->uri, "p/%s", ei);
        json_str(&j, json_get(&j, k, "name"), it->title, sizeof it->title); snprintf(it->sub, sizeof it->sub, "%d song%s", n, n == 1 ? "" : "s");
        art_of(art, it->img);
    }
    else if (!strcmp(what, "album_tracks") || !strcmp(what, "artist_tracks")) track_items(&j, 0, &cap);
    else if (!strcmp(what, "playlist_tracks")) track_items(&j, json_get(&j, 0, "tracks"), &cap);
    else if (!strcmp(what, "search") && json_type(&j, 0) == J_ARR) JSON_EACH(&j, 0, k) {
        char kind[16], name[200], artist[200]; json_str(&j, json_get(&j, k, "kind"), kind, sizeof kind);
        json_str(&j, json_get(&j, k, "name"), name, sizeof name); json_str(&j, json_get(&j, k, "artist"), artist, sizeof artist);
        struct oitem *it = add_item(&cap); if (!it) break;
        snprintf(it->title, sizeof it->title, "%s", name);
        if (!strcmp(kind, "artist")) { it->kind = 'r'; ref(it->uri, sizeof it->uri, 'r', name, ""); snprintf(it->sub, sizeof it->sub, "Artist"); }
        else if (!strcmp(kind, "album")) { it->kind = 'a'; ref(it->uri, sizeof it->uri, 'a', artist, name); snprintf(it->sub, sizeof it->sub, "%s", artist); }
        else {
            int ids = json_get(&j, k, "ids"), first = json_type(&j, ids) == J_ARR ? json_first(&j, ids) : -1;
            char id[200] = ""; if (first >= 0) json_str(&j, first, id, sizeof id);
            if (!id[0]) { ncache--; continue; }
            char ei[260]; enc(ei, sizeof ei, id); it->kind = 't'; snprintf(it->uri, sizeof it->uri, "t/%s", ei);
            snprintf(it->sub, sizeof it->sub, "%s", artist);
        }
    }
    else if (!strcmp(what, "queue") && json_type(&j, 0) == J_ARR) {
        pthread_mutex_lock(&lk); int cur = st.track; pthread_mutex_unlock(&lk);
        JSON_EACH(&j, 0, k) {
            struct oitem *it = add_item(&cap); if (!it) break;
            int pos = (int)json_int(&j, json_get(&j, k, "pos"), 0); char art[600];
            it->kind = 'q'; snprintf(it->uri, sizeof it->uri, "q/%d", pos);
            json_str(&j, json_get(&j, k, "title"), it->title, sizeof it->title); json_str(&j, json_get(&j, k, "artist"), it->sub, sizeof it->sub);
            json_str(&j, json_get(&j, k, "art"), art, sizeof art); if (art[0]) img_key(art, it->img);
            if (pos == cur) strcpy(it->flags, "c");
        }
    }
    json_free(&j); free(body);
    snprintf(cache_for, sizeof cache_for, "%s", key);
}

static void list_job(const char *rest)
{
    int req = 0, off = 0, used = 0; char what[40] = "";
    if (sscanf(rest, "%d %39s %d%n", &req, what, &off, &used) < 3) return;
    const char *arg = rest + used; while (*arg == ' ') arg++;
    char err[200]; fill(what, arg, err, sizeof err);
    if (err[0]) { clean(err); line("E %d %s", req, err); return; }
    if (off < 0) off = 0;
    line("L %d %d %d", req, off, ncache);
    for (int i = off; i < ncache && i < off + PAGE; i++) {
        struct oitem *it = &cache[i]; clean(it->title); clean(it->sub);
        line("I %d %c\t%s\t%s\t%s\t%s\t%d\t%s", req, it->kind, it->uri, it->title, it->sub, it->img, it->secs, it->flags);
    }
    line("E %d", req);
}

/* the control endpoint: ACTION with VALUE, or a play mode */
static void control(const char *action, int value, const char *shuffle, const char *repeat)
{
    char r[96], er[200], body[600];
    pthread_mutex_lock(&lk); snprintf(r, sizeof r, "%s", room); pthread_mutex_unlock(&lk);
    if (!r[0]) return;
    json_esc(er, sizeof er, r);
    snprintf(body, sizeof body, "{\"room\":%s,\"action\":\"%s\",\"value\":%d,\"shuffle\":\"%s\",\"repeat\":\"%s\"}", er, action, value, shuffle, repeat);
    char *ans = NULL, err[200]; int status = oto_call("/api/control", body, &ans, NULL, 15, NULL, err, sizeof err);
    if (status == 200) {                                /* its answer is what plays now: shown at once */
        pthread_mutex_lock(&lk); int art = take_now(ans); tell(); char pic[600]; snprintf(pic, sizeof pic, "%s", st.art); unsigned g = gen;
        stop_poll = 1; pthread_cond_signal(&watch_cv);   /* (the long poll asks again, from what it is now) */
        pthread_mutex_unlock(&lk);
        if (art) fetch_cover(pic, g);
    } else {
        char w[200]; if (status) why(ans, status, w, sizeof w); else snprintf(w, sizeof w, "%s", err);
        clean(w); line("merr Otogakure: %s", w);
        fprintf(stderr, "otogakure: %s: %s\n", action, w);
    }
    free(ans);
}

/* the ids of what a uri names, as a JSON array ("" none) */
static void ids_of(const char *uri, char *out, size_t n)
{
    out[0] = 0;
    char a1[260], what[24] = "";
    if (uri[0] == 't' && !uri_part(uri, 1, a1, sizeof a1)) { char e[300]; json_esc(e, sizeof e, a1); snprintf(out, n, "[%s]", e); return; }
    if (uri[0] == 'a') { snprintf(what, sizeof what, "album_tracks"); }
    else if (uri[0] == 'r') { snprintf(what, sizeof what, "artist_tracks"); }
    else return;
    char err[200]; fill(what, uri, err, sizeof err);
    if (err[0]) return;
    size_t k = (size_t)snprintf(out, n, "[");
    for (int i = 0; i < ncache && k + 300 < n; i++) {
        if (uri_part(cache[i].uri, 1, a1, sizeof a1)) continue;
        char e[300]; json_esc(e, sizeof e, a1); k += (size_t)snprintf(out + k, n - k, "%s%s", k > 1 ? "," : "", e);
    }
    snprintf(out + k, n - k, "]");
}

static void play_job(const char *rest)
{
    char opt[16] = ""; int used = 0;
    if (sscanf(rest, "%15s %n", opt, &used) < 1 || !used) return;
    const char *uri = rest + used;
    const char *mode = !strcmp(opt, "next") ? "next" : !strcmp(opt, "add") ? "add" : "now";
    int shuffle = !strcmp(opt, "radio");                 /* (no radio of its own: the same music, shuffled) */
    char r[96], er[200]; pthread_mutex_lock(&lk); snprintf(r, sizeof r, "%s", room); pthread_mutex_unlock(&lk);
    if (!r[0]) return;
    json_esc(er, sizeof er, r);
    size_t cap = 512 * 1024; char *body = malloc(cap); if (!body) return;
    const char *path = "/api/play";
    if (uri[0] == 'p') {
        char id[260], ei[300]; if (uri_part(uri, 1, id, sizeof id)) { free(body); return; }
        json_esc(ei, sizeof ei, id); char pq[260]; prof_q(pq, sizeof pq, '?');
        snprintf(body, cap, "{\"do\":\"play\",\"id\":%s,\"room\":%s,\"mode\":\"%s\",\"shuffle\":%s}", ei, er, mode, shuffle ? "true" : "false");
        static char pp[300]; snprintf(pp, sizeof pp, "/api/playlist%s", pq); path = pp;
    } else {
        char *ids = malloc(cap - 1024); if (!ids) { free(body); return; }
        ids_of(uri, ids, cap - 1024);
        if (!ids[0] || !strcmp(ids, "[]")) { free(ids); free(body); line("merr Otogakure: nothing to play there"); return; }
        snprintf(body, cap, "{\"room\":%s,\"ids\":%s,\"mode\":\"%s\",\"shuffle\":%s}", er, ids, mode, shuffle ? "true" : "false");
        free(ids);
    }
    char *ans = NULL, err[200]; int status = oto_call(path, body, &ans, NULL, 30, NULL, err, sizeof err);
    free(body);
    if (status == 200) { pthread_mutex_lock(&lk); stop_poll = 1; pthread_cond_signal(&watch_cv); pthread_mutex_unlock(&lk); }
    else { char w[200]; if (status) why(ans, status, w, sizeof w); else snprintf(w, sizeof w, "%s", err); clean(w); line("merr Otogakure: %s", w); }
    free(ans);
}

static void queue_job(const char *rest)
{
    char a[32] = "", b[300] = ""; sscanf(rest, "%31s %299s", a, b);
    int pos = 0; if (!strncmp(b, "q/", 2)) pos = atoi(b + 2); else pos = atoi(b);
    if (!strcmp(a, "index") && pos > 0) control("track", pos, "", "");
    else if (!strcmp(a, "delete") && pos > 0) { control("remove", pos, "", ""); cache_for[0] = 0; }
    else if (!strcmp(a, "clear")) { control("clear", 0, "", ""); cache_for[0] = 0; }
    else if (!strcmp(a, "shuffle")) control("mode", 0, atoi(b) ? "on" : "off", "");
    else if (!strcmp(a, "repeat")) control("mode", 0, "", b);
}

static void img_job(const char *rest)
{
    char key[16] = ""; int size = 0;
    if (sscanf(rest, "%15s %d", key, &size) < 1) return;
    char u[400] = "";
    pthread_mutex_lock(&lk);
    for (int i = 0; i < NIMG; i++) if (!strcmp(imgs[i].key, key)) { snprintf(u, sizeof u, "%s", imgs[i].url); break; }
    pthread_mutex_unlock(&lk);
    struct buf b = { .max = ART_CAP }; char err[200] = "";
    if (u[0]) {
        struct http r = { .url = u, .redirects = 2, .lan = 1, .verify = https_verify(-1), .connect_s = 5, .total_s = 15, .data = got, .arg = &b };
        if (http_run(&r, err, sizeof err) != HTTP_OK || r.status != 200) b.n = 0;
    }
    char head[64]; snprintf(head, sizeof head, "img %s %zu %d", key, b.n, size);
    screen_bin(head, b.b, b.n);
    free(b.b);
}

static void *jobber(void *arg)
{
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&lk);
        while (!njob) pthread_cond_wait(&job_cv, &lk);
        char j[600]; int newest_img = -1;
        /* pictures: the newest asked first (what the UI shows now); everything else in order */
        for (int i = njob - 1; i >= 0; i--) if (!strncmp(jobs[i], "img ", 4)) { newest_img = i; break; }
        int pick = jobs[0][0] == 'i' && newest_img >= 0 ? newest_img : 0;
        snprintf(j, sizeof j, "%s", jobs[pick]);
        memmove(jobs + pick, jobs + pick + 1, sizeof jobs[0] * (size_t)(njob - pick - 1)); njob--;
        pthread_mutex_unlock(&lk);
        if (!strncmp(j, "ml ", 3)) list_job(j + 3);
        else if (!strncmp(j, "mplay ", 6)) play_job(j + 6);
        else if (!strncmp(j, "mq ", 3)) queue_job(j + 3);
        else if (!strncmp(j, "img ", 4)) img_job(j + 4);
        else if (!strncmp(j, "cmd ", 4)) {
            char c[24] = ""; long long v = 0; sscanf(j + 4, "%23s %lld", c, &v);
            if (!strcmp(c, "seek")) control("seek", (int)(v / 1000), "", "");
            else if (!strcmp(c, "volume") || !strcmp(c, "mute")) control(c, (int)v, "", "");
            else if (!strcmp(c, "shuffle") || !strcmp(c, "unshuffle")) control("mode", 0, c[0] == 's' ? "on" : "off", "");
            else if (!strncmp(c, "repeat_", 7)) control("mode", 0, "", c + 7);
            else control(c, 0, "", "");
        }
    }
    return NULL;
}

static void queue_up(const char *l)                  /* (lk) */
{
    if (njob == NQ) {                                   /* full: an old picture goes first, else the oldest */
        int drop = 0; for (int i = 0; i < njob; i++) if (!strncmp(jobs[i], "img ", 4)) { drop = i; break; }
        memmove(jobs + drop, jobs + drop + 1, sizeof jobs[0] * (size_t)(njob - drop - 1)); njob--;
    }
    snprintf(jobs[njob++], sizeof jobs[0], "%s", l);
    pthread_cond_signal(&job_cv);
}

static void start(void)                              /* (lk) */
{
    load();
    if (started) return;
    pthread_t t;
    if (!pthread_create(&t, NULL, watcher, NULL)) pthread_detach(t);
    if (!pthread_create(&t, NULL, jobber, NULL)) pthread_detach(t);
    started = 1;
}

/* ---------------------------------------------------------------- the source */

static int oto_claims(const char *p) { return !strncmp(p, PREFIX, strlen(PREFIX)); }

static void oto_select(const char *p)
{
    pthread_mutex_lock(&lk);
    start();
    if (!p) { room[0] = 0; memset(&st, 0, sizeof st); art_shown[0] = 0; gen++; stop_poll = 1; pthread_mutex_unlock(&lk); return; }
    const char *r = p + strlen(PREFIX);
    if (strcmp(room, r)) { snprintf(room, sizeof room, "%s", r); memset(&st, 0, sizeof st); art_shown[0] = 0; gen++; stop_poll = 1; cache_for[0] = 0; }
    else { tell(); art_shown[0] = 0; gen++; stop_poll = 1; }   /* (again, a UI started anew: what it has, and its cover) */
    pthread_cond_signal(&watch_cv);
    pthread_mutex_unlock(&lk);
    musicsrc_relabel();                                 /* (its name is the room's: told before the room was set) */
}

static int oto_control(const char *cmd, long long arg)
{
    static const char *const ok[] = { "play", "pause", "stop", "next", "previous", "seek", "volume", "mute", "shuffle", "unshuffle",
                                      "repeat_off", "repeat_one", "repeat_all" };
    int known = 0; for (size_t i = 0; i < sizeof ok / sizeof ok[0]; i++) known |= !strcmp(cmd, ok[i]);
    if (!known) return -1;
    char l[64]; snprintf(l, sizeof l, "cmd %s %lld", cmd, arg);
    pthread_mutex_lock(&lk); if (!room[0]) { pthread_mutex_unlock(&lk); return -1; } queue_up(l); pthread_mutex_unlock(&lk);
    return 0;
}

static void oto_ui(const char *l)
{
    if (strncmp(l, "ml ", 3) && strncmp(l, "mplay ", 6) && strncmp(l, "mq ", 3) && strncmp(l, "img ", 4)) return;   /* (speakers,
                                                           groups, party: Music Assistant's) */
    pthread_mutex_lock(&lk); start(); queue_up(l); pthread_mutex_unlock(&lk);
}

static const char *oto_label(void)
{
    static char lb[128];
    pthread_mutex_lock(&lk); snprintf(lb, sizeof lb, "Otogakure · %s", room[0] ? room : "Sonos"); pthread_mutex_unlock(&lk);
    return lb;
}

const struct music_player musicsrc_oto = {
    .name = "Otogakure", .claims = oto_claims, .select = oto_select, .control = oto_control, .ui = oto_ui,
    .tabs = "now queue library search", .cats = "albums:Albums:a,artists:Artists:r,playlists:Playlists:p", .label = oto_label,
};

/* ---------------------------------------------------------------- the settings page and musicsrc.c */

int musicsrc_oto_rooms(char out[][96], int max)
{
    pthread_mutex_lock(&lk); load();
    int n = nroom < max ? nroom : max; for (int i = 0; i < n; i++) snprintf(out[i], 96, "%s%s", PREFIX, rooms[i]);
    pthread_mutex_unlock(&lk);
    return n;
}

static char pchoice[NPROF + 1][64]; static const char *pchoice_ptr[NPROF + 1];
int musicsrc_oto_profiles(const char *const **names)
{
    pthread_mutex_lock(&lk); load();
    int n = 0;
    for (int i = 0; i < nprof && n < NPROF; i++) { snprintf(pchoice[n], sizeof pchoice[n], "%s", profs[i]); pchoice_ptr[n] = pchoice[n]; n++; }
    if (profile[0]) { int dup = 0; for (int i = 0; i < n; i++) dup |= !strcmp(pchoice[i], profile); if (!dup) { snprintf(pchoice[n], sizeof pchoice[n], "%s", profile); pchoice_ptr[n] = pchoice[n]; n++; } }
    pthread_mutex_unlock(&lk);
    *names = pchoice_ptr; return n;
}

const char *musicsrc_oto_profile(void)
{
    static char p[64];
    pthread_mutex_lock(&lk); load(); snprintf(p, sizeof p, "%s", profile[0] ? profile : nprof ? profs[0] : ""); pthread_mutex_unlock(&lk);
    return p;
}

void musicsrc_oto_set_profile(const char *p)
{
    pthread_mutex_lock(&lk); load();
    if (strcmp(profile, p)) { snprintf(profile, sizeof profile, "%s", p); save(); }
    pthread_mutex_unlock(&lk);                          /* (the lists are kept by profile: the next one is asked anew) */
}

int musicsrc_oto_have(void) { pthread_mutex_lock(&lk); load(); int r = url[0] != 0; pthread_mutex_unlock(&lk); return r; }

/* the Connect dialog: an address (NULL: keep it, "-": none) and a token (NULL or "": keep it, "-": forget it).  A
 * new address takes the token again (-3): a token only ever goes where it was given.  0 saved */
int musicsrc_oto_connect(const char *u, const char *tok)
{
    pthread_mutex_lock(&lk); load();
    char nu[260]; snprintf(nu, sizeof nu, "%s", u ? (strcmp(u, "-") ? u : "") : url);
    size_t k = strlen(nu); while (k && nu[k - 1] == '/') nu[--k] = 0;
    int keep_tok = !tok || !tok[0];
    if (keep_tok && token[0] && strcmp(nu, url)) { pthread_mutex_unlock(&lk); return -3; }
    snprintf(url, sizeof url, "%s", nu);
    if (!keep_tok) { if (!strcmp(tok, "-")) token[0] = 0; else snprintf(token, sizeof token, "%s", tok); }
    if (!url[0]) { token[0] = 0; nroom = nprof = 0; }
    int rc = save();
    set_state(url[0] ? O_CONNECTING : O_OFF, "");
    gen++; stop_poll = 1; memset(&st, 0, sizeof st); art_shown[0] = 0;
    start();
    pthread_cond_signal(&watch_cv);
    pthread_mutex_unlock(&lk);
    if (url[0]) { pthread_t t; if (!pthread_create(&t, NULL, status_now, NULL)) pthread_detach(t); }
    return rc ? -1 : 0;
}

size_t musicsrc_oto_status_json(char *o, size_t cap)
{
    static const char *names[] = { "off", "connecting", "up", "auth", "error" };
    pthread_mutex_lock(&lk); load();
    char eu[600], et[400], er[300]; json_esc(eu, sizeof eu, url); json_esc(et, sizeof et, otext); json_esc(er, sizeof er, room);
    size_t n = (size_t)snprintf(o, cap, "{\"url\":%s,\"token\":%s,\"state\":\"%s\",\"text\":%s,\"room\":%s,\"rooms\":[", eu, token[0] ? "true" : "false",
                                names[ostate], et, er);
    for (int i = 0; i < nroom && n + 200 < cap; i++) { char e[200]; json_esc(e, sizeof e, rooms[i]); n += (size_t)snprintf(o + n, cap - n, "%s%s", i ? "," : "", e); }
    n += (size_t)snprintf(o + n, cap - n, "],\"profiles\":[");
    for (int i = 0; i < nprof && n + 200 < cap; i++) { char e[200]; json_esc(e, sizeof e, profs[i]); n += (size_t)snprintf(o + n, cap - n, "%s%s", i ? "," : "", e); }
    n += (size_t)snprintf(o + n, cap - n, "]}");
    pthread_mutex_unlock(&lk);
    return n < cap ? n : cap - 1;
}
