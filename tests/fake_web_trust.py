#!/usr/bin/env python3
"""Trusted network on by default (web.c web_trust_lan): an Echo out of the box lets a browser on its own network
straight into its settings page (Home Assistant's Visit link), no button; switched off, a new browser waits for the
button again; it is kept as set."""
import os, re, subprocess, sys, tempfile, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import webclient                                               # (sets HASSMIC_TRUST_LAN=0 for the other tests: undone here)
from webclient import Browser, wait_port

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WEB = 16981
fails = []


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond: fails.append(what)


def start(state):
    env = {k: v for k, v in os.environ.items() if k != "HASSMIC_TRUST_LAN"}
    env.update(HASSMIC_STATE=state, HASSMIC_MDNS_FILE=os.path.join(state, "none"), HASSMIC_CAP=f"{ROOT}/testdata/alexa_espeak.raw",
               HASSMIC_PLAY=os.path.join(state, "play.raw"), HASSMIC_LOG=os.path.join(state, "log"))
    p = subprocess.Popen([f"{ROOT}/build/hassmic-host", "-P", "wyoming", "-p", "16980", "-n", "Echo Trust", "-L", "-z", "0", "-o", "0",
                          "-a", "16982", "-W", str(WEB)], env=env, stderr=open(os.path.join(state, "err"), "w"))
    wait_port(WEB); time.sleep(0.3)
    return p


def stop(p):
    p.terminate()
    try: p.wait(5)
    except subprocess.TimeoutExpired: p.kill()


state = tempfile.mkdtemp()
p = start(state)
try:
    b = Browser(WEB)
    check(b.hello.get("trust_lan") is True, "out of the box: the hello says Trusted network is on")
    check(b.login("test browser") == "approved" and b.state() is not None, "a browser on the Echo's network goes straight in, no button")
    ps = {x["name"]: x for x in b.state()["settings"]}
    check(ps["web_trust_lan"]["value"] in (1, True), "the setting reads on")
    b.set(web_trust_lan="off")
    check(Browser(WEB).login("second") != "approved", "off: a new browser waits for the button again")
finally:
    stop(p)
cfg = open(os.path.join(state, "config")).read() if os.path.exists(os.path.join(state, "config")) else ""
check(re.search(r"^web_trust_lan=off$", cfg, re.M) is not None, "off is kept in the settings file")
p = start(state)
try:
    check(Browser(WEB).hello.get("trust_lan") is not True, "after a restart it stays off")
finally:
    stop(p)
print("PASS" if not fails else f"FAILED: {len(fails)}")
sys.exit(1 if fails else 0)
