"""Outils communs aux attaques de demonstration du lot 4 (etape 4.7).

A lancer UNIQUEMENT sur le reseau du projet, contre notre propre broker.
Les resultats sont ecrits a l'ecran et dans docs/attaques/<nom>_resultats.txt.
"""
import datetime
import json
import pathlib
import queue
import ssl
import time

import paho.mqtt.client as mqtt

ROOT = pathlib.Path(__file__).resolve().parents[2]
PKI = ROOT / "pc" / "pki"
OUT = ROOT / "docs" / "attaques"
HOST, PORT = "localhost", 8883     # le SAN de server.crt contient localhost
DEV = "conv01"


class Report:
    """Affiche et enregistre chaque ligne, puis un tableau des essais."""

    def __init__(self, name, title):
        OUT.mkdir(parents=True, exist_ok=True)
        self.path = OUT / f"{name}_resultats.txt"
        self.lines, self.rows = [], []
        self.log(title)
        self.log(f"Date : {datetime.datetime.now():%Y-%m-%d %H:%M:%S}, broker {HOST}:{PORT}")
        self.log("")

    def log(self, text=""):
        print(text)
        self.lines.append(text)

    def result(self, test_id, test, expected, got, ok):
        self.rows.append((test_id, test, expected, got, "OK" if ok else "ECHEC"))
        self.log(f"[{test_id}] {test}\n    attendu : {expected}\n    obtenu  : {got}  -> {'OK' if ok else 'ECHEC'}")

    def close(self):
        heads = ("Essai", "Attaque", "Attendu", "Obtenu", "Resultat")
        w = [max(len(str(r[i])) for r in [heads, *self.rows]) for i in range(5)]
        self.log("")
        for r in [heads, tuple("-" * x for x in w), *self.rows]:
            self.log(" | ".join(str(c).ljust(w[i]) for i, c in enumerate(r)))
        ok = sum(r[4] == "OK" for r in self.rows)
        self.log(f"\n{ok}/{len(self.rows)} attaques bloquees comme prevu")
        self.path.write_text("\n".join(self.lines) + "\n", encoding="utf-8")
        print(f"\nJournal : {self.path}")
        return ok == len(self.rows)


def tls_context(cert=None, key=None, ca=PKI / "ca.crt"):
    """Contexte TLS 1.2 (comme l'ESP32) : un refus apparait pendant la poignee de main,
    avec un message clair, au lieu d'arriver plus tard comme en TLS 1.3."""
    ctx = ssl.create_default_context(cafile=str(ca))
    ctx.maximum_version = ssl.TLSVersion.TLSv1_2
    if cert:
        ctx.load_cert_chain(str(cert), str(key))
    return ctx


def connect(client_id, cert=None, key=None, timeout=5.0):
    """Tente une connexion MQTT v5. Renvoie (client connecte ou None, detail)."""
    c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=client_id, protocol=mqtt.MQTTv5)
    c.tls_set_context(tls_context(cert, key))
    done = queue.Queue()
    c.on_connect = lambda cl, ud, flags, rc, props: done.put(str(rc))
    c.on_disconnect = lambda cl, ud, flags, rc, props: done.put(f"deconnecte ({rc})")
    try:
        c.connect(HOST, PORT, keepalive=30)
    except (ssl.SSLError, OSError) as e:
        return None, f"refus TLS : {e.__class__.__name__}: {getattr(e, 'reason', None) or e}"
    c.loop_start()
    try:
        rc = done.get(timeout=timeout)
    except queue.Empty:
        rc = "pas de CONNACK"
    if rc != "Success":
        c.loop_stop()
        return None, rc
    return c, "connecte"


def client(name):
    """Client authentifie avec un certificat legitime de pc/pki (nodered, ids...)."""
    c, detail = connect(f"attaque-{name}-{int(time.time())}", PKI / f"{name}.crt", PKI / f"{name}.key")
    if c is None:
        raise SystemExit(f"Connexion avec le certificat {name} impossible : {detail}")
    return c


class Watcher:
    """Abonne (certificat nodered) qui garde les messages recus, pour verifier les effets."""

    def __init__(self, topics):
        self.q = queue.Queue()
        self.c = client("nodered")
        self.c.on_message = lambda cl, ud, m: self.q.put((m.topic, m.payload.decode(errors="replace")))
        for t in topics:
            self.c.subscribe(t, qos=1)
        time.sleep(1.0)
        self.drain()

    def drain(self):
        while not self.q.empty():
            self.q.get_nowait()

    def wait(self, topic, timeout=5.0):
        """Premier message recu sur topic dans le delai, sinon None."""
        end = time.time() + timeout
        while time.time() < end:
            try:
                t, p = self.q.get(timeout=max(0.05, end - time.time()))
            except queue.Empty:
                break
            if t == topic:
                return p
        return None

    def close(self):
        self.c.loop_stop()
        self.c.disconnect()


def reason_of(alarm_payload):
    try:
        return json.loads(alarm_payload).get("reason", alarm_payload)
    except (ValueError, AttributeError):
        return alarm_payload
