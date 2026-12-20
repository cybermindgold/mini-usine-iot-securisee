"""Detection d'intrusion sur le trafic MQTT (lot 6, etapes 6.2 et 6.4).

Deux sources, en lecture seule :
  - les messages usine/#, recus avec le certificat « ids » ;
  - le journal de Mosquitto, lu au fil de l'eau comme « tail -f » (connexions, echecs TLS).

    python pc/ids/ids.py --collect    ecrit les caracteristiques dans pc/ids/data/ids_normal.csv
    python pc/ids/ids.py              surveille et publie les detections sur ids/alert

Deux approches complementaires : des REGLES (seuils explicables) et une ANOMALIE (Isolation
Forest entraine sur du trafic normal seulement, train_ids.py). L'IDS observe et alerte, il ne
bloque rien et ne commande jamais la machine.

A qui attribuer un message ? MQTT n'indique pas l'emetteur. Mais l'ACL impose que
usine/<X>/telemetry ne puisse etre ecrit que par le certificat CN=X, et usine/+/cmd que par
nodered : le sujet suffit donc a identifier l'emetteur.
"""
import argparse
import collections
import csv
import json
import pathlib
import re
import ssl
import time

import paho.mqtt.client as mqtt

ROOT = pathlib.Path(__file__).resolve().parents[2]
PKI = ROOT / "pc" / "pki"
HERE = pathlib.Path(__file__).parent
LOG = pathlib.Path("D:/IoT/mosquitto/mosquitto.log")
MODEL = HERE / "iforest.joblib"
NORMAL_CSV = HERE / "data" / "ids_normal.csv"
ALERTS_CSV = HERE / "data" / "alertes.csv"

KNOWN = {"conv01", "nodered", "ids"}      # CN autorises
WINDOW_S = 10
FEATURES = ["n_msg", "taille_moy", "n_sujets", "n_rejets", "n_connexions", "n_deconnexions"]

# Regles (seuils de depart de la feuille de route, etape 6.4)
FLOOD_FACTOR = 5          # x le debit normal maximal
FLOOD_DEFAULT = 150       # messages / 10 s, si le modele n'est pas encore entraine
REJECTS, REJECTS_S = 3, 60
TLS_FAILS, TLS_S = 5, 60
OFFLINE_S = 30
INCOHERENT, INCOHERENT_S = 3, 10
ANOMALY_WINDOWS = 2       # fenetres anormales de suite avant d'alerter
REPEAT_S = 60             # une meme alerte n'est republiee qu'une fois par minute

RE_CONNECT = re.compile(r"New client connected from ([\d.]+):\d+ as (\S+) \(.*u'([^']*)'\)")
RE_DISCONNECT = re.compile(r"Client (\S+) \[([\d.]+):\d+\] disconnected")


def incoherence(p):
    """Renvoie la raison si la mesure est physiquement impossible, sinon None."""
    v, duty, ma, st = p["speed_rpm"], p["duty"], p["current_ma"], p["state"]
    if v > 320 or v < 0:
        return f"vitesse impossible ({v:g} tr/min)"
    if v > 60 and abs(duty) < 0.05 and abs(ma) < 10:
        return f"{v:g} tr/min sans commande ni courant"
    if v > 60 and st in ("ARRET", "ALARME"):
        return f"{v:g} tr/min a l'etat {st}"
    if v < 5 and duty > 0.5 and abs(ma) < 10 and st in ("NORMAL", "DEGRADE"):
        return f"commande {100 * duty:.0f} % sans vitesse ni courant"
    return None


class LogTail:
    """Lit les nouvelles lignes du journal. Repart du debut si le fichier est recree."""

    def __init__(self, path):
        self.path, self.f = path, None
        self._open(end=True)

    def _open(self, end):
        try:
            self.f = open(self.path, encoding="utf-8", errors="replace")
            if end:
                self.f.seek(0, 2)
        except OSError:
            self.f = None

    def lines(self):
        if self.f is None:
            self._open(end=False)
        if self.f is None:
            return
        try:
            if self.path.stat().st_size < self.f.tell():
                self.f.close()
                self._open(end=False)
        except OSError:
            return
        while True:
            pos = self.f.tell()
            line = self.f.readline()
            if not line.endswith("\n"):       # ligne pas encore finie : on y reviendra
                self.f.seek(pos)
                return
            yield line


class Ids:
    def __init__(self, collect):
        self.collect = collect
        self.models = {}
        if not collect:
            if MODEL.exists():
                import joblib
                self.models = joblib.load(MODEL)
                print(f"modele charge : {', '.join(self.models)}")
            else:
                print("pas de modele (train_ids.py) : regles seules")
        self.reset_window()
        self.events = collections.defaultdict(collections.deque)   # (regle, cle) -> instants
        self.cn = {}                    # client_id -> CN, pour les deconnexions
        self.offline = {}               # appareil -> instant du passage hors ligne
        self.last_alert = {}
        self.strange = collections.Counter()
        self.seen = {"conv01", "nodered"}
        self.log = LogTail(LOG)
        self.c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id="ids-pc")
        self.c.tls_set(str(PKI / "ca.crt"), str(PKI / "ids.crt"), str(PKI / "ids.key"),
                       cert_reqs=ssl.CERT_REQUIRED)
        self.c.on_connect = lambda c, *_: (c.subscribe("usine/#", 0), print("connecte au broker"))
        self.c.on_message = self.on_message

    def reset_window(self):
        self.msgs = collections.Counter()
        self.bytes = collections.Counter()
        self.topics = collections.defaultdict(set)
        self.rejects = collections.Counter()
        self.conn = collections.Counter()
        self.disc = collections.Counter()

    # --- alertes ---
    def alert(self, kind, client, detail, score=None):
        now = time.time()
        if now - self.last_alert.get((kind, client), 0) < REPEAT_S:
            return
        self.last_alert[(kind, client)] = now
        a = {"ts": int(now * 1000), "type": kind, "client": client, "detail": detail}
        if score is not None:
            a["score"] = round(float(score), 3)
        print(time.strftime("%H:%M:%S"), "ALERTE", json.dumps(a, ensure_ascii=False))
        if self.collect:                 # collecte : on observe, on n'alerte personne
            return
        self.c.publish("ids/alert", json.dumps(a, ensure_ascii=False), qos=1)
        new = not ALERTS_CSV.exists()
        with open(ALERTS_CSV, "a", newline="", encoding="utf-8") as f:
            w = csv.writer(f)
            if new:
                w.writerow(["heure", "type", "client", "score", "detail"])
            w.writerow([time.strftime("%Y-%m-%d %H:%M:%S"), kind, client, a.get("score", ""), detail])

    def count(self, rule, key, span):
        """Ajoute un evenement et renvoie combien il y en a eu pendant les span dernieres s."""
        q, now = self.events[(rule, key)], time.monotonic()
        q.append(now)
        while q and now - q[0] > span:
            q.popleft()
        return len(q)

    # --- source 1 : messages MQTT (fil de paho) ---
    def on_message(self, _c, _u, m):
        parts = m.topic.split("/")
        if len(parts) != 3:
            return
        dev, kind = parts[1], parts[2]
        if m.retain:                     # etat memorise par le broker, pas du trafic nouveau
            if kind == "status":
                self.set_status(dev, m.payload)
            return
        who = "nodered" if kind == "cmd" else dev
        self.msgs[who] += 1
        self.bytes[who] += len(m.payload)
        self.topics[who].add(m.topic)
        if kind == "status":
            self.set_status(dev, m.payload)
            return
        if kind not in ("telemetry", "alarm"):
            return
        try:
            p = json.loads(m.payload)
            if kind == "telemetry":
                why = incoherence(p)
                if why and self.count("incoherent", dev, INCOHERENT_S) >= INCOHERENT:
                    self.alert("incoherent", dev, why)
            elif p.get("type") == "cmd_rejected":
                self.rejects[dev] += 1
                n = self.count("cmd_rejected", dev, REJECTS_S)
                if n >= REJECTS:
                    self.alert("cmd_rejected", dev, f"{n} commandes rejetees en {REJECTS_S} s")
        except (ValueError, KeyError, TypeError, AttributeError):
            if self.count("format", dev, INCOHERENT_S) >= INCOHERENT:
                self.alert("incoherent", dev, "messages au format inattendu")

    def set_status(self, dev, payload):
        if payload == b"offline":
            self.offline.setdefault(dev, time.monotonic())
        else:
            self.offline.pop(dev, None)

    # --- source 2 : journal du broker ---
    def read_log(self):
        for line in self.log.lines():
            m = RE_CONNECT.search(line)
            if m:
                ip, cid, cn = m.groups()
                self.cn[cid] = cn
                self.conn[cn] += 1
                if cn not in KNOWN:
                    self.alert("unknown_client", cn, f"certificat CN={cn} connecte depuis {ip}")
                continue
            m = RE_DISCONNECT.search(line)
            if m:
                cid, ip = m.groups()
                if cid == ip:            # jamais identifie : echec pendant la poignee de main TLS
                    n = self.count("tls_fail", ip, TLS_S)
                    if n >= TLS_FAILS:
                        self.alert("tls_fail", ip, f"{n} connexions TLS refusees en {TLS_S} s")
                elif cid in self.cn:
                    self.disc[self.cn.pop(cid)] += 1

    # --- toutes les 10 s : une ligne de caracteristiques par client ---
    def end_window(self):
        self.seen |= set(self.msgs) | (set(self.conn) - {"ids"})
        msgs, size, topics = self.msgs, self.bytes, self.topics
        rej, conn, disc = self.rejects, self.conn, self.disc
        self.reset_window()
        rows = []
        for who in sorted(self.seen):
            n = msgs[who]
            x = [n, round(size[who] / n, 1) if n else 0, len(topics[who]), rej[who], conn[who], disc[who]]
            rows.append([time.strftime("%Y-%m-%dT%H:%M:%S"), who, *x])
            if not self.collect:
                self.judge(who, x)
        return rows

    def judge(self, who, x):
        # Un appareil inconnu est compare au comportement normal de conv01 (meme firmware).
        ref = self.models.get(who) or self.models.get("conv01")
        limit = FLOOD_FACTOR * ref["max_msg"] if ref else FLOOD_DEFAULT
        if x[0] > limit:
            self.alert("flood", who, f"{x[0]} messages en {WINDOW_S} s (limite {limit:.0f})")
        if who not in self.models:
            return
        import pandas as pd
        row = pd.DataFrame([x], columns=FEATURES)[ref["cols"]]
        score = ref["model"].decision_function(row)[0]
        self.strange[who] = self.strange[who] + 1 if score < ref["seuil"] else 0
        if self.strange[who] >= ANOMALY_WINDOWS:
            self.alert("anomaly", who, "trafic inhabituel : " +
                       ", ".join(f"{k}={v:g}" for k, v in zip(FEATURES, x)), score)

    def run(self, seconds):
        self.c.connect("localhost", 8883)
        self.c.loop_start()
        if not LOG.exists():
            print(f"ATTENTION : {LOG} absent, pas de detection sur les connexions")
        t0 = nxt = time.monotonic()
        nxt += WINDOW_S
        skip = 1                         # premiere fenetre : demarrage de l'IDS, ignoree
        try:
            while not seconds or time.monotonic() - t0 < seconds:
                time.sleep(0.5)
                self.read_log()
                now = time.monotonic()
                for dev, since in list(self.offline.items()):
                    if now - since > OFFLINE_S:
                        self.alert("offline", dev, f"hors ligne depuis {now - since:.0f} s")
                if now < nxt:
                    continue
                nxt += WINDOW_S
                rows = self.end_window()
                if skip:
                    skip -= 1
                elif self.collect:
                    new = not NORMAL_CSV.exists()
                    with open(NORMAL_CSV, "a", newline="", encoding="utf-8") as f:
                        w = csv.writer(f)
                        if new:
                            w.writerow(["t", "client", *FEATURES])
                        w.writerows(rows)
        except KeyboardInterrupt:
            pass
        self.c.loop_stop()
        self.c.disconnect()


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawTextHelpFormatter)
    ap.add_argument("--collect", action="store_true", help="enregistre le trafic normal, sans alerter")
    ap.add_argument("--minutes", type=float, default=0, help="duree (0 = jusqu'a Ctrl+C)")
    a = ap.parse_args()
    (HERE / "data").mkdir(exist_ok=True)
    Ids(a.collect).run(a.minutes * 60)
