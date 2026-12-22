#!/usr/bin/env python3
"""A Home Assistant media player as the screen's music player (musicsrc.h, musicsrc_ha.c), against
build/hassmic-host-screen with a stand-in UI and Home Assistant's side of the ESPHome API (aioesphomeapi) on the keyed
link, and a stand-in Home Assistant HTTP server for the cover:
  - the setting music_player offers Music Assistant and the dashboard's media players, and is kept by its value
  - set to a media player: the UI hears "msrc" (its tabs, name, library), the player's state and attributes are watched
  - Home Assistant's values become the screen's now playing (mt, mp, mc) and the cover (art, fetched from "ha")
  - the screen's commands become media_player actions; the library is the player's favourites (source_list), a tap
    plays one (select_source)
  - back to Music Assistant: the UI hears it, and commands go to Sendspin again (refused here: none)
"""
import asyncio, base64, http.server, os, re, subprocess, sys, tempfile, threading, time
os.environ.setdefault("HASSMIC_LOG_TOPICS", "all")

if len(sys.argv) > 1 and sys.argv[1] == "--ui":           # the stand-in UI: logs its stdin, says what the fifo gives it
    log, fifo = os.environ["FAKE_UI_LOG"], os.environ["FAKE_UI_FIFO"]
    out = threading.Lock()
    def tell(b):
        with out: sys.stdout.buffer.write(b); sys.stdout.buffer.flush()
    def answer():
        with os.fdopen(os.open(fifo, os.O_RDWR), "rb") as q:
            while True:
                for line in q: tell(line)
    threading.Thread(target=answer, daemon=True).start()
    tell(b"ready 960 470\n")
    with open(log, "ab", buffering=0) as f:
        f.write(b"#start\n")
        while True:
            b = sys.stdin.buffer.read1(65536)
            if not b: break
            f.write(b)
            for m in re.finditer(rb"ping (\d+)\n", b): tell(b"pong " + m.group(1) + b"\n")
    sys.exit(0)

from aioesphomeapi import APIClient
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from webclient import Browser, wait_port

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PORT, WEB, HTTP = 16991, 16992, 16993
COVER = b"\xff\xd8\xff\xe0" + b"fake jpeg" * 50
fails = []


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond: fails.append(what)


async def until(cond, secs=5.0):
    end = time.monotonic() + secs
    while time.monotonic() < end:
        if cond(): return True
        await asyncio.sleep(0.05)
    return cond()


class Cover(http.server.BaseHTTPRequestHandler):
    asked = []
    def do_GET(self):
        Cover.asked.append(self.path)
        self.send_response(200); self.send_header("Content-Type", "image/jpeg"); self.send_header("Content-Length", str(len(COVER)))
        self.end_headers(); self.wfile.write(COVER)
    def log_message(self, *a): pass


class HA:
    def __init__(self, key): self.key, self.subs, self.calls = key, [], []
    async def connect(self):
        self.cli = APIClient("127.0.0.1", PORT, None, noise_psk=self.key)
        await self.cli.connect(login=True)
        await self.cli.list_entities_services()
        self.cli.subscribe_states(lambda s: None)
        def action(c):
            if not c.is_event: self.calls.append((c.service, dict(c.data)))
        self.cli.subscribe_home_assistant_states_and_services(
            on_state=lambda s: None, on_service_call=action,
            on_state_sub=lambda e, a: self.subs.append((e, a or "")), on_state_request=lambda e, a: None)
        await asyncio.wait_for(self.cli.device_info(), 5)
    def send(self, e, a, v): self.cli.send_home_assistant_state(e, a, v)


async def main():
    state = tempfile.mkdtemp()
    key = base64.b64encode(os.urandom(32)).decode()
    with open(os.path.join(state, "api_key"), "w") as f: f.write(key + "\n")
    open(os.path.join(state, "adopted"), "w").close()
    dash = os.path.join(state, "dash.conf")
    with open(dash, "w") as f:
        f.write(f"ha\thttp://127.0.0.1:{HTTP}/\nview\tmusic\tMusic\tmusic\nmedia\tmedia_player.sonos\n")
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", HTTP), Cover)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    log, fifo = os.path.join(state, "ui.log"), os.path.join(state, "ui.fifo")
    os.mkfifo(fifo)
    runner = os.path.join(state, "ui.sh")
    open(runner, "w").write(f"#!/bin/sh\nexec {sys.executable} {os.path.abspath(__file__)} --ui {state}\n"); os.chmod(runner, 0o755)
    env = dict(os.environ, HASSMIC_STATE=state, HASSMIC_SETTINGS=os.path.join(state, "settings"), HASSMIC_SCREEN=runner, HMUI_DASH=dash,
               FAKE_UI_LOG=log, FAKE_UI_FIFO=fifo, HASSMIC_MDNS_FILE=os.path.join(state, "none"),
               HASSMIC_CAP=f"{ROOT}/testdata/alexa_espeak.raw", HASSMIC_PLAY=os.path.join(state, "play.raw"))
    errlog = []
    p = subprocess.Popen([f"{ROOT}/build/hassmic-host-screen", "-P", "esphome", "-p", str(PORT), "-L", "-W", str(WEB), "-z", "0", "-o", "0", "-a", "0"],
                         env=env, stderr=subprocess.PIPE, text=True, errors="replace")
    threading.Thread(target=lambda: [errlog.append(l.rstrip()) for l in p.stderr], daemon=True).start()
    def ui():                                           # the lines, the binary after "art <n>" and the band's row skipped
        if not os.path.exists(log): return ""
        b, out, i = open(log, "rb").read(), [], 0
        while i < len(b):
            j = b.find(b"\n", i)
            if j < 0: break
            line = b[i:j]; i = j + 1
            m = re.match(rb"(art|img \S+|band) (\d+)$", line)
            if m: i += int(m.group(2)) * (4 if m.group(1) == b"band" else 1)
            out.append(line.decode("utf-8", "replace"))
        return "\n".join(out) + "\n"
    def say(*ls):
        with open(fifo, "w") as f: f.write("".join(l + "\n" for l in ls))
    try:
        await until(lambda: "#start" in ui(), 10)
        ha = HA(key)
        for _ in range(50):
            try: await ha.connect(); break
            except Exception: await asyncio.sleep(0.2)
        wait_port(WEB)
        page = Browser(WEB)
        check(page.login_with_button(p), "the settings page logged in with the button")

        # 1. the setting: Music Assistant and the dashboard's players
        ps = {x["name"]: x for x in page.state()["settings"]}
        mp = ps.get("music_player")
        check(mp is not None and mp["choices"][:2] == ["music_assistant", "media_player.sonos"] and mp["value"] == 0,
              f"music_player offers Music Assistant and the dashboard's player, Music Assistant by default: {mp and (mp['choices'], mp['value'])}")
        page.set(music_player="media_player.sonos")
        await until(lambda: "msrc 1\t" in ui())
        check(re.search(r"^msrc 1\tnow library\t[^\t]*\tfavorites:Favorites:o$", ui(), re.M) is not None, f"the UI hears the source: its tabs and its library {re.findall(r'^msrc.*$', ui(), re.M)}")
        await until(lambda: ("media_player.sonos", "media_title") in ha.subs)
        check(("media_player.sonos", "") in ha.subs and ("media_player.sonos", "entity_picture") in ha.subs and ("media_player.sonos", "source_list") in ha.subs,
              "the player's state and attributes are watched")

        # 2. Home Assistant's values: the screen's now playing and the cover
        for a, v in [("friendly_name", "Sonos"), ("media_title", "Teardrop"), ("media_artist", "Massive Attack"), ("media_album_name", "Mezzanine"),
                     ("media_duration", "330"), ("media_position", "12.5"), ("media_position_updated_at", "2026-12-22T06:00:00+00:00"),
                     ("volume_level", "0.35"), ("is_volume_muted", "False"), ("shuffle", "False"), ("repeat", "all"),
                     ("supported_features", str(16384 | 1 | 32 | 16 | 4 | 8 | 2 | 32768 | 262144 | 2048)),
                     ("source_list", "['Radio X', \"Bob's Mix\"]"), ("entity_picture", "/api/media_player_proxy/media_player.sonos?token=abc")]:
            ha.send("media_player.sonos", a, v)
        ha.send("media_player.sonos", "", "playing")
        await until(lambda: "mt Teardrop\tMassive Attack\tMezzanine" in ui() and re.search(r"^mp 1 ", ui(), re.M) is not None)
        check("mt Teardrop\tMassive Attack\tMezzanine" in ui(), "title, artist, album on the screen")
        m = re.findall(r"^mp (\d+) (\d+) (\d+) (\d+)$", ui(), re.M)
        check(m and m[-1][0] == "1" and m[-1][2] == "330000" and int(m[-1][1]) >= 12500, f"playing, where in the track, its length: {m[-1] if m else None}")
        c = re.findall(r"^mc (\d+) (\d+) (\S+) (\S+) (-?\d+)$", ui(), re.M)
        check(c and c[-1][0] == "35" and "pause" in c[-1][2].split(",") and "next" in c[-1][2].split(",") and c[-1][3] == "all",
              f"volume, the buttons it takes, repeat: {c[-1] if c else None}")
        await until(lambda: Cover.asked and "art " in ui())
        check(Cover.asked and Cover.asked[-1].startswith("/api/media_player_proxy/media_player.sonos"), f"the cover fetched from Home Assistant: {Cover.asked[-1:]}")
        await until(lambda: f"art {len(COVER)}\n".encode() in open(log, "rb").read())
        check(f"art {len(COVER)}\n".encode() in open(log, "rb").read(), f"the cover on the screen {re.findall(rb'art [0-9]+', open(log, 'rb').read())}")
        await until(lambda: re.search(r"^msrc 1\tnow library\tSonos\t", ui(), re.M) is not None)
        check(re.search(r"^msrc 1\tnow library\tSonos\t", ui(), re.M) is not None, "the page names the player")

        # 3. the screen's commands: Home Assistant's media_player actions
        say("cmd pause", "cmd next", "cmd volume 60", "cmd seek 90000", "cmd shuffle", "cmd repeat_one")
        await until(lambda: len(ha.calls) >= 6)
        want = [("media_player.media_pause", {}), ("media_player.media_next_track", {}), ("media_player.volume_set", {"volume_level": "0.60"}),
                ("media_player.media_seek", {"seek_position": "90.0"}), ("media_player.shuffle_set", {"shuffle": "true"}),
                ("media_player.repeat_set", {"repeat": "one"})]
        got = [(s, {k: v for k, v in d.items() if k != "entity_id"}) for s, d in ha.calls]
        check(got[:6] == want and all(d.get("entity_id") == "media_player.sonos" for _, d in ha.calls[:6]), f"commands become actions on the player: {got[:6]}")

        # 4. the library: the favourites; a tap plays one
        say("ml 7 favorites 0")
        await until(lambda: re.search(r"^E 7$", ui(), re.M) is not None)
        rows = re.findall(r"^I 7 o\t([^\t]*)\t([^\t]*)\t", ui(), re.M)
        check(re.search(r"^L 7 0 2$", ui(), re.M) is not None and rows == [("Radio X", "Radio X"), ("Bob's Mix", "Bob's Mix")], f"the favourites as the library: {rows} {re.findall(r'^[LE] 7.*$', ui(), re.M)}")
        n = len(ha.calls)
        say("mplay play Bob's Mix")
        await until(lambda: len(ha.calls) > n)
        check(ha.calls[n:] == [("media_player.select_source", {"entity_id": "media_player.sonos", "source": "Bob's Mix"})], f"a tap plays it: {ha.calls[n:]}")
        say("ml 8 artists 0")
        await until(lambda: re.search(r"^E 8$", ui(), re.M) is not None)
        check(re.search(r"^E 8$", ui(), re.M) is not None and not re.search(r"^L 8 ", ui(), re.M), "a list it has not: an empty answer, no waiting")

        # 5. Trusted network (web.c web_trust_lan): off, a new browser waits for the button; on, it is let in at once
        b2 = Browser(WEB)
        check(b2.login() != "approved", "Trusted network off: a new browser is not let in by itself")
        page.set(web_trust_lan="on")
        check(Browser(WEB).hello.get("trust_lan") is True, "on: the hello says so, for the page to log in by itself")
        b3 = Browser(WEB)
        check(b3.login() == "approved" and b3.state() is not None, "on: a browser on this network is let in at once")
        page.set(web_trust_lan="off")
        check(Browser(WEB).login() != "approved", "off again: a new browser is not let in by itself")

        # 6. the screen saver (screen.c screen_saver_kind): told to the UI as "sv", Clock when idle ("ck") follows it
        ps = {x["name"]: x for x in page.state()["settings"]}
        sv = ps.get("screen_saver")
        check(sv is not None and sv["choices"] == ["none", "clock", "data_storm"] and sv["value"] == 2, f"Screen saver: none, clock, Data Storm, Data Storm by default: {sv and (sv['choices'], sv['value'])}")
        page.set(screen_saver="clock")
        await until(lambda: re.findall(r"^sv (\d)$", ui(), re.M)[-1:] == ["1"] and re.findall(r"^ck (\d) ", ui(), re.M)[-1:] == ["1"])
        check(re.findall(r"^sv (\d)$", ui(), re.M)[-1:] == ["1"] and re.findall(r"^ck (\d) ", ui(), re.M)[-1:] == ["1"], "clock: the UI's saver is the clock, Clock when idle on")
        page.set(screen_saver="none")
        await until(lambda: re.findall(r"^sv (\d)$", ui(), re.M)[-1:] == ["0"] and re.findall(r"^ck (\d) ", ui(), re.M)[-1:] == ["0"])
        check(re.findall(r"^sv (\d)$", ui(), re.M)[-1:] == ["0"] and re.findall(r"^ck (\d) ", ui(), re.M)[-1:] == ["0"], "none: no saver, the clock off")
        page.set(screen_clock="on")
        await until(lambda: re.findall(r"^sv (\d)$", ui(), re.M)[-1:] == ["1"])
        check(re.findall(r"^sv (\d)$", ui(), re.M)[-1:] == ["1"], "Clock when idle switched on (an old export): the saver is the clock")
        page.set(screen_saver="data_storm")
        await until(lambda: re.findall(r"^sv (\d)$", ui(), re.M)[-1:] == ["2"] and re.findall(r"^ck (\d) ", ui(), re.M)[-1:] == ["0"])
        check(re.findall(r"^sv (\d)$", ui(), re.M)[-1:] == ["2"] and re.findall(r"^ck (\d) ", ui(), re.M)[-1:] == ["0"], "Data Storm: the dashboard's saver, the face's clock off")

        # 7. the Echo's own Settings screen (screen.c settings_list): the page's settings as "S" lines, set with "ss"
        n0 = len(re.findall(r"^S\.$", ui(), re.M))
        say("sl")
        await until(lambda: len(re.findall(r"^S\.$", ui(), re.M)) > n0)
        tail = ui().split("\n")
        last = max(i for i, l in enumerate(tail) if l == "S.")
        first = max(i for i, l in enumerate(tail[:last]) if not l.startswith("S ")) + 1
        srows = [l for l in tail[first:last] if l.startswith("S ")]
        open("/tmp/settings_lines.txt", "w").write("\n".join(srows + ["S."]) + "\n")
        names = [l[2:].split("\t")[0] for l in srows]
        page_names = {x["name"] for x in page.state()["settings"]}
        check(set(names) - {"home_app"} == page_names, f"every setting the page has, no other: {len(names)} lines, {sorted(page_names ^ (set(names) - {'home_app'}))}")
        sp = {l[2:].split("\t")[0]: l[2:].split("\t") for l in srows}
        check(sp["screen_saver"][2] == "c" and sp["screen_saver"][3] == "data_storm" and sp["screen_saver"][7] == "none,clock,data_storm", f"a choice: its value by name, its choices: {sp['screen_saver']}")
        check(sp["screen_face"][2] == "b" and sp["mic_level"][2] == "i" and sp["mic_level"][4:6] == ["-35", "-15"], "a switch, a number with its range")
        check("home_app" in sp and sp["home_app"][2] == "c" and sp["home_app"][7].startswith("@dash,@music,"), f"the home app as a choice: {sp.get('home_app')}")
        say("ss screen_face\toff")
        await until(lambda: {x["name"]: x for x in page.state()["settings"]}["screen_face"]["value"] in (0, False))
        check({x["name"]: x for x in page.state()["settings"]}["screen_face"]["value"] in (0, False), "set on the Echo's screen: the page shows it")
        await until(lambda: re.findall(r"^fa (\d)$", ui(), re.M)[-1:] == ["0"])
        check(re.findall(r"^fa (\d)$", ui(), re.M)[-1:] == ["0"], "and it takes effect (the face off)")
        say("ss home_app\t@dash")
        await until(lambda: re.search(r"^home @dash$", ui(), re.M) is not None)
        check(re.search(r"^home @dash$", ui(), re.M) is not None, "the home app set from the screen")
        say("ss screen_face\ton")

        # 8. kept by its value; back to Music Assistant
        cfg = open(os.path.join(state, "config")).read()
        check(re.search(r"^music_player=media_player\.sonos$", cfg, re.M) is not None, "kept in the settings file by its value")
        page.set(music_player="music_assistant")
        await until(lambda: re.search(r"^msrc -1\t", ui(), re.M) is not None)
        check(re.search(r"^msrc -1\tnow queue library search speakers\tMusic Assistant\t$", ui(), re.M) is not None, "back to Music Assistant: the UI hears it")
        n = len(ha.calls)
        say("cmd pause"); await asyncio.sleep(1)
        check(len(ha.calls) == n and any("refused by the music player (music_assistant)" in l for l in errlog), "commands go to Music Assistant again (none here: refused)")
    finally:
        p.terminate()
        try: p.wait(5)
        except subprocess.TimeoutExpired: p.kill()
        subprocess.run(["pkill", "-f", f"fake_ha_music.py --ui {state}"])
        srv.shutdown()
    print("\n".join(l for l in errlog if "music" in l)[-1500:])
    print("PASS" if not fails else f"FAILED: {len(fails)}")
    sys.exit(1 if fails else 0)


asyncio.run(main())
