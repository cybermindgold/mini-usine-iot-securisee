"""A2 - Rejeu d'une commande capturee (fiche, section 7.6 ; lot 4, etape 4.7).
Reseau du projet uniquement.

L'attaquant a vole le certificat "nodered" : mTLS et ACL le laissent publier sur
usine/conv01/cmd. Il ne connait PAS la cle HMAC. Il ecoute une commande legitime
(bouton Node-RED), puis :
  a) la renvoie telle quelle (rejeu, dans la fenetre de 30 s) : l'attaque A2 de la
     fiche, resultat attendu "compteur deja utilise"
En complement (STRIDE : falsification) :
  b) injecte une commande sans "mac"
  c) renvoie la commande capturee avec une valeur modifiee
Parade attendue : HMAC-SHA256 + nonce (secure_cmd.c). Chaque rejet doit produire un
message sur usine/conv01/alarm.

Usage : pc\\.venv\\Scripts\\python.exe pc\\attacks\\a2_replay.py
        (Node-RED doit tourner : le script appuie sur son bouton "Consigne 100").
"""
import json
import time
import urllib.request

from common import DEV, Report, Watcher, client, reason_of

NODE_RED_BUTTON = "http://127.0.0.1:1880/inject/btn_sp100"
CMD, ALARM = f"usine/{DEV}/cmd", f"usine/{DEV}/alarm"


def main():
    r = Report("A2", "A2 - Rejeu (et injection) avec un certificat autorise vole (nodered)")
    w = Watcher([CMD, ALARM])
    attacker = client("nodered")

    # Ecoute : l'operateur envoie une commande legitime depuis Node-RED.
    urllib.request.urlopen(urllib.request.Request(NODE_RED_BUTTON, method="POST"), timeout=5)
    captured = w.wait(CMD, 5)
    if captured is None:
        raise SystemExit("Aucune commande capturee : Node-RED est-il lance (start-nodered.ps1) ?")
    legit_alarm = w.wait(ALARM, 2)
    r.log(f"Commande legitime capturee : {captured}")
    r.result("A2 0", "commande legitime (temoin)", "acceptee, aucune alarme",
             reason_of(legit_alarm) if legit_alarm else "aucune alarme", legit_alarm is None)

    def attack(test_id, label, payload, expected):
        w.drain()
        attacker.publish(CMD, payload, qos=1).wait_for_publish(5)
        a = w.wait(ALARM, 5)
        got = reason_of(a) if a else "(aucune alarme : commande acceptee ?)"
        r.log(f"    envoye : {payload}")
        r.result(test_id, label, f"rejet : {expected}", got, a is not None and expected in got)

    attack("A2 a", "rejeu immediat de la commande capturee", captured, "rejeu")

    attack("A2 b", "commande sans mac", json.dumps({"cmd": "start"}), "mac absent")

    forged = json.loads(captured)
    forged["value"] = 290                          # consigne proche du maximum
    attack("A2 c", "valeur modifiee apres signature (100 -> 290)",
           json.dumps(forged, separators=(",", ":")), "mac invalide")

    attacker.loop_stop()
    attacker.disconnect()
    w.close()
    # Remettre la consigne a 0 par une commande legitime.
    urllib.request.urlopen(urllib.request.Request(NODE_RED_BUTTON.replace("sp100", "sp0"),
                                                  method="POST"), timeout=5)
    raise SystemExit(0 if r.close() else 1)


if __name__ == "__main__":
    main()
