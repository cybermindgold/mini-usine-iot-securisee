"""Complement du lot 6 (hors numerotation de la fiche) : connexions TLS refusees repetees.
Reseau du projet uniquement.

Ouvre des connexions avec un certificat « conv01 » signe par une fausse « Usine-CA » (A3 b).
Chacune est refusee par mTLS ; leur repetition doit alerter l'IDS (tls_fail, via le journal).

Usage : pc\\.venv\\Scripts\\python.exe pc\\attacks\\scan_tls.py
"""
import json
import tempfile
import time

from a3_spoof import make_rogue_cert
from common import Report, client, connect

N, SPAN = 50, 30
r = Report("scan_tls", f"Complement - {N} connexions avec un faux certificat en {SPAN} s")
alerts = []
w = client("nodered")
w.on_message = lambda _c, _u, m: alerts.append((time.time(), json.loads(m.payload)))
w.subscribe("ids/alert", 1)
time.sleep(1)
accepted = 0
with tempfile.TemporaryDirectory() as d:
    crt, key = make_rogue_cert(d)
    t0 = time.time()
    for i in range(N):
        c, _ = connect("conv01", crt, key)
        if c:
            accepted += 1
            c.disconnect()
        time.sleep(max(0, t0 + (i + 1) * SPAN / N - time.time()))
time.sleep(2)
hit = next((x for x in alerts if x[1]["type"] == "tls_fail"), None)
r.result("mTLS", "connexions avec le faux certificat", "0 acceptee", f"{accepted} acceptee(s) sur {N}", accepted == 0)
r.result("T6.5", "detection « tls_fail » par l'IDS", "alerte en moins de 30 s",
         f"{hit[0] - t0:.1f} s : {hit[1]['detail']}" if hit else "aucune alerte", hit is not None)
w.loop_stop(); w.disconnect()
raise SystemExit(0 if r.close() else 1)
