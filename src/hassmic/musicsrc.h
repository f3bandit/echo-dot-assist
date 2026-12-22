/* Music sources: what the screen's music page, the drawer's Music button and its now-playing bar talk to.
 *
 * One source is active at a time, picked by the setting music_player ("Music player"): "music_assistant" (Sendspin
 * plays on the Echo, Music Assistant's API browses: sendspin.c, mass.c) or a Home Assistant media player by its entity
 * id ("media_player.sonos": musicsrc_ha.c, through the keyed ESPHome link, so through Home Assistant's own integration
 * for that player).  The screen never knows which: it gets the same lines from every source and sends every source the
 * same commands.  docs/music-sources.md is how to write another one.
 *
 * A source tells the screen (screen.h, the feed functions):
 *   screen_music_feed_meta(title, artist, album)       what plays
 *   screen_music_feed_progress(state, pos, dur, speed) 0 stopped, 1 playing, 2 paused; ms; speed 1000 = normal
 *   screen_music_feed_controller(vol, muted, cmds, repeat, shuffle)   cmds: what it takes, comma separated (below)
 *   screen_music_feed_art(jpeg or png, n)              the cover; n 0: none
 *   screen_music_feed_gone()                           nothing any more
 *   screen_line("L|I|E ...")                           answers to the page's lists (src/ui/scene.h)
 * and the screen asks it (musicsrc_control, musicsrc_ui):
 *   play pause stop next previous seek <ms> volume <0..100> mute <0|1> shuffle unshuffle repeat_off repeat_one repeat_all
 *   ml <req> <what> <offset> [<arg>]   a list: <what> one of the source's categories (msrc), or queue
 *   mplay <now|next|add|radio> <uri>   play an item of a list
 */
#ifndef MUSICSRC_H
#define MUSICSRC_H
#include <stddef.h>

struct music_player {
    const char *name;                       /* for the log */
    int  (*claims)(const char *player);     /* 1: this setting value is this source's (e.g. "media_player.*") */
    void (*select)(const char *player);     /* became the active source for this player (NULL: no longer active) */
    int  (*control)(const char *cmd, long long arg);   /* 0 done, -1 refused (not one it takes) */
    void (*ui)(const char *line);           /* the page's list requests and plays (ml, mplay, ...); may be NULL */
    /* what the page shows of it, told to the screen as "msrc <tabs>\t<label>\t<cats>":
     *   tabs  the page's tabs it fills, of "now queue library search speakers"
     *   cats  the library's chips, "<what>:<label>:<kind>" comma separated (kind as scene.h's list rows) */
    const char *tabs, *cats;
    const char *(*label)(void);             /* its name on the page ("Sonos", "Music Assistant") */
};

void musicsrc_register(const struct music_player *s);
void musicsrc_init(void);                   /* the built-in sources registered, the worker started */

/* the setting music_player: its value (a source's id), the values to choose from (Music Assistant, and every media
 * player the dashboard names: dash.conf's "media" and "player" lines), set by value */
const char *musicsrc_player(void);
int  musicsrc_choices(const char *const **names);
int  musicsrc_set(const char *player);      /* 0 set, -1 an empty value */

int  musicsrc_is_ma(void);                  /* the active source is Music Assistant's (sendspin.c, mass.c feed the screen) */
int  musicsrc_control(const char *cmd, long long arg);
void musicsrc_ui(const char *line);
void musicsrc_replay(void);                 /* the UI started anew: "msrc" again, and the source's own state */
void musicsrc_relabel(void);                /* a source's name changed: "msrc" again (any lock may be held) */
void musicsrc_ha_state(const char *entity, const char *attr, const char *value);   /* screen.c: a watched value came */

/* the Home Assistant address for pictures it names ("/api/media_player_proxy/..."): dash.conf's "ha" line */
const char *musicsrc_ha_url(void);

extern const struct music_player musicsrc_ha;

/* Otogakure (musicsrc_oto.c): the music player choices "otogakure:<room>" for the rooms it last named; the setting
 * "Otogakure profile"; the settings page's Connect dialog (an address, "-" none; a token, NULL or "" keep, "-" forget:
 * -3 a new address without a new token) and what it shows (/api/state's "otogakure") */
extern const struct music_player musicsrc_oto;
int    musicsrc_oto_rooms(char out[][96], int max);
int    musicsrc_oto_profiles(const char *const **names);
const char *musicsrc_oto_profile(void);
void   musicsrc_oto_set_profile(const char *profile);
int    musicsrc_oto_have(void);
int    musicsrc_oto_connect(const char *url, const char *token);
size_t musicsrc_oto_status_json(char *o, size_t cap);
#endif
