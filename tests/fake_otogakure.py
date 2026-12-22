#!/usr/bin/env python3
"""Otogakure as the screen's music player (musicsrc_oto.c), against build/hassmic-host-screen with a stand-in UI and a
stand-in Otogakure that answers as its api.go does (github.com/f3bandit/unraid-otogakure):
  - the settings page's Connect dialog (web.c /api/otogakure): an address and the API token, the token sealed, never
    sent back; Otogakure's rooms become music player choices ("otogakure:<room>"), its profiles the setting
    "Otogakure profile"
  - set to a room: the UI hears "msrc" (tabs, name, library chips); now playing (mt, mp, mc) and the cover come from
    /api/now, and a change comes at once through its long poll (since/wait)
  - the screen's commands become /api/control; the queue, albums, artists, playlists and search are lists; a tap
    plays (/api/play, a playlist's /api/playlist); pictures come from /art/<id>
  - the profile goes with every library request; a wrong token says so
"""
import base64, http.server, json, os, re, subprocess, sys, tempfile, threading, time, urllib.parse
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

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from webclient import Browser, wait_port

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WEB, OTO = 16996, 16997
TOKEN = "otoToken_123"
COVER, ART = b"\xff\xd8\xff\xe0" + b"speaker cover" * 40, b"\x89PNG\r\n\x1a\n" + b"album art" * 30
fails = []


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond: fails.append(what)


def until(cond, secs=6.0):
    end = time.monotonic() + secs
    while time.monotonic() < end:
        if cond(): return True
        time.sleep(0.05)
    return cond()


TRACKS = [  # Otogakure's Track (library.go)
    {"id": "1abc", "title": "Teardrop", "artist": "Massive Attack", "albumArtist": "Massive Attack", "album": "Mezzanine", "track": 3, "secs": 330, "art": True, "profile": "f3bandit"},
    {"id": "2def", "title": "Angel", "artist": "Massive Attack", "albumArtist": "Massive Attack", "album": "Mezzanine", "track": 1, "secs": 379, "art": True, "profile": "f3bandit"},
    {"id": "3ghi", "title": "Roads", "artist": "Portishead", "albumArtist": "Portishead", "album": "Dummy", "track": 10, "secs": 305, "art": False, "profile": "f3bandit"},
    {"id": "4jkl", "title": "Hi-res one", "artist": "Portishead", "albumArtist": "Portishead", "album": "Dummy", "track": 11, "secs": 200, "skip": "too big", "profile": "f3bandit"},
]


class Oto:
    lock = threading.Condition()
    now = {"room": "Living Room", "state": "playing", "title": "Teardrop", "artist": "Massive Attack", "album": "Mezzanine",
           "art": f"http://127.0.0.1:{OTO}/getaa?s=1&u=x", "position": 12, "duration": 330, "track": 2, "queueLength": 3,
           "volume": 25, "muted": False, "shuffle": "off", "repeat": "all", "source": "queue"}
    rev = 1
    asked, controls, plays, auths, polls = [], [], [], [], []

    @classmethod
    def change(cls, **kw):
        with cls.lock:
            cls.now.update(kw); cls.rev += 1; cls.lock.notify_all()


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def send(self, code, body, ctype="application/json"):
        b = body if isinstance(body, bytes) else json.dumps(body).encode()
        self.send_response(code); self.send_header("Content-Type", ctype); self.send_header("Content-Length", str(len(b)))
        self.send_header("Connection", "close"); self.end_headers(); self.wfile.write(b)

    def authed(self):
        a = self.headers.get("Authorization", "")
        Oto.auths.append(a)
        return a == f"Bearer {TOKEN}"

    def do_GET(self):
        u = urllib.parse.urlparse(self.path); q = dict(urllib.parse.parse_qsl(u.query))
        Oto.asked.append(self.path)
        if u.path.startswith("/art/"): return self.send(200, ART, "image/png") if u.path == "/art/1abc" else self.send(404, {"error": "no"})
        if u.path == "/getaa": return self.send(200, COVER, "image/jpeg")
        if not self.authed(): return self.send(401, {"error": "sign in first"})
        if u.path == "/api/status":
            return self.send(200, {"rooms": [{"name": "Living Room", "uuid": "RINCON_1", "host": "127.0.0.1", "model": "Play:3"},
                                             {"name": "Kitchen", "uuid": "RINCON_2", "host": "127.0.0.2", "model": "One"}],
                                   "tracks": 4, "profiles": [{"name": "f3bandit", "folder": "/mnt/user/m/f"}, {"name": "Mom", "folder": "/mnt/user/m/m"}]})
        if u.path == "/api/now":
            if q.get("room") != "Living Room": return self.send(400, {"error": "no room"})
            Oto.polls.append(q)
            with Oto.lock:
                since, wait = q.get("since", ""), min(int(q.get("wait", "0") or 0), 30)
                end = time.monotonic() + wait
                while since and since == f"r{Oto.rev}" and time.monotonic() < end: Oto.lock.wait(end - time.monotonic())
                return self.send(200, dict(Oto.now, rev=f"r{Oto.rev}"))
        prof = q.get("profile", "")
        if u.path in ("/api/albums", "/api/artists", "/api/tracks", "/api/search", "/api/playlists", "/api/playlist") and prof not in ("f3bandit", "Mom"):
            return self.send(409, {"error": "which profile? f3bandit or Mom", "profiles": ["f3bandit", "Mom"]})
        mine = [t for t in TRACKS if prof == "f3bandit"]
        if u.path == "/api/albums":
            return self.send(200, [{"Name": "Mezzanine", "Artist": "Massive Attack", "Art": "1abc", "Year": 1998, "Tracks": 2},
                                   {"Name": "Dummy", "Artist": "Portishead", "Art": "", "Year": 1994, "Tracks": 2}] if mine else [])
        if u.path == "/api/artists": return self.send(200, [{"name": "Massive Attack", "tracks": 2}, {"name": "Portishead", "tracks": 2}] if mine else [])
        if u.path == "/api/tracks":
            return self.send(200, [t for t in mine if (not q.get("album") or t["album"].lower() == q["album"].lower())
                                   and (not q.get("artist") or t["albumArtist"].lower() == q["artist"].lower())])
        if u.path == "/api/search":
            return self.send(200, [{"kind": "artist", "name": "Portishead", "score": 9, "ids": ["3ghi", "4jkl"]},
                                   {"kind": "album", "name": "Dummy", "artist": "Portishead", "score": 8, "ids": ["3ghi", "4jkl"]},
                                   {"kind": "song", "name": "Roads", "artist": "Portishead", "score": 7, "ids": ["3ghi"]}] if mine else [])
        if u.path == "/api/playlists": return self.send(200, [{"id": "a1b2c3d4e5f6", "name": "Late night", "tracks": 2, "art": "1abc"}] if mine else [])
        if u.path == "/api/playlist": return self.send(200, {"id": q.get("id"), "name": "Late night", "tracks": [TRACKS[2], TRACKS[0]]})
        if u.path == "/api/queue":
            return self.send(200, [{"pos": 1, "title": "Angel", "artist": "Massive Attack", "art": f"http://127.0.0.1:{OTO}/getaa?s=1&u=a"},
                                   {"pos": 2, "title": "Teardrop", "artist": "Massive Attack"}, {"pos": 3, "title": "Roads", "artist": "Portishead"}])
        self.send(404, {"error": "not found"})

    def do_POST(self):
        u = urllib.parse.urlparse(self.path); q = dict(urllib.parse.parse_qsl(u.query))
        n = int(self.headers.get("Content-Length", "0")); body = json.loads(self.rfile.read(n) or b"{}")
        Oto.asked.append(self.path)
        if not self.authed(): return self.send(401, {"error": "sign in first"})
        if u.path == "/api/control":
            Oto.controls.append(body)
            a = body.get("action")
            if a == "pause": Oto.change(state="paused")
            elif a == "volume": Oto.change(volume=body.get("value"))
            return self.send(200, dict(Oto.now, rev=f"r{Oto.rev}"))
        if u.path == "/api/play": Oto.plays.append(("play", body, q)); return self.send(200, dict(Oto.now, rev=f"r{Oto.rev}"))
        if u.path == "/api/playlist": Oto.plays.append(("playlist", body, q)); return self.send(200, {"id": body.get("id"), "name": "Late night", "tracks": []})
        self.send(404, {"error": "not found"})

    def log_message(self, *a): pass


def main():
    import faulthandler; faulthandler.dump_traceback_later(240, exit=True)   # (a hang: where, not a silent stop)
    state = tempfile.mkdtemp()
    dash = os.path.join(state, "dash.conf")
    with open(dash, "w") as f:
        f.write("view\tmusic\tMusic\tmusic\nlink\tOpen Otogakure\tmusic-box-multiple\thttps://oto.example:8383/\n")
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", OTO), Handler)
    srv.daemon_threads = True
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    log, fifo = os.path.join(state, "ui.log"), os.path.join(state, "ui.fifo")
    os.mkfifo(fifo)
    runner = os.path.join(state, "ui.sh")
    open(runner, "w").write(f"#!/bin/sh\nexec {sys.executable} {os.path.abspath(__file__)} --ui {state}\n"); os.chmod(runner, 0o755)
    env = dict(os.environ, HASSMIC_STATE=state, HASSMIC_SETTINGS=os.path.join(state, "settings"), HASSMIC_SCREEN=runner, HMUI_DASH=dash,
               FAKE_UI_LOG=log, FAKE_UI_FIFO=fifo, HASSMIC_MDNS_FILE=os.path.join(state, "none"),
               HASSMIC_CAP=f"{ROOT}/testdata/alexa_espeak.raw", HASSMIC_PLAY=os.path.join(state, "play.raw"))
    errlog = []
    p = subprocess.Popen([f"{ROOT}/build/hassmic-host-screen", "-P", "esphome", "-p", "16998", "-L", "-W", str(WEB), "-z", "0", "-o", "0", "-a", "0"],
                         env=env, stderr=subprocess.PIPE, text=True, errors="replace")
    threading.Thread(target=lambda: [errlog.append(l.rstrip()) for l in p.stderr], daemon=True).start()

    def raw(): return open(log, "rb").read() if os.path.exists(log) else b""
    def ui():                                           # the lines; the bytes after "art <n>", "img <key> <n> <size>" and the band's row skipped
        b, out, i = raw(), [], 0
        while i < len(b):
            j = b.find(b"\n", i)
            if j < 0: break
            line = b[i:j]; i = j + 1
            m = re.match(rb"(?:art|band) (\d+)$", line) or re.match(rb"img \S+ (\d+) \d+$", line)
            if m: i += int(m.group(1)) * (4 if line.startswith(b"band") else 1)
            out.append(line.decode("utf-8", "replace"))
        return "\n".join(out) + "\n"
    def say(*ls):
        with open(fifo, "w") as f: f.write("".join(l + "\n" for l in ls))
    def connect(page, url, tok):
        return page.call("POST", "/api/otogakure", lambda c: f"{url.encode().hex() if url != '-' else '-'} "
                         f"{page.seal(c, tok.encode() + bytes(64 - len(tok) % 64)).hex() if tok not in ('-', '=') else tok}".encode())
    def settings(page): return {x["name"]: x for x in page.state()["settings"]}
    def lst(req): return re.findall(rf"^I {req} (\S)\t([^\t\n]*)\t([^\t\n]*)\t([^\t\n]*)\t([^\t\n]*)\t(\d+)\t([^\t\n]*)$", ui(), re.M)

    try:
        until(lambda: "#start" in ui(), 10)
        wait_port(WEB)
        page = Browser(WEB)
        check(page.login_with_button(p), "the settings page logged in with the button")

        # 1. before it is connected: the dashboard's link gives the address, no choices yet
        st = page.state()
        check(st.get("otogakure", {}).get("url") == "https://oto.example:8383" and st["otogakure"]["token"] is False,
              f"the address from the dashboard's Otogakure link, no token: {st.get('otogakure')}")
        mp = settings(page)["music_player"]
        check(not any(c.startswith("otogakure:") for c in mp["choices"]) and "otogakure_profile" not in settings(page),
              f"no rooms, no profile setting before it answers: {mp['choices']}")

        # 2. connected: rooms and profiles; the token never comes back
        st_code = connect(page, f"http://127.0.0.1:{OTO}", TOKEN)[0]
        check(st_code == 200, f"Connect saved: {st_code}")
        until(lambda: page.state()["otogakure"]["state"] == "up")
        st = page.state()
        check(st["otogakure"]["state"] == "up" and st["otogakure"]["rooms"] == ["Living Room", "Kitchen"] and st["otogakure"]["profiles"] == ["f3bandit", "Mom"],
              f"up, with its rooms and profiles: {st['otogakure']}")
        check(st["otogakure"]["token"] is True and TOKEN not in json.dumps(st), "the token is kept, never shown")
        mode = oct(os.stat(os.path.join(state, "otogakure")).st_mode & 0o777)
        check(mode == "0o600" and TOKEN in open(os.path.join(state, "otogakure")).read(), f"kept in state/otogakure, 0600: {mode}")
        check(all(a == f"Bearer {TOKEN}" for a in Oto.auths[-3:]), "the token goes as Authorization: Bearer")
        ps = settings(page)
        check(ps["music_player"]["choices"][-2:] == ["otogakure:Living Room", "otogakure:Kitchen"], f"its rooms as music players: {ps['music_player']['choices']}")
        check(ps.get("otogakure_profile", {}).get("choices") == ["f3bandit", "Mom"] and ps["otogakure_profile"]["value"] == 0,
              f"Otogakure profile: its profiles, the first by default: {ps.get('otogakure_profile')}")
        check(connect(page, "http://127.0.0.2:1", "=")[0] == 409, "a new address without the token again: refused (the token only goes where it was given)")

        # 3. the music player: Living Room
        page.set(music_player="otogakure:Living Room")
        until(lambda: re.search(r"^msrc 1\t", ui(), re.M) is not None)
        check(re.search(r"^msrc 1\tnow queue library search\tOtogakure · Living Room\talbums:Albums:a,artists:Artists:r,playlists:Playlists:p$", ui(), re.M) is not None,
              f"the UI hears the source: tabs, name, library chips {re.findall(r'^msrc.*$', ui(), re.M)}")
        until(lambda: "mt Teardrop\tMassive Attack\tMezzanine" in ui())
        check("mt Teardrop\tMassive Attack\tMezzanine" in ui(), "title, artist, album on the screen")
        m = re.findall(r"^mp (\d+) (\d+) (\d+) (\d+)$", ui(), re.M)
        check(m and m[-1][:3] == ("1", "12000", "330000"), f"playing, where, how long: {m[-1:] }")
        c = re.findall(r"^mc (\d+) (\d+) (\S+) (\S+) (-?\d+)$", ui(), re.M)
        check(c and c[-1][0] == "25" and {"pause", "next", "seek", "shuffle"} <= set(c[-1][2].split(",")) and c[-1][3] == "all" and c[-1][4] == "0",
              f"volume, buttons, repeat, shuffle: {c[-1:]}")
        until(lambda: f"art {len(COVER)}\n".encode() in raw())
        check(f"art {len(COVER)}\n".encode() in raw(), "the speaker's cover on the screen")

        # 4. a change on the speaker comes at once (the long poll)
        until(lambda: any(q.get("since") for q in Oto.polls))
        check(any(q.get("since") and q.get("wait") == "25" for q in Oto.polls), f"it waits on /api/now with since and wait: {Oto.polls[-1:]}")
        t0 = time.monotonic(); Oto.change(title="Angel", position=0, track=1)
        until(lambda: "mt Angel\tMassive Attack\tMezzanine" in ui(), 5)
        check("mt Angel\tMassive Attack\tMezzanine" in ui() and time.monotonic() - t0 < 2.5, f"a new song shows at once: {time.monotonic() - t0:.2f} s")

        # 5. commands
        say("cmd pause", "cmd volume 40", "cmd seek 90000", "cmd shuffle", "cmd repeat_one", "cmd next")
        until(lambda: len(Oto.controls) >= 6)
        got = [(x["room"], x["action"], x["value"], x["shuffle"], x["repeat"]) for x in Oto.controls[:6]]
        want = [("Living Room", "pause", 0, "", ""), ("Living Room", "volume", 40, "", ""), ("Living Room", "seek", 90, "", ""),
                ("Living Room", "mode", 0, "on", ""), ("Living Room", "mode", 0, "", "one"), ("Living Room", "next", 0, "", "")]
        check(got == want, f"the screen's commands become /api/control: {got}")
        until(lambda: re.findall(r"^mp (\d+) ", ui(), re.M)[-1:] == ["2"])
        check(re.findall(r"^mp (\d+) ", ui(), re.M)[-1:] == ["2"], "paused: the screen says so from the command's own answer")

        # 6. the library: albums (the profile with each request), an album's songs, playing it
        say("ml 11 albums 0")
        until(lambda: re.search(r"^E 11$", ui(), re.M) is not None)
        al = lst(11)
        check(re.search(r"^L 11 0 2$", ui(), re.M) is not None and [(k, t, s) for k, u, t, s, i, d, f in al] == [("a", "Mezzanine", "Massive Attack · 1998"), ("a", "Dummy", "Portishead · 1994")],
              f"albums: {al}")
        check(any("/api/albums?profile=f3bandit" in a for a in Oto.asked), "with the profile (the first one)")
        check(al and al[0][4] and not al[1][4], f"a picture where the album has one: {[x[4] for x in al]}")
        say(f"ml 12 album_tracks 0 {al[0][1]}")
        until(lambda: re.search(r"^E 12$", ui(), re.M) is not None)
        tr = lst(12)
        check([(k, t, d) for k, u, t, s, i, d, f in tr] == [("t", "Teardrop", "330"), ("t", "Angel", "379")] and tr[0][1] == "t/1abc",
              f"an album's songs, by their ids, with their length: {tr}")
        check(any("/api/tracks?album=Mezzanine&artist=Massive%20Attack" in a for a in Oto.asked), "asked by album and artist")
        say(f"mplay play {al[0][1]}")
        until(lambda: Oto.plays)
        check(Oto.plays and Oto.plays[-1][0] == "play" and Oto.plays[-1][1] == {"room": "Living Room", "ids": ["1abc", "2def"], "mode": "now", "shuffle": False},
              f"a tap on an album plays all of it: {Oto.plays[-1:]}")
        say("mplay next t/3ghi")
        until(lambda: len(Oto.plays) >= 2)
        check(Oto.plays[-1][1] == {"room": "Living Room", "ids": ["3ghi"], "mode": "next", "shuffle": False}, f"a song, next: {Oto.plays[-1:]}")

        # 7. artists, an artist's albums, playlists, search
        say("ml 13 artists 0")
        until(lambda: re.search(r"^E 13$", ui(), re.M) is not None)
        ar = lst(13)
        check([(k, t, s) for k, u, t, s, i, d, f in ar] == [("r", "Massive Attack", "2 songs"), ("r", "Portishead", "2 songs")], f"artists: {ar}")
        say(f"ml 14 artist_albums 0 {ar[1][1]}")
        until(lambda: re.search(r"^E 14$", ui(), re.M) is not None)
        check([t for k, u, t, s, i, d, f in lst(14)] == ["Dummy"], f"an artist's albums: {lst(14)}")
        say("ml 15 playlists 0")
        until(lambda: re.search(r"^E 15$", ui(), re.M) is not None)
        pl = lst(15)
        check(pl and pl[0][:4] == ("p", "p/a1b2c3d4e5f6", "Late night", "2 songs"), f"playlists: {pl}")
        say(f"ml 16 playlist_tracks 0 {pl[0][1]}")
        until(lambda: re.search(r"^E 16$", ui(), re.M) is not None)
        check([t for k, u, t, s, i, d, f in lst(16)] == ["Roads", "Teardrop"], f"a playlist's songs: {lst(16)}")
        n = len(Oto.plays); say(f"mplay add {pl[0][1]}")
        until(lambda: len(Oto.plays) > n)
        check(Oto.plays[-1][0] == "playlist" and Oto.plays[-1][1] == {"do": "play", "id": "a1b2c3d4e5f6", "room": "Living Room", "mode": "add", "shuffle": False}
              and Oto.plays[-1][2].get("profile") == "f3bandit", f"a playlist added to the queue: {Oto.plays[-1:]}")
        say("ml 17 search 0 portis head")
        until(lambda: re.search(r"^E 17$", ui(), re.M) is not None)
        se = lst(17)
        check([(k, t) for k, u, t, s, i, d, f in se] == [("r", "Portishead"), ("a", "Dummy"), ("t", "Roads")] and se[2][1] == "t/3ghi", f"search: {se}")
        check(any("/api/search?q=portis%20head&profile=f3bandit" in a for a in Oto.asked), "the words asked, with the profile")
        say("ml 18 album_tracks 0 a/a00000000")
        until(lambda: re.search(r"^E 18 ", ui(), re.M) is not None)
        check(re.search(r"^E 18 that album is no longer listed", ui(), re.M) is not None, "an album it does not know: said, not a wrong one")

        # 8. the queue
        say("ml 19 queue 0")
        until(lambda: re.search(r"^E 19$", ui(), re.M) is not None)
        qu = lst(19)
        check([(k, u, t, f) for k, u, t, s, i, d, f in qu] == [("q", "q/1", "Angel", "c"), ("q", "q/2", "Teardrop", ""), ("q", "q/3", "Roads", "")]
              and qu[0][4] and not qu[1][4], f"the queue, the one playing (song 1 since step 4) marked, the speaker's picture where it has one: {qu}")
        n = len(Oto.controls); say("mq index q/2", "mq delete q/3", "mq clear", "mq shuffle 0")
        until(lambda: len(Oto.controls) >= n + 4)
        check([(x["action"], x["value"], x["shuffle"]) for x in Oto.controls[n:n + 4]] == [("track", 2, ""), ("remove", 3, ""), ("clear", 0, ""), ("mode", 0, "off")],
              f"play from there, remove, clear, shuffle off: {Oto.controls[n:n + 4]}")

        # 9. pictures
        key = al[0][4]; say(f"img {key} 160")
        until(lambda: f"img {key} {len(ART)} 160\n".encode() in raw())
        check(f"img {key} {len(ART)} 160\n".encode() in raw() and any(a == "/art/1abc" for a in Oto.asked), "an album's picture from Otogakure's /art/")
        say("img o12345678 80")
        until(lambda: b"img o12345678 0 80\n" in raw())
        check(b"img o12345678 0 80\n" in raw(), "a picture it does not know: none")

        # 10. another profile
        page.set(otogakure_profile="Mom")
        check(settings(page)["otogakure_profile"]["value"] == 1 and "profile=Mom" in open(os.path.join(state, "otogakure")).read(), "the profile set, and kept")
        say("ml 20 albums 0")
        until(lambda: re.search(r"^E 20$", ui(), re.M) is not None)
        check(any("/api/albums?profile=Mom" in a for a in Oto.asked) and re.search(r"^L 20 0 0$", ui(), re.M) is not None, "the library is that profile's (none here)")

        # 11. the setting kept by its value; a wrong token
        cfg = open(os.path.join(state, "config")).read() if os.path.exists(os.path.join(state, "config")) else ""
        kept = open(os.path.join(state, "music_player")).read().strip()
        check(kept == "otogakure:Living Room", f"the music player kept by its value: {kept!r}")
        connect(page, f"http://127.0.0.1:{OTO}", "wrong_token")
        until(lambda: page.state()["otogakure"]["state"] == "auth", 15)
        check(page.state()["otogakure"]["state"] == "auth", f"a wrong token: said so {page.state()['otogakure']}")
        connect(page, "-", "-")
        st = page.state()["otogakure"]
        check(st["url"] == "" and st["token"] is False and "otogakure_profile" not in settings(page), f"disconnected: no address, no token {st}")
        page.set(music_player="music_assistant")
        until(lambda: re.findall(r"^msrc (-?1)\t", ui(), re.M)[-1:] == ["-1"])
        check(re.findall(r"^msrc (-?1)\t", ui(), re.M)[-1:] == ["-1"], "back to Music Assistant")
    finally:
        p.terminate()
        try: p.wait(5)
        except subprocess.TimeoutExpired: p.kill()
        subprocess.run(["pkill", "-f", f"fake_otogakure.py --ui {state}"])
        srv.shutdown()
    print("\n".join(l for l in errlog if "otogakure" in l or "music" in l)[-1500:])
    print("PASS" if not fails else f"FAILED: {len(fails)}")
    sys.exit(1 if fails else 0)


main()
