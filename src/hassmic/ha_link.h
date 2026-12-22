/* The screen's Home Assistant link (Rinnegan's dashboard): the UI names the values its tiles show, hassmic watches
 * them on its keyed ESPHome link and relays every change; the UI's taps become Home Assistant actions.  Implemented in
 * proto_esphome.c (the links are its own); on Wyoming there is no such link and both answer -1.  core_lock held. */
#ifndef HA_LINK_H
#define HA_LINK_H
/* list: "entity[:attribute] ..." space separated, added to what is watched (no attribute: the state); values already
 * known are sent to the screen again at once.  -1: no keyed link to Home Assistant now (watched from its next one) */
int esphome_ha_watch(const char *list);
/* action: "domain.service"; data: "key=value" pairs, tab separated.  -1: no keyed link takes actions (Home Assistant's
 * "Allow the device to perform Home Assistant actions" is off, or no link) */
int esphome_ha_action(const char *action, const char *data);
#endif
