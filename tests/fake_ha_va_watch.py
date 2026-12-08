#!/usr/bin/env python3
"""Home Assistant linked without its voice assistant (proto_esphome.c va_watch_thread), against build/hassmic-host: a
client subscribed to states and actions that never subscribes the voice assistant has its link closed after the wait
(HASSMIC_VA_WATCH_MS here, 30 s on an Echo), so that Home Assistant reconnects and sets its satellite up again; one that
subscribes is kept, and a client that is not Home Assistant (states only) is left alone."""
import asyncio, os, subprocess, sys, tempfile
from aioesphomeapi import APIClient
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from fake_ha_ring import check, HOST          # noqa: E402

PORT = 16988
WAIT_MS = 2000


async def connect():
    for _ in range(100):
        try:
            c = APIClient("127.0.0.1", PORT, None); await c.connect(login=True); return c
        except Exception:
            await asyncio.sleep(0.1)
    raise RuntimeError("no connection")


async def main():
    tmp = tempfile.mkdtemp(); state = os.path.join(tmp, "state"); os.makedirs(state)
    log = os.path.join(tmp, "hassmic.log")
    env = dict(os.environ, HASSMIC_STATE=state, HASSMIC_VA_WATCH_MS=str(WAIT_MS),
               HASSMIC_CAP=f"{os.path.dirname(HOST)}/../testdata/alexa_espeak.raw", HASSMIC_PLAY=os.path.join(tmp, "play.raw"),
               HASSMIC_MDNS_FILE=os.path.join(tmp, "mdns"), HASSMIC_FAKE_ADDRS=os.path.join(tmp, "addrs"),
               HASSMIC_ARB_ADDR="127.255.255.255", HASSMIC_MODELS=os.path.join(tmp, "models"))
    with open(env["HASSMIC_FAKE_ADDRS"], "w") as f: f.write("127.0.0.1\n")
    open(env["HASSMIC_PLAY"], "wb").close()
    proc = subprocess.Popen([HOST, "-P", "esphome", "-p", str(PORT), "-n", "Echo Dot", "-W", "0", "-a", "0", "-z", "0", "-o", "0"],
                            env=env, stderr=open(log, "w"))
    try:
        # Home Assistant that never subscribes its voice assistant: closed after the wait
        lost = asyncio.Event()
        ha = await connect()
        await ha.device_info_and_list_entities()
        ha.subscribe_states(lambda s: None)
        ha.subscribe_home_assistant_states_and_services(on_state=lambda s: None, on_service_call=lambda c: None,
                                                        on_state_sub=lambda *a: None, on_state_request=lambda *a: None)
        t0 = asyncio.get_running_loop().time()
        async def watch():
            while ha._connection is not None and ha._connection.is_connected:
                await asyncio.sleep(0.1)
            lost.set()
        w = asyncio.create_task(watch())
        try: await asyncio.wait_for(lost.wait(), WAIT_MS / 1000 + 4)
        except asyncio.TimeoutError: pass
        dt = asyncio.get_running_loop().time() - t0
        check(lost.is_set() and dt >= WAIT_MS / 1000 - 0.5, f"Home Assistant without its voice assistant: link closed after {dt:.1f} s")
        w.cancel()
        try: await ha.disconnect()
        except Exception: pass
        await asyncio.sleep(0.3)
        check("without subscribing it, closing its link" in open(log).read(), "the log says why")

        # Home Assistant that subscribes: kept (the gap after a close is four waits, past it here)
        await asyncio.sleep(WAIT_MS * 4 / 1000)
        ok = await connect()
        await ok.device_info_and_list_entities()
        ok.subscribe_states(lambda s: None)
        ok.subscribe_home_assistant_states_and_services(on_state=lambda s: None, on_service_call=lambda c: None,
                                                        on_state_sub=lambda *a: None, on_state_request=lambda *a: None)
        async def nothing(*a): pass
        ok.subscribe_voice_assistant(handle_start=nothing, handle_stop=nothing, handle_audio=nothing)
        # a debugging client beside it (states only): left alone as well
        dbg = await connect()
        dbg.subscribe_states(lambda s: None)
        await asyncio.sleep(WAIT_MS / 1000 * 2 + 2)
        check(ok._connection is not None and ok._connection.is_connected, "Home Assistant with its voice assistant: kept")
        check(dbg._connection is not None and dbg._connection.is_connected, "a client that is not Home Assistant: kept")
        await dbg.disconnect(); await ok.disconnect()
        await asyncio.sleep(0.5)
        trace = open(os.path.join(state, "api-trace.log")).read()
        print(trace)
        check(" 127.0.0.1 connected (plaintext)" in trace and "ms subscribe_states" in trace and "ms subscribe_actions" in trace,
              "the API trace: each connection, where from, and what came on it")
        check("closing: linked" in trace and "voice assistant never subscribed" in trace, "the API trace: the close and why")
        check("ms subscribe_voice_assistant" in trace and "voice assistant yes" in trace and "voice assistant no" in trace,
              "the API trace: how each ended (voice assistant subscribed or not)")
        check("ping" not in trace, "the API trace: no pings")
    finally:
        proc.terminate(); proc.wait()
    print("FAILED" if check.failed else "all good")
    sys.exit(1 if check.failed else 0)

if __name__ == "__main__":
    asyncio.run(main())
