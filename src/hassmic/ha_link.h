/* The screen's Home Assistant link (Rinnegan's dashboard): the UI names the values its tiles show, hassmic watches
 * them on its keyed ESPHome link and relays every change; the UI's taps become Home Assistant actions.  Implemented in
 * proto_esphome.c (the links are its own); on Wyoming there is no such link and both answer -1.  core_lock held. */
#ifndef HA_LINK_H
#define HA_LINK_H
/* list: "entity[:attribute] ..." space separated, added to what is watched (no attribute: the state); values already
 * known are sent to the screen again at once.  -1: no keyed link to Home Assistant now (watched from its next one) */
int esphome_ha_watch(const char *list);
/* The same for one owner, who says each time everything it wants: begin, then its lists (as above), then end.  What
 * no owner wants any more after an end is let go (Home Assistant has no unsubscribe: it may still send those, and they
 * are dropped), so a dashboard edited again and again never fills the watch list.  esphome_ha_watch is the screen's. */
enum { HAW_SCREEN = 1, HAW_TIMERS = 2, HAW_MUSIC = 4 };
void esphome_ha_watch_begin(int owner);
int  esphome_ha_watch_for(int owner, const char *list);
void esphome_ha_watch_end(int owner);
/* action: "domain.service"; data: "key=value" pairs, tab separated.  -1: no keyed link takes actions (Home Assistant's
 * "Allow the device to perform Home Assistant actions" is off, or no link) */
int esphome_ha_action(const char *action, const char *data);
#endif
