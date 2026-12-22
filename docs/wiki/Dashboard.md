# The dashboard (Echo Show)

The Echo Show's own Home Assistant dashboard: your switches, sensors, timers, thermostat, cameras and music, drawn
by the Echo itself the way Home Assistant draws its tiles. There's no web page in a browser and no Kiosk Satellite
app: it starts with the Echo and is there in a second.

> [!TIP]
> **The short version.** Write the pages into `/data/local/hassmic/dash.conf` (or make the file from a Kiosk
> Satellite dashboard with `tools/dashimport.py`), restart the Echo, and choose **Screen › Home app › The dashboard**
> on the [settings page](Settings-page.md). Swipe sideways for the pages; pull down from the top for the menu.

- [What it shows](#what-it-shows)
- [Touching it](#touching-it)
- [Data Storm behind it, and the screen saver](#data-storm-behind-it-and-the-screen-saver)
- [Requests, timers and calls on the dashboard](#requests-timers-and-calls-on-the-dashboard)
- [The file: dash.conf](#the-file-dashconf)
- [Making the file from Kiosk Satellite](#making-the-file-from-kiosk-satellite)
- [When something goes wrong](#when-something-goes-wrong)

## What it shows

The dashboard is a row of **pages** you swipe through sideways. By default the pages go round: past the last page
comes the first again. Each page is one of these:

| Page | What is on it |
|---|---|
| **Switches** (a `controls` card) | A grid of switches, each a toggle. The grid fills row by row, across all its columns. |
| **Tiles** (a `tiles` card) | Home Assistant's tile card: an icon, the name and the state (with its unit). Sensors, binary sensors, timers, buttons, vacuums (a Litter-Robot's cycle), and any other entity. |
| **Gauges** | A tile can be Home Assistant's gauge card instead: a dial from its minimum to its maximum, green, yellow or red by where the value is (air quality, a litter level). |
| **Thermostat** | Home Assistant's thermostat card: the temperature, the target with **−** and **+**, and the modes. |
| **Camera** | One camera, filling the page. Its snapshot is fetched from Home Assistant again as soon as the last one came. |
| **Media** | A player: its cover, title and artist, previous / play-pause / next, its volume, and a button that can open a page (Otogakure's, say). |

- **Long names scroll.** A name too long for its tile slides along continuously, at an even pace, so you can read
  all of it. This is on with `names scroll` in the file; without it, long names are cut with "…", as Home
  Assistant's own tile card does.
- **Icons and words** come from Home Assistant: an entity's own icon if it has one, else its device class's, else
  its domain's. A state is shown in its integration's own words ("Asleep" for a Z-Wave device), as Home Assistant
  shows it.
- **Values** arrive as they change: the Echo watches the entities through its link to Home Assistant, with no
  polling.

## Touching it

| You touch | What happens |
|---|---|
| A switch | It toggles (Home Assistant's `homeassistant.toggle`). |
| A timer that isn't running | A sheet to set it: hours and minutes with **−** and **+** (5-minute steps), starting from its last length; **Start** starts it. |
| A running timer | "Cancel the … timer?" **OK** cancels it. |
| A vacuum (a Litter-Robot's clean cycle) | "Start a cleaning cycle on …?" **OK** starts it. |
| A button (a Litter-Robot's reset, say) | "Run …?" **OK** presses it. |
| Any other tile | A sheet with its state in full and its entity id. |
| A thermostat's **−** / **+** | The target moves by its step; it's sent once you stop pressing. A mode button sets that mode. |
| A player's buttons, its volume | Previous, play/pause, next; drag the volume. |
| A media page's link button | Opens that page in Rinnegan's own web view. |

Actions need **Allow the device to perform Home Assistant actions** ticked for this Echo in Home Assistant (its
device page, **Configure**).

## Data Storm behind it, and the screen saver

- **Behind the pages**, Data Storm can run live (a `storm` line in the file). The pages are drawn over it like an
  overlay: swiping between pages doesn't restart it.
- **The screen saver** is chosen under **Screen › When idle › Screen saver**:

| Choice | What shows when nothing has been touched for a while |
|---|---|
| **None** | The screen goes dark after **Screen sleeps after**. |
| **Clock** | The time and date across the screen, until it's touched (this was "Clock when idle"). |
| **Data Storm** (default) | Data Storm over the whole screen with its clock, after the time the file's `saver` line sets (a minute by default); then dark after **Screen sleeps after**. With the dashboard as the Home app only. |

The screen saver's clock moves to a new spot every 20 seconds, so nothing stays in one place long enough to burn in.
A touch brings the dashboard back (that touch does nothing else), and so does anything the Echo does: a request, a
timer, music.

## Requests, timers and calls on the dashboard

**Screen › Face for requests** decides what a request does to the dashboard. It's also a switch in Home Assistant
(**Face for requests**).

- **On** (default): a request, a call or a ringing timer brings [the face](Echo-Show.md#the-face); the dashboard
  comes back 15 seconds after.
- **Off**: the dashboard stays in front. The [light band](Light-ring.md#echo-show-the-light-band) along the bottom
  shows listening and thinking as always, and while the reply plays it moves with the voice, like a level meter. A
  ringing timer's **Stop**, and a call's **Answer**, **Decline** or **End**, show as a banner along the bottom of the
  page. The pull-down menu's **Face** button is hidden.

## Changing it: the Dashboard page

The Echo Show's settings page (its **Visit** link in Home Assistant's ESPHome integration, or the **Echos** panel in
Home Assistant's sidebar, below) has a **Dashboard** page, under This Echo. It edits the pages and what is on them as
Home Assistant's dashboard editor does:

- **Pages**: every page as a chip, in the order they are swiped. Pick one to change it; **Add page**, **Move left**,
  **Move right** and **Remove page** under them. The screen takes 12 pages.
- **A page**: its title, its icon (a [Material Design Icons](https://pictogrammers.com/library/mdi/) name) and what it
  shows: **Switches**, **Tiles**, a **Camera** or a **Music player**.
- **Switches and tiles**: the card's title, its columns (1 to 4) and the tiles' size (0.75 to 1.6), then one row each:
  the name on the screen, the entity, how it shows (a tile, a **gauge** with its min, max and the green, yellow and red
  "from" values, or a **thermostat**) and its decimals. **↑** and **↓** move a row, **✕** removes it; 24 on a page.
- **A camera**: the camera entity. **A music player**: the player, and a button (label, icon, address) that opens a
  page full screen, as **Open Otogakure** does.

**Save** checks the file on the Echo, keeps the one it had as `dash.conf.bak`, and the screen shows the new one at once,
on the page it was on: no restart. **Discard changes** goes back to what the Echo has. **Edit as text** shows the whole
file below, for the lines the page has no fields for (`skin`, `storm`, `saver`, `word`, …), which it otherwise keeps as
they are.

Each Echo Show has a dashboard of its own. **Copy to…** sends this one to another Echo Show on the network (as the
Compare & copy page does; its old one is kept there as `dash.conf.bak`).

The entity fields offer the entities the file already names; opened from Home Assistant's **Echos** panel they offer
all of Home Assistant's.

### The Echos panel in Home Assistant

[Rinnegan](https://github.com/f3bandit/rinnegan)'s `custom_components/rinnegan` adds an **Echos** panel to Home
Assistant's sidebar: every modded Echo as a tab, its settings page inside Home Assistant (an Echo Show on its
Dashboard page). Copy the folder to Home Assistant's `custom_components`, restart, then Settings → Devices & services →
Add integration → **Rinnegan**. Opened over HTTPS, Home Assistant cannot show the Echos' plain HTTP pages inside it:
the panel offers each in a tab of its own then.

## The file: dash.conf

The dashboard is read from `/data/local/hassmic/dash.conf` when the screen starts, and again whenever the Dashboard
page saves it. Changed by hand (over adb), restart the Echo (or hassmic) to see it. Each line is one thing, its fields separated by **tabs**; `#` starts a comment.

| Line | Fields | What it does |
|---|---|---|
| `ha` | `<url>` | Home Assistant's address as the Echo reaches it (`http://host:8123`): cameras' snapshots and covers come from it. |
| `skin` | `key=value …` | Colours (`card`, `border`, `box`, `text`, `muted`, `primary`, `background`, as `#rrggbb`) and the corner `radius`. |
| `pages` | `end` or `wrap` | `end`: the first and last pages stop a swipe. `wrap` (default): they go round. |
| `names` | `scroll` or `cut` | `scroll`: long names slide along. `cut` (default): they end with "…". |
| `start` | `<path>` | The page it opens on (default: the first). |
| `storm` | `key=value …` | Data Storm behind the pages, with the Data Storm plugin's settings (`hexes`, `shape`, `color`, `zoom`, `packets`, `speed`, …). |
| `saver` | `key=value …` | The screen saver: `after` (seconds, default 60), `showClock`, `clockColor`, `clockSize` (50–200 %), `clockFormat` (`12-hour` or `24-hour`), `showSeconds`, `showDate`. |
| `view` | `<path> <title> <icon>` | A new page. The lines after it, up to the next `view`, are its contents. |
| `card` | `controls\|tiles <title> [cols=N] [size=X]` | The page's grid: switches or tiles. `cols` is the number of columns (1–4, default 4); `size` scales the tiles (0.75–1.6, default 1). |
| `item` | `<label> <entity> [precision] [card=…] [min= max= green= yellow= red=]` | One switch or tile. `precision` is the number of decimals (default: Home Assistant's). `card=gauge` with `min`, `max` and the colours (each "from this value up"), or `card=thermostat`. |
| `camera` | `<entity>` | The page is this camera. |
| `media` | `<entity>` | The page is this player. |
| `link` | `<label> <icon> <url>` | A button on a media page that opens the address. A link whose label names Otogakure also gives [Otogakure](Echo-Show-music.md#otogakure)'s address. |
| `word` | `<entity> <state> <word>` | The word for a state, as the entity's integration says it. |

Icons are [Material Design Icons](https://pictogrammers.com/library/mdi/) names (`lightbulb-group`, `fan`), without
`mdi:`.

An example page of switches, three columns, a little bigger than the default:

```
view	controls	Switches	toggle-switch
card	controls	Switches	cols=3	size=1.15
item	Basement Lights	switch.basement_light
item	Window Fans	switch.window_fans
```

## Making the file from Kiosk Satellite

`tools/dashimport.py` (in the [Rinnegan](https://github.com/f3bandit/rinnegan) repository) writes `dash.conf` from a
Kiosk Satellite dashboard made with Phosphor UI's cards, so the Echo shows the same pages. Run it with no arguments
for its options: the Data Storm settings, Home Assistant's address, `names scroll`, the screen saver's time, and
which items are gauges or a thermostat. `cols=` and `size=` aren't among its options yet: add them to a `card` line
by hand.

## When something goes wrong

### "No dashboard here: dash.conf missing"

The Echo found no `dash.conf` when the screen started, or no `view` line in it. Check that the file is at `/data/local/hassmic/dash.conf`
and that its fields are separated by tabs, not spaces.

### A tile is missing

An `item` whose entity Home Assistant doesn't have is left out. Check the entity id in Home Assistant.

### Tapping does nothing

Tick **Allow the device to perform Home Assistant actions** for this Echo in Home Assistant.

### Cameras or covers stay blank

The `ha` line is missing or the Echo can't reach that address.
