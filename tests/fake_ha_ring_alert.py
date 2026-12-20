#!/usr/bin/env python3
"""The ring's alerts (ringalert.c) against build/hassmic-host, as Home Assistant: the actions ring_alert, ring_timer and
ring_timers_clear and the "Ring alert" sensor; a yellow spin for a problem, the timer's yellow countdown over it (an LED
less as it runs down, held while paused), the yellow back when the timer runs out, a red spin over both, Home
Assistant's own light under all of them and back after, the Echo's own (the wake word) over all of them."""
import asyncio, os, re, signal, subprocess, sys, tempfile
from aioesphomeapi import APIClient, LightInfo, TextSensorInfo, TextSensorState, VoiceAssistantEventType as Ev
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from fake_ha_ring import stock, check, until, HOST          # noqa: E402

PORT = 16987
YELLOW, RED, TIMER = "hassmic_spin_03f0", "hassmic_spin_00f0", "03f0"   # the timer: yellow LEDs, solid


async def main():
    tmp = tempfile.mkdtemp(); etc = os.path.join(tmp, "etc"); state = os.path.join(tmp, "state"); os.makedirs(state)
    stock(etc)
    leds, beam = os.path.join(tmp, "ledctrl.log"), os.path.join(tmp, "beam")
    env = dict(os.environ, HASSMIC_LED_ROOT=etc, HASSMIC_FAKE_LED=leds, HASSMIC_FAKE_BEAM=beam, HASSMIC_STATE=state,
               HASSMIC_CAP=f"{os.path.dirname(HOST)}/../testdata/alexa_espeak.raw", HASSMIC_PLAY=os.path.join(tmp, "play.raw"),
               HASSMIC_MDNS_FILE=os.path.join(tmp, "mdns"), HASSMIC_FAKE_ADDRS=os.path.join(tmp, "addrs"),
               HASSMIC_ARB_ADDR="127.255.255.255", HASSMIC_MODELS=os.path.join(tmp, "models"))
    with open(env["HASSMIC_FAKE_ADDRS"], "w") as f: f.write("127.0.0.1\n")
    with open(os.path.join(state, "adopted"), "w") as f: f.write("ha\n")
    with open(beam, "w") as f: f.write("3\n")
    open(env["HASSMIC_PLAY"], "wb").close()
    d = os.path.join(etc, "led-resources")                 # the set installed, as root's main.sh leds() does it
    out = os.path.join(tmp, "out"); os.makedirs(out)
    subprocess.run([HOST, "-G", out], env=env, check=True, capture_output=True)
    import shutil
    shutil.copy(os.path.join(d, "layer_config_common.json"), os.path.join(etc, "layer_config_common.json.pre-hassmic"))
    for n in os.listdir(out):
        if n != "digest": shutil.copy(os.path.join(out, n), os.path.join(d, n))
    shutil.copy(os.path.join(out, "digest"), os.path.join(etc, "hassmic-leds.digest"))
    open(leds, "w").close()
    proc = subprocess.Popen([HOST, "-P", "esphome", "-p", str(PORT), "-n", "Echo Dot", "-W", "0", "-a", "0", "-z", "0", "-o", "0"], env=env)

    def log(): return [l.split() for l in open(leds).read().splitlines()]

    def shown():
        """What of ours is on the ring now, from ledctrl's calls: the whole ring's pattern and the LEDs lit one by one"""
        on = set()
        for op, n in log():
            if not n.startswith("hassmic_") or re.match(r"hassmic_(listen|hold|end)_", n): continue
            (on.add if op == "-s" else on.discard)(n)
        return on

    def timer_leds(): return sorted(int(m.group(1)) for n in shown() if (m := re.fullmatch(rf"hassmic_led_(\d+)_{TIMER}", n)))

    try:
        c = None
        for _ in range(100):
            try: c = APIClient("127.0.0.1", PORT, None); await c.connect(login=True); break
            except Exception: await asyncio.sleep(0.1)
        ents, services = await c.list_entities_services()
        svc = {s.name: s for s in services}
        ra = next((e for e in ents if isinstance(e, TextSensorInfo) and e.object_id == "ring_alert"), None)
        li = next((e for e in ents if isinstance(e, LightInfo)), None)
        check(ra is not None and {"ring_alert", "ring_timer", "ring_timers_clear"} <= set(svc)
              and [a.name for a in svc["ring_timer"].args] == ["name", "remaining", "length", "paused"],
              f"the actions and the \"Ring alert\" sensor are offered ({sorted(svc)})")
        states = []; c.subscribe_states(states.append)
        text = lambda: ([s.state for s in states if isinstance(s, TextSensorState) and s.key == ra.key] or [None])[-1]
        await until(lambda: text() == "none")
        check(text() == "none", f"nothing at the start ({text()})")

        # Home Assistant's own light first: the alerts go over it and give it back
        c.light_command(li.key, state=True, rgb=(0.0, 1.0, 0.0), brightness=1.0, effect="None")
        await until(lambda: "hassmic_solid_08f0" in shown())
        check(shown() == {"hassmic_solid_08f0"}, f"Home Assistant's green light on ({shown()})")

        await c.execute_service(svc["ring_alert"], {"level": "problem"})
        await until(lambda: shown() == {YELLOW} and text() == "problem")
        check(shown() == {YELLOW} and text() == "problem", f"problem: a yellow spin over the light ({shown()}, {text()})")

        await c.execute_service(svc["ring_timer"], {"name": "coffee", "remaining": 4, "length": 12, "paused": 0})
        await until(lambda: len(timer_leds()) == 4 and text() == "timer coffee")
        check(len(timer_leds()) == 4 and YELLOW not in shown() and text() == "timer coffee",
              f"a timer over the problem: 4 s of 12 is 4 yellow LEDs, the yellow spin gone ({timer_leds()}, {text()})")
        await until(lambda: len(timer_leds()) == 3, 3)
        check(len(timer_leds()) == 3, f"an LED less as it runs down ({timer_leds()})")

        await c.execute_service(svc["ring_timer"], {"name": "coffee", "remaining": 2, "length": 12, "paused": 1})
        await until(lambda: len(timer_leds()) == 2 and text() == "timer coffee paused")
        await asyncio.sleep(1.5)
        check(len(timer_leds()) == 2 and text() == "timer coffee paused", f"paused: held at 2 LEDs ({timer_leds()}, {text()})")

        await c.execute_service(svc["ring_alert"], {"level": "emergency"})
        await until(lambda: shown() == {RED} and text() == "emergency")
        check(shown() == {RED} and text() == "emergency", f"an emergency over the timer: a red spin ({shown()})")
        await c.execute_service(svc["ring_alert"], {"level": "problem"})
        await until(lambda: len(timer_leds()) == 2 and RED not in shown())
        check(len(timer_leds()) == 2 and RED not in shown(), "the emergency over: the paused timer again")

        await c.execute_service(svc["ring_timer"], {"name": "coffee", "remaining": 2, "length": 12, "paused": 0})
        await until(lambda: shown() == {YELLOW} and text() == "problem", 4)
        check(shown() == {YELLOW} and text() == "problem", f"the timer ran out on the Echo: the yellow spin back by itself ({shown()}, {text()})")

        # The Echo's own over the alert: the wake word's ring, then the alert back
        async def nothing(*a): pass
        started = asyncio.Event()
        async def handle_start(*a): started.set(); return 0
        c.subscribe_voice_assistant(handle_start=handle_start, handle_stop=nothing, handle_audio=nothing)
        await asyncio.sleep(0.3)
        proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(started.wait(), 5)
        await until(lambda: ["-s", "hassmic_listen_3"] in log())
        check(YELLOW not in shown(), "the wake word: the alert steps aside for the listening ring")
        c.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
        c.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
        await until(lambda: YELLOW in shown(), 5)
        check(YELLOW in shown(), "the run over: the yellow spin back")

        await c.execute_service(svc["ring_timer"], {"name": "dinner", "remaining": 600, "length": 600, "paused": 0})
        await c.execute_service(svc["ring_timer"], {"name": "dryer", "remaining": 300, "length": 1200, "paused": 0})
        await until(lambda: text() == "timer dryer")
        check(text() == "timer dryer" and len(timer_leds()) == 3, f"two timers: the one that ends first, 300 of 1200 s ({text()}, {timer_leds()})")
        await c.execute_service(svc["ring_timers_clear"], {})
        await c.execute_service(svc["ring_alert"], {"level": "none"})
        await until(lambda: shown() == {"hassmic_solid_08f0"} and text() == "none")
        check(shown() == {"hassmic_solid_08f0"} and text() == "none", f"all clear: Home Assistant's green light back ({shown()})")
        await c.execute_service(svc["ring_alert"], {"level": "bogus"})
        await asyncio.sleep(0.5)
        check(text() == "none", "a level it does not know: nothing changes")
        await c.disconnect()
    finally:
        proc.terminate(); proc.wait()
    print("FAILED" if check.failed else "all good")
    sys.exit(1 if check.failed else 0)

if __name__ == "__main__":
    asyncio.run(main())
