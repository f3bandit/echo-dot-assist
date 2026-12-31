#!/usr/bin/env python3
"""The screen's Home Assistant link (ha_link.h: Rinnegan's dashboard), against build/hassmic-host-screen with a
stand-in UI (as tests/fake_screen.py) and Home Assistant's side of the ESPHome API through aioesphomeapi on the keyed
link (the Echo has a device key, as every installed one):
  - the UI's "hw" list is subscribed on the keyed link, state and attributes apart, each pair once
  - Home Assistant's answers reach the UI as "hs <entity>\\t<attribute>\\t<value>", changes too; nothing that was not
    asked for
  - a UI started again (it sends its list again) gets the values hassmic already has at once
  - a link that comes again is subscribed to everything anew
  - "hc" becomes a HomeassistantActionRequest with its data; refused where the device may not run actions (Home
    Assistant drops it), and the Echo says so in its log when no link takes actions
"""
import asyncio, base64, os, re, subprocess, sys, tempfile, threading, time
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

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PORT, WEB = 16981, 16982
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


class HA:
    """Home Assistant's esphome manager, as far as this needs: the subscriptions the Echo asks for, its actions (run only
    with the device's "perform actions" option ticked)"""
    def __init__(self, key):
        self.key, self.subs, self.calls, self.allowed = key, [], [], True

    async def connect(self):
        self.cli = APIClient("127.0.0.1", PORT, None, noise_psk=self.key)
        await self.cli.connect(login=True)
        self.entities, _ = await self.cli.list_entities_services()
        self.states = {}
        self.cli.subscribe_states(lambda s: self.states.__setitem__(s.key, s))
        def action(c):
            if self.allowed and not c.is_event: self.calls.append((c.service, dict(c.data)))
        self.cli.subscribe_home_assistant_states_and_services(
            on_state=lambda s: None, on_service_call=action,
            on_state_sub=lambda e, a: self.subs.append((e, a or "")), on_state_request=lambda e, a: None)
        await asyncio.wait_for(self.cli.device_info(), 5)

    def send(self, e, a, v): self.cli.send_home_assistant_state(e, a, v)


async def main():
    state = tempfile.mkdtemp()
    key = base64.b64encode(os.urandom(32)).decode()
    with open(os.path.join(state, "api_key"), "w") as f: f.write(key + "\n")
    log, fifo = os.path.join(state, "ui.log"), os.path.join(state, "ui.fifo")
    os.mkfifo(fifo)
    runner = os.path.join(state, "ui.sh")
    open(runner, "w").write(f"#!/bin/sh\nexec {sys.executable} {os.path.abspath(__file__)} --ui {state}\n"); os.chmod(runner, 0o755)
    open(os.path.join(state, "adopted"), "w").close()
    dash = os.path.join(state, "dash.conf")                     # the dashboard's timers: hatimers.c follows them
    with open(dash, "w") as f: f.write("view\ttimers\tTimers\ttimer\ncard\ttiles\tTimers\nitem\tCoffee\ttimer.coffee_timer\nitem\tDinner\ttimer.dinner_timer\n")
    env = dict(os.environ, HASSMIC_STATE=state, HASSMIC_SETTINGS=os.path.join(state, "settings"), HASSMIC_SCREEN=runner, HMUI_DASH=dash,
               FAKE_UI_LOG=log, FAKE_UI_FIFO=fifo, HASSMIC_MDNS_FILE=os.path.join(state, "none"),
               HASSMIC_CAP=f"{ROOT}/testdata/alexa_espeak.raw", HASSMIC_PLAY=os.path.join(state, "play.raw"))
    env.pop("HASSMIC_TRUST_LAN", None)                         # (Trusted network as out of the box: the page's editor, 5c)
    errlog = []
    p = subprocess.Popen([f"{ROOT}/build/hassmic-host-screen", "-P", "esphome", "-p", str(PORT), "-L", "-W", str(WEB), "-z", "0", "-o", "0", "-a", "0"],
                         env=env, stderr=subprocess.PIPE, text=True, errors="replace")
    threading.Thread(target=lambda: [errlog.append(l.rstrip()) for l in p.stderr], daemon=True).start()
    def ui(): return open(log, errors="replace").read() if os.path.exists(log) else ""
    def say(*ls):
        with open(fifo, "w") as f: f.write("".join(l + "\n" for l in ls))
    def hs(): return re.findall(r"^hs (\S+)\t(\S*)\t(.*)$", ui(), re.M)
    try:
        await until(lambda: "#start" in ui(), 10)
        ha = HA(key)
        for _ in range(50):
            try: await ha.connect(); break
            except Exception: await asyncio.sleep(0.2)
        check("#start" in ui(), "the stand-in UI runs")

        # 1. the list, subscribed once a pair
        say("hw switch.kitchen_light timer.coffee_timer timer.coffee_timer:finishes_at timer.coffee_timer:duration sensor.air_gradient_co2 sensor.air_gradient_co2:unit_of_measurement")
        want = {("switch.kitchen_light", ""), ("timer.coffee_timer", ""), ("timer.coffee_timer", "finishes_at"), ("timer.coffee_timer", "duration"),
                ("sensor.air_gradient_co2", ""), ("sensor.air_gradient_co2", "unit_of_measurement")}
        ok = await until(lambda: set(ha.subs) >= want)          # (the dashboard's timers, hatimers.c, may come first)
        check(ok and set(ha.subs) >= want, f"the UI's list subscribed, state and attributes apart ({len(ha.subs)} asked)")
        say("hw switch.kitchen_light switch.desk_light")       # one known, one new
        await until(lambda: ("switch.desk_light", "") in ha.subs)
        await asyncio.sleep(0.5)
        dup = [s for s in set(ha.subs) if ha.subs.count(s) > 1 and s[0] != "zone.home"]
        check(("switch.desk_light", "") in ha.subs and not dup, "a second list asks only for what is new")
        check(("zone.home", "latitude") in ha.subs and ("zone.home", "longitude") in ha.subs, "zone.home still asked for, as before")

        # 2. values relayed, changes too, nothing unasked
        ha.send("switch.kitchen_light", "", "on"); ha.send("sensor.air_gradient_co2", "", "612")
        ha.send("sensor.air_gradient_co2", "unit_of_measurement", "ppm"); ha.send("light.not_asked", "", "on")
        await until(lambda: len(hs()) >= 3)
        got = hs()
        check(("switch.kitchen_light", "", "on") in got and ("sensor.air_gradient_co2", "", "612") in got
              and ("sensor.air_gradient_co2", "unit_of_measurement", "ppm") in got, "values reach the UI as hs lines")
        ha.send("switch.kitchen_light", "", "off")
        await until(lambda: ("switch.kitchen_light", "", "off") in hs())
        check(("switch.kitchen_light", "", "off") in hs(), "a change reaches the UI")
        check(not any(e == "light.not_asked" for e, _, _ in hs()), "nothing that was not asked for")
        ha.send("sensor.air_gradient_co2", "", "6\n12\tx")
        await until(lambda: ("sensor.air_gradient_co2", "", "6 12 x") in hs())
        check(("sensor.air_gradient_co2", "", "6 12 x") in hs(), "a value with a newline or a tab stays one line")

        # 3. the list again (a UI started anew): what hassmic has, at once
        n0 = len(hs())
        say("hw switch.kitchen_light sensor.air_gradient_co2:unit_of_measurement")
        await until(lambda: len(hs()) >= n0 + 2)
        tail = hs()[n0:]
        check(("switch.kitchen_light", "", "off") in tail and ("sensor.air_gradient_co2", "unit_of_measurement", "ppm") in tail,
              "the list again: the values hassmic has, sent at once")

        # 3b. the whole list again ("hw0" .. "hw."): what it no longer names is let go, asked for again once it is back
        say("hw0", "hw switch.kitchen_light", "hw.")
        ok = await until(lambda: any("no longer watched" in l for l in errlog))
        check(ok, "the dashboard's list again, shorter: what it dropped is let go")
        n1 = len(hs())
        ha.send("switch.desk_light", "", "on"); ha.send("switch.kitchen_light", "", "on")
        await until(lambda: ("switch.kitchen_light", "", "on") in hs()[n1:])
        await asyncio.sleep(0.3)
        check(("switch.kitchen_light", "", "on") in hs()[n1:] and not any(e == "switch.desk_light" for e, _, _ in hs()[n1:]),
              "a value let go no longer reaches the UI, one kept does")
        k = ha.subs.count(("sensor.air_gradient_co2", ""))
        say("hw0", "hw switch.kitchen_light sensor.air_gradient_co2 sensor.air_gradient_co2:unit_of_measurement", "hw.")
        await until(lambda: ha.subs.count(("sensor.air_gradient_co2", "")) > k)
        check(ha.subs.count(("sensor.air_gradient_co2", "")) > k, "back on the list: asked for again")

        # 4. actions
        say("hc homeassistant.toggle\tentity_id=switch.kitchen_light")
        say("hc timer.start\tentity_id=timer.coffee_timer\tduration=0:10:00")
        await until(lambda: len(ha.calls) >= 2)
        check(("homeassistant.toggle", {"entity_id": "switch.kitchen_light"}) in ha.calls, "a tap's toggle reaches Home Assistant")
        check(("timer.start", {"entity_id": "timer.coffee_timer", "duration": "0:10:00"}) in ha.calls, "an action with data")
        ha.allowed = False
        say("hc button.press\tentity_id=button.shit_and_spin_reset")
        await asyncio.sleep(1)
        check(len(ha.calls) == 2, "not run where the device may not perform actions (HA drops it)")

        # 5. the face for requests (settings.c screen_face): a switch in Home Assistant, told to the UI as "fa"
        ha.allowed = True
        face = next((x for x in ha.entities if x.object_id == "face_for_requests"), None)
        check(face is not None and int(face.entity_category) == 1, "the Face for requests switch is listed, as a config entity")
        if face is not None:
            await until(lambda: face.key in ha.states)
            check(face.key in ha.states and ha.states[face.key].state is True, "the face is on by default")
            check(re.search(r"^fa 1$", ui(), re.M) is not None, "the UI is told the face is on")
            ha.cli.switch_command(face.key, False)
            await until(lambda: re.search(r"^fa 0$", ui(), re.M) is not None and ha.states[face.key].state is False)
            check(re.search(r"^fa 0$", ui(), re.M) is not None, "switched off in Home Assistant: the UI is told")
            check(ha.states[face.key].state is False, "Home Assistant's switch shows it off")
            sett = open(os.path.join(state, "config"), errors="replace").read() if os.path.exists(os.path.join(state, "config")) else ""
            check(re.search(r"^screen_face=off$", sett, re.M) is not None, "kept in the settings file")
            n = len(re.findall(r"^fa 1$", ui(), re.M))
            ha.cli.switch_command(face.key, True)
            await until(lambda: len(re.findall(r"^fa 1$", ui(), re.M)) > n)
            check(len(re.findall(r"^fa 1$", ui(), re.M)) > n, "on again: the UI is told")

        # 5b. the dashboard's Home Assistant timers in Next timer (hatimers.c): Home Assistant tells an Echo only of its own
        #     voice timers, so a timer started from the dashboard showed nowhere
        await until(lambda: ("timer.dinner_timer", "finishes_at") in ha.subs)
        check(("timer.dinner_timer", "") in ha.subs and ("timer.dinner_timer", "finishes_at") in ha.subs and ("timer.dinner_timer", "duration") in ha.subs,
              "the dashboard's timers are watched, without the UI asking")
        ent = {x.object_id: x for x in ha.entities}
        nt, nn, nl = ent.get("next_timer"), ent.get("next_timer_name"), ent.get("next_timer_length")
        def st(x): return ha.states.get(x.key) if x else None
        await until(lambda: st(nn) is not None and st(nn).state == "none")
        check(st(nn) is not None and st(nn).state == "none" and st(nl).state == 0 and st(nt).missing_state, "none running: none, 0, the time unknown")
        def iso(secs): return time.strftime("%Y-%m-%dT%H:%M:%S+00:00", time.gmtime(time.time() + secs))
        ha.send("timer.dinner_timer", "duration", "0:10:00"); ha.send("timer.dinner_timer", "finishes_at", iso(600)); ha.send("timer.dinner_timer", "", "active")
        await until(lambda: st(nn).state == "Dinner")
        check(st(nn).state == "Dinner" and st(nl).state == 600 and not st(nt).missing_state, f"a dashboard timer running: its name, its length, its end {st(nn).state} {st(nl).state} {st(nt).state}")
        ha.send("timer.coffee_timer", "duration", "0:06:00"); ha.send("timer.coffee_timer", "finishes_at", iso(300)); ha.send("timer.coffee_timer", "", "active")
        await until(lambda: st(nn).state == "Coffee")
        check(st(nn).state == "Coffee" and st(nl).state == 360, f"another that ends sooner: that one {st(nn).state} {st(nl).state}")
        ha.send("timer.coffee_timer", "", "idle")
        await until(lambda: st(nn).state == "Dinner")
        check(st(nn).state == "Dinner", "it is cancelled: the next one again")
        ha.send("timer.dinner_timer", "", "paused")
        await until(lambda: st(nn).state == "none")
        check(st(nn).state == "none" and st(nl).state == 0 and st(nt).missing_state, "paused, as a voice timer paused: none running")

        # 5c. the page's dashboard editor (web.c /api/dash): read, refused when wrong, written whole, read again at once
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        from webclient import Browser
        b = Browser(WEB)
        check(b.login("dash editor") == "approved", "a browser on the Echo's network is let in (Trusted network)")
        st_, _, got = b.call("GET", "/api/dash")
        check(st_ == 200 and got == open(dash, "rb").read(), "GET /api/dash: dash.conf as it is")
        was = open(dash, "rb").read()
        st_, _, err = b.call("POST", "/api/dash", b"view\tx\tX\tfan\nbogus\tline\n")
        check(st_ == 400 and b"line 2" in err and open(dash, "rb").read() == was, f"a line dash.conf has not: refused, the file as it was ({err!r})")
        st_, _, err = b.call("POST", "/api/dash", b"".join(b"view\tv%d\tV\tfan\n" % i for i in range(13)))
        check(st_ == 400 and b"12 pages" in err, "more than 12 pages: refused")
        new = was + b"item\tWasher\ttimer.washer_timer\n"
        n0 = ui().count("\ndr\n")
        st_, _, ok = b.call("POST", "/api/dash", new)
        check(st_ == 200 and open(dash, "rb").read() == new and open(dash + ".bak", "rb").read() == was,
              "a good one: written, the old one kept as dash.conf.bak")
        await until(lambda: ui().count("\ndr\n") > n0)
        check(ui().count("\ndr\n") > n0, "the screen is told to read its dashboard again (dr)")
        await until(lambda: ("timer.washer_timer", "finishes_at") in ha.subs)
        check(("timer.washer_timer", "finishes_at") in ha.subs, "a timer added on the page is followed for Next timer at once")
        st_, _, _ = b.call("POST", "/api/dash", was)
        check(st_ == 200 and open(dash, "rb").read() == was, "and back as it was")

        # 6. the link again: everything subscribed anew
        await ha.cli.disconnect(); await asyncio.sleep(0.5)
        ha2 = HA(key); await ha2.connect()
        await until(lambda: len(ha2.subs) >= 8)
        check({s for s in ha2.subs if s[0] != "zone.home"} >= want and ("switch.desk_light", "") not in ha2.subs, "a new link: every watch subscribed again, none of those let go")
        await ha2.cli.disconnect(); await asyncio.sleep(0.5)
        say("hc homeassistant.toggle\tentity_id=switch.kitchen_light")
        await until(lambda: any("not run: no keyed link takes actions" in l for l in errlog), 3)
        check(any("not run: no keyed link takes actions" in l for l in errlog), "no link: the Echo says the action was not run")
    finally:
        p.terminate()
        try: p.wait(5)
        except subprocess.TimeoutExpired: p.kill()
        subprocess.run(["pkill", "-f", f"fake_ha_dashboard.py --ui {state}"])
    print("\n".join(l for l in errlog if "screen:" in l)[-1500:])
    print("PASS" if not fails else f"FAILED: {len(fails)}")
    sys.exit(1 if fails else 0)


asyncio.run(main())
