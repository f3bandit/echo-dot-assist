/* Home Assistant's timer helpers (timer.*) that the dashboard shows, for the sensors "Next timer", "Next timer name" and
 * "Next timer length": Home Assistant tells an Echo only of the voice timers set on it, so a timer started from the
 * dashboard (or an automation) would never show there.  The helpers are the dash.conf items whose entity is a timer.*;
 * their state, finishes_at and duration are watched on the screen's Home Assistant link (ha_link.h).  core_lock held
 * for all of it. */
#ifndef HATIMERS_H
#define HATIMERS_H
#include <stddef.h>

void hatimers_init(void);
void hatimers_reload(void);                      /* core_lock held: dash.conf changed, read again */                        /* the helpers from dash.conf, watched (from a thread of its own) */
/* a watched value came (proto_esphome.c haw_value): 1 if the one that ends first may have changed */
int  hatimers_value(const char *entity, const char *attr, const char *value);
/* as core_timer_next, among the helpers: 1 and the active one that ends first (its dashboard label, its length in
 * seconds, ms until it ends); 0 none */
int  hatimers_next(char *name, size_t cap, unsigned *total, long long *left_ms);
#endif
