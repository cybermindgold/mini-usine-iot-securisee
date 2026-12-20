"""Une seance complete pour une classe : enregistrement + reponses de l'IA a plusieurs vitesses.

Usage (moniteur ESP-IDF ferme, Node-RED et broker lances, batterie moteur reveillee) :
    pc\\.venv\\Scripts\\python pc\\tests\\seance.py --label balourd --session j2_pose3 --minutes 1

Pour chaque vitesse : STOP, START (remet l'indice de sante a 100), verification que la machine
est bien en NORMAL, puis collect.py (vibrations) et live_test.py (reponses de l'IA) en parallele.
Le STOP final est envoye dans tous les cas, meme apres une erreur ou Ctrl+C.
"""
import argparse
import json
import pathlib
import ssl
import subprocess
import sys
import time
import urllib.request

import paho.mqtt.client as mqtt
import serial

ROOT = pathlib.Path(__file__).resolve().parents[2]
PKI = ROOT / "pc" / "pki"
last = {}


def press(button):
    req = urllib.request.Request(f"http://localhost:1880/inject/{button}", data=b"", method="POST")
    urllib.request.urlopen(req, timeout=5).read()


def wait_state(wanted, timeout):
    """Attend un etat dans une telemetrie recue APRES l'appel."""
    last.clear()
    t0 = time.monotonic()
    while time.monotonic() - t0 < timeout:
        if last.get("state") == wanted:
            return True
        time.sleep(0.1)
    return False


def start_ok():
    """START puis 3 s de surveillance : la machine doit rester en NORMAL et le moteur etre
    alimente. Une batterie en veille ne donne l'alarme qu'apres 0,3 s : voir NORMAL une fois
    ne prouve rien (20 dec. : un essai enregistre moteur arrete). Ne pas attendre plus : avec un
    vrai defaut, l'IA passe en DEGRADE ~18 s apres START, sauf si le mode collecte est actif."""
    press("btn_stop")
    if not wait_state("ARRET", 8):
        return False
    time.sleep(1)
    last.clear()
    press("btn_start")
    t0 = time.monotonic()
    while time.monotonic() - t0 < 3:
        if last.get("state") == "ALARME":
            return False
        time.sleep(0.1)
    return last.get("state") == "NORMAL" and last.get("bus_v", 0) > 2.5


def wait_ack(timeout):
    """Attend l'acquittement au bouton de la machine (ALARME -> ARRET)."""
    t0 = time.monotonic()
    while last.get("state") != "ARRET":
        if time.monotonic() - t0 > timeout:
            return False
        time.sleep(0.1)
    return True


def stop_collect(port):
    """Le mode collecte reste actif sur la carte si collect.py est interrompu."""
    ser = serial.Serial()
    ser.port, ser.baudrate = port, 115200
    ser.dtr = ser.rts = False
    ser.open()
    ser.write(b"\ncollect 0\n")
    time.sleep(0.3)
    ser.close()


def on_message(_c, _u, m):
    p = json.loads(m.payload)
    if m.topic.endswith("/alarm"):
        print("  alarme :", p.get("type"), p.get("reason"), flush=True)
    else:
        last.update(p)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawTextHelpFormatter)
    ap.add_argument("--label", required=True, choices=("normal", "balourd", "surcharge"))
    ap.add_argument("--session", required=True, help="dossier dans pc/collect/data et nom du CSV")
    ap.add_argument("--minutes", type=float, default=3)
    ap.add_argument("--speeds", type=int, nargs="+", default=[180, 150, 120])
    ap.add_argument("--port", default="COM13")
    ap.add_argument("--note", default="")
    ap.add_argument("--attend", type=float, default=0, metavar="S",
                    help="si le depart echoue (batterie en veille), attend jusqu'a S secondes\n"
                         "l'acquittement au bouton de la machine, puis redemarre ~5 s apres :\n"
                         "reveiller la batterie, puis acquitter")
    args = ap.parse_args()

    c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)
    c.tls_set(str(PKI / "ca.crt"), str(PKI / "ids.crt"), str(PKI / "ids.key"),
              cert_reqs=ssl.CERT_REQUIRED)
    c.on_connect = lambda cl, *_: cl.subscribe([("usine/conv01/telemetry", 0),
                                                ("usine/conv01/alarm", 0)])
    c.on_message = on_message
    c.connect("localhost", 8883)
    c.loop_start()

    out = ROOT / "pc" / "collect" / "data" / args.session
    failed = False
    procs = []
    try:
        for rpm in args.speeds:
            print(f"=== {args.label} a {rpm} tr/min", flush=True)
            while not start_ok():
                print(f"depart rate : etat {last.get('state')}, {last.get('bus_v')} V", flush=True)
                if not args.attend or last.get("state") != "ALARME":
                    failed = True
                    break
                print("reveiller la batterie, puis acquitter sur la machine", flush=True)
                if not wait_ack(args.attend):
                    failed = True
                    break
                print("acquitte : depart dans ~5 s", flush=True)
                time.sleep(3)                        # + STOP et 1 s dans start_ok()
            if failed:
                break
            # 6 s de stabilisation, puis mode collecte (l'IA ne demande plus DEGRADE)
            procs = [subprocess.Popen([sys.executable, str(ROOT / "pc/collect/collect.py"),
                                       "--port", args.port, "--label", args.label,
                                       "--minutes", str(args.minutes), "--setpoint", str(rpm),
                                       "--settle", "6",
                                       "--out", str(out), "--note", args.note]),
                     subprocess.Popen([sys.executable, str(ROOT / "pc/tests/live_test.py"),
                                       "--label", args.label, "--session", args.session,
                                       "--seconds", str(args.minutes * 60 + 8)])]
            while any(p.poll() is None for p in procs):
                # Surveillance tant que collect.py tourne : apres lui, le mode collecte est coupe et
                # l'IA peut legitimement demander DEGRADE pendant les 2 dernieres secondes.
                # DEGRADE n'est pas un echec : en fin de collecte (collect.py a deja envoye
                # « collect 0 » mais ecrit encore son fichier), l'IA peut legitimement le demander.
                if procs[0].poll() is None and last.get("state") in ("ARRET", "ALARME"):
                    print(f"machine en {last.get('state')} pendant l'essai : abandon", flush=True)
                    failed = True
                    break
                time.sleep(0.2)
            if failed or any(p.returncode for p in procs):
                failed = True
                break
    finally:
        press("btn_stop")
        if any(p.poll() is None for p in procs):
            for p in procs:
                # /T : le python.exe d'un venv n'est qu'un lanceur, le vrai est son enfant
                subprocess.run(["taskkill", "/F", "/T", "/PID", str(p.pid)], capture_output=True)
                p.wait()
            time.sleep(0.5)
            stop_collect(args.port)
        print("STOP envoye, etat ARRET confirme :", wait_state("ARRET", 8), flush=True)
        c.loop_stop()
        c.disconnect()
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
