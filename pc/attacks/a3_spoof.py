"""A3 - Usurpation d'un capteur sans certificat valide (fiche, section 7.6 ; lot 4, etape 4.7).
Reseau du projet uniquement.

  a1) faux capteur sans certificat client, avec mosquitto_pub (outil cite par la fiche)
  a2) idem avec paho-mqtt, pour lire l'alerte TLS exacte
  b)  certificat "conv01" signe par une AUTRE CA, creee expres et nommee elle aussi
      "Usine-CA" (un attaquant copie les noms, pas les cles)
En complement (STRIDE : elevation de privileges) : un certificat valide ne donne que les
droits de son proprietaire.
  c)  certificat "ids" legitime : publication d'une commande sur usine/conv01/cmd
  c2) et d'une fausse mesure sur usine/conv01/telemetry (se faire passer pour l'ESP32)

Parades attendues : mTLS (a, b), ACL %u (c, c2). En MQTT v5 le broker renvoie le code
135 "Not authorized" dans le PUBACK ; en v3.1.1 (ESP32) le message est jete sans bruit.

Usage : pc\\.venv\\Scripts\\python.exe pc\\attacks\\a3_spoof.py
"""
import pathlib
import subprocess
import tempfile
import time

from common import DEV, HOST, PKI, PORT, Report, Watcher, client, connect

OPENSSL = r"D:\Git\usr\bin\openssl.exe"
MOSQ_PUB = r"D:\IoT\Mosquitto\mosquitto_pub.exe"


def make_rogue_cert(d):
    """CA pirate + certificat client CN=conv01 signe par elle (cles hors du depot)."""
    def run(*a):
        subprocess.run([OPENSSL, *a], cwd=d, check=True, capture_output=True)
    run("ecparam", "-name", "prime256v1", "-genkey", "-noout", "-out", "rogue-ca.key")
    run("req", "-x509", "-new", "-key", "rogue-ca.key", "-subj", "/CN=Usine-CA",
        "-days", "30", "-out", "rogue-ca.crt")
    run("ecparam", "-name", "prime256v1", "-genkey", "-noout", "-out", "rogue.key")
    run("req", "-new", "-key", "rogue.key", "-subj", f"/CN={DEV}", "-out", "rogue.csr")
    run("x509", "-req", "-in", "rogue.csr", "-CA", "rogue-ca.crt", "-CAkey", "rogue-ca.key",
        "-CAcreateserial", "-days", "30", "-out", "rogue.crt")
    return pathlib.Path(d) / "rogue.crt", pathlib.Path(d) / "rogue.key"


def publish_denied(c, topic, payload):
    """Publie en QoS 1 et renvoie le code de raison du PUBACK (MQTT v5)."""
    rcs = []
    c.on_publish = lambda cl, ud, mid, rc, props: rcs.append(rc)
    c.publish(topic, payload, qos=1).wait_for_publish(5)
    time.sleep(0.3)
    return rcs[0] if rcs else None


def main():
    r = Report("A3", "A3 - Usurpation d'un capteur sans certificat valide : mTLS (et ACL)")

    # a1) Faux capteur sans certificat client, avec l'outil de la fiche.
    p = subprocess.run([MOSQ_PUB, "-h", HOST, "-p", str(PORT), "--cafile", str(PKI / "ca.crt"),
                        "-i", DEV, "-t", f"usine/{DEV}/telemetry", "-m", '{"speed_rpm":999}'],
                       capture_output=True, text=True, timeout=15)
    out = " ".join((p.stderr or p.stdout).split())
    r.result("A3 a1", "faux capteur, mosquitto_pub sans certificat client",
             "connexion refusee par le broker", f"code {p.returncode} : {out}", p.returncode != 0)

    # a2) Idem avec paho-mqtt.
    c, detail = connect("attaque-sans-certificat")
    r.result("A3 a2", "connexion sans certificat client (paho-mqtt)",
             "refus pendant la poignee de main TLS", detail, c is None)
    if c:
        c.disconnect()

    # b) Certificat d'une autre CA, CN identique a celui de l'ESP32.
    with tempfile.TemporaryDirectory() as d:
        crt, key = make_rogue_cert(d)
        c, detail = connect(f"{DEV}", crt, key)
        r.result("A3 b", "certificat CN=conv01 signe par une fausse \"Usine-CA\"",
                 "refus (CA inconnue)", detail, c is None)
        if c:
            c.disconnect()

    # c) Certificat ids legitime, mais l'ACL ne l'autorise pas a ecrire ces topics.
    w = Watcher([f"usine/{DEV}/cmd", f"usine/{DEV}/telemetry", f"usine/{DEV}/alarm"])
    ids = client("ids")

    w.drain()
    rc = publish_denied(ids, f"usine/{DEV}/cmd", '{"cmd":"stop"}')
    seen = w.wait(f"usine/{DEV}/cmd", 3)
    r.result("A3 c", "ids publie {\"cmd\":\"stop\"} sur usine/conv01/cmd",
             "PUBACK 135 Not authorized, rien ne parvient a l'ESP32",
             f"PUBACK {rc.value if rc else None} ({rc}) ; relaye aux abonnes : {'OUI' if seen else 'non'}",
             rc is not None and rc.value == 135 and seen is None)

    fake = '{"ts":0,"speed_rpm":999,"state":"NORMAL"}'
    w.drain()
    rc = publish_denied(ids, f"usine/{DEV}/telemetry", fake)
    got = None
    end = time.time() + 3
    while time.time() < end:          # la vraie telemetrie continue d'arriver : on cherche la fausse
        p = w.wait(f"usine/{DEV}/telemetry", end - time.time())
        if p and '"speed_rpm":999' in p:
            got = p
            break
    r.result("A3 c2", "ids publie une fausse mesure (999 tr/min) sous le nom de conv01",
             "PUBACK 135, fausse mesure jamais relayee",
             f"PUBACK {rc.value if rc else None} ({rc}) ; fausse mesure relayee : {'OUI' if got else 'non'}",
             rc is not None and rc.value == 135 and got is None)

    ids.loop_stop()
    ids.disconnect()
    w.close()
    raise SystemExit(0 if r.close() else 1)


if __name__ == "__main__":
    main()
