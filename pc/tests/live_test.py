"""Compte en direct les reponses de l'IA (tests T5.5, T5.9, T5.10).

Usage, en parallele de collect.py ou seul :
    pc\\.venv\\Scripts\\python pc\\tests\\live_test.py --label balourd --seconds 60

S'abonne a usine/conv01/health et /telemetry avec le certificat ids. Ne compte que les
messages valides (machine lancee) recus a consigne stable depuis --settle secondes. Chaque
message est ajoute a docs/mesures/<fichier>.csv avec la vraie classe (--label), puis le
resultat est affiche par vitesse. Un message par seconde = une fenetre du modele sur deux.
"""
import argparse
import collections
import csv
import json
import pathlib
import ssl
import time

import paho.mqtt.client as mqtt

ROOT = pathlib.Path(__file__).resolve().parents[2]
PKI = ROOT / "pc" / "pki"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawTextHelpFormatter)
    ap.add_argument("--label", required=True, choices=("normal", "balourd", "surcharge"))
    ap.add_argument("--seconds", type=float, default=60)
    ap.add_argument("--settle", type=float, default=10)
    ap.add_argument("--session", default="live", help="nom du fichier dans docs/mesures")
    args = ap.parse_args()

    tele = {"setpoint_rpm": None, "state": None}
    since = [time.monotonic()]
    rows = []

    def on_connect(c, *_):
        c.subscribe([("usine/conv01/health", 0), ("usine/conv01/telemetry", 0)])

    def on_message(_c, _u, m):
        p = json.loads(m.payload)
        if m.topic.endswith("telemetry"):
            if (p["setpoint_rpm"], p["state"]) != (tele["setpoint_rpm"], tele["state"]):
                since[0] = time.monotonic()
            tele.update(p)
            return
        if not p["valid"] or tele["setpoint_rpm"] is None:
            return
        if time.monotonic() - since[0] < args.settle:
            return
        rows.append([p["ts"], args.label, tele["setpoint_rpm"], tele["state"], p["class"],
                     p["hi"], *(p["p"][k] for k in ("balourd", "normal", "surcharge"))])

    c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)
    c.tls_set(str(PKI / "ca.crt"), str(PKI / "ids.crt"), str(PKI / "ids.key"),
              cert_reqs=ssl.CERT_REQUIRED)
    c.on_connect, c.on_message = on_connect, on_message
    c.connect("localhost", 8883)
    c.loop_start()
    try:
        time.sleep(args.seconds)
    except KeyboardInterrupt:
        pass
    c.loop_stop()
    c.disconnect()

    out = ROOT / "docs" / "mesures" / f"ia_{args.session}.csv"
    out.parent.mkdir(parents=True, exist_ok=True)
    new = not out.exists()
    with open(out, "a", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        if new:
            w.writerow(["ts", "vraie", "consigne", "etat", "predite", "indice",
                        "p_balourd", "p_normal", "p_surcharge"])
        w.writerows(rows)

    by = collections.defaultdict(collections.Counter)
    for r in rows:
        by[r[2]][r[4]] += 1
    for sp, n in sorted(by.items()):
        tot = sum(n.values())
        print(f"{args.label} a {sp:g} tr/min : {n[args.label]}/{tot} = "
              f"{100 * n[args.label] / tot:.0f} %  {dict(n)}")
    if not rows:
        print("aucun message valide recu")


if __name__ == "__main__":
    main()
