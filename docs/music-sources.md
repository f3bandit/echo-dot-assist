# Music sources: porting a music player to the Show's music page

The Echo Show's music page, the drawer's **Music** button and the now-playing bar don't know which player they show.
They talk to a *music source*. One source is active at a time, and the **Music player** setting picks it. That setting
is on the Show's Settings screen (Music & Bluetooth) and on the web page, and both list the same choices.

| Setting value | Source | File |
|---|---|---|
| `music_assistant` | Music Assistant: Sendspin plays on the Echo, the MA API browses | `sendspin.c`, `mass.c` |
| `media_player.<anything>` | Any Home Assistant media player (Sonos, Plex, Spotify, Cast, ...) through HA's own integration | `musicsrc_ha.c` |
| `otogakure:<room>` | [Otogakure](https://github.com/f3bandit/unraid-otogakure) (NAS music on Sonos) in that room, through its JSON API | `musicsrc_oto.c` |

The choices are Music Assistant, every media player the dashboard names (the `media` and `player` lines of
`dash.conf`), Otogakure's rooms (as it last named them, once it's connected), and the value that is set now.

To add another player, write one more source. The page, its tabs, the drawer and the now-playing bar then work with
it unchanged.

## The interface

Everything is in `src/hassmic/musicsrc.h`.

```c
struct music_player {
    const char *name;                                  /* for the log */
    int  (*claims)(const char *player);                /* 1: this setting value is mine */
    void (*select)(const char *player);                /* I'm active for this value now (NULL: not any more) */
    int  (*control)(const char *cmd, long long arg);   /* a transport command: 0 done, -1 not one I take */
    void (*ui)(const char *line);                      /* the page's list requests (ml, mplay); may be NULL */
    const char *tabs, *cats;                           /* what the page shows of me (below) */
    const char *(*label)(void);                        /* my name on the page: "Sonos", "Plex", ... */
};
```

Register it in `builtins()` in `musicsrc.c`, and add your file to `HASSMIC` in the `Makefile`. The first source whose
`claims()` returns 1 for the setting's value is the one used, so claim only values you really handle (a prefix such
as `plex:` is the easy way). If your values should show up as choices, add them in `read_dash()` / the choice list
in `musicsrc.c`.

`select()` is called when your source becomes active, and again with `NULL` when another one takes over. Start
watching your player there, and stop there. Don't block: do network work in your own thread, as `musicsrc_ha.c` does.

## Telling the screen what plays

Call the feed functions (`screen.h`) whenever something changes. Each call takes a few bytes, so calling one when
nothing changed costs nothing.

| Call | Meaning |
|---|---|
| `screen_music_feed_meta(title, artist, album)` | What plays |
| `screen_music_feed_progress(state, pos_ms, dur_ms, speed)` | `state` 0 stopped, 1 playing, 2 paused; `speed` 1000 = normal (the bar runs on its own between calls) |
| `screen_music_feed_controller(volume, muted, cmds, repeat, shuffle)` | `cmds`: the commands you take, comma separated (below). The page shows only buttons for those |
| `screen_music_feed_art(data, n)` | The cover, JPEG or PNG; `n` = 0 for none |
| `screen_music_feed_gone()` | Nothing to show any more |

Feed the screen only between `select(value)` and `select(NULL)`. Music Assistant's calls go through gated wrappers in `screen.c`, so it never shows over another source.

## Commands the page sends you

`control(cmd, arg)` gets:

`play`, `pause`, `stop`, `next`, `previous`, `seek` (arg = ms), `volume` (arg 0..100), `mute` (arg 0/1),
`shuffle`, `unshuffle`, `repeat_off`, `repeat_one`, `repeat_all`.

Return -1 for one you don't take. List the ones you do take in `cmds` so the page never offers the others.

## The page's tabs and library

`tabs` names the tabs you fill, from `now queue library search speakers`. Tabs you leave out aren't shown at all.

`cats` are the library's chips, comma separated, each `<what>:<label>:<kind>`. For example `musicsrc_ha.c` has
`favorites:Favorites:o`; a full library might be `albums:Albums:a,artists:Artists:r,playlists:Playlists:p`.

Kinds: `t` track, `a` album, `r` artist, `p` playlist, `o` radio, `c` podcast, `e` episode, `b` audiobook, `f` folder,
`q` queue item.

When a chip or the queue is opened, `ui()` gets:

```
ml <req> <what> <offset> [<arg>]      a page of a list: <what> is one of your cats, or "queue"
mplay <now|next|add|radio> <uri>      play an item from a list
```

Answer a list with `screen_line()`:

```
L <req> <offset> <total>
I <req> <kind>\t<uri>\t<title>\t<subtitle>\t<image url>\t<seconds>\t<flags>     one per item (flags: c current, x unavailable)
E <req> [<error>]                                                               it failed: why
```

`<uri>` is yours: whatever `mplay` should get back. If `ui` is `NULL`, every request is answered with `E <req>`, so a
source without a library still works (Now playing only).

## Locks

`musicsrc.c` holds its own lock while calling `claims` and `select`. Don't call back into `musicsrc_*` from inside
them, except `musicsrc_relabel()` (it's safe under any lock). Call it when the name from `label()` changes. Call it only
when the name has really changed: calling it on every update starts a loop.

## A worked example: Otogakure

`musicsrc_oto.c` is the most complete source and a good one to copy for a player with its own HTTP API:

- **Connection**: its address and token live in a state file (0600) written by the settings page's Connect dialog
  (`web.c` `/api/otogakure`, the token sealed like a Wi-Fi password). `musicsrc_oto_status_json()` is what the
  page shows; it never includes the token.
- **Now playing without polling the device every second**: one thread long-polls the player's API
  (`/api/now?since=<rev>&wait=25`), and the player answers as soon as anything changes. A command's own answer is
  shown at once, and the long poll is restarted from it.
- **Everything else** (lists, plays, pictures, commands) goes onto a small queue that a second thread works through,
  so the screen's thread never waits on the network. Pictures asked for last go first.
- **Long names in addresses**: the page keeps 223 characters of an item's `uri`, so albums and artists are given a
  short key the source looks up (`a/<key>`, `r/<key>`), not their names.
- **Its own setting**: `otogakure_profile` is an `S_CHOICE` whose choices come from the source
  (`musicsrc_oto_profiles()`). It appears only once Otogakure has named its profiles; `settings.c`'s
  `index_table()` re-reads it.

## Testing

`tests/fake_ha_music.py` runs the host build against a fake Home Assistant and checks the whole path for the HA
source: choices, what the page is told (`msrc`), now playing, cover, commands turned into HA actions, the favorites
list and playing from it. `tests/fake_otogakure.py` does the same for Otogakure against a stand-in of its API
(Connect, token handling, the long poll, every list, plays, the queue, pictures, profiles). Copy whichever is closer
to your player.

`build/uishot` with `UISHOT_MUSIC_HA=1` or `UISHOT_MUSIC_OTO=1` (and `UISHOT_DASH`) renders the music page for a
source that isn't Music Assistant, without a device.
