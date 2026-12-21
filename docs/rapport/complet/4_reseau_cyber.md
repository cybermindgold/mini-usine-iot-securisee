## Communication et supervision

### De la carte au tableau de bord

Au démarrage, la carte se connecte au Wi-Fi (adresse obtenue en 6 à 8 s), règle son horloge par **SNTP**, puis ouvre une session **MQTT sur TLS mutuel** vers le broker Mosquitto du PC (port 8883). Sans réponse SNTP (réseau sans Internet le jour de la démonstration), l'horloge part de l'heure de compilation et les horodatages restent à zéro jusqu'à la première synchronisation.

**MQTT** est un protocole de publication et d'abonnement : la carte publie sur des sujets, le broker relaie à ceux qui s'y sont abonnés. Il est léger, adapté aux microcontrôleurs, et gère la présence des clients grâce au **message de dernière volonté** : si la carte disparaît sans se déconnecter, le broker publie `offline` à sa place.

| Sujet | Émetteur | Contenu | Fréquence |
| --- | --- | --- | --- |
| `usine/conv01/telemetry` | ESP32 | vitesse, consigne, commande, courant, tension, température, ventilateur, état, erreurs, mémoire, durée de fonctionnement | 1/s |
| `usine/conv01/health` | ESP32 | indice de santé, validité, niveau, classe, probabilités, temps d'inférence | 1/s |
| `usine/conv01/state` | ESP32 | changement d'état et sa raison (message retenu) | à chaque changement |
| `usine/conv01/status` | ESP32 / broker | `online` ou `offline` (dernière volonté) | connexion |
| `usine/conv01/alarm` | ESP32 | défauts, commandes rejetées, alerte de santé | événement |
| `usine/conv01/cmd` | Node-RED seul | `start`, `stop`, `setpoint`, signées | à la demande |
| `ids/alert` | IDS | alertes de sécurité | événement |
Tableau : Sujets MQTT.

```json Exemples de messages publiés par la carte
{"ts":1797785235471,"speed_rpm":180.4,"setpoint_rpm":180,"duty":0.91,"current_ma":93.1,
 "bus_v":3.71,"temp_c":21.5,"fan":false,"state":"NORMAL","sensor_err":0,
 "heap_int":142631,"uptime_s":1175}
{"ts":1797785235478,"hi":96.4,"valid":true,"level":0,"class":"normal",
 "p":{"balourd":0.01,"normal":0.98,"surcharge":0.01},"t_inf_ms":26.6}
```

Les mesures et l'état de santé partent en QoS 0 (une mesure perdue est remplacée une seconde plus tard) ; l'état est retenu par le broker, si bien qu'un tableau de bord qui démarre connaît immédiatement l'état de la machine.

### Node-RED, InfluxDB et Grafana

**Node-RED** reçoit les messages, les convertit en points pour **InfluxDB** (mesures `telemetry`, `health` et `events`, avec l'appareil comme étiquette), relaie les alertes vers Telegram, et porte les boutons START, STOP et consigne. Il **signe** chaque commande avant de la publier (section 8). Les secrets (jeton InfluxDB, clé de signature, jeton Telegram) ne sont jamais dans le fichier de flux : ils viennent de variables d'environnement Windows.

![Flux Node-RED : réception, stockage, signature des commandes, alertes](images/capture_nodered_flux.png 90)

**Grafana** lit InfluxDB en langage Flux et affiche : vitesse et consigne, courant et tension, température et ventilateur, état de la machine, jauge de l'indice de santé, probabilités des trois classes, et un tableau des événements (changements d'état, alarmes, alertes de l'IDS).

![Tableau de bord Grafana en marche normale à 180 tr/min (21 décembre)](images/capture_grafana_normal.png 90)

![Tableau de bord Grafana pendant les essais de panne (21 décembre) : chute de l'indice de santé, alarme et passage en DÉGRADÉ](images/capture_grafana_panne.png 90)

### Mesures de la chaîne de données

| Test | Mesure | Résultat |
| --- | --- | --- |
| T3.1 | adresse IP obtenue après le démarrage | 7,9 s (5,9 s le 20 déc.) ✅ |
| T3.5 | état retenu par le broker | relu par un nouvel abonné ✅ |
| T3.6 | carte débranchée : `offline` publié | 12,6 s après le dernier message ✅ |
| T3.8 | JSON invalide, consigne 9999, texte libre | sans effet ✅ |
| T3.10 | points reçus dans InfluxDB en 10 min | 589 sur 600 (98 %) ; les manquants = redémarrage de Node-RED ✅ |
| T3.12 | broker arrêté 60 s | reconnexion dans la seconde, sans redémarrer la carte ✅ |
| T3.13 | mémoire libre pendant 1 h | stable à moins de 400 octets près, aucune fuite ✅ |
| T7.1 | endurance de 8 h, moteur arrêté | 8 h 10 (21:46 → 05:56), 28 813 télémesures et autant de messages de santé : uptime continu (0 redémarrage), écart maximal 1,09 s entre deux télémesures, RAM interne 142 631 → 142 607 octets (creux passagers à 139 267, pas de dérive), 10 lectures DS18B20 manquées et récupérées seules, inférence 27 ms en moyenne (max 32,7 ms) |
Tableau : Mesures de la chaîne de données.

La limite principale : les mesures prises pendant une coupure du réseau sont perdues, faute de mémoire tampon sur la carte.

## Cybersécurité

### Modèle de menaces STRIDE

La méthode **STRIDE** (Microsoft) passe en revue six familles de menaces. Pour chacune, le tableau indique un scénario concret dans la mini-usine, la contre-mesure retenue et la preuve obtenue.

| Menace | Scénario | Contre-mesure | Preuve |
| --- | --- | --- | --- |
| **S**poofing (usurpation) | faux capteur qui publie à la place de `conv01` | TLS mutuel, autorité de certification privée | A3 ✅ |
| | faux broker (homme du milieu) | la carte vérifie le certificat du broker | A5 ✅ |
| **T**ampering (falsification) | consigne modifiée ou injectée | signature HMAC-SHA256 | A2 ✅ |
| | rejeu d'une commande capturée | horodatage ±30 s et compteur en mémoire non volatile | A2, T4.13 ✅ |
| | fausse télémétrie d'un autre appareil | droits par appareil (ACL) | A3 ✅ |
| | télémétrie incohérente d'un appareil compromis | contrôle de cohérence physique (IDS) | A6 ✅ |
| **R**epudiation | « je n'ai pas envoyé cet arrêt » | émetteur identifié par son certificat ; rejets et changements d'état journalisés | partiel ⚠️ |
| **I**nformation disclosure | écoute du Wi-Fi | TLS 1.2/1.3, port en clair fermé | A1 ✅ |
| | lecture de la flash d'une carte volée | chiffrement de la flash (non activé) | A7 ❌ |
| **D**enial of service | inondation MQTT | sécurité locale indépendante du réseau ; détection ; taille des paquets limitée | A4 ✅ |
| **E**levation of privilege | client légitime qui commande la machine | seul Node-RED peut écrire les commandes | A3 ✅ |
| | firmware malveillant | Secure Boot, OTA signée (non activés) | A8 ❌ |
Tableau : Modèle de menaces STRIDE de la mini-usine.

### Couche 1 : une PKI privée

Une **infrastructure à clés publiques** (PKI) est créée par un script OpenSSL : une autorité de certification « Usine-CA » valable 10 ans, un certificat pour le broker (avec les adresses IP valides dans son extension SAN), et un certificat par client : `conv01` (la carte), `nodered`, `ids`. Toutes les clés sont sur la courbe elliptique **P-256** (ECDSA), plus légère que RSA pour le microcontrôleur. Les clés privées ne sont jamais versionnées ; la clé de l'autorité est sauvegardée hors du PC.

```sh Création d'un certificat client signé par l'autorité (pc/pki/make-pki.ps1, simplifié)
openssl ecparam -name prime256v1 -genkey -noout -out conv01.key
openssl req -new -key conv01.key -subj "/CN=conv01" -out conv01.csr
openssl x509 -req -in conv01.csr -CA ca.crt -CAkey ca.key -CAcreateserial \
        -extfile conv01.ext -sha256 -out conv01.crt
```

### Couche 2 : TLS mutuel

Dans un TLS classique, seul le serveur prouve son identité. En **TLS mutuel**, le client aussi : le broker refuse toute connexion sans certificat signé par l'autorité, et la carte refuse un broker dont le certificat n'en vient pas. Le port 1883 en clair n'existe plus.

```ini Extrait de la configuration du broker (pc/mosquitto/mosquitto.conf)
allow_anonymous false
listener 8883 0.0.0.0
cafile   .../pc/pki/ca.crt
certfile .../pc/pki/server.crt
keyfile  .../pc/pki/server.key
require_certificate true          # mTLS : pas de certificat, pas de connexion
use_identity_as_username true     # le CN du certificat devient l'identite MQTT
tls_version tlsv1.2               # TLS 1.2 minimum
max_packet_size 4096              # aucun de nos messages ne depasse 1 Ko
acl_file .../pc/mosquitto/acl
```

La carte négocie TLS 1.2 (ECDHE-ECDSA-AES256-GCM-SHA384), Node-RED et l'IDS TLS 1.3. La connexion complète de la carte (TCP, TLS, MQTT) prend **1,7 à 1,9 s**, une seule fois au démarrage (T4.5).

### Couche 3 : des droits par appareil

```ini Liste de contrôle d'accès (pc/mosquitto/acl)
# %u = nom d'utilisateur = CN du certificat : chacun n'ecrit que sous son nom
pattern write usine/%u/telemetry
pattern write usine/%u/health
pattern write usine/%u/state
pattern write usine/%u/alarm
pattern write usine/%u/status
pattern read  usine/%u/cmd

user nodered                     # seul a pouvoir envoyer des commandes
topic read  usine/#
topic read  ids/alert
topic write usine/+/cmd

user ids                         # lit tout, ne publie que ses alertes
topic read  usine/#
topic write ids/alert
```

Le script `test-mtls.ps1` vérifie neuf cas (sans certificat, en clair, `conv01` qui écrit chez un autre, `ids` qui commande…) : **9/9 conformes**.

### Couche 4 : des commandes signées

Le TLS protège le transport, mais pas d'un client autorisé compromis. Chaque commande porte donc une **signature HMAC-SHA256**, calculée avec une clé secrète de 32 octets partagée par Node-RED et la carte, sur la chaîne `commande|valeur|horodatage|compteur`.

```js Signature d'une commande dans Node-RED (fonction fn_sign)
const key = env.get('CMD_KEY');                    // jamais dans flows.json ni Git
const c = {
    cmd: String(p.cmd),
    value: Math.round(Number(p.value ?? 0)),
    ts: Math.floor(Date.now() / 1000),
    // nonce croissant meme apres un redemarrage de Node-RED
    nonce: Math.max((flow.get('nonce') || 0) + 1, Date.now())
};
flow.set('nonce', c.nonce);
const s = `${c.cmd}|${c.value}|${c.ts}|${c.nonce}`;
c.mac = crypto.createHmac('sha256', Buffer.from(key, 'hex')).update(s).digest('hex');
```

```c Vérification sur la carte (main/secure_cmd.c, extrait)
/* 2. MAC sur la chaine canonique, reconstruite a l'identique de Node-RED.
 * psa_mac_verify compare en temps constant : le temps de reponse ne revele pas
 * combien d'octets du MAC etaient justes. */
if (psa_mac_verify(s_key, PSA_ALG_HMAC(PSA_ALG_SHA_256), (const uint8_t *)msg, n,
                   mac_bin, MAC_LEN) != PSA_SUCCESS) {
    return SC_MAC;
}
/* 3. Fraicheur : horodatage a moins de 30 s de l'heure de la carte. */
if (time_ok && fabs(ts - (double)now) >= TS_WINDOW_S) {
    return SC_TS;
}
/* 4. Anti-rejeu : le nonce doit augmenter. Enregistre AVANT d'executer, pour qu'une
 * coupure de courant juste apres ne permette pas de rejouer la commande. */
if ((uint64_t)nonce <= s_last_nonce || !save_nonce((uint64_t)nonce)) {
    return SC_REPLAY;
}
```

Chaque rejet est publié sur le sujet `alarm` avec sa raison, sans changer l'état de la machine.

| Test | Essai | Résultat |
| --- | --- | --- |
| T4.10 | commande légitime | acceptée ✅ |
| T4.11 a | commande sans signature | rejetée ✅ |
| T4.11 b | valeur modifiée après signature | rejetée (signature invalide) ✅ |
| T4.11 c | horodatage périmé | rejetée ✅ |
| T4.12 | rejeu immédiat | rejeté (compteur déjà utilisé) ✅ |
| T4.13 | rejeu après redémarrage de la carte | rejeté ✅ |
| T4.14 | secrets dans l'historique Git | aucun ✅ |
Tableau : Tests des commandes signées.

### Défense en profondeur

| Attaquant | TLS mutuel | Droits | Signature | IDS |
| --- | --- | --- | --- | --- |
| sans certificat, ou avec une fausse autorité | **bloqué** | – | – | – |
| certificat valide, mauvais rôle | passe | **bloqué** | – | – |
| certificat de Node-RED volé | passe | passe | **bloqué** | détecté |
| appareil légitime compromis | passe | passe | sans objet | **détecté** |
Tableau : Ce que chaque couche arrête.

### Attaques réalisées

Toutes les attaques ont été jouées contre la maquette, sur le réseau du projet, par des scripts du dépôt (`pc/attacks/`). Chacune écrit son journal dans `docs/attaques/`.

#### A1 – Écoute du réseau

Avant la sécurisation (lot 0), une capture Wireshark montrait les mesures et une commande forgée en clair. Après : 31 enregistrements TLS capturés, tous de type *Application Data*, et aucune occurrence de `speed_rpm`, `telemetry` ou `usine/conv01`.

![Avant : télémétrie MQTT lisible en clair dans Wireshark](images/lot0_mqtt_mesure_en_clair.png 85)

![Avant : une commande forgée acceptée sans authentification](images/lot0_mqtt_commande_forgee.png 85)

![Après : le même trafic relu avec tshark, uniquement des enregistrements TLS « Application Data »](images/capture_wireshark_tls.png 85)

#### A2 – Rejeu et commandes falsifiées

L'attaquant a volé le certificat de Node-RED : TLS et ACL le laissent publier des commandes. Il capture une commande légitime, puis la rejoue, en envoie une sans signature, et en modifie la valeur après signature. **4/4 rejetées** (rejeu, signature absente, signature invalide), et l'IDS signale les rejets répétés.

#### A3 – Faux capteur

Un faux capteur sans certificat est refusé pendant la poignée de main TLS ; un certificat `CN=conv01` signé par une fausse « Usine-CA » est refusé (autorité inconnue) ; le certificat légitime de l'IDS qui tente de commander la machine ou de publier sous le nom de `conv01` est refusé par l'ACL. **5/5 bloqués.**

#### A4 – Inondation

Un appareil au certificat valide (`conv02`) publie 200 messages par seconde pendant 5 minutes sur son propre sujet. TLS et ACL l'autorisent : seule la détection peut le voir. **Alerte « inondation » en 4,2 s** et alerte « certificat inconnu » en 0,2 s ; pendant l'attaque, la carte continue de publier normalement (294 mesures en 300 s, plus grand écart 1,1 s).

![Attaque A4 : résultat du script d'attaque (inondation détectée en 4,2 s, conv01 non perturbé)](images/capture_attaque_a4.png 85)

#### A5 – Faux broker

Un Mosquitto pirate prend la place du vrai, avec un certificat crédible (bon nom, bonne adresse IP) signé par une fausse autorité. **4/4 tentatives de la carte refusées** (`unknown ca`), aucune mesure livrée ; la carte se reconnecte seule au vrai broker 2 s après son retour.

#### A6 – Télémétrie incohérente

Avec le certificat volé de la carte, l'attaquant publie des mesures physiquement impossibles : 250 tr/min sans courant ni commande, puis une commande de 90 % sans vitesse ni courant. **Détectées en 2 s** (2/2).

#### Scan avec un faux certificat

50 connexions en 30 s avec un certificat signé par une fausse autorité : **0 acceptée** ; alerte « connexions TLS refusées » en 10,5 s.

| Attaque | Couche qui agit | Résultat |
| --- | --- | --- |
| A1 écoute | TLS | aucun texte lisible ✅ |
| A2 rejeu, falsification | signature + compteur | 4/4 rejetées ✅ |
| A3 faux capteur | TLS mutuel + ACL | 5/5 bloqués ✅ |
| A4 inondation | IDS | détectée en 4,2 s ✅ |
| A5 faux broker | vérification du serveur | 4/4 refusées ✅ |
| A6 télémétrie incohérente | IDS | détectée en 2 s ✅ |
| Scan TLS | TLS mutuel + IDS | 0/50 acceptée, alerte en 10,5 s ✅ |
| A7 lecture de la flash, A8 firmware malveillant | – | non réalisées (risques résiduels) |
Tableau : Synthèse des attaques.

### Risques résiduels

1. **Clés lisibles dans la flash.** Sans chiffrement de la flash, une carte volée livre son certificat et la clé de signature (A7). Non activé, car l'opération brûle des fusibles de la puce de façon irréversible.
2. **Firmware non signé.** Pas de Secure Boot ni de mise à jour OTA signée (A8) ; la reprogrammation exige toutefois un accès physique au port USB.
3. **Clé de signature partagée.** Un PC compromis peut signer des commandes. Une signature asymétrique (ECDSA) éviterait de stocker sur la carte un secret capable de signer.
4. **Horloge.** Sans SNTP, la fenêtre de 30 s n'est pas vérifiée ; le compteur empêche quand même tout rejeu.
5. **Répudiation partielle.** Les commandes acceptées ne sont pas journalisées de façon signée.

## Détection d'intrusion et alertes

### Principe

Les couches précédentes bloquent ce qui n'a pas d'identité valide. Un appareil légitime compromis, lui, passe toutes les barrières. L'**IDS** (système de détection d'intrusion) observe donc le comportement : il lit, en lecture seule, les messages MQTT (avec le certificat `ids`) et le journal du broker (connexions, échecs TLS). Il n'agit jamais sur la machine : il alerte.

### Règles explicables

| Règle | Déclenchement | Attaque visée |
| --- | --- | --- |
| Inondation | plus de 5 fois le débit normal maximal en 10 s | A4 |
| Commandes rejetées | 3 rejets en 1 min | A2 |
| Échecs TLS | 5 connexions refusées en 1 min | scan, A3 |
| Certificat inconnu | connexion d'un nom absent de la liste | A4 |
| Hors ligne | appareil absent depuis 30 s | coupure, sabotage |
| Incohérence physique | 3 mesures impossibles en 10 s | A6 |
Tableau : Règles de l'IDS.

```python Contrôle de cohérence physique (pc/ids/ids.py)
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
```

L'émetteur d'un message est déduit de son sujet : l'ACL garantit que seul le certificat `conv01` peut écrire sous `usine/conv01/`.

### Détection d'anomalie par Isolation Forest

En plus des règles, un modèle d'**Isolation Forest** (scikit-learn) apprend le trafic normal de chaque client, découpé en fenêtres de 10 s : nombre de messages, taille moyenne, nombre de sujets, rejets, connexions et déconnexions. Le principe : une observation anormale est isolée en peu de coupures aléatoires. Un modèle par client, car la carte (2 messages/s) et Node-RED (quelques commandes) n'ont rien de comparable. Deux fenêtres anormales consécutives déclenchent une alerte. Le modèle est entraîné sur le trafic normal enregistré pendant la nuit du 20 au 21 décembre.

### Alertes Telegram

Node-RED relaie les alertes de l'IDS, les alarmes de la machine et les alertes de santé vers un **bot Telegram**, créé avec BotFather. Le jeton du bot est saisi masqué par un script et rangé dans une variable d'environnement, jamais dans le dépôt. Un **anti-spam** limite l'envoi à un message par type toutes les 5 minutes, avec le nombre d'alertes retenues entre-temps.

![Alertes Telegram reçues : alarme, maintenance, IDS](images/capture_telegram.png 45)

### Résultats

| Test | Résultat |
| --- | --- |
| T6.1 journal du broker lu | connexions et déconnexions visibles ✅ |
| T6.2 fausses alertes sur 30 min de marche normale | 1er essai : 10 fausses alertes pendant 12 min de marche (modèle appris moteur arrêté seulement : messages plus longs de 7 octets en marche) ; après ajout de 20 min de marche à l’apprentissage : **0 alerte en 30 min** (11:39 → 12:10, dont START, 15 min de marche et STOP) ✅ |
| T6.3 A4 détectée | 4,2 s ✅ |
| T6.4 A4 sans effet sur la machine | 294 mesures en 300 s ✅ |
| T6.5 A6 détectée | 2 s ✅ ; scan TLS : 10,5 s ✅ |
| T6.6 A2 détectée | alerte « commandes rejetées » ✅ |
| T6.7 client inconnu | 0,2 s ✅ |
| T6.8 alarme machine sur Telegram | moins de 10 s ✅ |
| T6.9 anti-spam pendant A4 (5 min) | 6 alertes → 2 messages ✅ |
| T6.10 aucun jeton dans Git | ✅ |
Tableau : Résultats de la détection d'intrusion.
