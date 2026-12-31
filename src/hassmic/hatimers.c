/* See hatimers.h: the dashboard's timer helpers, for the "Next timer" sensors. */
#include "hatimers.h"
#include "core.h"
#include "ha_link.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define NHT 16
static struct { char ent[96], label[64], state[16]; long long end; unsigned total; } ht[NHT];   /* end: epoch s, 0 none */
static int nht;

/* "2026-12-22T16:27:42+00:00" (Home Assistant's finishes_at) -> seconds since 1970, 0 none */
static long long iso_epoch(const char *s)
{
    struct tm tm; memset(&tm, 0, sizeof tm); int Y, M, D, h, m; double sec = 0; char tz[16] = "";
    if (sscanf(s, "%d-%d-%dT%d:%d:%lf%15s", &Y, &M, &D, &h, &m, &sec, tz) < 6) return 0;
    tm.tm_year = Y - 1900; tm.tm_mon = M - 1; tm.tm_mday = D; tm.tm_hour = h; tm.tm_min = m;
    long long t = (long long)timegm(&tm) + (long long)sec;
    int oh = 0, om = 0; char sg = 0;
    if (sscanf(tz, "%c%d:%d", &sg, &oh, &om) >= 2 && (sg == '+' || sg == '-')) t -= (sg == '+' ? 1 : -1) * (oh * 3600LL + om * 60);
    return t;
}

static unsigned hms(const char *s)                      /* "0:06:00" (a duration) -> seconds */
{
    int h = 0, m = 0, sec = 0;
    if (sscanf(s, "%d:%d:%d", &h, &m, &sec) == 3) return (unsigned)(h * 3600 + m * 60 + sec);
    return 0;
}

int hatimers_value(const char *entity, const char *attr, const char *value)
{
    if (strncmp(entity, "timer.", 6)) return 0;
    for (int i = 0; i < nht; i++) {
        if (strcmp(ht[i].ent, entity)) continue;
        if (!attr[0]) snprintf(ht[i].state, sizeof ht[i].state, "%s", value);
        else if (!strcmp(attr, "finishes_at")) ht[i].end = iso_epoch(value);
        else if (!strcmp(attr, "duration")) ht[i].total = hms(value);
        else return 0;
        return 1;
    }
    return 0;
}

int hatimers_next(char *name, size_t cap, unsigned *total, long long *left_ms)
{
    int best = -1; long long now = (long long)time(NULL);
    for (int i = 0; i < nht; i++)
        if (!strcmp(ht[i].state, "active") && ht[i].end > 0 && (best < 0 || ht[i].end < ht[best].end)) best = i;
    if (best < 0) return 0;
    if (cap) snprintf(name, cap, "%s", ht[best].label);
    if (total) *total = ht[best].total;
    if (left_ms) *left_ms = ht[best].end > now ? (ht[best].end - now) * 1000 : 0;
    return 1;
}

static void *watch(void *arg)
{
    (void)arg;
    const char *dp = getenv("HMUI_DASH");
    FILE *f = fopen(dp ? dp : "/data/local/hassmic/dash.conf", "r");
    if (!f) return NULL;
    char l[640], list[4096];                            /* (web.c dash_check: lines of up to 600) */ size_t k = 0; list[0] = 0;
    pthread_mutex_lock(&core_lock);
    nht = 0;                                            /* (read again: the dashboard changed) */
    while (fgets(l, sizeof l, f) && nht < NHT) {
        l[strcspn(l, "\r\n")] = 0;
        char *fl[3] = { 0 }; int n = 0; char *s = l;
        while (n < 3 && s) { fl[n++] = s; s = strchr(s, '\t'); if (s) *s++ = 0; }
        if (n < 3 || strcmp(fl[0], "item") || strncmp(fl[2], "timer.", 6)) continue;
        int dup = 0; for (int i = 0; i < nht; i++) dup |= !strcmp(ht[i].ent, fl[2]);
        if (dup) continue;
        memset(&ht[nht], 0, sizeof ht[nht]);
        snprintf(ht[nht].ent, sizeof ht[nht].ent, "%s", fl[2]); snprintf(ht[nht].label, sizeof ht[nht].label, "%s", fl[1]);
        k += (size_t)snprintf(list + k, sizeof list - k, "%s%s %s:finishes_at %s:duration", k ? " " : "", fl[2], fl[2], fl[2]);
        nht++;
        if (k > sizeof list - 400) break;
    }
    fclose(f);
    esphome_ha_watch_begin(HAW_TIMERS);                 /* (its whole list: timers taken off the dashboard let go) */
    if (nht) esphome_ha_watch_for(HAW_TIMERS, list);    /* (no link yet: watched from its first) */
    esphome_ha_watch_end(HAW_TIMERS);
    pthread_mutex_unlock(&core_lock);
    if (nht) fprintf(stderr, "timers: following %d of Home Assistant's timers for Next timer\n", nht);
    return NULL;
}

/* core_lock held: the file changed (web.c /api/dash) */
void hatimers_reload(void)
{
    pthread_t t; if (!pthread_create(&t, NULL, watch, NULL)) pthread_detach(t);
}

void hatimers_init(void)
{
    static int done;
    if (done) return;
    done = 1;
    pthread_t t; if (!pthread_create(&t, NULL, watch, NULL)) pthread_detach(t);
}
