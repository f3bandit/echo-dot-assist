/* The ring's alerts, drawn by the Echo itself: Home Assistant says the level (an emergency, a problem, none) and each
 * timer that runs (its name, what is left of how long), and the Echo keeps the ring right from then on without another
 * word: a red spin for an emergency, the blue countdown of the timer that ends first (the ring lit as the share of it
 * left, an LED less as it runs down, one at least), a yellow spin for a problem.  Red over a timer over yellow: a timer
 * set shows over a device's trouble, which comes back when the timer ends.  Over Home Assistant's own light; under the
 * Echo's own patterns (listening, its volume), as that light is.  ring.c and ring_band.c draw it (ring_alert_show) */
#ifndef RINGALERT_H
#define RINGALERT_H
#include <stddef.h>

enum { RA_NONE, RA_PROBLEM, RA_EMERGENCY };
#define RA_TIMERS_MAX 8
#define RA_NAME 32

/* Any thread.  Level by its name ("none", "problem", "emergency"; "off", "ok", "clear" none too, "fire" and "warning"
 * the other two): 0, or -1 for a name it does not know (nothing changes) */
int  ringalert_level_named(const char *name);
void ringalert_level(int level);
int  ringalert_level_get(void);
/* A timer by name: remaining_s of length_s left, running or paused (paused: its ring holds still).  remaining_s <= 0
 * takes it off (finished, cancelled).  length_s < remaining_s is taken as remaining_s.  0, or -1 (no room: eight run) */
int  ringalert_timer(const char *name, int remaining_s, int length_s, int paused);
void ringalert_timers_clear(void);
/* Every 200 ms (main.c's tick), no lock held: timers run out, the ring drawn again where it changed.  1 when what
 * ringalert_text says changed (Home Assistant is told) */
int  ringalert_tick(void);
/* What the ring shows of the alerts now: "emergency", "timer <name>", "timer <name> paused", "problem" or "none" */
void ringalert_text(char *out, size_t n);

/* ring.c / ring_band.c: the alert's light over Home Assistant's, NULL none */
struct ring_light;
void ring_alert_show(const struct ring_light *l);
#endif
