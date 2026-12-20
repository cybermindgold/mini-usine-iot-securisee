"""A4 - Inondation MQTT (fiche, section 7.6 ; lot 6, etape 6.7). Reseau du projet uniquement.

Un appareil au certificat VALIDE (conv02) publie 200 messages/s sur son propre sujet. mTLS et
ACL l'autorisent : seule la detection (pc/ids/ids.py, a lancer avant) peut le voir.
On verifie aussi que conv01 continue de publier pendant l'attaque (T6.4, partie reseau).

Usage : pc\\.venv\\Scripts\\python.exe pc\\attacks\\a4_flood.py [--seconds 60]
"""
import argparse
import json
import time

from common import DEV, PKI, Report, client, connect

ap = argparse.ArgumentParser()
ap.add_argument("--seconds", type=float, default=60)
ap.add_argument("--rate", type=float, default=200)
args = ap.parse_args()

r = Report("A4", f"A4 - Inondation : conv02 publie {args.rate:g} messages/s pendant {args.seconds:g} s")
seen, tele = {}, []
w = client("nodered")


def on_message(_c, _u, m):
    now = time.time()
    if m.topic == "ids/alert":
        a = json.loads(m.payload)
        if a["client"] == "conv02":
            seen.setdefault(a["type"], (now, a["detail"]))
    else:
        tele.append((now, json.loads(m.payload)))


w.on_message = on_message
w.subscribe("ids/alert", 1)
w.subscribe(f"usine/{DEV}/telemetry", 0)
time.sleep(5)
tele.clear()

c, detail = connect("conv02", PKI / "conv02.crt", PKI / "conv02.key")
if c is None:
    raise SystemExit(f"conv02 refuse : {detail} (certificat cree ? make-pki.ps1 -ClientsOnly -Clients conv02)")
t0 = time.time()
sent = 0
while time.time() - t0 < args.seconds:
    due = int((time.time() - t0) * args.rate)
    while sent < due:
        c.publish("usine/conv02/telemetry", json.dumps(
            {"ts": int(time.time() * 1000), "speed_rpm": 180.0, "setpoint_rpm": 180, "duty": 0.87,
             "current_ma": 95.0, "bus_v": 4.7, "temp_c": 20.0, "fan": False, "state": "NORMAL",
             "sensor_err": 0}), qos=0)
        sent += 1
    time.sleep(0.005)
t1 = time.time()
time.sleep(3)
during = [t for t, _ in tele if t0 <= t <= t1]
gap = max((b - a for a, b in zip(during, during[1:])), default=99)
r.log(f"{sent} messages envoyes en {t1 - t0:.1f} s ({sent / (t1 - t0):.0f}/s)\n")
for kind, limit, test in (("flood", 20, "T6.3"), ("unknown_client", 20, "T6.7")):
    d = seen[kind][0] - t0 if kind in seen else None
    r.result(test, f"detection « {kind} » par l'IDS", f"alerte en moins de {limit} s",
             f"{d:.1f} s : {seen[kind][1]}" if d is not None else "aucune alerte",
             d is not None and d < limit)
r.result("T6.4", "conv01 n'est pas gene pendant l'attaque", "une mesure par seconde, aucun trou > 3 s",
         f"{len(during)} mesures en {t1 - t0:.0f} s, plus grand ecart {gap:.1f} s",
         len(during) >= 0.9 * (t1 - t0) and gap < 3)
c.loop_stop(); c.disconnect(); w.loop_stop(); w.disconnect()
raise SystemExit(0 if r.close() else 1)
