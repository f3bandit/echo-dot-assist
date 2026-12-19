/* The ring's alerts (ringalert.h): what Home Assistant said, kept and drawn here, the countdown included */
#include "ringalert.h"
#include "ring.h"
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <time.h>

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static int level;
static struct ra_timer { char name[RA_NAME]; long long end_ms, left_ms, length_ms; int paused, on; } timers[RA_TIMERS_MAX];
static int dirty = 1;                       /* drawn again at the next tick */
static struct ring_light shown_l; static int shown_on;
static char text_now[RA_NAME + 32] = "none";

static long long now_ms(void)
{
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int ringalert_level_named(const char *name)
{
    static const struct { const char *name; int level; } names[] = {
        { "none", RA_NONE }, { "off", RA_NONE }, { "ok", RA_NONE }, { "clear", RA_NONE }, { "", RA_NONE },
        { "problem", RA_PROBLEM }, { "warning", RA_PROBLEM }, { "yellow", RA_PROBLEM },
        { "emergency", RA_EMERGENCY }, { "fire", RA_EMERGENCY }, { "red", RA_EMERGENCY },
    };
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++)
        if (!strcasecmp(name ? name : "", names[i].name)) { ringalert_level(names[i].level); return 0; }
    return -1;
}

void ringalert_level(int l)
{
    if (l < RA_NONE || l > RA_EMERGENCY) return;
    pthread_mutex_lock(&lock);
    if (level != l) { level = l; dirty = 1; }
    pthread_mutex_unlock(&lock);
}

int ringalert_level_get(void) { pthread_mutex_lock(&lock); int l = level; pthread_mutex_unlock(&lock); return l; }

int ringalert_timer(const char *name, int remaining_s, int length_s, int paused)
{
    char nm[RA_NAME]; snprintf(nm, sizeof nm, "%s", name && *name ? name : "timer");
    int rc = 0;
    pthread_mutex_lock(&lock);
    struct ra_timer *t = NULL, *free_ = NULL;
    for (int i = 0; i < RA_TIMERS_MAX; i++) {
        if (timers[i].on && !strcasecmp(timers[i].name, nm)) t = &timers[i];
        else if (!timers[i].on && !free_) free_ = &timers[i];
    }
    if (remaining_s <= 0) { if (t) { t->on = 0; dirty = 1; } }
    else if (!t && !free_) rc = -1;
    else {
        if (!t) { t = free_; memset(t, 0, sizeof *t); snprintf(t->name, sizeof t->name, "%s", nm); t->on = 1; }
        if (length_s < remaining_s) length_s = remaining_s;
        t->left_ms = (long long)remaining_s * 1000; t->length_ms = (long long)length_s * 1000;
        t->end_ms = now_ms() + t->left_ms; t->paused = !!paused;
        dirty = 1;
    }
    pthread_mutex_unlock(&lock);
    return rc;
}

void ringalert_timers_clear(void)
{
    pthread_mutex_lock(&lock);
    for (int i = 0; i < RA_TIMERS_MAX; i++) if (timers[i].on) { timers[i].on = 0; dirty = 1; }
    pthread_mutex_unlock(&lock);
}

/* lock held: the timer the ring counts down: the running one that ends first, else the paused one with least left */
static struct ra_timer *shown_timer(long long now)
{
    struct ra_timer *best = NULL; long long best_left = 0;
    for (int pass = 0; pass < 2 && !best; pass++)
        for (int i = 0; i < RA_TIMERS_MAX; i++) {
            struct ra_timer *t = &timers[i];
            if (!t->on || t->paused != pass) continue;
            long long left = t->paused ? t->left_ms : t->end_ms - now;
            if (!best || left < best_left) { best = t; best_left = left; }
        }
    return best;
}

static void colour(struct ring_light *l, float r, float g, float b, int effect, int fill)
{
    memset(l, 0, sizeof *l);
    l->on = 1; l->brightness = 1; l->color_brightness = 1; l->r = r; l->g = g; l->b = b; l->effect = effect; l->fill = fill;
}

int ringalert_tick(void)
{
    long long now = now_ms();
    struct ring_light want; int on = 0, text_changed = 0;
    char text[sizeof text_now];
    pthread_mutex_lock(&lock);
    for (int i = 0; i < RA_TIMERS_MAX; i++)          /* run out: off, Home Assistant says finished too */
        if (timers[i].on && !timers[i].paused && now >= timers[i].end_ms) { timers[i].on = 0; dirty = 1; }
    struct ra_timer *t = shown_timer(now);
    if (level == RA_EMERGENCY) { colour(&want, 1, 0, 0, RING_E_SPIN, 100); on = 1; snprintf(text, sizeof text, "emergency"); }
    else if (t) {
        int n = ring_leds() > 0 ? ring_leds() : 12;
        long long left = t->paused ? t->left_ms : t->end_ms - now;
        if (left < 0) left = 0;
        int lit = t->length_ms > 0 ? (int)((left * n + t->length_ms - 1) / t->length_ms) : n;
        lit = lit < 1 ? 1 : lit > n ? n : lit;
        colour(&want, 1, 212 / 255.0f, 0, RING_E_NONE, lit * 100 / n);   /* yellow, #FFD400 as the band's */
        /* the share left, finer than the LEDs: the band draws it as it is (ring.h timer_pm), the ring by its fill */
        long long pm = t->length_ms > 0 ? (left * 1000 + t->length_ms - 1) / t->length_ms : 1000;
        want.timer_pm = pm < 1 ? 1 : pm > 1000 ? 1000 : (int)pm;
        on = 1; snprintf(text, sizeof text, "timer %s%s", t->name, t->paused ? " paused" : "");
    }
    else if (level == RA_PROBLEM) { colour(&want, 1, 170 / 255.0f, 0, RING_E_SPIN, 100); on = 1; snprintf(text, sizeof text, "problem"); }
    else { memset(&want, 0, sizeof want); snprintf(text, sizeof text, "none"); }
    int draw = dirty || on != shown_on || (on && memcmp(&want, &shown_l, sizeof want));
    dirty = 0;
    if (draw) { shown_l = want; shown_on = on; }
    if (strcmp(text, text_now)) { snprintf(text_now, sizeof text_now, "%s", text); text_changed = 1; }
    pthread_mutex_unlock(&lock);
    if (draw) {                                     /* outside our lock: ring.c takes its own */
        if (text_changed || !on) fprintf(stderr, "ring alert: %s\n", text);
        ring_alert_show(on ? &want : NULL);
    }
    return text_changed;
}

void ringalert_text(char *out, size_t n) { pthread_mutex_lock(&lock); snprintf(out, n, "%s", text_now); pthread_mutex_unlock(&lock); }
