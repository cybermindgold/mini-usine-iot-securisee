# Modèle de menaces STRIDE — mini-usine connectée

Étape 4.8 de la feuille de route, état au 13 décembre 2026 (fin du lot 4). Le tableau suit
celui de la fiche de projet (section 7.2) ; les attaques portent les numéros de la fiche
(section 7.6). Les preuves sont dans ce dossier (`docs/attaques/`).

Périmètre : ESP32-S3 `conv01` ↔ Mosquitto 8883 (mTLS) ↔ Node-RED / InfluxDB / Grafana sur
le PC, réseau Wi-Fi du projet.

## Tableau

| Menace | Scénario dans le projet | Contre-mesure en place | Preuve | Statut |
| --- | --- | --- | --- | --- |
| **S**poofing (usurpation) | faux capteur qui publie à la place de `conv01` | mTLS : `require_certificate true`, CA privée ECDSA P-256 | **A3** a1/a2 : sans certificat, refus à la poignée de main (`HANDSHAKE_FAILURE`) ; b : certificat `CN=conv01` d'une fausse « Usine-CA », refus (`UNKNOWN_CA`) — `A3_resultats.txt` | ✅ démontré |
| | faux broker (homme du milieu) | l'ESP32 vérifie le certificat du broker avec la CA intégrée au firmware, SAN = IP du PC | **A5** : 4/4 tentatives refusées (`tlsv1 alert unknown ca`), 0 CONNECT, 0 mesure livrée — `A5_resultats.txt` | ✅ démontré |
| **T**ampering (falsification) | consigne modifiée en route ou injectée par un client autorisé compromis | HMAC-SHA256 sur `cmd\|value\|ts\|nonce`, vérification à temps constant (PSA) ; TLS en transport | **A2** b : sans `mac` → rejet ; c : valeur 100 → 290 après signature → `mac invalide` — `A2_resultats.txt` | ✅ démontré |
| | rejeu d'une commande capturée | nonce strictement croissant persisté en NVS **avant** exécution, fenêtre `\|ts − now\| < 30 s` | **A2** a : rejeu immédiat → `nonce deja utilise` ; T4.13 : rejet encore après redémarrage de l'ESP32 | ✅ démontré |
| | fausse télémétrie publiée par un autre appareil | ACL `%u` : chacun n'écrit que ses propres topics | **A3** c2 : `ids` publie 999 tr/min sous le nom de `conv01` → PUBACK 135, jamais relayé | ✅ démontré |
| | télémétrie incohérente d'un appareil légitime compromis | cohérence physique (IDS) | **A6** — lot 6 | ⏳ lot 6 |
| **R**epudiation | « je n'ai jamais envoyé cet arrêt » | chaque commande porte horodatage + compteur + HMAC ; Mosquitto connaît l'émetteur par le CN de son certificat ; chaque rejet est publié sur `usine/conv01/alarm` et écrit dans InfluxDB (`events`) avec les changements d'état | alarmes `cmd_rejected` des essais A2 ; capture Grafana du measurement `events` à faire pour le rapport | ⚠️ partiel |
| **I**nformation disclosure | écoute du Wi-Fi | TLS 1.2 `ECDHE-ECDSA-AES256-GCM-SHA384` côté ESP32, port 1883 fermé (T4.2) | **A1** : 31 enregistrements TLS, tous *Application Data*, 0 texte MQTT lisible — `A1_resultats.txt`, `A1_apres_mtls.pcapng` ; avant : `docs/captures/lot0_mqtt_en_clair.txt` | ✅ démontré |
| | lecture de la flash d'une carte volée | Flash Encryption, NVS chiffré | **A7** non réalisée | ❌ coupé (risque résiduel) |
| **D**enial of service | inondation MQTT, connexions massives | sécurité locale de la machine (indépendante du réseau, lot 2) ; IDS et limites du broker au lot 6 | **A4** — lot 6 | ⏳ lot 6 |
| **E**levation of privilege | client légitime qui commande la machine | ACL `%u` : seul `nodered` écrit sur `usine/+/cmd` | **A3** c : `ids` publie `{"cmd":"stop"}` → PUBACK 135 *Not authorized*, l'ESP32 ne reçoit rien | ✅ démontré |
| | firmware malveillant via OTA | OTA signé, Secure Boot v2 | **A8** non réalisée | ❌ coupé (risque résiduel) |

## Défense en profondeur : ce qui arrête quoi

| Attaquant | mTLS | ACL | HMAC + nonce | Physique / IDS |
| --- | --- | --- | --- | --- |
| sans certificat (A3 a), fausse CA (A3 b, A5) | **bloqué** | — | — | — |
| certificat valide mais mauvais rôle (`ids`, A3 c) | passe | **bloqué** | — | — |
| certificat `nodered` volé (A2) | passe | passe | **bloqué** | — |
| appareil légitime compromis (A4, A6) | passe | passe | sans objet | **lot 6** |

Coût mesuré : connexion mTLS de l'ESP32 en **1767 ms** (T4.5), sans fuite mémoire sur
la durée (T3.13).

C'est l'argument principal pour le jury : chaque couche arrête un attaquant qui a franchi la
précédente.

## Risques résiduels (à citer dans le rapport)

1. **Clés en clair dans la flash** (`device.key`, `CMD_KEY_HEX`) : sans Flash Encryption, un
   vol de la carte donne l'identité `conv01` et la clé de commande (A7). Parade non activée
   volontairement : elle brûle des eFuses de façon irréversible.
2. **Firmware non signé** (A8) : pas de Secure Boot ni d'OTA signé. Le flash se fait
   uniquement par USB, ce qui exige un accès physique.
3. **Clé HMAC partagée** entre Node-RED (variable d'environnement `CMD_KEY`) et l'ESP32 :
   un PC compromis peut signer des commandes. La signature asymétrique (ECDSA) éviterait
   de stocker un secret capable de signer sur l'ESP32.
4. **Horloge** : si le SNTP ne répond jamais, la fenêtre de 30 s n'est pas vérifiée (avertissement
   au démarrage) ; le nonce en NVS empêche quand même tout rejeu.
5. **Perte du compteur** : effacer la NVS remet le nonce à 0. Le Node-RED part de
   `Date.now()`, donc ses commandes restent acceptées ; un ancien message capturé
   redeviendrait rejouable s'il est encore dans la fenêtre de 30 s.
6. **Répudiation** : les commandes *acceptées* ne sont journalisées que sur la liaison série
   de l'ESP32 et par leur effet (changement d'état dans `events`) ; il n'y a pas de journal
   signé de bout en bout.
7. **Déni de service** : aucune limite de débit dans `mosquitto.conf` pour l'instant (lot 6).
   Les protections locales du lot 2 (arrêt d'urgence, seuils de sécurité) tournent sur
   l'ESP32 et ne dépendent pas du réseau.
