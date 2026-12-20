"""A6 - Telemetrie falsifiee incoherente (fiche, section 7.6 ; lot 6, etape 6.7).
Reseau du projet uniquement.

Un appareil compromis (certificat conv01 vole) publie des mesures physiquement impossibles.
mTLS, ACL et HMAC laissent passer : l'identite est valide et le sujet autorise. Seule la
coherence physique (vitesse <-> commande <-> courant) verifiee par l'IDS peut le voir.

Usage : pc\\.venv\\Scripts\\python.exe pc\\attacks\\a6_fake_telemetry.py
"""
import json
import time

from common import DEV, PKI, Report, client, connect

CASES = [
    ("a", "250 tr/min, 0 mA, commande nulle", dict(speed_rpm=250, duty=0, current_ma=0, state="NORMAL")),
    ("b", "commande 90 %, ni vitesse ni courant", dict(speed_rpm=0, duty=0.9, current_ma=0, state="NORMAL")),
]
r = Report("A6", "A6 - Telemetrie falsifiee : mesures impossibles avec le certificat de conv01")
alerts = []
w = client("nodered")
w.on_message = lambda _c, _u, m: alerts.append((time.time(), json.loads(m.payload)))
w.subscribe("ids/alert", 1)
c, detail = connect("a6-appareil-compromis", PKI / f"{DEV}.crt", PKI / f"{DEV}.key")
if c is None:
    raise SystemExit(detail)
time.sleep(1)
for i, (tag, what, vals) in enumerate(CASES):
    if i:
        print("attente de 65 s : l'IDS ne repete une alerte qu'une fois par minute")
        time.sleep(65)
    alerts.clear()
    t0 = time.time()
    hit = None
    while time.time() - t0 < 30 and hit is None:
        p = {"ts": int(time.time() * 1000), "setpoint_rpm": 180, "bus_v": 4.7, "temp_c": 20.0,
             "fan": False, "sensor_err": 0, **vals}
        c.publish(f"usine/{DEV}/telemetry", json.dumps(p), qos=0)
        time.sleep(1)
        hit = next((x for x in alerts if x[1]["type"] == "incoherent" and x[1]["client"] == DEV), None)
    r.result(f"A6 {tag}", what, "alerte « incoherent » en moins de 30 s",
             f"{hit[0] - t0:.1f} s : {hit[1]['detail']}" if hit else "aucune alerte", hit is not None)
c.loop_stop(); c.disconnect(); w.loop_stop(); w.disconnect()
raise SystemExit(0 if r.close() else 1)
