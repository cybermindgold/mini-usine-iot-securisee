# Plan du rapport — Mini-usine IoT : maintenance prédictive sécurisée

Objectif : 25 à 30 pages hors annexes. Chaque partie renvoie aux tests (T1.x à T7.x) et aux preuves
du dépôt. La fiche impose deux contenus : le **modèle de menaces STRIDE** et des **résultats
chiffrés**. Règle d'écriture : chaque affirmation est soit mesurée (valeur, conditions, fichier),
soit présentée comme une limite.

Légende : ✅ mesure disponible · 📷 capture à faire · ✍️ à rédiger seulement

---

## 0. Pages de début (1 page)
- Titre, auteur, encadrant (« À compléter »), date de remise (24 déc. 2026)
- Résumé de 10 lignes : ce qui marche, les 4 chiffres clés (arrêt d'urgence 25 ms, inférence 27 ms,
  100 % des commandes forgées refusées, IDS : toutes les attaques détectées), la limite principale
  (IA : 73 à 82 % en direct sur une nouvelle séance)

## 1. Contexte et cahier des charges (2 pages)
- Le besoin : surveiller une machine, détecter une panne avant l'arrêt, sans ouvrir de faille
- Besoins BF1 à BF10 de la fiche, priorités MoSCoW
- Ce qui a été coupé et pourquoi : classe « desserrage » (panne non reproductible), A7/A8 (flash
  chiffrée, OTA signée), mesure d'énergie TLS, comparaison RSA/ECDSA
- ✍️

## 2. Architecture (4 pages)
### 2.1 Matériel
- Photo de la maquette 📷, schéma de câblage (broches dans `main/config.h`)
- Tableau des capteurs et actionneurs (MPU6050, INA226, DS18B20, HC-020K, DRV8833, relais, servo,
  ventilateur, OLED, LED, buzzer, boutons)
- Alimentation : power bank, relais en amont, masse commune ; leçons (broche 5 V morte, mise en veille)
### 2.2 Logiciel embarqué
- 8 tâches FreeRTOS, cœur, priorité, période (tableau tiré de `config.h`)
- Flux de données : boîte aux lettres capteurs, tampon vibrations 4096 échantillons en PSRAM
- Machine à états ARRÊT / NORMAL / DÉGRADÉ / ALARME (diagramme)
### 2.3 Réseau et supervision
- Schéma : ESP32 → Mosquitto mTLS 8883 → Node-RED → InfluxDB → Grafana ; IDS ; Telegram
- Sujets MQTT (tableau du README), formats JSON, QoS, message de dernière volonté

## 3. Temps réel et sûreté de fonctionnement (4 pages)
| Mesure | Résultat | Cible | Test |
|---|---|---|---|
| Période capteurs (20 ms) | écart max 0,45 ms sur ~4 500 cycles, IA active ✅ | < 1 ms | T1.12 / T5.8 |
| Échantillonnage vibrations | 500 Hz, 0 débordement ✅ | 500 Hz | T5.1 |
| Arrêt d'urgence → relais coupé | 24,6 et 26,8 ms (2 essais) ✅ | < 50 ms (fiche : < 100) | T2.7 |
| Charge processeur | cœur 0 ≈ 12 %, cœur 1 ≈ 6 % (à l'arrêt) ✅ | cœur 1 < 50 % | T7.2 |
| PID | 180 tr/min en ~4 s, ±15 tr/min ✅ | erreur < 10 % | T2.5 (partiel) |
| Ventilateur | marche 35,3 °C, arrêt 32,0 °C ✅ | hystérésis 35/32 | T2.4 |
| Défauts | surintensité, blocage, surchauffe, sous-tension, capteurs figés ✅ | — | 2.5 |
- **Encadré : l'inversion de priorité** (le meilleur passage pour le jury). Symptôme (retards de 3 à
  15 ms), deux fausses pistes, diagnostic par la mesure, cause (sémaphore binaire du pilote I2C sans
  héritage, IA qui préempte l'écran), remède (mutex à héritage de priorité). Lien avec Mars Pathfinder.
- Watchdog 1 s, reprise de la sonde DS18B20 sans redémarrage, sécurité positive (relais NO)
- Limites : T2.7 sur 2 essais au lieu de 10 ; PID sans réponse indicielle chiffrée complète

## 4. Chaîne de données et supervision (2 pages)
- Grafana : vitesse, consigne, courant, jauge de santé, probabilités, événements 📷
- Disponibilité : 589 points sur 600 en 10 min (98 %) ✅ ; reconnexion après coupure du broker ✅ ;
  détection hors ligne en 12,6 s ✅ (T3.6, T3.10, T3.12)
- Endurance de 8 h, moteur arrêté : redémarrages, trous, mémoire (T7.1) — résultat le 21 déc.
- Mémoire : RAM interne libre 139 Ko (minimum 98 Ko), tas stable sur 1 h ✅ (T3.13)
- Limite : mesures perdues pendant une coupure réseau (pas de mémoire tampon)

## 5. Cybersécurité (6 pages, partie exigée par la fiche)
### 5.1 Modèle de menaces STRIDE
- Tableau de `docs/attaques/STRIDE.md`, avec une colonne « preuve » ; ajouter la ligne détection (IDS)
### 5.2 Défense en profondeur
- PKI ECDSA P-256 (CA, serveur, clients), mTLS TLS 1.2/1.3, ACL par certificat (%u),
  commandes HMAC-SHA256 avec horodatage ±30 s et nonce persistant en NVS
- Temps de connexion mTLS : 1,7 à 1,9 s ✅ (T4.5)
### 5.3 Attaques et résultats
| Attaque | Parade | Résultat | Preuve |
|---|---|---|---|
| A1 écoute | TLS | 0 texte MQTT lisible ✅ | A1_apres_mtls.pcapng |
| A2 rejeu, commande modifiée | HMAC + nonce | 4/4 rejetées ✅ | A2_resultats.txt |
| A3 faux capteur, fausse CA | mTLS + ACL | 5/5 bloquées ✅ | A3_resultats.txt |
| A4 inondation (cert. valide) | IDS | détection en 4,2 s, machine non gênée ✅ | A4_resultats.txt |
| A5 faux broker | vérification du serveur | 0 donnée livrée ✅ | A5_resultats.txt |
| A6 mesures incohérentes | IDS (cohérence physique) | 2/2 en 2 s ✅ | A6_resultats.txt |
| Scan TLS (faux certificat) | mTLS + IDS | 0/50 accepté, alerte en 10,5 s ✅ | scan_tls_resultats.txt |
| A7 lecture de la flash, A8 OTA | — | non traitées (risque résiduel) | — |
### 5.4 Détection d'intrusion
- Deux approches : règles explicables et Isolation Forest par client ; sources : messages et journal
  du broker ; alertes Telegram avec anti-spam (6 alertes → 2 messages ✅)
- T6.2, fausses alertes sur 30 min — résultat le 21 déc.
- Captures Telegram 📷 (alarme, maintenance, IDS)
### 5.5 Risques résiduels
- Flash non chiffrée, pas de Secure Boot ni d'OTA signée, secrets sur le PC, pas de mémoire tampon

## 6. IA embarquée (6 pages)
### 6.1 Données
- 3 classes (normal, balourd, surcharge) × 3 vitesses ; 4 séances (19 déc., 20 déc. midi, pose 3,
  soir) ; 701 segments de 10 s ; collecte série à 500 Hz sans perte
- Spectre des trois classes 📷 (`docs/figures/vibrations_spectre.png`), vibrations par jour
### 6.2 Modèle
- Spectral Analysis (FFT 256 sur 3 axes) + Flatten (courant, vitesse), réseau dense 20→10, int8
- Sur l'ESP32 : 27 ms par inférence (DSP 25 ms, réseau 1,4 ms) ✅ (fiche : < 50 ms) ; 22 Ko de flash
- Accélération : ESP-NN et FFT esp-dsp (115 → 27 ms)
### 6.3 Indice de santé
- Moyenne glissante de p(normal) ; ALERTE < 70, DÉGRADÉ < 40 pendant 10 s ; barrière fermée
- Panne → DÉGRADÉ en 18,5 s ✅ (T5.10)
### 6.4 Résultats en direct, nouvelle séance (le cœur honnête du chapitre)
| Modèle | Séance testée | Total | Normal | Balourd | Surcharge |
|---|---|---|---|---|---|
| 1 (19 déc.) | 20 déc. midi | 80 % (58 % 1re pose) | 91 % | 16–69 % | 87 % |
| 2 (+ midi) | 20 déc. soir | 72,9 % | 57 % | 61 % | 100 % |
- Panne reconnue comme panne : 1042/1043 ; erreur principale : balourd ↔ surcharge
- Tests hors ligne (Edge Impulse) : 99 à 100 % — trompeur, segments voisins
- **Encadré : la dérive des données.** Convoyeur déplacé → nouvelle résonance vers 146 Hz → la
  machine saine ressemble à une surcharge. Outil de rejeu sur PC (SDK compilé) qui reproduit les
  résultats de la carte à 3 points près.
- Modèle 3 (toutes les séances) : flashé, non testé en direct (décision de calendrier)
- Comparaison à la cible de la fiche (≥ 90 %) : non atteinte ; causes et pistes
- Figures : matrices de confusion, scores par vitesse (`docs/figures/`) ✅

## 7. Tableau de synthèse des résultats (2 pages)
- Une ligne par critère de la section 11 de la fiche : mesuré / cible / atteint ou non / test

## 8. Bilan et suites (1 page)
- Ce qui a été appris (temps réel, sécurité, données)
- Suites : Secure Boot v2 + Flash Encryption, OTA signée, plus de séances d'entraînement,
  recalibrage sur site, détection d'anomalie non supervisée, mémoire tampon hors ligne

## Annexes
- A. Installation : renvoi au `README.md`
- B. Table des tests (T1.x à T7.x) avec statut
- C. Extraits de code commentés (inversion de priorité, HMAC, indice de santé)
- D. Journal de bord (dates clés, de `CLAUDE.md`)

---

## Démonstration : 3 minutes (fiche), vidéo de secours
| Temps | Action | Ce que le jury voit |
|---|---|---|
| 0:00–0:30 | START depuis Node-RED | barrière qui s'ouvre, Grafana, OLED |
| 0:30–1:30 | Pose du balourd | indice qui chute, DÉGRADÉ, barrière fermée, Telegram |
| 1:30–2:15 | Attaque A4 (ou A2) | alerte IDS sur Telegram, machine non gênée |
| 2:15–3:00 | Arrêt d'urgence | relais coupé, buzzer, Telegram, acquittement |

## Reste à produire pour le rapport
- 📷 Photos de la maquette, Grafana pendant une panne, Telegram, OLED, Wireshark (A1)
- Résultats du 21 déc. : endurance (T7.1), IDS (T6.2)
- STRIDE : ligne IDS ; figures régénérées (`pc/ml/report_plots.py`)
- Nom de l'encadrant
